#include "LegacyData.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>

namespace spatialae {

namespace {

// Logs, crash reports and caches stay where they are.
const char *const kItems[] = {"settings.ini", "cameras.json", "native", "recovery", "shortcuts"};

// Format names and layer tags begin a JSON string.
QByteArray updated(QByteArray text)
{
    text.replace("\"raf:", "\"spatialae:");
    text.replace("\"raf3d-", "\"spatialae-");
    text.replace("\"raf3d.", "\"spatialae.");
    return text;
}

bool copyFile(const QString &from, const QString &to, QString *error)
{
    QFile in(from);
    QDir().mkpath(QFileInfo(to).absolutePath());
    QSaveFile out(to);
    if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly)) {
        const QByteArray text = updated(in.readAll());
        if (in.error() == QFile::NoError && out.write(text) == text.size() && out.commit())
            return true;
    }
    if (error)
        *error = QStringLiteral("%1: %2").arg(from, in.error() != QFile::NoError ? in.errorString() : out.errorString());
    return false;
}

} // namespace

QString legacyFolderFor(const QString &folder)
{
    return QFileInfo(folder).dir().filePath(QStringLiteral("RAF3D"));
}

int importLegacyData(const QString &from, const QString &to, QString *error)
{
    const QDir source(from), target(to);
    if (!source.exists())
        return 0;
    for (const char *item : kItems)
        if (target.exists(QLatin1String(item)))
            return 0;

    // First beside the target, so that a failure leaves nothing half done.
    const QString staging = target.filePath(QStringLiteral("importing"));
    QDir(staging).removeRecursively();
    int copied = 0;
    const auto take = [&](const QString &file) {
        const bool ok = copyFile(file, QDir(staging).filePath(source.relativeFilePath(file)), error);
        copied += ok;
        return ok;
    };
    bool ok = true;
    for (const char *item : kItems) {
        const QFileInfo info(source.filePath(QLatin1String(item)));
        if (info.isFile())
            ok = ok && take(info.filePath());
        for (QDirIterator it(info.filePath(), QDir::Files, QDirIterator::Subdirectories); ok && it.hasNext();)
            ok = take(it.next());
    }
    for (const char *item : kItems) {
        const QString path = QDir(staging).filePath(QLatin1String(item));
        if (ok && QFileInfo::exists(path) && !QDir().rename(path, target.filePath(QLatin1String(item)))) {
            ok = false;
            if (error)
                *error = QStringLiteral("%1 could not be put in %2").arg(path, to);
        }
    }
    QDir(staging).removeRecursively();
    return ok ? copied : 0;
}

} // namespace spatialae
