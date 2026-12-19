#include "Math/Quat.h"

#include <algorithm>
#include <numbers>

namespace raf3d::math {

Quat Quat::fromAxisAngle(const Vec3 &axis, double radians)
{
    const Vec3 n = axis.normalized();
    if (n == Vec3{})
        return identity();
    const double half = radians * 0.5;
    const double s = std::sin(half);
    return {std::cos(half), n.x * s, n.y * s, n.z * s};
}

Quat Quat::fromAxisAngleDegrees(const Vec3 &axis, double degrees)
{
    return fromAxisAngle(axis, degrees * std::numbers::pi / 180.0);
}

Quat Quat::operator*(const Quat &o) const
{
    return {w * o.w - x * o.x - y * o.y - z * o.z, w * o.x + x * o.w + y * o.z - z * o.y,
            w * o.y - x * o.z + y * o.w + z * o.x, w * o.z + x * o.y - y * o.x + z * o.w};
}

double Quat::length() const
{
    return std::sqrt(w * w + x * x + y * y + z * z);
}

Quat Quat::normalized() const
{
    const double len = length();
    if (!(len > 0.0))
        return identity();
    return {w / len, x / len, y / len, z / len};
}

Vec3 Quat::rotate(const Vec3 &v) const
{
    // v' = v + 2w(u x v) + 2 u x (u x v), with u = (x, y, z).
    const Vec3 u{x, y, z};
    const Vec3 t = u.cross(v) * 2.0;
    return v + t * w + u.cross(t);
}

bool Quat::isFinite() const
{
    return std::isfinite(w) && std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

bool fuzzySameRotation(const Quat &a, const Quat &b, double epsilon)
{
    const Quat na = a.normalized();
    const Quat nb = b.normalized();
    // q and -q are the same rotation: compare against b with the sign that
    // matches a's hemisphere.
    const double d = na.w * nb.w + na.x * nb.x + na.y * nb.y + na.z * nb.z;
    const double s = d < 0.0 ? -1.0 : 1.0;
    return std::abs(na.w - s * nb.w) <= epsilon && std::abs(na.x - s * nb.x) <= epsilon &&
           std::abs(na.y - s * nb.y) <= epsilon && std::abs(na.z - s * nb.z) <= epsilon;
}

} // namespace raf3d::math
