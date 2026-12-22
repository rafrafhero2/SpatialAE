#include "ViewModels/Feedback.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSysInfo>
#include <QtCore/QtVersion>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <utility>

namespace spatialae::ui {

namespace {

constexpr qint64 kLogTailBytes = 32 * 1024;
constexpr int kMaxLogLineLength = 400;
constexpr qint64 kMaxAnswerBytes = 64 * 1024;

QString categoryName(const QString &category)
{
    return category == QLatin1String("bug")    ? QStringLiteral("Bug Report")
           : category == QLatin1String("idea") ? QStringLiteral("Feature Idea")
                                               : QStringLiteral("Question");
}

// The service's own explanation of a refusal: {"error": ...} or
// {"errors": [{"message": ...}]}.
QString explanation(const QByteArray &body)
{
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    QStringList parts;
    for (const QJsonValue &e : o.value(QStringLiteral("errors")).toArray())
        if (const QString m = e[QStringLiteral("message")].toString(); !m.isEmpty())
            parts << m;
    if (parts.isEmpty())
        parts << o.value(QStringLiteral("error")).toString();
    return parts.join(QStringLiteral("; ")).simplified().left(200);
}

} // namespace

Feedback::Feedback(Environment environment, const QUrl &endpoint, QObject *parent)
    : QObject(parent), m_environment(std::move(environment)), m_endpoint(endpoint)
{
}

Feedback::~Feedback()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
    }
}

void Feedback::setStatus(const QString &status, const QString &error)
{
    if (status == m_status && error == m_error)
        return;
    m_status = status;
    m_error = error;
    emit statusChanged();
}

QString Feedback::logTail(const QString &path, int lines, const QString &home)
{
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
        return {};
    const bool cut = file.size() > kLogTailBytes;
    if (cut)
        file.seek(file.size() - kLogTailBytes);
    QStringList all = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    if (cut)
        all.removeFirst(); // its beginning is missing
    QStringList tail;
    for (qsizetype i = all.size() - 1; i >= 0 && tail.size() < lines; --i) {
        QString line = all[i].trimmed();
        if (line.isEmpty())
            continue;
        if (!home.isEmpty()) {
            const QString unix = QDir::fromNativeSeparators(home);
            QString windows = unix;
            windows.replace(QLatin1Char('/'), QLatin1Char('\\'));
            QString escaped = unix; // as qDebug() quotes it
            escaped.replace(QLatin1Char('/'), QLatin1String("\\\\"));
            for (const QString &form : {escaped, windows, unix})
                line.replace(form, QStringLiteral("%USERPROFILE%"), Qt::CaseInsensitive);
        }
        if (line.size() > kMaxLogLineLength)
            line = line.left(kMaxLogLineLength) + QStringLiteral("...");
        tail.prepend(line);
    }
    return tail.join(QLatin1Char('\n'));
}

void Feedback::refreshDiagnostics(const QString &category)
{
    QStringList lines{
        QStringLiteral("SpatialAe: %1").arg(m_environment.version),
        QStringLiteral("After Effects: %1")
            .arg(m_environment.afterEffects ? m_environment.afterEffects() : QStringLiteral("Not connected")),
        QStringLiteral("OS: %1 (%2, %3)")
            .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture()),
        QStringLiteral("Qt: %1").arg(QString::fromLatin1(qVersion())),
        QStringLiteral("GPU: %1").arg(m_graphics.isEmpty() ? QStringLiteral("unknown") : m_graphics),
    };
    if (category == QLatin1String("bug") && !m_crash.isEmpty()) {
        lines << QString() << QStringLiteral("The last session crashed: %1").arg(m_crash);
        const QString tail = logTail(m_crashLog, kLogLines, QDir::homePath());
        if (!tail.isEmpty())
            lines << QStringLiteral("Its last log lines:") << tail;
    }
    if (category == QLatin1String("bug")) {
        const QString tail = logTail(m_environment.logFilePath, kLogLines, QDir::homePath());
        if (!tail.isEmpty())
            lines << QString() << QStringLiteral("Last log lines:") << tail;
    }
    const QString text = lines.join(QLatin1Char('\n'));
    if (text == m_diagnostics)
        return;
    m_diagnostics = text;
    emit diagnosticsChanged();
}

QString Feedback::check(const QString &email, const QString &message) const
{
    if (message.trimmed().isEmpty())
        return tr("Write a message first.");
    if (message.trimmed().size() > kMaxMessageLength)
        return tr("The message is too long: %1 of at most %2 characters.")
            .arg(message.trimmed().size())
            .arg(kMaxMessageLength);
    static const QRegularExpression address(QStringLiteral("^[^\\s@]+@[^\\s@]+\\.[^\\s@]+$"));
    const QString e = email.trimmed();
    if (!e.isEmpty() && (e.size() > kMaxEmailLength || !address.match(e).hasMatch()))
        return tr("The email address does not look right. Correct it, or leave it empty.");
    return {};
}

bool Feedback::send(const QString &category, const QString &name, const QString &email, const QString &message,
                    bool includeDiagnostics)
{
    if (m_reply)
        return false;
    if (const QString why = check(email, message); !why.isEmpty()) {
        setStatus(QStringLiteral("failed"), why);
        return false;
    }
    const QString kind = categoryName(category);
    QJsonObject body{{QStringLiteral("_subject"), QStringLiteral("SpatialAe feedback: %1").arg(kind)},
                     {QStringLiteral("category"), kind},
                     {QStringLiteral("message"), message.trimmed()}};
    if (const QString n = name.simplified().left(kMaxNameLength); !n.isEmpty())
        body.insert(QStringLiteral("name"), n);
    if (const QString e = email.trimmed(); !e.isEmpty())
        body.insert(QStringLiteral("email"), e);
    if (includeDiagnostics) {
        if (m_diagnostics.isEmpty())
            refreshDiagnostics(category);
        body.insert(QStringLiteral("diagnostics"), m_diagnostics);
    }

    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest request(m_endpoint);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SpatialAe"));
    request.setRawHeader("Accept", "application/json");
    // A redirect would turn the POST into a GET: it is an error instead.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(m_timeoutMs);
    QNetworkReply *reply = m_network->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { finished(reply); });
    setStatus(QStringLiteral("sending"));
    return true;
}

void Feedback::finished(QNetworkReply *reply)
{
    reply->deleteLater();
    if (m_reply != reply)
        return; // reset() gave it up
    m_reply.clear();
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() == QNetworkReply::NoError && http >= 200 && http < 300) {
        qCInfo(lcUi) << "Feedback sent.";
        setStatus(QStringLiteral("sent"));
        return;
    }
    qCInfo(lcUi) << "Feedback not sent: HTTP" << http << reply->error();
    QString why;
    if (http == 429) {
        why = tr("Too many messages were sent. Wait a little and try again.");
    } else if (http >= 400 && http < 500) {
        const QString said = explanation(reply->read(kMaxAnswerBytes));
        why = said.isEmpty() ? tr("The feedback service refused the message (error %1).").arg(http)
                             : tr("The feedback service refused the message: %1").arg(said);
    } else if (http != 0) {
        why = tr("The feedback service has a problem (error %1). Try again later.").arg(http);
    } else {
        switch (reply->error()) {
        case QNetworkReply::OperationCanceledError: // the transfer timeout
        case QNetworkReply::TimeoutError:
            why = tr("The feedback service did not answer in time. Check your internet connection and try again.");
            break;
        case QNetworkReply::SslHandshakeFailedError:
            why = tr("A secure connection could not be made. Check the PC's date and time, or a firewall or proxy.");
            break;
        default:
            why = tr("The feedback service could not be reached. Check your internet connection and try again.");
        }
    }
    setStatus(QStringLiteral("failed"), why);
}

void Feedback::reset()
{
    if (m_reply) {
        QNetworkReply *reply = m_reply;
        m_reply.clear();
        reply->abort();
    }
    setStatus(QStringLiteral("idle"));
}

} // namespace spatialae::ui
