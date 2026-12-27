// The app's own window (Main.qml) with a comp loaded, driven by real key
// events: every command has an action, and the keys do what they did before
// there was one place for them.

#include "AeLink.h"
#include "AppSettings.h"
#include "AppViewModel.h"
#include "CameraRigs.h"
#include "Diagnostics/ErrorReporter.h"
#include "Feedback.h"
#include "Updater.h"
#include "FocusTools.h"
#include "ImageSolids.h"
#include "KeyframeEditor.h"
#include "RigPresets.h"
#include "SceneViewModel.h"
#include "ShortcutRegistry.h"
#include "ViewportController.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QPointer>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtQml/QQmlApplicationEngine>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

Q_IMPORT_QML_PLUGIN(SpatialAe_UIPlugin)

using namespace Qt::StringLiterals;
using namespace spatialae;

class TestShortcutsApp : public QObject
{
    Q_OBJECT

    diagnostics::ErrorReporter m_errors;
    ae::AeLink m_link{ae::AeLink::Options{}};
    ae::AeLink m_cep{ae::AeLink::Options{}};
    std::unique_ptr<ui::AppViewModel> m_app;
    std::unique_ptr<ui::Feedback> m_feedback;
    ui::Updater m_updater{u"1.0.0"_s, {}, {QUrl(u"http://127.0.0.1:9/"_s), {}}};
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
    // By the visual tree: a Repeater's rows are not QObject children.
    QQuickItem *shown(const QString &name)
    {
        QList<QQuickItem *> todo{m_window->contentItem()};
        while (!todo.isEmpty()) {
            QQuickItem *i = todo.takeFirst();
            if (!i->isVisible())
                continue;
            if (i->objectName() == name)
                return i;
            todo << i->childItems();
        }
        return nullptr;
    }
    static QPoint middle(const QQuickItem *i) { return i->mapToScene({i->width() / 2, i->height() / 2}).toPoint(); }
    void picture(const QString &name)
    {
        const QString shot = qEnvironmentVariable("SPATIALAE_SHORTCUTS_SHOT");
        QTest::qWait(shot.isEmpty() ? 20 : 400);
        if (!shot.isEmpty())
            m_window->grabWindow().save(shot + u"/new-"_s + name + u".png"_s);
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
        QFile file(QStringLiteral(SPATIALAE_AE_COMPS_DIR "/live-ae26.3-read-test-hd.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));

        m_engine = std::make_unique<QQmlApplicationEngine>();
        connect(m_engine.get(), &QQmlEngine::warnings, this, [this](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                m_warnings << e.toString();
        });
        m_engine->setInitialProperties({{u"appModel"_s, QVariant::fromValue(m_app.get())},
                                        {u"sceneModel"_s, QVariant::fromValue(m_scene.get())},
                                        {u"settings"_s, QVariant::fromValue(m_settings.get())},
                                        {u"shortcuts"_s, QVariant::fromValue(m_registry.get())},
                                        {u"feedback"_s, QVariant::fromValue(m_feedback.get())},
                                        {u"updater"_s, QVariant::fromValue(&m_updater)}});
        m_engine->loadFromModule("SpatialAe.UI", "Main");
        QVERIFY2(!m_engine->rootObjects().isEmpty(), qPrintable(m_warnings.join(u'\n')));
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        QTest::qWait(100);

        // A preset opened before there is a comp waits for it.
        QTemporaryDir dir;
        QFile preset(dir.filePath(u"waits.spae"_s));
        QVERIFY(preset.open(QIODevice::WriteOnly));
        preset.write(R"({"format": "spatialae.rig-preset", "version": 1, "name": "Waits", "rig": {"mode": "orbit"}})");
        preset.close();
        QMetaObject::invokeMethod(m_window, "openFiles", Q_ARG(QVariant, QVariantList{QUrl::fromLocalFile(preset.fileName())}));
        ui::CameraRigs *rigs = m_scene->view()->rigs();
        QCOMPARE(rigs->rigs().size(), 0);
        QVERIFY(m_scene->loadAeComp(QJsonDocument::fromJson(file.readAll()).object()));
        QTRY_COMPARE(rigs->rigs().size(), 1);
        QCOMPARE(rigs->rigs().first().toMap().value(u"name"_s).toString(), u"Waits"_s);
        QVERIFY(rigs->deleteRig(rigs->selectedRig()));
        m_scene->view()->freeView();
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

    // The Inspector's motion layer rows, by mouse: + adds one, the eye turns
    // it off, a double-click renames, x deletes.
    void imageMade3DInTheInspector()
    {
        ui::ImageSolids &solids = *m_scene->solids();
        const int edits = m_scene->editCount();
        QVERIFY(!shown(u"solidSlider_depth"_s));
        QCOMPARE(solids.importImages({QUrl::fromLocalFile(QStringLiteral(SPATIALAE_AE_COMPS_DIR "/../images/outlined.png"))}), QString());
        m_scene->view()->resetToComp();
        m_scene->view()->orbit(-90, 40);
        m_scene->view()->frameSelection();
        QTRY_VERIFY(shown(u"solidSlider_depth"_s));
        const auto depth = [&] { return solids.settings(m_scene->selectedId()).value(u"depth"_s).toDouble(); };
        QCOMPARE(depth(), 30.0);
        QTest::qWait(100); // laid out
        // Dragged: seen at once, one undo step when let go.
        QQuickItem *slider = shown(u"solidSlider_depth"_s);
        const QPoint from = slider->mapToScene({slider->width() * 25.0 / 145.0, slider->height() / 2}).toPoint();
        QTest::mousePress(m_window, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(m_window, from + QPoint(8 * i, 0));
        QVERIFY2(depth() > 40.0, qPrintable(u"%1, slider %2 wide"_s.arg(depth()).arg(slider->width())));
        QCOMPARE(solids.shown(m_scene->selectedId()).depth, depth());
        const double at = depth();
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, from + QPoint(40, 0));
        QVERIFY(std::abs(depth() - at) < 3.0);
        m_scene->undoEdit();
        QCOMPARE(depth(), 30.0);
        m_scene->redoEdit();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(shown(u"solidStroke"_s)));
        QVERIFY(solids.settings(m_scene->selectedId()).value(u"stroke"_s).toBool());
        QTRY_VERIFY(shown(u"solidSlider_strokeWidth"_s));
        picture(u"solid-cards"_s);
        m_settings->setTexturedView(true);
        picture(u"solid-textured"_s);
        m_settings->setTexturedView(false);
        while (solids.count() > 0 && m_scene->canUndoEdit())
            m_scene->undoEdit();
        QCOMPARE(m_scene->editCount(), edits);
        QTRY_VERIFY(!shown(u"solidSlider_depth"_s));
        m_scene->view()->resetToComp();
    }

    void shakeGuidesAndPresets()
    {
        QTemporaryDir dir;
        ui::RigPresets &presets = *m_scene->view()->rigPresets();
        presets.setFolder(dir.path());
        ui::CameraRigs *rigs = m_scene->view()->rigs();
        const QString id = m_scene->view()->newRig(u"orbit"_s);
        QTRY_VERIFY(shown(u"shakeSwitch"_s));
        // Below the rig's values: into view first.
        QQuickItem *flick = shown(u"shakeSwitch"_s);
        while (flick && !flick->property("contentY").isValid())
            flick = flick->parentItem();
        QVERIFY(flick);
        const auto reveal = [&](const QString &name) {
            QQuickItem *i = shown(name);
            const double y = flick->mapFromItem(i, QPointF{}).y() + flick->property("contentY").toDouble();
            const double most = std::max(0.0, flick->property("contentHeight").toDouble() - flick->height());
            flick->setProperty("contentY", std::clamp(y - 40.0, 0.0, most));
            QTest::qWait(30);
            return shown(name);
        };
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(reveal(u"shakeSwitch"_s)));
        QVERIFY(rigs->find(id)->shake.enabled);
        QTRY_VERIFY(shown(u"shakeSlider_amplitude"_s));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(reveal(u"shakeRoll"_s)));
        QVERIFY(rigs->find(id)->shake.seed != camera::CameraShake{}.seed);
        reveal(u"shakeSwitch"_s);

        // The guides: only an overlay, on the frame of the camera looked through.
        const auto drawn = m_scene->solids()->count();
        QVERIFY(!shown(u"guideThirds"_s));
        QVERIFY(m_scene->view()->rigs()->selectedRig() == id);
        QVERIFY(m_scene->view()->lookThroughCamera());
        m_settings->setGuideThirds(true);
        m_settings->setGuideSafeAreas(true);
        m_settings->setGuideCenter(true);
        QTRY_VERIFY(shown(u"guideThirds"_s) && shown(u"guideAction"_s) && shown(u"guideTitle"_s) && shown(u"guideCenter"_s));
        const QQuickItem *frame = shown(u"guideFrame"_s), *action = shown(u"guideAction"_s), *title = shown(u"guideTitle"_s);
        QVERIFY(std::abs(frame->width() / frame->height() - 16.0 / 9.0) < 0.02);
        QVERIFY(std::abs(action->width() - 0.9 * frame->width()) < 2.0);
        QVERIFY(std::abs(title->width() - 0.8 * frame->width()) < 2.0);
        QCOMPARE(m_scene->solids()->count(), drawn);
        picture(u"shake-guides"_s);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(shown(u"overlaysButton"_s)));
        picture(u"overlays-menu"_s);
        QObject *popup = m_window->findChild<QObject *>(u"overlaysPopup"_s);
        QVERIFY(popup && popup->property("visible").toBool());
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        m_settings->setGuideThirds(false);
        m_settings->setGuideSafeAreas(false);
        m_settings->setGuideCenter(false);
        QTRY_VERIFY(!shown(u"guideThirds"_s));

        // Saved to the library, and listed.
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(reveal(u"saveRigPreset"_s)));
        QTRY_VERIFY(shown(u"saveToLibrary"_s));
        picture(u"preset-save"_s);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(shown(u"saveToLibrary"_s)));
        QTRY_COMPARE(presets.presets().size(), 1);
        QTRY_VERIFY(!shown(u"saveToLibrary"_s));
        for (QObject *o : m_window->findChildren<QObject *>())
            if (o->property("command").toString() == u"camera.presets"_s)
                QMetaObject::invokeMethod(o, "trigger");
        QTRY_VERIFY(shown(u"presetList"_s));
        picture(u"preset-browser"_s);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, shown(u"presetList"_s)->mapToScene({60, 20}).toPoint());
        const auto count = rigs->rigs().size();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, middle(shown(u"presetAdd"_s)));
        QTRY_COMPARE(rigs->rigs().size(), count + 1);
        QTRY_VERIFY(!shown(u"presetList"_s));
        QCOMPARE(rigs->find(rigs->selectedRig())->shake, rigs->find(id)->shake);
        QVERIFY(rigs->deleteRig(rigs->selectedRig()));
        // Double-clicked in Explorer.
        const auto before = rigs->rigs().size();
        const QVariantList files{presets.presets().first().toMap().value(u"file"_s)};
        QMetaObject::invokeMethod(m_window, "openFiles", Q_ARG(QVariant, files));
        QCOMPARE(rigs->rigs().size(), before + 1);
        QVERIFY(rigs->deleteRig(rigs->selectedRig()));
        QVERIFY(rigs->deleteRig(id));
        m_scene->view()->freeView();
        m_window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
    }

    void motionLayersInTheInspector()
    {
        const QString id = m_scene->view()->newRig(u"orbit"_s);
        ui::CameraRigs *rigs = m_scene->view()->rigs();
        QTest::qWait(50);
        const auto item = [&](const QString &name, const QString &param = {}) -> QQuickItem * {
            // By the visual tree: a Repeater's rows are not QObject children.
            QList<QQuickItem *> todo{m_window->contentItem()};
            while (!todo.isEmpty()) {
                QQuickItem *i = todo.takeFirst();
                if (i->objectName() == name && i->isVisible() &&
                    (param.isEmpty() || i->property("param").toString() == param))
                    return i;
                todo << i->childItems();
            }
            return nullptr;
        };
        const auto at = [&](QQuickItem *i) { return i->mapToScene({i->width() / 2, i->height() / 2}).toPoint(); };
        const auto layers = [&] { return rigs->find(id)->motionLayers; };
        QTRY_VERIFY(item(u"addMotionLayer"_s, u"azimuth"_s));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, at(item(u"addMotionLayer"_s, u"azimuth"_s)));
        QCOMPARE(layers().size(), 1);
        QCOMPARE(layers()[0].param, u"azimuth"_s);
        QTRY_VERIFY(item(u"motionLayerRow"_s));
        // Its empty row is open in the Timeline.
        QVERIFY(m_scene->keys()->expandedTracks().contains(u"R|"_s + id));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, at(item(u"motionLayerEye"_s)));
        QVERIFY(!layers()[0].enabled);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, at(item(u"motionLayerEye"_s)));
        QVERIFY(layers()[0].enabled);
        QTest::mouseDClick(m_window, Qt::LeftButton, {}, at(item(u"motionLayerName"_s)));
        QTest::qWait(20);
        key(Qt::Key_D);
        key(Qt::Key_R);
        key(Qt::Key_Return);
        QCOMPARE(layers()[0].name.toLower(), u"dr"_s);

        // Three keyed curves, for a look.
        const QString one = u"azimuth#"_s + layers()[0].id;
        const QString two = rigs->addMotionLayer(id, u"azimuth"_s);
        const QString pos = rigs->addMotionLayer(id, u"target"_s);
        QVERIFY(!two.isEmpty());
        QCOMPARE(pos.isEmpty(), true); // no such value: refused
        for (const auto &[track, to] : {std::pair{u"azimuth"_s, 60.0}, {one, -35.0}, {two, 15.0}}) {
            m_scene->setTime(0.0);
            QCOMPARE(rigs->setRigAnimated(id, track, true), QString());
            m_scene->setTime(track == two ? 1.0 : 4.0);
            QCOMPARE(rigs->setTrackValue(id, track, 0, to), QString());
        }
        QCOMPARE(rigs->setMotionLayerEnabled(id, two, false), QString());
        m_scene->setTime(2.0);
        QTest::qWait(50);
        if (const QString shot = qEnvironmentVariable("SPATIALAE_SHORTCUTS_SHOT"); !shot.isEmpty()) {
            for (int i = 0; i < 20; ++i) {
                QTest::wheelEvent(m_window, panel(u"Timeline"_s)->mapToScene({100, 120}), QPoint(0, -240));
                QTest::qWait(60);
            }
            QTest::qWait(400);
            m_window->grabWindow().save(shot + u"/layers.png"_s);
            m_scene->keys()->setGraphChannels({u"R|"_s + id + u"|azimuth"_s, u"R|"_s + id + u'|' + one, u"R|"_s + id + u'|' + two});
            key(Qt::Key_F3, Qt::ShiftModifier);
            QTest::qWait(400);
            m_window->grabWindow().save(shot + u"/graph.png"_s);
            key(Qt::Key_F3, Qt::ShiftModifier);
        }
        // Delete shows on hover.
        QQuickItem *x = item(u"motionLayerRemove"_s);
        QTest::mouseMove(m_window, at(x));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, at(x));
        QCOMPARE(layers().size(), 1);
        QCOMPARE(rigs->rigKeys(id, one).size(), 0);
        QVERIFY(rigs->deleteRig(id));
        m_scene->setTime(0.0);
        m_scene->view()->freeView();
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
        if (const QString shot = qEnvironmentVariable("SPATIALAE_SHORTCUTS_SHOT"); !shot.isEmpty()) {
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

    // Every dialog and menu opens without a warning; SPATIALAE_SHORTCUTS_SHOT
    // saves a picture of each.
    void everyDialogAndMenuOpens()
    {
        const QString shot = qEnvironmentVariable("SPATIALAE_SHORTCUTS_SHOT");
        const auto picture = [&](const QString &name) {
            QTest::qWait(shot.isEmpty() ? 20 : 350);
            if (!shot.isEmpty())
                m_window->grabWindow().save(shot + u"/ui-"_s + name + u".png"_s);
        };
        QStringList opened;
        // Opening one may rebuild others' entries.
        const auto all = [&] {
            QList<QPointer<QObject>> list;
            for (QObject *o : m_window->findChildren<QObject *>())
                list << o;
            return list;
        };
        for (const QPointer<QObject> &o : all()) {
            if (!o)
                continue;
            const QString type = QString::fromLatin1(o->metaObject()->className()).section(u"_QML"_s, 0, 0);
            if (!type.endsWith(u"Dialog"_s) || !o->property("standardButtons").isValid())
                continue;
            // One inside another opens over it.
            QObject *outer = o->parent();
            while (outer && !outer->property("standardButtons").isValid())
                outer = outer->parent();
            if (outer)
                QMetaObject::invokeMethod(outer, "open");
            QVERIFY(QMetaObject::invokeMethod(o, "open"));
            picture(type + (type == u"SmallDialog"_s ? o->property("title").toString() : QString()));
            QVERIFY2(o->property("opened").toBool() || o->property("visible").toBool(), qPrintable(type));
            // Its drop-downs too.
            for (QQuickItem *box : o->property("contentItem").value<QQuickItem *>()->findChildren<QQuickItem *>()) {
                QObject *popup = box->property("popup").value<QObject *>();
                if (!popup || !box->isVisible())
                    continue;
                QMetaObject::invokeMethod(popup, "open");
                picture(type + u"-list"_s);
                QMetaObject::invokeMethod(popup, "close");
                break;
            }
            QMetaObject::invokeMethod(o, "close");
            if (outer)
                QMetaObject::invokeMethod(outer, "close");
            QTRY_VERIFY(!o->property("visible").toBool() && (!outer || !outer->property("visible").toBool()));
            opened << type;
        }
        for (const char *name : {"AboutDialog", "CloseDialog", "FeedbackDialog", "PreferencesDialog", "ShortcutsDialog", "UpdateDialog"})
            QVERIFY2(opened.contains(QLatin1String(name)), name);

        int menus = 0;
        for (const QPointer<QObject> &o : all()) {
            if (!o || !o->property("cascade").isValid())
                continue;
            if (!qobject_cast<QQuickItem *>(o->property("parent").value<QObject *>()))
                continue;
            QMetaObject::invokeMethod(o, "open");
            picture(u"menu-%1"_s.arg(++menus, 2, 10, u'0'));
            for (int i = 0; o && i < o->property("count").toInt(); ++i) {
                QQuickItem *entry = nullptr;
                QMetaObject::invokeMethod(o, "itemAt", Q_RETURN_ARG(QQuickItem *, entry), Q_ARG(int, i));
                QTRY_VERIFY2(!entry || entry->width() >= std::min(entry->implicitWidth(), 480.0),
                             qPrintable(u"cut off: "_s + (entry ? entry->property("text").toString() : QString())));
            }
            if (o)
                QMetaObject::invokeMethod(o, "close");
        }
        QVERIFY(menus >= 8);
        m_scene->view()->rigs()->setSelectedRig(m_scene->view()->rigs()->rigs().first().toMap().value(u"id"_s).toString());
        picture(u"rig"_s);
        m_scene->view()->rigs()->setSelectedRig({});
        m_window->requestActivate(); // shortcuts need the window in front
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        key(Qt::Key_F, Qt::ShiftModifier); // the Focus Panel
        key(Qt::Key_A, Qt::ControlModifier);
        picture(u"inspector"_s);
        key(Qt::Key_F, Qt::ShiftModifier);
        key(Qt::Key_F2);
    }

    void noWarnings() { QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.join(u'\n'))); }
    void cleanupTestCase() { m_engine.reset(); }
};

QTEST_MAIN(TestShortcutsApp)
#include "tst_shortcutsapp.moc"
