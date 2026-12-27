#include "AeLink.h"

#include "PipeClient.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QMetaObject>

namespace spatialae::ae {

Q_LOGGING_CATEGORY(lcAeLink, "spatialae.ae")

namespace {

AeLink::State toState(ipc::win::LinkState s)
{
    switch (s) {
    case ipc::win::LinkState::Stopped: return AeLink::State::Stopped;
    case ipc::win::LinkState::Searching: return AeLink::State::Searching;
    case ipc::win::LinkState::Handshaking: return AeLink::State::Handshaking;
    case ipc::win::LinkState::Connected: return AeLink::State::Connected;
    }
    return AeLink::State::Stopped;
}

} // namespace

AeLink::AeLink(Options options, QObject *parent) : QObject(parent), m_options(std::move(options))
{
    ipc::win::PipeClientConfig config;
    if (m_options.cepPanel) {
        config.listen = true;
        config.pipeName = ipc::win::cepPipeName();
        if (m_options.requireAfterEffects) {
            config.allowedServerImages = {ipc::win::kCepImage};
            config.requiredAncestorImages = {ipc::win::kServerImage};
        }
    }
    if (!m_options.pipeName.empty())
        config.pipeName = m_options.pipeName;
    if (m_options.requireAfterEffects && !m_options.cepPanel)
        config.allowedServerImages = {ipc::win::kServerImage};

    ipc::Json client(ipc::Json::Object{});
    client.set("name", ipc::kClientName);
    client.set("version", m_options.clientVersion);
    client.set("pid", static_cast<std::int64_t>(QCoreApplication::applicationPid()));
    config.session.clientInfo = client;
    const std::string expectedName = m_options.cepPanel ? ipc::kCepServerName : ipc::kServerName;
    config.session.validateServer = [expectedName](const ipc::Json &hello) -> std::string {
        if (hello["server"]["name"].asString() != expectedName)
            return "unexpected server name \"" + hello["server"]["name"].asString() + "\"";
        return {};
    };
    // Runs on the I/O thread: only flag and post.
    config.notify = [this] { scheduleDelivery(); };
    config.log = [](const std::string &line) { qCInfo(lcAeLink).noquote() << QString::fromStdString(line); };
    m_client = std::make_unique<ipc::win::PipeClient>(std::move(config));
}

AeLink::~AeLink()
{
    stop(QStringLiteral("SpatialAe is closing"));
}

void AeLink::start()
{
    qCInfo(lcAeLink) << "Looking for After Effects";
    m_client->start();
}

void AeLink::stop(const QString &reason)
{
    if (!m_client)
        return;
    m_client->stop(reason.toStdString()); // joins: no notify after this returns
    deliver();
}

bool AeLink::supports(const QString &method) const
{
    if (m_state != State::Connected)
        return false;
    const ipc::Json &methods = m_serverHello["methods"];
    if (!methods.isArray()) {
        // Bridges from before capability lists: the version 1 methods.
        return method == QLatin1String(ipc::method::kProjectInfo.data()) ||
               method == QLatin1String(ipc::method::kReadComp.data()) ||
               method == QLatin1String(ipc::method::kApplyEdits.data());
    }
    const std::string name = method.toStdString();
    for (const ipc::Json &m : methods.asArray())
        if (m.asString() == name)
            return true;
    return false;
}

bool AeLink::supportsEdit(const QString &op) const
{
    if (m_state != State::Connected)
        return false;
    const ipc::Json &edits = m_serverHello["server"]["edits"];
    if (!edits.isArray())
        return false;
    const std::string name = op.toStdString();
    for (const ipc::Json &e : edits.asArray())
        if (e.asString() == name)
            return true;
    return false;
}

QString AeLink::hostDisplayName() const
{
    if (m_state != State::Connected)
        return {};
    const ipc::Json &host = m_serverHello["host"];
    return QStringLiteral("%1 %2").arg(QString::fromStdString(host["application"].asString()),
                                       QString::fromStdString(host["version"].asString()));
}

void AeLink::request(const QString &method, ipc::Json params, QObject *context, ResponseHandler handler,
                     int timeoutMs)
{
    const quint64 token = m_client->request(method.toStdString(), std::move(params), timeoutMs);
    // deliver() only runs from this thread's event loop, so the handler is
    // registered before its completion can be processed.
    m_handlers[token] = {context, context != nullptr, std::move(handler)};
}

void AeLink::scheduleDelivery()
{
    if (!m_deliveryQueued.exchange(true))
        QMetaObject::invokeMethod(this, &AeLink::deliver, Qt::QueuedConnection);
}

void AeLink::deliver()
{
    m_deliveryQueued = false;

    const ipc::win::LinkStatus status = m_client->status();
    const State state = toState(status.state);
    const QString detail = QString::fromStdString(status.detail);
    if (state != m_state || detail != m_detail || status.connections != m_connections) {
        m_state = state;
        m_detail = detail;
        m_serverHello = status.serverHello;
        m_connections = status.connections;
        if (m_state == State::Connected) {
            qCInfo(lcAeLink).noquote() << "Connected to" << hostDisplayName() << "| connection" << m_connections;
        } else if (!m_detail.isEmpty()) {
            qCInfo(lcAeLink).noquote() << "Not connected:" << m_detail;
        }
        emit stateChanged();
    }
    if (status.lastRoundTripMs != m_roundTripMs) {
        m_roundTripMs = status.lastRoundTripMs;
        emit roundTripChanged();
    }

    for (const ipc::Message &event : m_client->takeEvents())
        qCInfo(lcAeLink).noquote() << "Event from After Effects:" << QString::fromStdString(event.method);

    for (ipc::win::ClientCompletion &c : m_client->takeCompletions()) {
        const auto it = m_handlers.find(c.token);
        if (it == m_handlers.end())
            continue;
        PendingHandler pending = std::move(it->second);
        m_handlers.erase(it);
        if (pending.handler && (!pending.hasContext || pending.context))
            pending.handler(c.response, c.roundTripMs);
    }
}

} // namespace spatialae::ae
