#include "PipeServer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>

namespace raf3d::ipc::win {

namespace {

// Security descriptor that grants access to the current user only.
// Returns nullptr on failure (the caller then refuses to create the pipe).
PSECURITY_DESCRIPTOR currentUserOnlyDescriptor(std::string &error)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        error = "OpenProcessToken: " + win32ErrorText(GetLastError());
        return nullptr;
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<unsigned char> buffer(size);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
        const auto *user = reinterpret_cast<const TOKEN_USER *>(buffer.data());
        wchar_t *sid = nullptr;
        if (ConvertSidToStringSidW(user->User.Sid, &sid)) {
            // Protected DACL: full access for this user, nobody else.
            const std::wstring sddl = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
            LocalFree(sid);
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor,
                                                                      nullptr))
                error = "security descriptor: " + win32ErrorText(GetLastError());
        } else {
            error = "ConvertSidToStringSid: " + win32ErrorText(GetLastError());
        }
    } else {
        error = "GetTokenInformation: " + win32ErrorText(GetLastError());
    }
    CloseHandle(token);
    return descriptor;
}

} // namespace

// ---------------------------------------------------------------------------
// One connection: wires the session to the host queues.
// ---------------------------------------------------------------------------
class PipeServer::Handler final : public ConnectionHandler
{
public:
    Handler(PipeServer &server, std::uint64_t connection, unsigned long clientPid, std::wstring clientImage)
        : m_server(server), m_connection(connection), m_session(makeConfig(server, clientPid, std::move(clientImage)))
    {
        m_session.begin(monotonicMs());
    }

    SessionOutput onMessage(const Message &message, std::int64_t now) override
    {
        const auto before = m_session.state();
        SessionOutput out = m_session.onMessage(message, now);
        if (before != ServerSession::State::Connected && m_session.state() == ServerSession::State::Connected) {
            m_server.m_connected = true;
            m_server.log("client connected: " + m_session.clientInfo().dump());
        }
        forward(now);
        return out;
    }

    SessionOutput onDecodeError(const DecodeResult &error, std::int64_t now) override
    {
        m_server.log("invalid message from client: " + error.error);
        return m_session.onDecodeError(error, now);
    }

    SessionOutput onPoll(std::int64_t now) override
    {
        SessionOutput out = m_session.tick(now);
        std::vector<Reply> replies;
        {
            std::lock_guard lock(m_server.m_mutex);
            replies.swap(m_server.m_replies);
            // Requests the host did not reach in time.
            for (auto it = m_server.m_forwarded.begin(); it != m_server.m_forwarded.end();) {
                if (!it->second.taken && now - it->second.receivedAt > kHostDispatchTimeoutMs) {
                    out.send.push_back(m_session.makeError(
                        it->first, ErrorCode::HostBusy,
                        "After Effects did not process the request within " + std::to_string(kHostDispatchTimeoutMs) +
                            " ms (it may be showing a dialog or rendering)"));
                    it = m_server.m_forwarded.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (Reply &r : replies) {
            if (r.connection != m_connection)
                continue; // the client that asked is gone
            out.send.push_back(r.ok ? m_session.makeResponse(r.replyTo, std::move(r.result))
                                    : m_session.makeError(r.replyTo, r.code, std::move(r.message)));
        }
        return out;
    }

    SessionOutput onStop() override { return m_session.shutdown(m_server.m_stopReason); }

    void onDropped(const Message &message, std::int64_t) override
    {
        m_server.log("not sent (over the frame limit): " + message.method);
    }

private:
    static ServerConfig makeConfig(PipeServer &server, unsigned long clientPid, std::wstring clientImage)
    {
        ServerConfig config = server.m_config.session;
        const auto userCheck = config.validateClient;
        const std::vector<std::wstring> allowed = server.m_config.allowedClientImages;
        config.validateClient = [=](const Json &hello) -> std::string {
            const auto pid = hello["client"]["pid"].asInteger(1, 0xFFFFFFFF);
            if (!pid || static_cast<unsigned long>(*pid) != clientPid)
                return "the hello pid does not match the process connected to the pipe";
            if (!imageNameAllowed(clientImage, allowed))
                return "process " + toUtf8(clientImage) + " is not an accepted RAF 3D application";
            return userCheck ? userCheck(hello) : std::string();
        };
        return config;
    }

    // Moves new host-method requests into the server's queue and wakes the host.
    void forward(std::int64_t now)
    {
        std::vector<Message> requests = m_session.takeForwarded();
        if (requests.empty())
            return;
        {
            std::lock_guard lock(m_server.m_mutex);
            for (Message &m : requests) {
                Forwarded f;
                f.request = {m_connection, m.id, m.method, std::move(m.params)};
                f.receivedAt = now;
                m_server.m_forwarded[m.id] = std::move(f);
            }
        }
        if (m_server.m_config.wakeHost)
            m_server.m_config.wakeHost();
    }

    PipeServer &m_server;
    std::uint64_t m_connection;
    ServerSession m_session;
};

// ---------------------------------------------------------------------------

PipeServer::PipeServer(PipeServerConfig config) : m_config(std::move(config)) {}

PipeServer::~PipeServer()
{
    stop("server destroyed");
}

void PipeServer::log(const std::string &line) const
{
    if (m_config.log)
        m_config.log(line);
}

bool PipeServer::start(std::string &error)
{
    if (m_thread.joinable()) {
        error = "already started";
        return false;
    }
    PSECURITY_DESCRIPTOR descriptor = currentUserOnlyDescriptor(error);
    if (!descriptor)
        return false;
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    // FIRST_PIPE_INSTANCE: fail instead of joining a pipe someone else created.
    // REJECT_REMOTE_CLIENTS: local connections only, never over the network.
    const HANDLE pipe = CreateNamedPipeW(
        m_config.pipeName.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, kPipeBufferBytes,
        kPipeBufferBytes, 0, &sa);
    const DWORD createError = GetLastError();
    LocalFree(descriptor);
    if (pipe == INVALID_HANDLE_VALUE) {
        error = createError == ERROR_ACCESS_DENIED || createError == ERROR_PIPE_BUSY
                    ? "pipe " + toUtf8(m_config.pipeName) +
                          " is already in use (is another After Effects instance running the RAF 3D plug-in?)"
                    : "CreateNamedPipe: " + win32ErrorText(createError);
        return false;
    }
    m_pipe = pipe;
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_connectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!m_stopEvent || !m_wakeEvent || !m_connectEvent) {
        error = "CreateEvent: " + win32ErrorText(GetLastError());
        stop("start failed");
        return false;
    }
    m_thread = std::thread([this] { run(); });
    log("listening on " + toUtf8(m_config.pipeName));
    return true;
}

void PipeServer::stop(const std::string &reason, unsigned long timeoutMs)
{
    if (m_thread.joinable()) {
        m_stopReason = reason;
        SetEvent(m_stopEvent);
        const DWORD r = WaitForSingleObject(m_thread.native_handle(), timeoutMs);
        if (r == WAIT_OBJECT_0) {
            m_thread.join();
        } else {
            log("I/O thread did not stop within " + std::to_string(timeoutMs) + " ms; detaching it");
            m_thread.detach();
            return; // the thread still uses the handles: leave them to process exit
        }
    }
    for (void **h : {&m_pipe, &m_stopEvent, &m_wakeEvent, &m_connectEvent}) {
        if (*h) {
            CloseHandle(*h);
            *h = nullptr;
        }
    }
}

std::vector<HostRequest> PipeServer::takeHostRequests()
{
    std::vector<HostRequest> out;
    std::lock_guard lock(m_mutex);
    for (auto &[id, f] : m_forwarded) {
        if (!f.taken) {
            f.taken = true;
            out.push_back(f.request);
        }
    }
    return out;
}

void PipeServer::reply(Reply r)
{
    {
        std::lock_guard lock(m_mutex);
        const auto it = m_forwarded.find(r.replyTo);
        if (it == m_forwarded.end() || it->second.request.connection != r.connection)
            return; // already answered (timed out) or from an earlier connection
        m_forwarded.erase(it);
        m_replies.push_back(std::move(r));
    }
    SetEvent(m_wakeEvent);
}

void PipeServer::respond(const HostRequest &request, Json result)
{
    Reply r;
    r.connection = request.connection;
    r.replyTo = request.id;
    r.result = std::move(result);
    reply(std::move(r));
}

void PipeServer::respondError(const HostRequest &request, ErrorCode code, std::string message)
{
    Reply r;
    r.connection = request.connection;
    r.replyTo = request.id;
    r.ok = false;
    r.code = code;
    r.message = std::move(message);
    reply(std::move(r));
}

void PipeServer::run()
{
    const HANDLE pipe = m_pipe;
    for (;;) {
        // Wait for a client.
        OVERLAPPED ov{};
        ov.hEvent = m_connectEvent;
        ResetEvent(m_connectEvent);
        bool connected = false;
        if (ConnectNamedPipe(pipe, &ov)) {
            connected = true;
        } else {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true; // the client connected between calls
            } else if (err == ERROR_IO_PENDING) {
                HANDLE handles[2] = {m_stopEvent, m_connectEvent};
                const DWORD r = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (r == WAIT_OBJECT_0) {
                    CancelIoEx(pipe, &ov);
                    DWORD ignored = 0;
                    GetOverlappedResult(pipe, &ov, &ignored, TRUE);
                    break;
                }
                DWORD ignored = 0;
                connected = GetOverlappedResult(pipe, &ov, &ignored, FALSE) != FALSE;
            } else if (err == ERROR_NO_DATA) {
                // A client connected and closed again before we got here.
                DisconnectNamedPipe(pipe);
                continue;
            } else {
                log("ConnectNamedPipe failed: " + win32ErrorText(err) + "; server stopped");
                break;
            }
        }
        if (!connected) {
            DisconnectNamedPipe(pipe);
            continue;
        }

        ULONG clientPid = 0;
        GetNamedPipeClientProcessId(pipe, &clientPid);
        const std::wstring image = processImageName(clientPid);
        const std::uint64_t serial = ++m_connectionSerial;
        log("pipe opened by pid " + std::to_string(clientPid) + " (" + toUtf8(image) + "), connection " +
            std::to_string(serial));
        {
            Handler handler(*this, serial, clientPid, image);
            const std::string reason = runConnection(pipe, m_stopEvent, m_wakeEvent, handler);
            log("connection " + std::to_string(serial) + " closed: " + reason);
        }
        m_connected = false;
        {
            // Unanswered host requests belong to the closed connection.
            std::lock_guard lock(m_mutex);
            m_forwarded.clear();
            m_replies.clear();
        }
        // Give the client a moment to read the last messages (goodbye, an error)
        // and close its end; DisconnectNamedPipe discards unread data.
        waitForPeerClose(pipe, 1000);
        DisconnectNamedPipe(pipe);
        if (WaitForSingleObject(m_stopEvent, 0) == WAIT_OBJECT_0)
            break;
    }
    log("server stopped");
}

} // namespace raf3d::ipc::win
