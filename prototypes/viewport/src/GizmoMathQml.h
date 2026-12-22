#pragma once

#include "GizmoMath.h"

#include <QtCore/QObject>
#include <QtCore/QVariant>
#include <QtQml/qqmlregistration.h>

namespace spatialae::proto {

// QML facade over gizmo:: math so drag logic in QML calls tested C++.
class GizmoMathQml : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(GizmoMath)
    QML_SINGLETON

public:
    using QObject::QObject;

    // Returns the axis parameter, or undefined when the ray is parallel.
    Q_INVOKABLE QVariant closestAxisParameter(QVector3D rayOrigin, QVector3D rayDir,
                                              QVector3D axisOrigin, QVector3D axisDir) const
    {
        const auto t = gizmo::closestAxisParameter({rayOrigin, rayDir.normalized()}, axisOrigin,
                                                   axisDir.normalized());
        return t ? QVariant(*t) : QVariant();
    }

    Q_INVOKABLE QVariant rayPlaneIntersection(QVector3D rayOrigin, QVector3D rayDir,
                                              QVector3D planePoint, QVector3D planeNormal) const
    {
        const auto p = gizmo::rayPlaneIntersection({rayOrigin, rayDir.normalized()}, planePoint,
                                                   planeNormal.normalized());
        return p ? QVariant(*p) : QVariant();
    }

    Q_INVOKABLE QQuaternion rotateLocalAroundWorldAxis(QQuaternion startLocal,
                                                       QQuaternion parentSceneRotation,
                                                       QVector3D worldAxis, float angleDeg) const
    {
        return gizmo::rotateLocalAroundWorldAxis(startLocal, parentSceneRotation, worldAxis,
                                                 angleDeg);
    }

    Q_INVOKABLE QVector3D rotateVector(QVector3D v, QVector3D axis, float angleDeg) const
    {
        return QQuaternion::fromAxisAndAngle(axis.normalized(), angleDeg).rotatedVector(v);
    }

    Q_INVOKABLE float worldUnitsPerPixel(bool orthographic, float depth, float fovDeg,
                                         float viewportHeight, float orthoMagnification) const
    {
        return gizmo::worldUnitsPerPixel(orthographic, depth, fovDeg, viewportHeight,
                                         orthoMagnification);
    }

    Q_INVOKABLE float matchingOrthoMagnification(float distance, float fovDeg,
                                                 float viewportHeight) const
    {
        return gizmo::matchingOrthoMagnification(distance, fovDeg, viewportHeight);
    }

    Q_INVOKABLE float screenAngle(QPointF center, QPointF start, QPointF current) const
    {
        return gizmo::screenAngle(QVector2D(center), QVector2D(start), QVector2D(current));
    }
};

} // namespace spatialae::proto
