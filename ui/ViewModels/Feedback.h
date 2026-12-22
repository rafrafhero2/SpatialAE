#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

namespace spatialae::ui {

// Where feedback goes: a form service that forwards it to the SpatialAe inbox.
// A public form address, not a secret. Change it here only.
inline constexpr char kFeedbackEndpoint[] = "https://formspree.io/f/mdezpooq";

// Help > Send Feedback (docs/feedback.md). Sends one JSON POST in the
// background; nothing is sent unless the user presses Send, and nothing but
// what the dialog shows. The feedback itself is never written to the log.
class Feedback final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Feedback is provided by the application.")

    // "idle", "sending", "sent" or "failed" (see error).
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    // The diagnostic text as it will be sent: a snapshot made by
    // refreshDiagnostics(), so that the preview and the message are the same.
    Q_PROPERTY(QString diagnostics READ diagnostics NOTIFY diagnosticsChanged)
    Q_PROPERTY(int maxMessageLength READ maxMessageLength CONSTANT)

public:
    static constexpr int kMaxMessageLength = 5000;
    static constexpr int kMaxNameLength = 100;
    static constexpr int kMaxEmailLength = 254;
    static constexpr int kLogLines = 20;
    static constexpr int kTimeoutMs = 20000; // without any progress

    struct Environment
    {
        QString version; // "0.1.0 (Release)"
        QString logFilePath;
        std::function<QString()> afterEffects; // "After Effects 26.3" or "Not connected"
    };

    explicit Feedback(Environment environment, const QUrl &endpoint = QUrl(QString::fromLatin1(kFeedbackEndpoint)),
                      QObject *parent = nullptr);
    ~Feedback() override;

    [[nodiscard]] QString status() const { return m_status; }
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QString diagnostics() const { return m_diagnostics; }
    [[nodiscard]] int maxMessageLength() const { return kMaxMessageLength; }

    // The graphics device, once the window has one.
    void setGraphics(const QString &name) { m_graphics = name; }
    void setTimeout(int ms) { m_timeoutMs = ms; }
    // The last session crashed: a bug report says how, and has the end of
    // that session's log as well.
    void setLastCrash(const QString &summary, const QString &logFile)
    {
        m_crash = summary;
        m_crashLog = logFile;
    }

    // `category`: "bug" (adds the end of the log), "idea" or "question".
    Q_INVOKABLE void refreshDiagnostics(const QString &category);
    // Why this cannot be sent, or empty.
    Q_INVOKABLE QString check(const QString &email, const QString &message) const;
    // False when refused (status "failed", see error) or already sending.
    Q_INVOKABLE bool send(const QString &category, const QString &name, const QString &email, const QString &message,
                          bool includeDiagnostics);
    // Stops a send in progress and forgets the last result.
    Q_INVOKABLE void reset();

    // The end of a log file: at most `lines` lines, with the user's home
    // folder (which holds the account name) replaced by %USERPROFILE%.
    [[nodiscard]] static QString logTail(const QString &path, int lines, const QString &home);

signals:
    void statusChanged();
    void diagnosticsChanged();

private:
    void setStatus(const QString &status, const QString &error = {});
    void finished(QNetworkReply *reply);

    Environment m_environment;
    QUrl m_endpoint;
    QString m_graphics;
    QString m_crash, m_crashLog;
    QString m_diagnostics;
    QString m_status = QStringLiteral("idle");
    QString m_error;
    int m_timeoutMs = kTimeoutMs;
    QNetworkAccessManager *m_network = nullptr; // made by the first send
    QPointer<QNetworkReply> m_reply;
};

} // namespace spatialae::ui
