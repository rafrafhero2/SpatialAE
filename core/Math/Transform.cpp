#include "Math/Transform.h"

#include <algorithm>
#include <cmath>

namespace spatialae::math {

namespace {

double maxAbsElement(const Mat4 &m)
{
    double r = 0.0;
    for (double v : m.m)
        r = std::max(r, std::abs(v));
    return r;
}

} // namespace

Mat4 Transform::toMatrix() const
{
    // Equivalent to T(position) * R * S * T(-pivot), computed directly.
    const Mat4 rs = Mat4::rotation(rotation) * Mat4::scaling(scale);
    Mat4 out = rs;
    const Vec3 t = position - rs.mapDirection(pivot);
    out(0, 3) = t.x;
    out(1, 3) = t.y;
    out(2, 3) = t.z;
    return out;
}

bool Transform::isValid() const
{
    return position.isFinite() && rotation.isFinite() && rotation.length() > 0.0 &&
           scale.isFinite() && pivot.isFinite();
}

DecomposeResult decompose(const Mat4 &matrix, const Vec3 &pivot)
{
    DecomposeResult result;
    result.transform.pivot = pivot;
    if (!matrix.isFinite() || !matrix.isAffine())
        return result;

    Vec3 c0 = matrix.column3(0);
    Vec3 c1 = matrix.column3(1);
    Vec3 c2 = matrix.column3(2);
    Vec3 s{c0.length(), c1.length(), c2.length()};
    const double tiny = 1e-12 * std::max(1.0, maxAbsElement(matrix));
    if (s.x <= tiny || s.y <= tiny || s.z <= tiny)
        return result; // a zero scale axis has no recoverable rotation

    if (matrix.linearDeterminant() < 0.0) {
        s.x = -s.x; // mirror expressed on X
    }
    c0 = c0 / s.x;
    c1 = c1 / s.y;
    c2 = c2 / s.z;
    // Gram-Schmidt: exact for orthogonal input, closest-ish rotation for
    // sheared input (then flagged inexact below).
    const Vec3 r0 = c0.normalized();
    const Vec3 r1 = (c1 - r0 * r0.dot(c1)).normalized();
    const Vec3 r2 = r0.cross(r1);

    Transform &t = result.transform;
    t.rotation = Quat::fromRotationColumns(r0, r1, r2);
    t.scale = s;
    // translation = position - (R S) pivot  =>  position = translation + (R S) pivot
    const Mat4 rs = Mat4::rotation(t.rotation) * Mat4::scaling(t.scale);
    t.position = matrix.translationPart() + rs.mapDirection(pivot);

    result.ok = t.isValid();
    const double tolerance = 1e-9 * std::max(1.0, maxAbsElement(matrix));
    result.exact = result.ok && fuzzyEqual(t.toMatrix(), matrix, tolerance);
    return result;
}

bool fuzzyEqual(const Transform &a, const Transform &b, double epsilon)
{
    return fuzzyEqual(a.position, b.position, epsilon) &&
           fuzzySameRotation(a.rotation, b.rotation, epsilon) &&
           fuzzyEqual(a.scale, b.scale, epsilon) && fuzzyEqual(a.pivot, b.pivot, epsilon);
}

} // namespace spatialae::math
