#pragma once

#include "Math/Vec3.h"

namespace spatialae::math {

// Unit quaternion rotation, Hamilton convention, stored (w, x, y, z).
//
// Rotates column vectors: v' = q * v * conj(q). Composition `a * b` applies
// `b` first, then `a` (same order as matrix products). Angles are radians
// unless a function name says otherwise. Positive angles rotate
// counter-clockwise when looking down the axis towards the origin
// (right-hand rule). See docs/scene-data.md.
struct Quat
{
    double w = 1.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Quat() = default;
    constexpr Quat(double wv, double xv, double yv, double zv) : w(wv), x(xv), y(yv), z(zv) {}

    static constexpr Quat identity() { return {}; }
    // `axis` need not be normalized; a zero axis yields identity.
    static Quat fromAxisAngle(const Vec3 &axis, double radians);
    static Quat fromAxisAngleDegrees(const Vec3 &axis, double degrees);
    // Rotation whose matrix has these (orthonormal, right-handed) columns.
    // Shepperd's method; the result is normalized with w >= 0.
    static Quat fromRotationColumns(const Vec3 &c0, const Vec3 &c1, const Vec3 &c2);

    constexpr bool operator==(const Quat &) const = default;
    [[nodiscard]] Quat operator*(const Quat &o) const;

    [[nodiscard]] double length() const;
    // Returns identity for a zero-length quaternion.
    [[nodiscard]] Quat normalized() const;
    [[nodiscard]] constexpr Quat conjugated() const { return {w, -x, -y, -z}; }
    [[nodiscard]] Vec3 rotate(const Vec3 &v) const;
    [[nodiscard]] bool isFinite() const;
};

// True when both represent the same rotation within `epsilon` (q and -q are
// the same rotation).
bool fuzzySameRotation(const Quat &a, const Quat &b, double epsilon = 1e-9);

} // namespace spatialae::math
