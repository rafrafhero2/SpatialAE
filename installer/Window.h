#pragma once

#include "Install.h"

#include <windows.h>

#include <functional>
#include <string>

namespace spatialae::setup {

enum class Page { Welcome, Working, Done, Failed, ConfirmUninstall, Uninstalled };

struct WindowOptions
{
    Layout layout;
    bool hasPayload = false;
    bool uninstall = false;   // opened to uninstall
    bool update = false;      // started by SpatialAe: install at once, then start it again
    DWORD waitFor = 0;        // the SpatialAe that started the update
    // Runs the work (elevated, unless in a test). Called on a thread of its own.
    std::function<Result(bool uninstall, const Progress &)> run;
};

// Shows the setup window until it is closed. 0, or 1 if the last thing asked for failed.
int runWindow(HINSTANCE instance, WindowOptions options);

} // namespace spatialae::setup
