#include "Application/CrashHandler.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QDir>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <iterator>

#include <qt_windows.h>
// dbghelp.h must come after windows.h.
#include <dbghelp.h>

namespace raf3d::app {

namespace {

// Pre-computed at install time so the crash path does no Qt allocation.
wchar_t g_dumpDirectory[MAX_PATH] = {};

bool writeMiniDump(EXCEPTION_POINTERS *exceptionPointers, wchar_t *outPath, size_t outPathSize)
{
    if (g_dumpDirectory[0] == L'\0')
        return false;

    SYSTEMTIME t;
    GetLocalTime(&t);
    swprintf(outPath, outPathSize, L"%ls\\raf3d-crash-%04u%02u%02u-%02u%02u%02u.dmp",
             g_dumpDirectory, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);

    const HANDLE file = CreateFileW(outPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    MINIDUMP_EXCEPTION_INFORMATION info{};
    info.ThreadId = GetCurrentThreadId();
    info.ExceptionPointers = exceptionPointers;
    info.ClientPointers = FALSE;

    const BOOL ok = MiniDumpWriteDump(
        GetCurrentProcess(), GetCurrentProcessId(), file,
        static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory),
        exceptionPointers ? &info : nullptr, nullptr, nullptr);
    CloseHandle(file);
    return ok == TRUE;
}

LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS *exceptionPointers)
{
    wchar_t dumpPath[MAX_PATH * 2] = {};
    const bool dumped = writeMiniDump(exceptionPointers, dumpPath, std::size(dumpPath));

    const unsigned long code = exceptionPointers && exceptionPointers->ExceptionRecord
                                   ? exceptionPointers->ExceptionRecord->ExceptionCode
                                   : 0ul;
    // Best effort: the process state may be corrupt, but the log line is the
    // most useful thing a user can send us.
    qCCritical(lcApp).noquote() << QStringLiteral("Unhandled exception, code 0x") + QString::number(code, 16)
                                << (dumped ? QStringLiteral("- minidump written to ") +
                                                 QString::fromWCharArray(dumpPath)
                                           : QStringLiteral("- minidump could not be written"));

    return EXCEPTION_EXECUTE_HANDLER;
}

void terminateHandler()
{
    QString reason = QStringLiteral("unknown");
    if (const std::exception_ptr current = std::current_exception()) {
        try {
            std::rethrow_exception(current);
        } catch (const std::exception &e) {
            reason = QString::fromLocal8Bit(e.what());
        } catch (...) {
            reason = QStringLiteral("non-standard exception");
        }
    } else {
        reason = QStringLiteral("std::terminate called without an active exception");
    }
    qCCritical(lcApp).noquote() << "std::terminate:" << reason;

    wchar_t dumpPath[MAX_PATH * 2] = {};
    writeMiniDump(nullptr, dumpPath, std::size(dumpPath));
    std::abort();
}

} // namespace

void installCrashHandler(const QString &dumpDirectory)
{
    if (!dumpDirectory.isEmpty() && QDir().mkpath(dumpDirectory)) {
        const QString native = QDir::toNativeSeparators(QDir(dumpDirectory).absolutePath());
        const qsizetype length = std::min<qsizetype>(native.size(), MAX_PATH - 1);
        native.left(length).toWCharArray(g_dumpDirectory);
        g_dumpDirectory[length] = L'\0';
    }

    SetUnhandledExceptionFilter(unhandledExceptionFilter);
    std::set_terminate(terminateHandler);
    qCDebug(lcApp).noquote() << "Crash handler installed; dumps go to" << dumpDirectory;
}

} // namespace raf3d::app
