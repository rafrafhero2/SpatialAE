#include "CachedTexture.h"

#include <QtCore/QCache>
#include <QtCore/QCoreApplication>
#include <QtCore/QFileInfo>
#include <QtCore/QLoggingCategory>
#include <QtCore/QMutex>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtGui/QImage>
#include <QtGui/QImageReader>

namespace spatialae::ui {

Q_LOGGING_CATEGORY(lcTextures, "spatialae.textures")

namespace {

// Decoded images, keyed by file + modification time; cost in KiB.
struct MemoryCache
{
    QMutex mutex;
    QCache<QString, QImage> images{96 * 1024}; // ~96 MiB
};

MemoryCache &memory()
{
    static MemoryCache m;
    return m;
}

QString cacheKey(const QString &file)
{
    const QFileInfo info(file);
    return file + QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch());
}

QThreadPool &decoderPool()
{
    // One decoder: snapshots are small, and old PCs keep their cores for the UI.
    static QThreadPool pool;
    pool.setMaxThreadCount(1);
    return pool;
}

} // namespace

CachedTexture::CachedTexture(QQuick3DObject *parent) : QQuick3DTextureData(parent) {}

void CachedTexture::clearMemoryCache()
{
    QMutexLocker lock(&memory().mutex);
    memory().images.clear();
}

void CachedTexture::setFile(const QString &file)
{
    if (m_file == file)
        return;
    m_file = file;
    const quint64 generation = ++m_generation;
    emit fileChanged();
    if (file.isEmpty()) {
        apply(file, {});
        return;
    }
    const QString key = cacheKey(file);
    {
        QMutexLocker lock(&memory().mutex);
        if (const QImage *hit = memory().images.object(key)) {
            const QImage image = *hit;
            lock.unlock();
            apply(file, image);
            return;
        }
    }
    QPointer<CachedTexture> self(this);
    decoderPool().start([self, file, key, generation] {
        QImageReader reader(file);
        reader.setAllocationLimit(64); // MiB: a corrupt file cannot exhaust memory
        QImage image = reader.read();
        if (!image.isNull()) {
            image = image.convertToFormat(QImage::Format_RGBA8888);
            QMutexLocker lock(&memory().mutex);
            memory().images.insert(key, new QImage(image), static_cast<int>(image.sizeInBytes() / 1024) + 1);
        } else {
            qCWarning(lcTextures, "cannot read snapshot %s: %s", qUtf8Printable(file),
                      qUtf8Printable(reader.errorString()));
        }
        QMetaObject::invokeMethod(
            qApp, [self, file, image, generation] {
                if (self && self->m_generation == generation)
                    self->apply(file, image);
            },
            Qt::QueuedConnection);
    });
}

void CachedTexture::apply(const QString &, const QImage &image)
{
    const bool ready = !image.isNull();
    if (ready) {
        setSize(image.size());
        setFormat(Format::RGBA8);
        setHasTransparency(image.hasAlphaChannel());
        setTextureData(QByteArray(reinterpret_cast<const char *>(image.constBits()),
                                  static_cast<qsizetype>(image.sizeInBytes())));
    } else {
        setTextureData({});
        setSize({});
    }
    if (ready != m_ready) {
        m_ready = ready;
        emit readyChanged();
    }
}

} // namespace spatialae::ui
