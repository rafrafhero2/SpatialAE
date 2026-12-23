#pragma once

#include "SceneViewModel.h"
#include "Scene/SceneLighting.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>
#include <QtGui/QColor>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

// The comp's After Effects lights (scene::sceneLighting) for the textured
// view's light nodes. Follows the scene while `active`; otherwise (Cards
// mode, studio light) it computes nothing and lists no light. Notifies only
// when a value changes, so scrubbing a comp with still lights costs nothing
// in the renderer, and light nodes are only made when their number changes.
class SceneLights : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(SceneViewModel *sceneModel READ sceneModel WRITE setSceneModel NOTIFY sceneModelChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    // Lights that are on at the playhead, of every kind.
    Q_PROPERTY(int count READ count NOTIFY changed)
    // More than the renderer can shade with (scene::kMaxRenderLights).
    Q_PROPERTY(int leftOut READ leftOut NOTIFY changed)
    // [{position, rotation, color, brightness, coneAngle, innerConeAngle,
    // constantFade, linearFade, quadraticFade, castsShadow, shadowFactor}]
    Q_PROPERTY(QVariantList directional READ directional NOTIFY changed)
    Q_PROPERTY(QVariantList point READ point NOTIFY changed)
    Q_PROPERTY(QVariantList spot READ spot NOTIFY changed)
    Q_PROPERTY(int directionalCount READ directionalCount NOTIFY countsChanged)
    Q_PROPERTY(int pointCount READ pointCount NOTIFY countsChanged)
    Q_PROPERTY(int spotCount READ spotCount NOTIFY countsChanged)
    Q_PROPERTY(QColor ambient READ ambient NOTIFY changed)
    // The environment light: its image (empty: a plain grey sky is used),
    // tint, exposure and rotation in degrees.
    Q_PROPERTY(bool hasEnvironment READ hasEnvironment NOTIFY environmentChanged)
    Q_PROPERTY(QUrl environmentImage READ environmentImage NOTIFY environmentChanged)
    Q_PROPERTY(QColor environmentColor READ environmentColor NOTIFY environmentChanged)
    Q_PROPERTY(double environmentExposure READ environmentExposure NOTIFY environmentChanged)
    Q_PROPERTY(QVector3D environmentRotation READ environmentRotation NOTIFY environmentChanged)

public:
    explicit SceneLights(QObject *parent = nullptr);

    [[nodiscard]] SceneViewModel *sceneModel() const { return m_model; }
    void setSceneModel(SceneViewModel *model);
    [[nodiscard]] bool active() const { return m_active; }
    void setActive(bool on);
    [[nodiscard]] int count() const { return m_lighting.aeLights; }
    [[nodiscard]] int leftOut() const { return m_lighting.leftOut; }
    [[nodiscard]] QVariantList directional() const { return m_directional; }
    [[nodiscard]] QVariantList point() const { return m_point; }
    [[nodiscard]] QVariantList spot() const { return m_spot; }
    [[nodiscard]] int directionalCount() const { return static_cast<int>(m_directional.size()); }
    [[nodiscard]] int pointCount() const { return static_cast<int>(m_point.size()); }
    [[nodiscard]] int spotCount() const { return static_cast<int>(m_spot.size()); }
    [[nodiscard]] QColor ambient() const;
    [[nodiscard]] bool hasEnvironment() const { return m_lighting.environment.has_value(); }
    [[nodiscard]] QUrl environmentImage() const;
    [[nodiscard]] QColor environmentColor() const;
    [[nodiscard]] double environmentExposure() const;
    [[nodiscard]] QVector3D environmentRotation() const;

signals:
    void sceneModelChanged();
    void activeChanged();
    void changed();
    void countsChanged();
    void environmentChanged();

private:
    void reconnect();
    void update();

    QPointer<SceneViewModel> m_model;
    QMetaObject::Connection m_connection;
    bool m_active = false;
    scene::SceneLighting m_lighting;
    QVariantList m_directional;
    QVariantList m_point;
    QVariantList m_spot;
};

} // namespace spatialae::ui
