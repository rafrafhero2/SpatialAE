#include "LineGeometry.h"

#include <algorithm>
#include <limits>

namespace spatialae::proto {

LineGeometry::LineGeometry(QQuick3DObject *parent)
    : QQuick3DGeometry(parent)
{
    rebuild();
}

void LineGeometry::setPoints(const QVariantList &points)
{
    m_points = points;
    rebuild();
    emit pointsChanged();
}

void LineGeometry::rebuild()
{
    clear();
    setPrimitiveType(PrimitiveType::Lines);
    setStride(3 * sizeof(float));
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);

    const qsizetype pointCount = m_points.size() - (m_points.size() % 2);
    QByteArray data(pointCount * 3 * static_cast<qsizetype>(sizeof(float)), Qt::Uninitialized);
    auto *out = reinterpret_cast<float *>(data.data());

    constexpr float inf = std::numeric_limits<float>::max();
    QVector3D minP(inf, inf, inf);
    QVector3D maxP(-inf, -inf, -inf);
    for (qsizetype i = 0; i < pointCount; ++i) {
        const QVector3D p = m_points.at(i).value<QVector3D>();
        *out++ = p.x();
        *out++ = p.y();
        *out++ = p.z();
        minP = QVector3D(std::min(minP.x(), p.x()), std::min(minP.y(), p.y()),
                         std::min(minP.z(), p.z()));
        maxP = QVector3D(std::max(maxP.x(), p.x()), std::max(maxP.y(), p.y()),
                         std::max(maxP.z(), p.z()));
    }
    setVertexData(data);
    if (pointCount > 0)
        setBounds(minP, maxP);
    update();
}

} // namespace spatialae::proto
