// JSON, message validation, framing and the session state machines of the
// SpatialAe <-> After Effects protocol. No pipes: time is passed in explicitly.

#include "Json.h"
#include "Protocol.h"
#include "Session.h"

#include <QtTest/QTest>

using namespace spatialae::ipc;

namespace {

QString q(const std::string &s)
{
    return QString::fromStdString(s);
}

Json obj()
{
    return Json(Json::Object{});
}

Json helloParams(int minV = kMinProtocolVersion, int maxV = kProtocolVersion, std::int64_t pid = 1234)
{
    Json client = obj();
    client.set("name", kClientName);
    client.set("version", "1.0");
    client.set("pid", pid);
    Json p = obj();
    p.set("protocol", std::string(kProtocolName));
    p.set("minVersion", minV);
    p.set("maxVersion", maxV);
    p.set("client", client);
    return p;
}

ServerConfig serverConfig()
{
    ServerConfig c;
    Json server = obj();
    server.set("name", kServerName);
    server.set("version", "1.0");
    server.set("pid", 99);
    c.serverInfo = server;
    c.hostInfo = obj();
    c.applicationMethods = {"ae.getProjectInfo"};
    return c;
}

ClientConfig clientConfig()
{
    ClientConfig c;
    Json client = obj();
    client.set("name", kClientName);
    client.set("version", "1.0");
    client.set("pid", 1234);
    c.clientInfo = client;
    return c;
}

// Delivers every message of `out` to the other session through the wire
// format (encode, frame, decode), like the transport does.
template <typename Session>
SessionOutput deliver(const SessionOutput &out, Session &to, std::int64_t now)
{
    SessionOutput replies;
    FrameDecoder decoder;
    for (const Message &m : out.send) {
        const std::string frame = encodeFrame(m);
        decoder.append(frame.data(), frame.size());
    }
    while (auto payload = decoder.next()) {
        DecodeResult d = decodeMessage(*payload);
        SessionOutput r = d.message ? to.onMessage(*d.message, now) : to.onDecodeError(d, now);
        for (Message &m : r.send)
            replies.send.push_back(std::move(m));
        if (r.close) {
            replies.close = true;
            replies.closeReason = r.closeReason;
        }
    }
    return replies;
}

const Message *findReply(const SessionOutput &out, std::int64_t replyTo)
{
    for (const Message &m : out.send) {
        if (m.kind == MessageKind::Response && m.replyTo == replyTo)
            return &m;
    }
    return nullptr;
}

} // namespace

class TestIpcProtocol : public QObject
{
    Q_OBJECT

private slots:
    // ---- JSON -------------------------------------------------------------
    void jsonRoundTrip()
    {
        Json o = obj();
        o.set("int", 42);
        o.set("neg", -7.25);
        o.set("big", std::int64_t{9007199254740991});
        o.set("tiny", 1e-300);
        o.set("text", "a\"b\\c\n\t\x01 \xC3\xA4 \xF0\x9F\x8E\xA5");
        o.set("list", Json(Json::Array{Json(true), Json(false), Json(), Json(0.1)}));
        const std::string text = o.dump();
        const JsonParseResult back = parseJson(text);
        QVERIFY2(back.value.has_value(), back.error.c_str());
        QVERIFY(*back.value == o);
        QCOMPARE(q(back.value->dump()), q(text));
        QCOMPARE((*back.value)["neg"].asNumber(), -7.25);
        QCOMPARE((*back.value)["list"].asArray()[3].asNumber(), 0.1); // shortest round-trip digits
    }

    void jsonEscapes()
    {
        const auto r = parseJson("{\"s\":\"\\u00e4\\ud83c\\udfa5\\/\\b\\f\\n\\r\\t\\\"\\\\\"}");
        QVERIFY2(r.value.has_value(), r.error.c_str());
        QCOMPARE(q((*r.value)["s"].asString()), QStringLiteral("ä🎥/\b\f\n\r\t\"\\"));
    }

    void jsonRejects_data()
    {
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("empty") << QByteArray("");
        QTest::newRow("trailing data") << QByteArray("{} x");
        QTest::newRow("trailing comma") << QByteArray("[1,]");
        QTest::newRow("single quotes") << QByteArray("{'a':1}");
        QTest::newRow("leading zero") << QByteArray("01");
        QTest::newRow("bare dot") << QByteArray("1.");
        QTest::newRow("nan") << QByteArray("NaN");
        QTest::newRow("overflow") << QByteArray("1e999");
        QTest::newRow("control char") << QByteArray("\"a\x01\"");
        QTest::newRow("bad escape") << QByteArray("\"\\x\"");
        QTest::newRow("lone high surrogate") << QByteArray("\"\\ud83c\"");
        QTest::newRow("lone low surrogate") << QByteArray("\"\\udfa5\"");
        QTest::newRow("invalid utf8") << QByteArray("\"\xC3\x28\"");
        QTest::newRow("overlong utf8") << QByteArray("\"\xC0\xAF\"");
        QTest::newRow("utf8 surrogate") << QByteArray("\"\xED\xA0\x80\"");
        QTest::newRow("truncated utf8") << QByteArray("\"\xE6\xBC\"");
        QTest::newRow("duplicate key") << QByteArray("{\"a\":1,\"a\":2}");
        QTest::newRow("unterminated") << QByteArray("{\"a\":[1,2");
        QTest::newRow("too deep") << QByteArray(40, '[') + QByteArray(40, ']');
    }
    void jsonRejects()
    {
        QFETCH(QByteArray, text);
        const auto r = parseJson(std::string_view(text.constData(), static_cast<std::size_t>(text.size())));
        QVERIFY(!r.value.has_value());
        QVERIFY(!r.error.empty());
    }

    void jsonLimits()
    {
        JsonParseLimits limits;
        limits.maxStringBytes = 10;
        QVERIFY(!parseJson("\"01234567890123\"", limits).value);
        QVERIFY(parseJson("\"0123456789\"", limits).value);
        limits = {};
        limits.maxElements = 5;
        QVERIFY(!parseJson("[1,2,3,4,5,6]", limits).value);
    }

    void jsonCopyOnWrite()
    {
        Json a = obj();
        a.set("x", 1);
        Json b = a;
        b.set("x", 2);
        QCOMPARE(a["x"].asNumber(), 1.0);
        QCOMPARE(b["x"].asNumber(), 2.0);
    }

    void jsonInteger()
    {
        QCOMPARE(Json(5.0).asInteger(0, 10).value_or(-1), 5);
        QVERIFY(!Json(5.5).asInteger(0, 10));
        QVERIFY(!Json(11).asInteger(0, 10));
        QVERIFY(!Json("5").asInteger(0, 10));
    }

    // ---- Messages ---------------------------------------------------------
    void messageRoundTrip()
    {
        Json params = obj();
        params.set("a", 1);
        for (const Message &m : {Message::request(7, "test.echo", params), Message::event(8, "goodbye", params),
                                 Message::response(9, 7, params),
                                 Message::error(10, 7, ErrorCode::HostBusy, "busy")}) {
            const std::string frame = encodeFrame(m);
            const DecodeResult d = decodeMessage(std::string_view(frame).substr(4));
            QVERIFY2(d.message.has_value(), d.error.c_str());
            QCOMPARE(int(d.message->kind), int(m.kind));
            QCOMPARE(d.message->id, m.id);
            QCOMPARE(q(d.message->method), q(m.method));
            QCOMPARE(d.message->replyTo, m.replyTo);
            QCOMPARE(d.message->errorCode.has_value(), m.errorCode.has_value());
            if (m.kind == MessageKind::Response && !m.isError())
                QVERIFY(d.message->result == params);
            if (m.kind != MessageKind::Response)
                QVERIFY(d.message->params == params);
        }
    }

    void messageValidation_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<int>("code");
        QTest::addColumn<qint64>("requestId");
        const int invalid = int(ErrorCode::InvalidMessage);
        QTest::newRow("not json") << QByteArray("{") << int(ErrorCode::InvalidJson) << qint64(0);
        QTest::newRow("array") << QByteArray("[]") << invalid << qint64(0);
        QTest::newRow("no version") << QByteArray("{\"kind\":\"request\",\"id\":1,\"method\":\"ping\"}") << invalid
                                    << qint64(1);
        QTest::newRow("future version") << QByteArray("{\"v\":99,\"kind\":\"request\",\"id\":3,\"method\":\"ping\"}")
                                        << int(ErrorCode::UnsupportedVersion) << qint64(3);
        QTest::newRow("zero id") << QByteArray("{\"v\":1,\"kind\":\"request\",\"id\":0,\"method\":\"ping\"}") << invalid
                                 << qint64(0);
        QTest::newRow("fraction id") << QByteArray("{\"v\":1,\"kind\":\"request\",\"id\":1.5,\"method\":\"ping\"}")
                                     << invalid << qint64(0);
        QTest::newRow("huge id") << QByteArray("{\"v\":1,\"kind\":\"request\",\"id\":9007199254740992,\"method\":\"p\"}")
                                 << invalid << qint64(0);
        QTest::newRow("bad kind") << QByteArray("{\"v\":1,\"kind\":\"notify\",\"id\":4,\"method\":\"ping\"}") << invalid
                                  << qint64(4);
        QTest::newRow("bad method") << QByteArray("{\"v\":1,\"kind\":\"request\",\"id\":5,\"method\":\"a b\"}") << invalid
                                    << qint64(5);
        QTest::newRow("empty method") << QByteArray("{\"v\":1,\"kind\":\"request\",\"id\":5,\"method\":\"\"}") << invalid
                                      << qint64(5);
        QTest::newRow("params array") << QByteArray("{\"v\":1,\"kind\":\"request\",\"id\":6,\"method\":\"x\",\"params\":[]}")
                                      << invalid << qint64(6);
        // Malformed responses are never answered: no request id.
        QTest::newRow("result and error")
            << QByteArray("{\"v\":1,\"kind\":\"response\",\"id\":2,\"replyTo\":1,\"result\":{},\"error\":{\"code\":\"timeout\",\"message\":\"\"}}")
            << invalid << qint64(0);
        QTest::newRow("neither result nor error")
            << QByteArray("{\"v\":1,\"kind\":\"response\",\"id\":2,\"replyTo\":1}") << invalid << qint64(0);
        QTest::newRow("unknown error code")
            << QByteArray("{\"v\":1,\"kind\":\"response\",\"id\":2,\"replyTo\":1,\"error\":{\"code\":\"oops\",\"message\":\"\"}}")
            << invalid << qint64(0);
        QTest::newRow("no replyTo") << QByteArray("{\"v\":1,\"kind\":\"response\",\"id\":2,\"result\":{}}") << invalid
                                    << qint64(0);
    }
    void messageValidation()
    {
        QFETCH(QByteArray, json);
        QFETCH(int, code);
        QFETCH(qint64, requestId);
        const DecodeResult d = decodeMessage(std::string_view(json.constData(), static_cast<std::size_t>(json.size())));
        QVERIFY(!d.message.has_value());
        QCOMPARE(int(d.errorCode), code);
        QCOMPARE(qint64(d.requestId), requestId);
        QVERIFY(!d.error.empty());
    }

    void frameLimitsApplyInsideJson()
    {
        // One string may fill almost the whole frame.
        Json p = obj();
        p.set("text", std::string(kMaxFrameBytes - 200, 'x'));
        std::string frame = encodeFrame(Message::request(1, "test.echo", p));
        QVERIFY(frame.size() - 4 <= kMaxFrameBytes);
        QVERIFY(decodeMessage(std::string_view(frame).substr(4)).message.has_value());
        // Too many values in a small frame is refused.
        Json::Array many(kMaxJsonValues, Json(0));
        p = obj();
        p.set("list", Json(std::move(many)));
        frame = encodeFrame(Message::request(1, "test.echo", p));
        QVERIFY(frame.size() - 4 <= kMaxFrameBytes);
        const DecodeResult d = decodeMessage(std::string_view(frame).substr(4));
        QVERIFY(!d.message.has_value());
        QCOMPARE(int(d.errorCode), int(ErrorCode::InvalidJson));
    }

    void missingParamsBecomeEmptyObject()
    {
        const DecodeResult d = decodeMessage("{\"v\":1,\"kind\":\"request\",\"id\":1,\"method\":\"ping\"}");
        QVERIFY(d.message.has_value());
        QVERIFY(d.message->params.isObject());
    }

    void errorCodeNames()
    {
        for (int i = 0; i <= int(ErrorCode::Disconnected); ++i) {
            const auto code = ErrorCode(i);
            QCOMPARE(int(errorCodeFromName(errorCodeName(code)).value()), i);
        }
        QVERIFY(!errorCodeFromName("nope"));
    }

    // ---- Framing ----------------------------------------------------------
    void framesSplitAndJoined()
    {
        std::string stream;
        for (int i = 1; i <= 50; ++i)
            stream += encodeFrame(Message::request(i, "test.echo"));
        FrameDecoder decoder;
        int count = 0;
        // Byte by byte, then everything else at once.
        for (std::size_t i = 0; i < 37; ++i) {
            decoder.append(stream.data() + i, 1);
            while (decoder.next())
                ++count;
        }
        decoder.append(stream.data() + 37, stream.size() - 37);
        while (auto p = decoder.next()) {
            ++count;
            QVERIFY(decodeMessage(*p).message.has_value());
        }
        QCOMPARE(count, 50);
        QCOMPARE(int(decoder.buffered()), 0);
        QVERIFY(!decoder.failed());
    }

    void oversizedAndEmptyFramesFail()
    {
        for (std::uint32_t n : {0u, kMaxFrameBytes + 1}) {
            FrameDecoder decoder;
            const char header[4] = {char(n & 0xFF), char((n >> 8) & 0xFF), char((n >> 16) & 0xFF),
                                    char((n >> 24) & 0xFF)};
            decoder.append(header, 4);
            QVERIFY(!decoder.next());
            QVERIFY(decoder.failed());
        }
    }

    // ---- Server session ---------------------------------------------------
    void handshakeAndBuiltIns()
    {
        ServerSession server(serverConfig());
        server.begin(0);
        SessionOutput out = server.onMessage(Message::request(1, method::kHello, helloParams()), 10);
        QCOMPARE(int(server.state()), int(ServerSession::State::Connected));
        QVERIFY(!out.close);
        const Message *hello = findReply(out, 1);
        QVERIFY(hello && !hello->isError());
        QCOMPARE(hello->result["protocolVersion"].asNumber(), double(kProtocolVersion));
        QCOMPARE(q(hello->result["server"]["name"].asString()), QString::fromLatin1(kServerName));
        QVERIFY(hello->result["timing"]["heartbeatIntervalMs"].isNumber());

        out = server.onMessage(Message::request(2, method::kPing), 20);
        QVERIFY(findReply(out, 2) && !findReply(out, 2)->isError());

        Json p = obj();
        p.set("x", "y");
        out = server.onMessage(Message::request(3, method::kEcho, p), 30);
        QVERIFY(findReply(out, 3)->result == p);

        out = server.onMessage(Message::request(4, "no.such"), 40);
        QCOMPARE(int(*findReply(out, 4)->errorCode), int(ErrorCode::UnknownMethod));

        // Host methods are forwarded, not answered.
        out = server.onMessage(Message::request(5, "ae.getProjectInfo"), 50);
        QVERIFY(out.send.empty());
        const auto fwd = server.takeForwarded();
        QCOMPARE(int(fwd.size()), 1);
        QCOMPARE(fwd[0].id, std::int64_t{5});

        out = server.onMessage(Message::request(6, method::kHello, helloParams()), 60);
        QCOMPARE(int(*findReply(out, 6)->errorCode), int(ErrorCode::AlreadyConnected));
    }

    void responseIdsIncrease()
    {
        ServerSession server(serverConfig());
        server.begin(0);
        std::int64_t last = 0;
        SessionOutput out = server.onMessage(Message::request(1, method::kHello, helloParams()), 0);
        for (int i = 2; i < 20; ++i) {
            const SessionOutput o = server.onMessage(Message::request(i, method::kPing), i);
            out.send.insert(out.send.end(), o.send.begin(), o.send.end());
        }
        for (const Message &m : out.send) {
            QVERIFY(m.id > last);
            last = m.id;
        }
        // A repeated or lower peer id is refused.
        const SessionOutput again = server.onMessage(Message::request(5, method::kPing), 100);
        QCOMPARE(int(*findReply(again, 5)->errorCode), int(ErrorCode::InvalidMessage));
    }

    void requestBeforeHelloCloses()
    {
        ServerSession server(serverConfig());
        server.begin(0);
        const SessionOutput out = server.onMessage(Message::request(1, method::kPing), 0);
        QCOMPARE(int(*findReply(out, 1)->errorCode), int(ErrorCode::HandshakeRequired));
        QVERIFY(out.close);
    }

    void helloChecks_data()
    {
        QTest::addColumn<int>("minVersion");
        QTest::addColumn<int>("maxVersion");
        QTest::addColumn<QString>("protocol");
        QTest::addColumn<bool>("dropPid");
        QTest::addColumn<int>("code");
        QTest::newRow("too new") << kProtocolVersion + 1 << kProtocolVersion + 3 << "spatialae-ae" << false
                                 << int(ErrorCode::UnsupportedVersion);
        QTest::newRow("too old") << 0 << 0 << "spatialae-ae" << false << int(ErrorCode::UnsupportedVersion);
        QTest::newRow("inverted range") << 2 << 1 << "spatialae-ae" << false << int(ErrorCode::UnsupportedVersion);
        QTest::newRow("other protocol") << 1 << 1 << "something" << false << int(ErrorCode::IdentityRejected);
        QTest::newRow("no pid") << 1 << 1 << "spatialae-ae" << true << int(ErrorCode::InvalidParams);
    }
    void helloChecks()
    {
        QFETCH(int, minVersion);
        QFETCH(int, maxVersion);
        QFETCH(QString, protocol);
        QFETCH(bool, dropPid);
        QFETCH(int, code);
        Json p = helloParams(minVersion, maxVersion);
        p.set("protocol", protocol.toStdString());
        if (dropPid) {
            Json client = p["client"];
            client.set("pid", Json());
            p.set("client", client);
        }
        ServerSession server(serverConfig());
        server.begin(0);
        const SessionOutput out = server.onMessage(Message::request(1, method::kHello, p), 0);
        QVERIFY(out.close);
        QCOMPARE(int(*findReply(out, 1)->errorCode), code);
        QCOMPARE(int(server.state()), int(ServerSession::State::Closed));
    }

    void versionNegotiationPicksHighestCommon()
    {
        ServerSession server(serverConfig());
        server.begin(0);
        const SessionOutput out =
            server.onMessage(Message::request(1, method::kHello, helloParams(1, kProtocolVersion + 5)), 0);
        QCOMPARE(findReply(out, 1)->result["protocolVersion"].asNumber(), double(kProtocolVersion));
    }

    void identityRejected()
    {
        ServerConfig c = serverConfig();
        c.validateClient = [](const Json &hello) -> std::string {
            return hello["client"]["name"].asString() == "SpatialAe" ? "" : "wrong app";
        };
        ServerSession server(c);
        server.begin(0);
        Json p = helloParams();
        Json client = p["client"];
        client.set("name", "Imposter");
        p.set("client", client);
        const SessionOutput out = server.onMessage(Message::request(1, method::kHello, p), 0);
        QVERIFY(out.close);
        QCOMPARE(int(*findReply(out, 1)->errorCode), int(ErrorCode::IdentityRejected));
        QCOMPARE(q(findReply(out, 1)->errorMessage), QStringLiteral("wrong app"));
    }

    void serverTimeouts()
    {
        ServerConfig c = serverConfig();
        c.handshakeTimeoutMs = 100;
        c.silenceTimeoutMs = 500;
        ServerSession server(c);
        server.begin(1000);
        QVERIFY(!server.tick(1100).close);
        QVERIFY(server.tick(1101).close); // no hello in time

        server.begin(0);
        server.onMessage(Message::request(1, method::kHello, helloParams()), 0);
        QVERIFY(!server.tick(500).close);
        server.onMessage(Message::request(2, method::kPing), 400);
        QVERIFY(!server.tick(900).close);
        const SessionOutput out = server.tick(901);
        QVERIFY(out.close);
        QVERIFY(out.closeReason.find("silent") != std::string::npos);
    }

    void decodeErrors()
    {
        ServerSession server(serverConfig());
        server.begin(0);
        server.onMessage(Message::request(1, method::kHello, helloParams()), 0);
        // Schema error with a readable id: answered, connection kept.
        DecodeResult schema = decodeMessage("{\"v\":1,\"kind\":\"request\",\"id\":9,\"method\":\"a b\"}");
        SessionOutput out = server.onDecodeError(schema, 1);
        QVERIFY(!out.close);
        QCOMPARE(int(*findReply(out, 9)->errorCode), int(ErrorCode::InvalidMessage));
        // Not JSON: closed.
        out = server.onDecodeError(decodeMessage("{nope"), 2);
        QVERIFY(out.close);
    }

    void goodbyeEndsBothWays()
    {
        ServerSession server(serverConfig());
        server.begin(0);
        server.onMessage(Message::request(1, method::kHello, helloParams()), 0);
        const SessionOutput bye = server.shutdown("AE quitting");
        QVERIFY(bye.close);
        QCOMPARE(int(bye.send.size()), 1);
        QCOMPARE(int(bye.send[0].kind), int(MessageKind::Event));
        QCOMPARE(q(bye.send[0].params["reason"].asString()), QStringLiteral("AE quitting"));

        ServerSession server2(serverConfig());
        server2.begin(0);
        server2.onMessage(Message::request(1, method::kHello, helloParams()), 0);
        Json p = obj();
        p.set("reason", "app closing");
        const SessionOutput closed = server2.onMessage(Message::event(2, method::kGoodbye, p), 1);
        QVERIFY(closed.close);
        QCOMPARE(int(server2.state()), int(ServerSession::State::Closed));
    }

    // ---- Client session ---------------------------------------------------
    void clientAgainstServer()
    {
        ServerSession server(serverConfig());
        ClientSession client(clientConfig());
        server.begin(0);
        SessionOutput toServer = client.begin(0);
        QCOMPARE(int(client.state()), int(ClientSession::State::Handshaking));
        SessionOutput toClient = deliver(toServer, server, 1);
        deliver(toClient, client, 2);
        QCOMPARE(int(client.state()), int(ClientSession::State::Connected));
        QCOMPARE(q(client.serverHello()["server"]["name"].asString()), QString::fromLatin1(kServerName));

        // Requests complete with their own response, in any order.
        SessionOutput out;
        Json a = obj();
        a.set("n", 1);
        const std::int64_t idA = client.request(method::kEcho, a, 10, out);
        const std::int64_t idB = client.request("ae.getProjectInfo", obj(), 10, out);
        QVERIFY(idA > 0 && idB > idA);
        toClient = deliver(out, server, 11);
        const auto forwarded = server.takeForwarded();
        QCOMPARE(int(forwarded.size()), 1);
        SessionOutput hostReply;
        Json r = obj();
        r.set("open", true);
        hostReply.send.push_back(server.makeResponse(forwarded[0].id, r));
        deliver(hostReply, client, 15); // B first
        deliver(toClient, client, 16);  // then A
        const auto done = client.takeCompletions();
        QCOMPARE(int(done.size()), 2);
        QCOMPARE(done[0].requestId, idB);
        QVERIFY(done[0].response.result["open"].asBool());
        QCOMPARE(done[0].roundTripMs, std::int64_t{5});
        QCOMPARE(done[1].requestId, idA);
        QVERIFY(done[1].response.result == a);
    }

    void clientHeartbeatAndTimeouts()
    {
        ClientConfig c = clientConfig();
        c.heartbeatIntervalMs = 100;
        c.silenceTimeoutMs = 350;
        ServerSession server(serverConfig());
        ClientSession client(c);
        server.begin(0);
        deliver(deliver(client.begin(0), server, 0), client, 0);
        QCOMPARE(int(client.state()), int(ClientSession::State::Connected));

        // Pings go out every heartbeat interval; the server answers them.
        SessionOutput t = client.tick(50);
        QVERIFY(t.send.empty());
        t = client.tick(100);
        QCOMPARE(int(t.send.size()), 1);
        QCOMPARE(q(t.send[0].method), QStringLiteral("ping"));
        deliver(deliver(t, server, 101), client, 103);
        QCOMPARE(client.lastRoundTripMs(), std::int64_t{3});
        QVERIFY(client.takeCompletions().empty()); // pings are internal

        // A request with no answer times out locally.
        SessionOutput out;
        const std::int64_t id = client.request(method::kEcho, obj(), 110, out, 50);
        client.tick(159);
        QVERIFY(client.takeCompletions().empty());
        client.tick(160);
        auto done = client.takeCompletions();
        QCOMPARE(int(done.size()), 1);
        QCOMPARE(done[0].requestId, id);
        QCOMPARE(int(*done[0].response.errorCode), int(ErrorCode::Timeout));
        // Its late response is ignored.
        deliver(deliver(out, server, 170), client, 171);
        QVERIFY(client.takeCompletions().empty());

        // Silence: nothing received for longer than the timeout closes.
        client.request(method::kEcho, obj(), 200, out, 10000);
        SessionOutput closed = client.tick(171 + 351);
        QVERIFY(closed.close);
        QCOMPARE(int(client.state()), int(ClientSession::State::Closed));
        done = client.takeCompletions();
        QCOMPARE(int(done.size()), 1);
        QCOMPARE(int(*done[0].response.errorCode), int(ErrorCode::Disconnected));
    }

    void clientHandshakeFailures()
    {
        // Server refuses: client closes with the reason.
        ServerConfig sc = serverConfig();
        sc.validateClient = [](const Json &) { return std::string("not you"); };
        ServerSession server(sc);
        ClientSession client(clientConfig());
        server.begin(0);
        const SessionOutput out = deliver(deliver(client.begin(0), server, 0), client, 0);
        QVERIFY(out.close);
        QVERIFY(client.closeReason().find("identity_rejected") != std::string::npos);
        QVERIFY(client.closeReason().find("not you") != std::string::npos);

        // Client refuses the server.
        ClientConfig cc = clientConfig();
        cc.validateServer = [](const Json &) { return std::string("not AE"); };
        ServerSession server2(serverConfig());
        ClientSession client2(cc);
        server2.begin(0);
        const SessionOutput out2 = deliver(deliver(client2.begin(0), server2, 0), client2, 0);
        QVERIFY(out2.close);
        QVERIFY(client2.closeReason().find("not AE") != std::string::npos);

        // No hello response in time.
        ClientConfig slow = clientConfig();
        slow.handshakeTimeoutMs = 100;
        ClientSession client3(slow);
        client3.begin(0);
        QVERIFY(!client3.tick(99).close);
        QVERIFY(client3.tick(100).close);
    }

    void clientRequestWhenNotConnected()
    {
        ClientSession client(clientConfig());
        SessionOutput out;
        QCOMPARE(client.request(method::kEcho, obj(), 0, out), std::int64_t{0});
        QVERIFY(out.send.empty());
        const auto done = client.takeCompletions();
        QCOMPARE(int(done.size()), 1);
        QCOMPARE(int(*done[0].response.errorCode), int(ErrorCode::Disconnected));
    }

    void serverGoodbyeClosesClient()
    {
        ServerSession server(serverConfig());
        ClientSession client(clientConfig());
        server.begin(0);
        deliver(deliver(client.begin(0), server, 0), client, 0);
        SessionOutput out;
        client.request(method::kEcho, obj(), 1, out);
        const SessionOutput closed = deliver(server.shutdown("quitting"), client, 2);
        QVERIFY(closed.close);
        QVERIFY(client.closeReason().find("quitting") != std::string::npos);
        const auto done = client.takeCompletions();
        QCOMPARE(int(done.size()), 1);
        QCOMPARE(int(*done[0].response.errorCode), int(ErrorCode::Disconnected));
    }
};

QTEST_GUILESS_MAIN(TestIpcProtocol)
#include "tst_ipcprotocol.moc"
