#pragma once

#include <QtCore/QString>
#include <QtCore/QStringView>
#include <QtCore/QtTypes>

#include <optional>

namespace spatialae::anim {

// Time conversion. See docs/animation.md.
//
// SpatialAe stores time as double seconds of composition time (keyframe times,
// sample times). Frames are derived from an exact rational frame rate.
//
// After Effects uses the decimal rate itself: a 29.97 comp has a frame
// duration of exactly 1/29.97 s (0.03336670003337), not the broadcast
// 1001/30000 s, and 23.976 has 1/23.976 s (measured, AE 26.3). AE reports the
// rate as a float (29.9700012207031); FrameRate::fromFramesPerSecond recovers
// 2997/100. Broadcast rates such as 30000/1001 can still be built directly.

struct FrameRate
{
    qint64 numerator = 30;  // frames ...
    qint64 denominator = 1; // ... per this many seconds

    // The rate rounded to 1/1000 fps, as an exact fraction in lowest terms
    // (29.9700012207031 -> 2997/100, 24 -> 24/1). Returns an invalid rate for
    // non-finite or non-positive input.
    static FrameRate fromFramesPerSecond(double fps);

    [[nodiscard]] bool isValid() const { return numerator > 0 && denominator > 0; }
    [[nodiscard]] double framesPerSecond() const;
    [[nodiscard]] double frameDuration() const; // seconds
    // Frames per timecode second: 30 for 29.97, 24 for 23.976, 25 for 25.
    [[nodiscard]] int timecodeBase() const;
    // 29.97 and 59.94 (decimal or 1000/1001 form) support SMPTE drop-frame.
    [[nodiscard]] bool supportsDropFrame() const;

    bool operator==(const FrameRate &) const = default;
};

double framesToSeconds(double frames, const FrameRate &rate);
double secondsToFrames(double seconds, const FrameRate &rate);

// The frame that contains `seconds` (floor), tolerating floating-point error
// of up to 1e-6 frame, so the time of frame n always maps back to n.
qint64 frameAtTime(double seconds, const FrameRate &rate);
// The time of the nearest frame.
double snapToFrame(double seconds, const FrameRate &rate);

// Exact rational time, the form After Effects uses internally (A_Time:
// value / scale seconds).
struct RationalTime
{
    qint64 value = 0;
    qint64 scale = 1;

    [[nodiscard]] bool isValid() const { return scale > 0; }
    [[nodiscard]] double seconds() const;
    // Nearest representable time with the given scale.
    static RationalTime fromSeconds(double seconds, qint64 scale);
    // Exact time of a frame: frame * denominator / numerator.
    static RationalTime forFrame(qint64 frame, const FrameRate &rate);

    bool operator==(const RationalTime &) const = default;
};

// SMPTE timecode HH:MM:SS:FF of a frame number. Drop-frame (29.97/59.94
// only) skips frame labels 0-1 (0-3 at 59.94) at the start of every minute
// except each tenth and uses ';' before the frames. Negative frames get a
// leading '-'. Returns an empty string for an invalid rate, or drop-frame on
// a rate without it.
QString formatTimecode(qint64 frame, const FrameRate &rate, bool dropFrame);

// Inverse of formatTimecode. Accepts ':' or ';' before the frames. Rejects
// malformed text, out-of-range fields and drop-frame labels that do not exist.
std::optional<qint64> parseTimecode(QStringView text, const FrameRate &rate, bool dropFrame);

} // namespace spatialae::anim
