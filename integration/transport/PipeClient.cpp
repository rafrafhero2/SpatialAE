#include "PipeClient.h"

#include <algorithm>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace spatialae::ipc::win {

// ---------------------------------------------------------------------------
// One connection: wires the session to the request queue.
// ---------------------------------------------------------------------------
class PipeClient::Handler final : public ConnectionHandler
{
public:
    Handler(PipeClient &client, unsigned long serverPid)
        : m_client(client), m_session(makeConfig(client, serverPid))
    {
    }

    SessionOutput onMessage(const Message &message, std::int64_t now) override
    {
        SessionOutput out = m_session.onMessage(message, now);
        publish();
        return out;
    }

    SessionOutput onDecodeError(const DecodeResult &error, std::int64_t now) override
    {
        SessionOutput out = m_session.onDecodeError(error, now);
        publish();
        return out;
    }

    SessionOutput onPoll(std::int64_t now) override
    {
        SessionOutput out;
        if (!m_begun) {
            m_begun = true;
            out = m_session.begin(now); // hello
            m_client.setStatus(LinkState::Handshaking, {});
        }
        SessionOutput tick = m_session.tick(now);
        append(out, std::move(tick));

        // Send queued requests once the handshake is done; fail those whose
        // time ran out while waiting for it.
        std::vector<Queued> ready;
        {
            std::lock_guard lock(m_client.m_mutex);
            while (!m_client.m_queue.empty()) {
                Queued &q = m_client.m_queue.front();
                if (m_session.state() != ClientSession::State::Connected) {
                    if (now - q.queuedAt < q.timeoutMs)
                        break;
                    ClientCompletion c;
                    c.token = q.token;
                    c.response = Message::error(0, 0, ErrorCode::Timeout, q.method + ": not sent, handshake not done");
                    m_client.m_completions.push_back(std::move(c));
                } else {
                    ready.push_back(std::move(q));
                }
                m_client.m_queue.pop_front();
            }
        }
        for (Queued &q : ready) {
            const std::int64_t left = std::max<std::int64_t>(1, q.timeoutMs - (now - q.queuedAt));
            const std::int64_t id = m_session.request(q.method, std::move(q.params), now, out, left);
            m_tokens[id] = q.token;
        }
        publish();
        return out;
    }

    SessionOutput onStop() override
    {
        SessionOutput out = m_session.shutdown(m_client.m_stopReason);
        publish();
        return out;
    }

    void onDropped(const Message &message, std::int64_t now) override
    {
        m_session.failRequest(message.id, ErrorCode::InvalidParams,
                              message.method + ": request exceeds the " + std::to_string(kMaxFrameBytes) +
                                  "-byte frame limit; not sent",
                              now);
        publish();
    }

    void connectionLost(const std::string &reason)
    {
        m_session.connectionLost(reason);
        publish();
    }

    [[nodiscard]] bool wasConnected() const { return m_wasConnected; }

private:
    static ClientConfig makeConfig(PipeClient &client, unsigned long serverPid)
    {
        ClientConfig config = client.m_config.session;
        const auto userCheck = config.validateServer;
        config.validateServer = [=](const Json &hello) -> std::string {
            const auto pid = hello["server"]["pid"].asInteger(1, 0xFFFFFFFF);
            if (!pid || static_cast<unsigned long>(*pid) != serverPid)
                return "the hello pid does not match the process that owns the pipe";
            return userCheck ? userCheck(hello) : std::string();
        };
        return config;
    }

    static void append(SessionOutput &into, SessionOutput from)
    {
        for (Message &m : from.send)
            into.send.push_back(std::move(m));
        if (from.close && !into.close) {
            into.close = true;
            into.closeReason = std::move(from.closeReason);
        }
    }

    // Copies session results into the client's shared state.
    void publish()
    {
        std::vector<Completion> done = m_session.takeCompletions();
        std::vector<Message> events = m_session.takeEvents();
        const bool connected = m_session.state() == ClientSession::State::Connected;
        bool changed = !done.empty() || !events.empty();
        {
            std::lock_guard lock(m_client.m_mutex);
            for (Completion &c : done) {
                const auto it = m_tokens.find(c.requestId);
                if (it == m_tokens.end())
                    continue;
                m_client.m_completions.push_back({it->second, std::move(c.response), c.roundTripMs});
                m_tokens.erase(it);
            }
            for (Message &e : events)
                m_client.m_events.push_back(std::move(e));
            LinkStatus &s = m_client.m_status;
            if (connected && s.state != LinkState::Connected) {
                s.state = LinkState::Connected;
                s.detail.clear();
                s.serverHello = m_session.serverHello();
                ++s.connections;
                m_wasConnected = true;
                changed = true;
            }
            if (connected && s.lastRoundTripMs != m_session.lastRoundTripMs()) {
                s.lastRoundTripMs = m_session.lastRoundTripMs();
                changed = true;
            }
        }
        if (connected && changed && m_session.serverHello().isObject() && !m_loggedHello) {
            m_loggedHello = true;
            m_client.log("connected: " + m_session.serverHello().dump());
        }
        if (changed)
            m_client.notify();
    }

    PipeClient &m_client;
    ClientSession m_session;
    std::map<std::int64_t, std::uint64_t> m_tokens; // request id -> token
    bool m_begun = false;
    bool m_wasConnected = false;
    bool m_loggedHello = false;
};

// ---------------------------------------------------------------------------

PipeClient::PipeClient(PipeClientConfig config) : m_config(std::move(config)) {}

PipeClient::~PipeClient()
{
    stop("client destroyed");
}

void PipeClient::log(const std::string &line) const
{
    if (m_config.log)
        m_config.log(line);
}

void PipeClient::notify() const
{
    if (m_config.notify)
        m_config.notify();
}

void PipeClient::start()
{
    if (m_thread.joinable())
        return;
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    setStatus(LinkState::Searching, "starting");
    m_thread = std::thread([this] { run(); });
}

void PipeClient::stop(const std::string &reason)
{
    if (m_thread.joinable()) {
        m_stopReason = reason;
        SetEvent(m_stopEvent);
        m_thread.join();
    }
    for (void **h : {&m_stopEvent, &m_wakeEvent}) {
        if (*h) {
            CloseHandle(*h);
            *h = nullptr;
        }
    }
    {
        std::lock_guard lock(m_mutex);
        if (m_status.state == LinkState::Stopped)
            return;
    }
    failQueued("SpatialAe stopped the connection");
    setStatus(LinkState::Stopped, reason);
}

std::uint64_t PipeClient::request(std::string method, Json params, std::int64_t timeoutMs)
{
    const std::uint64_t token = ++m_nextToken;
    {
        std::lock_guard lock(m_mutex);
        if (m_status.state == LinkState::Connected || m_status.state == LinkState::Handshaking) {
            m_queue.push_back({token, std::move(method), std::move(params), timeoutMs, monotonicMs()});
        } else {
            ClientCompletion c;
            c.token = token;
            c.response = Message::error(0, 0, ErrorCode::Disconnected,
                                        "not connected to After Effects" +
                                            (m_status.detail.empty() ? std::string() : ": " + m_status.detail));
            m_completions.push_back(std::move(c));
        }
    }
    if (m_wakeEvent)
        SetEvent(m_wakeEvent);
    notify(); // a completion may be ready already
    return token;
}

std::vector<ClientCompletion> PipeClient::takeCompletions()
{
    std::lock_guard lock(m_mutex);
    std::vector<ClientCompletion> out;
    out.swap(m_completions);
    return out;
}

std::vector<Message> PipeClient::takeEvents()
{
    std::lock_guard lock(m_mutex);
    std::vector<Message> out;
    out.swap(m_events);
    return out;
}

LinkStatus PipeClient::status() const
{
    std::lock_guard lock(m_mutex);
    return m_status;
}

void PipeClient::setStatus(LinkState state, const std::string &detail)
{
    bool changed = false;
    {
        std::lock_guard lock(m_mutex);
        if (m_status.state != state || m_status.detail != detail) {
            changed = true;
            m_status.state = state;
            m_status.detail = detail;
            if (state != LinkState::Connected) {
                m_status.serverHello = Json();
                m_status.lastRoundTripMs = -1;
            }
        }
    }
    if (changed)
        notify();
}

void PipeClient::failQueued(const std::string &why)
{
    std::lock_guard lock(m_mutex);
    for (Queued &q : m_queue) {
        ClientCompletion c;
        c.token = q.token;
        c.response = Message::error(0, 0, ErrorCode::Disconnected, why);
        m_completions.push_back(std::move(c));
    }
    m_queue.clear();
}

std::string PipeClient::serve(void *pipe, unsigned long peerPid, bool &wasConnected)
{
    Handler handler(*this, peerPid);
    const std::string reason = runConnection(pipe, m_stopEvent, m_wakeEvent, handler);
    handler.connectionLost(reason);
    log("connection closed: " + reason);
    wasConnected = handler.wasConnected();
    return reason;
}

void PipeClient::runListening()
{
    std::string error;
    void *pipe = createPrivatePipe(m_config.pipeName, error);
    if (!pipe) {
        log("cannot wait for the panel: " + error);
        setStatus(LinkState::Stopped, error + " (is another SpatialAe running?)");
        return;
    }
    const HANDLE connectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::string lastLogged;
    setStatus(LinkState::Searching, "waiting for the SpatialAe panel in After Effects");
    for (;;) {
        OVERLAPPED ov{};
        ov.hEvent = connectEvent;
        ResetEvent(connectEvent);
        bool connected = false;
        if (ConnectNamedPipe(pipe, &ov)) {
            connected = true;
        } else {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (err == ERROR_IO_PENDING) {
                HANDLE handles[2] = {m_stopEvent, connectEvent};
                if (WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0) {
                    CancelIoEx(pipe, &ov);
                    DWORD ignored = 0;
                    GetOverlappedResult(pipe, &ov, &ignored, TRUE);
                    break;
                }
                DWORD ignored = 0;
                connected = GetOverlappedResult(pipe, &ov, &ignored, FALSE) != FALSE;
            } else if (err == ERROR_NO_DATA) {
                DisconnectNamedPipe(pipe);
                continue;
            } else {
                log("ConnectNamedPipe failed: " + win32ErrorText(err));
                setStatus(LinkState::Stopped, "ConnectNamedPipe failed: " + win32ErrorText(err));
                break;
            }
        }
        std::string problem;
        if (connected) {
            ULONG peer = 0;
            GetNamedPipeClientProcessId(pipe, &peer);
            const std::wstring image = processImageName(peer);
            const std::vector<std::wstring> ancestors = ancestorImages(peer, 4);
            bool ancestorOk = m_config.requiredAncestorImages.empty();
            for (const std::wstring &a : ancestors)
                ancestorOk = ancestorOk || imageNameAllowed(a, m_config.requiredAncestorImages);
            const std::string who = (image.empty() ? std::string("an unknown process") : toUtf8(image)) + " (pid " +
                                    std::to_string(peer) + ")";
            if (!imageNameAllowed(image, m_config.allowedServerImages))
                problem = "refused " + who + ": not the After Effects panel";
            else if (!ancestorOk)
                problem = "refused " + who + ": it does not run inside After Effects";
            else if (processSession(peer) != processSession(GetCurrentProcessId()))
                problem = "refused " + who + ": it runs in another Windows session";
            if (problem.empty()) {
                log("panel connected: " + who);
                bool wasConnected = false;
                problem = serve(pipe, peer, wasConnected);
            } else {
                log(problem);
            }
            // Let the panel read a goodbye before the pipe is reset.
            waitForPeerClose(pipe, 1000);
            DisconnectNamedPipe(pipe);
        }
        failQueued("connection lost: " + problem);
        if (WaitForSingleObject(m_stopEvent, 0) == WAIT_OBJECT_0)
            break;
        setStatus(LinkState::Searching,
                  problem.empty() ? "waiting for the SpatialAe panel in After Effects" : problem);
        if (problem != lastLogged && !problem.empty()) {
            log("not connected: " + problem);
            lastLogged = problem;
        }
    }
    CloseHandle(connectEvent);
    CloseHandle(pipe);
}

void PipeClient::run()
{
    if (m_config.listen) {
        runListening();
        return;
    }
    std::int64_t backoff = m_config.reconnectInitialMs;
    std::string lastLogged;
    for (;;) {
        if (WaitForSingleObject(m_stopEvent, 0) == WAIT_OBJECT_0)
            break;

        std::string problem;
        // SECURITY_IDENTIFICATION: the server may identify this client but
        // never act as it.
        const HANDLE pipe =
            CreateFileW(m_config.pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            const DWORD err = GetLastError();
            problem = err == ERROR_FILE_NOT_FOUND ? "After Effects is not running, or the SpatialAe plug-in is not loaded"
                      : err == ERROR_PIPE_BUSY    ? "After Effects is already connected to another SpatialAe window"
                      : err == ERROR_ACCESS_DENIED
                          ? "access denied to the After Effects pipe (After Effects runs as another user or elevated)"
                          : "could not open the pipe: " + win32ErrorText(err);
        } else {
            ULONG serverPid = 0;
            GetNamedPipeServerProcessId(pipe, &serverPid);
            const std::wstring image = processImageName(serverPid);
            if (!imageNameAllowed(image, m_config.allowedServerImages)) {
                problem = "the pipe belongs to " + (image.empty() ? std::string("an unknown process") : toUtf8(image)) +
                          " (pid " + std::to_string(serverPid) + "), not After Effects; refusing to connect";
            } else {
                log("pipe opened; server pid " + std::to_string(serverPid) + " (" + toUtf8(image) + ")");
                bool wasConnected = false;
                problem = serve(pipe, serverPid, wasConnected);
                if (wasConnected)
                    backoff = m_config.reconnectInitialMs; // was healthy: retry quickly
            }
            CloseHandle(pipe);
        }

        failQueued("connection lost: " + problem);
        if (WaitForSingleObject(m_stopEvent, 0) == WAIT_OBJECT_0)
            break;
        setStatus(LinkState::Searching, problem);
        if (problem != lastLogged) {
            log("not connected: " + problem);
            lastLogged = problem;
        }
        if (WaitForSingleObject(m_stopEvent, static_cast<DWORD>(backoff)) == WAIT_OBJECT_0)
            break;
        backoff = std::min(backoff * 2, m_config.reconnectMaxMs);
    }
}

} // namespace spatialae::ipc::win
