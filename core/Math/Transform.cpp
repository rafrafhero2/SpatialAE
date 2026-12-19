#include "Math/Transform.h"

#include <algorithm>
#include <cmath>

namespace raf3d::math {

namespace {

// Shepperd's method: quaternion from an orthonormal rotation matrix.
Quat quatFromRotationColumns(const Vec3 &c0, const Vec3 &c1, const Vec3 &c2)
{
    // Element (row r, column c).
    const double m00 = c0.x, m10 = c0.y, m20 = c0.z;
    const double m01 = c1.x, m11 = c1.y, m21 = c1.z;
    const double m02 = c2.x, m12 = c2.y, m22 = c2.z;
    const double trace = m00 + m11 + m22;
    Quat q;
    if (trace > 0.0) {
        const double s = std::sqrt(trace + 1.0) * 2.0;
        q = {0.25 * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s};
    } else if (m00 > m11 && m00 > m22) {
        const double s = std::sqrt(1.0 + m00 - m11 - m22) * 2.0;
        q = {(m21 - m12) / s, 0.25 * s, (m01 + m10) / s, (m02 + m20) / s};
    } else if (m11 > m22) {
        const double s = std::sqrt(1.0 + m11 - m00 - m22) * 2.0;
        q = {(m02 - m20) / s, (m01 + m10) / s, 0.25 * s, (m12 + m21) / s};
    } else {
        const double s = std::sqrt(1.0 + m22 - m00 - m11) * 2.0;
        q = {(m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, 0.25 * s};
    }
    q = q.normalized();
    // Canonical sign: w >= 0, so equal rotations compare equal more often.
    if (q.w < 0.0)
        q = {-q.w, -q.x, -q.y, -q.z};
    return q;
}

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
    t.rotation = quatFromRotationColumns(r0, r1, r2);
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

} // namespace raf3d::math
