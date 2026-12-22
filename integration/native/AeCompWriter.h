#pragma once

// Sends one edit transaction to After Effects through the SpatialAe Bridge
// (ae.applyEdits, docs/ipc-protocol.md) and reports its answer.
//
// The answer says what the Bridge wrote and read back. It is not the last
// word: the caller reads the comp again and compares (AeEditSession::verify),
// because a successful response is not proof of the project's state. After a
// timeout or a lost connection the transaction may or may not have run;
// `failed` then carries code "timeout" / "disconnected" and the caller must
// read the comp to find out.
//
// Never blocks: results arrive through signals on the owning thread.

#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>

namespace spatialae::ipc {
class Json;
struct Message;
} // namespace spatialae::ipc

namespace spatialae::ae {

class AeRouter;

class AeCompWriter final : public QObject
{
    Q_OBJECT

public:
    // Writing many keyframes can take After Effects longer than a read page.
    static constexpr int kTimeoutMs = 20000;

    explicit AeCompWriter(AeRouter *router, QObject *parent = nullptr);

    // Sends ae.applyEdits with `params` (AeEditSession::plan). One at a time:
    // returns false (and sends nothing) while a transaction is in flight or
    // when no adapter writes (only the native Bridge does; CEP is read-only).
    bool apply(const QJsonObject &params);
    [[nodiscard]] bool busy() const { return m_busy; }

signals:
    // {"applied", "results", "verified", "undoLabel", "writeMs"}.
    void finished(const QJsonObject &result);
    // `code`: the protocol error name: "conflict" and "rejected" (nothing was
    // written), "host_busy" (not run), "host_error" (possibly partly
    // written), "timeout" / "disconnected" (unknown), "invalid_params".
    void failed(const QString &code, const QString &message);

private:
    void onResponse(quint64 generation, const ipc::Message &response);

    QPointer<AeRouter> m_router;
    quint64 m_generation = 0;
    bool m_busy = false;
};

// Qt JSON -> protocol JSON.
ipc::Json fromQJsonValue(const QJsonValue &value);

} // namespace spatialae::ae
