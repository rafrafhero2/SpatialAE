#pragma once

#include <QtCore/QVariant>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

namespace spatialae::proto {

// Line-list geometry: every two points form one segment.
// Used for axes, camera frustums, parent links and other editor overlays.
class LineGeometry : public QQuick3DGeometry
{
    Q_OBJECT
    QML_NAMED_ELEMENT(LineGeometry)
    // List of vector3d, interpreted as segment pairs.
    Q_PROPERTY(QVariantList points READ points WRITE setPoints NOTIFY pointsChanged)

public:
    explicit LineGeometry(QQuick3DObject *parent = nullptr);

    QVariantList points() const { return m_points; }
    void setPoints(const QVariantList &points);

signals:
    void pointsChanged();

private:
    void rebuild();
    QVariantList m_points;
};

} // namespace spatialae::proto
