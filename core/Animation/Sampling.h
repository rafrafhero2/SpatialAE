#pragma once

#include "Animation/Animation.h"

namespace spatialae::anim {

// Keyframe sampling: the value of an animated property at a time, computed
// independently of After Effects with AE's own interpolation rules. Every
// rule here was measured in After Effects 26.3 (tests/fixtures/
// ae-measurements/probe5.jsx); see docs/animation.md.
//
// Expressions are NOT evaluated. When a channel's expression is active, the
// sample is the keyframed (pre-expression) value with expressionNotEvaluated
// set, unless AE supplied an evaluated value for exactly that time
// (Expression::hostSamples).

enum class SampleSource {
    Keyframes,            // interpolated from keyframes
    Static,               // the channel's static value (no keyframes)
    HostExpressionSample, // a value After Effects evaluated for the expression
    NoValue,              // no keyframes and no static value: value is zero
};

struct Sample
{
    Value value;
    SampleSource source = SampleSource::NoValue;
    // The channel has an active expression that SpatialAe did not evaluate:
    // `value` is the pre-expression value, which may differ from AE's result.
    bool expressionNotEvaluated = false;
    // A rule that has not been verified against After Effects was used
    // (currently: Orientation with Bezier temporal interpolation).
    bool unverified = false;
};

// Samples a channel at `time` (composition seconds). The channel should be
// valid (validateChannel); invalid input gives a best-effort value.
Sample sampleChannel(const Channel &channel, double time);

// Samples one keyframe list (a channel's keyframes or one separated track).
// Before the first key: the first value; after the last: the last value.
// An empty list yields a zero value with `dimensions` components.
Value sampleKeyframes(const QList<Keyframe> &keys, ChannelKind kind, int dimensions, double time,
                      bool *unverified = nullptr);

// Length of the spatial path between two keys of a spatial channel: the
// cubic Bezier through value, value + outTangent, next.value + next.inTangent
// and next.value.
double spatialPathLength(const Keyframe &from, const Keyframe &to);

} // namespace spatialae::anim
