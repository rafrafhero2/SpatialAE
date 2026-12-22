#pragma once

#include <string>

namespace spatialae::setup {

struct ReleaseCheck
{
    bool reached = false;
    std::wstring newer; // the latest version, when it is newer than this one
};

std::wstring thisVersion();

// Compares "1.2.3" with "1.10"; a missing part is 0.
int compareVersions(const std::wstring &a, const std::wstring &b);

// What GitHub's answer says; an unreadable one counts as not reached.
ReleaseCheck readRelease(int httpStatus, const std::string &answer, const std::wstring &version);

// Asks GitHub for the latest release. Blocks for up to 10 seconds.
ReleaseCheck checkLatestRelease();

} // namespace spatialae::setup
