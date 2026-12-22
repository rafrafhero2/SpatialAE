#include "Session.h"

#include <algorithm>

namespace spatialae::ipc {

namespace {

// Picks the highest version both sides support, or 0.
int negotiate(const Json &params)
{
    const auto lo = params["minVersion"].asInteger(0, 1000000);
    const auto hi = params["maxVersion"].asInteger(0, 1000000);
    if (!lo || !hi || *lo > *hi)
        return 0;
    const std::int64_t best = std::min<std::int64_t>(*hi, kProtocolVersion);
    return best >= std::max<std::int64_t>(*lo, kMinProtocolVersion) ? static_cast<int>(best) : 0;
}

} // namespace

// ===========================================================================
// ServerSession
// ===========================================================================

ServerSession::ServerSession(ServerConfig config) : m_config(std::move(config)) {}

void ServerSession::begin(std::int64_t nowMs)
{
    m_state = State::AwaitingHello;
    m_begunAt = nowMs;
    m_lastReceived = nowMs;
    m_lastId = 0;
    m_lastPeerId = 0;
    m_version = 0;
    m_clientInfo = Json();
    m_forwarded.clear();
}

Message ServerSession::makeResponse(std::int64_t replyTo, Json result)
{
    return Message::response(nextId(), replyTo, std::move(result));
}

Message ServerSession::makeError(std::int64_t replyTo, ErrorCode code, std::string message)
{
    return Message::error(nextId(), replyTo, code, std::move(message));
}

std::vector<Message> ServerSession::takeForwarded()
{
    std::vector<Message> out;
    out.swap(m_forwarded);
    return out;
}

SessionOutput ServerSession::handleHello(const Message &m)
{
    SessionOutput out;
    const Json &p = m.params;
    if (p["protocol"].asString() != kProtocolName) {
        out.send.push_back(makeError(m.id, ErrorCode::IdentityRejected,
                                     "expected protocol \"" + std::string(kProtocolName) + "\""));
        out.close = true;
        out.closeReason = "client spoke another protocol";
        return out;
    }
    const int version = negotiate(p);
    if (version == 0) {
        out.send.push_back(makeError(m.id, ErrorCode::UnsupportedVersion,
                                     "no common protocol version (server supports " +
                                         std::to_string(kMinProtocolVersion) + "-" + std::to_string(kProtocolVersion) +
                                         ")"));
        out.close = true;
        out.closeReason = "no common protocol version";
        return out;
    }
    const Json &client = p["client"];
    if (!client["name"].isString() || !client["version"].isString() || !client["pid"].asInteger(1, 0xFFFFFFFF)) {
        out.send.push_back(makeError(m.id, ErrorCode::InvalidParams,
                                     "hello needs client {\"name\": string, \"version\": string, \"pid\": integer}"));
        out.close = true;
        out.closeReason = "malformed hello";
        return out;
    }
    if (m_config.validateClient) {
        const std::string reason = m_config.validateClient(p);
        if (!reason.empty()) {
            out.send.push_back(makeError(m.id, ErrorCode::IdentityRejected, reason));
            out.close = true;
            out.closeReason = "client rejected: " + reason;
            return out;
        }
    }
    m_version = version;
    m_clientInfo = client;
    m_state = State::Connected;
    Json result(Json::Object{});
    result.set("protocol", std::string(kProtocolName));
    result.set("protocolVersion", version);
    result.set("server", m_config.serverInfo);
    result.set("host", m_config.hostInfo);
    Json timing(Json::Object{});
    timing.set("heartbeatIntervalMs", kHeartbeatIntervalMs);
    timing.set("serverSilenceTimeoutMs", m_config.silenceTimeoutMs);
    timing.set("hostDispatchTimeoutMs", kHostDispatchTimeoutMs);
    result.set("timing", timing);
    // Every method this server answers, so a client can route by capability.
    Json::Array methods{Json(method::kPing), Json(method::kEcho)};
    for (const std::string &name : m_config.applicationMethods)
        methods.emplace_back(name);
    result.set("methods", Json(std::move(methods)));
    out.send.push_back(makeResponse(m.id, result));
    return out;
}

SessionOutput ServerSession::onMessage(const Message &m, std::int64_t nowMs)
{
    SessionOutput out;
    if (m_state == State::Closed)
        return out;
    m_lastReceived = nowMs;
    if (m.id <= m_lastPeerId) {
        if (m.kind == MessageKind::Request)
            out.send.push_back(makeError(m.id, ErrorCode::InvalidMessage, "message ids must increase"));
        return out;
    }
    m_lastPeerId = m.id;

    if (m.kind == MessageKind::Event) {
        if (m.method == method::kGoodbye) {
            out.close = true;
            out.closeReason = "client said goodbye: " + m.params["reason"].asString();
            m_state = State::Closed;
        }
        return out; // other events are ignored in version 1
    }
    if (m.kind == MessageKind::Response)
        return out; // the server sends no requests in version 1

    if (m.method == method::kHello) {
        if (m_state == State::Connected) {
            out.send.push_back(makeError(m.id, ErrorCode::AlreadyConnected, "hello was already accepted"));
            return out;
        }
        out = handleHello(m);
        if (out.close)
            m_state = State::Closed;
        return out;
    }
    if (m_state != State::Connected) {
        out.send.push_back(makeError(m.id, ErrorCode::HandshakeRequired, "send hello first"));
        out.close = true;
        out.closeReason = "request before hello";
        m_state = State::Closed;
        return out;
    }
    if (m.method == method::kPing) {
        Json r(Json::Object{});
        r.set("serverTimeMs", nowMs);
        out.send.push_back(makeResponse(m.id, r));
    } else if (m.method == method::kEcho) {
        out.send.push_back(makeResponse(m.id, m.params));
    } else if (m_config.applicationMethods.count(m.method)) {
        m_forwarded.push_back(m);
    } else {
        out.send.push_back(makeError(m.id, ErrorCode::UnknownMethod, "unknown method \"" + m.method + "\""));
    }
    return out;
}

SessionOutput ServerSession::onDecodeError(const DecodeResult &error, std::int64_t nowMs)
{
    SessionOutput out;
    m_lastReceived = nowMs;
    if (error.requestId > 0)
        out.send.push_back(makeError(error.requestId, error.errorCode, error.error));
    // A frame that is not JSON or not an object means the peer is not
    // speaking this protocol: close. Schema errors with a readable id are
    // answered and the connection stays.
    if (error.errorCode == ErrorCode::InvalidJson || error.errorCode == ErrorCode::InvalidFrame ||
        error.requestId == 0 || m_state != State::Connected) {
        out.close = true;
        out.closeReason = "invalid message: " + error.error;
        m_state = State::Closed;
    }
    return out;
}

SessionOutput ServerSession::tick(std::int64_t nowMs)
{
    SessionOutput out;
    if (m_state == State::AwaitingHello && nowMs - m_begunAt > m_config.handshakeTimeoutMs) {
        out.close = true;
        out.closeReason = "no hello within " + std::to_string(m_config.handshakeTimeoutMs) + " ms";
        m_state = State::Closed;
    } else if (m_state == State::Connected && nowMs - m_lastReceived > m_config.silenceTimeoutMs) {
        out.close = true;
        out.closeReason = "client silent for " + std::to_string(nowMs - m_lastReceived) + " ms";
        m_state = State::Closed;
    }
    return out;
}

SessionOutput ServerSession::shutdown(std::string reason)
{
    SessionOutput out;
    if (m_state == State::Connected) {
        Json p(Json::Object{});
        p.set("reason", reason);
        out.send.push_back(Message::event(nextId(), method::kGoodbye, p));
    }
    out.close = true;
    out.closeReason = std::move(reason);
    m_state = State::Closed;
    return out;
}

// ===========================================================================
// ClientSession
// ===========================================================================

ClientSession::ClientSession(ClientConfig config) : m_config(std::move(config)) {}

SessionOutput ClientSession::begin(std::int64_t nowMs)
{
    SessionOutput out;
    m_state = State::Handshaking;
    m_lastId = 0;
    m_lastReceived = nowMs;
    m_lastPingSent = nowMs;
    m_lastPingMs = -1;
    m_serverHello = Json();
    m_closeReason.clear();
    m_pending.clear();

    Json p(Json::Object{});
    p.set("protocol", std::string(kProtocolName));
    p.set("minVersion", kMinProtocolVersion);
    p.set("maxVersion", kProtocolVersion);
    p.set("client", m_config.clientInfo);
    m_helloId = nextId();
    m_pending[m_helloId] = {std::string(method::kHello), nowMs, nowMs + m_config.handshakeTimeoutMs, true};
    out.send.push_back(Message::request(m_helloId, method::kHello, p));
    return out;
}

void ClientSession::complete(std::int64_t id, Message response, std::int64_t nowMs)
{
    const auto it = m_pending.find(id);
    if (it == m_pending.end())
        return;
    if (!it->second.internal) {
        Completion c;
        c.requestId = id;
        c.roundTripMs = nowMs - it->second.sentAt;
        c.response = std::move(response);
        m_completions.push_back(std::move(c));
    }
    m_pending.erase(it);
}

void ClientSession::close(SessionOutput &out, std::string reason)
{
    out.close = true;
    out.closeReason = reason;
    connectionLost(std::move(reason));
}

void ClientSession::connectionLost(std::string reason)
{
    if (m_state == State::Closed)
        return;
    m_state = State::Closed;
    m_closeReason = reason;
    for (auto &[id, p] : m_pending) {
        if (p.internal)
            continue;
        Completion c;
        c.requestId = id;
        c.response = Message::error(0, id, ErrorCode::Disconnected, "connection closed: " + reason);
        m_completions.push_back(std::move(c));
    }
    m_pending.clear();
}

SessionOutput ClientSession::onMessage(const Message &m, std::int64_t nowMs)
{
    SessionOutput out;
    if (m_state != State::Handshaking && m_state != State::Connected)
        return out;
    m_lastReceived = nowMs;

    if (m.kind == MessageKind::Event) {
        if (m.method == method::kGoodbye)
            close(out, "server said goodbye: " + m.params["reason"].asString());
        else
            m_events.push_back(m);
        return out;
    }
    if (m.kind == MessageKind::Request) {
        // Version 1 servers send no requests: answer so the peer is not left waiting.
        out.send.push_back(Message::error(nextId(), m.id, ErrorCode::UnknownMethod, "the client handles no requests"));
        return out;
    }

    if (m.replyTo == m_helloId && m_state == State::Handshaking) {
        m_pending.erase(m_helloId);
        if (m.isError()) {
            close(out, "handshake refused: " + std::string(errorCodeName(*m.errorCode)) + ": " + m.errorMessage);
            return out;
        }
        const Json &r = m.result;
        const auto version = r["protocolVersion"].asInteger(kMinProtocolVersion, kProtocolVersion);
        if (r["protocol"].asString() != kProtocolName || !version) {
            close(out, "server answered hello with an unsupported protocol");
            return out;
        }
        if (m_config.validateServer) {
            const std::string reason = m_config.validateServer(r);
            if (!reason.empty()) {
                close(out, "server rejected: " + reason);
                return out;
            }
        }
        m_serverHello = r;
        m_state = State::Connected;
        return out;
    }
    const auto it = m_pending.find(m.replyTo);
    if (it != m_pending.end() && it->second.method == method::kPing && it->second.internal)
        m_lastPingMs = nowMs - it->second.sentAt;
    complete(m.replyTo, m, nowMs); // late responses (after a timeout) are ignored here
    return out;
}

SessionOutput ClientSession::onDecodeError(const DecodeResult &error, std::int64_t)
{
    SessionOutput out;
    close(out, "invalid message from server: " + error.error);
    return out;
}

SessionOutput ClientSession::tick(std::int64_t nowMs)
{
    SessionOutput out;
    if (m_state != State::Handshaking && m_state != State::Connected)
        return out;

    // Request timeouts.
    std::vector<std::int64_t> expired;
    for (const auto &[id, p] : m_pending) {
        if (nowMs >= p.deadline)
            expired.push_back(id);
    }
    for (const std::int64_t id : expired) {
        if (id == m_helloId && m_state == State::Handshaking) {
            close(out, "no hello response within " + std::to_string(m_config.handshakeTimeoutMs) + " ms");
            return out;
        }
        const Pending p = m_pending[id];
        complete(id,
                 Message::error(0, id, ErrorCode::Timeout,
                                p.method + ": no response within " + std::to_string(p.deadline - p.sentAt) + " ms"),
                 nowMs);
    }

    if (m_state != State::Connected)
        return out;
    if (nowMs - m_lastReceived > m_config.silenceTimeoutMs) {
        close(out, "server silent for " + std::to_string(nowMs - m_lastReceived) + " ms");
        return out;
    }
    if (nowMs - m_lastPingSent >= m_config.heartbeatIntervalMs) {
        m_lastPingSent = nowMs;
        const std::int64_t id = nextId();
        m_pending[id] = {std::string(method::kPing), nowMs, nowMs + m_config.silenceTimeoutMs, true};
        out.send.push_back(Message::request(id, method::kPing));
    }
    return out;
}

SessionOutput ClientSession::shutdown(std::string reason)
{
    SessionOutput out;
    if (m_state == State::Connected || m_state == State::Handshaking) {
        Json p(Json::Object{});
        p.set("reason", reason);
        out.send.push_back(Message::event(nextId(), method::kGoodbye, p));
    }
    close(out, std::move(reason));
    return out;
}

std::int64_t ClientSession::request(std::string_view method, Json params, std::int64_t nowMs, SessionOutput &out,
                                    std::int64_t timeoutMs)
{
    if (m_state != State::Connected) {
        Completion c;
        c.response = Message::error(0, 0, ErrorCode::Disconnected, "not connected to After Effects");
        m_completions.push_back(std::move(c));
        return 0;
    }
    const std::int64_t id = nextId();
    m_pending[id] = {std::string(method), nowMs, nowMs + timeoutMs, false};
    out.send.push_back(Message::request(id, method, std::move(params)));
    return id;
}

void ClientSession::failRequest(std::int64_t id, ErrorCode code, std::string message, std::int64_t nowMs)
{
    complete(id, Message::error(0, id, code, std::move(message)), nowMs);
}

std::vector<Completion> ClientSession::takeCompletions()
{
    std::vector<Completion> out;
    out.swap(m_completions);
    return out;
}

std::vector<Message> ClientSession::takeEvents()
{
    std::vector<Message> out;
    out.swap(m_events);
    return out;
}

} // namespace spatialae::ipc
