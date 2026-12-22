// The app's own window (Main.qml) with a comp loaded, driven by real key
// events: every command has an action, and the keys do what they did before
// there was one place for them.

#include "AeLink.h"
#include "AppSettings.h"
#include "AppViewModel.h"
#include "CameraRigs.h"
#include "Diagnostics/ErrorReporter.h"
#include "Feedback.h"
#include "FocusTools.h"
#include "KeyframeEditor.h"
#include "SceneViewModel.h"
#include "ShortcutRegistry.h"
#include "ViewportController.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>
#include <QtQml/QQmlApplicationEngine>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

Q_IMPORT_QML_PLUGIN(RAF3D_UIPlugin)

using namespace Qt::StringLiterals;
using namespace raf3d;

class TestShortcutsApp : public QObject
{
    Q_OBJECT

    diagnostics::ErrorReporter m_errors;
    ae::AeLink m_link{ae::AeLink::Options{}};
    ae::AeLink m_cep{ae::AeLink::Options{}};
    std::unique_ptr<ui::AppViewModel> m_app;
    std::unique_ptr<ui::Feedback> m_feedback;
    std::unique_ptr<ui::SceneViewModel> m_scene;
    std::unique_ptr<ui::AppSettings> m_settings;
    std::unique_ptr<ui::ShortcutRegistry> m_registry;
    std::unique_ptr<QQmlApplicationEngine> m_engine;
    QQuickWindow *m_window = nullptr;
    QStringList m_warnings;

    void key(Qt::Key k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(m_window, k, m); }
    QQuickItem *panel(const QString &title)
    {
        for (QQuickItem *item : m_window->findChildren<QQuickItem *>())
            if (item->property("title").toString() == title && item->property("headerHeight").isValid())
                return item;
        return nullptr;
    }
    // A press on a panel's title: it gets the keyboard, nothing else changes.
    void activate(const QString &title)
    {
        QQuickItem *p = panel(title);
        QVERIFY2(p, qPrintable(title));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, p->mapToScene({p->width() / 2, 12}).toPoint());
        QVERIFY2(p->property("active").toBool(), qPrintable(title));
    }

private slots:
    void initTestCase()
    {
        QTest::failOnWarning(QRegularExpression(u"^qml: Shortcuts:"_s)); // no action, or keys used twice
        m_app = std::make_unique<ui::AppViewModel>(m_errors, &m_link, &m_cep, QString(), false);
        m_feedback = std::make_unique<ui::Feedback>(ui::Feedback::Environment{}, QUrl(u"http://127.0.0.1:9/"_s));
        m_scene = std::make_unique<ui::SceneViewModel>(nullptr);
        m_settings = std::make_unique<ui::AppSettings>(QString());
        m_registry = std::make_unique<ui::ShortcutRegistry>(QString());
        QFile file(QStringLiteral(RAF3D_AE_COMPS_DIR "/live-ae26.3-read-test-hd.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(m_scene->loadAeComp(QJsonDocument::fromJson(file.readAll()).object()));

        m_engine = std::make_unique<QQmlApplicationEngine>();
        connect(m_engine.get(), &QQmlEngine::warnings, this, [this](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                m_warnings << e.toString();
        });
        m_engine->setInitialProperties({{u"appModel"_s, QVariant::fromValue(m_app.get())},
                                        {u"sceneModel"_s, QVariant::fromValue(m_scene.get())},
                                        {u"settings"_s, QVariant::fromValue(m_settings.get())},
                                        {u"shortcuts"_s, QVariant::fromValue(m_registry.get())},
                                        {u"feedback"_s, QVariant::fromValue(m_feedback.get())}});
        m_engine->loadFromModule("RAF3D.UI", "Main");
        QVERIFY2(!m_engine->rootObjects().isEmpty(), qPrintable(m_warnings.join(u'\n')));
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        QTest::qWait(100);
    }

    void toolsTimeAndDelete()
    {
        key(Qt::Key_W);
        QCOMPARE(m_scene->view()->tool(), u"rotate"_s);
        key(Qt::Key_S);
        QCOMPARE(m_scene->view()->tool(), u"scale"_s);
        key(Qt::Key_P);
        QCOMPARE(m_scene->view()->tool(), u"move"_s);
        const double t = m_scene->time();
        key(Qt::Key_PageDown);
        QVERIFY(m_scene->time() > t);
        key(Qt::Key_PageUp);
        QCOMPARE(m_scene->time(), t);
        key(Qt::Key_Space);
        QVERIFY(m_scene->playing());
        key(Qt::Key_Space);
        QVERIFY(!m_scene->playing());

        key(Qt::Key_A, Qt::ControlModifier);
        QVERIFY(m_scene->selectionCount() > 1);
        key(Qt::Key_F2);
        QCOMPARE(m_scene->selectionCount(), 0);
        const int edits = m_scene->editCount();
        // Refused, as one is locked: a warning says so.
        key(Qt::Key_A, Qt::ControlModifier);
        key(Qt::Key_Delete);
        QCOMPARE(m_scene->editCount(), edits);
        bool warned = false;
        for (const QObject *o : m_window->findChildren<QQuickItem *>())
            warned |= o->property("severityWarning").isValid() && o->property("message").toString().contains(u"locked"_s);
        QVERIFY(warned);
        key(Qt::Key_F2);
        m_scene->clickItem(u"obj:"_s + m_scene->timeline().value(u"tracks"_s).toList().first().toMap().value(u"objectId"_s).toString(), u"replace"_s, {});
        key(Qt::Key_Delete);
        QVERIFY(m_scene->editCount() > edits);
        key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(m_scene->editCount(), edits);
    }

    void escapeGoesOneStepAtATime()
    {
        key(Qt::Key_A, Qt::ControlModifier);
        key(Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(m_scene->focus()->pickMode(), u"focus"_s);
        key(Qt::Key_Escape); // leaves click to focus, keeps the selection
        QCOMPARE(m_scene->focus()->pickMode(), QString());
        QVERIFY(m_scene->selectionCount() > 1);
        key(Qt::Key_Escape);
        QCOMPARE(m_scene->selectionCount(), 0);
    }

    void onARigTheViewportsKeysFlyIt()
    {
        const QString rig = m_scene->view()->newRig(u"free"_s);
        QVERIFY(!rig.isEmpty());
        QTest::qWait(20);
        const double t = m_scene->time();
        const auto pose = [&] { return m_scene->view()->rigs()->rig(rig); };
        activate(u"Viewport"_s);
        QVariantMap before = pose();
        key(Qt::Key_PageDown);
        QVERIFY(pose() != before);
        QCOMPARE(m_scene->time(), t);
        before = pose();
        key(Qt::Key_Up, Qt::ShiftModifier);
        QVERIFY(pose() != before);
        // In the Timeline the same key steps a frame.
        activate(u"Timeline"_s);
        before = pose();
        key(Qt::Key_PageDown);
        QCOMPARE(pose(), before);
        QVERIFY(m_scene->time() > t);
        activate(u"Viewport"_s);
        m_scene->view()->freeView();
        key(Qt::Key_PageUp); // no rig to fly: a frame again
        QCOMPARE(m_scene->time(), t);
    }

    void maximizeHidesThePanels()
    {
        QQuickItem *scene = panel(u"Scene"_s);
        QVERIFY(scene->isVisible());
        key(Qt::Key_QuoteLeft);
        QVERIFY(!scene->isVisible() && panel(u"Viewport"_s)->isVisible());
        key(Qt::Key_QuoteLeft);
        QVERIFY(scene->isVisible() && panel(u"Timeline"_s)->isVisible());
    }

    void theDialogOpensFromItsShortcut()
    {
        key(Qt::Key_Apostrophe, Qt::ControlModifier | Qt::AltModifier);
        QTRY_VERIFY(m_window->findChild<QQuickItem *>(u"searchField"_s)->hasActiveFocus());
        if (const QString shot = qEnvironmentVariable("RAF3D_SHORTCUTS_SHOT"); !shot.isEmpty()) {
            QTest::qWait(300);
            m_window->grabWindow().save(shot + u"/app.png"_s);
        }
        const QString tool = m_scene->view()->tool();
        key(Qt::Key_W); // typed into the search
        QCOMPARE(m_scene->view()->tool(), tool);
        key(Qt::Key_Escape);
        QTRY_VERIFY(!m_window->findChild<QQuickItem *>(u"searchField"_s)->isVisible());
        // The keyboard is the window's again.
        key(Qt::Key_W);
        QCOMPARE(m_scene->view()->tool(), u"rotate"_s);
    }

    void everyPresetRunsInTheApp()
    {
        for (const shortcuts::Preset &p : shortcuts::builtInPresets()) {
            m_registry->use(p.id, p.bindings);
            for (const auto &[command, tool] : {std::pair{u"transform.move"_s, u"move"_s}, {u"transform.rotate"_s, u"rotate"_s},
                                                {u"transform.scale"_s, u"scale"_s}}) {
                m_scene->view()->setTool(tool == u"move"_s ? u"scale"_s : u"move"_s);
                key(Qt::Key(p.bindings.keysOf(command).first().at(0).unicode()));
                QVERIFY2(m_scene->view()->tool() == tool, qPrintable(p.name + u' ' + command));
            }
        }
    }

    void noWarnings() { QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.join(u'\n'))); }
    void cleanupTestCase() { m_engine.reset(); }
};

QTEST_MAIN(TestShortcutsApp)
#include "tst_shortcutsapp.moc"
