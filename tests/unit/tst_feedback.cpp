#include "ViewModels/Feedback.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using spatialae::ui::Feedback;

namespace {

// Answers one kind of answer to every request and keeps the last request.
class Server : public QTcpServer
{
public:
    explicit Server(QByteArray answer) : m_answer(std::move(answer))
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s] {
                request += s->readAll();
                const qsizetype end = request.indexOf("\r\n\r\n");
                if (end < 0)
                    return;
                const QByteArray head = request.left(end).toLower();
                const qsizetype at = head.indexOf("content-length: ");
                const int length = at < 0 ? 0 : head.mid(at + 16, head.indexOf("\r\n", at) < 0
                                                                       ? -1 : head.indexOf("\r\n", at) - at - 16).toInt();
                if (request.size() < end + 4 + length || m_answer.isEmpty()) // empty: never answers
                    return;
                body = QJsonDocument::fromJson(request.mid(end + 4)).object();
                s->write(m_answer);
                s->disconnectFromHost();
            });
        });
    }
    [[nodiscard]] QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/f/test").arg(serverPort())); }

    QByteArray request;
    QJsonObject body;

private:
    QByteArray m_answer;
};

QByteArray answer(const QByteArray &status, const QByteArray &body, const QByteArray &headers = {})
{
    return "HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\n" + headers + "Content-Length: "
           + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

Feedback::Environment environment(const QString &log = {})
{
    return {QStringLiteral("9.9 (Debug)"), log, [] { return QStringLiteral("Not connected"); }};
}

const QString kIdea = QStringLiteral("idea");
const QString kText = QStringLiteral("Hello \u05e9\u05dc\u05d5\u05dd");

} // namespace

class TestFeedback : public QObject
{
    Q_OBJECT

private slots:
    void sends()
    {
        Server server(answer("200 OK", "{\"ok\":true}"));
        Feedback f(environment(), server.url());
        f.setGraphics(QStringLiteral("Test GPU"));
        f.refreshDiagnostics(kIdea);
        const QString shown = f.diagnostics();
        QVERIFY(f.send(kIdea, QStringLiteral(" Sam "), QStringLiteral(" sam@example.com "), kText, true));
        QCOMPARE(f.status(), QStringLiteral("sending")); // returned at once
        QVERIFY(!f.send(kIdea, {}, {}, kText, true));    // one at a time
        QTRY_COMPARE(f.status(), QStringLiteral("sent"));
        QVERIFY(server.request.startsWith("POST /f/test "));
        QVERIFY(server.request.toLower().contains("accept: application/json"));
        QVERIFY(server.request.toLower().contains("content-type: application/json"));
        QCOMPARE(server.body.value(QStringLiteral("message")).toString(), kText);
        QCOMPARE(server.body.value(QStringLiteral("category")).toString(), QStringLiteral("Feature Idea"));
        QCOMPARE(server.body.value(QStringLiteral("name")).toString(), QStringLiteral("Sam"));
        QCOMPARE(server.body.value(QStringLiteral("email")).toString(), QStringLiteral("sam@example.com"));
        QCOMPARE(server.body.value(QStringLiteral("diagnostics")).toString(), shown); // what was shown
        QVERIFY(shown.contains(QStringLiteral("Test GPU")) && shown.contains(QStringLiteral("9.9 (Debug)")));
    }

    void leavesOutWhatWasNotGiven()
    {
        Server server(answer("200 OK", "{}"));
        Feedback f(environment(), server.url());
        f.refreshDiagnostics(kIdea);
        QVERIFY(f.send(kIdea, {}, {}, kText, false));
        QTRY_COMPARE(f.status(), QStringLiteral("sent"));
        for (const char *key : {"diagnostics", "name", "email"})
            QVERIFY(!server.body.contains(QLatin1String(key)));
    }

    void validates()
    {
        Server server(answer("200 OK", "{}"));
        Feedback f(environment(), server.url());
        QVERIFY(!f.send(kIdea, {}, {}, QStringLiteral(" \n "), true));
        QCOMPARE(f.status(), QStringLiteral("failed"));
        QVERIFY(!f.send(kIdea, {}, {}, QString(Feedback::kMaxMessageLength + 1, QLatin1Char('x')), true));
        QVERIFY(!f.send(kIdea, {}, QStringLiteral("nobody"), kText, true));
        QVERIFY(f.check({}, QString(Feedback::kMaxMessageLength, QLatin1Char('x'))).isEmpty());
        QTest::qWait(50);
        QVERIFY(server.request.isEmpty());
    }

    void failures_data()
    {
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<QString>("expected");
        QTest::newRow("refused") << answer("422 Unprocessable", "{\"errors\":[{\"message\":\"bad email\"}]}")
                                 << QStringLiteral("bad email");
        QTest::newRow("gone") << answer("404 Not Found", "<html>") << QStringLiteral("404");
        QTest::newRow("too many") << answer("429 Too Many", "{}") << QStringLiteral("Too many");
        QTest::newRow("server") << answer("500 Oops", "{}") << QStringLiteral("500");
        QTest::newRow("redirect") << answer("302 Found", "", "Location: /thanks\r\n") << QStringLiteral("302");
        QTest::newRow("silent") << QByteArray() << QStringLiteral("in time");
    }
    void failures()
    {
        QFETCH(QByteArray, answer);
        QFETCH(QString, expected);
        Server server(answer);
        Feedback f(environment(), server.url());
        f.setTimeout(300);
        QVERIFY(f.send(kIdea, {}, {}, kText, false));
        QTRY_COMPARE(f.status(), QStringLiteral("failed"));
        QVERIFY2(f.error().contains(expected), qPrintable(f.error()));
    }

    void offline()
    {
        QUrl url;
        {
            Server gone{QByteArray()};
            url = gone.url();
        }
        Feedback f(environment(), url);
        QVERIFY(f.send(kIdea, {}, {}, kText, false));
        QTRY_COMPARE_WITH_TIMEOUT(f.status(), QStringLiteral("failed"), 10000);
        QVERIFY2(f.error().contains(QStringLiteral("could not be reached")), qPrintable(f.error()));
    }

    void cancel()
    {
        Server server{QByteArray()};
        Feedback f(environment(), server.url());
        QVERIFY(f.send(kIdea, {}, {}, kText, false));
        f.reset();
        QCOMPARE(f.status(), QStringLiteral("idle"));
        QTest::qWait(50);
        QCOMPARE(f.status(), QStringLiteral("idle"));
        QVERIFY(f.send(kIdea, {}, {}, kText, false)); // usable again; destroyed while sending
    }

    void logOnlyWithBugReports()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("log.txt"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (int i = 0; i < 3000; ++i)
            file.write("line " + QByteArray::number(i) + " C:\\Users\\Someone\\a.glb C:/users/someone/b \"C:\\\\Users\\\\Someone\\\\c\"\n");
        file.close();
        const QString tail = Feedback::logTail(path, 20, QStringLiteral("C:/Users/Someone"));
        QCOMPARE(tail.split(QLatin1Char('\n')).size(), 20);
        QVERIFY(tail.startsWith(QStringLiteral("line 2980 ")));
        QVERIFY2(!tail.contains(QStringLiteral("someone"), Qt::CaseInsensitive), qPrintable(tail.left(200)));
        QVERIFY(Feedback::logTail(dir.filePath(QStringLiteral("none")), 20, {}).isEmpty());

        Feedback f(environment(path));
        f.refreshDiagnostics(kIdea);
        QVERIFY(!f.diagnostics().contains(QStringLiteral("line 2999")));
        f.setLastCrash(QStringLiteral("access violation at Qt6Core.dll+0x10"), path);
        f.refreshDiagnostics(kIdea);
        QVERIFY(!f.diagnostics().contains(QStringLiteral("crashed")));
        f.refreshDiagnostics(QStringLiteral("bug"));
        QVERIFY(f.diagnostics().contains(QStringLiteral("The last session crashed: access violation at Qt6Core.dll+0x10")));
        f.setLastCrash({}, {});
        f.refreshDiagnostics(QStringLiteral("bug"));
        QVERIFY(f.diagnostics().contains(QStringLiteral("line 2999")));
        f.refreshDiagnostics(QStringLiteral("question"));
        QVERIFY(!f.diagnostics().contains(QStringLiteral("line 2999")));
    }
};

QTEST_GUILESS_MAIN(TestFeedback)
#include "tst_feedback.moc"
