// RAF 3D Bridge: the After Effects side of the RAF 3D <-> After Effects link.
//
// An AEGP that serves the named pipe the RAF 3D application connects to
// (docs/ipc-protocol.md). This first version carries the connection itself:
// handshake, identity checks, heartbeats, test messages and one read-only
// query (ae.getProjectInfo). It does not change the project.
//
// Threading (docs/ae-sdk.md):
// - The pipe runs on its own I/O thread (raf3d::ipc::win::PipeServer). That
//   thread never calls an After Effects API, with one documented exception:
//   AEGP_CauseIdleRoutinesToBeCalled, to wake the main thread.
// - Every other SDK call happens on After Effects' main thread: in the entry
//   point, the idle hook (which answers queued requests) and the death hook.
// - The main thread never waits for the pipe or for RAF 3D.
//
// Log: %TEMP%\RAF3D\ae-bridge.log, one per After Effects session; the
// previous session's log is kept as ae-bridge.previous.log. A session that
// ends without "bridge stopped" ended without the death hook (crash or kill).

#include "AEConfig.h"
#include "entry.h"

#include "AE_GeneralPlug.h"
#include "SPBasic.h"

#include "PipeServer.h"
#include "raf3d/BuildInfo.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

extern "C" DllExport AEGP_PluginInitFuncPrototype EntryPointFunc;

namespace {

using raf3d::ipc::ErrorCode;
using raf3d::ipc::Json;
namespace ipc = raf3d::ipc;
namespace pipe = raf3d::ipc::win;

// ---------------------------------------------------------------------------
// State. Suites and SDK handles: main thread only.
// ---------------------------------------------------------------------------

SPBasicSuite *g_basic = nullptr;
AEGP_PluginID g_id = 0;
DWORD g_mainThread = 0;

const AEGP_RegisterSuite5 *g_register = nullptr;
const AEGP_UtilitySuite6 *g_util = nullptr;
const AEGP_MemorySuite1 *g_memory = nullptr;
const AEGP_ProjSuite6 *g_proj = nullptr;
const AEGP_ItemSuite9 *g_items = nullptr;
const AEGP_CompSuite12 *g_comps = nullptr;
const AEGP_LayerSuite9 *g_layers = nullptr;

// Fetched on the main thread; called from the I/O thread (documented as thread-safe).
A_Err (*g_causeIdle)(void) = nullptr;

std::unique_ptr<pipe::PipeServer> g_server;
unsigned long long g_hostRequests = 0;
unsigned long long g_hostErrors = 0;

// ---------------------------------------------------------------------------
// Logging (any thread)
// ---------------------------------------------------------------------------

std::mutex g_logMutex;
std::wstring g_logPath;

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

void openLog()
{
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    std::wstring dir = (n > 0 && n <= MAX_PATH) ? std::wstring(temp, n) : std::wstring(L".\\");
    dir += L"RAF3D";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::lock_guard lock(g_logMutex);
    g_logPath = dir + L"\\ae-bridge.log";
    MoveFileExW(g_logPath.c_str(), (dir + L"\\ae-bridge.previous.log").c_str(), MOVEFILE_REPLACE_EXISTING);
}

// ---------------------------------------------------------------------------
// Helpers (main thread)
// ---------------------------------------------------------------------------

template <typename T>
bool acquire(const char *name, int version, const T *&suite)
{
    const void *p = nullptr;
    const SPErr err = g_basic->AcquireSuite(name, version, &p);
    suite = err == kSPNoError ? static_cast<const T *>(p) : nullptr;
    if (!suite)
        logLine(format("required suite %s version %d is missing (error %ld)", name, version, static_cast<long>(err)));
    return suite != nullptr;
}

void releaseSuites()
{
    struct Entry
    {
        const void *&suite;
        const char *name;
        int version;
    };
    const Entry entries[] = {
        {reinterpret_cast<const void *&>(g_register), kAEGPRegisterSuite, kAEGPRegisterSuiteVersion5},
        {reinterpret_cast<const void *&>(g_util), kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6},
        {reinterpret_cast<const void *&>(g_memory), kAEGPMemorySuite, kAEGPMemorySuiteVersion1},
        {reinterpret_cast<const void *&>(g_proj), kAEGPProjSuite, kAEGPProjSuiteVersion6},
        {reinterpret_cast<const void *&>(g_items), kAEGPItemSuite, kAEGPItemSuiteVersion9},
        {reinterpret_cast<const void *&>(g_comps), kAEGPCompSuite, kAEGPCompSuiteVersion12},
        {reinterpret_cast<const void *&>(g_layers), kAEGPLayerSuite, kAEGPLayerSuiteVersion9},
    };
    for (const Entry &e : entries) {
        if (e.suite) {
            g_basic->ReleaseSuite(e.name, e.version);
            e.suite = nullptr;
        }
    }
}

std::string utf8(const A_UTF16Char *text)
{
    if (!text)
        return {};
    const auto *w = reinterpret_cast<const wchar_t *>(text);
    return pipe::toUtf8(std::wstring(w));
}

// Reads and frees a UTF-16 memory handle.
std::string takeString(AEGP_MemHandle handle)
{
    std::string out;
    if (!handle)
        return out;
    void *ptr = nullptr;
    if (g_memory->AEGP_LockMemHandle(handle, &ptr) == A_Err_NONE && ptr) {
        out = utf8(static_cast<const A_UTF16Char *>(ptr));
        g_memory->AEGP_UnlockMemHandle(handle);
    }
    g_memory->AEGP_FreeMemHandle(handle);
    return out;
}

// File version of the host executable, e.g. "26.3.0.25".
std::string hostVersion()
{
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path, &ignored);
    if (size == 0)
        return "unknown";
    std::string data(size, '\0');
    VS_FIXEDFILEINFO *info = nullptr;
    UINT len = 0;
    if (!GetFileVersionInfoW(path, 0, size, data.data()) ||
        !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&info), &len) || !info)
        return "unknown";
    return format("%u.%u.%u.%u", HIWORD(info->dwProductVersionMS), LOWORD(info->dwProductVersionMS),
                  HIWORD(info->dwProductVersionLS), LOWORD(info->dwProductVersionLS));
}

// An SDK call failed: the message for a host_error response.
struct HostFailure
{
    std::string message;
};

void check(const char *call, A_Err err)
{
    if (err != A_Err_NONE)
        throw HostFailure{format("%s failed (A_Err %ld)", call, static_cast<long>(err))};
}
#define AE_CHECK(call) check(#call, (call))

double seconds(const A_Time &t)
{
    return t.scale ? static_cast<double>(t.value) / static_cast<double>(t.scale) : 0.0;
}

const char *itemTypeName(AEGP_ItemType type)
{
    switch (type) {
    case AEGP_ItemType_FOLDER: return "folder";
    case AEGP_ItemType_COMP: return "composition";
    case AEGP_ItemType_FOOTAGE: return "footage";
    default: return "other";
    }
}

// ---------------------------------------------------------------------------
// Host requests (main thread)
// ---------------------------------------------------------------------------

Json projectInfo()
{
    Json result(Json::Object{});
    A_long projects = 0;
    AE_CHECK(g_proj->AEGP_GetNumProjects(&projects));
    result.set("open", projects > 0);
    if (projects <= 0)
        return result;

    AEGP_ProjectH project = nullptr;
    AE_CHECK(g_proj->AEGP_GetProjectByIndex(0, &project));
    A_char name[AEGP_MAX_PROJ_NAME_SIZE] = {};
    AE_CHECK(g_proj->AEGP_GetProjectName(project, name));
    AEGP_MemHandle pathHandle = nullptr;
    AE_CHECK(g_proj->AEGP_GetProjectPath(project, &pathHandle));
    A_Boolean dirty = 0;
    AE_CHECK(g_proj->AEGP_ProjectIsDirty(project, &dirty));
    result.set("name", std::string(name)); // AEGP_GetProjectName returns the system code page; ASCII in practice
    result.set("path", takeString(pathHandle));
    result.set("dirty", dirty != 0);

    std::int64_t items = 0;
    std::int64_t comps = 0;
    AEGP_ItemH item = nullptr;
    AE_CHECK(g_items->AEGP_GetFirstProjItem(project, &item));
    while (item) {
        ++items;
        AEGP_ItemType type = AEGP_ItemType_NONE;
        AE_CHECK(g_items->AEGP_GetItemType(item, &type));
        if (type == AEGP_ItemType_COMP)
            ++comps;
        AEGP_ItemH next = nullptr;
        AE_CHECK(g_items->AEGP_GetNextProjItem(project, item, &next));
        item = next;
    }
    result.set("itemCount", items);
    result.set("compCount", comps);

    AEGP_ItemH active = nullptr;
    AE_CHECK(g_items->AEGP_GetActiveItem(&active));
    if (!active) {
        result.set("activeItem", Json());
        return result;
    }
    Json a(Json::Object{});
    AEGP_ItemType type = AEGP_ItemType_NONE;
    AE_CHECK(g_items->AEGP_GetItemType(active, &type));
    AEGP_MemHandle itemName = nullptr;
    AE_CHECK(g_items->AEGP_GetItemName(g_id, active, &itemName));
    a.set("name", takeString(itemName));
    a.set("type", itemTypeName(type));
    A_long id = 0;
    AE_CHECK(g_items->AEGP_GetItemID(active, &id));
    a.set("id", static_cast<std::int64_t>(id));
    if (type == AEGP_ItemType_COMP) {
        AEGP_CompH comp = nullptr;
        AE_CHECK(g_comps->AEGP_GetCompFromItem(active, &comp));
        A_long w = 0, h = 0;
        AE_CHECK(g_items->AEGP_GetItemDimensions(active, &w, &h));
        A_FpLong fps = 0;
        AE_CHECK(g_comps->AEGP_GetCompFramerate(comp, &fps));
        A_Time duration{};
        AE_CHECK(g_items->AEGP_GetItemDuration(active, &duration));
        A_long layers = 0;
        AE_CHECK(g_layers->AEGP_GetCompNumLayers(comp, &layers));
        a.set("width", static_cast<std::int64_t>(w));
        a.set("height", static_cast<std::int64_t>(h));
        a.set("frameRate", fps);
        a.set("durationSeconds", seconds(duration));
        a.set("layerCount", static_cast<std::int64_t>(layers));
    }
    result.set("activeItem", a);
    return result;
}

void handle(const pipe::HostRequest &request)
{
    ++g_hostRequests;
    try {
        if (request.method == ipc::method::kHostEcho) {
            Json result(Json::Object{});
            result.set("params", request.params);
            result.set("mainThread", GetCurrentThreadId() == g_mainThread);
            g_server->respond(request, std::move(result));
        } else if (request.method == ipc::method::kProjectInfo) {
            g_server->respond(request, projectInfo());
        } else {
            g_server->respondError(request, ErrorCode::UnknownMethod, "no handler for " + request.method);
        }
    } catch (const HostFailure &f) {
        ++g_hostErrors;
        logLine(request.method + ": " + f.message);
        g_server->respondError(request, ErrorCode::HostError, f.message);
    } catch (const std::exception &e) {
        ++g_hostErrors;
        logLine(request.method + ": exception: " + e.what());
        g_server->respondError(request, ErrorCode::HostError, std::string("internal error: ") + e.what());
    }
}

// ---------------------------------------------------------------------------
// Hooks (main thread)
// ---------------------------------------------------------------------------

A_Err idleHook(AEGP_GlobalRefcon, AEGP_IdleRefcon, A_long *)
{
    if (!g_server)
        return A_Err_NONE;
    // takeHostRequests() only takes a short lock; it never waits for the pipe.
    for (const pipe::HostRequest &request : g_server->takeHostRequests())
        handle(request);
    return A_Err_NONE;
}

A_Err deathHook(AEGP_GlobalRefcon, AEGP_DeathRefcon)
{
    if (g_server) {
        logLine(format("After Effects is quitting: %llu host requests (%llu failed), %llu client connections",
                       g_hostRequests, g_hostErrors, static_cast<unsigned long long>(g_server->connectionCount())));
        g_server->stop("After Effects is quitting", 2000);
        g_server.reset();
    }
    releaseSuites();
    logLine("bridge stopped");
    return A_Err_NONE;
}

} // namespace

A_Err EntryPointFunc(struct SPBasicSuite *pica_basicP, A_long major_versionL, A_long minor_versionL,
                     AEGP_PluginID aegp_plugin_id, AEGP_GlobalRefcon * /*global_refconP*/)
{
    // Never fail After Effects' launch: problems are logged and the bridge
    // stays inactive.
    try {
        g_basic = pica_basicP;
        g_id = aegp_plugin_id;
        g_mainThread = GetCurrentThreadId();
        openLog();
        logLine(format("RAF 3D Bridge %s loaded: AEGP API %ld.%ld, protocol %d", raf3d::build::kVersion,
                       static_cast<long>(major_versionL), static_cast<long>(minor_versionL), ipc::kProtocolVersion));

        bool suites = g_basic != nullptr;
        suites = suites && acquire(kAEGPRegisterSuite, kAEGPRegisterSuiteVersion5, g_register);
        suites = suites && acquire(kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6, g_util);
        suites = suites && acquire(kAEGPMemorySuite, kAEGPMemorySuiteVersion1, g_memory);
        suites = suites && acquire(kAEGPProjSuite, kAEGPProjSuiteVersion6, g_proj);
        suites = suites && acquire(kAEGPItemSuite, kAEGPItemSuiteVersion9, g_items);
        suites = suites && acquire(kAEGPCompSuite, kAEGPCompSuiteVersion12, g_comps);
        suites = suites && acquire(kAEGPLayerSuite, kAEGPLayerSuiteVersion9, g_layers);
        if (!suites) {
            logLine("bridge inactive: required suites are missing");
            releaseSuites();
            return A_Err_NONE;
        }
        g_causeIdle = g_util->AEGP_CauseIdleRoutinesToBeCalled;

        pipe::PipeServerConfig config;
        config.allowedClientImages = {pipe::kClientImage};
        Json server(Json::Object{});
        server.set("name", ipc::kServerName);
        server.set("version", raf3d::build::kVersion);
        server.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
        config.session.serverInfo = server;
        Json host(Json::Object{});
        host.set("application", "After Effects");
        host.set("version", hostVersion());
        host.set("aegpApiVersion", format("%ld.%ld", static_cast<long>(major_versionL), static_cast<long>(minor_versionL)));
        config.session.hostInfo = host;
        config.session.applicationMethods = {std::string(ipc::method::kHostEcho), std::string(ipc::method::kProjectInfo)};
        config.session.validateClient = [](const Json &hello) -> std::string {
            if (hello["client"]["name"].asString() != ipc::kClientName)
                return "unexpected client name \"" + hello["client"]["name"].asString() + "\"";
            return {};
        };
        config.wakeHost = [] {
            if (g_causeIdle)
                g_causeIdle();
        };
        config.log = [](const std::string &line) { logLine(line); };

        auto server_ = std::make_unique<pipe::PipeServer>(std::move(config));
        std::string error;
        if (!server_->start(error)) {
            logLine("bridge inactive: " + error);
            releaseSuites();
            return A_Err_NONE;
        }
        g_server = std::move(server_);

        A_Err err = g_register->AEGP_RegisterIdleHook(g_id, &idleHook, nullptr);
        if (err == A_Err_NONE)
            err = g_register->AEGP_RegisterDeathHook(g_id, &deathHook, nullptr);
        if (err != A_Err_NONE) {
            logLine(format("hook registration failed (A_Err %ld); bridge inactive", static_cast<long>(err)));
            g_server->stop("hook registration failed", 2000);
            g_server.reset();
            releaseSuites();
            return A_Err_NONE;
        }
        logLine("bridge ready; host " + host["version"].asString());
    } catch (const std::exception &e) {
        logLine(std::string("bridge inactive: exception at startup: ") + e.what());
    }
    return A_Err_NONE;
}
