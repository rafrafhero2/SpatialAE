#include "SceneLights.h"

#include <QtGui/QQuaternion>

namespace spatialae::ui {

namespace {

QColor color(const math::Vec3 &c)
{
    return QColor::fromRgbF(float(c.x), float(c.y), float(c.z));
}

QQuaternion rotation(const math::Quat &q)
{
    return {float(q.w), float(q.x), float(q.y), float(q.z)};
}

QVariantMap values(const scene::RenderLight &l)
{
    return {{QStringLiteral("position"), QVector3D(float(l.position.x), float(l.position.y), float(l.position.z))},
            {QStringLiteral("rotation"), rotation(l.rotation)},
            {QStringLiteral("color"), color(l.color)},
            {QStringLiteral("brightness"), l.brightness},
            {QStringLiteral("coneAngle"), l.coneAngle},
            {QStringLiteral("innerConeAngle"), l.innerConeAngle},
            {QStringLiteral("constantFade"), l.constantFade},
            {QStringLiteral("linearFade"), l.linearFade},
            {QStringLiteral("quadraticFade"), l.quadraticFade},
            {QStringLiteral("castsShadow"), l.castsShadow},
            {QStringLiteral("shadowFactor"), l.shadowFactor}};
}

} // namespace

SceneLights::SceneLights(QObject *parent) : QObject(parent) {}

void SceneLights::setSceneModel(SceneViewModel *model)
{
    if (m_model == model)
        return;
    m_model = model;
    reconnect();
    emit sceneModelChanged();
}

void SceneLights::setActive(bool on)
{
    if (m_active == on)
        return;
    m_active = on;
    reconnect();
    emit activeChanged();
}

void SceneLights::reconnect()
{
    disconnect(m_connection);
    if (m_model && m_active)
        m_connection = connect(m_model, &SceneViewModel::drawingChanged, this, &SceneLights::update);
    update();
}

void SceneLights::update()
{
    scene::SceneLighting next;
    if (m_model && m_active && m_model->hasScene())
        next = scene::sceneLighting(m_model->scene(), m_model->objectsOutsideTheirSpan());
    if (next == m_lighting)
        return;
    const int counts[3] = {directionalCount(), pointCount(), spotCount()};
    const bool environment = next.environment != m_lighting.environment;
    m_lighting = next;
    m_directional.clear();
    m_point.clear();
    m_spot.clear();
    for (const scene::RenderLight &l : std::as_const(m_lighting.lights)) {
        switch (l.kind) {
        case scene::RenderLight::Kind::Directional: m_directional << values(l); break;
        case scene::RenderLight::Kind::Point: m_point << values(l); break;
        case scene::RenderLight::Kind::Spot: m_spot << values(l); break;
        }
    }
    emit changed();
    if (counts[0] != directionalCount() || counts[1] != pointCount() || counts[2] != spotCount())
        emit countsChanged();
    if (environment)
        emit environmentChanged();
}

QColor SceneLights::ambient() const
{
    return color(m_lighting.ambient);
}

QUrl SceneLights::environmentImage() const
{
    return m_lighting.environment && !m_lighting.environment->imagePath.isEmpty()
               ? QUrl::fromLocalFile(m_lighting.environment->imagePath)
               : QUrl();
}

QColor SceneLights::environmentColor() const
{
    return m_lighting.environment ? color(m_lighting.environment->color) : QColor(Qt::white);
}

double SceneLights::environmentExposure() const
{
    return m_lighting.environment ? m_lighting.environment->exposure : 1.0;
}

QVector3D SceneLights::environmentRotation() const
{
    return m_lighting.environment ? rotation(m_lighting.environment->rotation).toEulerAngles() : QVector3D();
}

} // namespace spatialae::ui
