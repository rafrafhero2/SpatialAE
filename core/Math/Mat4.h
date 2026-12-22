#pragma once

#include "Math/Quat.h"
#include "Math/Vec3.h"

#include <array>

namespace spatialae::math {

// 4x4 double matrix for affine transforms.
//
// Conventions (see docs/scene-data.md):
// - Column vectors: p' = M * p. Translation lives in the last column.
// - Storage is column-major: element (row r, column c) is m[c * 4 + r].
// - Products apply right to left: (A * B) * p == A * (B * p).
struct Mat4
{
    std::array<double, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    static constexpr Mat4 identity() { return {}; }
    static Mat4 translation(const Vec3 &t);
    static Mat4 rotation(const Quat &q);
    static Mat4 scaling(const Vec3 &s);

    [[nodiscard]] constexpr double operator()(int row, int column) const { return m[column * 4 + row]; }
    constexpr double &operator()(int row, int column) { return m[column * 4 + row]; }

    [[nodiscard]] Mat4 operator*(const Mat4 &o) const;
    bool operator==(const Mat4 &) const = default;

    [[nodiscard]] Vec3 mapPoint(const Vec3 &p) const;     // applies translation
    [[nodiscard]] Vec3 mapDirection(const Vec3 &d) const; // ignores translation
    [[nodiscard]] Vec3 column3(int column) const { return {(*this)(0, column), (*this)(1, column), (*this)(2, column)}; }
    [[nodiscard]] Vec3 translationPart() const { return column3(3); }

    // Determinant of the upper-left 3x3 (linear) part.
    [[nodiscard]] double linearDeterminant() const;
    // Inverse of an affine matrix (bottom row 0 0 0 1). Returns false and
    // leaves `out` untouched when the linear part is singular.
    bool invertAffine(Mat4 &out) const;
    [[nodiscard]] bool isAffine() const;
    [[nodiscard]] bool isFinite() const;
};

bool fuzzyEqual(const Mat4 &a, const Mat4 &b, double epsilon = 1e-9);

} // namespace spatialae::math
