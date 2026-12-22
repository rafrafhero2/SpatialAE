#include "AeCompWatcher.h"

#include "AeCompReader.h"
#include "AeLink.h"
#include "AeRouter.h"
#include "Protocol.h"

#include <QtCore/QJsonArray>
#include <QtCore/QLoggingCategory>

#include <algorithm>

namespace spatialae::ae {

Q_LOGGING_CATEGORY(lcAeSync, "spatialae.sync")

namespace {

QString method(std::string_view m)
{
    return QString::fromLatin1(m.data(), static_cast<qsizetype>(m.size()));
}

} // namespace

AeCompWatcher::AeCompWatcher(AeRouter *router, KnownProvider known, QObject *parent)
    : QObject(parent), m_router(router), m_known(std::move(known))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &AeCompWatcher::poll);
    if (m_router)
        connect(m_router, &AeRouter::changed, this, [this] {
            ++m_generation; // another adapter or a reconnection: start over
            m_inFlight = false;
            if (canPoll())
                schedule(0);
        });
}

bool AeCompWatcher::canPoll() const
{
    return m_enabled && !m_paused && m_router && m_router->canRequest(method(ipc::method::kCompState));
}

void AeCompWatcher::setEnabled(bool enabled)
{
    m_enabled = enabled;
    ++m_generation;
    m_inFlight = false;
    if (canPoll())
        schedule(0);
    else
        m_timer.stop();
}

void AeCompWatcher::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    ++m_generation;
    m_inFlight = false;
    if (canPoll())
        schedule(m_interval);
    else
        m_timer.stop();
}

void AeCompWatcher::knownChanged()
{
    ++m_generation;
    m_inFlight = false;
    if (canPoll() && !m_timer.isActive())
        schedule(m_interval);
}

void AeCompWatcher::pollSoon()
{
    if (canPoll())
        schedule(0);
}

void AeCompWatcher::schedule(int ms)
{
    m_timer.start(std::max(0, ms));
}

void AeCompWatcher::settle(double aeMs)
{
    m_lastAeMs = aeMs;
    m_interval = std::clamp(static_cast<int>(aeMs * kLoadFactor), kMinIntervalMs, kMaxIntervalMs);
}

void AeCompWatcher::poll()
{
    if (!canPoll() || m_inFlight)
        return;
    const sync::AeCompSnapshot *known = m_known ? m_known() : nullptr;
    ipc::Json params(ipc::Json::Object{});
    if (known)
        params.set("compId", static_cast<std::int64_t>(known->comp.id));
    m_inFlight = true;
    ++m_polls;
    const quint64 generation = m_generation;
    m_router->request(
        method(ipc::method::kCompState), std::move(params), this,
        [this, generation](const ipc::Message &response, qint64) { onState(generation, response); }, kTimeoutMs);
}

void AeCompWatcher::onState(quint64 generation, const ipc::Message &response)
{
    if (generation != m_generation)
        return; // paused, reconnected or re-read meanwhile; a new poll is scheduled
    m_inFlight = false;
    if (response.isError()) {
        const QString code = QString::fromLatin1(ipc::errorCodeName(*response.errorCode).data());
        // After Effects is rendering or showing a dialog: ask less often.
        if (code == QLatin1String("host_busy") || code == QLatin1String("timeout"))
            m_interval = std::min(m_interval * 2, kMaxIntervalMs);
        emit failed(code, QString::fromStdString(response.errorMessage));
        if (canPoll())
            schedule(m_interval);
        return;
    }
    const sync::AeCompStateParse parsed =
        sync::parseAeCompState(toQJsonValue(response.result).toObject());
    if (!parsed.state) {
        qCWarning(lcAeSync, "ae.compState answer rejected: %s", qUtf8Printable(parsed.error));
        emit failed(QStringLiteral("invalid_message"), parsed.error);
        if (canPoll())
            schedule(kMaxIntervalMs);
        return;
    }
    const sync::AeCompState &state = *parsed.state;
    settle(state.readMs);
    const sync::AeCompSnapshot *known = m_known ? m_known() : nullptr;
    sync::AeSyncPlan plan;
    if (!known) {
        plan.action = state.hasComp ? sync::AeSyncAction::ReadAll : sync::AeSyncAction::None;
        plan.compId = state.compId;
        plan.reason = QStringLiteral("nothing read yet");
    } else {
        plan = sync::planSync(*known, state);
    }
    emit stateRead(state, plan);
    if (generation != m_generation)
        return; // a handler of stateRead started a read

    switch (plan.action) {
    case sync::AeSyncAction::ReadLayers: {
        ipc::Json::Array list;
        for (const qint64 id : plan.layerIds)
            list.emplace_back(static_cast<std::int64_t>(id));
        ipc::Json params(ipc::Json::Object{});
        params.set("compId", static_cast<std::int64_t>(state.compId));
        params.set("layerIds", ipc::Json(std::move(list)));
        m_inFlight = true;
        ++m_partialReads;
        qCDebug(lcAeSync, "reading %d changed layers: %s", static_cast<int>(plan.layerIds.size()),
                qUtf8Printable(plan.reason));
        m_router->request(
            method(ipc::method::kReadComp), std::move(params), this,
            [this, generation, state](const ipc::Message &r, qint64) { onLayers(generation, state, r); },
            kTimeoutMs);
        return;
    }
    case sync::AeSyncAction::ReadAll:
        emit fullReadNeeded(plan.compId, plan.reason);
        break;
    default:
        break;
    }
    if (canPoll() && !m_inFlight)
        schedule(m_interval);
}

void AeCompWatcher::onLayers(quint64 generation, const sync::AeCompState &state, const ipc::Message &response)
{
    if (generation != m_generation)
        return;
    m_inFlight = false;
    const sync::AeCompSnapshot *known = m_known ? m_known() : nullptr;
    if (response.isError() || !known) {
        const QString code = response.isError()
                                 ? QString::fromLatin1(ipc::errorCodeName(*response.errorCode).data())
                                 : QStringLiteral("invalid_message");
        if (code == QLatin1String("not_found"))
            emit fullReadNeeded(0, QStringLiteral("the composition went away during the read"));
        else
            emit failed(code, QString::fromStdString(response.errorMessage));
    } else {
        const QJsonObject page = toQJsonValue(response.result).toObject();
        const sync::AeMergeResult merged = sync::mergeLayerRead(*known, state, page);
        if (!merged.error.isEmpty()) {
            emit fullReadNeeded(state.compId, merged.error);
        } else {
            QJsonObject data = merged.data;
            data.insert(QStringLiteral("readMs"), page.value(QStringLiteral("readMs")).toDouble());
            data.insert(QStringLiteral("partial"), true);
            emit updated(data, QStringLiteral("%1 layer%2 read")
                                   .arg(page.value(QStringLiteral("layers")).toArray().size())
                                   .arg(page.value(QStringLiteral("layers")).toArray().size() == 1
                                            ? QString()
                                            : QStringLiteral("s")));
        }
    }
    // A change was just seen: look again soon, the user may still be editing.
    if (canPoll() && !m_inFlight)
        schedule(kMinIntervalMs);
}

} // namespace spatialae::ae
