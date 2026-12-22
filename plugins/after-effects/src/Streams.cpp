#include "Streams.h"

#include <cstdint>
#include <limits>
#include <utility>

namespace spatialae::bridge {

using ipc::Json;

Stream::~Stream()
{
    if (m_h)
        g_suites.streams->AEGP_DisposeStream(m_h);
}

Stream &Stream::operator=(Stream &&other) noexcept
{
    if (this != &other) {
        if (m_h)
            g_suites.streams->AEGP_DisposeStream(m_h);
        m_h = std::exchange(other.m_h, nullptr);
    }
    return *this;
}

AEGP_ItemH findComp(std::int64_t compId)
{
    const Suites &S = g_suites;
    if (compId == 0) {
        AEGP_ItemH active = nullptr;
        AE_CHECK(S.items->AEGP_GetActiveItem(&active));
        AEGP_ItemType type = AEGP_ItemType_NONE;
        if (active)
            AE_CHECK(S.items->AEGP_GetItemType(active, &type));
        if (!active || type != AEGP_ItemType_COMP)
            throw NotFound{"no composition is active in After Effects; open one in the Composition panel"};
        return active;
    }
    AEGP_ProjectH project = nullptr;
    AE_CHECK(S.proj->AEGP_GetProjectByIndex(0, &project));
    AEGP_ItemH item = nullptr;
    AE_CHECK(S.items->AEGP_GetFirstProjItem(project, &item));
    while (item) {
        A_long id = 0;
        AE_CHECK(S.items->AEGP_GetItemID(item, &id));
        if (id == compId) {
            AEGP_ItemType type = AEGP_ItemType_NONE;
            AE_CHECK(S.items->AEGP_GetItemType(item, &type));
            if (type != AEGP_ItemType_COMP)
                break;
            return item;
        }
        AEGP_ItemH next = nullptr;
        AE_CHECK(S.items->AEGP_GetNextProjItem(project, item, &next));
        item = next;
    }
    throw NotFound{format("composition %lld no longer exists", static_cast<long long>(compId))};
}

int valueCount(AEGP_StreamType type)
{
    switch (type) {
    case AEGP_StreamType_OneD: return 1;
    case AEGP_StreamType_TwoD:
    case AEGP_StreamType_TwoD_SPATIAL: return 2;
    case AEGP_StreamType_ThreeD:
    case AEGP_StreamType_ThreeD_SPATIAL: return 3;
    case AEGP_StreamType_COLOR: return 4;
    default: return 0;
    }
}

AEGP_StreamType streamType(AEGP_StreamRefH s)
{
    AEGP_StreamType type = AEGP_StreamType_NO_DATA;
    AE_CHECK(g_suites.streams->AEGP_GetStreamType(s, &type));
    return type;
}

Json valueJson(const AEGP_StreamValue2 &v, AEGP_StreamType type)
{
    switch (type) {
    case AEGP_StreamType_OneD: return Json(v.val.one_d);
    case AEGP_StreamType_TwoD:
    case AEGP_StreamType_TwoD_SPATIAL: return Json(Json::Array{Json(v.val.two_d.x), Json(v.val.two_d.y)});
    case AEGP_StreamType_ThreeD:
    case AEGP_StreamType_ThreeD_SPATIAL:
        return Json(Json::Array{Json(v.val.three_d.x), Json(v.val.three_d.y), Json(v.val.three_d.z)});
    case AEGP_StreamType_COLOR:
        return Json(Json::Array{Json(v.val.color.redF), Json(v.val.color.greenF), Json(v.val.color.blueF),
                                Json(v.val.color.alphaF)});
    default: return Json();
    }
}

AEGP_StreamValue2 makeValue(AEGP_StreamRefH s, AEGP_StreamType type, const double *n)
{
    AEGP_StreamValue2 v = {};
    v.streamH = s;
    switch (type) {
    case AEGP_StreamType_OneD: v.val.one_d = n[0]; break;
    case AEGP_StreamType_TwoD:
    case AEGP_StreamType_TwoD_SPATIAL: v.val.two_d = {n[0], n[1]}; break;
    case AEGP_StreamType_ThreeD:
    case AEGP_StreamType_ThreeD_SPATIAL: v.val.three_d = {n[0], n[1], n[2]}; break;
    case AEGP_StreamType_COLOR: v.val.color = {n[3], n[0], n[1], n[2]}; break;
    default: break;
    }
    return v;
}

Json timeJson(const A_Time &t)
{
    return Json(Json::Array{Json(static_cast<std::int64_t>(t.value)), Json(static_cast<std::int64_t>(t.scale))});
}

std::optional<A_Time> timeFromJson(const Json &j)
{
    if (!j.isArray() || j.asArray().size() != 2)
        return std::nullopt;
    const auto value = j.asArray()[0].asInteger(std::numeric_limits<A_long>::min(), std::numeric_limits<A_long>::max());
    const auto scale = j.asArray()[1].asInteger(1, std::numeric_limits<A_long>::max());
    if (!value || !scale)
        return std::nullopt;
    A_Time t{};
    t.value = static_cast<A_long>(*value);
    t.scale = static_cast<A_u_long>(*scale);
    return t;
}

bool sameTime(const A_Time &a, const A_Time &b)
{
    if (a.scale == 0 || b.scale == 0)
        return false;
    return static_cast<std::int64_t>(a.value) * static_cast<std::int64_t>(b.scale) ==
           static_cast<std::int64_t>(b.value) * static_cast<std::int64_t>(a.scale);
}

const char *interpolationName(AEGP_KeyframeInterpolationType t)
{
    switch (t) {
    case AEGP_KeyInterp_LINEAR: return "linear";
    case AEGP_KeyInterp_BEZIER: return "bezier";
    case AEGP_KeyInterp_HOLD: return "hold";
    default: return "other";
    }
}

std::optional<AEGP_KeyframeInterpolationType> interpolationFromName(std::string_view name)
{
    if (name == "linear")
        return AEGP_KeyInterp_LINEAR;
    if (name == "bezier")
        return AEGP_KeyInterp_BEZIER;
    if (name == "hold")
        return AEGP_KeyInterp_HOLD;
    return std::nullopt;
}

std::optional<A_long> keyIndexAt(AEGP_StreamRefH s, const A_Time &t)
{
    A_long n = 0;
    AE_CHECK(g_suites.keys->AEGP_GetStreamNumKFs(s, &n));
    for (A_long k = 0; k < n; ++k) {
        A_Time kt{};
        AE_CHECK(g_suites.keys->AEGP_GetKeyframeTime(s, k, AEGP_LTimeMode_CompTime, &kt));
        if (sameTime(kt, t))
            return k;
    }
    return std::nullopt;
}

Json readKeyframe(AEGP_StreamRefH s, AEGP_StreamType type, A_long index)
{
    const Suites &S = g_suites;
    Json k(Json::Object{});
    A_Time t{};
    AE_CHECK(S.keys->AEGP_GetKeyframeTime(s, index, AEGP_LTimeMode_CompTime, &t));
    k.set("t", timeJson(t));
    k.set("time", Json(seconds(t)));

    AEGP_StreamValue2 v = {};
    AE_CHECK(S.keys->AEGP_GetNewKeyframeValue(S.id, s, index, &v));
    k.set("value", valueJson(v, type));
    S.streams->AEGP_DisposeStreamValue(&v);

    AEGP_KeyframeInterpolationType in = AEGP_KeyInterp_NONE, out = AEGP_KeyInterp_NONE;
    AE_CHECK(S.keys->AEGP_GetKeyframeInterpolation(s, index, &in, &out));
    k.set("in", interpolationName(in));
    k.set("out", interpolationName(out));

    A_short dims = 0;
    AE_CHECK(S.keys->AEGP_GetStreamTemporalDimensionality(s, &dims));
    Json::Array inEase, outEase;
    for (A_short d = 0; d < dims; ++d) {
        AEGP_KeyframeEase i = {}, o = {};
        AE_CHECK(S.keys->AEGP_GetKeyframeTemporalEase(s, index, d, &i, &o));
        auto ease = [](const AEGP_KeyframeEase &e) {
            Json j(Json::Object{});
            j.set("speed", Json(e.speedF));
            j.set("influence", Json(e.influenceF * 100.0));
            return j;
        };
        inEase.push_back(ease(i));
        outEase.push_back(ease(o));
    }
    k.set("inEase", Json(std::move(inEase)));
    k.set("outEase", Json(std::move(outEase)));

    // Spatial tangents, relative to the key value (Position, Point of
    // Interest, Anchor Point): SpatialAe needs them to follow AE's motion path.
    if (type == AEGP_StreamType_TwoD_SPATIAL || type == AEGP_StreamType_ThreeD_SPATIAL) {
        AEGP_StreamValue2 inT = {}, outT = {};
        AE_CHECK(S.keys->AEGP_GetNewKeyframeSpatialTangents(S.id, s, index, &inT, &outT));
        k.set("inTangent", valueJson(inT, type));
        k.set("outTangent", valueJson(outT, type));
        S.streams->AEGP_DisposeStreamValue(&inT);
        S.streams->AEGP_DisposeStreamValue(&outT);
    }

    AEGP_KeyframeFlags flags = AEGP_KeyframeFlag_NONE;
    AE_CHECK(S.keys->AEGP_GetKeyframeFlags(s, index, &flags));
    Json::Array names;
    if (flags & AEGP_KeyframeFlag_TEMPORAL_CONTINUOUS)
        names.emplace_back("temporalContinuous");
    if (flags & AEGP_KeyframeFlag_TEMPORAL_AUTOBEZIER)
        names.emplace_back("temporalAutoBezier");
    if (flags & AEGP_KeyframeFlag_SPATIAL_CONTINUOUS)
        names.emplace_back("spatialContinuous");
    if (flags & AEGP_KeyframeFlag_SPATIAL_AUTOBEZIER)
        names.emplace_back("spatialAutoBezier");
    if (flags & AEGP_KeyframeFlag_ROVING)
        names.emplace_back("roving");
    k.set("flags", Json(std::move(names)));
    return k;
}

Json readKeyframes(AEGP_StreamRefH s, AEGP_StreamType type, std::size_t max, bool *truncated)
{
    A_long n = 0;
    AE_CHECK(g_suites.keys->AEGP_GetStreamNumKFs(s, &n));
    Json::Array keys;
    *truncated = false;
    for (A_long k = 0; k < n; ++k) {
        if (keys.size() >= max) {
            *truncated = true;
            break;
        }
        keys.push_back(readKeyframe(s, type, k));
    }
    return Json(std::move(keys));
}

} // namespace spatialae::bridge
