#include "EditWriter.h"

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

namespace raf3d::bridge {

namespace {

using ipc::Json;

const Suites &S()
{
    return g_suites;
}

constexpr std::size_t kMaxOps = 500;
constexpr std::size_t kMaxLabel = 63;

// Ranges RAF 3D writes. Far beyond any real scene; they stop a corrupt or
// hostile request, not a user. AE may clamp further: the read-back reports it.
constexpr double kMaxCoordinate = 1.0e6; // pixels
constexpr double kMaxScale = 1.0e5;      // percent
constexpr double kMaxAngle = 1.0e6;      // degrees
constexpr double kMaxSpeed = 1.0e7;      // ease speed, units per second

struct PropertySpec
{
    const char *name;
    AEGP_LayerStream stream;
    double limit;
    bool flat; // writable on a 2D layer (AE ignores the others there)
    bool angle; // degrees; orientation is also wrapped to 0-360 by AE
    bool wraps;
};

const PropertySpec kProperties[] = {
    {"position", AEGP_LayerStream_POSITION, kMaxCoordinate, true, false, false},
    {"anchorPoint", AEGP_LayerStream_ANCHORPOINT, kMaxCoordinate, true, false, false},
    {"scale", AEGP_LayerStream_SCALE, kMaxScale, true, false, false},
    {"orientation", AEGP_LayerStream_ORIENTATION, kMaxAngle, false, true, true},
    {"rotationX", AEGP_LayerStream_ROTATE_X, kMaxAngle, false, true, false},
    {"rotationY", AEGP_LayerStream_ROTATE_Y, kMaxAngle, false, true, false},
    {"rotationZ", AEGP_LayerStream_ROTATE_Z, kMaxAngle, true, true, false},
};

enum class Kind { SetValue, SetKey, DeleteKey, SetInterpolation, SetParent };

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
    A_long parentId = 0;
    AEGP_LayerH parent = nullptr;
    bool applied = false;

    [[nodiscard]] std::string target() const
    {
        std::string t = "layer \"" + layerName + "\"";
        if (property) {
            t += std::string(" ") + property->name;
            if (dimension >= 0)
                t += std::string(" ") + "XYZ"[dimension];
        }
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

// A value: a number (1D) or an array of `count` finite numbers within limit.
std::array<double, 4> numbers(const Json &j, int count, double limit, const std::string &path)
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
        if (!std::isfinite(v) || std::fabs(v) > limit)
            bad(path, format("%g is outside -%g..%g", v, limit, limit));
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
    bad(path + ".op", "unknown op \"" + name + "\"");
}

const PropertySpec *propertyFromName(const std::string &name, const std::string &path)
{
    for (const PropertySpec &p : kProperties)
        if (name == p.name)
            return &p;
    bad(path + ".property", "RAF 3D does not write \"" + name + "\"");
}

// Opens the target stream: the property, or one separated dimension of it.
void openStream(Op &op, const Json &j, AEGP_LayerFlags flags)
{
    if (!(flags & AEGP_LayerFlag_LAYER_IS_3D) && !op.property->flat)
        throw Rejected{op.target() + ": a 2D layer only uses Position, Anchor Point, Scale and Rotation"};
    // AE reports Scale and the Anchor Point (Point of Interest) on cameras and
    // lights, but its UI hides them unless the layer aims at the point.
    AEGP_ObjectType object = AEGP_ObjectType_NONE;
    AE_CHECK(S().layers->AEGP_GetLayerObjectType(op.layer, &object));
    if (object == AEGP_ObjectType_CAMERA || object == AEGP_ObjectType_LIGHT) {
        if (op.property->stream == AEGP_LayerStream_SCALE)
            throw Rejected{op.target() + ": cameras and lights have no Scale"};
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
    if (op.count < 1 || op.count > 3)
        throw Rejected{op.target() + ": unsupported value type"};
    if (expressionEnabled(op.stream.get()))
        throw Rejected{op.target() + ": it is driven by an enabled expression; RAF 3D does not write under it"};
}

void checkExpect(const Op &op, const Json &expect, const A_Time &now)
{
    if (expect.isNull())
        return;
    if (!expect.isObject())
        bad(op.path + ".expect", "must be an object");
    const std::string changed = op.target() + " changed in After Effects since RAF 3D read it";
    if (expect.contains("parentId")) {
        const A_long want = static_cast<A_long>(
            integerField(expect, "parentId", op.path + ".expect", 0, std::numeric_limits<A_long>::max()));
        if (parentIdOf(op.layer) != want)
            throw Conflict{"layer \"" + op.layerName + "\": its parent changed in After Effects since RAF 3D read it"};
    }
    if (!op.property)
        return;
    if (expect.contains("keys")) {
        const auto want = integerField(expect, "keys", op.path + ".expect", 0, std::numeric_limits<A_long>::max());
        if (keyCount(op.stream.get()) != want)
            throw Conflict{changed + " (keyframes)"};
    }
    if (expect.contains("value")) {
        const std::array<double, 4> want =
            numbers(expect["value"], op.count, std::numeric_limits<double>::max(), op.path + ".expect.value");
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
    return {op.layerId, op.property ? op.property->name : "", op.dimension};
}

// --- Writing and reading back --------------------------------------------------

void write(Op &op)
{
    switch (op.kind) {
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
        break;
    }
    case Kind::SetParent:
        AE_CHECK(S().layers->AEGP_SetLayerParent(op.layer, op.parent));
        break;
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
        break;
    }
    case Kind::SetParent: {
        const A_long actual = parentIdOf(op.layer);
        r.set("parentId", static_cast<std::int64_t>(actual));
        ok = actual == op.parentId;
        break;
    }
    }
    r.set("ok", ok);
    return r;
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
    std::set<std::pair<StreamKey, TimeKey>> keysAdded; // keys earlier ops create
    for (std::size_t i = 0; i < opsJson.asArray().size(); ++i) {
        const Json &j = opsJson.asArray()[i];
        Op op;
        op.index = i;
        op.path = format("ops[%zu]", i);
        if (!j.isObject())
            bad(op.path, "must be an object");
        op.kind = kindFromName(j["op"].asString(), op.path);
        op.layerId = static_cast<A_long>(integerField(j, "layerId", op.path, 1, std::numeric_limits<A_long>::max()));
        op.layer = layerById(comp, op.layerId);
        op.layerName = layerName(op.layer);

        AEGP_LayerFlags flags = 0;
        AE_CHECK(S().layers->AEGP_GetLayerFlags(op.layer, &flags));
        if (flags & AEGP_LayerFlag_LOCKED)
            throw Rejected{"layer \"" + op.layerName + "\" is locked in After Effects; unlock it to edit it"};

        if (op.kind == Kind::SetParent) {
            op.parentId = static_cast<A_long>(
                integerField(j, "parentId", op.path, 0, std::numeric_limits<A_long>::max()));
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
            openStream(op, j, flags);
        }

        if (op.kind == Kind::SetKey || op.kind == Kind::DeleteKey || op.kind == Kind::SetInterpolation) {
            op.time = timeFromJson(j["time"]);
            if (!op.time)
                bad(op.path + ".time", "must be [value, scale] with scale > 0");
        }

        switch (op.kind) {
        case Kind::SetValue:
            op.value = numbers(j["value"], op.count, op.property->limit, op.path + ".value");
            if (keyCount(op.stream.get()) > 0)
                throw Rejected{op.target() + ": it has keyframes; RAF 3D changes it with keyframe edits"};
            break;
        case Kind::SetKey: {
            op.value = numbers(j["value"], op.count, op.property->limit, op.path + ".value");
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
            }
            break;
        }
        case Kind::SetParent: break;
        }

        // Every expectation describes the project as the client read it, and
        // nothing has been written yet, so each is checked as given.
        checkExpect(op, j["expect"], now);
        ops.push_back(std::move(op));
    }

    // --- 2. Write, as one undo step -----------------------------------------
    std::string failure;
    std::size_t applied = 0;
    {
        UndoGroup undo(label);
        for (Op &op : ops) {
            try {
                write(op);
                ++applied;
            } catch (const HostFailure &f) {
                failure = op.path + " (" + op.target() + "): " + f.message;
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
        last[{keyOf(op), static_cast<int>(op.kind == Kind::SetInterpolation), timeKey(op.time)}] = op.index;
    for (const Op &op : ops) {
        Json r(Json::Object{});
        try {
            r = readBack(op, now);
        } catch (const HostFailure &f) {
            r.set("ok", false);
            r.set("error", f.message);
        }
        const bool final =
            last[{keyOf(op), static_cast<int>(op.kind == Kind::SetInterpolation), timeKey(op.time)}] == op.index;
        r.set("final", final);
        if (final && !r["ok"].asBool())
            verified = false;
        results.push_back(std::move(r));
    }

    Json result(Json::Object{});
    result.set("applied", static_cast<std::int64_t>(applied));
    result.set("results", Json(std::move(results)));
    result.set("verified", verified);
    result.set("undoLabel", label);
    result.set("writeMs",
               Json(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count()));
    if (!verified)
        logLine("ae.applyEdits: \"" + label + "\" written, but the read-back differs");
    return result;
}

} // namespace raf3d::bridge
