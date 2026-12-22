// The named-pipe transport end to end, inside one process: PipeServer (the
// AEGP side) with a fake host main thread, PipeClient and AeLink (the
// application side). Real pipes, real threads; After Effects is not needed.

#include "AeLink.h"
#include "PipeClient.h"
#include "PipeServer.h"

#include <QtCore/QThread>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <thread>

#include <qt_windows.h>

using namespace spatialae::ipc;
using namespace spatialae::ipc::win;
using namespace std::chrono_literals;

namespace {

std::wstring uniquePipeName()
{
    static int counter = 0;
    return L"\\\\.\\pipe\\spatialae-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counter);
}

Json obj()
{
    return Json(Json::Object{});
}

template <typename Pred>
bool waitUntil(Pred pred, int timeoutMs)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < end) {
        if (pred())
            return true;
        std::this_thread::sleep_for(5ms);
    }
    return pred();
}

// Stands in for After Effects' main thread: drains host requests when woken.
class FakeHost
{
public:
    ~FakeHost() { stop(); }

    void start(PipeServer &server)
    {
        m_server = &server;
        m_thread = std::thread([this] { run(); });
    }
    void stop()
    {
        if (!m_thread.joinable())
            return;
        {
            std::lock_guard lock(m_mutex);
            m_quit = true;
        }
        m_cv.notify_one();
        m_thread.join();
    }
    void wake()
    {
        {
            std::lock_guard lock(m_mutex);
            m_woken = true;
        }
        m_cv.notify_one();
    }

    std::atomic<bool> paused{false}; // like a modal dialog in After Effects
    std::atomic<int> handled{0};

private:
    void run()
    {
        const auto self = std::this_thread::get_id();
        std::unique_lock lock(m_mutex);
        while (!m_quit) {
            m_cv.wait_for(lock, 100ms, [this] { return m_woken || m_quit; });
            m_woken = false;
            if (m_quit || paused)
                continue;
            lock.unlock();
            for (const HostRequest &r : m_server->takeHostRequests()) {
                ++handled;
                if (r.method == "test.hostEcho") {
                    Json result = obj();
                    result.set("params", r.params);
                    result.set("mainThread", std::this_thread::get_id() == self);
                    m_server->respond(r, result);
                } else {
                    m_server->respondError(r, ErrorCode::HostError, "fake host: " + r.method);
                }
            }
            lock.lock();
        }
    }

    PipeServer *m_server = nullptr;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_woken = false;
    bool m_quit = false;
};

PipeServerConfig serverConfig(const std::wstring &name, FakeHost *host)
{
    PipeServerConfig c;
    c.pipeName = name;
    Json server = obj();
    server.set("name", kServerName);
    server.set("version", "test");
    server.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
    c.session.serverInfo = server;
    Json hostInfo = obj();
    hostInfo.set("application", "Fake Host");
    hostInfo.set("version", "1.0");
    c.session.hostInfo = hostInfo;
    c.session.applicationMethods = {"test.hostEcho", "ae.getProjectInfo"};
    if (host)
        c.wakeHost = [host] { host->wake(); };
    c.log = [](const std::string &line) { qDebug().noquote() << "server:" << QString::fromStdString(line); };
    return c;
}

PipeClientConfig clientConfig(const std::wstring &name)
{
    PipeClientConfig c;
    c.pipeName = name;
    Json client = obj();
    client.set("name", kClientName);
    client.set("version", "test");
    client.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
    c.session.clientInfo = client;
    c.reconnectInitialMs = 50;
    c.reconnectMaxMs = 200;
    c.log = [](const std::string &line) { qDebug().noquote() << "client:" << QString::fromStdString(line); };
    return c;
}

// Collects completions from a PipeClient by token.
class Results
{
public:
    explicit Results(PipeClient &client) : m_client(client) {}

    std::optional<ClientCompletion> wait(std::uint64_t token, int timeoutMs = 10000)
    {
        waitUntil(
            [&] {
                pull();
                return m_done.count(token) > 0;
            },
            timeoutMs);
        const auto it = m_done.find(token);
        if (it == m_done.end())
            return std::nullopt;
        ClientCompletion c = std::move(it->second);
        m_done.erase(it);
        return c;
    }

    Message call(const std::string &method, Json params, std::int64_t timeoutMs = kDefaultRequestTimeoutMs)
    {
        const auto c = wait(m_client.request(method, std::move(params), timeoutMs), int(timeoutMs) + 5000);
        return c ? c->response : Message::error(0, 0, ErrorCode::Timeout, "test: no completion");
    }

    void pull()
    {
        for (ClientCompletion &c : m_client.takeCompletions())
            m_done[c.token] = std::move(c);
    }
    std::map<std::uint64_t, ClientCompletion> &done() { return m_done; }

private:
    PipeClient &m_client;
    std::map<std::uint64_t, ClientCompletion> m_done;
};

bool connected(const PipeClient &c)
{
    return c.status().state == LinkState::Connected;
}

QString detailOf(const PipeClient &c)
{
    return QString::fromStdString(c.status().detail);
}

std::string bigText(std::size_t bytes)
{
    std::string s;
    while (s.size() < bytes)
        s += "0123456789abcdef\xC3\xA4";
    return s;
}

// Stands in for the CEP panel: connects to a pipe the client created and
// plays the server side of the protocol (ping and test.echo only).
class FakePanel
{
public:
    ~FakePanel() { stop(); }

    void start(const std::wstring &name)
    {
        m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        m_thread = std::thread([this, name] { run(name); });
    }
    void stop()
    {
        if (m_thread.joinable()) {
            SetEvent(m_stop);
            m_thread.join();
        }
        for (HANDLE *h : {&m_stop, &m_wake})
            if (*h) {
                CloseHandle(*h);
                *h = nullptr;
            }
    }
    std::atomic<bool> connected{false};
    std::string closeReason;

private:
    class Handler final : public ConnectionHandler
    {
    public:
        explicit Handler(FakePanel &panel) : m_panel(panel), m_session(config()) { m_session.begin(monotonicMs()); }
        SessionOutput onMessage(const Message &m, std::int64_t now) override
        {
            SessionOutput out = m_session.onMessage(m, now);
            m_panel.connected = m_session.state() == ServerSession::State::Connected;
            return out;
        }
        SessionOutput onDecodeError(const DecodeResult &e, std::int64_t now) override
        {
            return m_session.onDecodeError(e, now);
        }
        SessionOutput onPoll(std::int64_t now) override { return m_session.tick(now); }
        SessionOutput onStop() override { return m_session.shutdown("panel closed"); }
        void onDropped(const Message &, std::int64_t) override {}

    private:
        static ServerConfig config()
        {
            ServerConfig c;
            Json server = obj();
            server.set("name", kCepServerName);
            server.set("version", "test");
            server.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
            c.serverInfo = server;
            Json host = obj();
            host.set("application", "After Effects");
            host.set("version", "test");
            c.hostInfo = host;
            return c;
        }
        FakePanel &m_panel;
        ServerSession m_session;
    };

    void run(const std::wstring &name)
    {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        while (pipe == INVALID_HANDLE_VALUE) {
            pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, nullptr);
            if (pipe == INVALID_HANDLE_VALUE && WaitForSingleObject(m_stop, 20) == WAIT_OBJECT_0)
                return;
        }
        Handler handler(*this);
        closeReason = runConnection(pipe, m_stop, m_wake, handler);
        connected = false;
        CloseHandle(pipe);
    }

    HANDLE m_stop = nullptr;
    HANDLE m_wake = nullptr;
    std::thread m_thread;
};

} // namespace

class TestIpcPipe : public QObject
{
    Q_OBJECT

private slots:
    void cepPipeNames()
    {
        QCOMPARE(cepPipeNameFor(L"Ada L"), std::wstring(L"\\\\.\\pipe\\spatialae-cep-v1-ada_l"));
        QCOMPARE(cepPipeNameFor(L"A.b_c-9"), std::wstring(L"\\\\.\\pipe\\spatialae-cep-v1-a.b_c-9"));
        // One '_' per UTF-16 unit, so JavaScript computes the same name.
        QCOMPARE(cepPipeNameFor(L"\u00dcser\U0001F600"), std::wstring(L"\\\\.\\pipe\\spatialae-cep-v1-_ser__"));
    }

    void listeningClientServesConnectingPanel()
    {
        const std::wstring name = uniquePipeName();
        PipeClientConfig cc = clientConfig(name);
        cc.listen = true;
        PipeClient client(cc);
        Results results(client);
        client.start();
        QVERIFY2(waitUntil([&] { return detailOf(client).contains(QStringLiteral("waiting")); }, 2000),
                 qPrintable(detailOf(client)));
        QCOMPARE(client.status().state, LinkState::Searching);

        // A second SpatialAe cannot take the same pipe.
        {
            PipeClient second(cc);
            second.start();
            QVERIFY(waitUntil([&] { return second.status().state == LinkState::Stopped; }, 2000));
            QVERIFY2(detailOf(second).contains(QStringLiteral("in use")), qPrintable(detailOf(second)));
        }

        for (int round = 1; round <= 2; ++round) {
            FakePanel panel;
            panel.start(name);
            QVERIFY(waitUntil([&] { return connected(client); }, 5000));
            QCOMPARE(client.status().connections, static_cast<std::uint64_t>(round));
            const Json &hello = client.status().serverHello;
            QCOMPARE(hello["server"]["name"].asString(), std::string(kCepServerName));
            bool listsEcho = false;
            for (const Json &m : hello["methods"].asArray())
                listsEcho = listsEcho || m.asString() == "test.echo";
            QVERIFY(listsEcho);
            Json p = obj();
            p.set("round", round);
            const Message echo = results.call("test.echo", p);
            QVERIFY(!echo.isError());
            QCOMPARE(echo.result["round"].asNumber(), static_cast<double>(round));
            // The panel closes (AE quits or the panel is closed): SpatialAe waits again.
            panel.stop();
            QVERIFY(waitUntil([&] { return client.status().state == LinkState::Searching; }, 5000));
        }
        client.stop("test done");
    }

    void listeningClientRefusesPanelsOutsideAfterEffects()
    {
        const std::wstring name = uniquePipeName();
        PipeClientConfig cc = clientConfig(name);
        cc.listen = true;
        cc.requiredAncestorImages = {L"AfterFX.exe"}; // this test does not run inside AE
        PipeClient client(cc);
        client.start();
        FakePanel panel;
        panel.start(name);
        QVERIFY(waitUntil([&] { return detailOf(client).contains(QStringLiteral("inside After Effects")); }, 5000));
        QVERIFY(!connected(client));
        QVERIFY(!panel.connected);
        panel.stop();
        client.stop("test done");
    }

    void connectEchoAndHost()
    {
        const std::wstring name = uniquePipeName();
        FakeHost host;
        PipeServer server(serverConfig(name, &host));
        std::string error;
        QVERIFY2(server.start(error), error.c_str());
        host.start(server);
        PipeClient client(clientConfig(name));
        client.start();
        QVERIFY(waitUntil([&] { return connected(client); }, 5000));
        QVERIFY(server.clientConnected());
        const LinkStatus s = client.status();
        QCOMPARE(QString::fromStdString(s.serverHello["server"]["name"].asString()), QString::fromLatin1(kServerName));
        QCOMPARE(QString::fromStdString(s.serverHello["host"]["application"].asString()), QStringLiteral("Fake Host"));
        QCOMPARE(s.connections, std::uint64_t{1});

        Results results(client);
        Json p = obj();
        p.set("text", "h\xC3\xA9llo");
        Message r = results.call("test.echo", p);
        QVERIFY2(!r.isError(), r.errorMessage.c_str());
        QVERIFY(r.result == p);

        r = results.call("test.hostEcho", p);
        QVERIFY2(!r.isError(), r.errorMessage.c_str());
        QVERIFY(r.result["params"] == p);
        QVERIFY(r.result["mainThread"].asBool()); // answered on the host thread

        r = results.call("ae.getProjectInfo", obj());
        QCOMPARE(int(*r.errorCode), int(ErrorCode::HostError)); // the fake host's error travels back

        r = results.call("no.such.method", obj());
        QCOMPARE(int(*r.errorCode), int(ErrorCode::UnknownMethod));

        // Heartbeats run on their own.
        QVERIFY(waitUntil([&] { return client.status().lastRoundTripMs >= 0; }, 5000));

        client.stop("test done");
        QVERIFY(waitUntil([&] { return !server.clientConnected(); }, 2000));
    }

    void manyConcurrentRequests()
    {
        const std::wstring name = uniquePipeName();
        FakeHost host;
        PipeServer server(serverConfig(name, &host));
        std::string error;
        QVERIFY(server.start(error));
        host.start(server);
        PipeClient client(clientConfig(name));
        client.start();
        QVERIFY(waitUntil([&] { return connected(client); }, 5000));

        // 2000 transport echoes (some larger than the 64 KiB pipe buffer, so
        // both directions are full at once) and 300 host echoes, all in flight.
        std::map<std::uint64_t, Json> sent;
        std::map<std::uint64_t, bool> isHost;
        for (int i = 0; i < 2300; ++i) {
            Json p = obj();
            p.set("seq", i);
            p.set("pad", bigText(i % 200 == 0 ? 300 * 1024 : std::size_t(i % 700)));
            const bool hostCall = i >= 2000;
            const std::uint64_t t = client.request(hostCall ? "test.hostEcho" : "test.echo", p, 30000);
            sent[t] = p;
            isHost[t] = hostCall;
        }
        Results results(client);
        QVERIFY(waitUntil(
            [&] {
                results.pull();
                return results.done().size() == sent.size();
            },
            30000));
        int bad = 0;
        for (const auto &[token, c] : results.done()) {
            const Json &expected = sent[token];
            const bool ok = !c.response.isError() &&
                            (isHost[token] ? c.response.result["params"] == expected : c.response.result == expected);
            if (!ok && ++bad < 5)
                qWarning() << "bad completion" << token << QString::fromStdString(c.response.errorMessage);
        }
        QCOMPARE(bad, 0);
        QCOMPARE(host.handled.load(), 300);
        QVERIFY(connected(client));
    }

    void hostBusyWhileHeartbeatsContinue()
    {
        const std::wstring name = uniquePipeName();
        FakeHost host;
        PipeServer server(serverConfig(name, &host));
        std::string error;
        QVERIFY(server.start(error));
        host.start(server);
        PipeClient client(clientConfig(name));
        client.start();
        QVERIFY(waitUntil([&] { return connected(client); }, 5000));
        Results results(client);

        host.paused = true; // the host's main thread is blocked
        const auto started = std::chrono::steady_clock::now();
        const Message busy = results.call("test.hostEcho", obj(), 10000);
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        QCOMPARE(int(*busy.errorCode), int(ErrorCode::HostBusy));
        QVERIFY2(ms >= kHostDispatchTimeoutMs - 50 && ms < kHostDispatchTimeoutMs + 1500,
                 QByteArray::number(qint64(ms)).constData());
        // The I/O thread kept answering: still connected, echo works.
        QVERIFY(connected(client));
        QVERIFY(!results.call("test.echo", obj()).isError());

        host.paused = false;
        host.wake();
        const Message ok = results.call("test.hostEcho", obj());
        QVERIFY2(!ok.isError(), ok.errorMessage.c_str());
        QCOMPARE(host.handled.load(), 1); // the timed-out request was never handed out
    }

    void reconnectAfterServerRestart()
    {
        const std::wstring name = uniquePipeName();
        auto server = std::make_unique<PipeServer>(serverConfig(name, nullptr));
        std::string error;
        QVERIFY(server->start(error));
        PipeClient client(clientConfig(name));
        client.start();
        QVERIFY(waitUntil([&] { return connected(client); }, 5000));
        Results results(client);

        // In-flight host request (no host thread: never answered) when the
        // server goes away: it fails with `disconnected`, not a timeout.
        const std::uint64_t pending = client.request("test.hostEcho", obj(), 20000);

        server->stop("restarting");
        QVERIFY(waitUntil([&] { return !connected(client); }, 2000));
        QVERIFY2(detailOf(client).contains(QStringLiteral("goodbye")), qPrintable(detailOf(client)));
        const auto failed = results.wait(pending, 2000);
        QVERIFY(failed.has_value());
        QCOMPARE(int(*failed->response.errorCode), int(ErrorCode::Disconnected));

        // While nothing listens: requests fail immediately.
        QVERIFY(waitUntil([&] { return client.status().state == LinkState::Searching; }, 2000));
        QCOMPARE(int(*results.call("test.echo", obj()).errorCode), int(ErrorCode::Disconnected));
        QVERIFY2(waitUntil([&] { return detailOf(client).contains(QStringLiteral("not running")); }, 2000),
                 qPrintable(detailOf(client)));

        server = std::make_unique<PipeServer>(serverConfig(name, nullptr));
        QVERIFY(server->start(error));
        QVERIFY(waitUntil([&] { return connected(client); }, 3000));
        QCOMPARE(client.status().connections, std::uint64_t{2});
        QVERIFY(!results.call("test.echo", obj()).isError());
    }

    void serverAcceptsNextClient()
    {
        const std::wstring name = uniquePipeName();
        PipeServer server(serverConfig(name, nullptr));
        std::string error;
        QVERIFY(server.start(error));
        for (int round = 1; round <= 3; ++round) {
            PipeClient client(clientConfig(name));
            client.start();
            QVERIFY(waitUntil([&] { return connected(client); }, 5000));
            QCOMPARE(server.connectionCount(), std::uint64_t(round));
            Results results(client);
            QVERIFY(!results.call("test.echo", obj()).isError());
            client.stop("next");
            QVERIFY(waitUntil([&] { return !server.clientConnected(); }, 2000));
        }
    }

    void secondClientIsTurnedAway()
    {
        const std::wstring name = uniquePipeName();
        PipeServer server(serverConfig(name, nullptr));
        std::string error;
        QVERIFY(server.start(error));
        PipeClient first(clientConfig(name));
        first.start();
        QVERIFY(waitUntil([&] { return connected(first); }, 5000));
        PipeClient second(clientConfig(name));
        second.start();
        QVERIFY(waitUntil([&] { return detailOf(second).contains(QStringLiteral("already connected")); }, 3000));
        QVERIFY(!connected(second));
        QVERIFY(connected(first));
        // When the first leaves, the second gets in.
        first.stop("leaving");
        QVERIFY(waitUntil([&] { return connected(second); }, 3000));
    }

    void secondServerIsRefused()
    {
        const std::wstring name = uniquePipeName();
        PipeServer a(serverConfig(name, nullptr));
        PipeServer b(serverConfig(name, nullptr));
        std::string error;
        QVERIFY(a.start(error));
        QVERIFY(!b.start(error));
        QVERIFY2(QString::fromStdString(error).contains(QStringLiteral("already in use")), error.c_str());
    }

    void identityChecks()
    {
        const std::wstring name = uniquePipeName();
        {
            // The server only accepts After Effects' companion app; this test
            // executable is not SpatialAe.exe.
            PipeServerConfig sc = serverConfig(name, nullptr);
            sc.allowedClientImages = {kClientImage};
            PipeServer server(sc);
            std::string error;
            QVERIFY(server.start(error));
            PipeClient client(clientConfig(name));
            client.start();
            QVERIFY(waitUntil([&] { return detailOf(client).contains(QStringLiteral("identity_rejected")); }, 3000));
            QVERIFY2(detailOf(client).contains(QStringLiteral("not an accepted SpatialAe application")),
                     qPrintable(detailOf(client)));
            QVERIFY(!connected(client));
            client.stop("done");
        }
        {
            // The client only talks to After Effects; this process is not AfterFX.exe.
            PipeServer server(serverConfig(name, nullptr));
            std::string error;
            QVERIFY(server.start(error));
            PipeClientConfig cc = clientConfig(name);
            cc.allowedServerImages = {kServerImage};
            PipeClient client(cc);
            client.start();
            QVERIFY(waitUntil([&] { return detailOf(client).contains(QStringLiteral("not After Effects")); }, 3000));
            QVERIFY(!server.clientConnected());
            client.stop("done");
        }
        {
            // Hello claiming another process's pid.
            PipeServer server(serverConfig(name, nullptr));
            std::string error;
            QVERIFY(server.start(error));
            PipeClientConfig cc = clientConfig(name);
            Json info = cc.session.clientInfo;
            info.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()) + 4);
            cc.session.clientInfo = info;
            PipeClient client(cc);
            client.start();
            QVERIFY(waitUntil([&] { return detailOf(client).contains(QStringLiteral("pid does not match")); }, 3000));
            client.stop("done");
        }
    }

    void misbehavingClients()
    {
        const std::wstring name = uniquePipeName();
        PipeServer server(serverConfig(name, nullptr));
        std::string error;
        QVERIFY(server.start(error));

        auto open = [&] {
            HANDLE h = INVALID_HANDLE_VALUE;
            waitUntil(
                [&] {
                    h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
                    return h != INVALID_HANDLE_VALUE;
                },
                3000);
            return h;
        };
        // Reads until the server closes the pipe; returns how long that took.
        auto msUntilClosed = [](HANDLE h) {
            const auto start = std::chrono::steady_clock::now();
            char buf[256];
            DWORD n = 0;
            while (ReadFile(h, buf, sizeof buf, &n, nullptr)) {
            }
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                .count();
        };

        // Garbage instead of a frame: closed at once.
        HANDLE h = open();
        QVERIFY(h != INVALID_HANDLE_VALUE);
        const char junk[] = "GET / HTTP/1.1\r\n\r\n";
        DWORD written = 0;
        WriteFile(h, junk, sizeof junk - 1, &written, nullptr);
        QVERIFY(msUntilClosed(h) < 1500);
        CloseHandle(h);

        // Connects and says nothing: closed after the handshake timeout.
        h = open();
        QVERIFY(h != INVALID_HANDLE_VALUE);
        const auto ms = msUntilClosed(h);
        CloseHandle(h);
        QVERIFY2(ms >= kHandshakeTimeoutMs - 100 && ms < kHandshakeTimeoutMs + 1500,
                 QByteArray::number(qint64(ms)).constData());

        // The server is still healthy.
        PipeClient client(clientConfig(name));
        client.start();
        QVERIFY(waitUntil([&] { return connected(client); }, 5000));
    }

    void clientDetectsSilentServer()
    {
        // A server that answers hello and then stops responding (hung
        // process): the client gives up after its silence timeout.
        const std::wstring name = uniquePipeName();
        HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536,
                                       0, nullptr);
        QVERIFY(pipe != INVALID_HANDLE_VALUE);
        std::thread fake([pipe] {
            if (!ConnectNamedPipe(pipe, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED)
                return;
            FrameDecoder decoder;
            char buf[4096];
            DWORD n = 0;
            std::optional<std::string> payload;
            while (!payload && ReadFile(pipe, buf, sizeof buf, &n, nullptr)) {
                decoder.append(buf, n);
                payload = decoder.next();
            }
            if (!payload)
                return;
            const DecodeResult hello = decodeMessage(*payload);
            Json server = obj();
            server.set("name", kServerName);
            server.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
            Json result = obj();
            result.set("protocol", std::string(kProtocolName));
            result.set("protocolVersion", kProtocolVersion);
            result.set("server", server);
            const std::string frame = encodeFrame(Message::response(1, hello.message->id, result));
            DWORD written = 0;
            WriteFile(pipe, frame.data(), DWORD(frame.size()), &written, nullptr);
            // ...and never read or write again until the client hangs up.
            while (ReadFile(pipe, buf, sizeof buf, &n, nullptr)) {
            }
        });

        PipeClientConfig cc = clientConfig(name);
        cc.session.heartbeatIntervalMs = 100;
        cc.session.silenceTimeoutMs = 600;
        PipeClient client(cc);
        client.start();
        QVERIFY(waitUntil([&] { return connected(client); }, 3000));
        const auto start = std::chrono::steady_clock::now();
        QVERIFY(waitUntil([&] { return !connected(client); }, 3000));
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        QVERIFY2(detailOf(client).contains(QStringLiteral("silent")), qPrintable(detailOf(client)));
        QVERIFY2(ms >= 400 && ms < 1500, QByteArray::number(qint64(ms)).constData());
        client.stop("done");
        fake.join();
        CloseHandle(pipe);
    }

    void aeLinkDeliversOnOwnerThread()
    {
        const std::wstring name = uniquePipeName();
        FakeHost host;
        PipeServer server(serverConfig(name, &host));
        std::string error;
        QVERIFY(server.start(error));
        host.start(server);

        spatialae::ae::AeLink::Options options;
        options.pipeName = name;
        options.requireAfterEffects = false;
        options.clientVersion = "test";
        spatialae::ae::AeLink link(options);
        QSignalSpy stateSpy(&link, &spatialae::ae::AeLink::stateChanged);
        link.start();
        QTRY_COMPARE_WITH_TIMEOUT(link.state(), spatialae::ae::AeLink::State::Connected, 5000);
        QVERIFY(stateSpy.count() >= 1);
        QCOMPARE(link.hostDisplayName(), QStringLiteral("Fake Host 1.0"));

        bool called = false;
        bool onOwnerThread = false;
        Json p = obj();
        p.set("n", 7);
        link.request(QStringLiteral("test.hostEcho"), p, this, [&](const Message &m, qint64) {
            called = true;
            onOwnerThread = QThread::currentThread() == thread() && !m.isError() && m.result["params"] == p;
        });
        QTRY_VERIFY_WITH_TIMEOUT(called, 5000);
        QVERIFY(onOwnerThread);

        // A handler whose context is gone is never called.
        bool orphanCalled = false;
        {
            QObject context;
            link.request(QStringLiteral("test.echo"), p, &context, [&](const Message &, qint64) { orphanCalled = true; });
        }
        QTest::qWait(300);
        QVERIFY(!orphanCalled);

        // Server going away: state change is delivered, pending handlers get `disconnected`.
        host.paused = true;
        bool failedCalled = false;
        link.request(QStringLiteral("test.hostEcho"), p, this, [&](const Message &m, qint64) {
            failedCalled = m.errorCode == ErrorCode::Disconnected;
        });
        QTest::qWait(100);
        server.stop("test");
        QTRY_VERIFY_WITH_TIMEOUT(link.state() != spatialae::ae::AeLink::State::Connected, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(failedCalled, 3000);
        QVERIFY(link.detail().contains(QStringLiteral("goodbye")));
        link.stop(QStringLiteral("test done"));
        QCOMPARE(link.state(), spatialae::ae::AeLink::State::Stopped);
    }
};

QTEST_GUILESS_MAIN(TestIpcPipe)
#include "tst_ipcpipe.moc"
