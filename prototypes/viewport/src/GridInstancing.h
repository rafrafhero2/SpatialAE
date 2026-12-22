#pragma once

#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DInstancing>

namespace spatialae::proto {

// Public QQuick3DInstancing API test: `count` instances on a square grid in
// one draw call. Used to compare against one Model node per object.
class GridInstancing : public QQuick3DInstancing
{
    Q_OBJECT
    QML_NAMED_ELEMENT(GridInstancing)
    Q_PROPERTY(int count READ count WRITE setCount NOTIFY countChanged)
    Q_PROPERTY(float spacing READ spacing WRITE setSpacing NOTIFY spacingChanged)

public:
    explicit GridInstancing(QQuick3DObject *parent = nullptr);

    int count() const { return m_count; }
    void setCount(int count);
    float spacing() const { return m_spacing; }
    void setSpacing(float spacing);

signals:
    void countChanged();
    void spacingChanged();

protected:
    QByteArray getInstanceBuffer(int *instanceCount) override;

private:
    int m_count = 0;
    float m_spacing = 150.0f;
};

} // namespace spatialae::proto
