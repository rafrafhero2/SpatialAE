#include "ViewModels/Updater.h"

#include "Diagnostics/Logging.h"
#include "spatialae/BuildInfo.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace spatialae::ui {

namespace {

constexpr qint64 kMaxAnswerBytes = 4 * 1024 * 1024;

// "v1.2.3" or "1.2.3"; null for anything else (also "1.2.3-beta").
QVersionNumber versionOf(QString tag)
{
    if (tag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        tag.remove(0, 1);
    qsizetype end = 0;
    const QVersionNumber v = QVersionNumber::fromString(tag, &end);
    return end == tag.size() && v.segmentCount() >= 2 ? v : QVersionNumber();
}

} // namespace

Updater::Source Updater::gitHub()
{
    return {QUrl(QString::fromLatin1(build::kReleasesApi)), QString::fromLatin1(build::kReleaseDownloads)};
}

Updater::Updater(const QString &currentVersion, const QString &downloadFolder, Source source, QObject *parent)
    : QObject(parent), m_current(versionOf(currentVersion)), m_folder(downloadFolder), m_source(std::move(source))
{
    // An installer that has done its work.
    if (!m_folder.isEmpty())
        QDir(m_folder).removeRecursively();
}

Updater::~Updater()
{
    drop();
}

void Updater::drop()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_file.reset(); // an unfinished file is not kept
    m_hash.reset();
}

void Updater::setStatus(const QString &status, const QString &error)
{
    m_status = status;
    m_error = error;
    emit changed();
}

QNetworkReply *Updater::get(const QUrl &url, const char *accept)
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest request(url);
    request.setTransferTimeout(m_timeoutMs);
    request.setRawHeader("Accept", accept);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SpatialAe")); // GitHub requires one
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return m_network->get(request);
}

void Updater::check(bool quiet)
{
    if (m_reply || m_status == QLatin1String("ready"))
        return;
    setStatus(QStringLiteral("checking"));
    QNetworkReply *reply = get(m_source.api, "application/vnd.github+json");
    m_reply = reply;
    connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 got, qint64) {
        if (got > kMaxAnswerBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, quiet] { checked(reply, quiet); });
}

void Updater::checked(QNetworkReply *reply, bool quiet)
{
    reply->deleteLater();
    m_reply = nullptr;
    const auto fail = [&](const QString &why) {
        qCInfo(lcUi).noquote() << "Checking for updates failed:" << why;
        if (quiet)
            setStatus(QStringLiteral("idle"));
        else
            setStatus(QStringLiteral("failed"), why);
    };
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (http == 404) { // nothing has been released
        qCInfo(lcUi) << "Checked for updates: nothing has been released yet";
        setStatus(QStringLiteral("current"));
        return;
    }
    if (http == 403 || http == 429)
        return fail(tr("GitHub is answering too many requests from this network. Try again in an hour."));
    if (http >= 400)
        return fail(tr("GitHub answered with an error (%1). Try again later.").arg(http));
    if (reply->error() != QNetworkReply::NoError)
        return fail(tr("GitHub could not be reached. Check the internet connection and try again."));

    const QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
    const QVersionNumber version = versionOf(release.value(QStringLiteral("tag_name")).toString());
    if (version.isNull())
        return fail(tr("GitHub's answer could not be read. Try again later."));
    m_latest = version;
    if (QVersionNumber::compare(version.normalized(), m_current.normalized()) <= 0) {
        m_notice = false;
        qCInfo(lcUi).noquote() << "SpatialAe is up to date; the latest release is" << version.toString();
        setStatus(QStringLiteral("current"));
        return;
    }

    m_url.clear();
    static const QRegularExpression name(QStringLiteral("^SpatialAe-Setup-[A-Za-z0-9._-]+\\.exe$"));
    for (const QJsonValue &a : release.value(QStringLiteral("assets")).toArray()) {
        const QString file = a[QStringLiteral("name")].toString();
        const QString url = a[QStringLiteral("browser_download_url")].toString();
        const QString digest = a[QStringLiteral("digest")].toString();
        const qint64 size = a[QStringLiteral("size")].toInteger();
        if (!name.match(file).hasMatch() || !url.startsWith(m_source.downloadRoot) ||
            !digest.startsWith(QLatin1String("sha256:")) || size <= 0 || size > kMaxInstallerBytes)
            continue;
        m_url = QUrl(url, QUrl::StrictMode);
        m_name = file;
        m_size = size;
        m_sha256 = QByteArray::fromHex(digest.mid(7).toLatin1());
        break;
    }
    if (!m_url.isValid() || m_url.isEmpty() || m_sha256.size() != 32)
        return fail(tr("Version %1 is out, but its installer is not available yet. Try again later.")
                        .arg(version.toString()));
    m_notes = plainNotes(release.value(QStringLiteral("body")).toString());
    m_notice = true;
    qCInfo(lcUi).noquote() << "Update available:" << version.toString();
    setStatus(QStringLiteral("available"));
}

void Updater::dismissNotice()
{
    m_notice = false;
    emit changed();
}

void Updater::download()
{
    if (m_reply || m_url.isEmpty() || m_status == QLatin1String("ready"))
        return;
    m_notice = false;
    m_progress = 0.0;
    m_received = 0;
    emit progressChanged();
    QDir().mkpath(m_folder);
    m_file = std::make_unique<QSaveFile>(QDir(m_folder).filePath(m_name));
    if (m_folder.isEmpty() || !m_file->open(QIODevice::WriteOnly)) {
        const QString why = m_file->errorString();
        m_file.reset();
        setStatus(QStringLiteral("failed"), tr("The update could not be saved: %1").arg(why));
        return;
    }
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    setStatus(QStringLiteral("downloading"));
    QNetworkReply *reply = get(m_url, "application/octet-stream");
    m_reply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] { received(reply); });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { downloaded(reply); });
}

void Updater::received(QNetworkReply *reply)
{
    if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
        return;
    const QByteArray part = reply->readAll();
    m_received += part.size();
    m_hash->addData(part);
    if (m_received > m_size || m_file->write(part) != part.size()) {
        reply->abort(); // downloaded() says why
        return;
    }
    const double progress = double(m_received) / double(m_size);
    if (progress - m_progress >= 0.005 || m_received == m_size) {
        m_progress = progress;
        emit progressChanged();
    }
}

void Updater::downloaded(QNetworkReply *reply)
{
    if (reply->error() == QNetworkReply::NoError)
        received(reply); // what is left
    reply->deleteLater();
    m_reply = nullptr;
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QString why;
    if (m_file->error() != QFileDevice::NoError)
        why = tr("The update could not be saved: %1").arg(m_file->errorString());
    else if (http >= 400)
        why = tr("GitHub answered with an error (%1). Try again later.").arg(http);
    else if (m_received <= m_size && reply->error() != QNetworkReply::NoError)
        why = tr("The download was interrupted. Check the internet connection and try again.");
    else if (m_received != m_size || m_hash->result() != m_sha256)
        why = tr("The downloaded update is damaged and was deleted. Try again.");
    else if (!m_file->commit())
        why = tr("The update could not be saved: %1").arg(m_file->errorString());
    m_file.reset();
    m_hash.reset();
    if (!why.isEmpty()) {
        qCWarning(lcUi).noquote() << "Downloading the update failed:" << why;
        setStatus(QStringLiteral("failed"), why);
        return;
    }
    qCInfo(lcUi).noquote() << "Update downloaded and checked:" << m_name;
    m_installOnClose = true;
    setStatus(QStringLiteral("ready"));
    emit readyToInstall();
}

void Updater::cancel()
{
    if (m_status != QLatin1String("downloading"))
        return;
    drop();
    setStatus(QStringLiteral("available"));
}

QString Updater::installerPath() const
{
    return m_installOnClose && m_status == QLatin1String("ready") ? QDir(m_folder).absoluteFilePath(m_name) : QString();
}

QString Updater::plainNotes(QString text)
{
    text = text.left(20000);
    text.remove(QLatin1Char('\r'));
    static const QRegularExpression comment(QStringLiteral("<!--.*?-->"), QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression link(QStringLiteral("!?\\[([^\\]\\n]*)\\]\\([^)\\n]*\\)"));
    static const QRegularExpression heading(QStringLiteral("^#{1,6}\\s+"), QRegularExpression::MultilineOption);
    static const QRegularExpression bullet(QStringLiteral("^(\\s*)[-*]\\s+"), QRegularExpression::MultilineOption);
    static const QRegularExpression marks(QStringLiteral("\\*\\*|`"));
    text.remove(comment);
    text.replace(link, QStringLiteral("\\1"));
    text.remove(heading);
    text.replace(bullet, QStringLiteral("\\1\u2022 "));
    text.remove(marks);
    return text.trimmed();
}

} // namespace spatialae::ui
