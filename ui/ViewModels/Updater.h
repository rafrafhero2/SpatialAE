#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSaveFile>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QVersionNumber>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QCryptographicHash;
class QNetworkAccessManager;
class QNetworkReply;

namespace spatialae::ui {

// Updates from GitHub Releases (docs/updates.md). Looks for a newer version,
// downloads its installer, checks it against the size and SHA-256 GitHub
// states for it, and leaves it to be started when SpatialAe has closed.
// Everything runs in the background and nothing is downloaded unasked.
class Updater final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Updater is provided by the application.")

    // "idle", "checking", "current", "available", "downloading", "ready"
    // (to install) or "failed" (see error).
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged) // 0-1
    // A newer version was found and the notice was not put away.
    Q_PROPERTY(bool noticeVisible READ noticeVisible NOTIFY changed)

public:
    struct Source
    {
        QUrl api;             // the "latest release" endpoint
        QString downloadRoot; // where its installer must come from
    };
    static Source gitHub(); // from BuildInfo.h

    static constexpr int kTimeoutMs = 15000; // without any progress
    static constexpr qint64 kMaxInstallerBytes = 1024ll * 1024 * 1024;

    Updater(const QString &currentVersion, const QString &downloadFolder, Source source = gitHub(),
            QObject *parent = nullptr);
    ~Updater() override;

    [[nodiscard]] QString status() const { return m_status; }
    [[nodiscard]] QString error() const { return m_error; }
    [[nodiscard]] QString currentVersion() const { return m_current.toString(); }
    [[nodiscard]] QString latestVersion() const { return m_latest.toString(); }
    [[nodiscard]] QString notes() const { return m_notes; }
    [[nodiscard]] double progress() const { return m_progress; }
    [[nodiscard]] bool noticeVisible() const { return m_notice && m_status != QLatin1String("ready"); }
    void setTimeout(int ms) { m_timeoutMs = ms; }

    // `quiet` (at start): a failure is only logged.
    Q_INVOKABLE void check(bool quiet = false);
    Q_INVOKABLE void dismissNotice();
    // Downloads the update found. When it is there and in order,
    // readyToInstall() asks for SpatialAe to be closed.
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancel();

    // SpatialAe closes to be updated / the user chose not to close it now.
    Q_INVOKABLE void installOnClose(bool on) { m_installOnClose = on; }

    // The checked installer, to start once SpatialAe is closing; empty if
    // there is none or it was put off.
    [[nodiscard]] QString installerPath() const;

    // Release notes as plain text (they are written in Markdown).
    [[nodiscard]] static QString plainNotes(QString markdown);

signals:
    void changed();
    void progressChanged();
    void readyToInstall();

private:
    void setStatus(const QString &status, const QString &error = {});
    void checked(QNetworkReply *reply, bool quiet);
    void received(QNetworkReply *reply);
    void downloaded(QNetworkReply *reply);
    QNetworkReply *get(const QUrl &url, const char *accept);
    void drop();

    QVersionNumber m_current, m_latest;
    QString m_folder;
    Source m_source;
    QString m_status = QStringLiteral("idle");
    QString m_error, m_notes;
    bool m_notice = false;
    bool m_installOnClose = false;
    double m_progress = 0.0;
    int m_timeoutMs = kTimeoutMs;

    // The installer of the release found.
    QUrl m_url;
    QString m_name;
    qint64 m_size = 0;
    QByteArray m_sha256;

    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<QSaveFile> m_file;
    std::unique_ptr<QCryptographicHash> m_hash;
    qint64 m_received = 0;
};

} // namespace spatialae::ui
