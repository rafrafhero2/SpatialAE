#include "DrawingGeometry.h"

#include "SceneViewModel.h"

#include <QtGui/QVector3D>

namespace spatialae::ui {

DrawingGeometry::DrawingGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent)
{
    rebuild();
}

void DrawingGeometry::setSceneModel(SceneViewModel *model)
{
    if (m_model == model)
        return;
    m_model = model;
    m_initialized = false;
    reconnect();
    rebuild();
    emit sceneModelChanged();
}

void DrawingGeometry::setPart(Part part)
{
    if (m_part == part)
        return;
    m_part = part;
    m_initialized = false;
    reconnect();
    rebuild();
    emit partChanged();
}

void DrawingGeometry::reconnect()
{
    disconnect(m_connection);
    if (!m_model)
        return;
    // Subscribe each geometry buffer only to the signal that actually changes it,
    // avoiding redundant GPU uploads during timeline scrubbing or camera edits.
    switch (m_part) {
    case Part::CameraRigs:
        m_connection = connect(m_model->view()->rigs(), &CameraRigs::drawingChanged, this, &DrawingGeometry::rebuild);
        break;
    case Part::FocusLines:
    case Part::FocusFill:
        m_connection = connect(m_model->focus(), &FocusTools::drawingChanged, this, &DrawingGeometry::rebuild);
        break;
    case Part::CompFrame:
    case Part::Grid:
        m_connection = connect(m_model, &SceneViewModel::sceneChanged, this, &DrawingGeometry::rebuild);
        break;
    case Part::ObjectLines:
    case Part::ObjectFills:
    case Part::Links:
        m_connection = connect(m_model, &SceneViewModel::drawingChanged, this, &DrawingGeometry::rebuild);
        break;
    }
}

void DrawingGeometry::rebuild()
{
    static const viewport::VertexList kNone;
    const viewport::VertexList *list = &kNone;
    if (m_model) {
        switch (m_part) {
        case Part::ObjectLines: list = &m_model->drawing().lines; break;
        case Part::ObjectFills: list = &m_model->drawing().fills; break;
        case Part::CompFrame: list = &m_model->compFrame(); break;
        case Part::Grid: list = &m_model->grid(); break;
        case Part::Links: list = &m_model->drawing().links; break;
        case Part::CameraRigs: list = &m_model->view()->rigs()->drawing(); break;
        case Part::FocusLines: list = &m_model->focus()->lines(); break;
        case Part::FocusFill: list = &m_model->focus()->fills(); break;
        }
    }

    const QByteArray bytes(reinterpret_cast<const char *>(list->data.data()),
                           static_cast<qsizetype>(list->data.size() * sizeof(float)));
    if (m_initialized && bytes == m_lastBytes)
        return;
    m_lastBytes = bytes;
    m_initialized = true;

    clear();
    setPrimitiveType(m_part == Part::ObjectFills || m_part == Part::FocusFill ? PrimitiveType::Triangles : PrimitiveType::Lines);
    constexpr int kStride = viewport::VertexList::kFloatsPerVertex * static_cast<int>(sizeof(float));
    setStride(kStride);
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    addAttribute(Attribute::ColorSemantic, 3 * sizeof(float), Attribute::F32Type);
    setVertexData(bytes);
    math::Vec3 lo, hi;
    if (list->bounds(&lo, &hi))
        setBounds(QVector3D(float(lo.x), float(lo.y), float(lo.z)), QVector3D(float(hi.x), float(hi.y), float(hi.z)));
    update();
    const bool empty = list->isEmpty();
    if (empty != m_empty) {
        m_empty = empty;
        emit emptyChanged();
    }
}

} // namespace spatialae::ui
