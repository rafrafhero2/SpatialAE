#include "Release.h"

#include "Json.h"
#include "spatialae/BuildInfo.h"

#include <windows.h>

#include <winhttp.h>

#include <algorithm>
#include <cstdlib>

namespace spatialae::setup {

std::wstring thisVersion()
{
    const std::string v = build::kVersion;
    return {v.begin(), v.end()};
}

int compareVersions(const std::wstring &a, const std::wstring &b)
{
    const wchar_t *x = a.c_str(), *y = b.c_str();
    while (*x || *y) {
        wchar_t *endX = nullptr, *endY = nullptr;
        const long m = std::wcstol(x, &endX, 10), n = std::wcstol(y, &endY, 10);
        if (m != n)
            return m < n ? -1 : 1;
        if (endX == x && endY == y) // not numbers
            return 0;
        x = *endX == '.' ? endX + 1 : endX;
        y = *endY == '.' ? endY + 1 : endY;
    }
    return 0;
}

ReleaseCheck readRelease(int httpStatus, const std::string &answer, const std::wstring &version)
{
    if (httpStatus == 404) // nothing released yet
        return {true, {}};
    if (httpStatus != 200)
        return {};
    const auto json = ipc::parseJson(answer, {.maxStringBytes = 1024 * 1024}).value; // the notes may be long
    std::string tag = json ? (*json)["tag_name"].asString() : std::string();
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V'))
        tag.erase(0, 1);
    if (tag.empty() || tag.find_first_not_of("0123456789.") != std::string::npos)
        return {};
    const std::wstring latest(tag.begin(), tag.end());
    return {true, compareVersions(latest, version) > 0 ? latest : std::wstring()};
}

ReleaseCheck checkLatestRelease()
{
    const std::string address = build::kReleasesApi;
    const std::wstring url(address.begin(), address.end());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return {};
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength), path(parts.lpszUrlPath, parts.dwUrlPathLength);

    ReleaseCheck result;
    const HINTERNET session = WinHttpOpen(L"SpatialAe", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (session)
        WinHttpSetTimeouts(session, 5000, 5000, 5000, 10000);
    const HINTERNET connection = session ? WinHttpConnect(session, host.c_str(), parts.nPort, 0) : nullptr;
    const HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, nullptr, nullptr,
                                                              WINHTTP_FLAG_SECURE) : nullptr;
    if (request && WinHttpSendRequest(request, L"Accept: application/vnd.github+json", static_cast<DWORD>(-1), nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
        std::string answer;
        char buffer[8192];
        for (DWORD got = 0; WinHttpReadData(request, buffer, sizeof(buffer), &got) && got > 0 && answer.size() < 4'000'000;)
            answer.append(buffer, got);
        result = readRelease(static_cast<int>(status), answer, thisVersion());
    }
    for (const HINTERNET h : {request, connection, session})
        if (h)
            WinHttpCloseHandle(h);
    return result;
}

} // namespace spatialae::setup
