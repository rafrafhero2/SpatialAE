// SpatialAe integration proof of concept: an After Effects general plug-in
// (AEGP) that checks which parts of the native integration work in the
// running After Effects. It is a test tool, not the integration.
//
// At launch it adds "SpatialAe Integration Probe" to the Window menu and
// registers command, update-menu, idle and death hooks. A run starts from the
// menu item, or from the idle hook when %TEMP%\SpatialAe\poc-run.trigger exists
// (contents "full" or "read"; the file is deleted when read).
//
// "full" runs need an untitled project. They create a scratch comp, read and
// write transforms, keyframes, interpolation, separated dimensions,
// expressions and parenting, each write in its own named undo group. "read"
// runs only list the project. Everything is logged with PASS / FAIL lines to
// %TEMP%\SpatialAe\aegp-poc.txt.
//
// Every SDK call happens on After Effects' main thread (entry point and
// hooks). The only call made from another thread is
// AEGP_CauseIdleRoutinesToBeCalled, which the SDK documents as thread-safe.

#include "AEConfig.h"
#include "entry.h"

#include "AE_GeneralPlug.h" // also declares the older suite versions (AE_GeneralPlugOld.h)
#include "SPBasic.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

extern "C" DllExport AEGP_PluginInitFuncPrototype EntryPointFunc;

namespace {

// ---------------------------------------------------------------------------
// State (main thread only, except the atomics)
// ---------------------------------------------------------------------------

SPBasicSuite *g_basic = nullptr;
AEGP_PluginID g_id = 0;
AEGP_Command g_command = 0;
DWORD g_mainThread = 0;

const AEGP_RegisterSuite5 *g_register = nullptr;
const AEGP_CommandSuite1 *g_commands = nullptr;
const AEGP_UtilitySuite6 *g_util = nullptr;
const AEGP_MemorySuite1 *g_memory = nullptr;
const AEGP_ProjSuite6 *g_proj = nullptr;
const AEGP_ItemSuite9 *g_items = nullptr;
const AEGP_CompSuite12 *g_comps = nullptr;
const AEGP_LayerSuite9 *g_layers = nullptr;
const AEGP_StreamSuite6 *g_streams = nullptr;
const AEGP_DynamicStreamSuite4 *g_dynamic = nullptr;
const AEGP_KeyframeSuite5 *g_keys = nullptr;
const AEGP_CameraSuite2 *g_cameras = nullptr;
const AEGP_LightSuite3 *g_lights = nullptr;

// Fetched on the main thread, called from a worker thread (documented as safe).
A_Err (*g_causeIdle)(void) = nullptr;

std::atomic<bool> g_wakeRequested{false};
std::atomic<DWORD> g_wakeThread{0};
std::chrono::steady_clock::time_point g_wakeSent;

int g_runs = 0;
int g_pass = 0;
int g_fail = 0;
unsigned long long g_idleCalls = 0;
unsigned long long g_lastPoll = 0;
unsigned long long g_commandCalls = 0;
std::vector<AEGP_Command> g_commandsSeen;
bool g_menuUpdateLogged = false;

struct ProjectSnapshot
{
    bool valid = false;
    bool dirty = false;
    int items = 0;
    int layers = 0;
    std::string name;
};
ProjectSnapshot g_lastSnapshot;

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

std::wstring tempDir()
{
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    std::wstring dir = (n > 0 && n <= MAX_PATH) ? std::wstring(temp, n) : std::wstring(L".\\");
    dir += L"SpatialAe";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

void logLine(const char *format, ...)
{
    FILE *file = nullptr;
    if (_wfopen_s(&file, (tempDir() + L"\\aegp-poc.txt").c_str(), L"a") != 0 || !file)
        return;
    va_list args;
    va_start(args, format);
    std::vfprintf(file, format, args);
    va_end(args);
    std::fputc('\n', file);
    std::fclose(file);
}

bool ok(const char *what, A_Err err)
{
    if (err != A_Err_NONE) {
        logLine("  ERROR %s -> A_Err %ld", what, static_cast<long>(err));
        return false;
    }
    return true;
}
#define CALL(expr) ok(#expr, (expr))

void check(bool condition, const char *what, const std::string &detail = {})
{
    (condition ? g_pass : g_fail)++;
    logLine("%s  %s%s%s", condition ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
}

std::string fmt(const char *format, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}

std::string utf8(const A_UTF16Char *text)
{
    if (!text)
        return {};
    const auto *w = reinterpret_cast<const wchar_t *>(text);
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1)
        return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
}

// Reads and frees a UTF-16 memory handle returned by AE.
std::string takeString(AEGP_MemHandle handle)
{
    if (!handle)
        return {};
    std::string out;
    void *ptr = nullptr;
    if (CALL(g_memory->AEGP_LockMemHandle(handle, &ptr))) {
        out = utf8(static_cast<const A_UTF16Char *>(ptr));
        g_memory->AEGP_UnlockMemHandle(handle);
    }
    g_memory->AEGP_FreeMemHandle(handle);
    return out;
}

const A_UTF16Char *u16(const char16_t *text)
{
    return reinterpret_cast<const A_UTF16Char *>(text);
}

A_Time frames(A_long n) // at the scratch comp's 30 fps
{
    return A_Time{n, 30};
}

double seconds(const A_Time &t)
{
    return t.scale ? static_cast<double>(t.value) / static_cast<double>(t.scale) : NAN;
}

bool approx(double a, double b, double tolerance = 1e-6)
{
    return std::abs(a - b) <= tolerance;
}

const char *interpName(AEGP_KeyframeInterpolationType t)
{
    switch (t) {
    case AEGP_KeyInterp_NONE: return "none";
    case AEGP_KeyInterp_LINEAR: return "linear";
    case AEGP_KeyInterp_BEZIER: return "bezier";
    case AEGP_KeyInterp_HOLD: return "hold";
    default: return "?";
    }
}

const char *objectTypeName(AEGP_ObjectType t)
{
    switch (t) {
    case AEGP_ObjectType_AV: return "av";
    case AEGP_ObjectType_LIGHT: return "light";
    case AEGP_ObjectType_CAMERA: return "camera";
    case AEGP_ObjectType_TEXT: return "text";
    case AEGP_ObjectType_VECTOR: return "vector";
    case AEGP_ObjectType_3D_MODEL: return "3d-model";
    case AEGP_ObjectType_3D_PARAMETRIC_MESH: return "3d-parametric-mesh";
    default: return "other";
    }
}

// ---------------------------------------------------------------------------
// Suites
// ---------------------------------------------------------------------------

template <typename T>
bool acquire(const char *name, int version, const T *&suite)
{
    const void *p = nullptr;
    const SPErr err = g_basic->AcquireSuite(name, version, &p);
    suite = static_cast<const T *>(p);
    logLine("suite %-28s v%-3d %s", name, version, (err == kSPNoError && p) ? "OK" : "MISSING");
    return err == kSPNoError && p;
}

bool acquireAll()
{
    bool all = true;
    all &= acquire(kAEGPRegisterSuite, kAEGPRegisterSuiteVersion5, g_register);
    all &= acquire(kAEGPCommandSuite, kAEGPCommandSuiteVersion1, g_commands);
    all &= acquire(kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6, g_util);
    all &= acquire(kAEGPMemorySuite, kAEGPMemorySuiteVersion1, g_memory);
    all &= acquire(kAEGPProjSuite, kAEGPProjSuiteVersion6, g_proj);
    all &= acquire(kAEGPItemSuite, kAEGPItemSuiteVersion9, g_items);
    all &= acquire(kAEGPCompSuite, kAEGPCompSuiteVersion12, g_comps);
    all &= acquire(kAEGPLayerSuite, kAEGPLayerSuiteVersion9, g_layers);
    all &= acquire(kAEGPStreamSuite, kAEGPStreamSuiteVersion6, g_streams);
    all &= acquire(kAEGPDynamicStreamSuite, kAEGPDynamicStreamSuiteVersion4, g_dynamic);
    all &= acquire(kAEGPKeyframeSuite, kAEGPKeyframeSuiteVersion5, g_keys);
    all &= acquire(kAEGPCameraSuite, kAEGPCameraSuiteVersion2, g_cameras);
    all &= acquire(kAEGPLightSuite, kAEGPLightSuiteVersion3, g_lights);
    return all;
}
// Suites stay acquired for the session: AEGPs are never unloaded.

// ---------------------------------------------------------------------------
// Project access
// ---------------------------------------------------------------------------

AEGP_ProjectH project()
{
    AEGP_ProjectH p = nullptr;
    CALL(g_proj->AEGP_GetProjectByIndex(0, &p));
    return p;
}

std::vector<AEGP_ItemH> projectItems(AEGP_ProjectH p)
{
    std::vector<AEGP_ItemH> items;
    AEGP_ItemH item = nullptr;
    if (!p || g_items->AEGP_GetFirstProjItem(p, &item) != A_Err_NONE)
        return items;
    while (item) {
        items.push_back(item);
        AEGP_ItemH next = nullptr;
        if (g_items->AEGP_GetNextProjItem(p, item, &next) != A_Err_NONE)
            break;
        item = next;
    }
    return items;
}

ProjectSnapshot snapshot()
{
    ProjectSnapshot s;
    AEGP_ProjectH p = nullptr;
    if (g_proj->AEGP_GetProjectByIndex(0, &p) != A_Err_NONE || !p)
        return s;
    s.valid = true;
    A_Boolean dirty = 0;
    g_proj->AEGP_ProjectIsDirty(p, &dirty);
    s.dirty = dirty != 0;
    A_char name[AEGP_MAX_PROJ_NAME_SIZE] = {};
    g_proj->AEGP_GetProjectName(p, name);
    s.name = name;
    for (AEGP_ItemH item : projectItems(p)) {
        ++s.items;
        AEGP_ItemType type = AEGP_ItemType_NONE;
        g_items->AEGP_GetItemType(item, &type);
        AEGP_CompH comp = nullptr;
        if (type == AEGP_ItemType_COMP && g_comps->AEGP_GetCompFromItem(item, &comp) == A_Err_NONE) {
            A_long n = 0;
            g_layers->AEGP_GetCompNumLayers(comp, &n);
            s.layers += n;
        }
    }
    return s;
}

std::string itemName(AEGP_ItemH item)
{
    AEGP_MemHandle h = nullptr;
    return CALL(g_items->AEGP_GetItemName(g_id, item, &h)) ? takeString(h) : std::string();
}

// AE returns an empty layer name when the layer shows its source name
// ("[PoC Null]" in the timeline); the source name is returned separately.
std::string layerName(AEGP_LayerH layer)
{
    AEGP_MemHandle h = nullptr, source = nullptr;
    if (!CALL(g_layers->AEGP_GetLayerName(g_id, layer, &h, &source)))
        return {};
    const std::string name = takeString(h);
    const std::string sourceName = takeString(source);
    return name.empty() ? "[" + sourceName + "]" : name;
}

std::string matchName(AEGP_StreamRefH stream)
{
    A_char name[AEGP_MAX_STREAM_MATCH_NAME_SIZE] = {};
    return CALL(g_dynamic->AEGP_GetMatchName(stream, name)) ? std::string(name) : std::string();
}

// A layer's stream; released when the object goes out of scope.
struct Stream
{
    AEGP_StreamRefH h = nullptr;
    Stream() = default;
    Stream(AEGP_LayerH layer, AEGP_LayerStream which)
    {
        if (g_streams->AEGP_GetNewLayerStream(g_id, layer, which, &h) != A_Err_NONE)
            h = nullptr;
    }
    Stream(const Stream &) = delete;
    Stream &operator=(const Stream &) = delete;
    Stream(Stream &&o) noexcept : h(o.h) { o.h = nullptr; }
    ~Stream()
    {
        if (h)
            g_streams->AEGP_DisposeStream(h);
    }
};

struct Vec3
{
    double x = 0, y = 0, z = 0;
};

// Value of a 1D/2D/3D stream at comp time t (pre_expression selects the value
// before the expression).
bool streamValue(AEGP_StreamRefH s, const A_Time &t, Vec3 *out, bool preExpression = false)
{
    AEGP_StreamValue2 v = {};
    if (!CALL(g_streams->AEGP_GetNewStreamValue(g_id, s, AEGP_LTimeMode_CompTime, &t,
                                                static_cast<A_Boolean>(preExpression), &v)))
        return false;
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    g_streams->AEGP_GetStreamType(s, &type);
    switch (type) {
    case AEGP_StreamType_OneD: *out = {v.val.one_d, 0, 0}; break;
    case AEGP_StreamType_TwoD:
    case AEGP_StreamType_TwoD_SPATIAL: *out = {v.val.two_d.x, v.val.two_d.y, 0}; break;
    case AEGP_StreamType_ThreeD:
    case AEGP_StreamType_ThreeD_SPATIAL: *out = {v.val.three_d.x, v.val.three_d.y, v.val.three_d.z}; break;
    case AEGP_StreamType_COLOR: *out = {v.val.color.redF, v.val.color.greenF, v.val.color.blueF}; break;
    default: break;
    }
    g_streams->AEGP_DisposeStreamValue(&v);
    return true;
}

AEGP_StreamValue2 makeValue(AEGP_StreamRefH s, const Vec3 &v)
{
    AEGP_StreamValue2 value = {};
    value.streamH = s;
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    g_streams->AEGP_GetStreamType(s, &type);
    if (type == AEGP_StreamType_OneD)
        value.val.one_d = v.x;
    else if (type == AEGP_StreamType_TwoD || type == AEGP_StreamType_TwoD_SPATIAL)
        value.val.two_d = {v.x, v.y};
    else
        value.val.three_d = {v.x, v.y, v.z};
    return value;
}

std::string vecText(const Vec3 &v)
{
    return fmt("(%.6g, %.6g, %.6g)", v.x, v.y, v.z);
}

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

void logStream(AEGP_LayerH layer, AEGP_LayerStream which, const char *label)
{
    Stream s(layer, which);
    if (!s.h) {
        logLine("    %-14s (not available on this layer)", label);
        return;
    }
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    CALL(g_streams->AEGP_GetStreamType(s.h, &type));
    A_long keys = 0;
    CALL(g_keys->AEGP_GetStreamNumKFs(s.h, &keys));
    A_Boolean varying = 0;
    CALL(g_streams->AEGP_IsStreamTimevarying(s.h, &varying));
    Vec3 v;
    streamValue(s.h, frames(0), &v);
    logLine("    %-14s match=%s type=%d keys=%ld timevarying=%d value@0=%s", label, matchName(s.h).c_str(),
            static_cast<int>(type), static_cast<long>(keys), varying, vecText(v).c_str());
}

void logLayer(AEGP_LayerH layer, A_long index)
{
    AEGP_LayerIDVal id = 0;
    CALL(g_layers->AEGP_GetLayerID(layer, &id));
    AEGP_ObjectType type = AEGP_ObjectType_NONE;
    CALL(g_layers->AEGP_GetLayerObjectType(layer, &type));
    AEGP_LayerFlags flags = 0;
    CALL(g_layers->AEGP_GetLayerFlags(layer, &flags));
    AEGP_LayerH parent = nullptr;
    CALL(g_layers->AEGP_GetLayerParent(layer, &parent));
    AEGP_LayerIDVal parentId = 0;
    if (parent)
        g_layers->AEGP_GetLayerID(parent, &parentId);
    A_Time inPoint = {}, offset = {};
    A_Ratio stretch = {};
    CALL(g_layers->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_CompTime, &inPoint));
    CALL(g_layers->AEGP_GetLayerOffset(layer, &offset));
    CALL(g_layers->AEGP_GetLayerStretch(layer, &stretch));
    logLine("  layer %ld id=%ld name=\"%s\" type=%s flags=0x%lx 3d=%d null=%d parentId=%ld in=%gs offset=%gs "
            "stretch=%ld/%lu",
            static_cast<long>(index), static_cast<long>(id), layerName(layer).c_str(), objectTypeName(type),
            static_cast<unsigned long>(flags), (flags & AEGP_LayerFlag_LAYER_IS_3D) ? 1 : 0,
            (flags & AEGP_LayerFlag_NULL_LAYER) ? 1 : 0, static_cast<long>(parentId), seconds(inPoint),
            seconds(offset), static_cast<long>(stretch.num), static_cast<unsigned long>(stretch.den));

    if (type == AEGP_ObjectType_CAMERA) {
        AEGP_CameraType camType = AEGP_CameraType_NONE;
        CALL(g_cameras->AEGP_GetCameraType(layer, &camType));
        AEGP_FilmSizeUnits units = AEGP_FilmSizeUnits_NONE;
        A_FpLong film = 0;
        CALL(g_cameras->AEGP_GetCameraFilmSize(layer, &units, &film));
        logLine("    camera type=%d filmSize=%g units=%d", static_cast<int>(camType), film, static_cast<int>(units));
    }
    if (type == AEGP_ObjectType_LIGHT) {
        AEGP_LightType lightType = AEGP_LightType_NONE;
        CALL(g_lights->AEGP_GetLightType(layer, &lightType));
        logLine("    light type=%d", static_cast<int>(lightType));
    }

    A_Matrix4 world = {};
    const A_Time t0 = frames(0);
    if (CALL(g_layers->AEGP_GetLayerToWorldXform(layer, &t0, &world))) {
        for (int r = 0; r < 4; ++r)
            logLine("    toWorld[%d] = %.6g %.6g %.6g %.6g", r, world.mat[r][0], world.mat[r][1], world.mat[r][2],
                    world.mat[r][3]);
    }

    logStream(layer, AEGP_LayerStream_ANCHORPOINT, "anchorPoint");
    logStream(layer, AEGP_LayerStream_POSITION, "position");
    logStream(layer, AEGP_LayerStream_SCALE, "scale");
    logStream(layer, AEGP_LayerStream_ORIENTATION, "orientation");
    logStream(layer, AEGP_LayerStream_ROTATE_X, "rotationX");
    logStream(layer, AEGP_LayerStream_ROTATE_Y, "rotationY");
    logStream(layer, AEGP_LayerStream_ROTATE_Z, "rotationZ");
    logStream(layer, AEGP_LayerStream_OPACITY, "opacity");
    if (type == AEGP_ObjectType_CAMERA) {
        logStream(layer, AEGP_LayerStream_ZOOM, "zoom");
        logStream(layer, AEGP_LayerStream_FOCUS_DISTANCE, "focusDistance");
    }
    if (type == AEGP_ObjectType_LIGHT) {
        logStream(layer, AEGP_LayerStream_INTENSITY, "intensity");
        logStream(layer, AEGP_LayerStream_CONE_ANGLE, "coneAngle");
    }
}

void logComp(AEGP_CompH comp)
{
    AEGP_ItemH item = nullptr;
    CALL(g_comps->AEGP_GetItemFromComp(comp, &item));
    A_long w = 0, h = 0;
    CALL(g_items->AEGP_GetItemDimensions(item, &w, &h));
    A_Ratio par = {};
    CALL(g_items->AEGP_GetItemPixelAspectRatio(item, &par));
    A_FpLong fps = 0;
    CALL(g_comps->AEGP_GetCompFramerate(comp, &fps));
    A_Time frame = {}, duration = {};
    CALL(g_comps->AEGP_GetCompFrameDuration(comp, &frame));
    CALL(g_items->AEGP_GetItemDuration(item, &duration));
    A_long itemId = 0;
    CALL(g_items->AEGP_GetItemID(item, &itemId));
    A_FpLong camDistance = 0;
    CALL(g_cameras->AEGP_GetDefaultCameraDistanceToImagePlane(comp, &camDistance));
    A_long layers = 0;
    CALL(g_layers->AEGP_GetCompNumLayers(comp, &layers));
    logLine("comp id=%ld name=\"%s\" %ldx%ld par=%ld/%lu fps=%.10g frame=%ld/%lu duration=%gs "
            "defaultCameraDistance=%g layers=%ld",
            static_cast<long>(itemId), itemName(item).c_str(), static_cast<long>(w), static_cast<long>(h),
            static_cast<long>(par.num), static_cast<unsigned long>(par.den), fps, static_cast<long>(frame.value),
            static_cast<unsigned long>(frame.scale), seconds(duration), camDistance, static_cast<long>(layers));
    for (A_long i = 0; i < layers; ++i) {
        AEGP_LayerH layer = nullptr;
        if (CALL(g_layers->AEGP_GetCompLayerByIndex(comp, i, &layer)))
            logLayer(layer, i);
    }
}

void logProject()
{
    AEGP_ProjectH p = project();
    if (!p)
        return;
    A_long count = 0;
    CALL(g_proj->AEGP_GetNumProjects(&count));
    A_char name[AEGP_MAX_PROJ_NAME_SIZE] = {};
    CALL(g_proj->AEGP_GetProjectName(p, name));
    AEGP_MemHandle pathH = nullptr;
    CALL(g_proj->AEGP_GetProjectPath(p, &pathH));
    A_Boolean dirty = 0;
    CALL(g_proj->AEGP_ProjectIsDirty(p, &dirty));
    logLine("project count=%ld name=\"%s\" path=\"%s\" dirty=%d", static_cast<long>(count), name,
            takeString(pathH).c_str(), dirty);
    for (AEGP_ItemH item : projectItems(p)) {
        AEGP_ItemType type = AEGP_ItemType_NONE;
        CALL(g_items->AEGP_GetItemType(item, &type));
        A_long id = 0;
        CALL(g_items->AEGP_GetItemID(item, &id));
        logLine("item id=%ld type=%d name=\"%s\"", static_cast<long>(id), static_cast<int>(type),
                itemName(item).c_str());
    }
    AEGP_ItemH active = nullptr;
    CALL(g_items->AEGP_GetActiveItem(&active));
    logLine("active item: %s", active ? itemName(active).c_str() : "(none)");
    for (AEGP_ItemH item : projectItems(p)) {
        AEGP_ItemType type = AEGP_ItemType_NONE;
        g_items->AEGP_GetItemType(item, &type);
        AEGP_CompH comp = nullptr;
        if (type == AEGP_ItemType_COMP && CALL(g_comps->AEGP_GetCompFromItem(item, &comp)))
            logComp(comp);
    }
}

// ---------------------------------------------------------------------------
// Keyframes
// ---------------------------------------------------------------------------

struct KeyState
{
    double time = 0;
    Vec3 value;
    AEGP_KeyframeInterpolationType in = AEGP_KeyInterp_NONE, out = AEGP_KeyInterp_NONE;
    std::vector<AEGP_KeyframeEase> inEase, outEase;
    AEGP_KeyframeFlags flags = 0;
    bool hasTangents = false;
    Vec3 inTangent, outTangent;
};

std::vector<KeyState> readKeys(AEGP_StreamRefH s)
{
    std::vector<KeyState> keys;
    A_long n = 0;
    if (!CALL(g_keys->AEGP_GetStreamNumKFs(s, &n)))
        return keys;
    A_short temporal = 0;
    CALL(g_keys->AEGP_GetStreamTemporalDimensionality(s, &temporal));
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    g_streams->AEGP_GetStreamType(s, &type);
    const bool spatial = type == AEGP_StreamType_TwoD_SPATIAL || type == AEGP_StreamType_ThreeD_SPATIAL;
    for (A_long k = 0; k < n; ++k) {
        KeyState key;
        A_Time t = {};
        CALL(g_keys->AEGP_GetKeyframeTime(s, k, AEGP_LTimeMode_CompTime, &t));
        key.time = seconds(t);
        AEGP_StreamValue2 v = {};
        if (CALL(g_keys->AEGP_GetNewKeyframeValue(g_id, s, k, &v))) {
            if (type == AEGP_StreamType_OneD)
                key.value = {v.val.one_d, 0, 0};
            else if (type == AEGP_StreamType_TwoD || type == AEGP_StreamType_TwoD_SPATIAL)
                key.value = {v.val.two_d.x, v.val.two_d.y, 0};
            else
                key.value = {v.val.three_d.x, v.val.three_d.y, v.val.three_d.z};
            g_streams->AEGP_DisposeStreamValue(&v);
        }
        CALL(g_keys->AEGP_GetKeyframeInterpolation(s, k, &key.in, &key.out));
        for (A_long d = 0; d < temporal; ++d) {
            AEGP_KeyframeEase in = {}, out = {};
            CALL(g_keys->AEGP_GetKeyframeTemporalEase(s, k, d, &in, &out));
            key.inEase.push_back(in);
            key.outEase.push_back(out);
        }
        CALL(g_keys->AEGP_GetKeyframeFlags(s, k, &key.flags));
        if (spatial) {
            AEGP_StreamValue2 inT = {}, outT = {};
            if (CALL(g_keys->AEGP_GetNewKeyframeSpatialTangents(g_id, s, k, &inT, &outT))) {
                key.hasTangents = true;
                if (type == AEGP_StreamType_TwoD_SPATIAL) {
                    key.inTangent = {inT.val.two_d.x, inT.val.two_d.y, 0};
                    key.outTangent = {outT.val.two_d.x, outT.val.two_d.y, 0};
                } else {
                    key.inTangent = {inT.val.three_d.x, inT.val.three_d.y, inT.val.three_d.z};
                    key.outTangent = {outT.val.three_d.x, outT.val.three_d.y, outT.val.three_d.z};
                }
                g_streams->AEGP_DisposeStreamValue(&inT);
                g_streams->AEGP_DisposeStreamValue(&outT);
            }
        }
        keys.push_back(key);
    }
    return keys;
}

void logKeys(const char *label, const std::vector<KeyState> &keys)
{
    for (size_t k = 0; k < keys.size(); ++k) {
        const KeyState &key = keys[k];
        std::string eases;
        for (size_t d = 0; d < key.inEase.size(); ++d)
            eases += fmt(" d%zu in(%.6g,%.6g) out(%.6g,%.6g)", d, key.inEase[d].speedF, key.inEase[d].influenceF,
                         key.outEase[d].speedF, key.outEase[d].influenceF);
        logLine("  %s key %zu t=%.6g v=%s in=%s out=%s flags=0x%x%s%s", label, k, key.time, vecText(key.value).c_str(),
                interpName(key.in), interpName(key.out), static_cast<unsigned>(key.flags), eases.c_str(),
                key.hasTangents
                    ? fmt(" inTan=%s outTan=%s", vecText(key.inTangent).c_str(), vecText(key.outTangent).c_str()).c_str()
                    : "");
    }
}

bool sameEase(const AEGP_KeyframeEase &a, const AEGP_KeyframeEase &b)
{
    return approx(a.speedF, b.speedF) && approx(a.influenceF, b.influenceF);
}

// Everything except the value.
bool sameShape(const KeyState &a, const KeyState &b)
{
    if (!approx(a.time, b.time) || a.in != b.in || a.out != b.out || a.flags != b.flags ||
        a.inEase.size() != b.inEase.size() || a.hasTangents != b.hasTangents)
        return false;
    for (size_t d = 0; d < a.inEase.size(); ++d) {
        if (!sameEase(a.inEase[d], b.inEase[d]) || !sameEase(a.outEase[d], b.outEase[d]))
            return false;
    }
    return !a.hasTangents ||
           (approx(a.inTangent.x, b.inTangent.x) && approx(a.inTangent.y, b.inTangent.y) &&
            approx(a.inTangent.z, b.inTangent.z) && approx(a.outTangent.x, b.outTangent.x) &&
            approx(a.outTangent.y, b.outTangent.y) && approx(a.outTangent.z, b.outTangent.z));
}

// Adds keys in one batch, as the SDK recommends (one undo entry per stream).
bool addKeys(AEGP_StreamRefH s, const std::vector<std::pair<A_long, Vec3>> &keys)
{
    AEGP_AddKeyframesInfoH ak = nullptr;
    if (!CALL(g_keys->AEGP_StartAddKeyframes(s, &ak)))
        return false;
    bool good = true;
    for (const auto &[frame, value] : keys) {
        const A_Time t = frames(frame);
        A_long index = 0;
        good &= CALL(g_keys->AEGP_AddKeyframes(ak, AEGP_LTimeMode_CompTime, &t, &index));
        AEGP_StreamValue2 v = makeValue(s, value);
        good &= CALL(g_keys->AEGP_SetAddKeyframe(ak, index, &v));
    }
    good &= CALL(g_keys->AEGP_EndAddKeyframes(static_cast<A_Boolean>(good), ak));
    return good;
}

// ---------------------------------------------------------------------------
// The full run
// ---------------------------------------------------------------------------

struct UndoGroup
{
    explicit UndoGroup(const char *name)
    {
        logLine("-- undo group \"%s\"", name);
        CALL(g_util->AEGP_StartUndoGroup(name));
    }
    ~UndoGroup() { CALL(g_util->AEGP_EndUndoGroup()); }
};

void fullRun()
{
    AEGP_ProjectH p = project();
    if (!p)
        return;
    AEGP_MemHandle pathH = nullptr;
    CALL(g_proj->AEGP_GetProjectPath(p, &pathH));
    const std::string path = takeString(pathH);
    if (!path.empty()) {
        logLine("REFUSED: the open project is saved (\"%s\"). Full runs only write into an untitled project.",
                path.c_str());
        return;
    }

    // --- Create a scratch comp with a null, a camera, a light --------------
    AEGP_CompH comp = nullptr;
    AEGP_LayerH null3d = nullptr, separated = nullptr, camera = nullptr, light = nullptr;
    {
        UndoGroup undo("SpatialAe PoC: create scratch comp");
        AEGP_ItemH root = nullptr;
        CALL(g_proj->AEGP_GetProjectRootFolder(p, &root));
        const A_Ratio par = {1, 1};
        const A_Ratio fps = {30, 1};
        const A_Time duration = frames(300);
        const std::u16string name = u"SpatialAe PoC " + std::u16string(1, static_cast<char16_t>(u'0' + g_runs % 10));
        CALL(g_comps->AEGP_CreateComp(root, u16(name.c_str()), 1920, 1080, &par, &duration, &fps, &comp));
        if (!comp) {
            check(false, "create comp");
            return;
        }
        CALL(g_comps->AEGP_CreateNullInComp(u16(u"PoC Null"), comp, nullptr, &null3d));
        CALL(g_comps->AEGP_CreateNullInComp(u16(u"PoC Separated"), comp, nullptr, &separated));
        CALL(g_comps->AEGP_CreateCameraInComp(u16(u"PoC Camera"), A_FloatPoint{960, 540}, comp, &camera));
        CALL(g_comps->AEGP_CreateLightInComp(u16(u"PoC Light"), A_FloatPoint{960, 540}, comp, &light));
        if (null3d)
            CALL(g_layers->AEGP_SetLayerFlag(null3d, AEGP_LayerFlag_LAYER_IS_3D, 1));
        if (separated)
            CALL(g_layers->AEGP_SetLayerFlag(separated, AEGP_LayerFlag_LAYER_IS_3D, 1));
    }
    check(comp && null3d && separated && camera && light, "create comp, nulls, camera and light");
    if (!(comp && null3d && separated && camera && light))
        return;

    // --- Read ----------------------------------------------------------------
    logLine("== read after creation");
    logComp(comp);
    {
        A_long n = 0;
        g_layers->AEGP_GetCompNumLayers(comp, &n);
        check(n == 4, "layer enumeration finds the 4 created layers", fmt("found %ld", static_cast<long>(n)));
        AEGP_ObjectType tc = AEGP_ObjectType_NONE, tl = AEGP_ObjectType_NONE;
        g_layers->AEGP_GetLayerObjectType(camera, &tc);
        g_layers->AEGP_GetLayerObjectType(light, &tl);
        check(tc == AEGP_ObjectType_CAMERA && tl == AEGP_ObjectType_LIGHT, "camera and light object types");
        AEGP_LayerIDVal a = 0, b = 0;
        g_layers->AEGP_GetLayerID(camera, &a);
        g_layers->AEGP_GetLayerID(light, &b);
        check(a != 0 && b != 0 && a != b, "layer ids are distinct", fmt("camera %ld light %ld", static_cast<long>(a),
                                                                       static_cast<long>(b)));
        Stream zoom(camera, AEGP_LayerStream_ZOOM);
        Vec3 z;
        const bool zoomRead = zoom.h && streamValue(zoom.h, frames(0), &z);
        check(zoomRead && z.x > 0, "read camera zoom", fmt("%.6g", z.x));
        Stream intensity(light, AEGP_LayerStream_INTENSITY);
        Vec3 i;
        const bool intensityRead = intensity.h && streamValue(intensity.h, frames(0), &i);
        check(intensityRead, "read light intensity", fmt("%.6g", i.x));
    }

    // --- Write transforms (no keyframes) -------------------------------------
    {
        UndoGroup undo("SpatialAe PoC: write transform");
        Stream pos(null3d, AEGP_LayerStream_POSITION);
        AEGP_StreamValue2 v = makeValue(pos.h, {100, 200, 300});
        CALL(g_streams->AEGP_SetStreamValue(g_id, pos.h, &v));
        Stream rx(null3d, AEGP_LayerStream_ROTATE_X);
        AEGP_StreamValue2 r = makeValue(rx.h, {30, 0, 0});
        CALL(g_streams->AEGP_SetStreamValue(g_id, rx.h, &r));
        Stream orient(null3d, AEGP_LayerStream_ORIENTATION);
        AEGP_StreamValue2 o = makeValue(orient.h, {10, 20, 30});
        CALL(g_streams->AEGP_SetStreamValue(g_id, orient.h, &o));
        Stream zoom(camera, AEGP_LayerStream_ZOOM);
        AEGP_StreamValue2 zv = makeValue(zoom.h, {1500, 0, 0});
        CALL(g_streams->AEGP_SetStreamValue(g_id, zoom.h, &zv));
    }
    {
        Stream pos(null3d, AEGP_LayerStream_POSITION);
        Vec3 v;
        bool read = streamValue(pos.h, frames(0), &v);
        check(read && approx(v.x, 100) && approx(v.y, 200) && approx(v.z, 300), "write position, read back",
              vecText(v));
        Stream rx(null3d, AEGP_LayerStream_ROTATE_X);
        read = streamValue(rx.h, frames(0), &v);
        check(read && approx(v.x, 30), "write rotation X, read back", vecText(v));
        Stream orient(null3d, AEGP_LayerStream_ORIENTATION);
        read = streamValue(orient.h, frames(0), &v);
        check(read && approx(v.x, 10) && approx(v.y, 20) && approx(v.z, 30), "write orientation, read back",
              vecText(v));
        Stream zoom(camera, AEGP_LayerStream_ZOOM);
        read = streamValue(zoom.h, frames(0), &v);
        check(read && approx(v.x, 1500), "write camera zoom, read back", vecText(v));
        A_Matrix4 world = {};
        const A_Time t0 = frames(0);
        CALL(g_layers->AEGP_GetLayerToWorldXform(null3d, &t0, &world));
        logLine("  null toWorld row3 = %.6g %.6g %.6g %.6g", world.mat[3][0], world.mat[3][1], world.mat[3][2],
                world.mat[3][3]);
    }

    // --- Parenting -----------------------------------------------------------
    {
        UndoGroup undo("SpatialAe PoC: parent light to null");
        CALL(g_layers->AEGP_SetLayerParent(light, null3d));
    }
    {
        AEGP_LayerH parent = nullptr;
        g_layers->AEGP_GetLayerParent(light, &parent);
        AEGP_LayerIDVal want = 0, got = 0;
        g_layers->AEGP_GetLayerID(null3d, &want);
        if (parent)
            g_layers->AEGP_GetLayerID(parent, &got);
        check(parent && got == want, "set parent, read back");
    }

    // --- Write keyframes with interpolation ----------------------------------
    {
        UndoGroup undo("SpatialAe PoC: write keyframes");
        Stream pos(null3d, AEGP_LayerStream_POSITION);
        check(addKeys(pos.h, {{0, {0, 0, 0}}, {30, {500, 0, 0}}, {60, {500, 300, 0}}}),
              "batch-add 3 position keys");
        CALL(g_keys->AEGP_SetKeyframeInterpolation(pos.h, 0, AEGP_KeyInterp_LINEAR, AEGP_KeyInterp_BEZIER));
        CALL(g_keys->AEGP_SetKeyframeInterpolation(pos.h, 1, AEGP_KeyInterp_BEZIER, AEGP_KeyInterp_BEZIER));
        CALL(g_keys->AEGP_SetKeyframeInterpolation(pos.h, 2, AEGP_KeyInterp_BEZIER, AEGP_KeyInterp_HOLD));
        // Influence is a fraction 0..1 in the AEGP API (ExtendScript uses 0..100).
        const AEGP_KeyframeEase in1 = {0.0, 0.75}, out0 = {0.0, 0.5}, out1 = {200.0, 0.33};
        CALL(g_keys->AEGP_SetKeyframeTemporalEase(pos.h, 0, 0, nullptr, &out0));
        CALL(g_keys->AEGP_SetKeyframeTemporalEase(pos.h, 1, 0, &in1, &out1));
        AEGP_StreamValue2 inT = makeValue(pos.h, {0, 0, 0}), outT = makeValue(pos.h, {0, -200, 0});
        CALL(g_keys->AEGP_SetKeyframeSpatialTangents(pos.h, 0, &inT, &outT));

        Stream scale(null3d, AEGP_LayerStream_SCALE);
        check(addKeys(scale.h, {{0, {100, 100, 100}}, {45, {50, 150, 100}}}), "batch-add 2 scale keys");
        CALL(g_keys->AEGP_SetKeyframeInterpolation(scale.h, 0, AEGP_KeyInterp_LINEAR, AEGP_KeyInterp_BEZIER));
        CALL(g_keys->AEGP_SetKeyframeInterpolation(scale.h, 1, AEGP_KeyInterp_BEZIER, AEGP_KeyInterp_LINEAR));
        const AEGP_KeyframeEase sOut[3] = {{0.0, 0.10}, {20.0, 0.60}, {0.0, 0.90}};
        const AEGP_KeyframeEase sIn[3] = {{0.0, 0.80}, {-5.0, 0.25}, {0.0, 0.33333}};
        for (A_long d = 0; d < 3; ++d) {
            CALL(g_keys->AEGP_SetKeyframeTemporalEase(scale.h, 0, d, nullptr, &sOut[d]));
            CALL(g_keys->AEGP_SetKeyframeTemporalEase(scale.h, 1, d, &sIn[d], nullptr));
        }

        Stream opacity(null3d, AEGP_LayerStream_OPACITY);
        check(addKeys(opacity.h, {{0, {100, 0, 0}}, {15, {0, 0, 0}}}), "batch-add 2 opacity keys");
        CALL(g_keys->AEGP_SetKeyframeInterpolation(opacity.h, 0, AEGP_KeyInterp_LINEAR, AEGP_KeyInterp_HOLD));
        // Out-of-range influence (percent instead of fraction): what does AE do?
        CALL(g_keys->AEGP_SetKeyframeInterpolation(opacity.h, 1, AEGP_KeyInterp_BEZIER, AEGP_KeyInterp_BEZIER));
        const AEGP_KeyframeEase percent = {0.0, 75.0};
        const A_Err clampErr = g_keys->AEGP_SetKeyframeTemporalEase(opacity.h, 1, 0, &percent, nullptr);
        AEGP_KeyframeEase back = {};
        g_keys->AEGP_GetKeyframeTemporalEase(opacity.h, 1, 0, &back, nullptr);
        logLine("  influence 75 (percent) -> A_Err %ld, read back %.6g", static_cast<long>(clampErr), back.influenceF);
    }

    // --- Read keyframes back -------------------------------------------------
    logLine("== keyframes after writing");
    {
        Stream pos(null3d, AEGP_LayerStream_POSITION);
        const std::vector<KeyState> keys = readKeys(pos.h);
        logKeys("position", keys);
        check(keys.size() == 3, "read 3 position keys");
        if (keys.size() == 3) {
            check(approx(keys[1].time, 1.0) && approx(keys[1].value.x, 500), "key time and value round trip");
            check(keys[0].out == AEGP_KeyInterp_BEZIER && keys[1].in == AEGP_KeyInterp_BEZIER &&
                      keys[2].in == AEGP_KeyInterp_BEZIER && keys[2].out == AEGP_KeyInterp_HOLD,
                  "interpolation round trip (linear/bezier/hold)");
            check(keys[0].outEase.size() == 1 && sameEase(keys[0].outEase[0], {0.0, 0.5}) &&
                      sameEase(keys[1].inEase[0], {0.0, 0.75}) && sameEase(keys[1].outEase[0], {200.0, 0.33}),
                  "spatial stream ease round trip (speed and influence)",
                  keys[1].outEase.empty() ? std::string()
                                          : fmt("key1 out (%.6g, %.6g)", keys[1].outEase[0].speedF,
                                                keys[1].outEase[0].influenceF));
            check(keys[0].hasTangents && approx(keys[0].outTangent.y, -200), "spatial tangent round trip",
                  vecText(keys[0].outTangent));
        }
        for (int f : {0, 10, 15, 20, 30, 45, 59, 60, 75}) {
            Vec3 v;
            streamValue(pos.h, frames(f), &v);
            logLine("  position sample t=%.6g %s", f / 30.0, vecText(v).c_str());
        }

        Stream scale(null3d, AEGP_LayerStream_SCALE);
        const std::vector<KeyState> sk = readKeys(scale.h);
        logKeys("scale", sk);
        bool perDim = sk.size() == 2 && sk[0].outEase.size() == 3 && sk[1].inEase.size() == 3;
        if (perDim) {
            perDim = sameEase(sk[0].outEase[0], {0.0, 0.10}) && sameEase(sk[0].outEase[1], {20.0, 0.60}) &&
                     sameEase(sk[0].outEase[2], {0.0, 0.90}) && sameEase(sk[1].inEase[0], {0.0, 0.80}) &&
                     sameEase(sk[1].inEase[1], {-5.0, 0.25}) && sameEase(sk[1].inEase[2], {0.0, 0.33333});
        }
        check(perDim, "per-dimension ease round trip on scale");

        Stream opacity(null3d, AEGP_LayerStream_OPACITY);
        const std::vector<KeyState> ok2 = readKeys(opacity.h);
        logKeys("opacity", ok2);
        Vec3 mid;
        streamValue(opacity.h, frames(14), &mid);
        check(ok2.size() == 2 && ok2[0].out == AEGP_KeyInterp_HOLD && approx(mid.x, 100), "hold keyframe",
              fmt("value at frame 14 = %.6g", mid.x));

        // Changing one key's value must leave every key's interpolation,
        // eases, flags and tangents alone.
        const std::vector<KeyState> before = keys;
        {
            UndoGroup undo("SpatialAe PoC: change one key value");
            AEGP_StreamValue2 nv = makeValue(pos.h, {600, 50, 0});
            CALL(g_keys->AEGP_SetKeyframeValue(pos.h, 1, &nv));
        }
        const std::vector<KeyState> after = readKeys(pos.h);
        logKeys("position after value edit", after);
        bool preserved = before.size() == after.size();
        for (size_t k = 0; preserved && k < before.size(); ++k)
            preserved = sameShape(before[k], after[k]);
        check(preserved && after.size() == 3 && approx(after[1].value.x, 600),
              "editing a key value preserves interpolation, ease, flags and tangents of all keys");
    }

    // --- Separated dimensions -------------------------------------------------
    {
        Stream pos(separated, AEGP_LayerStream_POSITION);
        {
            UndoGroup undo("SpatialAe PoC: separate dimensions");
            CALL(g_dynamic->AEGP_SetDimensionsSeparated(pos.h, 1));
        }
        A_Boolean sep = 0;
        CALL(g_dynamic->AEGP_AreDimensionsSeparated(pos.h, &sep));
        check(sep != 0, "separate position dimensions");
        AEGP_StreamRefH x = nullptr;
        if (CALL(g_dynamic->AEGP_GetSeparationFollower(pos.h, 0, &x)) && x) {
            const std::string mn = matchName(x);
            check(mn == "ADBE Position_0", "X follower match name", mn);
            {
                UndoGroup undo("SpatialAe PoC: keys on separated X");
                check(addKeys(x, {{0, {0, 0, 0}}, {30, {800, 0, 0}}}), "keys on separated X");
            }
            const std::vector<KeyState> xk = readKeys(x);
            logKeys("position_0", xk);
            Vec3 v;
            streamValue(x, frames(15), &v);
            check(xk.size() == 2 && approx(v.x, 400, 1e-3), "separated X interpolates", fmt("x@0.5s=%.6g", v.x));
            g_streams->AEGP_DisposeStream(x);
        }
        A_long leaderKeys = -1;
        const A_Err err = g_keys->AEGP_GetStreamNumKFs(pos.h, &leaderKeys);
        logLine("  leader position after separation: GetStreamNumKFs err=%ld keys=%ld", static_cast<long>(err),
                static_cast<long>(leaderKeys));
    }

    // --- Expressions ---------------------------------------------------------
    {
        Stream rz(null3d, AEGP_LayerStream_ROTATE_Z);
        {
            UndoGroup undo("SpatialAe PoC: set expression");
            CALL(g_streams->AEGP_SetExpression(g_id, rz.h, u16(u"value + time * 10")));
        }
        AEGP_MemHandle h = nullptr;
        CALL(g_streams->AEGP_GetExpression(g_id, rz.h, &h));
        const std::string text = takeString(h);
        A_Boolean enabled = 0;
        CALL(g_streams->AEGP_GetExpressionState(g_id, rz.h, &enabled));
        Vec3 post, pre;
        streamValue(rz.h, frames(30), &post, false);
        streamValue(rz.h, frames(30), &pre, true);
        check(text == "value + time * 10" && enabled, "set expression, read text and state", text);
        check(approx(post.x, 10) && approx(pre.x, 0), "AE evaluates the expression (post vs pre-expression value)",
              fmt("post %.6g pre %.6g", post.x, pre.x));
    }

    logLine("== final state");
    logComp(comp);
}

void run(const char *source, bool full)
{
    ++g_runs;
    g_pass = g_fail = 0;
    logLine("\n==== run %d (%s, %s) on thread %lu (main %lu)", g_runs, source, full ? "full" : "read",
            GetCurrentThreadId(), g_mainThread);
    logProject();
    if (full) {
        fullRun();
        // Wake path for IPC: a worker thread asks AE to call the idle hook.
        g_wakeRequested = false;
        g_wakeSent = std::chrono::steady_clock::now();
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            g_wakeThread = GetCurrentThreadId();
            g_wakeRequested = true;
            if (g_causeIdle)
                g_causeIdle();
        }).detach();
    }
    logLine("==== run %d done: %d PASS, %d FAIL", g_runs, g_pass, g_fail);
}

// ---------------------------------------------------------------------------
// Hooks
// ---------------------------------------------------------------------------

A_Err commandHook(AEGP_GlobalRefcon, AEGP_CommandRefcon, AEGP_Command command, AEGP_HookPriority, A_Boolean,
                  A_Boolean *handled)
{
    ++g_commandCalls;
    if (command == g_command) {
        *handled = 1;
        run("menu", true);
        return A_Err_NONE;
    }
    if (g_commandsSeen.size() < 64) {
        g_commandsSeen.push_back(command);
        logLine("command hook: AE command %ld (thread %lu)", static_cast<long>(command), GetCurrentThreadId());
    }
    *handled = 0;
    return A_Err_NONE;
}

A_Err updateMenuHook(AEGP_GlobalRefcon, AEGP_UpdateMenuRefcon, AEGP_WindowType)
{
    if (!g_menuUpdateLogged) {
        g_menuUpdateLogged = true;
        logLine("update-menu hook called (thread %lu)", GetCurrentThreadId());
    }
    return g_commands->AEGP_EnableCommand(g_command);
}

A_Err idleHook(AEGP_GlobalRefcon, AEGP_IdleRefcon, A_long *maxSleep)
{
    ++g_idleCalls;
    if (g_idleCalls == 1)
        logLine("idle hook first call (thread %lu)", GetCurrentThreadId());

    if (g_wakeRequested.exchange(false)) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                              g_wakeSent)
                            .count();
        logLine("idle hook woken: request from worker thread %lu, handled on thread %lu, %lld ms after the run",
                static_cast<unsigned long>(g_wakeThread.load()), GetCurrentThreadId(), static_cast<long long>(ms));
    }

    const unsigned long long now = GetTickCount64();
    if (now - g_lastPoll >= 500) {
        g_lastPoll = now;
        // Project change detection by polling (the SDK has no change event).
        const ProjectSnapshot s = snapshot();
        if (s.valid && g_lastSnapshot.valid &&
            (s.dirty != g_lastSnapshot.dirty || s.items != g_lastSnapshot.items ||
             s.layers != g_lastSnapshot.layers || s.name != g_lastSnapshot.name)) {
            logLine("project change seen by idle poll: dirty %d->%d items %d->%d layers %d->%d name \"%s\"->\"%s\"",
                    g_lastSnapshot.dirty, s.dirty, g_lastSnapshot.items, s.items, g_lastSnapshot.layers, s.layers,
                    g_lastSnapshot.name.c_str(), s.name.c_str());
        }
        g_lastSnapshot = s;

        const std::wstring trigger = tempDir() + L"\\poc-run.trigger";
        FILE *file = nullptr;
        if (_wfopen_s(&file, trigger.c_str(), L"r") == 0 && file) {
            char mode[16] = {};
            const size_t n = std::fread(mode, 1, sizeof mode - 1, file);
            std::fclose(file);
            DeleteFileW(trigger.c_str());
            run("trigger file", !(n >= 4 && std::string(mode, 4) == "read"));
            g_lastSnapshot = snapshot();
        }
    }
    *maxSleep = 15; // 1/60 s units: ask to be called again within 0.25 s
    return A_Err_NONE;
}

A_Err deathHook(AEGP_GlobalRefcon, AEGP_DeathRefcon)
{
    logLine("death hook called (thread %lu): %llu idle calls, %llu command hook calls", GetCurrentThreadId(),
            g_idleCalls, g_commandCalls);
    return A_Err_NONE;
}

} // namespace

A_Err EntryPointFunc(struct SPBasicSuite *pica_basicP, A_long major_versionL, A_long minor_versionL,
                     AEGP_PluginID aegp_plugin_id, AEGP_GlobalRefcon * /*global_refconP*/)
{
    g_basic = pica_basicP;
    g_id = aegp_plugin_id;
    g_mainThread = GetCurrentThreadId();
    logLine("\n######## SpatialAe integration PoC loaded: AE API %ld.%ld, plugin id %ld, main thread %lu",
            static_cast<long>(major_versionL), static_cast<long>(minor_versionL), static_cast<long>(aegp_plugin_id),
            g_mainThread);
    if (!g_basic || !acquireAll()) {
        logLine("required suites missing: the PoC stays inactive");
        return A_Err_NONE; // never block AE's launch
    }
    g_causeIdle = g_util->AEGP_CauseIdleRoutinesToBeCalled;

    bool good = CALL(g_commands->AEGP_GetUniqueCommand(&g_command));
    good = good && CALL(g_commands->AEGP_InsertMenuCommand(g_command, "SpatialAe Integration Probe", AEGP_Menu_WINDOW,
                                                         AEGP_MENU_INSERT_SORTED));
    good = good && CALL(g_register->AEGP_RegisterCommandHook(g_id, AEGP_HP_BeforeAE, AEGP_Command_ALL, &commandHook,
                                                           nullptr));
    good = good && CALL(g_register->AEGP_RegisterUpdateMenuHook(g_id, &updateMenuHook, nullptr));
    good = good && CALL(g_register->AEGP_RegisterIdleHook(g_id, &idleHook, nullptr));
    good = good && CALL(g_register->AEGP_RegisterDeathHook(g_id, &deathHook, nullptr));
    logLine("registration %s; menu command id %ld", good ? "OK" : "FAILED", static_cast<long>(g_command));
    return A_Err_NONE;
}
