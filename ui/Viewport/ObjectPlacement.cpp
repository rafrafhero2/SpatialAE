#include "ObjectPlacement.h"

#include "Scene/SceneDrawing.h"
#include "ViewModels/ImageSolids.h"

namespace spatialae::ui {

ObjectPlacement::ObjectPlacement(QObject *parent) : QObject(parent) {}

void ObjectPlacement::setSceneModel(SceneViewModel *model)
{
    if (m_model == model)
        return;
    m_model = model;
    disconnect(m_connection);
    if (m_model)
        m_connection = connect(m_model, &SceneViewModel::drawingChanged, this, &ObjectPlacement::update);
    update();
    emit sceneModelChanged();
}

void ObjectPlacement::setObjectId(qint64 id)
{
    if (m_objectId == id)
        return;
    m_objectId = id;
    update();
    emit objectIdChanged();
}

void ObjectPlacement::update()
{
    const scene::SceneObject *o =
        m_model && m_objectId > 0 ? m_model->scene().object(scene::ObjectId{static_cast<quint64>(m_objectId)}) : nullptr;
    viewport::ModelPlacement p = o ? viewport::modelPlacement(m_model->scene(), *o) : viewport::ModelPlacement{};
    if (p.ok) // an image made 3D may spin with time
        if (const auto spun = m_model->solids()->spunWorld(o->id))
            p = viewport::placementOf(*spun);
    const QVector3D position(float(p.position.x), float(p.position.y), float(p.position.z));
    const QQuaternion rotation(float(p.rotation.w), float(p.rotation.x), float(p.rotation.y), float(p.rotation.z));
    const QVector3D scale(float(p.scale.x), float(p.scale.y), float(p.scale.z));
    if (p.ok == m_valid && p.exact == m_exact && position == m_position && rotation == m_rotation && scale == m_scale)
        return;
    m_valid = p.ok;
    m_exact = p.exact;
    m_position = position;
    m_rotation = rotation;
    m_scale = scale;
    emit placementChanged();
}

} // namespace spatialae::ui
