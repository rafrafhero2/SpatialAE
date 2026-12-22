// The editor under load and when things go away: big comps, frequent sync,
// reconnection, After Effects closing or crashing at a bad moment, closing
// SpatialAe during a request, and a long session. The view-models run against a
// stand-in Bridge on the real pipe; no After Effects is involved.
//
// SPATIALAE_SOAK_SECONDS=<n> makes longSession() run that long (default 8).

#include "AeLink.h"
#include "AeRouter.h"
#include "StandInBridge.h"
#include "SyntheticComp.h"
#include "ViewModels/SceneViewModel.h"
#include "ViewModels/ViewportController.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <qt_windows.h>
#include <psapi.h>

using namespace spatialae;
using spatialae::testing::StandInBridge;
using ui::SceneViewModel;

namespace {

const QString kScale = QStringLiteral("scale");

std::wstring newPipeName()
{
    static int n = 0;
    return QStringLiteral("\\\\.\\pipe\\spatialae-test-stability-%1-%2").arg(QCoreApplication::applicationPid()).arg(++n).toStdWString();
}

QJsonObject compOf(int layers)
{
    testing::SyntheticOptions o;
    o.layers = layers;
    o.cameras = 6;
    o.parentDepth = 20;
    return testing::syntheticComp(QStringLiteral(SPATIALAE_AE_COMPS_DIR), o);
}

// SpatialAe without a window.
struct Editor
{
    QTemporaryDir dir;
    ae::AeLink link;
    ae::AeRouter router;
    SceneViewModel model;

    explicit Editor(const std::wstring &pipe)
        : link({.pipeName = pipe, .requireAfterEffects = false, .clientVersion = "test"}), router(&link, nullptr), model(&router)
    {
        model.setNativeStore(dir.filePath(QStringLiteral("native")));
        model.view()->setCameraStorage(dir.filePath(QStringLiteral("cameras.json")));
        model.setRecoveryFile(dir.filePath(QStringLiteral("pending.json")));
        link.start();
    }
    bool connected() const { return link.state() == ae::AeLink::State::Connected; }
    bool shown(int layers)
    {
        return QTest::qWaitFor([&] { return model.hasScene() && !model.reading() && model.objectCount() == layers; }, 15000);
    }
    qint64 object(qint64 layer) { return static_cast<qint64>(model.objectForLayer(layer).value); }
    double scaleOf(qint64 layer)
    {
        const scene::SceneObject *o = model.scene().object(model.objectForLayer(layer));
        // Rounded: waiting compares exactly, and 201 / 100 * 100 is not 201.
        return o ? std::round(o->transform.scale.x * 1e8) / 1e6 : -1.0;
    }
    QString edit(qint64 layer, double scale) { return model.setComponent(object(layer), kScale, -1, 0, scale); }
};

struct Usage
{
    double megabytes = 0;
    DWORD handles = 0, gdi = 0;
};

Usage usageNow()
{
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof m);
    Usage u;
    u.megabytes = static_cast<double>(m.PrivateUsage) / (1024.0 * 1024.0);
    GetProcessHandleCount(GetCurrentProcess(), &u.handles);
    u.gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    return u;
}

} // namespace

class TestStability : public QObject
{
    Q_OBJECT

private slots:
    void init() { QLoggingCategory::setFilterRules(QStringLiteral("spatialae.*.info=false\nspatialae.*.debug=false")); }

    // 600 layers in pages, chains of 20 parents, 6 cameras.
    void largeSceneOverThePipe()
    {
        const std::wstring pipe = newPipeName();
        StandInBridge ae(pipe, compOf(600));
        Editor e(pipe);
        QVERIFY(e.shown(600));
        QCOMPARE(ae.fullPages(), 6);
        // The deepest layer of a chain is its parents' places added up.
        const qint64 deepest = 1000 + 6 + 19;
        const auto world = e.model.scene().worldMatrix(e.model.objectForLayer(deepest));
        const auto root = e.model.scene().worldMatrix(e.model.objectForLayer(1000 + 6));
        QVERIFY(world && root);
        int depth = 0;
        for (auto o = e.model.scene().object(e.model.objectForLayer(deepest)); o && o->parent.isValid();
             o = e.model.scene().object(o->parent))
            ++depth;
        QCOMPARE(depth, 19);
    }

    // The user keeps working in both programs at once.
    void frequentSyncWhileEditing()
    {
        const std::wstring pipe = newPipeName();
        StandInBridge ae(pipe, compOf(200));
        Editor e(pipe);
        QVERIFY(e.shown(200));
        const int pages = ae.fullPages();
        QCOMPARE(e.edit(1050, 77.0), QString()); // stays pending all along
        double last = 0;
        QElapsedTimer clock;
        clock.start();
        for (int i = 0; clock.elapsed() < 4000; ++i) {
            last = 101.0 + i;
            ae.setValue(1100 + i % 5, kScale, QJsonArray{last, 100, 100});
            e.model.setTime(0.04 * (i % 100));
            e.model.view()->orbit(3, 1);
            e.model.select(e.object(1000 + i % 200));
            QTest::qWait(20);
        }
        ae.setValue(1100, kScale, QJsonArray{321, 100, 100});
        QTRY_COMPARE_WITH_TIMEOUT(e.scaleOf(1100), 321.0, 5000);
        QCOMPARE(e.scaleOf(1050), 77.0);
        QCOMPARE(e.model.editCount(), 1);
        QVERIFY2(ae.partialReads() >= 4, QByteArray::number(ae.partialReads()).constData());
        QCOMPARE(ae.fullPages(), pages); // only what changed was read
        QVERIFY(e.model.conflicts().isEmpty());
    }

    void reconnectsAndKeepsEdits()
    {
        const std::wstring pipe = newPipeName();
        StandInBridge ae(pipe, compOf(60));
        Editor e(pipe);
        QVERIFY(e.shown(60));
        QCOMPARE(e.edit(1020, 55.0), QString());
        for (int i = 0; i < 5; ++i) {
            ae.quit();
            QTRY_VERIFY_WITH_TIMEOUT(!e.connected(), 5000);
            QCOMPARE(e.model.objectCount(), 60); // the last read stays on screen
            QCOMPARE(e.model.editCount(), 1);
            QVERIFY(!e.model.canCommit());
            QCOMPARE(e.edit(1021, 60.0 + i), QString()); // editing goes on offline
            ae.setValue(1030, kScale, QJsonArray{200 + i, 100, 100});
            ae.start();
            QTRY_COMPARE_WITH_TIMEOUT(e.scaleOf(1030), 200.0 + i, 10000);
            QCOMPARE(e.scaleOf(1020), 55.0);
            QCOMPARE(e.scaleOf(1021), 60.0 + i);
            QCOMPARE(e.model.editCount(), 2);
            e.model.undoEdit();
            QCOMPARE(e.model.editCount(), 1);
        }
        QTRY_VERIFY_WITH_TIMEOUT(e.model.canCommit(), 5000);
        e.model.commitEdits();
        QTRY_VERIFY_WITH_TIMEOUT(!e.model.committing(), 10000);
        QVERIFY2(e.model.commitReportOk(), qPrintable(e.model.commitReport().join(u'\n')));
        QCOMPARE(ae.value(1020, kScale).toArray().first().toDouble(), 55.0);
    }

    void afterEffectsClosesDuringACommit_data()
    {
        QTest::addColumn<bool>("applied");
        QTest::newRow("before it was applied") << false;
        QTest::newRow("after it was applied") << true;
    }
    void afterEffectsClosesDuringACommit()
    {
        QFETCH(bool, applied);
        const std::wstring pipe = newPipeName();
        StandInBridge ae(pipe, compOf(60));
        Editor e(pipe);
        QVERIFY(e.shown(60));
        QCOMPARE(e.edit(1020, 55.0), QString());
        QTRY_VERIFY_WITH_TIMEOUT(e.model.canCommit(), 5000);
        ae.setHost(applied ? StandInBridge::Host::AppliesThenQuits : StandInBridge::Host::Silent);
        const int before = ae.taken();
        e.model.commitEdits();
        QVERIFY(e.model.committing());
        QTRY_VERIFY_WITH_TIMEOUT(applied ? ae.transactions() == 1 : ae.taken() > before, 5000);
        ae.quit();
        QTRY_VERIFY_WITH_TIMEOUT(!e.model.committing(), 5000);
        QVERIFY(!e.model.commitReportOk());
        QVERIFY(e.model.commitReport().join(u' ').contains(QStringLiteral("may or may not")));
        QCOMPARE(e.scaleOf(1020), 55.0); // the user's change is not lost
        ae.setHost(StandInBridge::Host::Answers);
        ae.start();
        QVERIFY(QTest::qWaitFor([&] { return e.connected(); }, 5000));
        QTRY_VERIFY_WITH_TIMEOUT(!e.model.reading() && e.model.canRead(), 10000);
        QCOMPARE(e.scaleOf(1020), 55.0);
        // The read after the reconnection settles which of the two it was.
        QTRY_COMPARE_WITH_TIMEOUT(e.model.editCount(), applied ? 0 : 1, 5000);
        if (!applied) {
            QTRY_VERIFY_WITH_TIMEOUT(e.model.canCommit(), 5000);
            e.model.commitEdits();
            QTRY_VERIFY_WITH_TIMEOUT(!e.model.committing(), 10000);
            QVERIFY(e.model.commitReportOk());
        }
        QCOMPARE(ae.value(1020, kScale).toArray().first().toDouble(), 55.0);
        QCOMPARE(ae.transactions(), 1);
    }

    // The process dies without a goodbye, with a request in flight.
    void afterEffectsCrashes()
    {
        const std::wstring pipe = newPipeName();
        QProcess host;
        const auto launch = [&] {
            host.start(QCoreApplication::applicationFilePath(),
                       {QStringLiteral("--stand-in"), QString::fromStdWString(pipe)});
            return host.waitForStarted(5000);
        };
        QVERIFY(launch());
        Editor e(pipe);
        QVERIFY(e.shown(60));
        QCOMPARE(e.edit(1020, 55.0), QString());
        for (int i = 0; i < 3; ++i) {
            e.model.readActiveComp();
            host.kill();
            QVERIFY(host.waitForFinished(5000));
            QTRY_VERIFY_WITH_TIMEOUT(!e.connected() && !e.model.reading(), 5000);
            QCOMPARE(e.model.objectCount(), 60);
            QCOMPARE(e.scaleOf(1020), 55.0);
            QVERIFY(launch());
            QTRY_VERIFY_WITH_TIMEOUT(e.connected(), 8000);
            QTRY_VERIFY_WITH_TIMEOUT(e.model.canCommit(), 8000);
        }
        host.kill();
        host.waitForFinished(5000);
    }

    // Closing SpatialAe never waits for After Effects.
    void closesWhileAfterEffectsHangs_data()
    {
        QTest::addColumn<QString>("during");
        QTest::newRow("read") << QStringLiteral("read");
        QTest::newRow("commit") << QStringLiteral("commit");
        QTest::newRow("sync") << QStringLiteral("sync");
    }
    void closesWhileAfterEffectsHangs()
    {
        QFETCH(QString, during);
        const std::wstring pipe = newPipeName();
        StandInBridge ae(pipe, compOf(60));
        auto e = std::make_unique<Editor>(pipe);
        QVERIFY(e->shown(60));
        QCOMPARE(e->edit(1020, 55.0), QString());
        QTRY_VERIFY_WITH_TIMEOUT(e->model.canCommit(), 5000);
        ae.setHost(StandInBridge::Host::Silent);
        const int before = ae.taken();
        if (during == QLatin1String("read"))
            e->model.readActiveComp();
        else if (during == QLatin1String("commit"))
            e->model.commitEdits();
        QTRY_VERIFY_WITH_TIMEOUT(ae.taken() > before, 5000); // for sync: the watcher's own poll
        QElapsedTimer clock;
        clock.start();
        e->model.prepareToClose(true);
        const QString recovery = e->dir.filePath(QStringLiteral("pending.json"));
        QVERIFY(QFile::exists(recovery)); // "Keep for Next Time"
        e.reset();
        QVERIFY2(clock.elapsed() < 1500, QByteArray::number(clock.elapsed()).constData());
    }

    // Hours of work in short: nothing may keep growing.
    void longSession()
    {
        bool set = false;
        const int wanted = qEnvironmentVariableIntValue("SPATIALAE_SOAK_SECONDS", &set);
        const int seconds = set ? std::max(4, wanted) : 8;
        const std::wstring pipe = newPipeName();
        StandInBridge ae(pipe, compOf(100));
        Editor e(pipe);
        QVERIFY(e.shown(100));
        int rounds = 0;
        const auto work = [&](int ms) {
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < ms) {
                const int i = rounds++;
                ae.setValue(1090 + i % 10, kScale, QJsonArray{100 + i % 50, 100, 100});
                e.model.select(e.object(1010 + i % 60));
                (void)e.edit(1010 + i % 60, 50.0 + i % 40);
                for (int f = 0; f < 10; ++f)
                    e.model.setTime(0.04 * ((i + f) % 200));
                e.model.goToReadTime();
                e.model.view()->orbit(5, 2);
                if (i % 3 == 0)
                    e.model.undoEdit();
                if (i % 50 == 49)
                    e.model.discardEdits();
                if (i % 200 == 199) {
                    ae.quit();
                    ae.start();
                }
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            }
        };
        work(seconds * 1000 / 2); // fills the undo history and caches
        const Usage warm = usageNow();
        const int warmRounds = rounds;
        work(seconds * 1000 / 2);
        const Usage end = usageNow();
        qInfo("long session: %d rounds in %d s; memory %.1f -> %.1f MB, handles %lu -> %lu, GDI %lu -> %lu", rounds, seconds,
              warm.megabytes, end.megabytes, warm.handles, end.handles, warm.gdi, end.gdi);
#ifdef NDEBUG
        QVERIFY(rounds - warmRounds > 100);
#else
        QVERIFY(rounds - warmRounds > 20); // enough to see a leak; Debug is slower
#endif
        QVERIFY2(end.megabytes < warm.megabytes + 15.0, "memory keeps growing");
        QVERIFY2(end.handles <= warm.handles + 10, "handles leak");
        QVERIFY2(end.gdi <= warm.gdi + 5, "GDI objects leak");
        QTRY_VERIFY_WITH_TIMEOUT(e.connected(), 5000);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == QLatin1String("--stand-in")) { // afterEffectsCrashes()
        const StandInBridge ae(app.arguments().value(2).toStdWString(), compOf(60));
        QTimer::singleShot(60000, &app, &QCoreApplication::quit); // never outlives a stuck test
        return app.exec();
    }
    TestStability test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_stability.moc"
