#pragma once

// SpatialAe camera rigs: cameras that exist only in SpatialAe.
//
// Three cameras must never be confused (CLAUDE.md, Camera System):
//   - the viewport's navigation camera (viewport::OrbitView): where the
//     editor looks from; moving it changes nothing;
//   - a SpatialAe camera rig (this file): a saved, adjustable camera with a
//     mode, a target and lens settings. It lives in SpatialAe only, as one
//     layer: it is not part of SceneData (the mirror of the AE comp). A
//     commit makes After Effects layers from it (sync::expandRigForCommit)
//     and the rig itself stays as it is;
//   - an After Effects camera: a layer of the comp, changed only through
//     pending AE edits (Inspector, gizmo) and Commit.
//
// A rig's pose is derived from its parameters, by mode:
//   Free      position, pan, tilt and roll (a camera on a tripod you can
//             carry anywhere); with `lookAt` it aims at its target instead.
//   Orbit     a camera on a sphere around its target: azimuth, elevation,
//             distance and roll; it always aims at the target.
//   Advanced  a crane: the Orbit boom (azimuth, elevation, distance), then
//             truck and pedestal offsets of the camera across the boom's end,
//             and a head that pans and tilts away from the target.
//   Path      a motion path (camera::CameraPath, `path`): a spline the camera
//             travels along over time, with its own aim, timing and lens.
//             Its pose depends on the time and the comp
//             (Camera/RigAnimation.h, rigPoseAt); the other values are kept,
//             unused, for switching back.
//
// `shake` moves the camera a little on top of its pose, in every mode
// (Camera/CameraShake.h). rigPose() and rigPoseAt() give the pose without it:
// what editing and steering start from. rigShownPoseAt() is what is seen.
//
// Any number of a rig's values can be keyframed (`animation`, one channel
// per value of Camera/RigAnimation.h): rigAtTime() gives the rig as it is at
// a time. Keys use the same representation and interpolation rules as After
// Effects keys (anim::Keyframe).
//
// Motion layers (`motionLayers`) stack more tracks on one value, as parented
// nulls do in After Effects but without the nulls: the value is its own
// track plus every enabled layer's. Each has its own keys and static value.
//
// SpatialAe world conventions (docs/coordinate-systems.md): +Y up, units are AE
// pixels, a camera looks down its local -Z with +Y up. Angles are degrees.
//   pan        about world +Y; positive turns left (seen from above, counter-
//              clockwise). 0 looks down -Z, as AE's default camera does.
//   tilt       about the camera's X; positive looks up.
//   roll       about the view axis; positive turns the image clockwise
//              (the camera's up vector leans left).
//   azimuth    the direction an Orbit camera looks, as pan.
//   elevation  how far above the target an Orbit camera is; positive looks
//              down at it (tilt = -elevation).
// Rotation: Ry(pan) * Rx(tilt) * Rz(roll), applied to camera-local vectors.

#include "Animation/Animation.h"
#include "Camera/CameraPath.h"
#include "Camera/CameraShake.h"
#include "Math/Quat.h"
#include "Math/Vec3.h"
#include "Scene/SceneData.h"

#include <QtCore/QString>

#include <optional>

namespace spatialae::camera {

enum class RigMode { Free, Orbit, Advanced, Path };

QString rigModeName(RigMode mode); // "free", "orbit", "advanced", "path"
bool rigModeFromName(QStringView name, RigMode *out);

// What a rig aims at: a fixed world point, or an After Effects layer
// (followed as the comp time or the layer changes). Layers are referred to
// by their AE layer id, which survives renames and reorders.
struct RigTarget
{
    qint64 layerId = 0; // 0: a fixed point
    // World point when layerId is 0, or when `placed`; otherwise an offset
    // from the layer's world position (rigs saved by older versions).
    math::Vec3 point;
    // The rig was aimed at where the layer was and does not follow it: the
    // After Effects layers a commit makes cannot follow it either, so the
    // preview shows what After Effects will. Aiming again moves the point.
    bool placed = false;

    bool operator==(const RigTarget &) const = default;
};

// One extra track stacked on a rig value (RigParam `param`). Its keys are the
// channel "<param>#<id>" of CameraRig::animation (rigTrackId).
struct RigMotionLayer
{
    QString id;    // unique in the rig, never empty: "m1", "m2", ...
    QString param; // the value it adds to
    QString name;
    bool enabled = true; // off: adds nothing, and a commit leaves it out
    anim::Value value;   // what it adds while it has no keys

    bool operator==(const RigMotionLayer &) const = default;
};

struct CameraRig
{
    QString id; // stable, generated
    QString name;
    RigMode mode = RigMode::Orbit;

    // Free
    math::Vec3 position{0.0, 0.0, 2666.7};
    double pan = 0.0;
    double tilt = 0.0;
    bool lookAt = false; // Free: aim at the target

    // Target (Orbit and Advanced always; Free with lookAt)
    RigTarget target;

    // Orbit and Advanced boom
    double azimuth = 0.0;
    double elevation = 0.0;
    double distance = 2666.7;

    // Advanced
    double truck = 0.0;    // camera offset to the boom's right
    double pedestal = 0.0; // camera offset up the boom's end
    double headPan = 0.0;  // head turn away from the target
    double headTilt = 0.0;

    double roll = 0.0;
    double zoom = 2666.7;    // AE Camera Options > Zoom, in pixels
    double flyStep = 100.0;  // Free: how far one wheel step or key press moves

    // Depth of field (AE Camera Options), written to an AE camera only when
    // `depthOfField` is on.
    bool depthOfField = false;
    double focusDistance = 2666.7; // pixels
    double aperture = 25.3;        // pixels, as AE's Aperture
    // Path: how far along the path, 0-100 %. Used only while keyframed:
    // then the camera is where the path is at that share of its duration,
    // instead of where it is at the comp time.
    double progress = 0.0;

    CameraPath path; // Path mode (id and name follow the rig's)
    anim::AnimationContainer animation; // keyed values, by RigAnimation id
    QList<RigMotionLayer> motionLayers; // in the order they were added
    CameraShake shake; // handheld motion on top of all of it (rigShownPoseAt)

    // Unified rig layer bar span in comp seconds (outPoint < 0 means comp duration).
    double inPoint = 0.0;
    double outPoint = -1.0;

    bool operator==(const CameraRig &) const = default;
};

// Ranges every rig is kept within (clampRig).
inline constexpr double kRigMaxTiltDegrees = 89.9;  // interactive viewport drag limit
inline constexpr double kRigMaxAngleDegrees = 1e6;  // multi-revolution angles (matches AeEditSession::kMaxAngle)
inline constexpr double kRigMinDistance = 1.0;
inline constexpr double kRigMaxDistance = 1e6;
inline constexpr double kRigMaxCoordinate = 1e7;
inline constexpr double kRigMinZoom = 1.0;
inline constexpr double kRigMaxZoom = 1e6;

// After Effects-style multi-revolution angle representation (e.g. 2x 45.0°).
struct RotationParts
{
    int revolutions = 0;
    double degrees = 0.0;

    bool operator==(const RotationParts &) const = default;
};

// Splits total degrees into whole revolutions and remaining degrees, rolling
// over cleanly for both positive and negative values (e.g. 765 -> {2, 45.0},
// -405 -> {-1, -45.0}, 360 -> {1, 0.0}).
RotationParts splitRotation(double totalDegrees);

// Combines whole revolutions and extra degrees into total degrees.
double combineRotation(int revolutions, double degrees);

// Effective [inPoint, outPoint] span of a rig clamped to [0, compDuration].
// When outPoint < 0, compDuration is used.
std::pair<double, double> rigSpan(const CameraRig &rig, double compDuration);

// Whether comp time `seconds` falls within the rig's effective [inPoint, outPoint].
bool rigActiveAt(const CameraRig &rig, double seconds, double compDuration);

// Keeps every value finite and in range. Angles stay unwrapped within
// [-kRigMaxAngleDegrees, kRigMaxAngleDegrees] so multi-revolution spins are kept.
void clampRig(CameraRig &rig);

struct RigPose
{
    math::Vec3 position;
    math::Quat rotation; // camera local -> world
    double zoom = 2666.7;
    math::Vec3 target; // the target's world point (also when not aimed at)
    bool aimed = false; // the camera points at the target (Orbit, Free with lookAt)
};

// The target's world point. `found` is false when the target follows a
// layer the scene does not have (then the offset is used as a world point).
struct ResolvedTarget
{
    math::Vec3 point;
    bool found = true;
};
ResolvedTarget resolveTarget(const RigTarget &target, const scene::SceneData *scene);

// The rig's camera pose for a target at `targetWorld`.
RigPose rigPose(const CameraRig &rig, const math::Vec3 &targetWorld);

// The view direction of a camera with these angles, and back.
math::Vec3 forwardFromAngles(double panDegrees, double tiltDegrees);
// Pan and tilt that look along `forward` (not normalized needed). Empty for
// a zero vector.
std::optional<std::pair<double, double>> anglesFromForward(const math::Vec3 &forward);
math::Quat rotationFromAngles(double panDegrees, double tiltDegrees, double rollDegrees);
// Pan, tilt and roll of a camera rotation (tilt within +-90).
struct Angles
{
    double pan = 0.0;
    double tilt = 0.0;
    double roll = 0.0;
};
Angles anglesFromRotation(const math::Quat &rotation);

// Places the rig at a camera pose (a viewport view, a bookmark), keeping its
// mode. `pivotDistance` is how far in front of the camera its point of
// interest is. A rig whose target is a fixed point gets that point moved to
// the pivot, so the pose is reproduced exactly. A rig that follows a layer
// keeps aiming at it from the pose's position (Orbit, Advanced, Free with
// lookAt): only the position is kept then. Advanced head and offsets are
// reset. `zoom` > 0 also sets the lens.
void placeRig(CameraRig &rig, const math::Vec3 &position, const math::Quat &rotation, double pivotDistance,
              double zoom, const math::Vec3 &targetWorld);

// The same rig in another mode, seen from the same place in the same
// direction (exact for a fixed-point target; see placeRig). A rig aiming at a
// layer becomes a Free rig that looks at it.
CameraRig withMode(const CameraRig &rig, RigMode mode, const math::Vec3 &targetWorld);

// --- Navigation: moving the rig's camera ------------------------------------
// These change only the rig; never a scene object or After Effects.

// A drag's turn in degrees. Free looks around (with lookAt: circles the
// target); Orbit and Advanced swing the boom around the target.
void orbitRig(CameraRig &rig, double panDegrees, double tiltDegrees, const math::Vec3 &targetWorld);
// Advanced: turns the head away from the target. Others: as orbitRig.
void turnHead(CameraRig &rig, double panDegrees, double tiltDegrees, const math::Vec3 &targetWorld);
// Moves the camera across its view: `right` and `up` world units along the
// camera's own axes. Free moves its position (and a fixed-point target it
// aims at), Orbit moves its target with it, Advanced trucks and pedestals.
void panRig(CameraRig &rig, double right, double up, const math::Vec3 &targetWorld);
// Positive steps move in: Orbit and Advanced shorten the distance 15 % per
// step; Free moves `flyStep` along its view (with lookAt: 15 % closer to the
// target, never through it).
void dollyRig(CameraRig &rig, double steps, const math::Vec3 &targetWorld);
// Keyboard flying, in flyStep units along the camera's axes (forward is the
// view direction). Free moves its position; Orbit and Advanced move their
// target (the whole rig) and dolly for forward.
void flyRig(CameraRig &rig, double forward, double right, double up, const math::Vec3 &targetWorld);

} // namespace spatialae::camera
