#include "Math/Euler.h"

#include "Math/Mat4.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spatialae::math {

namespace {

constexpr double kRadToDeg = 180.0 / std::numbers::pi;
// |cos(middle angle)| below this is treated as gimbal lock.
constexpr double kGimbalEpsilon = 1e-9;

struct Axes
{
    int i; // outermost (left-most) factor
    int j; // middle factor
    int k; // innermost factor, applied first to vectors
    double sign; // +1 when (i, j, k) is a cyclic permutation of (0, 1, 2)
};

Axes axesFor(EulerOrder order)
{
    switch (order) {
    case EulerOrder::XYZ: return {0, 1, 2, 1.0};
    case EulerOrder::YZX: return {1, 2, 0, 1.0};
    case EulerOrder::ZXY: return {2, 0, 1, 1.0};
    case EulerOrder::XZY: return {0, 2, 1, -1.0};
    case EulerOrder::YXZ: return {1, 0, 2, -1.0};
    case EulerOrder::ZYX: return {2, 1, 0, -1.0};
    }
    return {0, 1, 2, 1.0};
}

Vec3 unitAxis(int axis)
{
    return {axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0};
}

double component(const Vec3 &v, int axis)
{
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

Vec3 withComponents(int i, double a, int j, double b, int k, double c)
{
    std::array<double, 3> v{};
    v[static_cast<size_t>(i)] = a;
    v[static_cast<size_t>(j)] = b;
    v[static_cast<size_t>(k)] = c;
    return {v[0], v[1], v[2]};
}

// The value equal to `degrees` modulo 360 that is closest to `reference`.
double nearestEquivalent(double degrees, double reference)
{
    return degrees + 360.0 * std::round((reference - degrees) / 360.0);
}

Vec3 nearestEquivalent(const Vec3 &degrees, const Vec3 &reference)
{
    return {nearestEquivalent(degrees.x, reference.x), nearestEquivalent(degrees.y, reference.y),
            nearestEquivalent(degrees.z, reference.z)};
}

double distanceSquared(const Vec3 &a, const Vec3 &b)
{
    const Vec3 d = a - b;
    return d.dot(d);
}

} // namespace

QString eulerOrderName(EulerOrder order)
{
    switch (order) {
    case EulerOrder::XYZ: return QStringLiteral("XYZ");
    case EulerOrder::XZY: return QStringLiteral("XZY");
    case EulerOrder::YXZ: return QStringLiteral("YXZ");
    case EulerOrder::YZX: return QStringLiteral("YZX");
    case EulerOrder::ZXY: return QStringLiteral("ZXY");
    case EulerOrder::ZYX: return QStringLiteral("ZYX");
    }
    return {};
}

Quat quatFromEulerDegrees(const Vec3 &degrees, EulerOrder order)
{
    const Axes ax = axesFor(order);
    const Quat qi = Quat::fromAxisAngleDegrees(unitAxis(ax.i), component(degrees, ax.i));
    const Quat qj = Quat::fromAxisAngleDegrees(unitAxis(ax.j), component(degrees, ax.j));
    const Quat qk = Quat::fromAxisAngleDegrees(unitAxis(ax.k), component(degrees, ax.k));
    return (qi * qj * qk).normalized();
}

Vec3 eulerDegreesFromQuat(const Quat &rotation, EulerOrder order, const Vec3 &reference)
{
    const Axes ax = axesFor(order);
    const Mat4 m = Mat4::rotation(rotation.normalized());
    const double s = ax.sign;
    const int i = ax.i, j = ax.j, k = ax.k;

    // R = Ri(a) * Rj(b) * Rk(c). With s the permutation sign:
    //   R(i,k) = s * sin(b)
    //   R(j,k) = -s * sin(a) cos(b),  R(k,k) = cos(a) cos(b)
    //   R(i,j) = -s * cos(b) sin(c),  R(i,i) = cos(b) cos(c)
    const double sinB = std::clamp(s * m(i, k), -1.0, 1.0);
    const double cosB = std::sqrt(std::max(0.0, 1.0 - sinB * sinB));

    if (cosB > kGimbalEpsilon) {
        const double b = std::asin(sinB);
        const double a = std::atan2(-s * m(j, k), m(k, k));
        const double c = std::atan2(-s * m(i, j), m(i, i));
        const Vec3 first =
            nearestEquivalent(withComponents(i, a * kRadToDeg, j, b * kRadToDeg, k, c * kRadToDeg), reference);
        // The other solution: (a + 180, 180 - b, c + 180).
        const Vec3 second = nearestEquivalent(
            withComponents(i, a * kRadToDeg + 180.0, j, 180.0 - b * kRadToDeg, k, c * kRadToDeg + 180.0),
            reference);
        return distanceSquared(second, reference) < distanceSquared(first, reference) ? second : first;
    }

    // Gimbal lock: only a +- c is determined. Keep the first-applied angle c
    // at its reference value and solve the outer angle a from
    // M' = R * Rk(c)^-1 = Ri(a) * Rj(b), whose column j is Ri(a) * e_j.
    const double c = component(reference, k);
    const Quat qk = Quat::fromAxisAngleDegrees(unitAxis(k), c);
    const Mat4 mp = Mat4::rotation(rotation.normalized() * qk.conjugated());
    const double a = std::atan2(s * mp(k, j), mp(j, j));
    // N = Ri(a)^-1 * M' = Rj(b); column k is cos(b) e_k + s sin(b) e_i.
    const Quat qi = Quat::fromAxisAngle(unitAxis(i), a);
    const Mat4 n = Mat4::rotation(qi.conjugated() * rotation.normalized() * qk.conjugated());
    const double b = std::atan2(s * n(i, k), n(k, k));
    Vec3 result = withComponents(i, a * kRadToDeg, j, b * kRadToDeg, k, c);
    result = nearestEquivalent(result, reference);
    return result;
}

Vec3 wrapDegrees360(const Vec3 &degrees)
{
    auto wrap = [](double v) {
        double r = std::fmod(v, 360.0);
        if (r < 0.0)
            r += 360.0;
        // fmod of a tiny negative value can round up to exactly 360.
        return r >= 360.0 ? 0.0 : r;
    };
    return {wrap(degrees.x), wrap(degrees.y), wrap(degrees.z)};
}

} // namespace spatialae::math
