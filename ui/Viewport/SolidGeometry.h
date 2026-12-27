#pragma once

#include "SceneViewModel.h"

#include <QtCore/QPointer>
#include <QtGui/QColor>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

namespace spatialae::ui {

// One part of an image made 3D (ImageSolids) in its object's local space:
// the fill, the dark lines, or the extra stroke. Made again only when the
// solid changes (its sliders), never when it moves or turns.
class SolidGeometry : public QQuick3DGeometry
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(SceneViewModel *sceneModel READ sceneModel WRITE setSceneModel NOTIFY sceneModelChanged)
    Q_PROPERTY(qint64 objectId READ objectId WRITE setObjectId NOTIFY objectIdChanged)
    Q_PROPERTY(Part part READ part WRITE setPart NOTIFY partChanged)
    Q_PROPERTY(QColor color READ color NOTIFY solidChanged)
    Q_PROPERTY(bool empty READ empty NOTIFY solidChanged)

public:
    enum class Part { Fill, Lines, Stroke };
    Q_ENUM(Part)

    explicit SolidGeometry(QQuick3DObject *parent = nullptr);

    [[nodiscard]] SceneViewModel *sceneModel() const { return m_model; }
    void setSceneModel(SceneViewModel *model);
    [[nodiscard]] qint64 objectId() const { return m_objectId; }
    void setObjectId(qint64 id);
    [[nodiscard]] Part part() const { return m_part; }
    void setPart(Part part);
    [[nodiscard]] QColor color() const { return m_color; }
    [[nodiscard]] bool empty() const { return m_empty; }

signals:
    void sceneModelChanged();
    void objectIdChanged();
    void partChanged();
    void solidChanged();

private:
    void rebuild();

    QPointer<SceneViewModel> m_model;
    QMetaObject::Connection m_connection;
    qint64 m_objectId = 0;
    Part m_part = Part::Fill;
    QColor m_color{Qt::black};
    bool m_empty = true;
    quint64 m_revision = 0;
};

} // namespace spatialae::ui
