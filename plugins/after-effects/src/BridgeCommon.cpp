#include "BridgeCommon.h"

#include "PipeConnection.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace spatialae::bridge {

Suites g_suites;

namespace {
std::mutex g_logMutex;
std::wstring g_logPath;
} // namespace

void openLog()
{
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    std::wstring dir = (n > 0 && n <= MAX_PATH) ? std::wstring(temp, n) : std::wstring(L".\\");
    dir += L"SpatialAe";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::lock_guard lock(g_logMutex);
    g_logPath = dir + L"\\ae-bridge.log";
    MoveFileExW(g_logPath.c_str(), (dir + L"\\ae-bridge.previous.log").c_str(), MOVEFILE_REPLACE_EXISTING);
}

void logLine(const std::string &line)
{
    std::lock_guard lock(g_logMutex);
    if (g_logPath.empty())
        return;
    FILE *file = nullptr;
    if (_wfopen_s(&file, g_logPath.c_str(), L"a") != 0 || !file)
        return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(file, "%02u:%02u:%02u.%03u [%5lu] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                 GetCurrentThreadId(), line.c_str());
    std::fclose(file);
}

std::string format(const char *fmt, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    return buffer;
}

void check(const char *call, A_Err err)
{
    if (err != A_Err_NONE)
        throw HostFailure{format("%s failed (A_Err %ld)", call, static_cast<long>(err))};
}

std::string utf8(const A_UTF16Char *text)
{
    if (!text)
        return {};
    const auto *w = reinterpret_cast<const wchar_t *>(text);
    return ipc::win::toUtf8(std::wstring(w));
}

std::string takeString(AEGP_MemHandle handle)
{
    std::string out;
    if (!handle)
        return out;
    void *ptr = nullptr;
    if (g_suites.memory->AEGP_LockMemHandle(handle, &ptr) == A_Err_NONE && ptr) {
        out = utf8(static_cast<const A_UTF16Char *>(ptr));
        g_suites.memory->AEGP_UnlockMemHandle(handle);
    }
    g_suites.memory->AEGP_FreeMemHandle(handle);
    return out;
}

double seconds(const A_Time &t)
{
    return t.scale ? static_cast<double>(t.value) / static_cast<double>(t.scale) : 0.0;
}

QuietErrors::QuietErrors()
{
    if (g_suites.util)
        m_active = g_suites.util->AEGP_StartQuietErrors(&m_state) == A_Err_NONE;
}

QuietErrors::~QuietErrors()
{
    if (m_active)
        g_suites.util->AEGP_EndQuietErrors(FALSE, &m_state);
}

} // namespace spatialae::bridge
