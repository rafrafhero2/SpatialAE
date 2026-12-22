// The keyboard path end to end: real key events in a window with the QML
// parts the app uses (PanelFrame, CommandAction, CommandKeys and the
// Keyboard Shortcuts dialog). SPATIALAE_SHORTCUTS_SHOT=<folder> saves pictures.

#include "ShortcutEditor.h"
#include "ShortcutRegistry.h"

#include <QtQml/QQmlApplicationEngine>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

Q_IMPORT_QML_PLUGIN(SpatialAe_UIPlugin)

using spatialae::ui::ShortcutEditor;
using spatialae::ui::ShortcutRegistry;

using namespace Qt::StringLiterals;

namespace {

constexpr auto kWindow = R"(
import QtQuick
import QtQuick.Controls
import SpatialAe.UI
ApplicationWindow {
    id: window
    required property ShortcutRegistry shortcuts
    property var ran: []
    property alias editor: dialog.editor
    property alias dialog: dialog
    property bool canFit: true
    width: 1600; height: 900; visible: true
    color: Theme.windowBackground
    Component.onCompleted: Keymap.registry = window.shortcuts
    readonly property bool typing: !!activeFocusItem && activeFocusItem.selectByMouse !== undefined
    readonly property var panels: Keymap.activePanel === graph ? ["graphEditor", "timeline"] : []
    onPanelsChanged: shortcuts.setActivePanels(panels)
    Row {
        PanelFrame { id: scene; objectName: "scene"; width: 300; height: 200; title: "Scene"
            MouseArea { anchors.fill: parent; onPressed: forceActiveFocus() } }
        PanelFrame { id: graph; objectName: "graph"; width: 300; height: 200; title: "Graph"
            MouseArea { anchors.fill: parent; onPressed: forceActiveFocus() } }
        TextField { id: field; objectName: "field"; width: 200; selectByMouse: true }
    }
    component Run: CommandAction { onTriggered: window.ran.push(command) }
    Run { command: "view.frameSelection" }
    Run { command: "view.orthographic" }
    Run { command: "view.front" }
    Run { command: "graph.fit"; enabled: window.canFit }
    Run { command: "keys.delete" }
    Run { command: "edit.cancel" }
    Run { command: "keys.easyEase" }
    Run { command: "camera.bookmark5" }
    CommandKeys { registry: window.shortcuts; typing: window.typing }
    ShortcutsDialog { id: dialog; registry: window.shortcuts }
}
)";

} // namespace

class TestShortcutsUi : public QObject
{
    Q_OBJECT

    std::unique_ptr<ShortcutRegistry> m_registry;
    std::unique_ptr<QQmlApplicationEngine> m_engine;
    QQuickWindow *m_window = nullptr;
    QStringList m_warnings;

    QStringList ran()
    {
        const QStringList list = m_window->property("ran").toStringList();
        m_window->setProperty("ran", QStringList());
        return list;
    }
    QPoint centre(const char *name)
    {
        auto *item = m_window->findChild<QQuickItem *>(QString::fromLatin1(name));
        return item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
    }
    void click(const char *name) { QTest::mouseClick(m_window, Qt::LeftButton, {}, centre(name)); }
    void shot(const char *name)
    {
        const QString folder = qEnvironmentVariable("SPATIALAE_SHORTCUTS_SHOT");
        if (!folder.isEmpty()) {
            QTest::qWait(250);
            m_window->grabWindow().save(folder + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
        }
    }

private slots:
    void initTestCase()
    {
        m_registry = std::make_unique<ShortcutRegistry>(QString());
        m_engine = std::make_unique<QQmlApplicationEngine>();
        connect(m_engine.get(), &QQmlEngine::warnings, this, [this](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                m_warnings << e.toString();
        });
        m_engine->setInitialProperties({{QStringLiteral("shortcuts"), QVariant::fromValue(m_registry.get())}});
        m_engine->loadData(kWindow);
        QVERIFY2(!m_engine->rootObjects().isEmpty(), qPrintable(m_warnings.join(u'\n')));
        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        QTest::qWait(50); // CommandKeys builds after the actions
    }

    void keysRunCommands()
    {
        click("scene");
        QTest::keyClick(m_window, Qt::Key_F);
        QTest::keyClick(m_window, Qt::Key_F9);
        QTest::keyClick(m_window, Qt::Key_Delete);
        QTest::keyClick(m_window, Qt::Key_Backspace);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTest::keyClick(m_window, Qt::Key_5, Qt::KeypadModifier); // as the main 5
        QCOMPARE(ran(), (QStringList{u"view.frameSelection"_s, u"keys.easyEase"_s, u"keys.delete"_s, u"keys.delete"_s, u"edit.cancel"_s,
                                     u"camera.bookmark5"_s}));
    }

    void thePanelClickedLastWins()
    {
        click("graph");
        QTest::keyClick(m_window, Qt::Key_F);
        QTest::keyClick(m_window, Qt::Key_O);
        QCOMPARE(ran(), (QStringList{u"graph.fit"_s, u"view.orthographic"_s}));
        click("scene");
        QTest::keyClick(m_window, Qt::Key_F);
        QCOMPARE(ran(), QStringList{u"view.frameSelection"_s});
    }

    void typingKeepsEveryKey()
    {
        click("field");
        QTest::keyClick(m_window, Qt::Key_F);
        QTest::keyClick(m_window, Qt::Key_F9);
        QTest::keyClick(m_window, Qt::Key_Backspace);
        QTest::keyClick(m_window, Qt::Key_O);
        QCOMPARE(ran(), QStringList());
        QCOMPARE(m_window->findChild<QObject *>(u"field"_s)->property("text").toString(), QStringLiteral("o"));
        click("scene");
    }

    void presetsSwitchWhileRunning()
    {
        const auto *blender = spatialae::shortcuts::builtInPreset(QStringLiteral("builtin:blender"));
        m_registry->use(blender->id, blender->bindings);
        QTest::keyClick(m_window, Qt::Key_X);
        QTest::keyClick(m_window, Qt::Key_1, Qt::KeypadModifier);
        QTest::keyClick(m_window, Qt::Key_F);
        QTest::keyClick(m_window, Qt::Key_Period, Qt::KeypadModifier);
        QCOMPARE(ran(), (QStringList{u"keys.delete"_s, u"view.front"_s, u"view.frameSelection"_s}));
        const auto &ae = spatialae::shortcuts::builtInPresets().first();
        m_registry->use(ae.id, ae.bindings);
    }

    void theDialogEditsACopy()
    {
        auto *dialog = m_window->property("dialog").value<QObject *>();
        auto *editor = m_window->property("editor").value<ShortcutEditor *>();
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::qWait(300);
        shot("open");
        // The window's shortcuts are quiet under it.
        QTest::keyClick(m_window, Qt::Key_F9);
        QCOMPARE(ran(), QStringList());
        // Held modifiers show at once, even while the search has the cursor.
        QTest::keyPress(m_window, Qt::Key_Control);
        QCOMPARE(editor->modifiers(), int(Qt::ControlModifier));
        shot("ctrl");
        QTest::keyRelease(m_window, Qt::Key_Control, Qt::NoModifier);
        QCOMPARE(editor->modifiers(), 0);
        // Escape stops recording and leaves the dialog open.
        editor->capture(QStringLiteral("view.front"), -1);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QVERIFY(dialog->property("opened").toBool());
        QCOMPARE(editor->capturingId(), QString());
        // Keys another command has: Reassign takes them.
        editor->capture(QStringLiteral("view.front"), -1);
        QTest::keyClick(m_window, Qt::Key_O);
        QVERIFY(!editor->conflict().isEmpty());
        editor->setSelectedKey(QStringLiteral("F"));
        m_window->findChild<QObject *>(u"searchField"_s)->setProperty("text", QStringLiteral("view"));
        shot("conflict");
        QTest::qWait(50); // the button has just appeared: laid out next frame
        click("reassignButton");
        QCOMPARE(editor->bindings().keysOf(QStringLiteral("view.front")), QStringList{u"O"_s});
        m_window->findChild<QObject *>(u"searchField"_s)->setProperty("text", QString());
        click("okButton");
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(m_registry->text(QStringLiteral("view.front")), QStringLiteral("O"));
        click("scene");
        QTest::keyClick(m_window, Qt::Key_O);
        QCOMPARE(ran(), QStringList{u"view.front"_s});
    }

    void cancelChangesNothing()
    {
        auto *dialog = m_window->property("dialog").value<QObject *>();
        auto *editor = m_window->property("editor").value<ShortcutEditor *>();
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(dialog->property("opened").toBool());
        editor->selectPreset(QStringLiteral("builtin:blender"));
        shot("blender");
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(m_registry->presetId(), spatialae::shortcuts::defaultPresetId());
        // The smallest window the app allows still shows the lists.
        m_window->resize(960, 600);
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::qWait(100);
        QVERIFY(m_window->findChild<QQuickItem *>(u"commandList"_s)->height() >= 60);
        shot("small");
        QMetaObject::invokeMethod(dialog, "close");
    }

    void noWarnings() { QVERIFY2(m_warnings.isEmpty(), qPrintable(m_warnings.join(u'\n'))); }
};

QTEST_MAIN(TestShortcutsUi)
#include "tst_shortcutsui.moc"
