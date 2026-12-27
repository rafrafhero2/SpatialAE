#include "SolidGeometry.h"

#include "ViewModels/ImageSolids.h"

#include <QtGui/QVector3D>

#include <algorithm>
#include <limits>

namespace spatialae::ui {

SolidGeometry::SolidGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void SolidGeometry::setSceneModel(SceneViewModel *model)
{
    if (m_model == model)
        return;
    m_model = model;
    disconnect(m_connection);
    if (m_model)
        m_connection = connect(m_model->solids(), &ImageSolids::solidChanged, this, [this](qint64 objectId) {
            if (objectId == m_objectId)
                rebuild();
        });
    m_revision = 0;
    rebuild();
    emit sceneModelChanged();
}

void SolidGeometry::setObjectId(qint64 id)
{
    if (m_objectId == id)
        return;
    m_objectId = id;
    rebuild(); // the same solid under a new number keeps its revision
    emit objectIdChanged();
}

void SolidGeometry::setPart(Part part)
{
    if (m_part == part)
        return;
    m_part = part;
    m_revision = 0;
    rebuild();
    emit partChanged();
}

void SolidGeometry::rebuild()
{
    const ImageSolids::Shown shown = m_model && m_objectId > 0 ? m_model->solids()->shown(m_objectId) : ImageSolids::Shown{};
    if (shown.revision == m_revision && m_revision != 0)
        return;
    m_revision = shown.revision;
    const assets::SolidMesh none;
    const assets::SolidMesh &mesh = !shown.solid            ? none
                                    : m_part == Part::Fill  ? shown.solid->fill
                                    : m_part == Part::Lines ? shown.solid->lines
                                                            : shown.solid->stroke;
    const math::Vec3 c = m_part == Part::Fill ? shown.fillColor : m_part == Part::Lines ? shown.lineColor : math::Vec3{};
    m_color = QColor::fromRgbF(float(std::clamp(c.x, 0.0, 1.0)), float(std::clamp(c.y, 0.0, 1.0)),
                               float(std::clamp(c.z, 0.0, 1.0)));
    m_empty = mesh.isEmpty();
    clear();
    if (!m_empty) {
        // After Effects' layer axes to SpatialAe's: half a turn around X.
        const float front = float(shown.centred ? 0.5 * shown.depth : 0.0);
        QByteArray vertices(static_cast<qsizetype>(mesh.vertices.size() * sizeof(assets::SolidVertex)), Qt::Uninitialized);
        auto *to = reinterpret_cast<assets::SolidVertex *>(vertices.data());
        constexpr float kFar = std::numeric_limits<float>::max();
        QVector3D lo(kFar, kFar, kFar), hi(-kFar, -kFar, -kFar);
        for (const assets::SolidVertex &v : mesh.vertices) {
            *to = {v.x, -v.y, front - v.z, v.nx, -v.ny, -v.nz};
            lo = {std::min(lo.x(), to->x), std::min(lo.y(), to->y), std::min(lo.z(), to->z)};
            hi = {std::max(hi.x(), to->x), std::max(hi.y(), to->y), std::max(hi.z(), to->z)};
            ++to;
        }
        setPrimitiveType(PrimitiveType::Triangles);
        setStride(sizeof(assets::SolidVertex));
        addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
        addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
        addAttribute(Attribute::IndexSemantic, 0, Attribute::U32Type);
        setVertexData(vertices);
        setIndexData(QByteArray(reinterpret_cast<const char *>(mesh.indices.data()),
                                static_cast<qsizetype>(mesh.indices.size() * sizeof(uint32_t))));
        setBounds(lo, hi);
    }
    update();
    emit solidChanged();
}

} // namespace spatialae::ui
