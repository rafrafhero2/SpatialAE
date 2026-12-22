#include "GridGeometry.h"

#include <QtGui/QVector3D>

#include <cmath>
#include <vector>

namespace spatialae::proto {

GridGeometry::GridGeometry(QQuick3DObject *parent)
    : QQuick3DGeometry(parent)
{
    rebuild();
}

void GridGeometry::setHalfExtent(float v)
{
    if (qFuzzyCompare(m_halfExtent, v) || v <= 0.0f)
        return;
    m_halfExtent = v;
    rebuild();
}

void GridGeometry::setSpacing(float v)
{
    if (qFuzzyCompare(m_spacing, v) || v <= 0.0f)
        return;
    m_spacing = v;
    rebuild();
}

void GridGeometry::setMajorEvery(int v)
{
    if (m_majorEvery == v || v < 1)
        return;
    m_majorEvery = v;
    rebuild();
}

void GridGeometry::setMajor(bool v)
{
    if (m_major == v)
        return;
    m_major = v;
    rebuild();
}

void GridGeometry::rebuild()
{
    const int cells = static_cast<int>(std::floor(m_halfExtent / m_spacing));
    std::vector<float> v;
    v.reserve(static_cast<size_t>(cells) * 2 * 2 * 2 * 3 + 12);

    auto addLine = [&v](float x0, float z0, float x1, float z1) {
        v.insert(v.end(), {x0, 0.0f, z0, x1, 0.0f, z1});
    };

    m_lineCount = 0;
    const float e = static_cast<float>(cells) * m_spacing;
    for (int i = -cells; i <= cells; ++i) {
        if (i == 0)
            continue; // origin lines are the coloured axes
        const bool isMajor = (i % m_majorEvery) == 0;
        if (isMajor != m_major)
            continue;
        const float p = static_cast<float>(i) * m_spacing;
        addLine(p, -e, p, e); // parallel to Z
        addLine(-e, p, e, p); // parallel to X
        m_lineCount += 2;
    }

    clear();
    setPrimitiveType(PrimitiveType::Lines);
    setStride(3 * sizeof(float));
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    setVertexData(QByteArray(reinterpret_cast<const char *>(v.data()),
                             static_cast<qsizetype>(v.size() * sizeof(float))));
    setBounds(QVector3D(-e, 0, -e), QVector3D(e, 0, e));
    update();
    emit changed();
}

} // namespace spatialae::proto
