#include "TexturedQuadGeometry.h"

#include "Scene/SceneDrawing.h"

#include <QtGui/QVector3D>

#include <algorithm>
#include <cmath>

namespace spatialae::ui {

TexturedQuadGeometry::TexturedQuadGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {}

void TexturedQuadGeometry::setSceneModel(SceneViewModel *model)
{
    if (m_model == model)
        return;
    m_model = model;
    reconnect();
    rebuild();
    emit sceneModelChanged();
}

void TexturedQuadGeometry::setObjectId(qint64 id)
{
    if (m_objectId == id)
        return;
    m_objectId = id;
    m_uploaded = false;
    rebuild();
    emit objectIdChanged();
}

void TexturedQuadGeometry::reconnect()
{
    disconnect(m_connection);
    if (m_model)
        m_connection = connect(m_model, &SceneViewModel::drawingChanged, this, &TexturedQuadGeometry::rebuild);
}

void TexturedQuadGeometry::rebuild()
{
    const scene::SceneObject *o =
        m_model && m_objectId > 0 ? m_model->scene().object(scene::ObjectId{static_cast<quint64>(m_objectId)}) : nullptr;
    const bool flat = o && !o->is3D;
    const auto quad = o && !(flat && m_model->isOutsideItsSpan(o->id)) ? viewport::textureQuad(m_model->scene(), *o)
                                                                      : std::nullopt;

    const double opacity = o ? std::clamp(m_model->layerOpacity(m_objectId), 0.0, 1.0) : 1.0;
    if (opacity != m_opacity) {
        m_opacity = opacity;
        emit layerOpacityChanged();
    }
    if (quad.has_value() != m_valid) {
        m_valid = quad.has_value();
        emit validChanged();
    }
    if (!quad)
        return;

    std::array<float, 12> corners{};
    for (size_t i = 0; i < 4; ++i) {
        corners[i * 3] = static_cast<float>((*quad)[i].x);
        corners[i * 3 + 1] = static_cast<float>((*quad)[i].y);
        corners[i * 3 + 2] = static_cast<float>((*quad)[i].z);
    }
    if (m_uploaded && corners == m_corners && flat == m_flat)
        return;
    m_corners = corners;
    m_flat = flat;
    m_uploaded = true;

    // Corners: layer left-top, right-top, right-bottom, left-bottom.
    // QQuick3DTextureData is sampled as it is stored: v = 0 is its first
    // (top) row, unlike Texture.source, which Qt Quick 3D flips.
    static constexpr float kUv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const QVector3D p[4] = {{corners[0], corners[1], corners[2]},
                            {corners[3], corners[4], corners[5]},
                            {corners[6], corners[7], corners[8]},
                            {corners[9], corners[10], corners[11]}};
    QVector3D n = QVector3D::crossProduct(p[1] - p[0], p[3] - p[0]);
    n = n.lengthSquared() > 0 ? n.normalized() : QVector3D(0, 0, 1);

    QByteArray vertices(4 * 8 * static_cast<int>(sizeof(float)), Qt::Uninitialized);
    auto *v = reinterpret_cast<float *>(vertices.data());
    QVector3D lo = p[0], hi = p[0];
    for (int i = 0; i < 4; ++i) {
        *v++ = p[i].x();
        *v++ = p[i].y();
        *v++ = p[i].z();
        *v++ = kUv[i][0];
        *v++ = kUv[i][1];
        *v++ = n.x();
        *v++ = n.y();
        *v++ = n.z();
        lo = QVector3D(std::min(lo.x(), p[i].x()), std::min(lo.y(), p[i].y()), std::min(lo.z(), p[i].z()));
        hi = QVector3D(std::max(hi.x(), p[i].x()), std::max(hi.y(), p[i].y()), std::max(hi.z(), p[i].z()));
    }
    static const quint16 kIndices[6] = {0, 1, 2, 0, 2, 3};

    clear();
    setPrimitiveType(PrimitiveType::Triangles);
    setStride(8 * sizeof(float));
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    addAttribute(Attribute::TexCoord0Semantic, 3 * sizeof(float), Attribute::F32Type);
    addAttribute(Attribute::NormalSemantic, 5 * sizeof(float), Attribute::F32Type);
    addAttribute(Attribute::IndexSemantic, 0, Attribute::U16Type);
    setVertexData(vertices);
    setIndexData(QByteArray(reinterpret_cast<const char *>(kIndices), sizeof(kIndices)));
    if (flat) {
        hi = QVector3D(std::max(std::abs(lo.x()), std::abs(hi.x())), std::max(std::abs(lo.y()), std::abs(hi.y())),
                       std::max(std::abs(lo.z()), std::abs(hi.z())));
        lo = -hi;
    }
    setBounds(lo, hi);
    update();
}

} // namespace spatialae::ui
