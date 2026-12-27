// The installer's work (installer/) in a folder and a registry key of its own.
// Plain C++: the installer does not use Qt. Exit code 0 = passed.

#include "Archive.h"
#include "Install.h"
#include "Release.h"

#include <objbase.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace spatialae::setup;

namespace {

int failures = 0;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition); \
            ++failures; \
        } \
    } while (false)

const Progress kQuiet = [](int, const std::wstring &) {};

void put(const fs::path &path, const std::string &text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string get(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string utf8(const std::wstring &s)
{
    char out[1024]{};
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, out, sizeof(out), nullptr, nullptr);
    return out;
}

std::wstring value(const std::wstring &key, const wchar_t *name)
{
    wchar_t text[1024]{};
    DWORD size = sizeof(text);
    return RegGetValueW(HKEY_CURRENT_USER, (L"Software\\SpatialAeSetupTest\\" + key).c_str(), name, RRF_RT_REG_SZ, nullptr, text,
                        &size) == ERROR_SUCCESS ? text : L"";
}

ArchiveFile file(const wchar_t *path, const std::string &text) { return {path, {text.begin(), text.end()}}; }

std::vector<ArchiveFile> files(const std::string &mark)
{
    return {file(L"app\\SpatialAe.exe", "exe " + mark), file(L"app\\qml\\a.qml", "qml " + mark),
            file(L"plugin\\SpatialAe_Bridge.aex", "aex " + mark), file(L"cep\\CSXS\\manifest.xml", "xml " + mark)};
}

void testArchive(const fs::path &root)
{
    put(root / "app" / "a.dll", std::string(300000, 'x'));
    put(root / "app" / "sub" / "empty", "");
    put(root / "cep" / L"\u00e9.js", "js");
    auto packed = packFolder(root);
    CHECK(packed.size() < 5000);
    const auto back = unpack(packed.data(), packed.size());
    CHECK(back.size() == 3 && back[0].path == L"app\\a.dll" && back[0].data.size() == 300000);
    CHECK(back.size() == 3 && back[1].data.empty() && back[2].path == L"cep\\\u00e9.js");
    const auto refused = [](const std::vector<std::uint8_t> &data) {
        try {
            unpack(data.data(), data.size());
            return false;
        } catch (const std::runtime_error &) {
            return true;
        }
    };
    CHECK(refused({}));
    CHECK(refused({packed.begin(), packed.end() - 5}));
    packed[packed.size() / 2] ^= 1;
    CHECK(refused(packed));
}

void testInstall(const fs::path &root)
{
    const Layout layout = Layout::test(root);
    const fs::path ae26 = root / "Adobe" / "Adobe After Effects 2026" / "Support Files";
    const fs::path ae25 = root / L"D drive \u00e9" / "AE" / "Support Files"; // only the registry knows it
    const fs::path ae23 = root / "Adobe" / "Adobe After Effects 2023" / "Support Files";
    for (const fs::path &ae : {ae26, ae25, ae23}) {
        put(ae / "AfterFX.exe", "");
        put(ae / "Plug-ins" / "Other" / "other.aex", "other");
    }
    fs::create_directories(root / "Adobe" / "Adobe After Effects 2024" / "Support Files"); // left over, no program
    for (const auto &[version, path] : {std::pair{L"25.0", ae25}, std::pair{L"26.0", ae26}}) {
        const std::wstring text = path.wstring() + L"\\";
        RegSetKeyValueW(HKEY_CURRENT_USER, (std::wstring(L"Software\\SpatialAeSetupTest\\SOFTWARE\\Adobe\\After Effects\\") + version).c_str(),
                        L"InstallPath", REG_SZ, text.c_str(), static_cast<DWORD>((text.size() + 1) * 2));
    }
    const auto found = findAfterEffects(layout);
    CHECK(found.size() == 2 && found[0].name == L"After Effects 2025" && found[1].name == L"After Effects 2026");
    CHECK(installedVersion(layout).empty());

    Result r = install(layout, files("1"), kQuiet);
    CHECK(r.ok);
    CHECK(r.message == L"Installed for After Effects 2025 and After Effects 2026.");
    const fs::path app = root / "Program Files" / "SpatialAe", panel = root / "extensions" / "com.spatialae.cep";
    CHECK(get(app / "SpatialAe.exe") == "exe 1" && get(app / "qml" / "a.qml") == "qml 1");
    for (const fs::path &ae : {ae26, ae25})
        CHECK(get(ae / "Plug-ins" / "SpatialAe" / "SpatialAe_Bridge.aex") == "aex 1");
    CHECK(!fs::exists(ae23 / "Plug-ins" / "SpatialAe"));
    CHECK(get(panel / "CSXS" / "manifest.xml") == "xml 1");
    CHECK(get(panel / "install-path.txt") == utf8((app / "SpatialAe.exe").wstring()));
    CHECK(fs::exists(root / "Start Menu" / "SpatialAe.lnk"));
    CHECK(installedVersion(layout) == thisVersion());
    CHECK(value(L"Software\\SpatialAe", L"Executable") == (app / "SpatialAe.exe").wstring());
    const std::wstring entry = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SpatialAe";
    CHECK(value(entry, L"DisplayName") == L"SpatialAe");
    // .spae files: the icon, and what opens them.
    const std::wstring exe = L"\"" + (app / "SpatialAe.exe").wstring() + L"\"";
    CHECK(value(L"Software\\Classes\\.spae", nullptr) == L"SpatialAe.RigPreset");
    CHECK(value(L"Software\\Classes\\SpatialAe.RigPreset\\DefaultIcon", nullptr) == exe + L",0");
    CHECK(value(L"Software\\Classes\\SpatialAe.RigPreset\\shell\\open\\command", nullptr) == exe + L" \"%1\"");
    CHECK(value(entry, L"UninstallString") == L"\"" + (app / "Uninstall SpatialAe.exe").wstring() + L"\" /uninstall");
    allowUnsignedPanel(layout);
    for (const wchar_t *csxs : {L"11", L"12", L"13"})
        CHECK(value(std::wstring(L"Software\\Adobe\\CSXS.") + csxs, L"PlayerDebugMode") == L"1");

    // An update replaces everything, also what the new version no longer has.
    put(app / "old.dll", "old");
    put(panel / "build-dir.txt", "old");
    CHECK(install(layout, files("2"), kQuiet).ok);
    CHECK(get(app / "SpatialAe.exe") == "exe 2" && !fs::exists(app / "old.dll") && !fs::exists(panel / "build-dir.txt"));

    // A plug-in that cannot be replaced (After Effects holds it): all stays as it was.
    {
        const fs::path held = ae26 / "Plug-ins" / "SpatialAe" / "SpatialAe_Bridge.aex";
        const HANDLE h = CreateFileW(held.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        r = install(layout, files("3"), kQuiet);
        CloseHandle(h);
        CHECK(!r.ok && r.message.find(L"SpatialAe_Bridge.aex") != std::wstring::npos);
        CHECK(get(app / "SpatialAe.exe") == "exe 2" && get(panel / "CSXS" / "manifest.xml") == "xml 2");
        CHECK(get(ae25 / "Plug-ins" / "SpatialAe" / "SpatialAe_Bridge.aex") == "aex 2" && get(held) == "aex 2");
    }
    // An incomplete or foreign archive changes nothing.
    CHECK(!install(layout, {file(L"app\\SpatialAe.exe", "x")}, kQuiet).ok);
    auto odd = files("4");
    odd.push_back(file(L"windows\\x.dll", "x"));
    CHECK(!install(layout, odd, kQuiet).ok);
    CHECK(get(app / "SpatialAe.exe") == "exe 2");
    for (const auto &e : fs::recursive_directory_iterator(root))
        CHECK(e.path().extension() != L".new" && e.path().extension() != L".old");

    // Uninstalling removes what is ours and nothing else.
    put(ae25 / "Plug-ins" / "SpatialAe" / "mine.txt", "the user's");
    CHECK(uninstall(layout, kQuiet).ok);
    CHECK(!fs::exists(app) && !fs::exists(panel) && !fs::exists(root / "Start Menu" / "SpatialAe.lnk"));
    CHECK(!fs::exists(ae26 / "Plug-ins" / "SpatialAe") && get(ae26 / "Plug-ins" / "Other" / "other.aex") == "other");
    CHECK(get(ae25 / "Plug-ins" / "SpatialAe" / "mine.txt") == "the user's");
    CHECK(!fs::exists(ae25 / "Plug-ins" / "SpatialAe" / "SpatialAe_Bridge.aex"));
    CHECK(value(L"Software\\Classes\\.spae", nullptr).empty());
    CHECK(value(L"Software\\Classes\\SpatialAe.RigPreset\\DefaultIcon", nullptr).empty());
    CHECK(value(entry, L"DisplayName").empty() && value(L"Software\\SpatialAe", L"Executable").empty());
    CHECK(uninstall(layout, kQuiet).ok); // again: nothing to do

    // Without After Effects the app still installs, and says so.
    fs::remove_all(root / "Adobe");
    fs::remove_all(root / L"D drive \u00e9");
    r = install(layout, files("5"), kQuiet);
    CHECK(r.ok && r.message.find(L"was not found") != std::wstring::npos);
}

void testRelease()
{
    CHECK(compareVersions(L"1.0.0", L"1.0") == 0 && compareVersions(L"1.10.0", L"1.9.9") > 0 && compareVersions(L"0.9", L"1") < 0);
    CHECK(readRelease(200, "{\"tag_name\":\"v1.2.0\"}", L"1.1.0").newer == L"1.2.0");
    ReleaseCheck r = readRelease(200, "{\"tag_name\":\"v1.1.0\"}", L"1.1.0");
    CHECK(r.reached && r.newer.empty());
    r = readRelease(404, "", L"1.1.0");
    CHECK(r.reached && r.newer.empty());
    CHECK(!readRelease(403, "{}", L"1").reached && !readRelease(200, "<html>", L"1").reached && !readRelease(0, "", L"1").reached);
}

} // namespace

int main()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\SpatialAeSetupTest");
    const fs::path root = fs::temp_directory_path() / (L"SpatialAe setup test " + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(root);
    try {
        testArchive(root / "archive");
        testInstall(root / "computer");
        testRelease();
    } catch (const std::exception &e) {
        std::printf("FAIL exception: %s\n", e.what());
        ++failures;
    }
    std::error_code ec;
    fs::remove_all(root, ec);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\SpatialAeSetupTest");
    std::printf(failures ? "%d failures\n" : "PASS\n", failures);
    return failures ? 1 : 0;
}
