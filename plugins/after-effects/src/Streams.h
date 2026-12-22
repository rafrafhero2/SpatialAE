#pragma once

// Stream and keyframe access shared by ae.readComp and ae.applyEdits.
// After Effects' main thread only.

#include "BridgeCommon.h"
#include "Json.h"

#include <optional>
#include <string_view>

namespace spatialae::bridge {

// Owns an AEGP_StreamRefH and disposes it.
class Stream
{
public:
    Stream() = default;
    explicit Stream(AEGP_StreamRefH h) : m_h(h) {}
    ~Stream();
    Stream(const Stream &) = delete;
    Stream &operator=(const Stream &) = delete;
    Stream(Stream &&other) noexcept : m_h(other.m_h) { other.m_h = nullptr; }
    Stream &operator=(Stream &&other) noexcept;
    AEGP_StreamRefH *out() { return &m_h; }
    [[nodiscard]] AEGP_StreamRefH get() const { return m_h; }

private:
    AEGP_StreamRefH m_h = nullptr;
};

// The composition with this project item id, or the active composition for
// 0. Throws NotFound.
AEGP_ItemH findComp(std::int64_t compId);

// Numbers in a value of this stream type: 1, 2, 3 or 4 (color); 0 for types
// SpatialAe does not read or write.
int valueCount(AEGP_StreamType type);
AEGP_StreamType streamType(AEGP_StreamRefH s);

// A value as JSON: a number for 1D, else an array. Null for other types.
ipc::Json valueJson(const AEGP_StreamValue2 &v, AEGP_StreamType type);
// The value from numbers (valueCount(type) of them). The caller disposes
// nothing: the result owns no memory for the numeric types used here.
AEGP_StreamValue2 makeValue(AEGP_StreamRefH s, AEGP_StreamType type, const double *numbers);

// Exact comp time as [value, scale], and back. timeFromJson returns nothing
// for anything but [integer, integer > 0] within A_long / A_u_long range.
ipc::Json timeJson(const A_Time &t);
std::optional<A_Time> timeFromJson(const ipc::Json &j);
bool sameTime(const A_Time &a, const A_Time &b); // exact, across scales

const char *interpolationName(AEGP_KeyframeInterpolationType t);
std::optional<AEGP_KeyframeInterpolationType> interpolationFromName(std::string_view name);

// Index of the keyframe at exactly comp time `t`, if any.
std::optional<A_long> keyIndexAt(AEGP_StreamRefH s, const A_Time &t);

// One keyframe: {"t": [v, s], "time": seconds, "value", "in", "out",
// "inEase": [{"speed", "influence"}], "outEase", "flags": [...], and for
// spatial streams "inTangent" and "outTangent" (relative to the value)}.
// Influence is in percent (0.1-100) as AE's UI shows it; the SDK uses a
// fraction 0-1. Throws HostFailure.
ipc::Json readKeyframe(AEGP_StreamRefH s, AEGP_StreamType type, A_long index);

// All keyframes, at most `max`; *truncated tells whether there were more.
ipc::Json readKeyframes(AEGP_StreamRefH s, AEGP_StreamType type, std::size_t max, bool *truncated);

} // namespace spatialae::bridge
