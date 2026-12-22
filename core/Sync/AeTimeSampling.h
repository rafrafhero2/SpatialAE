#pragma once

#include "Animation/Animation.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeEdits.h"

#include <QtCore/QList>

#include <optional>

namespace spatialae::sync {

// The comp at another time than the one After Effects read it at: every
// keyframed property is sampled from its keyframes with AE's measured
// interpolation rules (anim::sampleChannel), so the SpatialAe timeline can be
// scrubbed and played without asking After Effects.
//
// What cannot be known without AE is kept at its read-time value and
// counted:
// - properties driven by an enabled expression (SpatialAe evaluates none);
// - properties whose keyframes the read did not list (or cut short);
// - spatial keys read without tangents (older Bridges): the path between
//   them is taken as straight, which AE's may not be.
// Layer time stretch and time remapping are not represented.
struct AeTimeSample
{
    AeCompSnapshot snapshot; // values at `seconds`; comp.currentTime = seconds
    int expressionsNotEvaluated = 0; // properties shown at their read-time value
    int keysNotListed = 0;           // keyed properties whose keys the read did not list
    int pathsWithoutTangents = 0;    // spatial properties sampled along straight lines
};

// `exact` is the same time as an exact AE time, when known (keyframe edits
// need it). At the read time itself nothing is resampled.
AeTimeSample aeSnapshotAtTime(const AeCompSnapshot &snapshot, double seconds,
                              std::optional<AeTime> exact = std::nullopt);

// How a property's keys interpolate: along a path (Position, Anchor Point /
// Point of Interest), as a rotation (Orientation), or per dimension.
anim::ChannelKind aeChannelKind(AeEditProperty property, const AeProperty &p);

// AE keyframes as an animation key list (times in comp seconds). Spatial
// keys without tangents get zero tangents and set `*missingTangents`.
QList<anim::Keyframe> aeKeysToAnim(const QList<AeKeyframe> &keys, anim::ChannelKind kind,
                                   bool *missingTangents = nullptr);

} // namespace spatialae::sync
