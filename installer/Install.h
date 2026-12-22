#pragma once

#include "Archive.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// Installs and removes SpatialAe. No window, so that it can be tested in a
// folder of its own.
namespace spatialae::setup {

struct AfterEffects
{
    std::wstring name;             // "After Effects 2026"
    int major = 0;                 // 26
    std::filesystem::path support; // ...\Support Files (AfterFX.exe is in it)
};

// Where everything goes. standard() is this computer; a test has its own.
struct Layout
{
    std::filesystem::path programFiles; // SpatialAe\ goes in here
    std::filesystem::path extensions;   // CEP's folder for all users
    std::filesystem::path startMenu;
    HKEY machine = HKEY_LOCAL_MACHINE;
    HKEY user = HKEY_CURRENT_USER;
    std::wstring keyPrefix;                 // of every key below; empty except in tests
    std::filesystem::path adobe;            // looked through for After Effects
    bool checkProcesses = true;

    static Layout standard();
    static Layout test(const std::filesystem::path &root);

    [[nodiscard]] std::filesystem::path app() const { return programFiles / L"SpatialAe"; }
    [[nodiscard]] std::filesystem::path executable() const { return app() / L"SpatialAe.exe"; }
    [[nodiscard]] std::filesystem::path panel() const { return extensions / L"com.spatialae.cep"; }
};

// After Effects 2024 (24) and later, oldest first.
std::vector<AfterEffects> findAfterEffects(const Layout &layout);

// The installed version ("1.0.0"), or empty.
std::wstring installedVersion(const Layout &layout);

// Whether AfterFX.exe or SpatialAe.exe runs.
bool isRunning(const wchar_t *executable);

struct Result
{
    bool ok = false;
    std::wstring message; // what was done, or why not
};

using Progress = std::function<void(int percent, const std::wstring &what)>;

// Everything or nothing: what was there is put back if a step fails.
Result install(const Layout &layout, const std::vector<ArchiveFile> &files, const Progress &progress);
Result uninstall(const Layout &layout, const Progress &progress);

// CEP loads the panel, which is not signed, only with this setting, which is
// the user's own (so not done by the elevated part).
void allowUnsignedPanel(const Layout &layout);

void log(const std::wstring &line); // %TEMP%\SpatialAe-Setup.log

} // namespace spatialae::setup
