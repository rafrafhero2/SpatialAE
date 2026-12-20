#pragma once

#include "Navigation/OrbitView.h"

#include <QtCore/QObject>
#include <QtCore/QVariantList>
#include <QtGui/QQuaternion>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

namespace raf3d::ui {

class SceneViewModel;

// The viewport's navigation camera for QML (viewport::OrbitView inside).
// Moving it never changes the scene or After Effects.
class ViewportController final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("ViewportController is provided by SceneViewModel.")

    Q_PROPERTY(QVector3D position READ position NOTIFY viewChanged)
    Q_PROPERTY(QQuaternion rotation READ rotation NOTIFY viewChanged)
    Q_PROPERTY(double fieldOfView READ fieldOfView NOTIFY viewChanged) // vertical, degrees
    Q_PROPERTY(double clipNear READ clipNear NOTIFY viewChanged)
    Q_PROPERTY(double clipFar READ clipFar NOTIFY viewChanged)
    // Width / height of the viewport in pixels; set by QML on resize.
    Q_PROPERTY(double aspect READ aspect WRITE setAspect NOTIFY aspectChanged)
    // Name of the camera being looked through, empty for the free view.
    Q_PROPERTY(QString lookingThrough READ lookingThrough NOTIFY viewChanged)
    // After Effects' X, Y and Z as the view shows them, for the axis
    // indicator: [{label, x, y, depth}] (x right, y down, depth > 0 towards
    // the viewer; viewport::aeAxesOnScreen).
    Q_PROPERTY(QVariantList axes READ axes NOTIFY viewChanged)

public:
    explicit ViewportController(SceneViewModel &scene, QObject *parent = nullptr);

    [[nodiscard]] QVector3D position() const;
    [[nodiscard]] QQuaternion rotation() const;
    [[nodiscard]] double fieldOfView() const { return m_view.pose().verticalFovDegrees; }
    [[nodiscard]] double clipNear() const;
    [[nodiscard]] double clipFar() const;
    [[nodiscard]] double aspect() const { return m_aspect; }
    void setAspect(double aspect);
    [[nodiscard]] QString lookingThrough() const { return m_lookingThrough; }
    [[nodiscard]] QVariantList axes() const;

    // Mouse deltas in pixels.
    Q_INVOKABLE void orbit(double dx, double dy);
    Q_INVOKABLE void pan(double dx, double dy, double viewportHeight);
    Q_INVOKABLE void dolly(double steps);
    // AE's default comp view (Home).
    Q_INVOKABLE void resetToComp();
    // Turns the view around its pivot to one of AE's fixed views: "front",
    // "back", "left", "right", "top" or "bottom" (viewport::ViewPreset).
    // False for another name.
    Q_INVOKABLE bool showPreset(const QString &name);
    // Frames the selection, or everything when nothing is selected (F).
    Q_INVOKABLE void frameSelection();
    // Looks through the camera AE renders with at the read time (or the
    // selected camera when one is selected). False when there is none.
    Q_INVOKABLE bool lookThroughCamera();

    // Called by SceneViewModel after a new scene arrived.
    void sceneReplaced(bool keepView);

signals:
    void viewChanged();
    void aspectChanged();

private:
    void leaveLookThrough();

    SceneViewModel &m_scene;
    viewport::OrbitView m_view;
    double m_aspect = 16.0 / 9.0;
    double m_fitZoom = 0.0; // the lens being fitted to the viewport (comp or camera zoom)
    QString m_lookingThrough;
    bool m_initialized = false;
};

} // namespace raf3d::ui
