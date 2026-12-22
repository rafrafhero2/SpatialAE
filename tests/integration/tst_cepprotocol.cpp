// The CEP panel's protocol module (integration/cep/js/protocol.js, run in
// Node with fake After Effects handlers) against SpatialAe's real listening
// client (AeLink in CEP mode): handshake, capability list, requests,
// errors, host_busy, fingerprints that agree with the sync planner, and
// goodbye. Skipped when Node is not installed (set SPATIALAE_NODE to its path).

#include "AeCompReader.h"
#include "AeLink.h"
#include "PipeConnection.h"
#include "Protocol.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSync.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>
#include <QtTest/QTest>

#include <optional>

using namespace spatialae;

namespace {

struct Reply
{
    ipc::Message message;
    qint64 ms = 0;
};

Reply call(ae::AeLink &link, const char *method, ipc::Json params, int timeoutMs = 5000)
{
    QEventLoop loop;
    std::optional<Reply> reply;
    QElapsedTimer t;
    t.start();
    link.request(QString::fromLatin1(method), std::move(params), &loop,
                 [&](const ipc::Message &m, qint64) {
                     reply = Reply{m, t.elapsed()};
                     loop.quit();
                 },
                 timeoutMs);
    if (!reply)
        loop.exec();
    return *reply;
}

QString code(const ipc::Message &m)
{
    return m.isError() ? QString::fromLatin1(ipc::errorCodeName(*m.errorCode).data()) : QString();
}

QString fnv1a64(const QByteArray &bytes)
{
    quint64 h = 0xcbf29ce484222325ULL;
    for (const char c : bytes) {
        h ^= static_cast<unsigned char>(c);
        h *= 0x100000001b3ULL;
    }
    return QStringLiteral("%1").arg(h, 16, 16, QLatin1Char('0'));
}

} // namespace

class TestCepProtocol : public QObject
{
    Q_OBJECT

private slots:
    void panelProtocolAgainstListeningClient();
};

void TestCepProtocol::panelProtocolAgainstListeningClient()
{
    QString node = qEnvironmentVariable("SPATIALAE_NODE");
    if (node.isEmpty())
        node = QStandardPaths::findExecutable(QStringLiteral("node"));
    if (node.isEmpty())
        QSKIP("Node.js not found (set SPATIALAE_NODE): the CEP panel protocol test needs it");

    const std::wstring pipe =
        L"\\\\.\\pipe\\spatialae-cep-test-" + std::to_wstring(QCoreApplication::applicationPid());
    ae::AeLink::Options options;
    options.pipeName = pipe;
    options.requireAfterEffects = false; // the peer is node.exe, not CEPHtmlEngine.exe
    options.cepPanel = true;
    options.clientVersion = "test";
    ae::AeLink link(options);
    link.start();

    QProcess peer;
    peer.setProcessChannelMode(QProcess::SeparateChannels);
    peer.start(node, {QStringLiteral(SPATIALAE_TEST_DIR "/cep_panel_peer.js"),
                      QStringLiteral(SPATIALAE_CEP_DIR "/js/protocol.js"), QString::fromStdWString(pipe)});
    QVERIFY2(peer.waitForStarted(5000), qPrintable(peer.errorString()));
    QVERIFY(peer.waitForReadyRead(10000));
    const QByteArray first = peer.readLine();
    const QJsonObject info = QJsonDocument::fromJson(first).object();
    QVERIFY2(!info.isEmpty(), first.constData());

    // The panel derives the pipe name exactly as SpatialAe does.
    QCOMPARE(info.value(QStringLiteral("pipeName")).toString(),
             QString::fromStdWString(ipc::win::cepPipeNameFor(L"Ada L.\u00f6-x_9")));
    // Canonical JSON (sorted keys) and FNV-1a 64 over its UTF-8.
    const QString canonical = info.value(QStringLiteral("canonical")).toString();
    QCOMPARE(canonical, QStringLiteral("{\"a\":{\"c\":true,\"d\":null},\"b\":[1,2.5,\"x\"]}"));
    QCOMPARE(info.value(QStringLiteral("fingerprint")).toString(), fnv1a64(canonical.toUtf8()));

    // Handshake: SpatialAe checks the server name and that the hello pid is
    // the process connected to the pipe.
    QTRY_VERIFY_WITH_TIMEOUT(link.state() == ae::AeLink::State::Connected, 15000);
    QCOMPARE(QString::fromStdString(link.serverHello()["server"]["name"].asString()),
             QString::fromLatin1(ipc::kCepServerName));
    QCOMPARE(link.serverHello()["server"]["pid"].asInteger(1, 0xFFFFFFFF).value_or(0),
             static_cast<std::int64_t>(peer.processId()));
    QVERIFY(link.supports(QStringLiteral("ae.readComp")));
    QVERIFY(link.supports(QStringLiteral("ae.compState")));
    QVERIFY(link.supports(QStringLiteral("ae.getActiveCamera")));
    QVERIFY(!link.supports(QStringLiteral("ae.applyEdits")));

    // Unicode survives both directions (U+2028 included).
    ipc::Json echo(ipc::Json::Object{});
    echo.set("text", std::string("caf\xC3\xA9 \xE2\x80\xA8 \xF0\x9F\x8E\xA5"));
    const Reply e = call(link, "test.echo", echo);
    QVERIFY2(!e.message.isError(), qPrintable(code(e.message)));
    QVERIFY(e.message.result == echo);

    // A read: the shape the parser takes, keyframes in seconds only.
    const Reply r = call(link, "ae.readComp", ipc::Json(ipc::Json::Object{}));
    QVERIFY2(!r.message.isError(), qPrintable(QString::fromStdString(r.message.errorMessage)));
    const QJsonObject data = ae::toQJsonValue(r.message.result).toObject();
    const sync::AeParseResult parsed = sync::parseAeComp(data);
    QVERIFY2(parsed.snapshot.has_value(), qPrintable(parsed.error));
    const sync::AeCompSnapshot &snap = *parsed.snapshot;
    QCOMPARE(snap.comp.record.value(QStringLiteral("adapter")).toString(), QStringLiteral("cep"));
    QCOMPARE(snap.comp.name, QStringLiteral("Caf\u00e9 \u2028 Comp"));
    QCOMPARE(snap.layers.size(), 2);
    QCOMPARE(snap.layers[0].position.keyframes.size(), 2);
    QVERIFY(!snap.layers[0].position.keyframes[1].exactTime);
    QCOMPARE(snap.layers[0].position.keyframes[1].t.seconds(), 1.5);

    // Change detection: the panel's fingerprints agree with its own read.
    const Reply s = call(link, "ae.compState", ipc::Json(ipc::Json::Object{}));
    QVERIFY(!s.message.isError());
    const sync::AeCompStateParse state = sync::parseAeCompState(ae::toQJsonValue(s.message.result).toObject());
    QVERIFY2(state.state.has_value(), qPrintable(state.error));
    const sync::AeSyncPlan plan = sync::planSync(snap, *state.state);
    QVERIFY2(plan.action == sync::AeSyncAction::None, qPrintable(plan.reason));

    // Errors.
    ipc::Json missing(ipc::Json::Object{});
    missing.set("compId", 99);
    QCOMPARE(code(call(link, "ae.readComp", missing).message), QStringLiteral("not_found"));
    const Reply failed = call(link, "ae.fails", ipc::Json(ipc::Json::Object{}));
    QCOMPARE(code(failed.message), QStringLiteral("host_error"));
    QCOMPARE(QString::fromStdString(failed.message.errorMessage), QStringLiteral("boom"));
    QCOMPARE(code(call(link, "ae.applyEdits", ipc::Json(ipc::Json::Object{})).message), QStringLiteral("unknown_method"));
    // A script After Effects never runs: host_busy after 4 s, not a hang.
    const Reply busy = call(link, "ae.getActiveCamera", ipc::Json(ipc::Json::Object{}), 8000);
    QCOMPARE(code(busy.message), QStringLiteral("host_busy"));
    QVERIFY(busy.ms >= 3500);
    // Heartbeats kept the connection while it waited.
    QCOMPARE(link.state(), ae::AeLink::State::Connected);

    // SpatialAe closes: the panel hears goodbye.
    link.stop(QStringLiteral("test finished"));
    QVERIFY(peer.waitForFinished(10000));
    QCOMPARE(peer.exitCode(), 0);
}

QTEST_GUILESS_MAIN(TestCepProtocol)
#include "tst_cepprotocol.moc"
