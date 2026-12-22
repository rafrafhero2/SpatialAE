#pragma once

#include "Math/Mat4.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vec3.h"

namespace spatialae::math {

// Centralized After Effects <-> SpatialAe coordinate conversion.
//
// Every rule here was measured in After Effects 26.3 with toWorld()/toComp()
// expressions; the measured values are test fixtures in
// tests/unit/tst_aecoordinates.cpp. Full description and derivation:
// docs/coordinate-systems.md.
//
// AE composition space:  origin top-left of the comp, +X right, +Y down,
//                        +Z away from the viewer, units = comp pixels.
// SpatialAe world space:       origin at the comp centre (z = 0), +X right, +Y up,
//                        +Z towards the viewer (Qt Quick 3D's camera looks
//                        down -Z), units = square pixels.
//
// Both are right-handed. The axis change is a 180 degree rotation about X,
// A = diag(1, -1, -1), which is a proper rotation: handedness, rotation
// angles and the order of matrix products are preserved.
//
// Non-square pixels: AE does its 3D math in square pixels. A comp point
// (x, y, z) sits at (x * PAR, y, z) in that square space (measured: projection,
// rotation and parenting in 0.9091 and 1.3333 comps). SpatialAe works in the square
// space, so a SpatialAe scene never contains the PAR distortion.
//
//     p_spatial = A * (S * p_ae - S * c),  S = diag(PAR, 1, 1),  c = (W/2, H/2, 0)
struct CompFrame
{
    double width = 1920.0;    // comp pixels
    double height = 1080.0;   // comp pixels
    double pixelAspect = 1.0; // pixel width / pixel height

    // Width, height and pixel aspect finite and > 0.
    [[nodiscard]] bool isValid() const;
    // Comp centre in AE comp pixels.
    [[nodiscard]] Vec3 aeCenter() const { return {width * 0.5, height * 0.5, 0.0}; }
    // Display width in square pixels.
    [[nodiscard]] double squareWidth() const { return width * pixelAspect; }
};

// How AE scales an object's *local* space in non-square-pixel comps.
// Layers (nulls, solids, footage): local X is in comp pixels, like the comp.
// Cameras and lights: local space is square (they have no pixels).
// Matters only when converting AE matrices such as toWorld(); the values in
// AeTransformValues convert the same way for both kinds.
enum class AeObjectSpace {
    Layer,
    CameraOrLight,
};

enum class AeParenting {
    TopLevel, // position is in comp space
    Parented, // position is in the parent's local space
};

// --- Axis change only (no origin, no pixel aspect) --------------------------
// A = diag(1, -1, -1). Its own inverse, so the same function converts back.
constexpr Vec3 aeAxesToSpatial(const Vec3 &v)
{
    return {v.x, -v.y, -v.z};
}
constexpr Vec3 spatialAxesToAe(const Vec3 &v)
{
    return aeAxesToSpatial(v);
}
// A * q * A^-1 for a rotation q.
constexpr Quat aeRotationToSpatial(const Quat &q)
{
    return {q.w, q.x, -q.y, -q.z};
}
constexpr Quat spatialRotationToAe(const Quat &q)
{
    return aeRotationToSpatial(q);
}

// --- Points and offsets ---------------------------------------------------
// A point in AE comp space <-> a point in SpatialAe world space.
Vec3 aeCompPointToSpatial(const CompFrame &comp, const Vec3 &point);
Vec3 spatialPointToAeComp(const CompFrame &comp, const Vec3 &point);
// The same conversions as matrices: p_spatial = aeCompToSpatialMatrix(comp) * p_ae.
Mat4 aeCompToSpatialMatrix(const CompFrame &comp);
Mat4 spatialToAeCompMatrix(const CompFrame &comp);
// Vectors and points in a parent's local space (no comp-centre offset):
// v_spatial = A * S * v_ae.
Vec3 aeOffsetToSpatial(const CompFrame &comp, const Vec3 &offset);
Vec3 spatialOffsetToAe(const CompFrame &comp, const Vec3 &offset);

// --- Object matrices --------------------------------------------------------
// Converts an AE object-to-comp matrix (what toWorld() applies) into a SpatialAe
// object-to-world matrix, and back. The SpatialAe matrix maps SpatialAe object-local
// coordinates; it is a plain T * R * S product without PAR distortion.
Mat4 aeWorldMatrixToSpatial(const CompFrame &comp, const Mat4 &aeWorld, AeObjectSpace space);
Mat4 spatialWorldMatrixToAe(const CompFrame &comp, const Mat4 &spatialWorld, AeObjectSpace space);

// --- Transform property values ----------------------------------------------
// The Transform group of an AE 3D layer, camera or light, in AE units.
struct AeTransformValues
{
    Vec3 anchorPoint;               // layer pixels; cameras and lights have none (keep 0)
    Vec3 position;                  // comp pixels, or parent-local units when parented
    Vec3 scale{100.0, 100.0, 100.0}; // percent; cameras and lights have none (keep 100)
    Vec3 orientation;               // degrees
    Vec3 rotation;                  // X/Y/Z Rotation, degrees

    bool operator==(const AeTransformValues &) const = default;
};

// Rotation from Orientation and X/Y/Z Rotation, in AE axes:
//     R = Rx(o.x) Ry(o.y) Rz(o.z) * Rx(r.x) Ry(r.y) Rz(r.z)
// (measured: both use XYZ order, Orientation is the outer factor).
Quat aeOrientationRotationQuat(const Vec3 &orientationDegrees, const Vec3 &rotationDegrees);

// Auto-orient towards a point of interest (two-node cameras, spot lights with
// a point of interest), in AE axes, from square-pixel positions.
// Local +Z points at the target and local +X is horizontal: x = normalize(+Y
// cross z). When the view direction is exactly parallel to Y, AE uses
// x = +X (measured); 1e-3 px away from vertical it already uses the general
// rule. eye == target was not measured; the result is then identity.
Quat aeLookAtQuat(const Vec3 &eyeSquare, const Vec3 &targetSquare);

// AE transform values -> SpatialAe local Transform (in the parent's SpatialAe space, or
// SpatialAe world space for TopLevel). `pointOfInterest`, when given, is in the same
// space as `values.position` and makes the object auto-orient as AE does:
//     R = lookAt * orientation * rotation
// Exact: the composed SpatialAe world matrices match AE's toWorld() for nested
// parents, non-uniform scale and non-square pixels.
Transform aeTransformToSpatial(const CompFrame &comp, const AeTransformValues &values, AeParenting parenting,
                           const Vec3 *pointOfInterest = nullptr);

struct AeTransformResult
{
    AeTransformValues values;
    // False when the SpatialAe transform cannot be expressed (invalid comp or
    // transform, or eye == point of interest).
    bool ok = false;
};

// SpatialAe local Transform -> AE transform values.
//
// AE splits rotation over Orientation and X/Y/Z Rotation; any split is
// valid. This keeps `reference.orientation` and solves X/Y/Z Rotation,
// choosing the Euler solution closest to `reference.rotation` so animation
// stays continuous. For auto-oriented objects pass the AE point of interest
// that will be written with the result.
AeTransformResult spatialTransformToAe(const CompFrame &comp, const Transform &transform, AeParenting parenting,
                                   const AeTransformValues &reference, const Vec3 *pointOfInterest = nullptr);

} // namespace spatialae::math
