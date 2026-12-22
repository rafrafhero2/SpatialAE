#pragma once

// Client end of the pipe, used by the SpatialAe application.
//
// One I/O thread connects to After Effects, keeps the connection alive
// (heartbeats), reconnects with back-off when it is lost and carries
// requests. Any thread may call request(); results are collected with
// takeCompletions() after the `notify` callback fires.

#include "PipeConnection.h"

#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace spatialae::ipc::win {

struct PipeClientConfig
{
    std::wstring pipeName = defaultPipeName();
    // Executable names the server may have ("AfterFX.exe"). Empty: any (tests).
    std::vector<std::wstring> allowedServerImages;
    ClientConfig session;
    // false: connect to the server's pipe (After Effects' Bridge).
    // true: create `pipeName` and wait for the server to connect to it (the
    // CEP panel, whose JavaScript can only open pipes). The protocol roles
    // stay the same: this side sends hello and heartbeats.
    bool listen = false;
    // listen: the connecting process must have one of these executables as
    // an ancestor (After Effects) and run in this Windows session.
    std::vector<std::wstring> requiredAncestorImages;
    std::int64_t reconnectInitialMs = 250;
    std::int64_t reconnectMaxMs = 2000;
    // Called on the I/O thread when status(), completions or events changed.
    // Must not block and must not call back into PipeClient synchronously.
    std::function<void()> notify;
    LogFunction log;
};

enum class LinkState {
    Stopped,
    Searching,   // no server reachable; retrying
    Handshaking, // pipe open, hello sent
    Connected,
};

struct LinkStatus
{
    LinkState state = LinkState::Stopped;
    std::string detail;     // why the last attempt or connection ended
    Json serverHello;       // hello result while connected
    std::int64_t lastRoundTripMs = -1;
    std::uint64_t connections = 0; // successful handshakes so far
};

struct ClientCompletion
{
    std::uint64_t token = 0;
    Message response; // errorCode set on failure (including local timeout / disconnected)
    std::int64_t roundTripMs = 0;
};

class PipeClient
{
public:
    explicit PipeClient(PipeClientConfig config);
    ~PipeClient();
    PipeClient(const PipeClient &) = delete;
    PipeClient &operator=(const PipeClient &) = delete;

    void start();
    // Sends goodbye when connected and joins the I/O thread.
    void stop(const std::string &reason);

    // Queues a request; returns its token (never 0). Exactly one completion
    // with that token follows. Requests made while not connected complete
    // with `disconnected` right away; they are never held across reconnects.
    std::uint64_t request(std::string method, Json params, std::int64_t timeoutMs = kDefaultRequestTimeoutMs);

    std::vector<ClientCompletion> takeCompletions();
    std::vector<Message> takeEvents();
    [[nodiscard]] LinkStatus status() const;

private:
    class Handler;
    struct Queued
    {
        std::uint64_t token = 0;
        std::string method;
        Json params;
        std::int64_t timeoutMs = 0;
        std::int64_t queuedAt = 0;
    };

    void run();
    void runListening();
    // Runs one connection on an open pipe. Returns why it ended.
    std::string serve(void *pipe, unsigned long peerPid, bool &wasConnected);
    void setStatus(LinkState state, const std::string &detail);
    void failQueued(const std::string &why);
    void log(const std::string &line) const;
    void notify() const;

    PipeClientConfig m_config;
    void *m_stopEvent = nullptr;
    void *m_wakeEvent = nullptr;
    std::thread m_thread;
    std::string m_stopReason;
    std::atomic<std::uint64_t> m_nextToken{0};

    mutable std::mutex m_mutex; // guards everything below
    LinkStatus m_status;
    std::deque<Queued> m_queue;
    std::vector<ClientCompletion> m_completions;
    std::vector<Message> m_events;
};

} // namespace spatialae::ipc::win
