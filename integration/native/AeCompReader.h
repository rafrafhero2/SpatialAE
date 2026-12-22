#pragma once

// Reads one After Effects composition through the SpatialAe Bridge
// (ae.readComp, docs/ipc-protocol.md).
//
// A large comp arrives in pages; this class requests them one after another
// and joins them. Every page after the first names the comp by id, so the
// read stays on the same comp when the user activates another one meanwhile.
// When the comp's layer count changes between pages (the user added or
// deleted a layer), the read starts over, at most kMaxAttempts times.
//
// Never blocks: results arrive through signals on the owning thread.

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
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

class AeCompReader final : public QObject
{
    Q_OBJECT

public:
    static constexpr int kMaxAttempts = 3;
    static constexpr int kPageTimeoutMs = 10000;
    static constexpr int kMaxPages = 10000;

    explicit AeCompReader(AeRouter *router, QObject *parent = nullptr);

    // Starts reading `compId` (0: the active comp). Cancels a read in progress.
    void read(qint64 compId = 0);
    // Drops a read in progress; no signal follows for it.
    void cancel();
    [[nodiscard]] bool busy() const { return m_busy; }

signals:
    // {"comp": {...}, "layers": [...], "pages": n, "readMs": AE time in ms,
    //  "elapsedMs": wall time}: ready for spatialae::sync::parseAeComp.
    void finished(const QJsonObject &data);
    // `code`: the protocol error name ("not_found", "host_busy", "timeout",
    // ...) or "inconsistent" when the comp kept changing during the read.
    void failed(const QString &code, const QString &message);

private:
    void requestPage(int startIndex);
    void onPage(quint64 generation, const ipc::Message &response);
    void fail(const QString &code, const QString &message);
    void restart(const QString &why);

    QPointer<AeRouter> m_router;
    quint64 m_generation = 0;
    bool m_busy = false;
    qint64 m_requestedComp = 0;
    qint64 m_compId = 0; // fixed after the first page
    int m_attempt = 0;
    int m_pages = 0;
    double m_readMs = 0.0;
    QJsonObject m_comp;
    QJsonArray m_layers;
    QElapsedTimer m_clock;
};

// Protocol JSON -> Qt JSON (numbers stay doubles; non-finite numbers cannot
// occur, the protocol parser rejects them).
QJsonValue toQJsonValue(const ipc::Json &value);

} // namespace spatialae::ae
