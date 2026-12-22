#include "GizmoMath.h"

#include <QtCore/QtMath>

#include <algorithm>
#include <cmath>

namespace spatialae::proto::gizmo {

namespace {
constexpr float kEpsilon = 1e-6f;
}

std::optional<float> closestAxisParameter(const Ray &ray, const QVector3D &axisOrigin,
                                          const QVector3D &axisDir)
{
    // Closest points between two lines: P(s) = ray.origin + s*d1, Q(t) = axisOrigin + t*d2.
    const QVector3D d1 = ray.direction;
    const QVector3D d2 = axisDir;
    const QVector3D r = ray.origin - axisOrigin;

    const float a = QVector3D::dotProduct(d1, d1);
    const float b = QVector3D::dotProduct(d1, d2);
    const float c = QVector3D::dotProduct(d2, d2);
    const float d = QVector3D::dotProduct(d1, r);
    const float e = QVector3D::dotProduct(d2, r);

    const float denom = a * c - b * b;
    if (std::abs(denom) < 1e-4f * a * c)
        return std::nullopt; // Parallel: the drag direction is undefined.

    return (a * e - b * d) / denom;
}

std::optional<QVector3D> rayPlaneIntersection(const Ray &ray, const QVector3D &planePoint,
                                              const QVector3D &planeNormal)
{
    const float denom = QVector3D::dotProduct(planeNormal, ray.direction);
    if (std::abs(denom) < kEpsilon)
        return std::nullopt;
    const float t = QVector3D::dotProduct(planePoint - ray.origin, planeNormal) / denom;
    if (t < 0.0f)
        return std::nullopt;
    return ray.origin + ray.direction * t;
}

float signedAngleAroundAxis(const QVector3D &from, const QVector3D &to, const QVector3D &axis)
{
    const QVector3D n = axis.normalized();
    // Project both vectors onto the plane perpendicular to the axis.
    const QVector3D a = from - n * QVector3D::dotProduct(from, n);
    const QVector3D b = to - n * QVector3D::dotProduct(to, n);
    if (a.lengthSquared() < kEpsilon || b.lengthSquared() < kEpsilon)
        return 0.0f;
    const float sinPart = QVector3D::dotProduct(QVector3D::crossProduct(a, b), n);
    const float cosPart = QVector3D::dotProduct(a, b);
    return qRadiansToDegrees(std::atan2(sinPart, cosPart));
}

QQuaternion rotateLocalAroundWorldAxis(const QQuaternion &startLocal,
                                       const QQuaternion &parentSceneRotation,
                                       const QVector3D &worldAxis, float angleDeg)
{
    const QQuaternion q = QQuaternion::fromAxisAndAngle(worldAxis.normalized(), angleDeg);
    const QQuaternion result =
        parentSceneRotation.inverted() * q * parentSceneRotation * startLocal;
    return result.normalized();
}

float worldUnitsPerPixel(bool orthographic, float depth, float verticalFovDeg,
                         float viewportHeightPx, float orthoMagnification)
{
    if (viewportHeightPx <= 0.0f)
        return 0.0f;
    if (orthographic)
        return orthoMagnification > 0.0f ? 1.0f / orthoMagnification : 0.0f;
    const float halfFov = qDegreesToRadians(verticalFovDeg) * 0.5f;
    return 2.0f * std::max(depth, 0.0f) * std::tan(halfFov) / viewportHeightPx;
}

float matchingOrthoMagnification(float distance, float verticalFovDeg, float viewportHeightPx)
{
    const float halfFov = qDegreesToRadians(verticalFovDeg) * 0.5f;
    const float visibleHeight = 2.0f * distance * std::tan(halfFov);
    return visibleHeight > 0.0f ? viewportHeightPx / visibleHeight : 1.0f;
}

float screenAngle(const QVector2D &center, const QVector2D &start, const QVector2D &current)
{
    const QVector2D a = start - center;
    const QVector2D b = current - center;
    if (a.lengthSquared() < kEpsilon || b.lengthSquared() < kEpsilon)
        return 0.0f;
    // Screen y points down, so negate to get counter-clockwise-positive angles.
    const float cross = a.x() * b.y() - a.y() * b.x();
    const float dot = a.x() * b.x() + a.y() * b.y();
    return -qRadiansToDegrees(std::atan2(cross, dot));
}

} // namespace spatialae::proto::gizmo
