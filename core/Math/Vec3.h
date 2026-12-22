#pragma once

#include <cmath>

namespace spatialae::math {

// Double-precision 3D vector. Plain value type; no dependency on Qt Gui so the
// core stays usable without a UI (QVector3D lives in Qt Gui and is float-only).
struct Vec3
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Vec3() = default;
    constexpr Vec3(double xv, double yv, double zv) : x(xv), y(yv), z(zv) {}

    constexpr Vec3 operator+(const Vec3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    constexpr Vec3 &operator+=(const Vec3 &o)
    {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }
    constexpr bool operator==(const Vec3 &) const = default;

    // Component-wise product.
    [[nodiscard]] constexpr Vec3 scaled(const Vec3 &o) const { return {x * o.x, y * o.y, z * o.z}; }
    [[nodiscard]] constexpr double dot(const Vec3 &o) const { return x * o.x + y * o.y + z * o.z; }
    [[nodiscard]] constexpr Vec3 cross(const Vec3 &o) const
    {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    [[nodiscard]] double length() const { return std::sqrt(dot(*this)); }
    [[nodiscard]] Vec3 normalized() const
    {
        const double len = length();
        return len > 0.0 ? *this / len : Vec3{};
    }
    [[nodiscard]] bool isFinite() const
    {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
    }
};

constexpr Vec3 operator*(double s, const Vec3 &v)
{
    return v * s;
}

// True when every component differs by at most `epsilon`.
inline bool fuzzyEqual(const Vec3 &a, const Vec3 &b, double epsilon = 1e-9)
{
    return std::abs(a.x - b.x) <= epsilon && std::abs(a.y - b.y) <= epsilon &&
           std::abs(a.z - b.z) <= epsilon;
}

} // namespace spatialae::math
