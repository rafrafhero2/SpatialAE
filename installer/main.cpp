// SpatialAe-Setup: installs, updates and uninstalls SpatialAe (docs/installer.md).
//
//   (nothing)            the window
//   /update <pid>        started by SpatialAe: waits for it to close, installs,
//                        starts it again
//   /uninstall           the window, asking to uninstall
//   /quiet               no window; exit code 0 = done. With /uninstall or alone
//   /test <folder>       everything goes into this folder and a registry key of
//                        its own instead of the computer's places (tests)
//
// The window runs as the user. Only the part that writes to Program Files runs
// as administrator: the same program started again with /work <name>, which
// reports through shared memory of that name.

#include "Install.h"
#include "Window.h"

#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>

using namespace spatialae::setup;

namespace {

struct Shared // between the window and the elevated part
{
    volatile LONG percent;
    volatile LONG finished; // 1 = done, 2 = failed
    wchar_t what[128];
    wchar_t message[1024];
};

struct Arguments
{
    bool update = false, uninstall = false, quiet = false;
    DWORD process = 0;
    std::wstring work, test;
};

Arguments arguments()
{
    Arguments a;
    int count = 0;
    wchar_t **list = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; i < count; ++i) {
        const std::wstring s = list[i];
        const auto next = [&] { return i + 1 < count ? std::wstring(list[++i]) : std::wstring(); };
        if (s == L"/update") {
            a.update = true;
            a.process = std::wcstoul(next().c_str(), nullptr, 10);
        } else if (s == L"/uninstall") {
            a.uninstall = true;
        } else if (s == L"/quiet") {
            a.quiet = true;
        } else if (s == L"/work") {
            a.work = next();
        } else if (s == L"/test") {
            a.test = next();
        }
    }
    LocalFree(list);
    return a;
}

std::filesystem::path ownPath()
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

struct Payload
{
    const std::uint8_t *data = nullptr;
    std::size_t size = 0;
};

Payload payload()
{
    const HRSRC r = FindResourceW(nullptr, L"PAYLOAD", MAKEINTRESOURCEW(10));
    if (!r)
        return {};
    return {static_cast<const std::uint8_t *>(LockResource(LoadResource(nullptr, r))), SizeofResource(nullptr, r)};
}

Result work(const Layout &layout, bool uninstalling, const Progress &progress)
{
    try {
        if (uninstalling)
            return uninstall(layout, progress);
        progress(2, L"Checking the files");
        const Payload p = payload();
        if (!p.data)
            return {false, L"This is the uninstaller; run SpatialAe-Setup to install."};
        const std::vector<ArchiveFile> files = unpack(p.data, p.size);
        return install(layout, files, progress);
    } catch (const std::exception &e) {
        const std::string what = e.what();
        log(L"Failed: " + std::wstring(what.begin(), what.end()));
        return {false, L"Setup failed: " + std::wstring(what.begin(), what.end())};
    }
}

// The elevated part.
int elevatedWork(const Layout &layout, const std::wstring &name, bool uninstalling)
{
    const HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
    auto *shared = mapping ? static_cast<Shared *>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    if (!shared)
        return 2;
    const Result r = work(layout, uninstalling, [shared](int percent, const std::wstring &what) {
        wcsncpy_s(shared->what, what.c_str(), _TRUNCATE);
        InterlockedExchange(&shared->percent, percent);
    });
    // The uninstaller runs from a copy in the temporary folder (see main).
    if (uninstalling && r.ok && ownPath().filename() == L"SpatialAe-Uninstall.exe")
        MoveFileExW(ownPath().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    wcsncpy_s(shared->message, r.message.c_str(), _TRUNCATE);
    InterlockedExchange(&shared->finished, r.ok ? 1 : 2);
    return r.ok ? 0 : 1;
}

// A test goes the same way, but without administrator rights.
Result runElevated(const Layout &layout, const std::wstring &test, bool uninstalling, const Progress &progress)
{
    // Checked here too, so that Windows does not ask for permission for nothing.
    if (layout.checkProcesses && isRunning(L"AfterFX.exe"))
        return {false, L"After Effects is running. Save your work, close it and try again."};
    if (layout.checkProcesses && isRunning(L"SpatialAe.exe"))
        return {false, L"SpatialAe is running. Close it and try again."};

    const std::wstring name = L"Local\\SpatialAeSetup-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                              std::to_wstring(GetTickCount64());
    // The administrator who gives permission may be another person.
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, FALSE};
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;OW)(A;;GA;;;BA)(A;;GA;;;SY)", SDDL_REVISION_1,
                                                         &security.lpSecurityDescriptor, nullptr);
    const HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &security, PAGE_READWRITE, 0, sizeof(Shared), name.c_str());
    LocalFree(security.lpSecurityDescriptor);
    auto *shared = mapping ? static_cast<Shared *>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    if (!shared) {
        if (mapping)
            CloseHandle(mapping);
        return {false, L"Setup could not start its work."};
    }

    const std::wstring exe = ownPath().wstring(), parameters = L"/work " + name + (uninstalling ? L" /uninstall" : L"") +
                                                             (test.empty() ? L"" : L" /test \"" + test + L"\"");
    SHELLEXECUTEINFOW start{};
    start.cbSize = sizeof(start);
    start.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    start.lpVerb = test.empty() ? L"runas" : L"open";
    start.lpFile = exe.c_str();
    start.lpParameters = parameters.c_str();
    start.nShow = SW_SHOWNORMAL;
    Result result{false, L"Setup stopped before it was finished. Try again."};
    if (!ShellExecuteExW(&start) || !start.hProcess) {
        result.message = GetLastError() == ERROR_CANCELLED ? L"Windows was not given permission, so nothing was changed."
                                                           : L"Setup could not get administrator rights.";
    } else {
        LONG shown = -1;
        for (bool running = true; running;) {
            running = WaitForSingleObject(start.hProcess, 50) == WAIT_TIMEOUT;
            if (const LONG percent = shared->percent; percent != shown) {
                shown = percent;
                wchar_t what[128];
                wcsncpy_s(what, shared->what, _TRUNCATE);
                progress(static_cast<int>(percent), what);
            }
        }
        CloseHandle(start.hProcess);
        if (shared->finished != 0) {
            shared->message[std::size(shared->message) - 1] = 0;
            result = {shared->finished == 1, shared->message};
        }
    }
    UnmapViewOfFile(shared);
    CloseHandle(mapping);
    return result;
}

// Windows cannot delete a running program, so uninstalling runs from a copy.
bool restartFromCopy(const Arguments &a)
{
    const std::filesystem::path self = ownPath();
    std::error_code ec;
    if (!std::filesystem::exists(self.parent_path() / L"SpatialAe.exe", ec))
        return false;
    wchar_t temp[MAX_PATH + 1];
    GetTempPathW(MAX_PATH + 1, temp);
    const std::filesystem::path folder = std::filesystem::path(temp) / (L"SpatialAe-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(folder, ec);
    const std::filesystem::path copy = folder / L"SpatialAe-Uninstall.exe";
    if (!CopyFileW(self.c_str(), copy.c_str(), FALSE))
        return false;
    std::wstring command = L"\"" + copy.wstring() + L"\" /uninstall" + (a.quiet ? L" /quiet" : L"") +
                           (a.test.empty() ? L"" : L" /test \"" + a.test + L"\"");
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(copy.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, temp, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    // Only Windows' own DLLs, never one lying beside the setup in Downloads
    // (also linked with /DEPENDENTLOADFLAG:0x800).
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return 2;

    const Arguments a = arguments();
    WindowOptions options;
    try {
        options.layout = a.test.empty() ? Layout::standard() : Layout::test(a.test);
    } catch (...) {
        MessageBoxW(nullptr, L"Windows' program folders could not be found.", L"SpatialAe Setup", MB_ICONERROR);
        return 2;
    }
    if (!a.work.empty())
        return elevatedWork(options.layout, a.work, a.uninstall);
    options.hasPayload = payload().data != nullptr;
    options.uninstall = a.uninstall || !options.hasPayload;
    options.update = a.update;
    options.waitFor = a.process;
    if (options.uninstall && restartFromCopy(a))
        return 0;
    options.run = [test = a.test, layout = options.layout](bool uninstalling, const Progress &progress) {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const Result r = runElevated(layout, test, uninstalling, progress);
        if (SUCCEEDED(com))
            CoUninitialize();
        return r;
    };
    if (a.quiet) {
        const auto nothing = [](int, const std::wstring &) {};
        // Started by an administrator (for example a deployment tool): no second process.
        const Result r = a.test.empty() && IsUserAnAdmin() ? work(options.layout, options.uninstall, nothing)
                                                           : runElevated(options.layout, a.test, options.uninstall, nothing);
        if (r.ok && !options.uninstall)
            allowUnsignedPanel(options.layout);
        return r.ok ? 0 : 1;
    }
    return runWindow(instance, std::move(options));
}
