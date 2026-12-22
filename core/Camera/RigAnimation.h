#pragma once

// Keyframes on camera rig values, and a rig's camera at a time.
//
// A rig keeps one anim::Channel per keyed value in CameraRig::animation,
// named by the value's id below. Keys are anim::Keyframe, sampled with After
// Effects' own rules (Animation/Sampling.h), so a rig eases exactly as an AE
// property with the same keys would. All channels are Generic (each
// dimension eases on its own, as AE's Scale).
//
// Values are stored as keyed: angles are not wrapped (an orbit can be keyed
// from 0 to 720 degrees), only rigAtTime() brings the sampled rig into its
// ranges (clampRig).

#include "Camera/CameraRig.h"
#include "Math/AeCoordinates.h"

#include <QtCore/QList>
#include <QtCore/QString>

#include <functional>
#include <optional>

namespace spatialae::camera {

struct RigParam
{
    QString id;    // channel property: "position", "azimuth", ...
    QString label; // as the Inspector shows it
    int dimensions = 1;
    QString unit;  // "px", "\u00b0", "%"
};

// Every keyable rig value, in Inspector order.
const QList<RigParam> &rigParams();
const RigParam *rigParam(QStringView id);
// Whether the rig's mode (and options) uses the value.
bool rigParamUsed(const CameraRig &rig, QStringView id);

// The value as the rig stores it (dimensions as rigParam), and setting it.
// Unknown ids give a zero value and change nothing.
anim::Value rigParamValue(const CameraRig &rig, QStringView id);
bool setRigParamValue(CameraRig &rig, QStringView id, const anim::Value &value);

[[nodiscard]] bool isRigParamAnimated(const CameraRig &rig, QStringView id);
// The keys of a value (empty when not keyed).
QList<anim::Keyframe> rigKeys(const CameraRig &rig, QStringView id);
// Replaces the keys of a value; an empty list stops keying it (the rig then
// holds the value it had at `holdTime`). Returns why not (times not strictly
// increasing, wrong dimensions), or empty.
QString setRigKeys(CameraRig &rig, QStringView id, QList<anim::Keyframe> keys);
// A key at `time` with `value`: a key already there (within 1e-6 s) keeps
// its interpolation; a new one is linear, as a new After Effects key.
void setRigKey(CameraRig &rig, QStringView id, double time, const anim::Value &value);
bool removeRigKey(CameraRig &rig, QStringView id, double time);

// The rig with every keyed value sampled at `seconds`, within its ranges.
CameraRig rigAtTime(const CameraRig &rig, double seconds);
// `edited` is `stored` as it is at `seconds` (rigAtTime) after a change
// (the Inspector, steering in the viewport). Returns `stored` with the
// change: each keyed value that changed gets a key at `seconds` (an angle by
// its shortest turn from the keyed value, so a keyed 720 degree orbit stays
// one), the others take the new value; mode, options, target layer, path
// and name come from `edited`.
CameraRig rigWithEdit(const CameraRig &stored, const CameraRig &edited, double seconds);
// The first and last key time of any keyed value; false when none.
bool rigKeyRange(const CameraRig &rig, double *first, double *last);

// What a Path rig needs from the comp.
struct PathContext
{
    math::CompFrame frame;
    double frameDuration = 0.0; // > 0 snaps path keys to frames
    double defaultZoom = 2666.7;
};

// The path's keys (pathKeys) of a Path rig at its keyed values.
PathKeys rigPathKeys(const CameraRig &rigAtTime, const PathContext &context);
// The comp time the path is sampled at: `seconds`, or the keyed progress.
double rigPathTime(const CameraRig &rig, const PathKeys &keys, double seconds);
// The camera of a rig at `seconds`, in SpatialAe world space. A Path rig is where
// After Effects shows a two-node camera with the path's keys at that time
// (or at its keyed progress); the others are rigPose() of rigAtTime().
RigPose rigPoseAt(const CameraRig &rig, const math::Vec3 &targetWorld, double seconds, const PathContext &context);
// Keys for a two-node After Effects camera that follows the rig (any mode,
// keyed values, a keyed path progress) from `first` to `last` (comp
// seconds): one linear key per frame of context.frameDuration (> 0) for
// Position and Point of Interest, Zoom and Z Rotation where they change,
// and Focus Distance and Aperture when depth of field is on. This turns
// the rig's own eases into per-frame keys: the caller must say so before
// writing them. `targetWorld` is where a layer target is (it is not
// followed over time). Empty position keys when the range has no frames.
PathKeys bakeRigKeys(const CameraRig &rig, const math::Vec3 &targetWorld, const PathContext &context, double first,
                     double last);
// The same from any camera: `sample` gives the pose (SpatialAe world) and focus
// at a comp time, or nothing (then nothing is baked).
struct BakeSample
{
    RigPose pose;
    double focusDistance = 0.0;
    double aperture = 0.0;
};
PathKeys bakePoseKeys(const std::function<std::optional<BakeSample>(double)> &sample, bool depthOfField,
                      const PathContext &context, double first, double last);
// A path pose (AE comp space) as a SpatialAe world camera pose.
RigPose pathPoseToSpatial(const PathPose &pose, const math::CompFrame &frame);

} // namespace spatialae::camera
