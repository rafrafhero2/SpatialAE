#pragma once

#include "Math/Mat4.h"
#include "Math/Quat.h"
#include "Math/Vec3.h"

namespace spatialae::math {

// A local transform: translation, rotation, scale and pivot.
//
//     matrix = T(position) * R(rotation) * S(scale) * T(-pivot)
//
// The pivot (After Effects "anchor point") is the point in the object's own
// space that `position` places, and that rotation and scale happen about.
// This is the same order After Effects composes a layer's transform; the
// AE <-> SpatialAe axis conversion itself is not part of this type.
// See docs/scene-data.md.
struct Transform
{
    Vec3 position;
    Quat rotation;
    Vec3 scale{1.0, 1.0, 1.0};
    Vec3 pivot;

    [[nodiscard]] Mat4 toMatrix() const;
    // All components finite, rotation non-zero.
    [[nodiscard]] bool isValid() const;
    bool operator==(const Transform &) const = default;
};

struct DecomposeResult
{
    Transform transform;
    // False when the matrix cannot be represented at all (singular, not
    // affine, or non-finite); `transform` is then unchanged input pivot only.
    bool ok = false;
    // True when `transform.toMatrix()` reproduces the input matrix. False
    // when the matrix contains shear (for example a rotated child under a
    // non-uniformly scaled parent): the result is then the closest
    // position/rotation/scale, and the caller must decide whether to accept it.
    bool exact = false;
};

// Splits an affine matrix into position, rotation and scale for a given pivot.
// A negative determinant (mirroring) is expressed as a negative X scale.
DecomposeResult decompose(const Mat4 &matrix, const Vec3 &pivot = {});

bool fuzzyEqual(const Transform &a, const Transform &b, double epsilon = 1e-9);

} // namespace spatialae::math
