// The updater against a stand-in for GitHub Releases on this computer.

#include "ViewModels/Updater.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using namespace Qt::StringLiterals;
using spatialae::ui::Updater;

namespace {

QByteArray http(const QByteArray &status, const QByteArray &body)
{
    return "HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
}

class GitHub : public QTcpServer
{
public:
    GitHub()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s] {
                const QByteArray request = s->readAll();
                const QByteArray path = request.split(' ').value(1);
                requests << request;
                s->write(path == "/latest" ? api : file);
                s->disconnectFromHost();
            });
        });
    }
    [[nodiscard]] QString root() const { return u"http://127.0.0.1:%1/"_s.arg(serverPort()); }
    [[nodiscard]] Updater::Source source() const { return {QUrl(root() + u"latest"_s), root() + u"download/"_s}; }

    // A release whose installer is `content`.
    void release(const QString &tag, const QByteArray &content, QJsonObject asset = {})
    {
        QJsonObject a{{u"name"_s, u"SpatialAe-Setup-%1.exe"_s.arg(tag)},
                      {u"browser_download_url"_s, root() + u"download/"_s + tag + u"/setup.exe"_s},
                      {u"size"_s, content.size()},
                      {u"digest"_s, u"sha256:"_s + QString::fromLatin1(QCryptographicHash::hash(
                                                      content, QCryptographicHash::Sha256).toHex())}};
        for (auto it = asset.begin(); it != asset.end(); ++it)
            a[it.key()] = it.value();
        api = http("200 OK", QJsonDocument(QJsonObject{{u"tag_name"_s, tag},
                                                       {u"body"_s, u"## New\n- **Fast** [link](http://x)"_s},
                                                       {u"assets"_s, QJsonArray{QJsonObject{{u"name"_s, u"x.zip"_s}}, a}}})
                                 .toJson());
        file = http("200 OK", content);
    }

    QByteArray api, file;
    QList<QByteArray> requests;
};

} // namespace

class TestUpdater : public QObject
{
    Q_OBJECT

private slots:
    void versions_data()
    {
        QTest::addColumn<QString>("current");
        QTest::addColumn<QString>("tag");
        QTest::addColumn<QString>("status");
        QTest::newRow("same") << u"1.0.0"_s << u"v1.0.0"_s << u"current"_s;
        QTest::newRow("same, short") << u"1.0.0"_s << u"v1.0"_s << u"current"_s;
        QTest::newRow("older") << u"1.10.0"_s << u"v1.9.9"_s << u"current"_s;
        QTest::newRow("newer") << u"1.9.0"_s << u"v1.10.0"_s << u"available"_s;
        QTest::newRow("no v") << u"1.0.0"_s << u"1.0.1"_s << u"available"_s;
        QTest::newRow("not a version") << u"1.0.0"_s << u"nightly"_s << u"failed"_s;
        QTest::newRow("test version") << u"1.0.0"_s << u"v2.0.0-beta"_s << u"failed"_s;
    }
    void versions()
    {
        QFETCH(QString, current);
        QFETCH(QString, tag);
        QFETCH(QString, status);
        QTemporaryDir dir;
        GitHub server;
        server.release(tag, "installer");
        Updater u(current, dir.filePath(u"updates"_s), server.source());
        u.check();
        QCOMPARE(u.status(), u"checking"_s); // returned at once
        QTRY_COMPARE(u.status(), status);
        QCOMPARE(u.noticeVisible(), status == u"available"_s);
        QVERIFY(server.requests.value(0).toLower().contains("user-agent: spatialae"));
        QVERIFY(!QFile::exists(dir.filePath(u"updates"_s))); // nothing is downloaded unasked
    }

    void downloadsAndChecks()
    {
        QTemporaryDir dir;
        const QByteArray content(3'000'000, 'x');
        GitHub server;
        server.release(u"v1.1.0"_s, content);
        Updater u(u"1.0.0"_s, dir.filePath(u"updates"_s), server.source());
        QSignalSpy ready(&u, &Updater::readyToInstall);
        u.check(true);
        QTRY_COMPARE(u.status(), u"available"_s);
        QCOMPARE(u.latestVersion(), u"1.1.0"_s);
        QCOMPARE(u.notes(), u"New\n\u2022 Fast link"_s);
        QVERIFY(u.installerPath().isEmpty());
        u.download();
        QCOMPARE(u.status(), u"downloading"_s);
        QTRY_COMPARE(u.status(), u"ready"_s);
        QCOMPARE(ready.count(), 1);
        QCOMPARE(u.progress(), 1.0);
        QFile file(u.installerPath());
        QVERIFY(file.open(QIODevice::ReadOnly) && file.readAll() == content);
        file.close();
        u.installOnClose(false); // the user stays: closing later does not update
        QVERIFY(u.installerPath().isEmpty());
        // The next start clears it away.
        Updater next(u"1.1.0"_s, dir.filePath(u"updates"_s), server.source());
        QVERIFY(!QFile::exists(dir.filePath(u"updates"_s)));
    }

    void refusesAWrongInstaller_data()
    {
        QTest::addColumn<QJsonObject>("asset");
        QTest::addColumn<QString>("status"); // after check()
        QTest::newRow("other hash") << QJsonObject{{u"digest"_s, u"sha256:"_s + QString(64, u'0')}} << u"available"_s;
        QTest::newRow("longer") << QJsonObject{{u"size"_s, 3}} << u"available"_s;
        QTest::newRow("shorter") << QJsonObject{{u"size"_s, 999}} << u"available"_s;
        QTest::newRow("no hash") << QJsonObject{{u"digest"_s, QJsonValue()}} << u"failed"_s;
        QTest::newRow("from elsewhere")
            << QJsonObject{{u"browser_download_url"_s, u"https://example.com/setup.exe"_s}} << u"failed"_s;
        QTest::newRow("other file") << QJsonObject{{u"name"_s, u"..\\SpatialAe-Setup-1.exe"_s}} << u"failed"_s;
    }
    void refusesAWrongInstaller()
    {
        QFETCH(QJsonObject, asset);
        QFETCH(QString, status);
        QTemporaryDir dir;
        GitHub server;
        server.release(u"v1.1.0"_s, "installer", asset);
        Updater u(u"1.0.0"_s, dir.filePath(u"updates"_s), server.source());
        u.check();
        QTRY_COMPARE(u.status(), status);
        u.download();
        QTRY_COMPARE(u.status(), u"failed"_s);
        QVERIFY(!u.error().isEmpty() && u.installerPath().isEmpty());
        QVERIFY(QDir(dir.filePath(u"updates"_s)).entryList(QDir::Files).isEmpty());
    }

    void failures_data()
    {
        QTest::addColumn<QByteArray>("answer");
        QTest::addColumn<QString>("says");
        QTest::newRow("rate limit") << http("403 rate limit", "{}") << u"too many"_s;
        QTest::newRow("too many") << http("429 Too Many", "{}") << u"too many"_s;
        QTest::newRow("server") << http("500 Oops", "{}") << u"500"_s;
        QTest::newRow("not JSON") << http("200 OK", "<html>") << u"could not be read"_s;
        QTest::newRow("silent") << QByteArray() << u"could not be reached"_s;
    }
    void failures()
    {
        QFETCH(QByteArray, answer);
        QFETCH(QString, says);
        GitHub server;
        server.api = answer;
        Updater u(u"1.0.0"_s, {}, server.source());
        u.setTimeout(300);
        u.check(true); // at start: nothing is shown
        QTRY_COMPARE(u.status(), u"idle"_s);
        u.check();
        QTRY_COMPARE(u.status(), u"failed"_s);
        QVERIFY2(u.error().contains(says), qPrintable(u.error()));
    }

    void nothingReleasedYet()
    {
        GitHub server;
        server.api = http("404 Not Found", "{}");
        Updater u(u"1.0.0"_s, {}, server.source());
        u.check();
        QTRY_COMPARE(u.status(), u"current"_s);
    }

    // With SPATIALAE_TEST_GITHUB=1: the real thing, once there is a release.
    void gitHub()
    {
        if (qEnvironmentVariableIsEmpty("SPATIALAE_TEST_GITHUB"))
            QSKIP("goes online; set SPATIALAE_TEST_GITHUB=1");
        QTemporaryDir dir;
        Updater u(u"0.0.1"_s, dir.filePath(u"updates"_s));
        u.check();
        QTRY_VERIFY_WITH_TIMEOUT(u.status() != u"checking"_s, 20000);
        QVERIFY2(u.status() == u"available"_s, qPrintable(u.status() + u' ' + u.error()));
        u.download();
        QTRY_VERIFY_WITH_TIMEOUT(u.status() != u"downloading"_s, 240000);
        QVERIFY2(u.status() == u"ready"_s, qPrintable(u.error()));
        qInfo() << u.latestVersion() << u.installerPath() << u.notes();
    }

    void offlineAndCancel()
    {
        QTemporaryDir dir;
        GitHub server;
        server.release(u"v1.1.0"_s, "installer");
        Updater u(u"1.0.0"_s, dir.filePath(u"updates"_s), server.source());
        u.setTimeout(3000);
        u.check();
        QTRY_COMPARE(u.status(), u"available"_s);
        u.download();
        u.cancel();
        QCOMPARE(u.status(), u"available"_s);
        QVERIFY(QDir(dir.filePath(u"updates"_s)).entryList(QDir::Files).isEmpty());
        server.close();
        u.download();
        QTRY_COMPARE(u.status(), u"failed"_s);
        u.check();
        QTRY_COMPARE(u.status(), u"failed"_s);
    }
};

QTEST_GUILESS_MAIN(TestUpdater)
#include "tst_updater.moc"
