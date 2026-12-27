#include "Install.h"

#include "spatialae/BuildInfo.h"

#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <memory>
#include <system_error>

namespace fs = std::filesystem;

namespace spatialae::setup {

namespace {

constexpr wchar_t kUninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SpatialAe";
constexpr wchar_t kAppKey[] = L"Software\\SpatialAe";
// A camera rig preset (.spae): its icon, and SpatialAe opens it.
constexpr wchar_t kFileKey[] = L"Software\\Classes\\.spae";
constexpr wchar_t kFileType[] = L"SpatialAe.RigPreset";
constexpr wchar_t kFileTypeKey[] = L"Software\\Classes\\SpatialAe.RigPreset";
constexpr wchar_t kPlugin[] = L"SpatialAe_Bridge.aex";
constexpr wchar_t kUninstaller[] = L"Uninstall SpatialAe.exe";

std::wstring wide(const char *text)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n > 0 ? n - 1 : 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), n);
    return out;
}

std::wstring windowsMessage(DWORD code)
{
    wchar_t *text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, 0, reinterpret_cast<wchar_t *>(&text), 0, nullptr);
    std::wstring out = text ? text : L"error " + std::to_wstring(code);
    LocalFree(text);
    while (!out.empty() && iswspace(out.back()))
        out.pop_back();
    return out;
}

struct Failure
{
    std::wstring message;
};

[[noreturn]] void fail(const std::wstring &what, const fs::path &path, DWORD code)
{
    throw Failure{what + L" " + path.wstring() + L": " + windowsMessage(code)};
}

fs::path knownFolder(REFKNOWNFOLDERID id)
{
    wchar_t *path = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)))
        out = path;
    CoTaskMemFree(path);
    if (out.empty())
        throw Failure{L"A Windows folder could not be found."};
    return out;
}

void writeFile(const fs::path &path, const void *data, std::size_t size)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec)
        fail(L"Could not create", path.parent_path(), static_cast<DWORD>(ec.value()));
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        fail(L"Could not write", path, GetLastError());
    const auto *at = static_cast<const std::uint8_t *>(data);
    BOOL ok = TRUE;
    for (std::size_t left = size; ok && left > 0;) {
        DWORD written = 0;
        const auto part = static_cast<DWORD>(std::min<std::size_t>(left, 16u * 1024 * 1024));
        ok = WriteFile(file, at, part, &written, nullptr) && written == part;
        at += part;
        left -= part;
    }
    const DWORD error = GetLastError();
    CloseHandle(file);
    if (!ok)
        fail(L"Could not write", path, error);
}

// Deletes a file or folder that is ours; what is still in use goes at the
// next Windows start.
void removeOurs(const fs::path &path)
{
    std::error_code ec;
    if (!fs::exists(fs::symlink_status(path, ec)))
        return;
    for (int i = 0; i < 20; ++i) { // a virus scanner may hold a new file briefly
        fs::remove_all(path, ec);
        if (!ec)
            return;
        Sleep(100);
    }
    log(L"In use, removed at the next restart: " + path.wstring());
    std::vector<fs::path> rest{path};
    if (fs::is_directory(path, ec))
        for (const auto &entry : fs::recursive_directory_iterator(path, ec))
            rest.push_back(entry.path());
    for (auto it = rest.rbegin(); it != rest.rend(); ++it)
        MoveFileExW(it->c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

fs::path withSuffix(const fs::path &p, const wchar_t *suffix)
{
    return fs::path(p.wstring() + suffix);
}

// Puts a new file or folder, written beside it as ".new", in the place of the
// old one, which is kept as ".old" until everything is done.
class Swap
{
public:
    explicit Swap(fs::path target) : m_target(std::move(target))
    {
        removeOurs(fresh());
        removeOurs(old());
    }
    ~Swap()
    {
        std::error_code ec;
        if (m_done && !m_kept) { // undo
            fs::remove_all(m_target, ec);
            if (m_hadOld)
                MoveFileExW(old().c_str(), m_target.c_str(), 0);
        }
        removeOurs(fresh());
        if (m_kept)
            removeOurs(old());
    }
    Swap(const Swap &) = delete;
    Swap &operator=(const Swap &) = delete;

    [[nodiscard]] fs::path fresh() const { return withSuffix(m_target, L".new"); }
    void apply()
    {
        std::error_code ec;
        m_hadOld = fs::exists(m_target, ec);
        if (m_hadOld)
            move(m_target, old());
        m_done = true; // from here on the old one is out of place
        move(fresh(), m_target);
    }
    void keep() { m_kept = true; }

private:
    [[nodiscard]] fs::path old() const { return withSuffix(m_target, L".old"); }
    static void move(const fs::path &from, const fs::path &to)
    {
        for (int i = 0;; ++i) {
            if (MoveFileExW(from.c_str(), to.c_str(), 0))
                return;
            if (i == 20)
                fail(L"Could not replace", from, GetLastError());
            Sleep(100);
        }
    }

    fs::path m_target;
    bool m_hadOld = false, m_done = false, m_kept = false;
};

class Key
{
public:
    Key(HKEY root, const std::wstring &path, bool write)
    {
        const LSTATUS s = write ? RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY,
                                                  nullptr, &m_key, nullptr)
                                : RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &m_key);
        if (s != ERROR_SUCCESS)
            m_key = nullptr;
        if (write && !m_key)
            fail(L"Could not write the registry key", path, static_cast<DWORD>(s));
    }
    ~Key()
    {
        if (m_key)
            RegCloseKey(m_key);
    }
    Key(const Key &) = delete;
    Key &operator=(const Key &) = delete;

    void set(const wchar_t *name, const std::wstring &value) const
    {
        RegSetValueExW(m_key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    }
    void set(const wchar_t *name, DWORD value) const
    {
        RegSetValueExW(m_key, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
    }
    [[nodiscard]] std::wstring get(const wchar_t *name) const
    {
        wchar_t text[1024];
        DWORD size = sizeof(text);
        if (!m_key || RegGetValueW(m_key, nullptr, name, RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS)
            return {};
        return text;
    }
    [[nodiscard]] std::vector<std::wstring> children() const
    {
        std::vector<std::wstring> out;
        wchar_t name[256];
        for (DWORD i = 0; m_key; ++i) {
            DWORD size = 256;
            if (RegEnumKeyExW(m_key, i, name, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                break;
            out.emplace_back(name);
        }
        return out;
    }

private:
    HKEY m_key = nullptr;
};

void createShortcut(const Layout &layout)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    std::error_code ec;
    fs::create_directories(layout.startMenu, ec);
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link->SetPath(layout.executable().c_str())) ||
        FAILED(link->SetWorkingDirectory(layout.app().c_str())) ||
        FAILED(link->SetDescription(L"3D editor for After Effects")) || FAILED(link.As(&file)) ||
        FAILED(file->Save((layout.startMenu / L"SpatialAe.lnk").c_str(), TRUE)))
        log(L"The Start menu shortcut could not be made."); // not worth failing for
}

// Why not now, or empty.
std::wstring blockedBy(const Layout &layout)
{
    if (!layout.checkProcesses)
        return {};
    if (isRunning(L"AfterFX.exe"))
        return L"After Effects is running. Close it and try again.";
    if (isRunning(L"SpatialAe.exe"))
        return L"SpatialAe is running. Close it and try again.";
    return {};
}

std::wstring list(const std::vector<AfterEffects> &hosts)
{
    std::wstring out;
    for (std::size_t i = 0; i < hosts.size(); ++i)
        out += (i == 0 ? L"" : i + 1 == hosts.size() ? L" and " : L", ") + hosts[i].name;
    return out;
}

void registerFileType(const Layout &layout)
{
    const std::wstring exe = L"\"" + layout.executable().wstring() + L"\"";
    const std::wstring type = layout.keyPrefix + kFileTypeKey;
    Key(layout.machine, type, true).set(nullptr, std::wstring(L"SpatialAe Camera Rig"));
    Key(layout.machine, type + L"\\DefaultIcon", true).set(nullptr, exe + L",0");
    Key(layout.machine, type + L"\\shell\\open\\command", true).set(nullptr, exe + L" \"%1\"");
    Key(layout.machine, layout.keyPrefix + kFileKey, true).set(nullptr, std::wstring(kFileType));
}

// Explorer shows changed icons at once.
void fileTypesChanged(const Layout &layout)
{
    if (layout.keyPrefix.empty())
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void deleteKeys(const Layout &layout)
{
    std::vector<const wchar_t *> keys{kUninstallKey, kAppKey, kFileTypeKey};
    // Another program may have taken .spae since.
    if (Key(layout.machine, layout.keyPrefix + kFileKey, false).get(nullptr) == kFileType)
        keys.push_back(kFileKey);
    for (const wchar_t *key : keys) {
        HKEY parent = nullptr;
        const std::wstring path = layout.keyPrefix + key;
        const std::size_t slash = path.rfind(L'\\');
        if (RegOpenKeyExW(layout.machine, path.substr(0, slash).c_str(), 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, &parent) ==
            ERROR_SUCCESS) {
            RegDeleteTreeW(parent, path.c_str() + slash + 1);
            RegCloseKey(parent);
        }
    }
}

} // namespace

void log(const std::wstring &line)
{
    wchar_t temp[MAX_PATH + 1];
    if (GetTempPathW(MAX_PATH + 1, temp) == 0)
        return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::wstring text = stamp + line + L"\r\n";
    std::string utf8(text.size() * 3, '\0');
    utf8.resize(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                                             utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr)));
    std::ofstream(fs::path(temp) / L"SpatialAe-Setup.log", std::ios::binary | std::ios::app) << utf8;
}

Layout Layout::standard()
{
    Layout l;
    l.programFiles = knownFolder(FOLDERID_ProgramFiles);
    l.extensions = knownFolder(FOLDERID_ProgramFilesCommonX86) / L"Adobe" / L"CEP" / L"extensions";
    l.startMenu = knownFolder(FOLDERID_CommonPrograms);
    l.adobe = l.programFiles / L"Adobe";
    return l;
}

Layout Layout::test(const fs::path &root)
{
    Layout l;
    l.programFiles = root / L"Program Files";
    l.extensions = root / L"extensions";
    l.startMenu = root / L"Start Menu";
    l.adobe = root / L"Adobe";
    l.machine = HKEY_CURRENT_USER;
    l.keyPrefix = L"Software\\SpatialAeSetupTest\\";
    l.checkProcesses = false;
    return l;
}

std::vector<AfterEffects> findAfterEffects(const Layout &layout)
{
    std::vector<AfterEffects> found;
    std::error_code ec;
    const auto add = [&](int major, fs::path support) {
        if (support.filename().empty())
            support = support.parent_path(); // "...\Support Files\"
        if (major < 24 || !fs::exists(support / L"AfterFX.exe", ec) || !fs::is_directory(support / L"Plug-ins", ec))
            return;
        for (const AfterEffects &a : found)
            if (fs::equivalent(a.support, support, ec))
                return;
        found.push_back({L"After Effects " + std::to_wstring(2000 + major), major, support});
    };
    // Where After Effects says it is, also on another drive.
    const std::wstring adobe = layout.keyPrefix + L"SOFTWARE\\Adobe\\After Effects";
    for (const std::wstring &version : Key(layout.machine, adobe, false).children())
        if (const std::wstring path = Key(layout.machine, adobe + L"\\" + version, false).get(L"InstallPath"); !path.empty())
            add(_wtoi(version.c_str()), path);
    // And the usual place: "Adobe After Effects 2026".
    const std::wstring prefix = L"Adobe After Effects 20";
    for (const auto &entry : fs::directory_iterator(layout.adobe, ec)) {
        const std::wstring name = entry.path().filename().wstring();
        if (name.starts_with(prefix) && name.size() == prefix.size() + 2)
            add(_wtoi(name.c_str() + prefix.size()), entry.path() / L"Support Files");
    }
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.major < b.major; });
    return found;
}

std::wstring installedVersion(const Layout &layout)
{
    std::error_code ec;
    return fs::exists(layout.executable(), ec) ? Key(layout.machine, layout.keyPrefix + kAppKey, false).get(L"Version")
                                               : std::wstring();
}

bool isRunning(const wchar_t *executable)
{
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    bool running = false;
    for (BOOL ok = Process32FirstW(snapshot, &p); ok && !running; ok = Process32NextW(snapshot, &p))
        running = _wcsicmp(p.szExeFile, executable) == 0;
    CloseHandle(snapshot);
    return running;
}

Result install(const Layout &layout, const std::vector<ArchiveFile> &files, const Progress &progress)
{
    try {
        if (const std::wstring why = blockedBy(layout); !why.empty())
            return {false, why};
        const std::vector<AfterEffects> hosts = findAfterEffects(layout);

        // 1. Everything is written beside what it replaces.
        Swap app(layout.app());
        Swap panel(layout.panel());
        std::vector<std::unique_ptr<Swap>> plugins;
        for (const AfterEffects &host : hosts)
            plugins.push_back(std::make_unique<Swap>(host.support / L"Plug-ins" / L"SpatialAe" / kPlugin));

        std::uint64_t total = 1, done = 0, appBytes = 0;
        for (const ArchiveFile &f : files)
            total += f.data.size();
        int shown = -1;
        bool hasApp = false, hasPlugin = false, hasPanel = false;
        for (const ArchiveFile &f : files) {
            const std::size_t slash = f.path.find(L'\\');
            const std::wstring part = f.path.substr(0, slash);
            const std::wstring rest = slash == std::wstring::npos ? L"" : f.path.substr(slash + 1);
            if (part == L"app") {
                writeFile(app.fresh() / rest, f.data.data(), f.data.size());
                appBytes += f.data.size();
                hasApp = hasApp || rest == L"SpatialAe.exe";
            } else if (part == L"cep") {
                writeFile(panel.fresh() / rest, f.data.data(), f.data.size());
                hasPanel = true;
            } else if (part == L"plugin" && rest == kPlugin) {
                for (const auto &p : plugins)
                    writeFile(p->fresh(), f.data.data(), f.data.size());
                hasPlugin = true;
            } else {
                throw Failure{L"The installer holds an unknown file: " + f.path};
            }
            done += f.data.size();
            if (const int percent = static_cast<int>(10 + done * 75 / total); percent != shown)
                progress(shown = percent, L"Copying files");
        }
        if (!hasApp || !hasPlugin || !hasPanel)
            throw Failure{L"The installer is incomplete. Download it again."};
        // The panel's Launch button finds SpatialAe with this (launcher.js).
        const std::wstring exe = layout.executable().wstring();
        std::string utf8(exe.size() * 3, '\0');
        utf8.resize(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, exe.data(), static_cast<int>(exe.size()),
                                                                 utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr)));
        writeFile(panel.fresh() / L"install-path.txt", utf8.data(), utf8.size());

        // 2. Then it is put in place, quickly; a failure undoes all of it.
        progress(88, L"Adding SpatialAe to After Effects");
        app.apply();
        panel.apply();
        for (const auto &p : plugins)
            p->apply();

        const std::wstring version = wide(build::kVersion);
        {
            const Key key(layout.machine, layout.keyPrefix + kAppKey, true);
            key.set(L"InstallPath", layout.app().wstring());
            key.set(L"Executable", exe);
            key.set(L"Version", version);
            const Key entry(layout.machine, layout.keyPrefix + kUninstallKey, true);
            const std::wstring uninstaller = L"\"" + (layout.app() / kUninstaller).wstring() + L"\"";
            entry.set(L"DisplayName", std::wstring(L"SpatialAe"));
            entry.set(L"DisplayVersion", version);
            entry.set(L"DisplayIcon", exe);
            entry.set(L"Publisher", std::wstring(L"SpatialAe"));
            entry.set(L"InstallLocation", layout.app().wstring());
            entry.set(L"UninstallString", uninstaller + L" /uninstall");
            entry.set(L"QuietUninstallString", uninstaller + L" /uninstall /quiet");
            entry.set(L"URLInfoAbout", wide(build::kWebsite));
            entry.set(L"EstimatedSize", static_cast<DWORD>(appBytes / 1024));
            entry.set(L"NoModify", 1);
            entry.set(L"NoRepair", 1);
        }
        registerFileType(layout);
        createShortcut(layout);
        app.keep();
        panel.keep();
        for (const auto &p : plugins)
            p->keep();
        fileTypesChanged(layout);

        progress(100, L"Done");
        log(L"Installed SpatialAe " + version + L" in " + layout.app().wstring() + L" for: " +
            (hosts.empty() ? L"(no After Effects found)" : list(hosts)));
        return {true, hosts.empty() ? L"After Effects 2024 or later was not found. Install it, then run this setup again."
                                    : L"Installed for " + list(hosts) + L"."};
    } catch (const Failure &f) {
        log(L"Installing failed: " + f.message);
        return {false, f.message};
    } catch (const std::exception &e) {
        log(L"Installing failed: " + wide(e.what()));
        return {false, wide(e.what())};
    }
}

Result uninstall(const Layout &layout, const Progress &progress)
{
    try {
        if (const std::wstring why = blockedBy(layout); !why.empty())
            return {false, why};
        progress(20, L"Removing the After Effects plug-in");
        std::error_code ec;
        for (const AfterEffects &host : findAfterEffects(layout)) {
            const fs::path folder = host.support / L"Plug-ins" / L"SpatialAe";
            removeOurs(folder / kPlugin);
            fs::remove(folder, ec); // only if nothing else is in it
        }
        progress(45, L"Removing the After Effects panel");
        removeOurs(layout.panel());
        progress(60, L"Removing SpatialAe");
        removeOurs(layout.startMenu / L"SpatialAe.lnk");
        removeOurs(layout.app());
        deleteKeys(layout);
        fileTypesChanged(layout);
        progress(100, L"Done");
        log(L"Uninstalled SpatialAe.");
        return {true, L"Your camera rigs, shortcuts and settings were kept."};
    } catch (const Failure &f) {
        log(L"Uninstalling failed: " + f.message);
        return {false, f.message};
    } catch (const std::exception &e) {
        log(L"Uninstalling failed: " + wide(e.what()));
        return {false, wide(e.what())};
    }
}

void allowUnsignedPanel(const Layout &layout)
{
    // After Effects 2024 to 2026 use CSXS 11 to 13; later ones, later numbers.
    for (int version = 11; version <= 16; ++version) {
        try {
            Key(layout.user, layout.keyPrefix + L"Software\\Adobe\\CSXS." + std::to_wstring(version), true)
                .set(L"PlayerDebugMode", std::wstring(L"1"));
        } catch (const Failure &f) {
            log(f.message);
        }
    }
}

} // namespace spatialae::setup
