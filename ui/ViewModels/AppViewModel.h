#pragma once

#include "Diagnostics/CrashReports.h"
#include "Diagnostics/ErrorReporter.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ae {
class AeLink;
}

namespace spatialae::ui {

// Application-level view model: the single entry point the editor shell uses
// to read application information and to report problems.
//
// Created and owned by C++ (spatialae::app::Application) and handed to Main.qml as
// a required property. QML cannot instantiate it.
class AppViewModel final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("AppViewModel is provided by the application.")

    Q_PROPERTY(QString applicationName READ applicationName CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString buildConfiguration READ buildConfiguration CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString logFilePath READ logFilePath CONSTANT)
    Q_PROPERTY(bool diagnosticsEnabled READ diagnosticsEnabled CONSTANT)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(bool hostConnected READ hostConnected NOTIFY hostConnectedChanged)
    // "off", "searching", "connecting" or "connected".
    Q_PROPERTY(QString hostState READ hostState NOTIFY hostConnectedChanged)
    Q_PROPERTY(QString hostStatusText READ hostStatusText NOTIFY hostConnectedChanged)
    // "After Effects 26.3" once the plug-in said which, else "After Effects".
    Q_PROPERTY(QString hostName READ hostName NOTIFY hostConnectedChanged)
    // Longer explanation for a tooltip: why it is not connected, or the round trip.
    Q_PROPERTY(QString hostDetail READ hostDetail NOTIFY hostDetailChanged)
    // The CEP panel (fallback adapter): "off", "waiting" or "connected".
    Q_PROPERTY(QString cepState READ cepState NOTIFY cepChanged)
    Q_PROPERTY(QString cepDetail READ cepDetail NOTIFY cepChanged)
    Q_PROPERTY(bool hostTestRunning READ hostTestRunning NOTIFY hostTestRunningChanged)
    Q_PROPERTY(int errorCount READ errorCount NOTIFY errorCountChanged)
    // The last session crashed and the user has not seen this yet: what to
    // tell them. Empty otherwise.
    Q_PROPERTY(QString crashNotice READ crashNotice NOTIFY crashNoticeChanged)

public:
    // `aeLink` (the native Bridge) and `cepLink` (the CEP panel) may be null.
    explicit AppViewModel(diagnostics::ErrorReporter &errorReporter, ae::AeLink *aeLink, ae::AeLink *cepLink,
                          QString logFilePath, bool diagnosticsEnabled, QObject *parent = nullptr);

    [[nodiscard]] QString applicationName() const;
    [[nodiscard]] QString version() const;
    [[nodiscard]] QString buildConfiguration() const;
    [[nodiscard]] QString qtVersion() const;
    [[nodiscard]] QString logFilePath() const { return m_logFilePath; }
    [[nodiscard]] bool diagnosticsEnabled() const { return m_diagnosticsEnabled; }
    [[nodiscard]] QString statusMessage() const { return m_statusMessage; }
    [[nodiscard]] bool hostConnected() const;
    [[nodiscard]] QString hostState() const;
    [[nodiscard]] QString hostStatusText() const;
    [[nodiscard]] QString hostName() const;
    [[nodiscard]] QString hostDetail() const;
    [[nodiscard]] QString cepState() const;
    [[nodiscard]] QString cepDetail() const;
    [[nodiscard]] bool hostTestRunning() const { return m_hostTestRunning; }
    [[nodiscard]] int errorCount() const { return m_errorCount; }

    [[nodiscard]] QString crashNotice() const;
    // Looks for a crash report of an earlier session in `directory`.
    void checkForCrash(const QString &directory);
    [[nodiscard]] const std::optional<diagnostics::CrashReport> &lastCrash() const { return m_crash; }

    void setStatusMessage(const QString &message);

    // Called from QML when presentation code hits a problem it cannot handle.
    Q_INVOKABLE void reportUiError(const QString &message, const QString &details = {});
    // The user saw the crash notice: it does not come back.
    Q_INVOKABLE void dismissCrashNotice();
    // Opens the folder containing the current log file in Explorer.
    Q_INVOKABLE bool openLogFolder();
    // Raises a deliberate error so the reporting path can be verified by hand.
    Q_INVOKABLE void raiseTestError();
    // Text of THIRD_PARTY_NOTICES.txt next to the executable (generated at
    // deployment from Qt's SBOM), or an explanation when it is missing.
    Q_INVOKABLE QString thirdPartyNotices() const;
    // Exchanges a few test messages with After Effects and reports the result
    // in the status bar.
    Q_INVOKABLE void testHostConnection();

signals:
    void statusMessageChanged();
    void hostConnectedChanged();
    void hostDetailChanged();
    void hostTestRunningChanged();
    void cepChanged();
    void errorCountChanged();
    void crashNoticeChanged();
    // Emitted for Warning and worse, for transient presentation (toasts).
    void errorRaised(int severity, const QString &source, const QString &message);

private:
    void onReported(const diagnostics::ErrorReport &report);

    QPointer<diagnostics::ErrorReporter> m_errorReporter;
    QPointer<ae::AeLink> m_aeLink;
    QPointer<ae::AeLink> m_cepLink;
    bool m_hostTestRunning = false;
    QString m_logFilePath;
    QString m_statusMessage;
    int m_errorCount = 0;
    QString m_crashDirectory;
    std::optional<diagnostics::CrashReport> m_crash;
    bool m_crashSeen = false;
    bool m_diagnosticsEnabled = false;
};

} // namespace spatialae::ui
