#include "ViewModels/AppViewModel.h"

#include "AeLink.h"
#include "Diagnostics/Logging.h"
#include "spatialae/BuildInfo.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QUrl>
#include <QtCore/QtVersion>
#include <QtGui/QDesktopServices>

#include <algorithm>
#include <memory>

namespace spatialae::ui {

using diagnostics::ErrorReport;
using diagnostics::ErrorReporter;
using diagnostics::Severity;

AppViewModel::AppViewModel(ErrorReporter &errorReporter, ae::AeLink *aeLink, ae::AeLink *cepLink,
                           QString logFilePath, bool diagnosticsEnabled, QObject *parent)
    : QObject(parent)
    , m_errorReporter(&errorReporter)
    , m_aeLink(aeLink)
    , m_cepLink(cepLink)
    , m_logFilePath(std::move(logFilePath))
    , m_statusMessage(tr("Ready"))
    , m_diagnosticsEnabled(diagnosticsEnabled)
{
    m_errorCount = errorReporter.countAtLeast(Severity::Warning);

    // Queued: reports may come from worker threads, while this object and the
    // QML engine live on the GUI thread.
    connect(&errorReporter, &ErrorReporter::reported, this, &AppViewModel::onReported,
            Qt::QueuedConnection);

    if (aeLink) {
        connect(aeLink, &ae::AeLink::stateChanged, this, [this] {
            emit hostConnectedChanged();
            emit hostDetailChanged();
        });
        connect(aeLink, &ae::AeLink::roundTripChanged, this, &AppViewModel::hostDetailChanged);
    }
    if (cepLink)
        connect(cepLink, &ae::AeLink::stateChanged, this, [this] {
            emit cepChanged();
            emit hostConnectedChanged(); // the text names the adapter in use
            emit hostDetailChanged();
        });
}

QString AppViewModel::cepState() const
{
    if (!m_cepLink || m_cepLink->state() == ae::AeLink::State::Stopped)
        return QStringLiteral("off");
    return m_cepLink->state() == ae::AeLink::State::Connected ? QStringLiteral("connected") : QStringLiteral("waiting");
}

QString AppViewModel::cepDetail() const
{
    const QString state = cepState();
    if (state == QLatin1String("connected"))
        return tr("The SpatialAe panel in After Effects is connected: it reports AE's active camera, and reads the "
                  "project when the SpatialAe plug-in is not loaded.");
    if (state == QLatin1String("waiting"))
        return tr("Waiting for the SpatialAe panel (Window > Extensions > SpatialAe in After Effects). Optional: the "
                  "plug-in does everything else.");
    return m_cepLink && !m_cepLink->detail().isEmpty() ? m_cepLink->detail() : tr("The CEP panel link is off.");
}

bool AppViewModel::hostConnected() const
{
    return (m_aeLink && m_aeLink->state() == ae::AeLink::State::Connected) ||
           (m_cepLink && m_cepLink->state() == ae::AeLink::State::Connected);
}

QString AppViewModel::hostState() const
{
    if (!m_aeLink)
        return QStringLiteral("off");
    switch (m_aeLink->state()) {
    case ae::AeLink::State::Stopped: return QStringLiteral("off");
    case ae::AeLink::State::Searching: return QStringLiteral("searching");
    case ae::AeLink::State::Handshaking: return QStringLiteral("connecting");
    case ae::AeLink::State::Connected: return QStringLiteral("connected");
    }
    return QStringLiteral("off");
}

QString AppViewModel::hostStatusText() const
{
    const QString state = hostState();
    if (state == QLatin1String("connected"))
        return tr("%1: connected").arg(m_aeLink->hostDisplayName());
    if (cepState() == QLatin1String("connected"))
        return tr("After Effects: CEP panel only (read-only)");
    if (state == QLatin1String("connecting"))
        return tr("After Effects: connecting");
    if (state == QLatin1String("searching"))
        return tr("After Effects: not connected");
    return tr("After Effects: off");
}

QString AppViewModel::hostName() const
{
    if (m_aeLink && m_aeLink->state() == ae::AeLink::State::Connected)
        return m_aeLink->hostDisplayName();
    return tr("After Effects");
}

QString AppViewModel::hostDetail() const
{
    if (!m_aeLink)
        return tr("The After Effects connection is turned off.");
    if (m_aeLink->state() == ae::AeLink::State::Connected) {
        const qint64 rtt = m_aeLink->roundTripMs();
        return rtt >= 0 ? tr("Heartbeat round trip: %1 ms.").arg(rtt) : tr("Connected.");
    }
    return m_aeLink->detail().isEmpty() ? tr("Looking for After Effects.") : m_aeLink->detail();
}

void AppViewModel::testHostConnection()
{
    if (!m_aeLink || m_hostTestRunning)
        return;
    if (hostState() != QLatin1String("connected")) {
        setStatusMessage(tr("Not connected to After Effects: %1").arg(hostDetail()));
        return;
    }
    m_hostTestRunning = true;
    emit hostTestRunningChanged();
    setStatusMessage(tr("Testing the After Effects connection..."));

    // 20 transport echoes, 20 echoes answered on After Effects' main thread,
    // then the project summary.
    struct Run
    {
        int pending = 0;
        int ok = 0;
        int failed = 0;
        qint64 slowest = 0;
        QString firstError;
        QString project;
    };
    auto run = std::make_shared<Run>();
    const auto finishOne = [this, run] {
        if (--run->pending > 0)
            return;
        m_hostTestRunning = false;
        emit hostTestRunningChanged();
        if (run->failed == 0) {
            setStatusMessage(tr("After Effects connection OK: %1 messages, slowest %2 ms. %3")
                                 .arg(run->ok)
                                 .arg(run->slowest)
                                 .arg(run->project));
        } else {
            setStatusMessage(tr("After Effects connection test: %1 of %2 messages failed (%3)")
                                 .arg(run->failed)
                                 .arg(run->ok + run->failed)
                                 .arg(run->firstError));
        }
        qCInfo(lcUi).noquote() << "Connection test:" << m_statusMessage;
    };
    const auto record = [run](const ipc::Message &m, qint64 rtt) {
        if (m.isError()) {
            ++run->failed;
            if (run->firstError.isEmpty())
                run->firstError = QString::fromStdString(m.errorMessage);
        } else {
            ++run->ok;
            run->slowest = std::max(run->slowest, rtt);
        }
    };

    run->pending = 41;
    for (int i = 0; i < 20; ++i) {
        for (const char *method : {"test.echo", "test.hostEcho"}) {
            ipc::Json params(ipc::Json::Object{});
            params.set("seq", i);
            m_aeLink->request(QString::fromLatin1(method), params, this,
                              [record, finishOne](const ipc::Message &m, qint64 rtt) {
                                  record(m, rtt);
                                  finishOne();
                              });
        }
    }
    m_aeLink->request(QStringLiteral("ae.getProjectInfo"), ipc::Json(ipc::Json::Object{}), this,
                      [run, record, finishOne](const ipc::Message &m, qint64 rtt) {
                          record(m, rtt);
                          if (!m.isError()) {
                              const ipc::Json &active = m.result["activeItem"];
                              const QString name = QString::fromStdString(m.result["name"].asString());
                              run->project = tr("Project \"%1\": %2 items").arg(
                                  name.isEmpty() ? tr("Untitled") : name)
                                  .arg(m.result["itemCount"].asNumber());
                              if (active.isObject())
                                  run->project += tr(", active: %1").arg(
                                      QString::fromStdString(active["name"].asString()));
                              run->project += QLatin1Char('.');
                          }
                          finishOne();
                      });
}

QString AppViewModel::applicationName() const
{
    return QString::fromUtf8(build::kProductName);
}

QString AppViewModel::version() const
{
    return QString::fromUtf8(build::kVersion);
}

QString AppViewModel::buildConfiguration() const
{
    return QString::fromUtf8(build::kConfiguration);
}

QString AppViewModel::qtVersion() const
{
    return QString::fromUtf8(qVersion());
}

void AppViewModel::setStatusMessage(const QString &message)
{
    if (m_statusMessage == message)
        return;
    m_statusMessage = message;
    emit statusMessageChanged();
}

void AppViewModel::reportUiError(const QString &message, const QString &details)
{
    if (m_errorReporter)
        m_errorReporter->report(Severity::Error, QStringLiteral("UI"), message, details);
}

QString AppViewModel::crashNotice() const
{
    if (!m_crash || m_crashSeen)
        return {};
    return tr("SpatialAe closed unexpectedly in the last session (%1). Reporting it helps to fix it: you see what is "
              "sent, and nothing is sent by itself.")
        .arg(m_crash->time);
}

void AppViewModel::checkForCrash(const QString &directory)
{
    m_crashDirectory = directory;
    m_crash = diagnostics::CrashReports(directory).unseen();
    if (m_crash)
        qCWarning(lcApp).noquote() << "The last session crashed:" << m_crash->summary();
    emit crashNoticeChanged();
}

void AppViewModel::dismissCrashNotice()
{
    if (!m_crash || m_crashSeen)
        return;
    m_crashSeen = true;
    diagnostics::CrashReports(m_crashDirectory).markSeen(*m_crash);
    emit crashNoticeChanged();
}

bool AppViewModel::openLogFolder()
{
    if (m_logFilePath.isEmpty()) {
        qCWarning(lcUi) << "No log file is active; cannot open log folder.";
        return false;
    }
    const QString folder = QFileInfo(m_logFilePath).absolutePath();
    const bool opened = QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    if (!opened)
        qCWarning(lcUi).noquote() << "Failed to open log folder" << folder;
    return opened;
}

void AppViewModel::raiseTestError()
{
    if (m_errorReporter) {
        m_errorReporter->report(Severity::Error, QStringLiteral("Diagnostics"),
                                tr("This is a test error raised from the Help menu."),
                                QStringLiteral("Raised by AppViewModel::raiseTestError()"));
    }
}

QString AppViewModel::thirdPartyNotices() const
{
    const QString path =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("THIRD_PARTY_NOTICES.txt"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qCWarning(lcUi).noquote() << "Third-party notices not found:" << path << file.errorString();
        return tr("Third-party notices are not available in this build (%1).").arg(path);
    }
    return QString::fromUtf8(file.readAll());
}

void AppViewModel::onReported(const ErrorReport &report)
{
    if (report.severity < Severity::Warning)
        return;

    ++m_errorCount;
    emit errorCountChanged();
    emit errorRaised(static_cast<int>(report.severity), report.source, report.message);
}

} // namespace spatialae::ui
