#pragma once

#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

namespace spatialae::proto {

// Ground grid on the XZ plane (Qt Quick 3D is Y-up) as a line list.
// `major` selects either the major lines (every `majorEvery` cells) or the
// minor lines, so each set can get its own material. The lines through the
// origin are left out; axes are drawn separately in colour.
class GridGeometry : public QQuick3DGeometry
{
    Q_OBJECT
    QML_NAMED_ELEMENT(EditorGridGeometry)
    Q_PROPERTY(float halfExtent READ halfExtent WRITE setHalfExtent NOTIFY changed)
    Q_PROPERTY(float spacing READ spacing WRITE setSpacing NOTIFY changed)
    Q_PROPERTY(int majorEvery READ majorEvery WRITE setMajorEvery NOTIFY changed)
    Q_PROPERTY(bool major READ major WRITE setMajor NOTIFY changed)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY changed)

public:
    explicit GridGeometry(QQuick3DObject *parent = nullptr);

    float halfExtent() const { return m_halfExtent; }
    void setHalfExtent(float v);
    float spacing() const { return m_spacing; }
    void setSpacing(float v);
    int majorEvery() const { return m_majorEvery; }
    void setMajorEvery(int v);
    bool major() const { return m_major; }
    void setMajor(bool v);
    int lineCount() const { return m_lineCount; }

signals:
    void changed();

private:
    void rebuild();

    float m_halfExtent = 5000.0f;
    float m_spacing = 100.0f;
    int m_majorEvery = 10;
    bool m_major = false;
    int m_lineCount = 0;
};

} // namespace spatialae::proto
