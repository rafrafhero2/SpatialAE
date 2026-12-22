#pragma once

// Chooses which After Effects adapter answers a request (docs/sync.md,
// "Adapters").
//
// Both adapters speak the same protocol with the same methods and data:
// - the native AEGP Bridge (primary): reads, writes, change detection;
// - the CEP panel (fallback): what the AEGP API cannot do (AE's active
//   camera) and read-only reading when the Bridge is not loaded.
// Each lists its methods in its hello. A request goes to the Bridge when it
// is connected and lists the method, else to the panel when it does, else it
// fails with `disconnected`. Nothing above this class knows which adapter
// answered, except through source() for display.

#include "AeLink.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>

namespace spatialae::ae {

class AeRouter final : public QObject
{
    Q_OBJECT

public:
    // Either link may be null.
    AeRouter(AeLink *native, AeLink *cep, QObject *parent = nullptr);

    [[nodiscard]] AeLink *native() const { return m_native.data(); }
    [[nodiscard]] AeLink *cep() const { return m_cep.data(); }

    // The link that answers `method` now, or null.
    [[nodiscard]] AeLink *linkFor(const QString &method) const;
    [[nodiscard]] bool canRequest(const QString &method) const { return linkFor(method) != nullptr; }

    // As AeLink::request, through linkFor(method). Without a link the
    // handler runs later (queued) with a `disconnected` error.
    void request(const QString &method, ipc::Json params, QObject *context, AeLink::ResponseHandler handler,
                 int timeoutMs = static_cast<int>(ipc::kDefaultRequestTimeoutMs));

    // "native", "cep" or "" for the adapter that answers comp reads.
    [[nodiscard]] QString readSource() const;
    // Changes whenever the adapter answering reads changes or reconnects:
    // a new value means a new After Effects session may be on the other end.
    [[nodiscard]] quint64 readEpoch() const { return m_epoch; }

signals:
    // Either link's state changed.
    void changed();

private:
    void onLinkChanged();

    QPointer<AeLink> m_native;
    QPointer<AeLink> m_cep;
    QString m_epochKey;
    quint64 m_epoch = 0;
};

} // namespace spatialae::ae
