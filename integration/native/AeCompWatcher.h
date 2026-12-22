#pragma once

// Notices changes made in After Effects and brings SpatialAe's read of the
// comp up to date by reading only what changed (docs/sync.md).
//
// After Effects has no change notification. The watcher polls ae.compState
// (one fingerprint per layer) on a timer, compares with the comp SpatialAe last
// read (sync::planSync), reads the changed layers (ae.readComp "layerIds")
// and merges them (sync::mergeLayerRead). The poll interval adapts so that
// answering takes at most about 5 % of AE's main thread: 20 times the time
// AE needed for the last answer, at least kMinIntervalMs; host_busy doubles
// it up to kMaxIntervalMs.
//
// The watcher never writes. It is paused while SpatialAe reads or commits, and
// every answer is checked against a generation number, so an answer about
// an older read is ignored.

#include "Sync/AeSync.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>

#include <functional>

namespace spatialae::ipc {
struct Message;
}

namespace spatialae::ae {

class AeRouter;

class AeCompWatcher final : public QObject
{
    Q_OBJECT

public:
    static constexpr int kMinIntervalMs = 250;
    static constexpr int kMaxIntervalMs = 5000;
    static constexpr int kLoadFactor = 20; // interval = 20 x AE time: <= 5 % of its main thread
    static constexpr int kTimeoutMs = 10000;

    // `known` returns SpatialAe's last read of the comp (null before any).
    using KnownProvider = std::function<const sync::AeCompSnapshot *()>;
    AeCompWatcher(AeRouter *router, KnownProvider known, QObject *parent = nullptr);

    // Starts or stops polling (it also stops while no adapter answers
    // ae.compState).
    void setEnabled(bool enabled);
    [[nodiscard]] bool enabled() const { return m_enabled; }
    // Paused: no requests; answers in flight are dropped.
    void setPaused(bool paused);
    [[nodiscard]] bool paused() const { return m_paused; }
    // SpatialAe read the comp again (or changed what it knows): answers to
    // requests made before are dropped.
    void knownChanged();
    // Polls at once instead of waiting for the timer.
    void pollSoon();

    [[nodiscard]] int intervalMs() const { return m_interval; }
    [[nodiscard]] double lastAeMs() const { return m_lastAeMs; }
    [[nodiscard]] qint64 polls() const { return m_polls; }
    [[nodiscard]] qint64 partialReads() const { return m_partialReads; }

signals:
    // Every ae.compState answer (for the active comp, the project, ...).
    void stateRead(const spatialae::sync::AeCompState &state, const spatialae::sync::AeSyncPlan &plan);
    // The changed layers were read and merged: `data` is the whole comp,
    // ready for sync::parseAeComp, as if it had been read in full.
    void updated(const QJsonObject &data, const QString &reason);
    // SpatialAe should read the whole comp (many changes, another comp, or a
    // partial read that did not fit).
    void fullReadNeeded(qint64 compId, const QString &reason);
    // A poll or partial read failed (`code` as in the protocol).
    void failed(const QString &code, const QString &message);

private:
    void schedule(int ms);
    void poll();
    void onState(quint64 generation, const ipc::Message &response);
    void onLayers(quint64 generation, const sync::AeCompState &state, const ipc::Message &response);
    void settle(double aeMs);
    [[nodiscard]] bool canPoll() const;

    QPointer<AeRouter> m_router;
    KnownProvider m_known;
    QTimer m_timer;
    bool m_enabled = false;
    bool m_paused = false;
    bool m_inFlight = false;
    quint64 m_generation = 0;
    int m_interval = kMinIntervalMs;
    double m_lastAeMs = 0.0;
    qint64 m_polls = 0;
    qint64 m_partialReads = 0;
};

} // namespace spatialae::ae
