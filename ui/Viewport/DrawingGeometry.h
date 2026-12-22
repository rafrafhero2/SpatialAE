#pragma once

#include "SceneViewModel.h"

#include <QtCore/QPointer>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

namespace spatialae::ui {

class SceneViewModel;

// Uploads one part of the viewport drawing (viewport::SceneDrawing, built in
// C++ from SceneData) to Qt Quick 3D. World-space vertices with per-vertex
// colors; the Model using it keeps an identity transform.
class DrawingGeometry : public QQuick3DGeometry
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(SceneViewModel *sceneModel READ sceneModel WRITE setSceneModel NOTIFY sceneModelChanged)
    Q_PROPERTY(Part part READ part WRITE setPart NOTIFY partChanged)
    Q_PROPERTY(bool empty READ empty NOTIFY emptyChanged)

public:
    enum class Part {
        ObjectLines,
        ObjectFills,
        CompFrame,
        Grid,
        Links, // parent links and the selected camera's view
        CameraRigs, // SpatialAe camera rigs (not the one looked through)
        FocusLines, // FocusTools: the focus plane and sharp range
        FocusFill,
    };
    Q_ENUM(Part)

    explicit DrawingGeometry(QQuick3DObject *parent = nullptr);

    [[nodiscard]] SceneViewModel *sceneModel() const { return m_model; }
    void setSceneModel(SceneViewModel *model);
    [[nodiscard]] Part part() const { return m_part; }
    void setPart(Part part);
    [[nodiscard]] bool empty() const { return m_empty; }

signals:
    void sceneModelChanged();
    void partChanged();
    void emptyChanged();

private:
    void reconnect();
    void rebuild();

    QPointer<SceneViewModel> m_model;
    QMetaObject::Connection m_connection;
    Part m_part = Part::ObjectLines;
    bool m_empty = true;
    QByteArray m_lastBytes;
    bool m_initialized = false;
};

} // namespace spatialae::ui
