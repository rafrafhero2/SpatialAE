#include "Camera/CameraShake.h"

#include "Camera/CameraRig.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace spatialae::camera {

namespace {

// splitmix64's finalizer: a well-mixed number for any input.
std::uint64_t mix(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

// -1..1 for a lattice point.
double lattice(std::uint64_t key, std::int64_t cell)
{
    const std::uint64_t h = mix(key ^ mix(static_cast<std::uint64_t>(cell)));
    return static_cast<double>(h >> 11) * 0x1.0p-52 - 1.0;
}

struct Octave
{
    double rate;
    double weight;
};
// Not whole multiples, so the octaves' lattices never line up again.
constexpr Octave kOctaves[] = {{1.0, 0.62}, {2.17, 0.27}, {4.61, 0.11}};

} // namespace

QString shakeCommitName(ShakeCommit mode)
{
    return mode == ShakeCommit::Wiggle ? QStringLiteral("wiggle") : QStringLiteral("bake");
}

bool shakeCommitFromName(QStringView name, ShakeCommit *out)
{
    if (name == u"bake")
        *out = ShakeCommit::Bake;
    else if (name == u"wiggle")
        *out = ShakeCommit::Wiggle;
    else
        return false;
    return true;
}

void clampShake(CameraShake &s)
{
    const CameraShake d;
    const auto keep = [](double v, double lo, double hi, double fallback) {
        return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    s.frequency = keep(s.frequency, kShakeMinFrequency, kShakeMaxFrequency, d.frequency);
    s.amplitude = keep(s.amplitude, 0.0, kShakeMaxAmplitude, d.amplitude);
    s.rotation = keep(s.rotation, 0.0, kShakeMaxRotation, d.rotation);
    s.seed = std::clamp(s.seed, 0, kShakeMaxSeed);
}

double shakeNoise(int seed, int axis, double phase)
{
    if (!std::isfinite(phase))
        return 0.0;
    double sum = 0.0;
    std::uint64_t key = mix((static_cast<std::uint64_t>(static_cast<std::uint32_t>(seed)) << 8)
                            ^ static_cast<std::uint64_t>(axis + 1));
    for (const Octave &o : kOctaves) {
        key = mix(key);
        // Each axis and octave starts at its own place between lattice points.
        const double x = phase * o.rate + static_cast<double>(key >> 11) * 0x1.0p-53;
        const double cell = std::floor(x);
        const double f = x - cell;
        const double w = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
        const auto i = static_cast<std::int64_t>(cell);
        const double a = lattice(key, i), b = lattice(key, i + 1);
        sum += o.weight * (a + (b - a) * w);
    }
    return sum;
}

ShakeOffset shakeAt(const CameraShake &shake, double seconds)
{
    ShakeOffset out;
    if (!shake.enabled)
        return out;
    CameraShake s = shake;
    clampShake(s);
    const double phase = seconds * s.frequency;
    const auto axis = [&](int i, double size) { return size > 0.0 ? size * shakeNoise(s.seed, i, phase) : 0.0; };
    out.position = {axis(0, s.amplitude), axis(1, s.amplitude), axis(2, s.amplitude)};
    out.rotation = {axis(3, s.rotation), axis(4, s.rotation), axis(5, s.rotation)};
    return out;
}

RigPose shakenPose(const RigPose &pose, const CameraShake &shake, double seconds, const math::CompFrame &comp)
{
    if (!shake.enabled || !comp.isValid())
        return pose;
    const ShakeOffset offset = shakeAt(shake, seconds);
    math::AeTransformValues values; // a camera parented to the unshaken one
    values.position = offset.position;
    values.rotation = offset.rotation;
    const math::Transform local = math::aeTransformToSpatial(comp, values, math::AeParenting::Parented);
    RigPose out = pose;
    out.position = pose.position + pose.rotation.rotate(local.position);
    out.rotation = (pose.rotation * local.rotation).normalized();
    return out;
}

} // namespace spatialae::camera
