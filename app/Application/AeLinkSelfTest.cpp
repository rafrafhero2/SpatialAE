#include "Application/AeLinkSelfTest.h"

#include "AeLink.h"
#include "Diagnostics/Logging.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>

#include <algorithm>
#include <map>
#include <optional>
#include <vector>

namespace spatialae::app {

using ae::AeLink;
using ipc::Json;
using ipc::Message;

namespace {

struct Reply
{
    Message message;
    qint64 roundTripMs = 0;
};

QString text(const std::string &s)
{
    return QString::fromStdString(s);
}

QString describe(const Message &m)
{
    if (m.isError())
        return QStringLiteral("%1: %2").arg(text(std::string(ipc::errorCodeName(*m.errorCode))), text(m.errorMessage));
    return text(m.result.dump()).left(400);
}

// One request, waited for in a nested event loop.
Reply call(AeLink &link, const char *method, Json params, int timeoutMs = 5000)
{
    QEventLoop loop;
    std::optional<Reply> reply;
    link.request(QString::fromLatin1(method), std::move(params), &loop,
                 [&](const Message &m, qint64 rtt) {
                     reply = Reply{m, rtt};
                     loop.quit();
                 },
                 timeoutMs);
    if (!reply)
        loop.exec();
    return *reply;
}

// Payload with numbers, nesting and non-ASCII text; `bytes` pads it.
Json payload(int seq, int bytes)
{
    std::string pad;
    const std::string unit = "SpatialAe \xC3\xA4\xC3\xB6\xC3\xBC \xE6\xBC\xA2\xE5\xAD\x97 \xF0\x9F\x8E\xA5 \"q\" \\ \n";
    while (static_cast<int>(pad.size()) < bytes)
        pad += unit;
    Json p(Json::Object{});
    p.set("seq", seq);
    p.set("value", 0.1 + seq * 1e-3);
    p.set("flags", Json(Json::Array{Json(true), Json(false), Json()}));
    Json nested(Json::Object{});
    nested.set("text", pad);
    p.set("nested", nested);
    return p;
}

struct Stats
{
    std::vector<qint64> rtts;
    int failures = 0;

    QString summary() const
    {
        if (rtts.empty())
            return QStringLiteral("no samples");
        std::vector<qint64> s = rtts;
        std::sort(s.begin(), s.end());
        double sum = 0;
        for (qint64 v : s)
            sum += static_cast<double>(v);
        return QStringLiteral("round trip ms: mean %1, median %2, p99 %3, max %4")
            .arg(sum / static_cast<double>(s.size()), 0, 'f', 2)
            .arg(s[s.size() / 2])
            .arg(s[std::min(s.size() - 1, s.size() * 99 / 100)])
            .arg(s.back());
    }
};

class Checks
{
public:
    void check(bool ok, const QString &what, const QString &detail = {})
    {
        if (ok) {
            ++m_pass;
            qCInfo(lcApp).noquote() << "PASS" << what << detail;
        } else {
            ++m_fail;
            qCWarning(lcApp).noquote() << "FAIL" << what << detail;
        }
    }
    [[nodiscard]] int pass() const { return m_pass; }
    [[nodiscard]] int fail() const { return m_fail; }

private:
    int m_pass = 0;
    int m_fail = 0;
};

bool waitForConnection(AeLink &link, int timeoutMs)
{
    if (link.state() == AeLink::State::Connected)
        return true;
    QEventLoop loop;
    QObject::connect(&link, &AeLink::stateChanged, &loop, [&] {
        if (link.state() == AeLink::State::Connected)
            loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    return link.state() == AeLink::State::Connected;
}

// Sends `count` requests at once and waits for all of them.
void burst(AeLink &link, Checks &checks, const char *method, int count, int bigEvery)
{
    QEventLoop loop;
    int done = 0;
    int mismatched = 0;
    int failed = 0;
    QString firstProblem;
    Stats stats;
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < count; ++i) {
        // Every bigEvery-th payload is larger than the 64 KiB pipe buffer.
        const Json params = payload(i, (bigEvery > 0 && i % bigEvery == 0) ? 200 * 1024 : 64 + i % 512);
        const bool host = qstrcmp(method, "test.hostEcho") == 0;
        link.request(QString::fromLatin1(method), params, &loop,
                     [&, params, host](const Message &m, qint64 rtt) {
                         ++done;
                         if (m.isError()) {
                             ++failed;
                             if (firstProblem.isEmpty())
                                 firstProblem = describe(m);
                         } else if (!(host ? m.result["params"] == params && m.result["mainThread"].asBool()
                                           : m.result == params)) {
                             ++mismatched;
                         }
                         stats.rtts.push_back(rtt);
                         if (done == count)
                             loop.quit();
                     },
                     30000);
    }
    if (done < count)
        loop.exec();
    checks.check(failed == 0 && mismatched == 0,
                 QStringLiteral("burst of %1 concurrent %2").arg(count).arg(QString::fromLatin1(method)),
                 QStringLiteral("%1 failed, %2 mismatched, %3 ms total; %4 %5")
                     .arg(failed)
                     .arg(mismatched)
                     .arg(timer.elapsed())
                     .arg(stats.summary(), firstProblem));
}

void sequential(AeLink &link, Checks &checks, const char *method, int count)
{
    Stats stats;
    int mismatched = 0;
    QString firstProblem;
    const bool host = qstrcmp(method, "test.hostEcho") == 0;
    for (int i = 0; i < count; ++i) {
        const Json params = payload(i, 32 + (i * 37) % 2000);
        const Reply r = call(link, method, params);
        if (r.message.isError()) {
            ++stats.failures;
            if (firstProblem.isEmpty())
                firstProblem = describe(r.message);
            continue;
        }
        const bool same = host ? r.message.result["params"] == params && r.message.result["mainThread"].asBool()
                               : r.message.result == params;
        if (!same)
            ++mismatched;
        stats.rtts.push_back(r.roundTripMs);
    }
    checks.check(stats.failures == 0 && mismatched == 0,
                 QStringLiteral("%1 sequential %2").arg(count).arg(QString::fromLatin1(method)),
                 QStringLiteral("%1 failed, %2 mismatched; %3 %4")
                     .arg(stats.failures)
                     .arg(mismatched)
                     .arg(stats.summary(), firstProblem));
}

// Keeps sending while the user quits / restarts After Effects; reports what
// the link saw. Requests while disconnected are expected to fail fast.
void soak(AeLink &link, Checks &checks, int seconds)
{
    qCInfo(lcApp) << "Soak: sending for" << seconds << "s; quit or restart After Effects now to test reconnection";
    struct Counters
    {
        int ok = 0, failed = 0, okAfterReconnect = 0, disconnects = 0, reconnects = 0;
        std::map<QString, int> errors; // "method: code" -> count
    } c;
    const quint64 startConnections = link.connectionCount();
    QEventLoop loop;
    QElapsedTimer timer;
    timer.start();
    AeLink::State last = link.state();
    QObject::connect(&link, &AeLink::stateChanged, &loop, [&] {
        const AeLink::State now = link.state();
        if (last == AeLink::State::Connected && now != AeLink::State::Connected) {
            ++c.disconnects;
            qCInfo(lcApp).noquote() << QStringLiteral("Soak t=%1 s: disconnected (%2)")
                                           .arg(timer.elapsed() / 1000.0, 0, 'f', 1)
                                           .arg(link.detail());
        } else if (now == AeLink::State::Connected && last != AeLink::State::Connected) {
            ++c.reconnects;
            qCInfo(lcApp).noquote() << QStringLiteral("Soak t=%1 s: connected to %2 (connection %3)")
                                           .arg(timer.elapsed() / 1000.0, 0, 'f', 1)
                                           .arg(link.hostDisplayName())
                                           .arg(link.connectionCount());
        }
        last = now;
    });
    int tick = 0;
    QTimer timerTick;
    QObject::connect(&timerTick, &QTimer::timeout, &loop, [&] {
        ++tick;
        const char *method = tick % 10 == 0 ? "ae.getProjectInfo" : tick % 2 ? "test.echo" : "test.hostEcho";
        const bool afterReconnect = link.connectionCount() > startConnections;
        link.request(QString::fromLatin1(method), payload(tick, 100), &loop,
                     [&c, afterReconnect, method](const Message &m, qint64) {
                         if (m.isError()) {
                             ++c.failed;
                             ++c.errors[QStringLiteral("%1: %2").arg(
                                 QString::fromLatin1(method), text(std::string(ipc::errorCodeName(*m.errorCode))))];
                         } else {
                             ++c.ok;
                             if (afterReconnect)
                                 ++c.okAfterReconnect;
                         }
                     });
        if (timer.elapsed() >= seconds * 1000LL)
            loop.quit();
    });
    timerTick.start(100);
    loop.exec();
    timerTick.stop();
    // Let the last requests finish.
    QEventLoop drain;
    QTimer::singleShot(1000, &drain, &QEventLoop::quit);
    drain.exec();

    const QString detail = QStringLiteral("%1 ok, %2 failed (expected while disconnected), %3 disconnects, %4 "
                                          "reconnects, %5 ok after a reconnect")
                               .arg(c.ok)
                               .arg(c.failed)
                               .arg(c.disconnects)
                               .arg(c.reconnects)
                               .arg(c.okAfterReconnect);
    qCInfo(lcApp).noquote() << "Soak:" << detail;
    for (const auto &[what, count] : c.errors)
        qCInfo(lcApp).noquote() << "Soak errors:" << what << "x" << count;
    checks.check(link.state() == AeLink::State::Connected, QStringLiteral("connected at the end of the soak"),
                 detail);
    if (c.reconnects > 0)
        checks.check(c.okAfterReconnect > 0, QStringLiteral("requests succeed after reconnecting"));
}

} // namespace

int runAeLinkSelfTest(AeLink &link, const AeLinkSelfTestOptions &options)
{
    Checks checks;
    QElapsedTimer connectTimer;
    connectTimer.start();
    const bool connected = waitForConnection(link, options.connectTimeoutMs);
    checks.check(connected, QStringLiteral("connect and handshake"),
                 connected ? QStringLiteral("%1 in %2 ms; hello %3")
                                 .arg(link.hostDisplayName())
                                 .arg(connectTimer.elapsed())
                                 .arg(text(link.serverHello().dump()))
                           : link.detail());
    if (!connected)
        return 1;

    sequential(link, checks, "test.echo", options.sequentialCount);
    sequential(link, checks, "test.hostEcho", options.sequentialCount / 2);
    burst(link, checks, "test.echo", options.burstCount, 100);
    burst(link, checks, "test.hostEcho", options.burstCount / 5, 0);

    const Reply info = call(link, "ae.getProjectInfo", Json(Json::Object{}));
    checks.check(!info.message.isError() && info.message.result["open"].isBool(), QStringLiteral("ae.getProjectInfo"),
                 describe(info.message));

    const Reply unknown = call(link, "test.noSuchMethod", Json(Json::Object{}));
    checks.check(unknown.message.errorCode == ipc::ErrorCode::UnknownMethod,
                 QStringLiteral("unknown method gives an error response"), describe(unknown.message));

    // A response bigger than the frame limit must come back as an error, not
    // break the connection.
    Json huge(Json::Object{});
    huge.set("text", std::string(1100 * 1024, 'x'));
    const Reply tooBig = call(link, "test.echo", huge, 10000);
    checks.check(tooBig.message.isError(), QStringLiteral("oversized request is refused"), describe(tooBig.message));
    const Reply after = call(link, "test.echo", payload(1, 10));
    checks.check(!after.message.isError() && link.state() == AeLink::State::Connected,
                 QStringLiteral("link still usable after the oversized request"), describe(after.message));

    // Heartbeats run on their own every kHeartbeatIntervalMs.
    if (link.roundTripMs() < 0) {
        QEventLoop loop;
        QObject::connect(&link, &AeLink::roundTripChanged, &loop, &QEventLoop::quit);
        QTimer::singleShot(static_cast<int>(ipc::kHeartbeatIntervalMs) * 2 + 500, &loop, &QEventLoop::quit);
        loop.exec();
    }
    checks.check(link.roundTripMs() >= 0 && link.state() == AeLink::State::Connected,
                 QStringLiteral("heartbeat measured"), QStringLiteral("last ping %1 ms").arg(link.roundTripMs()));

    if (options.soakSeconds > 0)
        soak(link, checks, options.soakSeconds);

    qCInfo(lcApp).noquote() << QStringLiteral("After Effects link self-test %1: %2 passed, %3 failed")
                                   .arg(checks.fail() == 0 ? QStringLiteral("PASSED") : QStringLiteral("FAILED"))
                                   .arg(checks.pass())
                                   .arg(checks.fail());
    return checks.fail() == 0 ? 0 : 1;
}

} // namespace spatialae::app
