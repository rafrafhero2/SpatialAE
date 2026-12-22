#pragma once

// Connection state machines for the SpatialAe <-> After Effects protocol.
//
// Pure logic: no I/O, no threads, no clock. The caller feeds received
// messages and the current time (milliseconds, any monotonic origin) and
// sends what the session returns. Both the pipe transport and the unit tests
// drive these classes.

#include "Protocol.h"

#include <functional>
#include <map>
#include <set>

namespace spatialae::ipc {

// What the transport must do after a session call.
struct SessionOutput
{
    std::vector<Message> send;      // in order
    bool close = false;             // close the connection after sending
    std::string closeReason;
};

// ---------------------------------------------------------------------------
// Server (the AEGP plug-in)
// ---------------------------------------------------------------------------

struct ServerConfig
{
    Json serverInfo;  // {"name", "version", "pid"}
    Json hostInfo;    // {"application", "version", ...}
    // Methods the server application handles itself (forwarded via
    // ServerSession::takeForwarded). Built-in: hello, ping, test.echo, goodbye.
    std::set<std::string, std::less<>> applicationMethods;
    // Returns an empty string to accept the client described by the hello
    // params, or the reason for rejecting it.
    std::function<std::string(const Json &helloParams)> validateClient;
    std::int64_t handshakeTimeoutMs = kHandshakeTimeoutMs;
    std::int64_t silenceTimeoutMs = kServerSilenceTimeoutMs;
};

class ServerSession
{
public:
    enum class State { AwaitingHello, Connected, Closed };

    explicit ServerSession(ServerConfig config);

    void begin(std::int64_t nowMs);
    SessionOutput onMessage(const Message &message, std::int64_t nowMs);
    SessionOutput onDecodeError(const DecodeResult &error, std::int64_t nowMs);
    SessionOutput tick(std::int64_t nowMs);
    // Sends goodbye and closes (server shutting down).
    SessionOutput shutdown(std::string reason);

    // Responses for forwarded requests (any thread may build them; the
    // transport sends them).
    Message makeResponse(std::int64_t replyTo, Json result);
    Message makeError(std::int64_t replyTo, ErrorCode code, std::string message);

    // Requests for applicationMethods received since the last call.
    std::vector<Message> takeForwarded();

    [[nodiscard]] State state() const { return m_state; }
    [[nodiscard]] const Json &clientInfo() const { return m_clientInfo; }
    [[nodiscard]] int negotiatedVersion() const { return m_version; }

private:
    std::int64_t nextId() { return ++m_lastId; }
    SessionOutput handleHello(const Message &m);

    ServerConfig m_config;
    State m_state = State::Closed;
    std::int64_t m_begunAt = 0;
    std::int64_t m_lastReceived = 0;
    std::int64_t m_lastId = 0;
    std::int64_t m_lastPeerId = 0;
    int m_version = 0;
    Json m_clientInfo;
    std::vector<Message> m_forwarded;
};

// ---------------------------------------------------------------------------
// Client (the SpatialAe application)
// ---------------------------------------------------------------------------

struct ClientConfig
{
    Json clientInfo; // {"name", "version", "pid"}
    // Returns an empty string to accept the server described by the hello
    // result, or the reason for rejecting it.
    std::function<std::string(const Json &helloResult)> validateServer;
    std::int64_t heartbeatIntervalMs = kHeartbeatIntervalMs;
    std::int64_t silenceTimeoutMs = kClientSilenceTimeoutMs;
    std::int64_t handshakeTimeoutMs = kHandshakeTimeoutMs;
};

// The end of a request: its response, or a local Timeout / Disconnected error.
struct Completion
{
    std::int64_t requestId = 0;
    Message response; // kind Response; errorCode set on failure
    std::int64_t roundTripMs = 0;
};

class ClientSession
{
public:
    enum class State { Idle, Handshaking, Connected, Closed };

    explicit ClientSession(ClientConfig config);

    // A transport connection was opened: returns the hello request to send.
    SessionOutput begin(std::int64_t nowMs);
    SessionOutput onMessage(const Message &message, std::int64_t nowMs);
    SessionOutput onDecodeError(const DecodeResult &error, std::int64_t nowMs);
    // Heartbeats, silence detection and request timeouts.
    SessionOutput tick(std::int64_t nowMs);
    // Sends goodbye and closes.
    SessionOutput shutdown(std::string reason);
    // The transport connection is gone: fails every pending request.
    void connectionLost(std::string reason);

    // Starts a request. Returns its id, or 0 when not connected (a
    // Disconnected completion is queued instead).
    std::int64_t request(std::string_view method, Json params, std::int64_t nowMs, SessionOutput &out,
                         std::int64_t timeoutMs = kDefaultRequestTimeoutMs);

    // Ends a pending request locally (for example: too large to send).
    void failRequest(std::int64_t id, ErrorCode code, std::string message, std::int64_t nowMs);

    // Completed requests since the last call (responses, timeouts, failures).
    std::vector<Completion> takeCompletions();
    // Events received from the server since the last call (except goodbye,
    // which closes the session).
    std::vector<Message> takeEvents();

    [[nodiscard]] State state() const { return m_state; }
    [[nodiscard]] const Json &serverHello() const { return m_serverHello; }
    [[nodiscard]] const std::string &closeReason() const { return m_closeReason; }
    [[nodiscard]] std::int64_t lastRoundTripMs() const { return m_lastPingMs; }

private:
    struct Pending
    {
        std::string method;
        std::int64_t sentAt = 0;
        std::int64_t deadline = 0;
        bool internal = false; // hello / ping
    };

    std::int64_t nextId() { return ++m_lastId; }
    void close(SessionOutput &out, std::string reason);
    void complete(std::int64_t id, Message response, std::int64_t nowMs);

    ClientConfig m_config;
    State m_state = State::Idle;
    std::int64_t m_lastId = 0;
    std::int64_t m_lastReceived = 0;
    std::int64_t m_lastPingSent = 0;
    std::int64_t m_helloId = 0;
    std::int64_t m_lastPingMs = -1;
    std::map<std::int64_t, Pending> m_pending;
    std::vector<Completion> m_completions;
    std::vector<Message> m_events;
    Json m_serverHello;
    std::string m_closeReason;
};

} // namespace spatialae::ipc
