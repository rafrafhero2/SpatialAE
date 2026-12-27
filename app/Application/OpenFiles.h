#pragma once

#include <QtCore/QObject>
#include <QtCore/QStringList>

class QLocalServer;

namespace spatialae::app {

// Files opened from Explorer (a double-clicked .spae). After Effects talks to
// one SpatialAe only, so when one runs already it gets the files and the
// second one closes.
//
// Between two SpatialAe of one user, over a local pipe only that user can
// open. All that is sent is file paths: what they hold is checked as when they
// are dropped on the window.
class OpenFiles final : public QObject
{
    Q_OBJECT

public:
    explicit OpenFiles(QObject *parent = nullptr);

    // This Windows session's name; tests use their own.
    static QString defaultName();

    // Gives the files to the SpatialAe that runs; false when there is none.
    static bool sendToRunning(const QStringList &files, const QString &name = defaultName());

    // Takes files from later ones. False when another SpatialAe does already.
    bool listen(const QString &name = defaultName());

signals:
    void received(const QStringList &files);

private:
    QLocalServer *m_server; // child of this
};

} // namespace spatialae::app
