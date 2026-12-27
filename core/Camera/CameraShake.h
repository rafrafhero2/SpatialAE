#pragma once

// Handheld / shake: motion added to a camera rig's own, computed from a few
// numbers and never stored in its keyframes.
//
// The shake is a small move and turn of the camera in its own space, on top
// of everything the rig does (keys, motion layers, a path): switching it off
// gives back exactly the motion the rig has. It is a function of the comp time
// and the settings alone (same numbers, same motion, on every machine), so
// the viewport, a commit and a later commit agree at every frame.
//
// Noise: three octaves of smooth value noise per axis (position x, y, z and
// rotation x, y, z, each with its own sequence), scaled so an axis never
// leaves +-amplitude, as After Effects' wiggle(freq, amp).

#include "Math/AeCoordinates.h"
#include "Math/Vec3.h"

#include <QtCore/QString>
#include <QtCore/QStringView>

namespace spatialae::camera {

struct RigPose;

enum class ShakeCommit {
    Bake,   // one keyframe per frame: After Effects shows what SpatialAe does
    Wiggle, // wiggle() expressions: the same size and speed, AE's own noise
};
QString shakeCommitName(ShakeCommit mode); // "bake", "wiggle"
bool shakeCommitFromName(QStringView name, ShakeCommit *out);

struct CameraShake
{
    bool enabled = false;
    double frequency = 1.5; // Hz, of the slowest octave
    double amplitude = 8.0; // pixels, each position axis
    double rotation = 0.4;  // degrees, each rotation axis
    int seed = 0;           // another number, another take
    ShakeCommit commit = ShakeCommit::Bake;

    bool operator==(const CameraShake &) const = default;
};

inline constexpr double kShakeMinFrequency = 0.05;
inline constexpr double kShakeMaxFrequency = 30.0;
inline constexpr double kShakeMaxAmplitude = 10000.0;
inline constexpr double kShakeMaxRotation = 180.0;
inline constexpr int kShakeMaxSeed = 99999;

// Keeps every value finite and in range.
void clampShake(CameraShake &shake);

// One axis' noise at `phase` (cycles of the slowest octave), -1..1. Smooth
// (continuous slope), the same for the same arguments.
double shakeNoise(int seed, int axis, double phase);

// What the shake adds at a comp time, as After Effects values of a camera
// parented to the unshaken one: Position (comp pixels) and X/Y/Z Rotation
// (degrees). Zero when switched off.
struct ShakeOffset
{
    math::Vec3 position;
    math::Vec3 rotation;
};
ShakeOffset shakeAt(const CameraShake &shake, double seconds);

// `pose` with the shake at `seconds` (unchanged, exactly, when off).
RigPose shakenPose(const RigPose &pose, const CameraShake &shake, double seconds, const math::CompFrame &comp);

} // namespace spatialae::camera
