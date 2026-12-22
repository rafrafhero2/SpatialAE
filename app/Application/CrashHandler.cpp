#include "Application/CrashHandler.h"

#include "Diagnostics/CrashReports.h"
#include "Diagnostics/Logging.h"

#include <QtCore/QDir>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <exception>
#include <iterator>

#include <qt_windows.h>
// These must come after windows.h.
#include <dbghelp.h>
#include <psapi.h>

namespace spatialae::app {

namespace {

// Codes of deaths that are not Windows exceptions (customer codes).
constexpr DWORD kAbortCode = 0xE0524146;
constexpr DWORD kWriteTimeoutMs = 15000;

// Set once by installCrashHandler(), only read afterwards.
wchar_t g_directory[MAX_PATH] = {};
wchar_t g_logFile[MAX_PATH] = {};
char g_logFileUtf8[MAX_PATH * 3] = {};
char g_version[64] = {};
DWORD g_mainThread = 0;
HANDLE g_crashed = nullptr; // wakes the writer
HANDLE g_written = nullptr;

// The crash, filled in by the thread that crashes first.
std::atomic<DWORD> g_crashThread{0};
EXCEPTION_POINTERS *g_exception = nullptr;
void *g_frames[6] = {}; // the callers, when there is no Windows exception
char g_reason[512] = {};
char g_text[4096] = {}; // the writer's buffers
wchar_t g_dumpPath[MAX_PATH * 2] = {};
wchar_t g_textPath[MAX_PATH * 2] = {};

void copyPath(const QString &path, wchar_t (&out)[MAX_PATH])
{
    const QString native = QDir::toNativeSeparators(path);
    if (native.size() < MAX_PATH) { // a cut path would be another place
        native.toWCharArray(out);
        out[native.size()] = L'\0';
    }
}

const char *exceptionName(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "division by zero";
    case EXCEPTION_IN_PAGE_ERROR: return "a file or network page could not be read";
    case EXCEPTION_BREAKPOINT: return "breakpoint";
    case 0xE06D7363: return "unhandled C++ exception";
    default: return "exception";
    }
}

void writeAll(const wchar_t *path, DWORD access, DWORD disposition, const char *text)
{
    const HANDLE file = CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, disposition,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
    CloseHandle(file);
}

// "module.dll+0x1234" without the loader lock, which the crashed thread may hold.
void describeAddress(void *address, char *out, size_t size)
{
    PVOID base = nullptr;
    wchar_t mapped[MAX_PATH] = {};
    if (RtlPcToFileHeader(address, &base) && base &&
        K32GetMappedFileNameW(GetCurrentProcess(), base, mapped, MAX_PATH)) {
        const wchar_t *name = std::wcsrchr(mapped, L'\\');
        std::snprintf(out, size, "%ls+0x%llx", name ? name + 1 : mapped,
                      static_cast<unsigned long long>(static_cast<char *>(address) - static_cast<char *>(base)));
    } else {
        std::snprintf(out, size, "0x%llx", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(address)));
    }
}

DWORD WINAPI writeCrash(void *)
{
    WaitForSingleObject(g_crashed, INFINITE);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stem[64];
    std::swprintf(stem, std::size(stem), L"spatialae-crash-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour,
                  t.wMinute, t.wSecond);
    const DWORD thread = g_crashThread;
    const EXCEPTION_RECORD *record = g_exception ? g_exception->ExceptionRecord : nullptr;
    static char where[1024] = "unknown";
    if (g_frames[0]) {
        size_t used = 0;
        for (void *frame : g_frames) {
            if (!frame || used + MAX_PATH > sizeof where)
                break;
            if (used)
                used += static_cast<size_t>(std::snprintf(where + used, sizeof where - used, " < "));
            describeAddress(frame, where + used, sizeof where - used);
            used += std::strlen(where + used);
        }
    } else if (record && record->ExceptionAddress) {
        describeAddress(record->ExceptionAddress, where, sizeof where);
    }

    // The readable part first: it matters most and can hardly fail.
    if (g_directory[0]) {
        std::swprintf(g_textPath, std::size(g_textPath), L"%ls\\%ls.txt", g_directory, stem);
        std::swprintf(g_dumpPath, std::size(g_dumpPath), L"%ls\\%ls.dmp", g_directory, stem);
        std::snprintf(g_text, sizeof g_text,
                      "SpatialAe crash report\nversion: %s\ntime: %04u-%02u-%02u %02u:%02u:%02u\nreason: %s\nwhere: %s\n"
                      "thread: %lu%s\nlog: %s\n",
                      g_version, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, g_reason, where, thread,
                      thread == g_mainThread ? " (main)" : "", g_logFileUtf8);
        writeAll(g_textPath, GENERIC_WRITE, CREATE_ALWAYS, g_text);
    }
    if (g_logFile[0]) {
        std::snprintf(g_text, sizeof g_text, "%04u-%02u-%02uT%02u:%02u:%02u.%03u [F] spatialae.app (%lx) Crashed: %s at %s\n",
                      t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, thread, g_reason,
                      where);
        writeAll(g_logFile, FILE_APPEND_DATA, OPEN_EXISTING, g_text);
    }
    if (g_directory[0]) {
        const HANDLE file = CreateFileW(g_dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION info{};
            info.ThreadId = thread;
            info.ExceptionPointers = g_exception;
            info.ClientPointers = FALSE;
            // Stacks, modules and what the stacks point to; not the whole
            // memory, which would hold the user's project.
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                              static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory),
                              g_exception ? &info : nullptr, nullptr, nullptr);
            CloseHandle(file);
        }
    }
    SetEvent(g_written);
    return 0;
}

// Hands the crash to the writer. Returns false when this thread is already
// crashing (something failed while it was handled).
bool record(EXCEPTION_POINTERS *exception)
{
    const DWORD self = GetCurrentThreadId();
    DWORD none = 0;
    if (!g_crashThread.compare_exchange_strong(none, self)) {
        if (none != self)
            Sleep(INFINITE); // another thread crashed first; the process is about to end
        return false;
    }
    if (!g_reason[0] && exception && exception->ExceptionRecord) {
        const EXCEPTION_RECORD &r = *exception->ExceptionRecord;
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
            std::snprintf(g_reason, sizeof g_reason, "access violation (0x%08lx) %s 0x%llx", r.ExceptionCode,
                          r.ExceptionInformation[0] == 1   ? "writing"
                          : r.ExceptionInformation[0] == 8 ? "running code at"
                                                           : "reading",
                          static_cast<unsigned long long>(r.ExceptionInformation[1]));
        else
            std::snprintf(g_reason, sizeof g_reason, "%s (0x%08lx)", exceptionName(r.ExceptionCode), r.ExceptionCode);
    }
    g_exception = exception;
    SetEvent(g_crashed);
    WaitForSingleObject(g_written, kWriteTimeoutMs);
    return true;
}

LONG WINAPI unhandledException(EXCEPTION_POINTERS *exception)
{
    record(exception);
    return EXCEPTION_EXECUTE_HANDLER; // ends the process with the exception's code
}

// A death without a Windows exception: record this thread as it is and end.
[[noreturn]] __declspec(noinline) void die(const char *reason)
{
    if (g_crashThread == 0) {
        std::snprintf(g_reason, sizeof g_reason, "%s", reason);
        RtlCaptureStackBackTrace(2, static_cast<DWORD>(std::size(g_frames)), g_frames, nullptr); // past the handler
    }
    static CONTEXT context;
    static EXCEPTION_RECORD what;
    RtlCaptureContext(&context);
    what.ExceptionCode = kAbortCode;
    what.ExceptionAddress = reinterpret_cast<void *>(context.Rip);
    EXCEPTION_POINTERS pointers{&what, &context};
    record(&pointers);
    TerminateProcess(GetCurrentProcess(), kAbortCode);
    std::_Exit(EXIT_FAILURE); // not reached
}

// An exception nobody caught, or `otherwise`. The terminate handler belongs to
// one thread: on the others such an exception arrives as an abort.
[[noreturn]] void dieOfException(const char *otherwise)
{
    char reason[400];
    std::snprintf(reason, sizeof reason, "%s", otherwise);
    if (const std::exception_ptr current = std::current_exception()) {
        try {
            std::rethrow_exception(current);
        } catch (const std::exception &e) {
            std::snprintf(reason, sizeof reason, "unhandled C++ exception: %s", e.what());
        } catch (...) {
            std::snprintf(reason, sizeof reason, "unhandled C++ exception of unknown type");
        }
    }
    die(reason);
}

[[noreturn]] void onTerminate()
{
    dieOfException("std::terminate");
}

void onAbort(int)
{
    dieOfException("abort");
}

void onPureCall()
{
    die("pure virtual call");
}

void onInvalidParameter(const wchar_t *, const wchar_t *function, const wchar_t *, unsigned int, uintptr_t)
{
    char reason[200]; // the details are only given by debug runtimes
    std::snprintf(reason, sizeof reason, "invalid parameter to %ls", function ? function : L"a C runtime function");
    die(reason);
}

void onFatalMessage(const char *message)
{
    char reason[480];
    std::snprintf(reason, sizeof reason, "fatal message: %s", message);
    for (char *c = reason; *c; ++c)
        if (*c == '\n' || *c == '\r')
            *c = ' ';
    die(reason);
}

} // namespace

void installCrashHandler(const CrashHandlerOptions &options)
{
    if (!options.directory.isEmpty() && QDir().mkpath(options.directory)) {
        copyPath(QDir(options.directory).absolutePath(), g_directory);
        diagnostics::CrashReports(options.directory).prune(options.keep);
    }
    copyPath(options.logFile, g_logFile);
    const QByteArray log = QDir::toNativeSeparators(options.logFile).toUtf8();
    std::snprintf(g_logFileUtf8, sizeof g_logFileUtf8, "%s", log.constData());
    std::snprintf(g_version, sizeof g_version, "%s", options.version.toUtf8().constData());

    g_mainThread = GetCurrentThreadId();
    if (!g_crashed) {
        g_crashed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_written = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const HANDLE writer = CreateThread(nullptr, 256 * 1024, writeCrash, nullptr, 0, nullptr);
        if (!g_crashed || !g_written || !writer) {
            qCWarning(lcApp) << "Crash reports are off: the crash writer could not be started";
            return;
        }
        CloseHandle(writer); // it runs until the process ends
    }

    ULONG reserve = 64 * 1024; // so a stack overflow can still be handled
    SetThreadStackGuarantee(&reserve);
    SetUnhandledExceptionFilter(unhandledException);
    std::set_terminate(onTerminate);
    std::signal(SIGABRT, onAbort);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _set_purecall_handler(onPureCall);
    _set_invalid_parameter_handler(onInvalidParameter);
    diagnostics::Logging::setFatalHandler(onFatalMessage);
    qCDebug(lcApp).noquote() << "Crash handler installed; reports go to" << options.directory;
}

} // namespace spatialae::app
