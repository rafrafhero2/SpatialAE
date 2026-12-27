// SpatialAe Bridge: the After Effects side of the SpatialAe <-> After Effects link.
//
// An AEGP that serves the named pipe the SpatialAe application connects to
// (docs/ipc-protocol.md): handshake, identity checks, heartbeats, test
// messages, read-only queries (ae.getProjectInfo, ae.readComp in
// CompReader.cpp) and validated, undoable edits (ae.applyEdits in
// EditWriter.cpp). It changes the project only through ae.applyEdits.
//
// Threading (docs/ae-sdk.md):
// - The pipe runs on its own I/O thread (spatialae::ipc::win::PipeServer). That
//   thread never calls an After Effects API, with one documented exception:
//   AEGP_CauseIdleRoutinesToBeCalled, to wake the main thread.
// - Every other SDK call happens on After Effects' main thread: in the entry
//   point, the idle hook (which answers queued requests) and the death hook.
// - The main thread never waits for the pipe or for SpatialAe.
//
// Log: %TEMP%\SpatialAe\ae-bridge.log, one per After Effects session; the
// previous session's log is kept as ae-bridge.previous.log. A session that
// ends without "bridge stopped" ended without the death hook (crash or kill).

#include "BridgeCommon.h"
#include "CompReader.h"
#include "EditWriter.h"
#include "LayerSnapshot.h"

#include "PipeServer.h"
#include "spatialae/BuildInfo.h"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

extern "C" DllExport AEGP_PluginInitFuncPrototype EntryPointFunc;

using namespace spatialae::bridge;

namespace {

using spatialae::ipc::ErrorCode;
using spatialae::ipc::Json;
namespace ipc = spatialae::ipc;
namespace pipe = spatialae::ipc::win;

// ---------------------------------------------------------------------------
// State. Suites (g_suites) and SDK handles: main thread only.
// ---------------------------------------------------------------------------

SPBasicSuite *g_basic = nullptr;
DWORD g_mainThread = 0;

// Fetched on the main thread; called from the I/O thread (documented as thread-safe).
A_Err (*g_causeIdle)(void) = nullptr;

std::unique_ptr<pipe::PipeServer> g_server;
unsigned long long g_hostRequests = 0;
unsigned long long g_hostErrors = 0;

// ---------------------------------------------------------------------------
// Suites (main thread)
// ---------------------------------------------------------------------------

struct SuiteEntry
{
    const void **suite;
    const char *name;
    int version;
    bool required; // the bridge cannot work without it
};

template <typename T>
const void **slot(const T *&suite)
{
    return reinterpret_cast<const void **>(&suite);
}

std::vector<SuiteEntry> suiteTable()
{
    Suites &s = g_suites;
    return {
        {slot(s.reg), kAEGPRegisterSuite, kAEGPRegisterSuiteVersion5, true},
        {slot(s.util), kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6, true},
        {slot(s.memory), kAEGPMemorySuite, kAEGPMemorySuiteVersion1, true},
        {slot(s.proj), kAEGPProjSuite, kAEGPProjSuiteVersion6, true},
        {slot(s.items), kAEGPItemSuite, kAEGPItemSuiteVersion9, true},
        {slot(s.comps), kAEGPCompSuite, kAEGPCompSuiteVersion12, true},
        {slot(s.layers), kAEGPLayerSuite, kAEGPLayerSuiteVersion9, true},
        // Needed by ae.readComp only; without them that request fails, the link still works.
        {slot(s.streams), kAEGPStreamSuite, kAEGPStreamSuiteVersion6, false},
        {slot(s.dynamic), kAEGPDynamicStreamSuite, kAEGPDynamicStreamSuiteVersion4, false},
        {slot(s.keys), kAEGPKeyframeSuite, kAEGPKeyframeSuiteVersion5, false},
        {slot(s.cameras), kAEGPCameraSuite, kAEGPCameraSuiteVersion2, false},
        {slot(s.lights), kAEGPLightSuite, kAEGPLightSuiteVersion3, false},
        {slot(s.footage), kAEGPFootageSuite, kAEGPFootageSuiteVersion5, false},
        {slot(s.effects), kAEGPEffectSuite, kAEGPEffectSuiteVersion5, false},
        {slot(s.masks), kAEGPMaskSuite, kAEGPMaskSuiteVersion6, false},
        // Needed by ae.renderLayerFrame only.
        {slot(s.layerRender), kAEGPLayerRenderOptionsSuite, kAEGPLayerRenderOptionsSuiteVersion2, false},
        {slot(s.render), kAEGPRenderSuite, kAEGPRenderSuiteVersion5, false},
        {slot(s.world), kAEGPWorldSuite, kAEGPWorldSuiteVersion3, false},
    };
}

// False when a required suite is missing (each missing suite is logged).
bool acquireSuites()
{
    bool ok = true;
    for (const SuiteEntry &e : suiteTable()) {
        const void *p = nullptr;
        const SPErr err = g_basic->AcquireSuite(e.name, e.version, &p);
        *e.suite = err == kSPNoError ? p : nullptr;
        if (!*e.suite) {
            logLine(format("%s suite %s version %d is missing (error %ld)", e.required ? "required" : "optional",
                           e.name, e.version, static_cast<long>(err)));
            ok = ok && !e.required;
        }
    }
    return ok;
}

void releaseSuites()
{
    for (const SuiteEntry &e : suiteTable()) {
        if (*e.suite) {
            g_basic->ReleaseSuite(e.name, e.version);
            *e.suite = nullptr;
        }
    }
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
    AE_CHECK(g_suites.proj->AEGP_GetNumProjects(&projects));
    result.set("open", projects > 0);
    if (projects <= 0)
        return result;

    AEGP_ProjectH project = nullptr;
    AE_CHECK(g_suites.proj->AEGP_GetProjectByIndex(0, &project));
    A_char name[AEGP_MAX_PROJ_NAME_SIZE] = {};
    AE_CHECK(g_suites.proj->AEGP_GetProjectName(project, name));
    AEGP_MemHandle pathHandle = nullptr;
    AE_CHECK(g_suites.proj->AEGP_GetProjectPath(project, &pathHandle));
    A_Boolean dirty = 0;
    AE_CHECK(g_suites.proj->AEGP_ProjectIsDirty(project, &dirty));
    result.set("name", std::string(name)); // AEGP_GetProjectName returns the system code page; ASCII in practice
    result.set("path", takeString(pathHandle));
    result.set("dirty", dirty != 0);

    std::int64_t items = 0;
    std::int64_t comps = 0;
    AEGP_ItemH item = nullptr;
    AE_CHECK(g_suites.items->AEGP_GetFirstProjItem(project, &item));
    while (item) {
        ++items;
        AEGP_ItemType type = AEGP_ItemType_NONE;
        AE_CHECK(g_suites.items->AEGP_GetItemType(item, &type));
        if (type == AEGP_ItemType_COMP)
            ++comps;
        AEGP_ItemH next = nullptr;
        AE_CHECK(g_suites.items->AEGP_GetNextProjItem(project, item, &next));
        item = next;
    }
    result.set("itemCount", items);
    result.set("compCount", comps);

    AEGP_ItemH active = nullptr;
    AE_CHECK(g_suites.items->AEGP_GetActiveItem(&active));
    if (!active) {
        result.set("activeItem", Json());
        return result;
    }
    Json a(Json::Object{});
    AEGP_ItemType type = AEGP_ItemType_NONE;
    AE_CHECK(g_suites.items->AEGP_GetItemType(active, &type));
    AEGP_MemHandle itemName = nullptr;
    AE_CHECK(g_suites.items->AEGP_GetItemName(g_suites.id, active, &itemName));
    a.set("name", takeString(itemName));
    a.set("type", itemTypeName(type));
    A_long id = 0;
    AE_CHECK(g_suites.items->AEGP_GetItemID(active, &id));
    a.set("id", static_cast<std::int64_t>(id));
    if (type == AEGP_ItemType_COMP) {
        AEGP_CompH comp = nullptr;
        AE_CHECK(g_suites.comps->AEGP_GetCompFromItem(active, &comp));
        A_long w = 0, h = 0;
        AE_CHECK(g_suites.items->AEGP_GetItemDimensions(active, &w, &h));
        A_FpLong fps = 0;
        AE_CHECK(g_suites.comps->AEGP_GetCompFramerate(comp, &fps));
        A_Time duration{};
        AE_CHECK(g_suites.items->AEGP_GetItemDuration(active, &duration));
        A_long layers = 0;
        AE_CHECK(g_suites.layers->AEGP_GetCompNumLayers(comp, &layers));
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
        } else if (request.method == ipc::method::kReadComp) {
            if (!g_suites.streams || !g_suites.dynamic || !g_suites.keys)
                throw HostFailure{"this After Effects does not provide the stream suites ae.readComp needs"};
            g_server->respond(request, readComp(request.params));
        } else if (request.method == ipc::method::kCompState) {
            if (!g_suites.streams || !g_suites.dynamic || !g_suites.keys)
                throw HostFailure{"this After Effects does not provide the stream suites ae.compState needs"};
            g_server->respond(request, compState(request.params));
        } else if (request.method == ipc::method::kApplyEdits) {
            if (!g_suites.streams || !g_suites.dynamic || !g_suites.keys)
                throw HostFailure{"this After Effects does not provide the stream suites ae.applyEdits needs"};
            g_server->respond(request, applyEdits(request.params));
        } else if (request.method == ipc::method::kRenderLayerFrame) {
            g_server->respond(request, renderLayerFrame(request.params));
        } else {
            g_server->respondError(request, ErrorCode::UnknownMethod, "no handler for " + request.method);
        }
    } catch (const ParamsError &e) {
        g_server->respondError(request, ErrorCode::InvalidParams, request.method + ": " + e.message);
    } catch (const NotFound &e) {
        g_server->respondError(request, ErrorCode::NotFound, e.message);
    } catch (const Conflict &e) {
        logLine(request.method + ": conflict: " + e.message);
        g_server->respondError(request, ErrorCode::Conflict, e.message);
    } catch (const Rejected &e) {
        logLine(request.method + ": rejected: " + e.message);
        g_server->respondError(request, ErrorCode::Rejected, e.message);
    } catch (const Busy &e) {
        g_server->respondError(request, ErrorCode::HostBusy, e.message);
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
        g_suites.id = aegp_plugin_id;
        g_mainThread = GetCurrentThreadId();
        openLog();
        logLine(format("SpatialAe Bridge %s loaded: AEGP API %ld.%ld, protocol %d", spatialae::build::kVersion,
                       static_cast<long>(major_versionL), static_cast<long>(minor_versionL), ipc::kProtocolVersion));

        if (!g_basic || !acquireSuites()) {
            logLine("bridge inactive: required suites are missing");
            releaseSuites();
            return A_Err_NONE;
        }
        g_causeIdle = g_suites.util->AEGP_CauseIdleRoutinesToBeCalled;

        pipe::PipeServerConfig config;
        config.allowedClientImages = {pipe::kClientImage};
        Json server(Json::Object{});
        server.set("name", ipc::kServerName);
        server.set("version", spatialae::build::kVersion);
        server.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
        // ae.applyEdits ops newer than the first ones, so a client asks only
        // for what this Bridge has (docs/ipc-protocol.md).
        server.set("edits", Json(Json::Array{Json("setKeys"), Json("setWiggle"), Json("extrusion")}));
        config.session.serverInfo = server;
        Json host(Json::Object{});
        host.set("application", "After Effects");
        host.set("version", hostVersion());
        host.set("aegpApiVersion", format("%ld.%ld", static_cast<long>(major_versionL), static_cast<long>(minor_versionL)));
        config.session.hostInfo = host;
        config.session.applicationMethods = {std::string(ipc::method::kHostEcho), std::string(ipc::method::kProjectInfo),
                                             std::string(ipc::method::kReadComp), std::string(ipc::method::kApplyEdits),
                                             std::string(ipc::method::kCompState)};
        if (g_suites.layerRender && g_suites.render && g_suites.world)
            config.session.applicationMethods.insert(std::string(ipc::method::kRenderLayerFrame));
        cleanSnapshots();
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

        A_Err err = g_suites.reg->AEGP_RegisterIdleHook(g_suites.id, &idleHook, nullptr);
        if (err == A_Err_NONE)
            err = g_suites.reg->AEGP_RegisterDeathHook(g_suites.id, &deathHook, nullptr);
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
