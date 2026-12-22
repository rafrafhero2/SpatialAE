#include "Serialization/DamagedFile.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

namespace spatialae {

QString setAsideDamagedFile(const QString &path)
{
    constexpr int kKeep = 3;
    const QString prefix = path + QStringLiteral(".damaged-");
    const QString target = prefix + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    if (!QFile::rename(path, target)) {
        qCWarning(lcCore, "%s is damaged and could not be set aside", qUtf8Printable(path));
        return {};
    }
    qCWarning(lcCore, "%s is damaged; kept as %s", qUtf8Printable(path), qUtf8Printable(target));
    QDir dir = QFileInfo(path).dir();
    const QStringList old = dir.entryList({QFileInfo(prefix).fileName() + QLatin1Char('*')}, QDir::Files, QDir::Name);
    for (qsizetype i = 0; i < old.size() - kKeep; ++i)
        dir.remove(old[i]);
    return target;
}

} // namespace spatialae
