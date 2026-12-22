#include "Assets/ModelAssets.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>

namespace spatialae::assets {

QStringList supportedModelExtensions()
{
    return {QStringLiteral("glb"), QStringLiteral("gltf"), QStringLiteral("obj"), QStringLiteral("fbx")};
}

QString modelFileFilter()
{
    return QStringLiteral("3D models (*.glb *.gltf *.obj *.fbx)");
}

bool isSupportedModelFile(const QString &path)
{
    return !path.isEmpty() && supportedModelExtensions().contains(QFileInfo(path).suffix().toLower());
}

QString modelPathFromTags(const QStringList &flags)
{
    const QLatin1String prefix(kModelTag);
    for (const QString &f : flags) {
        if (f.startsWith(prefix))
            return f.mid(prefix.size());
    }
    return {};
}

QString modelCacheKey(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile())
        return {};
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(info.absoluteFilePath().toLower().toUtf8());
    h.addData(QByteArray::number(info.size()));
    h.addData(QByteArray::number(info.lastModified().toMSecsSinceEpoch()));
    return QString::fromLatin1(h.result().toHex().left(20));
}

} // namespace spatialae::assets
