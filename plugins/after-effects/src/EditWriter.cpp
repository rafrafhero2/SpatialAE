#include "EditWriter.h"

#include "ShapeScript.h"
#include "Streams.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace spatialae::bridge {

namespace {

using ipc::Json;

const Suites &S()
{
    return g_suites;
}

constexpr std::size_t kMaxOps = 2000;
constexpr std::size_t kMaxBulkKeys = 20000; // one setKeys op
constexpr std::size_t kMaxLabel = 63;

// Ranges SpatialAe writes. Far beyond any real scene; they stop a corrupt or
// hostile request, not a user. AE may clamp further: the read-back reports it.
constexpr double kMaxCoordinate = 1.0e6; // pixels
constexpr double kMaxScale = 1.0e5;      // percent
constexpr double kMaxAngle = 1.0e6;      // degrees
constexpr double kMaxSpeed = 1.0e7;      // ease speed, units per second

constexpr std::size_t kMaxName = 1023;   // UTF-16 code units in a layer name

// Which layers a property belongs to.
enum class Owner { Any, NotCameraOrLight, Camera, Light };

struct PropertySpec
{
    const char *name;
    AEGP_LayerStream stream;
    double min, max;
    bool flat;    // writable on a 2D layer (AE ignores the others there)
    bool wraps;   // orientation: AE wraps it to 0-360
    bool integer; // switches: 0 or 1
    Owner owner;
};

// The same ranges as SpatialAe's AeEditSession (core/Sync/AeEdits).
const PropertySpec kProperties[] = {
    {"position", AEGP_LayerStream_POSITION, -kMaxCoordinate, kMaxCoordinate, true, false, false, Owner::Any},
    {"anchorPoint", AEGP_LayerStream_ANCHORPOINT, -kMaxCoordinate, kMaxCoordinate, true, false, false, Owner::Any},
    {"scale", AEGP_LayerStream_SCALE, -kMaxScale, kMaxScale, true, false, false, Owner::NotCameraOrLight},
    {"orientation", AEGP_LayerStream_ORIENTATION, -kMaxAngle, kMaxAngle, false, true, false, Owner::Any},
    {"rotationX", AEGP_LayerStream_ROTATE_X, -kMaxAngle, kMaxAngle, false, false, false, Owner::Any},
    {"rotationY", AEGP_LayerStream_ROTATE_Y, -kMaxAngle, kMaxAngle, false, false, false, Owner::Any},
    {"rotationZ", AEGP_LayerStream_ROTATE_Z, -kMaxAngle, kMaxAngle, true, false, false, Owner::Any},
    {"opacity", AEGP_LayerStream_OPACITY, 0.0, 100.0, true, false, false, Owner::NotCameraOrLight},
    {"zoom", AEGP_LayerStream_ZOOM, 0.001, kMaxCoordinate, false, false, false, Owner::Camera},
    {"depthOfField", AEGP_LayerStream_DEPTH_OF_FIELD, 0.0, 1.0, false, false, true, Owner::Camera},
    {"focusDistance", AEGP_LayerStream_FOCUS_DISTANCE, 0.0, kMaxCoordinate, false, false, false, Owner::Camera},
    {"aperture", AEGP_LayerStream_APERTURE, 0.0, kMaxCoordinate, false, false, false, Owner::Camera},
    {"blurLevel", AEGP_LayerStream_BLUR_LEVEL, 0.0, kMaxScale, false, false, false, Owner::Camera},
    {"intensity", AEGP_LayerStream_INTENSITY, -kMaxScale, kMaxScale, false, false, false, Owner::Light},
    {"color", AEGP_LayerStream_COLOR, 0.0, 1.0, false, false, false, Owner::Light},
    {"coneAngle", AEGP_LayerStream_CONE_ANGLE, 0.0, 180.0, false, false, false, Owner::Light},
    {"coneFeather", AEGP_LayerStream_CONE_FEATHER, 0.0, 100.0, false, false, false, Owner::Light},
    {"castsShadows", AEGP_LayerStream_CASTS_SHADOWS, 0.0, 1.0, false, false, true, Owner::Light},
    {"shadowDarkness", AEGP_LayerStream_SHADOW_DARKNESS, 0.0, 100.0, false, false, false, Owner::Light},
    {"shadowDiffusion", AEGP_LayerStream_SHADOW_DIFFUSION, 0.0, kMaxCoordinate, false, false, false, Owner::Light},
};

enum class Kind {
    SetValue,
    SetKey,
    DeleteKey,
    SetInterpolation,
    SetParent,
    SetName,
    SetSwitch,
    SetOrder,
    CreateLayer,
    DeleteLayer,
    SetKeys,  // many straight keys on a property of a new layer
    SetWiggle // wiggle() on a property of a new layer
};

struct Op
{
    std::size_t index = 0;
    Kind kind = Kind::SetValue;
    std::string path; // "ops[3]", for messages
    A_long layerId = 0;
    AEGP_LayerH layer = nullptr;
    std::string layerName;
    const PropertySpec *property = nullptr;
    int dimension = -1; // separated Position: 0 = X, 1 = Y, 2 = Z
    Stream stream;
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    int count = 0;
    std::optional<A_Time> time;
    std::array<double, 4> value{};
    AEGP_KeyframeInterpolationType in = AEGP_KeyInterp_NONE;
    AEGP_KeyframeInterpolationType out = AEGP_KeyInterp_NONE;
    std::vector<AEGP_KeyframeEase> inEase, outEase; // fraction influence; empty = unchanged
    std::optional<bool> continuous, autoBezier;
    // SetInterpolation on spatial streams: path tangents relative to the key,
    // and the spatial flags.
    std::optional<std::array<double, 4>> inTangent, outTangent;
    std::optional<bool> spatialContinuous, spatialAutoBezier;
    A_long parentId = 0;
    AEGP_LayerH parent = nullptr;
    AEGP_CompH comp = nullptr;
    std::wstring name;                 // SetName, null-free UTF-16
    AEGP_LayerFlags flag = 0;          // SetSwitch: AEGP_LayerFlag_VIDEO_ACTIVE or _LOCKED
    bool on = false;
    std::vector<A_long> order;         // SetOrder: layer ids, top to bottom
    std::vector<AEGP_LayerH> orderLayers;
    std::set<A_long> lockedAtOrder;    // SetOrder: layers locked when it runs (not moved)
    bool applied = false;
    // SetKeys: one value every `step` from `time`.
    std::optional<A_Time> step;
    std::vector<std::array<double, 4>> values;
    std::wstring expression; // SetWiggle: built here, from numbers
    // CreateLayer: the client's temporary id (negative) and what to create.
    A_long tempId = 0;
    bool camera = false;
    bool twoNode = true;           // a camera aims at its Point of Interest
    bool separatePosition = false; // X, Y and Z Position separated
    std::string script;            // an image's shape layer: what makes it
    double extrusion = 0.0;        // ... and its depth
    std::optional<A_Time> inPoint, duration; // both or neither: trimmed
    A_FloatPoint center{};
    // An op naming a layer this request creates: parsed once it exists.
    const Json *deferred = nullptr;

    [[nodiscard]] std::string target() const
    {
        if (kind == Kind::SetOrder)
            return "the layer order";
        if (kind == Kind::CreateLayer)
            return std::string("new ") + (camera ? "camera" : !script.empty() ? "3D shape" : "null") + " layer";
        if (kind == Kind::DeleteLayer)
            return "layer \"" + layerName + "\" (delete)";
        if (deferred)
            return "a new layer";
        std::string t = "layer \"" + layerName + "\"";
        if (kind == Kind::SetName)
            return t + " name";
        if (kind == Kind::SetSwitch)
            return t + (flag == AEGP_LayerFlag_LOCKED ? " lock" : " video switch");
        if (property) {
            t += std::string(" ") + property->name;
            if (dimension >= 0)
                t += std::string(" ") + "XYZ"[dimension];
        }
        if (kind == Kind::SetWiggle)
            t += " expression";
        return t;
    }
};

// --- Parsing helpers --------------------------------------------------------

[[noreturn]] void bad(const std::string &path, const std::string &message)
{
    throw ParamsError{path + ": " + message};
}

std::int64_t integerField(const Json &o, const char *key, const std::string &path, std::int64_t min, std::int64_t max)
{
    const auto v = o[key].asInteger(min, max);
    if (!v)
        bad(path + "." + key, format("must be an integer in %lld..%lld", static_cast<long long>(min),
                                     static_cast<long long>(max)));
    return *v;
}

// A value: a number (1D) or an array of `count` finite numbers in min..max
// (whole numbers when `integer`).
std::array<double, 4> numbers(const Json &j, int count, double min, double max, bool integer, const std::string &path)
{
    std::array<double, 4> out{};
    if (count == 1 && j.isNumber()) {
        out[0] = j.asNumber();
    } else if (j.isArray() && j.asArray().size() == static_cast<std::size_t>(count)) {
        for (int i = 0; i < count; ++i) {
            if (!j.asArray()[static_cast<std::size_t>(i)].isNumber())
                bad(path, "must hold numbers");
            out[static_cast<std::size_t>(i)] = j.asArray()[static_cast<std::size_t>(i)].asNumber();
        }
    } else {
        bad(path, format("must be %d number%s", count, count == 1 ? "" : "s"));
    }
    for (int i = 0; i < count; ++i) {
        const double v = out[static_cast<std::size_t>(i)];
        if (!std::isfinite(v) || v < min || v > max)
            bad(path, format("%g is outside %g..%g", v, min, max));
        if (integer && v != std::round(v))
            bad(path, format("%g must be 0 or 1", v));
    }
    return out;
}

std::vector<AEGP_KeyframeEase> eases(const Json &j, A_short dims, const std::string &path)
{
    if (j.isNull())
        return {};
    if (!j.isArray() || j.asArray().size() != static_cast<std::size_t>(dims))
        bad(path, format("must list one ease per temporal dimension (%d)", static_cast<int>(dims)));
    std::vector<AEGP_KeyframeEase> out;
    for (const Json &e : j.asArray()) {
        const double speed = e["speed"].asNumber(std::numeric_limits<double>::quiet_NaN());
        const double influence = e["influence"].asNumber(std::numeric_limits<double>::quiet_NaN());
        if (!std::isfinite(speed) || std::fabs(speed) > kMaxSpeed)
            bad(path, "speed must be a finite number");
        // AE silently clamps influence outside 0.1-100 % (measured), so it is
        // refused here instead of being changed without notice.
        if (!(influence >= 0.1 && influence <= 100.0))
            bad(path, format("influence %g is outside 0.1..100 %%", influence));
        out.push_back({speed, influence / 100.0});
    }
    return out;
}

// --- Project helpers ---------------------------------------------------------

std::string layerName(AEGP_LayerH layer)
{
    AEGP_MemHandle name = nullptr, source = nullptr;
    AE_CHECK(S().layers->AEGP_GetLayerName(S().id, layer, &name, &source));
    std::string n = takeString(name);
    std::string src = takeString(source);
    return n.empty() ? src : n;
}

AEGP_LayerH layerById(AEGP_CompH comp, A_long id)
{
    AEGP_LayerH layer = nullptr;
    if (S().layers->AEGP_GetLayerFromLayerID(comp, id, &layer) != A_Err_NONE || !layer)
        throw NotFound{format("layer id %ld is not in this composition", static_cast<long>(id))};
    return layer;
}

A_long layerId(AEGP_LayerH layer)
{
    AEGP_LayerIDVal id = 0;
    AE_CHECK(S().layers->AEGP_GetLayerID(layer, &id));
    return static_cast<A_long>(id);
}

A_long parentIdOf(AEGP_LayerH layer)
{
    AEGP_LayerH parent = nullptr;
    AE_CHECK(S().layers->AEGP_GetLayerParent(layer, &parent));
    return parent ? layerId(parent) : 0;
}

bool expressionEnabled(AEGP_StreamRefH s)
{
    AEGP_MemHandle text = nullptr;
    if (S().streams->AEGP_GetExpression(S().id, s, &text) != A_Err_NONE)
        return false; // the stream cannot have an expression
    if (takeString(text).empty())
        return false;
    A_Boolean enabled = FALSE;
    AE_CHECK(S().streams->AEGP_GetExpressionState(S().id, s, &enabled));
    return enabled != FALSE;
}

A_long keyCount(AEGP_StreamRefH s)
{
    A_long n = 0;
    AE_CHECK(S().keys->AEGP_GetStreamNumKFs(s, &n));
    return n;
}

// The value AE stores, without expressions, at comp time `t`.
std::array<double, 4> valueAt(const Op &op, const A_Time &t)
{
    AEGP_StreamValue2 v = {};
    AE_CHECK(S().streams->AEGP_GetNewStreamValue(S().id, op.stream.get(), AEGP_LTimeMode_CompTime, &t, TRUE, &v));
    const Json j = valueJson(v, op.type);
    S().streams->AEGP_DisposeStreamValue(&v);
    std::array<double, 4> out{};
    if (j.isNumber())
        out[0] = j.asNumber();
    else
        for (std::size_t i = 0; i < j.asArray().size() && i < 4; ++i)
            out[i] = j.asArray()[i].asNumber();
    return out;
}

std::array<double, 4> keyValue(const Op &op, A_long index)
{
    AEGP_StreamValue2 v = {};
    AE_CHECK(S().keys->AEGP_GetNewKeyframeValue(S().id, op.stream.get(), index, &v));
    const Json j = valueJson(v, op.type);
    S().streams->AEGP_DisposeStreamValue(&v);
    std::array<double, 4> out{};
    if (j.isNumber())
        out[0] = j.asNumber();
    else
        for (std::size_t i = 0; i < j.asArray().size() && i < 4; ++i)
            out[i] = j.asArray()[i].asNumber();
    return out;
}

bool nearlyEqual(double a, double b, bool wraps)
{
    double d = std::fabs(a - b);
    if (wraps)
        d = std::fmod(d, 360.0), d = std::min(d, 360.0 - d);
    return d <= 1e-6 * std::max({1.0, std::fabs(a), std::fabs(b)});
}

bool sameValue(const Op &op, const std::array<double, 4> &a, const std::array<double, 4> &b)
{
    const bool wraps = op.property && op.property->wraps;
    for (int i = 0; i < op.count; ++i)
        if (!nearlyEqual(a[static_cast<std::size_t>(i)], b[static_cast<std::size_t>(i)], wraps))
            return false;
    return true;
}

Json valueOut(const Op &op, const std::array<double, 4> &v)
{
    if (op.count == 1)
        return Json(v[0]);
    Json::Array a;
    for (int i = 0; i < op.count; ++i)
        a.emplace_back(v[static_cast<std::size_t>(i)]);
    return Json(std::move(a));
}

std::string timeText(const A_Time &t)
{
    return format("%.6g s", seconds(t));
}

// Modal dialogs keep calling idle hooks (docs/ipc-protocol.md), so a request
// can arrive while one is open. The main window is disabled then: refuse.
void requireNoModalDialog()
{
    HWND main = nullptr;
    if (S().util->AEGP_GetMainHWND(&main) == A_Err_NONE && main && !IsWindowEnabled(main))
        throw Busy{"After Effects has a dialog open; close it and commit again"};
}

// --- Parsing an op -----------------------------------------------------------

Kind kindFromName(const std::string &name, const std::string &path)
{
    if (name == "setValue")
        return Kind::SetValue;
    if (name == "setKey")
        return Kind::SetKey;
    if (name == "deleteKey")
        return Kind::DeleteKey;
    if (name == "setInterpolation")
        return Kind::SetInterpolation;
    if (name == "setParent")
        return Kind::SetParent;
    if (name == "setName")
        return Kind::SetName;
    if (name == "setSwitch")
        return Kind::SetSwitch;
    if (name == "setOrder")
        return Kind::SetOrder;
    if (name == "createLayer")
        return Kind::CreateLayer;
    if (name == "deleteLayer")
        return Kind::DeleteLayer;
    if (name == "setKeys")
        return Kind::SetKeys;
    if (name == "setWiggle")
        return Kind::SetWiggle;
    bad(path + ".op", "unknown op \"" + name + "\"");
}

const PropertySpec *propertyFromName(const std::string &name, const std::string &path)
{
    for (const PropertySpec &p : kProperties)
        if (name == p.name)
            return &p;
    bad(path + ".property", "SpatialAe does not write \"" + name + "\"");
}

// Opens the target stream: the property, or one separated dimension of it.
std::pair<std::string, bool> expressionOf(const Op &op);

// `fresh`: a layer this request made.
void openStream(Op &op, const Json &j, AEGP_LayerFlags flags, bool fresh)
{
    if (!(flags & AEGP_LayerFlag_LAYER_IS_3D) && !op.property->flat && op.property->owner == Owner::Any)
        throw Rejected{op.target() + ": a 2D layer only uses Position, Anchor Point, Scale, Rotation and Opacity"};
    // AE reports Scale and the Anchor Point (Point of Interest) on cameras and
    // lights, but its UI hides them unless the layer aims at the point.
    AEGP_ObjectType object = AEGP_ObjectType_NONE;
    AE_CHECK(S().layers->AEGP_GetLayerObjectType(op.layer, &object));
    const bool camera = object == AEGP_ObjectType_CAMERA, light = object == AEGP_ObjectType_LIGHT;
    switch (op.property->owner) {
    case Owner::Any: break;
    case Owner::NotCameraOrLight:
        if (camera || light)
            throw Rejected{op.target() + ": cameras and lights do not use it"};
        break;
    case Owner::Camera:
        if (!camera)
            throw Rejected{op.target() + ": only cameras have it"};
        break;
    case Owner::Light:
        if (!light)
            throw Rejected{op.target() + ": only lights have it"};
        break;
    }
    if (camera || light) {
        if (op.property->stream == AEGP_LayerStream_ANCHORPOINT && !(flags & AEGP_LayerFlag_LOOK_AT_POI))
            throw Rejected{op.target() + ": the layer does not aim at a point of interest"};
    }
    A_Boolean legal = FALSE;
    AE_CHECK(S().streams->AEGP_IsStreamLegal(op.layer, op.property->stream, &legal));
    if (!legal)
        throw Rejected{op.target() + ": the layer has no such property"};
    Stream leader;
    AE_CHECK(S().streams->AEGP_GetNewLayerStream(S().id, op.layer, op.property->stream, leader.out()));

    A_Boolean isLeader = FALSE, separated = FALSE;
    if (S().dynamic->AEGP_IsSeparationLeader(leader.get(), &isLeader) == A_Err_NONE && isLeader)
        AE_CHECK(S().dynamic->AEGP_AreDimensionsSeparated(leader.get(), &separated));
    if (j.contains("dimension")) {
        if (!separated)
            bad(op.path + ".dimension", "the property's dimensions are not separated");
        A_short dims = 0;
        AE_CHECK(S().keys->AEGP_GetStreamValueDimensionality(leader.get(), &dims));
        op.dimension = static_cast<int>(integerField(j, "dimension", op.path, 0, dims - 1));
        AE_CHECK(S().dynamic->AEGP_GetSeparationFollower(leader.get(), static_cast<A_short>(op.dimension),
                                                         op.stream.out()));
        if (!op.stream.get())
            throw HostFailure{op.target() + ": After Effects returned no stream for this dimension"};
    } else {
        if (separated)
            throw Rejected{op.target() + ": its dimensions are separated; edit X, Y and Z Position one by one"};
        op.stream = std::move(leader);
    }
    op.type = streamType(op.stream.get());
    op.count = valueCount(op.type);
    if (op.count < 1 || op.count > 4)
        throw Rejected{op.target() + ": unsupported value type"};
    // Its own expression on a new shape layer keeps the value written here.
    if (expressionEnabled(op.stream.get()) && !(fresh && expressionOf(op).first == kSpinOnOwnRotation))
        throw Rejected{op.target() + ": it is driven by an enabled expression; SpatialAe does not write under it"};
}

// The layer ids of the comp, top to bottom.
std::vector<A_long> layerOrder(AEGP_CompH comp)
{
    A_long n = 0;
    AE_CHECK(S().layers->AEGP_GetCompNumLayers(comp, &n));
    std::vector<A_long> ids;
    for (A_long i = 0; i < n; ++i) {
        AEGP_LayerH layer = nullptr;
        AE_CHECK(S().layers->AEGP_GetCompLayerByIndex(comp, i, &layer));
        ids.push_back(layerId(layer));
    }
    return ids;
}

bool flagOf(AEGP_LayerH layer, AEGP_LayerFlags flag)
{
    AEGP_LayerFlags flags = 0;
    AE_CHECK(S().layers->AEGP_GetLayerFlags(layer, &flags));
    return (flags & flag) != 0;
}

// Strict UTF-8 to UTF-16; nothing for invalid text.
std::optional<std::wstring> wideName(const std::string &text)
{
    if (text.empty())
        return std::wstring{};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                      nullptr, 0);
    if (n <= 0)
        return std::nullopt;
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

// Raw layer name (empty when the layer shows its source name).
std::string ownName(AEGP_LayerH layer)
{
    AEGP_MemHandle name = nullptr, source = nullptr;
    AE_CHECK(S().layers->AEGP_GetLayerName(S().id, layer, &name, &source));
    std::string n = takeString(name);
    takeString(source);
    return n;
}

void checkExpect(const Op &op, const Json &expect, const A_Time &now)
{
    if (expect.isNull())
        return;
    if (!expect.isObject())
        bad(op.path + ".expect", "must be an object");
    const std::string changed = op.target() + " changed in After Effects since SpatialAe read it";
    if (op.kind == Kind::SetName || op.kind == Kind::DeleteLayer) {
        if (expect.contains("name") && (!expect["name"].isString() || ownName(op.layer) != expect["name"].asString()))
            throw Conflict{changed};
        return;
    }
    if (op.kind == Kind::SetSwitch) {
        if (expect.contains("value") && (!expect["value"].isBool() || flagOf(op.layer, op.flag) != expect["value"].asBool()))
            throw Conflict{changed};
        return;
    }
    if (op.kind == Kind::SetOrder) {
        if (expect.contains("order")) {
            const Json &want = expect["order"];
            const std::vector<A_long> actual = layerOrder(op.comp);
            bool same = want.isArray() && want.asArray().size() == actual.size();
            for (std::size_t i = 0; same && i < actual.size(); ++i)
                same = want.asArray()[i].asInteger(0, std::numeric_limits<A_long>::max()) == actual[i];
            if (!same)
                throw Conflict{changed};
        }
        return;
    }
    if (expect.contains("parentId")) {
        const A_long want = static_cast<A_long>(
            integerField(expect, "parentId", op.path + ".expect", 0, std::numeric_limits<A_long>::max()));
        if (parentIdOf(op.layer) != want)
            throw Conflict{"layer \"" + op.layerName + "\": its parent changed in After Effects since SpatialAe read it"};
    }
    if (!op.property)
        return;
    if (expect.contains("keys")) {
        const auto want = integerField(expect, "keys", op.path + ".expect", 0, std::numeric_limits<A_long>::max());
        if (keyCount(op.stream.get()) != want)
            throw Conflict{changed + " (keyframes)"};
    }
    if (expect.contains("value")) {
        const std::array<double, 4> want = numbers(expect["value"], op.count, -std::numeric_limits<double>::max(),
                                                   std::numeric_limits<double>::max(), false, op.path + ".expect.value");
        const A_Time at = op.time.value_or(now);
        if (!sameValue(op, valueAt(op, at), want))
            throw Conflict{changed};
    }
}

using StreamKey = std::tuple<A_long, std::string, int>;
// An exact time as a reduced fraction; (-1, 1) for ops without a time.
using TimeKey = std::pair<std::int64_t, std::int64_t>;

TimeKey timeKey(const std::optional<A_Time> &t)
{
    if (!t || t->scale == 0)
        return {-1, 1};
    const std::int64_t v = t->value, s = static_cast<std::int64_t>(t->scale);
    const std::int64_t g = std::gcd(v < 0 ? -v : v, s);
    return g ? TimeKey{v / g, s / g} : TimeKey{0, 1};
}

StreamKey keyOf(const Op &op)
{
    const char *what = op.property                    ? op.property->name
                       : op.kind == Kind::SetName     ? "#name"
                       : op.kind == Kind::SetOrder    ? "#order"
                       : op.kind == Kind::CreateLayer ? "#create"
                       : op.kind == Kind::DeleteLayer ? "#delete"
                       : op.kind == Kind::SetSwitch   ? (op.flag == AEGP_LayerFlag_LOCKED ? "#locked" : "#video")
                                                      : "#parent";
    return {op.layerId, what, op.dimension};
}


// The comp time of key `i` of a SetKeys op.
A_Time keyTime(const Op &op, std::size_t i)
{
    A_Time t = *op.time; // the same scale as step (checked while parsing)
    t.value += static_cast<A_long>(i) * op.step->value;
    return t;
}

// Ends a batch of added keys however it goes: EndAddKeyframes(FALSE) drops
// them, so a failure leaves the property as it was.
class KeyBatch
{
public:
    explicit KeyBatch(AEGP_StreamRefH stream) { AE_CHECK(S().keys->AEGP_StartAddKeyframes(stream, &m_batch)); }
    ~KeyBatch()
    {
        if (m_batch)
            S().keys->AEGP_EndAddKeyframes(FALSE, m_batch);
    }
    KeyBatch(const KeyBatch &) = delete;
    KeyBatch &operator=(const KeyBatch &) = delete;
    void add(const A_Time &t, const AEGP_StreamValue2 &v)
    {
        A_long index = 0;
        AE_CHECK(S().keys->AEGP_AddKeyframes(m_batch, AEGP_LTimeMode_CompTime, &t, &index));
        AE_CHECK(S().keys->AEGP_SetAddKeyframe(m_batch, index, &v));
    }
    void finish()
    {
        const AEGP_AddKeyframesInfoH batch = m_batch;
        m_batch = nullptr;
        AE_CHECK(S().keys->AEGP_EndAddKeyframes(TRUE, batch));
    }

private:
    AEGP_AddKeyframesInfoH m_batch = nullptr;
};

// The expression's text now, and whether it is on.
std::pair<std::string, bool> expressionOf(const Op &op)
{
    AEGP_MemHandle text = nullptr;
    AE_CHECK(S().streams->AEGP_GetExpression(S().id, op.stream.get(), &text));
    std::string t = takeString(text);
    A_Boolean on = FALSE;
    AE_CHECK(S().streams->AEGP_GetExpressionState(S().id, op.stream.get(), &on));
    return {std::move(t), on != FALSE};
}

// Runs a script; its result or error as text (UTF-8).
std::string runScript(const std::string &script)
{
    // AE_GeneralPlug.h, UtilitySuite6: the result and the error are strings
    // in the encoding asked for (FALSE: UTF-8), both optional.
    A_Boolean available = FALSE;
    AE_CHECK(S().util->AEGP_IsScriptingAvailable(&available));
    if (!available)
        throw HostFailure{"After Effects' scripting is not available"};
    AEGP_MemHandle result = nullptr, error = nullptr;
    const A_Err err = S().util->AEGP_ExecuteScript(S().id, script.c_str(), FALSE, &result, &error);
    const auto take = [](AEGP_MemHandle handle) {
        std::string out;
        if (!handle)
            return out;
        void *p = nullptr;
        AEGP_MemSize size = 0;
        if (S().memory->AEGP_GetMemHandleSize(handle, &size) == A_Err_NONE &&
            S().memory->AEGP_LockMemHandle(handle, &p) == A_Err_NONE && p) {
            const char *text = static_cast<const char *>(p);
            out.assign(text, strnlen(text, static_cast<std::size_t>(size)));
            S().memory->AEGP_UnlockMemHandle(handle);
        }
        S().memory->AEGP_FreeMemHandle(handle);
        return out;
    };
    const std::string text = take(result), why = take(error);
    if (!why.empty())
        return "ERROR:" + why;
    check("AEGP_ExecuteScript", err);
    return text;
}

// --- Writing and reading back --------------------------------------------------

void write(Op &op)
{
    switch (op.kind) {
    case Kind::CreateLayer: {
        AEGP_LayerH layer = nullptr;
        const auto *name = reinterpret_cast<const A_UTF16Char *>(op.name.c_str());
        if (op.camera) {
            AE_CHECK(S().comps->AEGP_CreateCameraInComp(name, op.center, op.comp, &layer));
            // Two-node: Auto-Orient towards Point of Interest; one-node: off.
            if (flagOf(layer, AEGP_LayerFlag_LOOK_AT_POI) != op.twoNode)
                AE_CHECK(S().layers->AEGP_SetLayerFlag(layer, AEGP_LayerFlag_LOOK_AT_POI, op.twoNode ? TRUE : FALSE));
        } else if (!op.script.empty()) {
            const ShapeScriptResult made = readShapeScriptResult(runScript(op.script));
            if (!made.error.empty() || made.layerId > std::numeric_limits<A_long>::max())
                throw HostFailure{made.error};
            layer = layerById(op.comp, static_cast<A_long>(made.layerId));
        } else {
            AE_CHECK(S().comps->AEGP_CreateNullInComp(name, op.comp, nullptr, &layer));
            AE_CHECK(S().layers->AEGP_SetLayerFlag(layer, AEGP_LayerFlag_LAYER_IS_3D, TRUE));
        }
        if (op.separatePosition) {
            // AE_GeneralPlug.h: AEGP_SetDimensionsSeparated, valid on a
            // separation leader (Position is one).
            Stream position;
            AE_CHECK(S().streams->AEGP_GetNewLayerStream(S().id, layer, AEGP_LayerStream_POSITION, position.out()));
            A_Boolean leader = FALSE;
            AE_CHECK(S().dynamic->AEGP_IsSeparationLeader(position.get(), &leader));
            if (!leader)
                throw HostFailure{"After Effects cannot separate the new layer's Position"};
            AE_CHECK(S().dynamic->AEGP_SetDimensionsSeparated(position.get(), TRUE));
        }
        // AE_GeneralPlug.h: AEGP_SetLayerInPointAndDuration, undoable.
        if (op.inPoint && op.duration)
            AE_CHECK(S().layers->AEGP_SetLayerInPointAndDuration(layer, AEGP_LTimeMode_CompTime, &*op.inPoint,
                                                                 &*op.duration));
        AEGP_LayerIDVal id = 0;
        AE_CHECK(S().layers->AEGP_GetLayerID(layer, &id));
        op.layer = layer;
        op.layerId = id;
        op.layerName = layerName(layer);
        break;
    }
    case Kind::SetValue: {
        AEGP_StreamValue2 v = makeValue(op.stream.get(), op.type, op.value.data());
        AE_CHECK(S().streams->AEGP_SetStreamValue(S().id, op.stream.get(), &v));
        break;
    }
    case Kind::SetKey: {
        std::optional<A_long> index = keyIndexAt(op.stream.get(), *op.time);
        if (!index) {
            A_long added = 0;
            AE_CHECK(S().keys->AEGP_InsertKeyframe(op.stream.get(), AEGP_LTimeMode_CompTime, &*op.time, &added));
            index = added;
        }
        const AEGP_StreamValue2 v = makeValue(op.stream.get(), op.type, op.value.data());
        AE_CHECK(S().keys->AEGP_SetKeyframeValue(op.stream.get(), *index, &v));
        break;
    }
    case Kind::SetKeys: {
        {
            KeyBatch batch(op.stream.get());
            for (std::size_t i = 0; i < op.values.size(); ++i)
                batch.add(keyTime(op, i), makeValue(op.stream.get(), op.type, op.values[i].data()));
            batch.finish();
        }
        const A_long n = keyCount(op.stream.get());
        if (n != static_cast<A_long>(op.values.size()))
            throw HostFailure{op.target() + format(": After Effects made %ld of %zu keyframes", static_cast<long>(n),
                                                   op.values.size())};
        // Straight between frames, whatever this After Effects' defaults for
        // new keyframes are.
        const bool spatial = op.type == AEGP_StreamType_TwoD_SPATIAL || op.type == AEGP_StreamType_ThreeD_SPATIAL;
        const std::array<double, 4> none{};
        for (A_long k = 0; k < n; ++k) {
            AE_CHECK(S().keys->AEGP_SetKeyframeInterpolation(op.stream.get(), k, AEGP_KeyInterp_LINEAR,
                                                             AEGP_KeyInterp_LINEAR));
            if (!spatial)
                continue;
            AE_CHECK(S().keys->AEGP_SetKeyframeFlag(op.stream.get(), k, AEGP_KeyframeFlag_SPATIAL_AUTOBEZIER, FALSE));
            AE_CHECK(S().keys->AEGP_SetKeyframeFlag(op.stream.get(), k, AEGP_KeyframeFlag_SPATIAL_CONTINUOUS, FALSE));
            const AEGP_StreamValue2 zero = makeValue(op.stream.get(), op.type, none.data());
            AE_CHECK(S().keys->AEGP_SetKeyframeSpatialTangents(op.stream.get(), k, &zero, &zero));
        }
        break;
    }
    case Kind::SetWiggle:
        AE_CHECK(S().streams->AEGP_SetExpression(S().id, op.stream.get(),
                                                 reinterpret_cast<const A_UTF16Char *>(op.expression.c_str())));
        AE_CHECK(S().streams->AEGP_SetExpressionState(S().id, op.stream.get(), TRUE));
        break;
    case Kind::DeleteKey: {
        const std::optional<A_long> index = keyIndexAt(op.stream.get(), *op.time);
        if (!index)
            throw HostFailure{op.target() + ": no keyframe at " + timeText(*op.time)};
        AE_CHECK(S().keys->AEGP_DeleteKeyframe(op.stream.get(), *index));
        break;
    }
    case Kind::SetInterpolation: {
        const std::optional<A_long> index = keyIndexAt(op.stream.get(), *op.time);
        if (!index)
            throw HostFailure{op.target() + ": no keyframe at " + timeText(*op.time)};
        AE_CHECK(S().keys->AEGP_SetKeyframeInterpolation(op.stream.get(), *index, op.in, op.out));
        for (std::size_t d = 0; d < op.inEase.size(); ++d)
            AE_CHECK(S().keys->AEGP_SetKeyframeTemporalEase(op.stream.get(), *index, static_cast<A_long>(d),
                                                            &op.inEase[d], &op.outEase[d]));
        if (op.continuous)
            AE_CHECK(S().keys->AEGP_SetKeyframeFlag(op.stream.get(), *index, AEGP_KeyframeFlag_TEMPORAL_CONTINUOUS,
                                                    *op.continuous ? TRUE : FALSE));
        if (op.autoBezier)
            AE_CHECK(S().keys->AEGP_SetKeyframeFlag(op.stream.get(), *index, AEGP_KeyframeFlag_TEMPORAL_AUTOBEZIER,
                                                    *op.autoBezier ? TRUE : FALSE));
        // Auto-Bezier off before the tangents, so AE does not recompute them.
        if (op.spatialAutoBezier)
            AE_CHECK(S().keys->AEGP_SetKeyframeFlag(op.stream.get(), *index, AEGP_KeyframeFlag_SPATIAL_AUTOBEZIER,
                                                    *op.spatialAutoBezier ? TRUE : FALSE));
        if (op.spatialContinuous)
            AE_CHECK(S().keys->AEGP_SetKeyframeFlag(op.stream.get(), *index, AEGP_KeyframeFlag_SPATIAL_CONTINUOUS,
                                                    *op.spatialContinuous ? TRUE : FALSE));
        if (op.inTangent && op.outTangent) {
            const AEGP_StreamValue2 inT = makeValue(op.stream.get(), op.type, op.inTangent->data());
            const AEGP_StreamValue2 outT = makeValue(op.stream.get(), op.type, op.outTangent->data());
            AE_CHECK(S().keys->AEGP_SetKeyframeSpatialTangents(op.stream.get(), *index, &inT, &outT));
        }
        break;
    }
    case Kind::SetParent:
        AE_CHECK(S().layers->AEGP_SetLayerParent(op.layer, op.parent));
        break;
    case Kind::DeleteLayer:
        AE_CHECK(S().layers->AEGP_DeleteLayer(op.layer));
        op.layer = nullptr;
        break;
    case Kind::SetName:
        AE_CHECK(S().layers->AEGP_SetLayerName(op.layer, reinterpret_cast<const A_UTF16Char *>(op.name.c_str())));
        break;
    case Kind::SetSwitch:
        AE_CHECK(S().layers->AEGP_SetLayerFlag(op.layer, op.flag, op.on ? TRUE : FALSE));
        break;
    case Kind::SetOrder: {
        // Only unlocked layers are moved (a locked one cannot be, as in AE's
        // UI); validation made sure the locked ones keep their relative
        // order, so moving the others reaches the order asked for.
        // Top to bottom: place the layer that belongs at i; when a locked
        // layer belongs there, move the unlocked layers above it to the
        // bottom until it is (each gets placed again further down).
        const std::size_t n = op.order.size();
        std::size_t guard = 0;
        for (std::size_t i = 0; i < n; ++i) {
            for (;;) {
                if (++guard > n * n + n + 8)
                    throw HostFailure{"the layer order did not converge"};
                AEGP_LayerH at = nullptr;
                AE_CHECK(S().layers->AEGP_GetCompLayerByIndex(op.comp, static_cast<A_long>(i), &at));
                const A_long atId = layerId(at);
                if (atId == op.order[i])
                    break;
                if (!op.lockedAtOrder.count(op.order[i])) {
                    AE_CHECK(S().layers->AEGP_ReorderLayer(op.orderLayers[i], static_cast<A_long>(i)));
                    continue;
                }
                if (op.lockedAtOrder.count(atId))
                    throw HostFailure{"a locked layer is in the way of the new order"};
                AE_CHECK(S().layers->AEGP_ReorderLayer(at, static_cast<A_long>(n - 1)));
            }
        }
        break;
    }
    }
    op.applied = true;
}

bool sameEase(const AEGP_KeyframeEase &a, const AEGP_KeyframeEase &b)
{
    return nearlyEqual(a.speedF, b.speedF, false) && nearlyEqual(a.influenceF, b.influenceF, false);
}

// What AE holds now for this op, and whether it is what was asked.
Json readBack(const Op &op, const A_Time &now)
{
    Json r(Json::Object{});
    bool ok = false;
    switch (op.kind) {
    case Kind::CreateLayer: {
        r.set("tempId", static_cast<std::int64_t>(op.tempId));
        r.set("layerId", static_cast<std::int64_t>(op.layerId));
        const AEGP_LayerH layer = layerById(op.comp, op.layerId);
        ok = flagOf(layer, AEGP_LayerFlag_LAYER_IS_3D) &&
             (!op.camera || flagOf(layer, AEGP_LayerFlag_LOOK_AT_POI) == op.twoNode);
        if (ok && !op.script.empty()) {
            // The depth its expression gives: the renderer extrudes it.
            Stream depth;
            AE_CHECK(S().streams->AEGP_GetNewLayerStream(S().id, layer, AEGP_LayerStream_EXTRUSION_DEPTH, depth.out()));
            AEGP_StreamValue2 v = {};
            AE_CHECK(S().streams->AEGP_GetNewStreamValue(S().id, depth.get(), AEGP_LTimeMode_CompTime, &now, FALSE, &v));
            r.set("extrusionDepth", v.val.one_d);
            ok = std::abs(v.val.one_d - op.extrusion) < 1e-3;
            S().streams->AEGP_DisposeStreamValue(&v);
        }
        if (ok && op.separatePosition) {
            Stream position;
            AE_CHECK(S().streams->AEGP_GetNewLayerStream(S().id, layer, AEGP_LayerStream_POSITION, position.out()));
            A_Boolean separated = FALSE;
            AE_CHECK(S().dynamic->AEGP_AreDimensionsSeparated(position.get(), &separated));
            ok = separated != FALSE;
            r.set("separatePosition", ok);
        }
        if (ok && op.inPoint && op.duration) {
            A_Time in{}, length{};
            AE_CHECK(S().layers->AEGP_GetLayerInPoint(layer, AEGP_LTimeMode_CompTime, &in));
            AE_CHECK(S().layers->AEGP_GetLayerDuration(layer, AEGP_LTimeMode_CompTime, &length));
            ok = sameTime(in, *op.inPoint) && sameTime(length, *op.duration);
            r.set("trimmed", ok);
        }
        break;
    }
    case Kind::DeleteLayer: {
        bool gone = true;
        for (const A_long id : layerOrder(op.comp))
            gone = gone && id != op.layerId;
        r.set("deleted", gone);
        ok = gone;
        break;
    }
    case Kind::SetValue: {
        const auto actual = valueAt(op, now);
        r.set("value", valueOut(op, actual));
        ok = sameValue(op, actual, op.value) && keyCount(op.stream.get()) == 0;
        break;
    }
    case Kind::SetKey: {
        const std::optional<A_long> index = keyIndexAt(op.stream.get(), *op.time);
        r.set("keyExists", index.has_value());
        if (index) {
            const auto actual = keyValue(op, *index);
            r.set("value", valueOut(op, actual));
            ok = sameValue(op, actual, op.value);
        }
        break;
    }
    case Kind::SetKeys: {
        const A_long n = keyCount(op.stream.get());
        r.set("keys", static_cast<std::int64_t>(n));
        ok = n == static_cast<A_long>(op.values.size());
        for (A_long k = 0; ok && k < n; ++k) {
            A_Time t{};
            AE_CHECK(S().keys->AEGP_GetKeyframeTime(op.stream.get(), k, AEGP_LTimeMode_CompTime, &t));
            AEGP_KeyframeInterpolationType in = AEGP_KeyInterp_NONE, out = AEGP_KeyInterp_NONE;
            AE_CHECK(S().keys->AEGP_GetKeyframeInterpolation(op.stream.get(), k, &in, &out));
            ok = sameTime(t, keyTime(op, static_cast<std::size_t>(k))) && in == AEGP_KeyInterp_LINEAR &&
                 out == AEGP_KeyInterp_LINEAR &&
                 sameValue(op, keyValue(op, k), op.values[static_cast<std::size_t>(k)]);
            if (!ok)
                r.set("firstDifference", seconds(t));
        }
        break;
    }
    case Kind::SetWiggle: {
        const auto [text, on] = expressionOf(op);
        r.set("expression", text);
        r.set("enabled", on);
        ok = on && wideName(text) == op.expression;
        break;
    }
    case Kind::DeleteKey:
        ok = !keyIndexAt(op.stream.get(), *op.time).has_value();
        r.set("keyExists", !ok);
        break;
    case Kind::SetInterpolation: {
        const std::optional<A_long> index = keyIndexAt(op.stream.get(), *op.time);
        if (!index)
            break;
        const Json key = readKeyframe(op.stream.get(), op.type, *index);
        r.set("keyframe", key);
        AEGP_KeyframeInterpolationType in = AEGP_KeyInterp_NONE, out = AEGP_KeyInterp_NONE;
        AE_CHECK(S().keys->AEGP_GetKeyframeInterpolation(op.stream.get(), *index, &in, &out));
        ok = in == op.in && out == op.out;
        for (std::size_t d = 0; ok && d < op.inEase.size(); ++d) {
            AEGP_KeyframeEase i = {}, o = {};
            AE_CHECK(S().keys->AEGP_GetKeyframeTemporalEase(op.stream.get(), *index, static_cast<A_long>(d), &i, &o));
            // AE does not store the ease of a Hold side (measured in AE 26.3);
            // it has no effect there, so it is not compared.
            ok = (op.in == AEGP_KeyInterp_HOLD || sameEase(i, op.inEase[d])) &&
                 (op.out == AEGP_KeyInterp_HOLD || sameEase(o, op.outEase[d]));
        }
        AEGP_KeyframeFlags flags = AEGP_KeyframeFlag_NONE;
        AE_CHECK(S().keys->AEGP_GetKeyframeFlags(op.stream.get(), *index, &flags));
        if (op.continuous)
            ok = ok && (((flags & AEGP_KeyframeFlag_TEMPORAL_CONTINUOUS) != 0) == *op.continuous);
        if (op.autoBezier)
            ok = ok && (((flags & AEGP_KeyframeFlag_TEMPORAL_AUTOBEZIER) != 0) == *op.autoBezier);
        if (op.spatialAutoBezier)
            ok = ok && (((flags & AEGP_KeyframeFlag_SPATIAL_AUTOBEZIER) != 0) == *op.spatialAutoBezier);
        if (op.spatialContinuous)
            ok = ok && (((flags & AEGP_KeyframeFlag_SPATIAL_CONTINUOUS) != 0) == *op.spatialContinuous);
        if (ok && op.inTangent && op.outTangent) {
            AEGP_StreamValue2 inT = {}, outT = {};
            AE_CHECK(S().keys->AEGP_GetNewKeyframeSpatialTangents(S().id, op.stream.get(), *index, &inT, &outT));
            const auto sameTangent = [&](const AEGP_StreamValue2 &v, const std::array<double, 4> &want) {
                const double got[3] = {op.type == AEGP_StreamType_ThreeD_SPATIAL ? v.val.three_d.x : v.val.two_d.x,
                                       op.type == AEGP_StreamType_ThreeD_SPATIAL ? v.val.three_d.y : v.val.two_d.y,
                                       op.type == AEGP_StreamType_ThreeD_SPATIAL ? v.val.three_d.z : 0.0};
                for (int d = 0; d < op.count; ++d)
                    if (!(std::abs(got[d] - want[static_cast<std::size_t>(d)]) <=
                          1e-3 * std::max(1.0, std::abs(want[static_cast<std::size_t>(d)]))))
                        return false;
                return true;
            };
            ok = sameTangent(inT, *op.inTangent) && sameTangent(outT, *op.outTangent);
            S().streams->AEGP_DisposeStreamValue(&inT);
            S().streams->AEGP_DisposeStreamValue(&outT);
        }
        break;
    }
    case Kind::SetParent: {
        const A_long actual = parentIdOf(op.layer);
        r.set("parentId", static_cast<std::int64_t>(actual));
        ok = actual == op.parentId;
        break;
    }
    case Kind::SetName: {
        const std::string actual = ownName(op.layer);
        r.set("name", actual);
        ok = wideName(actual) == op.name;
        break;
    }
    case Kind::SetSwitch: {
        const bool actual = flagOf(op.layer, op.flag);
        r.set("value", actual);
        ok = actual == op.on;
        break;
    }
    case Kind::SetOrder: {
        const std::vector<A_long> actual = layerOrder(op.comp);
        Json::Array a;
        for (const A_long id : actual)
            a.emplace_back(static_cast<std::int64_t>(id));
        r.set("order", Json(std::move(a)));
        ok = actual == op.order;
        break;
    }
    }
    r.set("ok", ok);
    return r;
}

// Ops of different passes on one target do not replace each other: a key's
// value and its interpolation, a property's value and its expression.
int passOf(const Op &op)
{
    return op.kind == Kind::SetInterpolation ? 1 : op.kind == Kind::SetWiggle ? 2 : 0;
}

class UndoGroup
{
public:
    explicit UndoGroup(const std::string &name) { AE_CHECK(S().util->AEGP_StartUndoGroup(name.c_str())); }
    ~UndoGroup() { S().util->AEGP_EndUndoGroup(); }
    UndoGroup(const UndoGroup &) = delete;
    UndoGroup &operator=(const UndoGroup &) = delete;
};

} // namespace

Json applyEdits(const Json &params)
{
    const auto began = std::chrono::steady_clock::now();
    if (!params.isObject())
        throw ParamsError{"params must be an object"};
    const std::int64_t compId = integerField(params, "compId", "params", 1, std::numeric_limits<A_long>::max());
    const std::string &label = params["label"].asString();
    if (label.empty() || label.size() > kMaxLabel)
        bad("label", format("must be 1-%zu characters", kMaxLabel));
    for (char c : label)
        if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7e)
            bad("label", "must be printable ASCII (it names the undo step in After Effects)");
    const Json &opsJson = params["ops"];
    if (!opsJson.isArray() || opsJson.asArray().empty() || opsJson.asArray().size() > kMaxOps)
        bad("ops", format("must be an array of 1-%zu ops", kMaxOps));

    QuietErrors quiet;
    requireNoModalDialog();
    AEGP_ItemH item = findComp(compId);
    AEGP_CompH comp = nullptr;
    AE_CHECK(S().comps->AEGP_GetCompFromItem(item, &comp));
    A_Time now{}, duration{};
    AE_CHECK(S().items->AEGP_GetItemCurrentTime(item, &now));
    AE_CHECK(S().items->AEGP_GetItemDuration(item, &duration));

    // --- 1. Validate everything ---------------------------------------------
    std::vector<Op> ops;
    ops.reserve(opsJson.asArray().size());
    std::map<A_long, A_long> parents;      // layer -> parent after the ops so far
    std::map<A_long, bool> locks;          // layer -> locked after the ops so far
    bool orderSeen = false;
    std::set<std::pair<StreamKey, TimeKey>> keysAdded; // keys earlier ops create
    // New layers: temporary id -> the id AE gave it (filled while writing).
    std::map<A_long, A_long> created;
    std::set<A_long> tempIds;   // createLayer ops of this request
    std::set<A_long> newLayers; // ids AE gave them
    A_long compWidth = 0, compHeight = 0;
    AE_CHECK(S().items->AEGP_GetItemDimensions(item, &compWidth, &compHeight));
    auto layerIdField = [&](const Json &j, const char *key, const std::string &path, bool allowNone) -> A_long {
        const Json &v = j[key];
        if (const auto temp = v.asInteger(std::numeric_limits<A_long>::min(), -1)) {
            const auto it = created.find(static_cast<A_long>(*temp));
            if (it == created.end())
                bad(path + "." + key, "names a new layer that does not exist");
            return it->second;
        }
        return static_cast<A_long>(integerField(j, key, path, allowNone ? 0 : 1, std::numeric_limits<A_long>::max()));
    };
    auto namesNewLayer = [&](const Json &j) {
        for (const char *key : {"layerId", "parentId"})
            if (const auto temp = j[key].asInteger(std::numeric_limits<A_long>::min(), -1)) {
                if (!tempIds.count(static_cast<A_long>(*temp)))
                    return -1; // invalid
                return 1;
            }
        return 0;
    };
    auto parse = [&](const Json &j, std::size_t i) -> Op {
        Op op;
        op.index = i;
        op.path = format("ops[%zu]", i);
        if (!j.isObject())
            bad(op.path, "must be an object");
        op.kind = kindFromName(j["op"].asString(), op.path);
        op.comp = comp;
        auto lockedNow = [&](AEGP_LayerH layer, A_long id) {
            const auto it = locks.find(id);
            return it != locks.end() ? it->second : flagOf(layer, AEGP_LayerFlag_LOCKED);
        };

        if (op.kind == Kind::SetOrder) {
            if (orderSeen)
                bad(op.path, "only one setOrder op per request");
            orderSeen = true;
            const std::vector<A_long> current = layerOrder(comp);
            const Json &list = j["order"];
            if (!list.isArray() || list.asArray().size() != current.size())
                bad(op.path + ".order", format("must list all %zu layers of the comp", current.size()));
            std::set<A_long> seen;
            for (const Json &v : list.asArray()) {
                const auto id = v.asInteger(1, std::numeric_limits<A_long>::max());
                if (!id || !seen.insert(static_cast<A_long>(*id)).second)
                    bad(op.path + ".order", "must list each layer id once");
                op.order.push_back(static_cast<A_long>(*id));
                op.orderLayers.push_back(layerById(comp, static_cast<A_long>(*id)));
            }
            std::vector<A_long> lockedBefore, lockedAfter;
            for (std::size_t k = 0; k < op.order.size(); ++k)
                if (lockedNow(op.orderLayers[k], op.order[k]))
                    op.lockedAtOrder.insert(op.order[k]);
            for (const A_long id : current)
                if (op.lockedAtOrder.count(id))
                    lockedBefore.push_back(id);
            for (const A_long id : op.order)
                if (op.lockedAtOrder.count(id))
                    lockedAfter.push_back(id);
            if (lockedBefore != lockedAfter)
                throw Rejected{"the new layer order moves locked layers past each other; unlock them first"};
            checkExpect(op, j["expect"], now);
            return op;
        }

        op.layerId = layerIdField(j, "layerId", op.path, false);
        op.layer = layerById(comp, op.layerId);
        op.layerName = layerName(op.layer);

        AEGP_LayerFlags flags = 0;
        AE_CHECK(S().layers->AEGP_GetLayerFlags(op.layer, &flags));
        if (op.kind == Kind::SetSwitch) {
            const std::string &which = j["switch"].asString();
            if (which == "video")
                op.flag = AEGP_LayerFlag_VIDEO_ACTIVE;
            else if (which == "locked")
                op.flag = AEGP_LayerFlag_LOCKED;
            else
                bad(op.path + ".switch", "must be \"video\" or \"locked\"");
            if (!j["value"].isBool())
                bad(op.path + ".value", "must be true or false");
            op.on = j["value"].asBool();
        }
        const bool lockOp = op.kind == Kind::SetSwitch && op.flag == AEGP_LayerFlag_LOCKED;
        if (!lockOp && lockedNow(op.layer, op.layerId))
            throw Rejected{"layer \"" + op.layerName + "\" is locked in After Effects; unlock it to edit it"};
        if (lockOp)
            locks[op.layerId] = op.on;

        if (op.kind == Kind::SetName) {
            if (!j["name"].isString())
                bad(op.path + ".name", "must be a string");
            const std::optional<std::wstring> name = wideName(j["name"].asString());
            if (!name)
                bad(op.path + ".name", "must be valid UTF-8");
            if (name->empty() || name->size() > kMaxName)
                bad(op.path + ".name", format("must have 1-%zu characters", kMaxName));
            for (const wchar_t c : *name)
                if (c < 0x20 || c == 0x7f)
                    bad(op.path + ".name", "must not contain control characters");
            if (name->find_first_not_of(L" \t") == std::wstring::npos)
                bad(op.path + ".name", "must not be blank");
            op.name = *name;
        } else if (op.kind == Kind::SetSwitch) {
            // parsed above
        } else if (op.kind == Kind::DeleteLayer) {
            if (op.layerId <= 0 || newLayers.count(op.layerId))
                bad(op.path + ".layerId", "deleteLayer names a layer the comp had before this request");
            // A child would be unparented by AE: the client unparents first.
            auto parentOf = [&](A_long id) -> A_long {
                const auto it = parents.find(id);
                return it != parents.end() ? it->second : parentIdOf(layerById(comp, id));
            };
            for (const A_long id : layerOrder(comp))
                if (id != op.layerId && parentOf(id) == op.layerId)
                    throw Rejected{"layer \"" + op.layerName + "\" is a parent; unparent its children first"};
        } else if (op.kind == Kind::SetParent) {
            op.parentId = layerIdField(j, "parentId", op.path, true);
            if (op.parentId == op.layerId)
                throw Rejected{"layer \"" + op.layerName + "\" cannot be its own parent"};
            if (op.parentId != 0)
                op.parent = layerById(comp, op.parentId);
            // Simulate the parenting so far and refuse a cycle.
            auto parentOf = [&](A_long id) -> A_long {
                const auto it = parents.find(id);
                return it != parents.end() ? it->second : parentIdOf(layerById(comp, id));
            };
            for (A_long p = op.parentId; p != 0; p = parentOf(p))
                if (p == op.layerId)
                    throw Rejected{"layer \"" + op.layerName + "\": that parent is one of its children"};
            parents[op.layerId] = op.parentId;
        } else {
            op.property = propertyFromName(j["property"].asString(), op.path);
            openStream(op, j, flags, newLayers.count(op.layerId) != 0);
        }

        if (op.kind == Kind::SetKey || op.kind == Kind::DeleteKey || op.kind == Kind::SetInterpolation) {
            op.time = timeFromJson(j["time"]);
            if (!op.time)
                bad(op.path + ".time", "must be [value, scale] with scale > 0");
        }

        switch (op.kind) {
        case Kind::SetValue:
            op.value = numbers(j["value"], op.count, op.property->min, op.property->max, op.property->integer,
                               op.path + ".value");
            if (keyCount(op.stream.get()) > 0)
                throw Rejected{op.target() + ": it has keyframes; SpatialAe changes it with keyframe edits"};
            break;
        case Kind::SetKey: {
            op.value = numbers(j["value"], op.count, op.property->min, op.property->max, op.property->integer,
                               op.path + ".value");
            if (seconds(*op.time) < 0.0 || seconds(*op.time) > seconds(duration))
                throw Rejected{op.target() + ": " + timeText(*op.time) + " is outside the composition"};
            A_Boolean canVary = FALSE;
            AE_CHECK(S().streams->AEGP_CanVaryOverTime(op.stream.get(), &canVary));
            if (!canVary)
                throw Rejected{op.target() + ": After Effects does not allow keyframes on it"};
            keysAdded.insert({keyOf(op), timeKey(op.time)});
            break;
        }
        case Kind::DeleteKey:
        case Kind::SetInterpolation: {
            const bool exists = keyIndexAt(op.stream.get(), *op.time).has_value() ||
                                keysAdded.count({keyOf(op), timeKey(op.time)}) > 0;
            if (!exists)
                throw Conflict{op.target() + ": no keyframe at " + timeText(*op.time) +
                               " (it may have been changed in After Effects)"};
            if (op.kind == Kind::SetInterpolation) {
                const auto in = interpolationFromName(j["in"].asString());
                const auto out = interpolationFromName(j["out"].asString());
                if (!in || !out)
                    bad(op.path, "in and out must be \"linear\", \"bezier\" or \"hold\"");
                op.in = *in;
                op.out = *out;
                AEGP_KeyInterpolationMask valid = AEGP_KeyInterpMask_NONE;
                AE_CHECK(S().streams->AEGP_GetValidInterpolations(op.stream.get(), &valid));
                auto allowed = [&](AEGP_KeyframeInterpolationType t) {
                    return (t == AEGP_KeyInterp_LINEAR && (valid & AEGP_KeyInterpMask_LINEAR)) ||
                           (t == AEGP_KeyInterp_BEZIER && (valid & AEGP_KeyInterpMask_BEZIER)) ||
                           (t == AEGP_KeyInterp_HOLD && (valid & AEGP_KeyInterpMask_HOLD));
                };
                if (!allowed(op.in) || !allowed(op.out))
                    throw Rejected{op.target() + ": After Effects does not allow that interpolation here"};
                A_short dims = 0;
                AE_CHECK(S().keys->AEGP_GetStreamTemporalDimensionality(op.stream.get(), &dims));
                op.inEase = eases(j["inEase"], dims, op.path + ".inEase");
                op.outEase = eases(j["outEase"], dims, op.path + ".outEase");
                if (op.inEase.size() != op.outEase.size())
                    bad(op.path, "inEase and outEase must be given together");
                if (j.contains("continuous"))
                    op.continuous = j["continuous"].asBool();
                if (j.contains("autoBezier"))
                    op.autoBezier = j["autoBezier"].asBool();
                const bool spatial = op.type == AEGP_StreamType_TwoD_SPATIAL || op.type == AEGP_StreamType_ThreeD_SPATIAL;
                if (j.contains("inTangent") || j.contains("outTangent")) {
                    if (!spatial || op.dimension >= 0)
                        throw Rejected{op.target() + ": it has no spatial path for tangents"};
                    if (!j.contains("inTangent") || !j.contains("outTangent"))
                        bad(op.path, "inTangent and outTangent must be given together");
                    op.inTangent = numbers(j["inTangent"], op.count, -kMaxCoordinate, kMaxCoordinate, false,
                                           op.path + ".inTangent");
                    op.outTangent = numbers(j["outTangent"], op.count, -kMaxCoordinate, kMaxCoordinate, false,
                                            op.path + ".outTangent");
                }
                if (j.contains("spatialContinuous") || j.contains("spatialAutoBezier")) {
                    if (!spatial)
                        throw Rejected{op.target() + ": it has no spatial path"};
                    if (j.contains("spatialContinuous"))
                        op.spatialContinuous = j["spatialContinuous"].asBool();
                    if (j.contains("spatialAutoBezier"))
                        op.spatialAutoBezier = j["spatialAutoBezier"].asBool();
                }
            }
            break;
        }
        case Kind::SetKeys: {
            if (!newLayers.count(op.layerId))
                bad(op.path + ".layerId", "setKeys names a layer this request creates");
            op.time = timeFromJson(j["start"]);
            op.step = timeFromJson(j["step"]);
            if (!op.time || !op.step || op.time->value < 0 || op.step->value <= 0 || op.time->scale != op.step->scale)
                bad(op.path, "start and step must be [value, scale] with one scale, step above 0");
            const Json &values = j["values"];
            if (!values.isArray() || values.asArray().size() < 2 || values.asArray().size() > kMaxBulkKeys)
                bad(op.path + ".values", format("must list 2-%zu values", kMaxBulkKeys));
            const std::size_t n = values.asArray().size();
            const std::int64_t end = static_cast<std::int64_t>(op.time->value) +
                                     static_cast<std::int64_t>(op.step->value) * static_cast<std::int64_t>(n - 1);
            if (end > std::numeric_limits<A_long>::max() || seconds(keyTime(op, n - 1)) > seconds(duration) + 1e-9)
                throw Rejected{op.target() + ": its keyframes end outside the composition"};
            for (std::size_t k = 0; k < n; ++k)
                op.values.push_back(numbers(values.asArray()[k], op.count, op.property->min, op.property->max,
                                            op.property->integer, op.path + format(".values[%zu]", k)));
            A_Boolean canVary = FALSE;
            AE_CHECK(S().streams->AEGP_CanVaryOverTime(op.stream.get(), &canVary));
            if (!canVary)
                throw Rejected{op.target() + ": After Effects does not allow keyframes on it"};
            if (keyCount(op.stream.get()) > 0)
                throw Rejected{op.target() + ": it already has keyframes"};
            break;
        }
        case Kind::SetWiggle: {
            if (!newLayers.count(op.layerId))
                bad(op.path + ".layerId", "setWiggle names a layer this request creates");
            const double frequency = j["frequency"].asNumber(std::numeric_limits<double>::quiet_NaN());
            const double amplitude = j["amplitude"].asNumber(std::numeric_limits<double>::quiet_NaN());
            const std::int64_t seed = j.contains("seed") ? integerField(j, "seed", op.path, 0, 1'000'000) : 0;
            if (!(frequency > 0.0 && frequency <= 1000.0))
                bad(op.path + ".frequency", "must be above 0, at most 1000");
            if (!(amplitude >= 0.0 && amplitude <= kMaxCoordinate))
                bad(op.path + ".amplitude", format("must be 0..%g", kMaxCoordinate));
            std::string text = format("wiggle(%.6g, %.6g)", frequency, amplitude);
            if (seed > 0)
                text = format("seedRandom(%lld, true); ", static_cast<long long>(seed)) + text;
            op.expression = *wideName(text); // ASCII
            break;
        }
        case Kind::SetParent:
        case Kind::SetName:
        case Kind::SetSwitch:
        case Kind::DeleteLayer:
        case Kind::CreateLayer:
        case Kind::SetOrder: break;
        }

        // Every expectation describes the project as the client read it, and
        // nothing has been written yet, so each is checked as given. A layer
        // this request created has nothing to expect.
        if (!newLayers.count(op.layerId))
            checkExpect(op, j["expect"], now);
        return op;
    };
    for (std::size_t i = 0; i < opsJson.asArray().size(); ++i) {
        const Json &j = opsJson.asArray()[i];
        const std::string path = format("ops[%zu]", i);
        if (!j.isObject())
            bad(path, "must be an object");
        if (j["op"].asString() == "createLayer") {
            Op op;
            op.index = i;
            op.path = path;
            op.kind = Kind::CreateLayer;
            op.comp = comp;
            const auto temp = j["tempId"].asInteger(std::numeric_limits<A_long>::min(), -1);
            if (!temp || !tempIds.insert(static_cast<A_long>(*temp)).second)
                bad(path + ".tempId", "must be a negative id, once per request");
            op.tempId = static_cast<A_long>(*temp);
            const std::string &kind = j["kind"].asString();
            if (kind != "camera" && kind != "null" && kind != "extrusion")
                bad(path + ".kind", "must be \"camera\", \"null\" or \"extrusion\"");
            op.camera = kind == "camera";
            const std::optional<std::wstring> name = wideName(j["name"].asString());
            if (!name || name->empty() || name->size() > kMaxName ||
                name->find_first_not_of(L" \t") == std::wstring::npos)
                bad(path + ".name", format("must have 1-%zu characters", kMaxName));
            for (const wchar_t c : *name)
                if (c < 0x20 || c == 0x7f)
                    bad(path + ".name", "must not contain control characters");
            op.name = *name;
            op.center = {compWidth / 2.0, compHeight / 2.0};
            if (kind == "extrusion") {
                for (const char *key : {"twoNode", "separatePosition", "inPoint", "duration"})
                    if (j.contains(key))
                        bad(path + "." + key, "is not for an extrusion layer");
                A_long above = 0;
                if (j.contains("aboveLayer")) {
                    above = static_cast<A_long>(
                        integerField(j, "aboveLayer", path, 1, std::numeric_limits<A_long>::max()));
                    layerById(comp, above); // it must be there
                }
                ShapeScript shape = buildShapeScript(j["shape"], j["name"].asString(), compId, above);
                if (!shape.error.empty())
                    bad(path, shape.error);
                op.script = std::move(shape.script);
                op.extrusion = shape.depth;
            }
            if (j.contains("twoNode")) {
                if (!j["twoNode"].isBool() || !op.camera)
                    bad(path + ".twoNode", "must be true or false, on a camera");
                op.twoNode = j["twoNode"].asBool();
            }
            if (j.contains("separatePosition")) {
                if (!j["separatePosition"].isBool())
                    bad(path + ".separatePosition", "must be true or false");
                op.separatePosition = j["separatePosition"].asBool();
                if (op.separatePosition && op.camera && op.twoNode)
                    throw Rejected{"a two-node camera's Position cannot be separated"};
                if (op.separatePosition && !S().dynamic)
                    throw Rejected{"this After Effects does not offer the Dynamic Stream Suite to separate Position"};
            }
            if (j.contains("inPoint") || j.contains("duration")) {
                op.inPoint = timeFromJson(j["inPoint"]);
                op.duration = timeFromJson(j["duration"]);
                if (!op.inPoint || !op.duration || op.inPoint->value < 0 || op.duration->value <= 0)
                    bad(path + ".inPoint", "inPoint and duration must be given together as [value, scale] comp times, "
                                           "inPoint not negative and duration above 0");
            }
            ops.push_back(std::move(op));
            continue;
        }
        const int refersToNew = namesNewLayer(j);
        if (refersToNew < 0)
            bad(path, "names a new layer that no earlier createLayer op creates");
        if (refersToNew > 0) {
            Op op;
            op.index = i;
            op.path = path;
            op.kind = kindFromName(j["op"].asString(), path);
            if (op.kind == Kind::SetOrder)
                bad(path, "setOrder cannot name new layers");
            op.comp = comp;
            op.deferred = &j;
            ops.push_back(std::move(op));
            continue;
        }
        ops.push_back(parse(j, i));
    }

    // --- 2. Write, as one undo step -----------------------------------------
    std::string failure;
    std::size_t applied = 0;
    {
        UndoGroup undo(label);
        for (Op &op : ops) {
            try {
                // An op naming a new layer is checked once that layer exists.
                if (op.deferred)
                    op = parse(*op.deferred, op.index);
                write(op);
                if (op.kind == Kind::CreateLayer) {
                    created[op.tempId] = op.layerId;
                    newLayers.insert(op.layerId);
                }
                ++applied;
            } catch (const HostFailure &f) {
                failure = op.path + " (" + op.target() + "): " + f.message;
                break;
            } catch (const Rejected &f) {
                failure = op.path + " (" + op.target() + "): " + f.message;
                break;
            } catch (const Conflict &f) {
                failure = op.path + " (" + op.target() + "): " + f.message;
                break;
            } catch (const ParamsError &f) {
                failure = op.path + ": " + f.message;
                break;
            } catch (const NotFound &f) {
                failure = op.path + ": " + f.message;
                break;
            }
        }
    }
    if (!failure.empty()) {
        logLine("ae.applyEdits: " + failure);
        throw HostFailure{format("After Effects refused a change: %s. %zu of %zu changes were applied before it; "
                                 "Edit > Undo \"%s\" in After Effects reverts them.",
                                 failure.c_str(), applied, ops.size(), label.c_str())};
    }

    // --- 3. Read back ---------------------------------------------------------
    // A later op can supersede an earlier one on the same target; the last op
    // per target and time is the one that must hold.
    Json::Array results;
    bool verified = true;
    std::map<std::tuple<StreamKey, int, TimeKey>, std::size_t> last;
    for (const Op &op : ops)
        last[{keyOf(op), passOf(op), timeKey(op.time)}] = op.index;
    for (const Op &op : ops) {
        Json r(Json::Object{});
        try {
            r = readBack(op, now);
        } catch (const HostFailure &f) {
            r.set("ok", false);
            r.set("error", f.message);
        }
        const bool final =
            last[{keyOf(op), passOf(op), timeKey(op.time)}] == op.index;
        r.set("final", final);
        if (final && !r["ok"].asBool())
            verified = false;
        results.push_back(std::move(r));
    }

    Json result(Json::Object{});
    result.set("applied", static_cast<std::int64_t>(applied));
    Json::Array createdJson;
    for (const auto &[temp, id] : created) {
        Json c(Json::Object{});
        c.set("tempId", static_cast<std::int64_t>(temp));
        c.set("layerId", static_cast<std::int64_t>(id));
        createdJson.push_back(std::move(c));
    }
    result.set("created", Json(std::move(createdJson)));
    result.set("results", Json(std::move(results)));
    result.set("verified", verified);
    result.set("undoLabel", label);
    result.set("writeMs",
               Json(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()));
    if (!verified)
        logLine("ae.applyEdits: \"" + label + "\" written, but the read-back differs");
    return result;
}

} // namespace spatialae::bridge
