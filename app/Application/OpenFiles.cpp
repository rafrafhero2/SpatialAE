#include "Application/OpenFiles.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QLoggingCategory>
#include <QtCore/QTimer>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>

#include <qt_windows.h>

Q_LOGGING_CATEGORY(lcOpenFiles, "spatialae.openfiles")

namespace spatialae::app {

namespace {
constexpr qint64 kMaxMessage = 64 * 1024;
constexpr qsizetype kMaxFiles = 50;
constexpr int kTimeoutMs = 2000;
} // namespace

OpenFiles::OpenFiles(QObject *parent) : QObject(parent), m_server(new QLocalServer(this))
{
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(kTimeoutMs, socket, [socket] { socket->abort(); }); // one that says nothing
            // One line of JSON: ["C:/a.spae", ...]; answered with "ok".
            const auto read = [this, socket] {
                if (!socket->canReadLine()) {
                    if (socket->bytesAvailable() > kMaxMessage)
                        socket->abort();
                    return;
                }
                const QJsonDocument json = QJsonDocument::fromJson(socket->readLine(kMaxMessage));
                QStringList files;
                for (const QJsonValue &v : json.array())
                    if (v.isString() && files.size() < kMaxFiles)
                        files << v.toString();
                socket->write("ok\n");
                socket->flush();
                socket->disconnectFromServer();
                if (!files.isEmpty()) {
                    qCInfo(lcOpenFiles, "%d file(s) from another start", static_cast<int>(files.size()));
                    emit received(files);
                }
            };
            connect(socket, &QLocalSocket::readyRead, this, read);
            if (socket->bytesAvailable() > 0)
                read();
        }
    });
}

QString OpenFiles::defaultName()
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return QStringLiteral("SpatialAe.OpenFiles.%1").arg(session);
}

bool OpenFiles::sendToRunning(const QStringList &files, const QString &name)
{
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(500))
        return false;
    AllowSetForegroundWindow(ASFW_ANY); // it comes to the front with them
    socket.write(QJsonDocument(QJsonArray::fromStringList(files)).toJson(QJsonDocument::Compact) + '\n');
    if (!socket.waitForBytesWritten(kTimeoutMs))
        return false;
    while (!socket.canReadLine())
        if (!socket.waitForReadyRead(kTimeoutMs))
            return false;
    return socket.readLine().trimmed() == "ok";
}

bool OpenFiles::listen(const QString &name)
{
    // Two servers may share a pipe name on Windows: asked first.
    QLocalSocket probe;
    probe.connectToServer(name);
    if (probe.waitForConnected(200))
        return false;
    if (m_server->listen(name))
        return true;
    qCWarning(lcOpenFiles).noquote() << "files opened from Explorer will start another SpatialAe:" << m_server->errorString();
    return false;
}

} // namespace spatialae::app
