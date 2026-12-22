#include "Diagnostics/CrashReports.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>

namespace spatialae::diagnostics {

namespace {

const QString kPattern = QStringLiteral("spatialae-crash-*");
const QString kSeenFile = QStringLiteral("last-seen");

} // namespace

QString CrashReport::summary() const
{
    return QStringLiteral("%1 at %2 (version %3, %4)").arg(reason, where, version, time);
}

CrashReports::CrashReports(QString directory) : m_directory(std::move(directory)) {}

std::optional<CrashReport> CrashReports::unseen() const
{
    const QDir dir(m_directory);
    // Names hold the time: the last one is the latest.
    const QStringList files = dir.entryList({kPattern + QStringLiteral(".txt")}, QDir::Files, QDir::Name);
    if (m_directory.isEmpty() || files.isEmpty())
        return std::nullopt;
    CrashReport r;
    r.name = QFileInfo(files.last()).completeBaseName();
    QFile seen(dir.filePath(kSeenFile));
    if (seen.open(QIODevice::ReadOnly) && QString::fromUtf8(seen.readAll()).trimmed() >= r.name)
        return std::nullopt;
    QFile file(dir.filePath(files.last()));
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    for (const QByteArray &raw : file.read(16 * 1024).split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        const qsizetype colon = line.indexOf(QStringLiteral(": "));
        if (colon < 0)
            continue;
        const QString key = line.left(colon), value = line.mid(colon + 2);
        if (key == QLatin1String("version"))
            r.version = value;
        else if (key == QLatin1String("time"))
            r.time = value;
        else if (key == QLatin1String("reason"))
            r.reason = value;
        else if (key == QLatin1String("where"))
            r.where = value;
        else if (key == QLatin1String("log"))
            r.logFile = value;
    }
    return r;
}

void CrashReports::markSeen(const CrashReport &report) const
{
    QSaveFile f(QDir(m_directory).filePath(kSeenFile));
    if (!f.open(QIODevice::WriteOnly) || f.write(report.name.toUtf8()) < 0 || !f.commit())
        qCWarning(lcApp, "the crash notice will show again: %s", qUtf8Printable(f.errorString()));
}

void CrashReports::prune(int keep) const
{
    QDir dir(m_directory);
    QStringList names;
    for (const QString &file :
         dir.entryList({kPattern + QStringLiteral(".dmp"), kPattern + QStringLiteral(".txt")}, QDir::Files, QDir::Name)) {
        const QString name = QFileInfo(file).completeBaseName();
        if (names.isEmpty() || names.last() != name)
            names << name;
    }
    for (qsizetype i = 0; i < names.size() - keep; ++i)
        for (const char *suffix : {".dmp", ".txt"})
            QFile::remove(dir.filePath(names[i] + QLatin1String(suffix)));
}

} // namespace spatialae::diagnostics
