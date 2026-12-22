#pragma once

#include <QtGui/QQuaternion>
#include <QtGui/QVector2D>
#include <QtGui/QVector3D>

#include <optional>

namespace spatialae::proto {

// Ray / axis / plane math used by transform gizmos and camera navigation.
// All vectors are in the same space (normally scene/world space).
// Pure functions: no Qt Quick dependency, covered by tests/unit/tst_gizmomath.
namespace gizmo {

struct Ray
{
    QVector3D origin;
    QVector3D direction; // normalized
};

// Parameter t such that axisOrigin + t * axisDir is the point on the axis
// closest to the ray. axisDir must be normalized. Returns nullopt when the ray
// is (nearly) parallel to the axis, where the answer is unstable.
std::optional<float> closestAxisParameter(const Ray &ray, const QVector3D &axisOrigin,
                                          const QVector3D &axisDir);

// Intersection of the ray with the plane (point, normal). nullopt when the ray
// is parallel to the plane or the hit is behind the ray origin.
std::optional<QVector3D> rayPlaneIntersection(const Ray &ray, const QVector3D &planePoint,
                                              const QVector3D &planeNormal);

// Signed angle in degrees from `from` to `to` around `axis` (right-handed).
// Inputs need not be normalized or perpendicular to the axis.
float signedAngleAroundAxis(const QVector3D &from, const QVector3D &to, const QVector3D &axis);

// New local rotation after rotating a node by `angleDeg` around a world-space
// axis, given its local rotation at drag start and its parent's scene rotation.
//   world' = Q * parent * local  =>  local' = parent^-1 * Q * parent * local
QQuaternion rotateLocalAroundWorldAxis(const QQuaternion &startLocal,
                                       const QQuaternion &parentSceneRotation,
                                       const QVector3D &worldAxis, float angleDeg);

// World units covered by one screen pixel at the given view depth.
//   perspective: 2 * depth * tan(fov/2) / viewportHeight
//   orthographic: 1 / magnification
float worldUnitsPerPixel(bool orthographic, float depth, float verticalFovDeg,
                         float viewportHeightPx, float orthoMagnification);

// Orthographic magnification that shows the same vertical extent at `distance`
// as a perspective camera with `verticalFovDeg` (keeps framing when toggling).
float matchingOrthoMagnification(float distance, float verticalFovDeg, float viewportHeightPx);

// Screen-space rotation angle (degrees) of `current` around `center` relative
// to `start`. Positive is counter-clockwise on screen (y down).
float screenAngle(const QVector2D &center, const QVector2D &start, const QVector2D &current);

} // namespace gizmo
} // namespace spatialae::proto
