// Every way the process can die leaves a report: this executable starts
// itself with "--die <how>" and looks at what is left behind.

#include "Application/CrashHandler.h"
#include "Diagnostics/CrashReports.h"
#include "Diagnostics/Logging.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <crtdbg.h>
#include <csignal>
#include <stdexcept>
#include <thread>

#include <qt_windows.h>

using namespace spatialae;
using diagnostics::CrashReport;
using diagnostics::CrashReports;

namespace {

#pragma warning(push)
#pragma warning(disable : 4717 4702) // endless recursion is the point
int recurse(volatile char *p)
{
    volatile char big[4096];
    big[0] = p ? *p : 'x';
    return recurse(big) + big[0];
}
#pragma warning(pop)

struct Base
{
    Base() { indirect(); }
    virtual ~Base() = default;
    void indirect() { call(); }
    virtual void call() = 0;
};
struct Derived : Base
{
    void call() override {}
};

void readNothing()
{
    volatile int *volatile nowhere = nullptr;
    *nowhere = 1;
}

void die(const QString &how)
{
    if (how == QLatin1String("access"))
        readNothing();
    else if (how == QLatin1String("thread"))
        std::thread(readNothing).join();
    else if (how == QLatin1String("overflow"))
        recurse(nullptr);
    else if (how == QLatin1String("exception"))
        std::thread([] { throw std::runtime_error("no such luck"); }).join();
    else if (how == QLatin1String("abort"))
        std::abort();
    else if (how == QLatin1String("fatal"))
        qFatal("the end\nof it");
    else if (how == QLatin1String("purecall"))
        Derived{};
    else if (how == QLatin1String("parameter"))
        (void)_wfopen_s(nullptr, nullptr, L"r");
    else if (how == QLatin1String("insidelog")) {
        // Crashes while another thread holds the log: must not wait for it.
        std::thread([] {
            for (;;)
                qCInfo(lcApp) << "busy" << GetTickCount64();
        }).detach();
        Sleep(50);
        readNothing();
    }
}

} // namespace

class TestCrashHandler : public QObject
{
    Q_OBJECT

private slots:
    void leavesAReport_data()
    {
        QTest::addColumn<QString>("reason");
        QTest::newRow("access") << QStringLiteral("access violation (0xc0000005) writing 0x0");
        QTest::newRow("thread") << QStringLiteral("access violation");
        QTest::newRow("overflow") << QStringLiteral("stack overflow");
        QTest::newRow("exception") << QStringLiteral("no such luck");
        QTest::newRow("abort") << QStringLiteral("abort");
        QTest::newRow("fatal") << QStringLiteral("fatal message: the end of it");
        QTest::newRow("purecall") << QStringLiteral("pure virtual call");
        QTest::newRow("parameter") << QStringLiteral("invalid parameter");
        QTest::newRow("insidelog") << QStringLiteral("access violation");
    }
    void leavesAReport()
    {
        QFETCH(QString, reason);
        const QString how = QString::fromLatin1(QTest::currentDataTag());
        QTemporaryDir dir(QDir::tempPath() + QStringLiteral("/spatialae-\u05d0\u05d1-XXXXXX")); // a non-ASCII user name
        QVERIFY(dir.isValid());
        QProcess p;
        p.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--die"), how, dir.path()});
        QVERIFY(p.waitForStarted(5000));
        QVERIFY2(p.waitForFinished(20000), "the crashed process hangs");
        QVERIFY(p.exitStatus() == QProcess::CrashExit || p.exitCode() != 0);

        const CrashReports reports(dir.path());
        const std::optional<CrashReport> r = reports.unseen();
        QVERIFY(r);
        QVERIFY2(r->reason.contains(reason), qPrintable(r->reason));
        QCOMPARE(r->version, QStringLiteral("9.9 (Test)"));
        if (how == QLatin1String("access") || how == QLatin1String("thread") || how == QLatin1String("overflow"))
            QVERIFY2(r->where.startsWith(QStringLiteral("tst_crashhandler.exe+0x")), qPrintable(r->where));
        else if (how != QLatin1String("insidelog")) // the way there, not the handler itself
            QVERIFY2(r->where.contains(QStringLiteral(" < ")), qPrintable(r->where));
        // A real minidump, small enough to keep.
        QFile dump(dir.filePath(r->name + QStringLiteral(".dmp")));
        QVERIFY(dump.open(QIODevice::ReadOnly));
        QCOMPARE(dump.read(4), QByteArray("MDMP"));
        QVERIFY(dump.size() > 20 * 1024 && dump.size() < 5 * 1024 * 1024);
        // The log ends with it, unless other threads still write there.
        QFile log(QDir::fromNativeSeparators(r->logFile));
        QVERIFY2(log.open(QIODevice::ReadOnly), qPrintable(r->logFile));
        if (how != QLatin1String("insidelog"))
            QVERIFY(log.readAll().contains("Crashed: "));

        reports.markSeen(*r);
        QVERIFY(!reports.unseen());
    }

    void keepsTheNewest()
    {
        QTemporaryDir dir;
        const auto add = [&](const QString &name) {
            for (const char *suffix : {".dmp", ".txt"}) {
                QFile f(dir.filePath(name + QLatin1String(suffix)));
                QVERIFY(f.open(QIODevice::WriteOnly));
                f.write("reason: test\ntime: then\n");
            }
        };
        for (int i = 10; i < 18; ++i)
            add(QStringLiteral("spatialae-crash-202612%1-120000").arg(i));
        QFile other(dir.filePath(QStringLiteral("notes.txt")));
        QVERIFY(other.open(QIODevice::WriteOnly));
        const CrashReports reports(dir.path());
        reports.prune(3);
        QCOMPARE(QDir(dir.path()).entryList({QStringLiteral("spatialae-crash-*")}, QDir::Files).size(), 6);
        QVERIFY(other.exists()); // only its own files
        QCOMPARE(reports.unseen()->name, QStringLiteral("spatialae-crash-20261217-120000"));
        reports.markSeen(*reports.unseen());
        QVERIFY(!reports.unseen());
        add(QStringLiteral("spatialae-crash-20261218-120000")); // a later one is news again
        QVERIFY(reports.unseen());
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.value(1) == QLatin1String("--die")) {
        // The debug runtime would ask in a dialog first.
        _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
        _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG);
        diagnostics::LoggingOptions logging;
        logging.logDirectory = args.value(3);
        logging.echoToDebugger = false;
        diagnostics::Logging::initialize(logging);
        spatialae::app::installCrashHandler(
            {args.value(3), diagnostics::Logging::currentLogFilePath(), QStringLiteral("9.9 (Test)")});
        die(args.value(2));
        return 0; // a death that did not happen
    }
    TestCrashHandler test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_crashhandler.moc"
