// Files opened from Explorer: from the command line, and from a second start
// to the SpatialAe that runs.
#include "Application/CommandLine.h"
#include "Application/OpenFiles.h"

#include <QtCore/QDir>
#include <QtNetwork/QLocalSocket>
#include <QtTest/QSignalSpy>
#include <QtTest/QtTest>

#include <future>

using namespace Qt::StringLiterals;
using namespace spatialae::app;

class TestOpenFiles : public QObject
{
    Q_OBJECT

    static QString name(const char *test)
    {
        return u"spatialae-test-openfiles-%1-%2"_s.arg(QCoreApplication::applicationPid()).arg(QLatin1String(test));
    }

private slots:
    void commandLine()
    {
        const CommandLineResult r = parseCommandLine({u"SpatialAe.exe"_s, u"C:\\My rigs\\Slow orbit.spae"_s, u"swing.SPAE"_s});
        QVERIFY(r.errorText.isEmpty());
        QCOMPARE(r.options.files, (QStringList{u"C:/My rigs/Slow orbit.spae"_s, QDir::current().absoluteFilePath(u"swing.SPAE"_s)}));
        QVERIFY(parseCommandLine({u"SpatialAe.exe"_s}).options.files.isEmpty());
    }
    void nobodyRuns()
    {
        QVERIFY(!OpenFiles::sendToRunning({u"C:/a.spae"_s}, name("none")));
    }
    void theRunningOneGetsThem()
    {
        OpenFiles running;
        QVERIFY(running.listen(name("one")));
        QSignalSpy got(&running, &OpenFiles::received);
        const QStringList files{QStringLiteral("C:/\u05de\u05e6\u05dc\u05de\u05d4 \"1\".spae"), u"D:/b\n.spae"_s};
        for (int i = 0; i < 3; ++i) { // and it keeps listening
            auto sent = std::async(std::launch::async, [&] { return OpenFiles::sendToRunning(files, name("one")); });
            QTRY_COMPARE(got.count(), i + 1);
            QVERIFY(sent.get());
            QCOMPARE(got.last().first().toStringList(), files);
        }
    }
    void onlyOneListens()
    {
        OpenFiles first, second;
        QVERIFY(first.listen(name("two")));
        QVERIFY(!second.listen(name("two")));
    }
    void nonsenseIsIgnored()
    {
        OpenFiles running;
        QVERIFY(running.listen(name("bad")));
        QSignalSpy got(&running, &OpenFiles::received);
        for (const QByteArray &message : {QByteArray("not json\n"), QByteArray("[1, {}, null]\n"), QByteArray("{\"a\":1}\n"), QByteArray(200000, 'x')}) {
            QLocalSocket socket;
            socket.connectToServer(name("bad"));
            QVERIFY(socket.waitForConnected(1000));
            socket.write(message);
            QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState);
        }
        QCOMPARE(got.count(), 0);
        auto sent = std::async(std::launch::async, [&] { return OpenFiles::sendToRunning({u"C:/a.spae"_s}, name("bad")); });
        QTRY_COMPARE(got.count(), 1);
        QVERIFY(sent.get());
    }
};

QTEST_GUILESS_MAIN(TestOpenFiles)
#include "tst_openfiles.moc"
