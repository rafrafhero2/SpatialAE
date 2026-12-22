#include "Math/Mat4.h"

#include <cmath>

namespace spatialae::math {

Mat4 Mat4::translation(const Vec3 &t)
{
    Mat4 r;
    r(0, 3) = t.x;
    r(1, 3) = t.y;
    r(2, 3) = t.z;
    return r;
}

Mat4 Mat4::rotation(const Quat &qIn)
{
    const Quat q = qIn.normalized();
    const double xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const double xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const double wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    Mat4 r;
    r(0, 0) = 1.0 - 2.0 * (yy + zz);
    r(0, 1) = 2.0 * (xy - wz);
    r(0, 2) = 2.0 * (xz + wy);
    r(1, 0) = 2.0 * (xy + wz);
    r(1, 1) = 1.0 - 2.0 * (xx + zz);
    r(1, 2) = 2.0 * (yz - wx);
    r(2, 0) = 2.0 * (xz - wy);
    r(2, 1) = 2.0 * (yz + wx);
    r(2, 2) = 1.0 - 2.0 * (xx + yy);
    return r;
}

Mat4 Mat4::scaling(const Vec3 &s)
{
    Mat4 r;
    r(0, 0) = s.x;
    r(1, 1) = s.y;
    r(2, 2) = s.z;
    return r;
}

Mat4 Mat4::operator*(const Mat4 &o) const
{
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k)
                sum += (*this)(row, k) * o(k, c);
            r(row, c) = sum;
        }
    }
    return r;
}

Vec3 Mat4::mapPoint(const Vec3 &p) const
{
    return mapDirection(p) + translationPart();
}

Vec3 Mat4::mapDirection(const Vec3 &d) const
{
    const Mat4 &a = *this;
    return {a(0, 0) * d.x + a(0, 1) * d.y + a(0, 2) * d.z,
            a(1, 0) * d.x + a(1, 1) * d.y + a(1, 2) * d.z,
            a(2, 0) * d.x + a(2, 1) * d.y + a(2, 2) * d.z};
}

double Mat4::linearDeterminant() const
{
    const Mat4 &a = *this;
    return a(0, 0) * (a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1)) -
           a(0, 1) * (a(1, 0) * a(2, 2) - a(1, 2) * a(2, 0)) +
           a(0, 2) * (a(1, 0) * a(2, 1) - a(1, 1) * a(2, 0));
}

bool Mat4::invertAffine(Mat4 &out) const
{
    const double det = linearDeterminant();
    if (!std::isfinite(det) || std::abs(det) < 1e-300)
        return false;
    const Mat4 &a = *this;
    const double inv = 1.0 / det;
    Mat4 r;
    r(0, 0) = (a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1)) * inv;
    r(0, 1) = (a(0, 2) * a(2, 1) - a(0, 1) * a(2, 2)) * inv;
    r(0, 2) = (a(0, 1) * a(1, 2) - a(0, 2) * a(1, 1)) * inv;
    r(1, 0) = (a(1, 2) * a(2, 0) - a(1, 0) * a(2, 2)) * inv;
    r(1, 1) = (a(0, 0) * a(2, 2) - a(0, 2) * a(2, 0)) * inv;
    r(1, 2) = (a(0, 2) * a(1, 0) - a(0, 0) * a(1, 2)) * inv;
    r(2, 0) = (a(1, 0) * a(2, 1) - a(1, 1) * a(2, 0)) * inv;
    r(2, 1) = (a(0, 1) * a(2, 0) - a(0, 0) * a(2, 1)) * inv;
    r(2, 2) = (a(0, 0) * a(1, 1) - a(0, 1) * a(1, 0)) * inv;
    const Vec3 t = r.mapDirection(translationPart());
    r(0, 3) = -t.x;
    r(1, 3) = -t.y;
    r(2, 3) = -t.z;
    out = r;
    return true;
}

bool Mat4::isAffine() const
{
    const Mat4 &a = *this;
    return a(3, 0) == 0.0 && a(3, 1) == 0.0 && a(3, 2) == 0.0 && a(3, 3) == 1.0;
}

bool Mat4::isFinite() const
{
    for (double v : m) {
        if (!std::isfinite(v))
            return false;
    }
    return true;
}

bool fuzzyEqual(const Mat4 &a, const Mat4 &b, double epsilon)
{
    for (int i = 0; i < 16; ++i) {
        if (std::abs(a.m[i] - b.m[i]) > epsilon)
            return false;
    }
    return true;
}

} // namespace spatialae::math
