#pragma once

#include "SceneViewModel.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtGui/QQuaternion>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

// Where a model object is in the world (viewport::modelPlacement, from
// SceneData), as node properties. Updates when the scene's drawing changes
// and only notifies when the values change.
class ObjectPlacement : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(SceneViewModel *sceneModel READ sceneModel WRITE setSceneModel NOTIFY sceneModelChanged)
    Q_PROPERTY(qint64 objectId READ objectId WRITE setObjectId NOTIFY objectIdChanged)
    Q_PROPERTY(QVector3D position READ position NOTIFY placementChanged)
    Q_PROPERTY(QQuaternion rotation READ rotation NOTIFY placementChanged)
    Q_PROPERTY(QVector3D scale READ scale NOTIFY placementChanged)
    Q_PROPERTY(bool valid READ valid NOTIFY placementChanged)
    // False when the world matrix has shear (shown at the closest placement).
    Q_PROPERTY(bool exact READ exact NOTIFY placementChanged)

public:
    explicit ObjectPlacement(QObject *parent = nullptr);

    [[nodiscard]] SceneViewModel *sceneModel() const { return m_model; }
    void setSceneModel(SceneViewModel *model);
    [[nodiscard]] qint64 objectId() const { return m_objectId; }
    void setObjectId(qint64 id);
    [[nodiscard]] QVector3D position() const { return m_position; }
    [[nodiscard]] QQuaternion rotation() const { return m_rotation; }
    [[nodiscard]] QVector3D scale() const { return m_scale; }
    [[nodiscard]] bool valid() const { return m_valid; }
    [[nodiscard]] bool exact() const { return m_exact; }

signals:
    void sceneModelChanged();
    void objectIdChanged();
    void placementChanged();

private:
    void update();

    QPointer<SceneViewModel> m_model;
    QMetaObject::Connection m_connection;
    qint64 m_objectId = 0;
    QVector3D m_position;
    QQuaternion m_rotation;
    QVector3D m_scale{1, 1, 1};
    bool m_valid = false;
    bool m_exact = true;
};

} // namespace spatialae::ui
