#pragma once

#include <QtCore/QString>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DTextureData>

namespace spatialae::ui {

// A cached layer snapshot as texture data. The PNG is decoded on a worker
// thread (never the UI or render thread) and kept in a small shared memory
// cache, so switching modes or rebuilding the scene does not decode it
// again. Until it is ready the texture is empty (the plane is not shown).
class CachedTexture : public QQuick3DTextureData
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString file READ file WRITE setFile NOTIFY fileChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)

public:
    explicit CachedTexture(QQuick3DObject *parent = nullptr);

    [[nodiscard]] QString file() const { return m_file; }
    void setFile(const QString &file);
    [[nodiscard]] bool ready() const { return m_ready; }

    // Drops every decoded image (Clear Texture Cache).
    static void clearMemoryCache();

signals:
    void fileChanged();
    void readyChanged();

private:
    void apply(const QString &file, const QImage &image);

    QString m_file;
    bool m_ready = false;
    quint64 m_generation = 0;
};

} // namespace spatialae::ui
