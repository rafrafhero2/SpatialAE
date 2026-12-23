#pragma once

#include "SceneViewModel.h"

#include <QtCore/QPointer>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

#include <array>

namespace spatialae::ui {

// One layer's snapshot plane for the textured view: the world-space corners
// of its texture rectangle (viewport::textureQuad, from SceneData) with
// texture coordinates, so the plane follows the layer's exact world matrix
// (shear included) without a node transform. Rebuilt only when the corners
// or the layer's opacity change, never per frame. A 2D layer's plane is only
// valid between its in and out points, so that the one shown is the one After
// Effects shows, and all 2D planes sort from the same point: their depth bias
// alone orders them.
class TexturedQuadGeometry : public QQuick3DGeometry
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(SceneViewModel *sceneModel READ sceneModel WRITE setSceneModel NOTIFY sceneModelChanged)
    Q_PROPERTY(qint64 objectId READ objectId WRITE setObjectId NOTIFY objectIdChanged)
    // The layer's opacity at the playhead (0-1), for the material.
    Q_PROPERTY(double layerOpacity READ layerOpacity NOTIFY layerOpacityChanged)
    Q_PROPERTY(bool valid READ valid NOTIFY validChanged)

public:
    explicit TexturedQuadGeometry(QQuick3DObject *parent = nullptr);

    [[nodiscard]] SceneViewModel *sceneModel() const { return m_model; }
    void setSceneModel(SceneViewModel *model);
    [[nodiscard]] qint64 objectId() const { return m_objectId; }
    void setObjectId(qint64 id);
    [[nodiscard]] double layerOpacity() const { return m_opacity; }
    [[nodiscard]] bool valid() const { return m_valid; }

signals:
    void sceneModelChanged();
    void objectIdChanged();
    void layerOpacityChanged();
    void validChanged();

private:
    void reconnect();
    void rebuild();

    QPointer<SceneViewModel> m_model;
    QMetaObject::Connection m_connection;
    qint64 m_objectId = 0;
    double m_opacity = 1.0;
    bool m_valid = false;
    std::array<float, 12> m_corners{};
    bool m_uploaded = false;
    bool m_flat = false;
};

} // namespace spatialae::ui
