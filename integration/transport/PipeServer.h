#pragma once

// Server end of the pipe, used by the AEGP plug-in inside After Effects.
//
// Threading:
// - One I/O thread owns the pipe and the ServerSession. It answers hello,
//   ping and test.echo itself, so heartbeats keep flowing while After Effects
//   is busy.
// - Requests for host methods (ServerConfig::applicationMethods) are queued
//   for the host's main thread. The I/O thread calls `wakeHost` (for After
//   Effects: AEGP_CauseIdleRoutinesToBeCalled, the one documented
//   thread-safe call), and the host drains the queue with takeHostRequests()
//   from its idle hook and answers with respond() / respondError().
// - Requests the host does not pick up within kHostDispatchTimeoutMs are
//   answered with host_busy by the I/O thread. The host never waits for the
//   pipe: takeHostRequests() and respond() only take a short lock.
//
// One client at a time. When it goes away the server waits for the next one.

#include "PipeConnection.h"

#include <atomic>
#include <map>
#include <mutex>
#include <thread>

namespace spatialae::ipc::win {

struct PipeServerConfig
{
    std::wstring pipeName = defaultPipeName();
    // Executable names a client may have ("SpatialAe.exe"). Empty: any (tests).
    std::vector<std::wstring> allowedClientImages;
    // Hello, version and identity checks; validateClient is called after the
    // built-in checks (pid and executable name) pass.
    ServerConfig session;
    // Thread-safe request for the host to call takeHostRequests() soon on its
    // main thread. Required when session.applicationMethods is not empty.
    std::function<void()> wakeHost;
    LogFunction log;
};

struct HostRequest
{
    std::uint64_t connection = 0; // which client connection it came from
    std::int64_t id = 0;          // request id on that connection
    std::string method;
    Json params;
};

class PipeServer
{
public:
    explicit PipeServer(PipeServerConfig config);
    ~PipeServer();
    PipeServer(const PipeServer &) = delete;
    PipeServer &operator=(const PipeServer &) = delete;

    // Creates the pipe and starts the I/O thread. Fails when the pipe name is
    // already taken (for example by a second After Effects instance).
    bool start(std::string &error);
    // Says goodbye to a connected client, closes the pipe and joins the I/O
    // thread, waiting at most timeoutMs (the thread is detached after that).
    void stop(const std::string &reason, unsigned long timeoutMs = 2000);

    // Host main thread. Never blocks on I/O.
    std::vector<HostRequest> takeHostRequests();
    void respond(const HostRequest &request, Json result);
    void respondError(const HostRequest &request, ErrorCode code, std::string message);

    [[nodiscard]] bool clientConnected() const { return m_connected.load(); }
    [[nodiscard]] std::uint64_t connectionCount() const { return m_connectionSerial.load(); }

private:
    class Handler;
    struct Forwarded
    {
        HostRequest request;
        std::int64_t receivedAt = 0;
        bool taken = false;
    };
    struct Reply
    {
        std::uint64_t connection = 0;
        std::int64_t replyTo = 0;
        bool ok = true;
        Json result;
        ErrorCode code = ErrorCode::HostError;
        std::string message;
    };

    void run();
    void log(const std::string &line) const;
    void reply(Reply r);

    PipeServerConfig m_config;
    void *m_pipe = nullptr;
    void *m_stopEvent = nullptr;
    void *m_wakeEvent = nullptr;
    void *m_connectEvent = nullptr;
    std::thread m_thread;
    std::string m_stopReason;
    std::atomic<bool> m_connected{false};
    std::atomic<std::uint64_t> m_connectionSerial{0};

    std::mutex m_mutex; // guards the two members below
    std::map<std::int64_t, Forwarded> m_forwarded;
    std::vector<Reply> m_replies;
};

} // namespace spatialae::ipc::win
