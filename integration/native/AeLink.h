#pragma once

// The SpatialAe application's connection to the AEGP plug-in in After Effects.
//
// Wraps the pipe client (integration/transport) for Qt code: state changes
// and responses are delivered on the thread that owns the AeLink (the UI
// thread), never on the I/O thread. Nothing here blocks that thread.

#include "Json.h"
#include "Protocol.h"

#include <QtCore/QLoggingCategory>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace spatialae::ipc::win {
class PipeClient;
}

namespace spatialae::ae {

Q_DECLARE_LOGGING_CATEGORY(lcAeLink)

class AeLink final : public QObject
{
    Q_OBJECT

public:
    enum class State { Stopped, Searching, Handshaking, Connected };
    Q_ENUM(State)

    struct Options
    {
        std::wstring pipeName;            // empty: the default pipe of this logon session
        bool requireAfterEffects = true;  // false only for tests: accept any server executable
        std::string clientVersion;        // sent in hello
        // The CEP panel (docs/ipc-protocol.md, "CEP fallback"): SpatialAe creates
        // the pipe and the panel connects; the peer must be After Effects'
        // CEP engine, and say it is the SpatialAe CEP panel.
        bool cepPanel = false;
    };

    // Which adapter this link talks to.
    [[nodiscard]] bool isCepPanel() const { return m_options.cepPanel; }

    explicit AeLink(Options options, QObject *parent = nullptr);
    ~AeLink() override;

    void start();
    // Says goodbye and waits for the I/O thread (at most a few seconds).
    void stop(const QString &reason);

    [[nodiscard]] State state() const { return m_state; }
    // Why the link is not connected (empty when connected).
    [[nodiscard]] QString detail() const { return m_detail; }
    // "After Effects 26.3.0" when connected, otherwise empty.
    [[nodiscard]] QString hostDisplayName() const;
    [[nodiscard]] const ipc::Json &serverHello() const { return m_serverHello; }
    [[nodiscard]] qint64 roundTripMs() const { return m_roundTripMs; }
    [[nodiscard]] quint64 connectionCount() const { return m_connections; }
    // Connected, and the peer listed `method` in its hello (peers that list
    // nothing answer the version 1 methods).
    [[nodiscard]] bool supports(const QString &method) const;
    // Connected, and the peer listed `op` in its hello as an ae.applyEdits op
    // it has besides the first ones (docs/ipc-protocol.md, "edits").
    [[nodiscard]] bool supportsEdit(const QString &op) const;

    using ResponseHandler = std::function<void(const ipc::Message &response, qint64 roundTripMs)>;

    // Sends a request. `handler` runs exactly once on this object's thread
    // with the response or a local error (timeout / disconnected), unless
    // `context` is destroyed first.
    void request(const QString &method, ipc::Json params, QObject *context, ResponseHandler handler,
                 int timeoutMs = static_cast<int>(ipc::kDefaultRequestTimeoutMs));

signals:
    void stateChanged();
    void roundTripChanged();

private:
    void scheduleDelivery();
    void deliver();

    Options m_options;
    std::unique_ptr<ipc::win::PipeClient> m_client;
    std::atomic<bool> m_deliveryQueued{false};
    struct PendingHandler
    {
        QPointer<QObject> context;
        bool hasContext = false;
        ResponseHandler handler;
    };
    std::map<quint64, PendingHandler> m_handlers;

    State m_state = State::Stopped;
    QString m_detail;
    ipc::Json m_serverHello;
    qint64 m_roundTripMs = -1;
    quint64 m_connections = 0;
};

} // namespace spatialae::ae
