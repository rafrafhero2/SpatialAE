#include "ViewModels/AppViewModel.h"

#include "Diagnostics/Logging.h"
#include "raf3d/BuildInfo.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QUrl>
#include <QtCore/QtVersion>
#include <QtGui/QDesktopServices>

namespace raf3d::ui {

using diagnostics::ErrorReport;
using diagnostics::ErrorReporter;
using diagnostics::Severity;

AppViewModel::AppViewModel(ErrorReporter &errorReporter, QString logFilePath,
                           bool diagnosticsEnabled, QObject *parent)
    : QObject(parent)
    , m_errorReporter(&errorReporter)
    , m_logFilePath(std::move(logFilePath))
    , m_statusMessage(tr("Ready"))
    , m_diagnosticsEnabled(diagnosticsEnabled)
{
    m_errorCount = errorReporter.countAtLeast(Severity::Warning);

    // Queued: reports may come from worker threads, while this object and the
    // QML engine live on the GUI thread.
    connect(&errorReporter, &ErrorReporter::reported, this, &AppViewModel::onReported,
            Qt::QueuedConnection);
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

} // namespace raf3d::ui
