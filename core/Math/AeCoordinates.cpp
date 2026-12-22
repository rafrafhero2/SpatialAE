#include "Math/AeCoordinates.h"

#include "Math/Euler.h"

#include <cmath>

namespace spatialae::math {

namespace {

// Cross-product length below which the look-at direction counts as exactly
// vertical (AE then uses local X = +X).
constexpr double kVerticalEpsilon = 1e-12;

const Mat4 &axesMatrix()
{
    static const Mat4 a = Mat4::scaling({1.0, -1.0, -1.0});
    return a;
}

// S = diag(PAR, 1, 1).
Vec3 toSquare(const CompFrame &comp, const Vec3 &v)
{
    return {v.x * comp.pixelAspect, v.y, v.z};
}

Vec3 fromSquare(const CompFrame &comp, const Vec3 &v)
{
    return {v.x / comp.pixelAspect, v.y, v.z};
}

Mat4 squareMatrix(const CompFrame &comp)
{
    return Mat4::scaling({comp.pixelAspect, 1.0, 1.0});
}

Mat4 inverseSquareMatrix(const CompFrame &comp)
{
    return Mat4::scaling({1.0 / comp.pixelAspect, 1.0, 1.0});
}

// Object-local conversion K (AE object space -> SpatialAe object space).
Mat4 localMatrix(const CompFrame &comp, AeObjectSpace space)
{
    return space == AeObjectSpace::Layer ? axesMatrix() * squareMatrix(comp) : axesMatrix();
}

Mat4 inverseLocalMatrix(const CompFrame &comp, AeObjectSpace space)
{
    // A is its own inverse.
    return space == AeObjectSpace::Layer ? inverseSquareMatrix(comp) * axesMatrix() : axesMatrix();
}

} // namespace

bool CompFrame::isValid() const
{
    return std::isfinite(width) && std::isfinite(height) && std::isfinite(pixelAspect) && width > 0.0 &&
           height > 0.0 && pixelAspect > 0.0;
}

Vec3 aeCompPointToSpatial(const CompFrame &comp, const Vec3 &point)
{
    return aeAxesToSpatial(toSquare(comp, point - comp.aeCenter()));
}

Vec3 spatialPointToAeComp(const CompFrame &comp, const Vec3 &point)
{
    return fromSquare(comp, spatialAxesToAe(point)) + comp.aeCenter();
}

Mat4 aeCompToSpatialMatrix(const CompFrame &comp)
{
    // A * S * T(-c)
    return axesMatrix() * squareMatrix(comp) * Mat4::translation(-comp.aeCenter());
}

Mat4 spatialToAeCompMatrix(const CompFrame &comp)
{
    // T(c) * S^-1 * A
    return Mat4::translation(comp.aeCenter()) * inverseSquareMatrix(comp) * axesMatrix();
}

Vec3 aeOffsetToSpatial(const CompFrame &comp, const Vec3 &offset)
{
    return aeAxesToSpatial(toSquare(comp, offset));
}

Vec3 spatialOffsetToAe(const CompFrame &comp, const Vec3 &offset)
{
    return fromSquare(comp, spatialAxesToAe(offset));
}

Mat4 aeWorldMatrixToSpatial(const CompFrame &comp, const Mat4 &aeWorld, AeObjectSpace space)
{
    return aeCompToSpatialMatrix(comp) * aeWorld * inverseLocalMatrix(comp, space);
}

Mat4 spatialWorldMatrixToAe(const CompFrame &comp, const Mat4 &spatialWorld, AeObjectSpace space)
{
    return spatialToAeCompMatrix(comp) * spatialWorld * localMatrix(comp, space);
}

Quat aeOrientationRotationQuat(const Vec3 &orientationDegrees, const Vec3 &rotationDegrees)
{
    return (quatFromEulerDegrees(orientationDegrees, EulerOrder::XYZ) *
            quatFromEulerDegrees(rotationDegrees, EulerOrder::XYZ))
        .normalized();
}

Quat aeLookAtQuat(const Vec3 &eyeSquare, const Vec3 &targetSquare)
{
    const Vec3 z = (targetSquare - eyeSquare).normalized();
    if (z == Vec3{})
        return Quat::identity();
    Vec3 x = Vec3{0.0, 1.0, 0.0}.cross(z);
    if (x.length() <= kVerticalEpsilon)
        x = {1.0, 0.0, 0.0};
    else
        x = x.normalized();
    const Vec3 y = z.cross(x);
    return Quat::fromRotationColumns(x, y, z);
}

Transform aeTransformToSpatial(const CompFrame &comp, const AeTransformValues &values, AeParenting parenting,
                           const Vec3 *pointOfInterest)
{
    const Vec3 positionSquare = toSquare(comp, values.position);
    Quat rotation = aeOrientationRotationQuat(values.orientation, values.rotation);
    if (pointOfInterest)
        rotation = (aeLookAtQuat(positionSquare, toSquare(comp, *pointOfInterest)) * rotation).normalized();

    Transform t;
    t.position = parenting == AeParenting::TopLevel ? aeCompPointToSpatial(comp, values.position)
                                                    : aeAxesToSpatial(positionSquare);
    t.rotation = aeRotationToSpatial(rotation);
    t.scale = values.scale / 100.0;
    t.pivot = aeOffsetToSpatial(comp, values.anchorPoint);
    return t;
}

AeTransformResult spatialTransformToAe(const CompFrame &comp, const Transform &transform, AeParenting parenting,
                                   const AeTransformValues &reference, const Vec3 *pointOfInterest)
{
    AeTransformResult result;
    result.values = reference;
    if (!comp.isValid() || !transform.isValid())
        return result;

    AeTransformValues v;
    v.position = parenting == AeParenting::TopLevel ? spatialPointToAeComp(comp, transform.position)
                                                    : spatialOffsetToAe(comp, transform.position);
    v.anchorPoint = spatialOffsetToAe(comp, transform.pivot);
    v.scale = transform.scale * 100.0;
    v.orientation = reference.orientation;

    Quat aeRotation = spatialRotationToAe(transform.rotation.normalized());
    if (pointOfInterest) {
        const Vec3 eye = toSquare(comp, v.position);
        const Vec3 target = toSquare(comp, *pointOfInterest);
        if ((target - eye).length() == 0.0)
            return result;
        aeRotation = aeLookAtQuat(eye, target).conjugated() * aeRotation;
    }
    const Quat orientation = quatFromEulerDegrees(reference.orientation, EulerOrder::XYZ);
    const Quat xyz = (orientation.conjugated() * aeRotation).normalized();
    v.rotation = eulerDegreesFromQuat(xyz, EulerOrder::XYZ, reference.rotation);

    if (!v.position.isFinite() || !v.anchorPoint.isFinite() || !v.scale.isFinite() || !v.rotation.isFinite())
        return result;
    result.values = v;
    result.ok = true;
    return result;
}

} // namespace spatialae::math
