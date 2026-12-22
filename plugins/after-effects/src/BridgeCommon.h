#pragma once

// Shared state and helpers of the SpatialAe Bridge AEGP.
//
// Everything here except logging is for After Effects' main thread only:
// suites and SDK handles must not be used from the pipe's I/O thread.

#include "AEConfig.h"
#include "entry.h"

#include "AE_GeneralPlug.h" // also declares the older suite versions (AE_GeneralPlugOld.h)
#include "SPBasic.h"

#include <string>

namespace spatialae::bridge {

// Suites the Bridge acquired at startup. A null pointer means the suite is
// not available; code that needs it must report that, not crash.
struct Suites
{
    AEGP_PluginID id = 0;
    const AEGP_RegisterSuite5 *reg = nullptr;
    const AEGP_UtilitySuite6 *util = nullptr;
    const AEGP_MemorySuite1 *memory = nullptr;
    const AEGP_ProjSuite6 *proj = nullptr;
    const AEGP_ItemSuite9 *items = nullptr;
    const AEGP_CompSuite12 *comps = nullptr;
    const AEGP_LayerSuite9 *layers = nullptr;
    const AEGP_StreamSuite6 *streams = nullptr;
    const AEGP_DynamicStreamSuite4 *dynamic = nullptr;
    const AEGP_KeyframeSuite5 *keys = nullptr;
    const AEGP_CameraSuite2 *cameras = nullptr;
    const AEGP_LightSuite3 *lights = nullptr;
    const AEGP_FootageSuite5 *footage = nullptr;
    const AEGP_EffectSuite5 *effects = nullptr;
    const AEGP_MaskSuite6 *masks = nullptr;
    // ae.renderLayerFrame (layer snapshots for the textured viewport).
    const AEGP_LayerRenderOptionsSuite2 *layerRender = nullptr;
    const AEGP_RenderSuite5 *render = nullptr;
    const AEGP_WorldSuite3 *world = nullptr;
};

// Main thread only.
extern Suites g_suites;

// Request failures, turned into error responses by the request dispatcher.
struct HostFailure // an SDK call failed: host_error
{
    std::string message;
};
struct ParamsError // the request's params are invalid: invalid_params
{
    std::string message;
};
struct NotFound // the requested item does not exist: not_found
{
    std::string message;
};
struct Conflict // the project changed since the client read it: conflict
{
    std::string message;
};
struct Rejected // the change is not allowed: rejected
{
    std::string message;
};
struct Busy // After Effects cannot take a change now (a dialog is open): host_busy
{
    std::string message;
};

std::string format(const char *fmt, ...);
// %TEMP%\SpatialAe\ae-bridge.log; the previous session's log is kept as
// ae-bridge.previous.log. Call once at startup.
void openLog();
void logLine(const std::string &line); // any thread

// Throws HostFailure naming the call when err != A_Err_NONE.
void check(const char *call, A_Err err);
#define AE_CHECK(call) ::spatialae::bridge::check(#call, (call))

std::string utf8(const A_UTF16Char *text);
// Reads and frees a UTF-16 memory handle (null is allowed).
std::string takeString(AEGP_MemHandle handle);
double seconds(const A_Time &t);

// Suppresses After Effects' error dialogs while alive. SDK calls that fail
// on purpose (probing a stream that may not exist) must not show the user an
// error. Nests with AE's own counter.
class QuietErrors
{
public:
    QuietErrors();
    ~QuietErrors();
    QuietErrors(const QuietErrors &) = delete;
    QuietErrors &operator=(const QuietErrors &) = delete;

private:
    AEGP_ErrReportState m_state{};
    bool m_active = false;
};

} // namespace spatialae::bridge
