#include "ViewportController.h"

#include "SceneViewModel.h"

#include <QtCore/QHash>

#include <algorithm>
#include <cmath>

namespace raf3d::ui {

using math::Vec3;

ViewportController::ViewportController(SceneViewModel &scene, QObject *parent) : QObject(parent), m_scene(scene)
{
    m_view.resetToComp(scene.scene().settings(), scene.defaultCameraDistance(), m_aspect);
    m_fitZoom = scene.defaultCameraDistance();
}

QVector3D ViewportController::position() const
{
    const Vec3 p = m_view.pose().position;
    return {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
}

QQuaternion ViewportController::rotation() const
{
    const math::Quat q = m_view.rotation();
    return {static_cast<float>(q.w), static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z)};
}

double ViewportController::clipNear() const
{
    // Keeps depth precision usable from close-ups to whole scenes.
    return std::clamp(m_view.distance() * 0.002, 0.5, 50.0);
}

double ViewportController::clipFar() const
{
    return std::max(100000.0, m_view.distance() * 50.0);
}

void ViewportController::setAspect(double aspect)
{
    if (!(aspect > 0.0) || !std::isfinite(aspect) || std::abs(aspect - m_aspect) < 1e-6)
        return;
    m_aspect = aspect;
    // Keep the fitted lens filling the new shape.
    if (m_fitZoom > 0.0)
        m_view.setVerticalFov(viewport::fitVerticalFovDegrees(m_scene.scene().settings(), m_fitZoom, m_aspect));
    emit aspectChanged();
    emit viewChanged();
}

void ViewportController::leaveLookThrough()
{
    if (!m_lookingThrough.isEmpty())
        m_lookingThrough.clear();
}

QVariantList ViewportController::axes() const
{
    QVariantList list;
    for (const viewport::ScreenAxis &a : viewport::aeAxesOnScreen(m_view.rotation())) {
        list.append(QVariantMap{{QStringLiteral("label"), QString(QLatin1Char(a.label))},
                                {QStringLiteral("x"), a.x},
                                {QStringLiteral("y"), a.y},
                                {QStringLiteral("depth"), a.depth}});
    }
    return list;
}

bool ViewportController::showPreset(const QString &name)
{
    using viewport::ViewPreset;
    static const QHash<QString, ViewPreset> presets{
        {QStringLiteral("front"), ViewPreset::Front}, {QStringLiteral("back"), ViewPreset::Back},
        {QStringLiteral("left"), ViewPreset::Left},   {QStringLiteral("right"), ViewPreset::Right},
        {QStringLiteral("top"), ViewPreset::Top},     {QStringLiteral("bottom"), ViewPreset::Bottom},
    };
    const auto it = presets.constFind(name);
    if (it == presets.constEnd())
        return false;
    leaveLookThrough();
    m_view.setRotation(viewport::presetRotation(*it));
    emit viewChanged();
    return true;
}

void ViewportController::orbit(double dx, double dy)
{
    leaveLookThrough();
    m_view.orbit(dx, dy);
    emit viewChanged();
}

void ViewportController::pan(double dx, double dy, double viewportHeight)
{
    leaveLookThrough();
    m_view.pan(dx, dy, viewportHeight);
    emit viewChanged();
}

void ViewportController::dolly(double steps)
{
    leaveLookThrough();
    m_view.dolly(steps);
    emit viewChanged();
}

void ViewportController::resetToComp()
{
    m_lookingThrough.clear();
    m_fitZoom = m_scene.defaultCameraDistance();
    m_view.resetToComp(m_scene.scene().settings(), m_fitZoom, m_aspect);
    emit viewChanged();
}

void ViewportController::frameSelection()
{
    Vec3 min, max;
    if (!m_scene.selectionBounds(&min, &max))
        return;
    leaveLookThrough();
    m_view.frame(min, max, m_aspect);
    emit viewChanged();
}

bool ViewportController::lookThroughCamera()
{
    const scene::ObjectId camera = m_scene.cameraToLookThrough();
    const auto pose = viewport::cameraViewPose(m_scene.scene(), camera, m_aspect);
    if (!pose)
        return false;
    const auto *data = std::get_if<scene::CameraData>(&m_scene.scene().object(camera)->data);
    m_fitZoom = data->zoom;
    m_view.setPose(*pose, data->zoom);
    m_lookingThrough = m_scene.scene().object(camera)->name;
    emit viewChanged();
    return true;
}

void ViewportController::sceneReplaced(bool keepView)
{
    if (keepView && m_initialized)
        return;
    m_initialized = true;
    resetToComp();
}

} // namespace raf3d::ui
