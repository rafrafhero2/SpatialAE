#include "GridInstancing.h"

#include <QtGui/QColor>

#include <algorithm>
#include <cmath>

namespace spatialae::proto {

GridInstancing::GridInstancing(QQuick3DObject *parent)
    : QQuick3DInstancing(parent)
{
}

void GridInstancing::setCount(int count)
{
    if (m_count == count || count < 0)
        return;
    m_count = count;
    markDirty();
    emit countChanged();
}

void GridInstancing::setSpacing(float spacing)
{
    if (qFuzzyCompare(m_spacing, spacing))
        return;
    m_spacing = spacing;
    markDirty();
    emit spacingChanged();
}

QByteArray GridInstancing::getInstanceBuffer(int *instanceCount)
{
    const int side = std::max(1, static_cast<int>(std::ceil(std::sqrt(double(m_count)))));
    QByteArray buffer;
    buffer.resize(qsizetype(m_count) * qsizetype(sizeof(InstanceTableEntry)));
    auto *entries = reinterpret_cast<InstanceTableEntry *>(buffer.data());
    for (int i = 0; i < m_count; ++i) {
        const float x = (float(i % side) - side * 0.5f) * m_spacing;
        const float z = (float(i / side) - side * 0.5f) * m_spacing;
        const QColor color = QColor::fromHsvF(float(std::fmod(i * 0.618034, 1.0)), 0.5f, 0.85f);
        entries[i] = calculateTableEntry(QVector3D(x, 40.0f, z), QVector3D(0.6f, 0.6f, 0.6f),
                                         QVector3D(0.0f, float(i % 90), 0.0f), color);
    }
    if (instanceCount)
        *instanceCount = m_count;
    return buffer;
}

} // namespace spatialae::proto
