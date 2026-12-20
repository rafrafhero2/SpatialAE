#include "DrawingGeometry.h"

#include "SceneViewModel.h"

#include <QtGui/QVector3D>

namespace raf3d::ui {

DrawingGeometry::DrawingGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent)
{
    rebuild();
}

void DrawingGeometry::setSceneModel(SceneViewModel *model)
{
    if (m_model == model)
        return;
    disconnect(m_connection);
    disconnect(m_rigConnection);
    m_model = model;
    if (m_model) {
        m_connection = connect(m_model, &SceneViewModel::drawingChanged, this, &DrawingGeometry::rebuild);
        m_rigConnection =
            connect(m_model->view()->rigs(), &CameraRigs::drawingChanged, this, &DrawingGeometry::rebuild);
    }
    rebuild();
    emit sceneModelChanged();
}

void DrawingGeometry::setPart(Part part)
{
    if (m_part == part)
        return;
    m_part = part;
    rebuild();
    emit partChanged();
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
        }
    }

    clear();
    setPrimitiveType(m_part == Part::ObjectFills ? PrimitiveType::Triangles : PrimitiveType::Lines);
    constexpr int kStride = viewport::VertexList::kFloatsPerVertex * static_cast<int>(sizeof(float));
    setStride(kStride);
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    addAttribute(Attribute::ColorSemantic, 3 * sizeof(float), Attribute::F32Type);
    setVertexData(QByteArray(reinterpret_cast<const char *>(list->data.data()),
                             static_cast<qsizetype>(list->data.size() * sizeof(float))));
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

} // namespace raf3d::ui
