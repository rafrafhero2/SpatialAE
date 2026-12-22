// Keyboard shortcuts: commands, bindings, presets and their files, the
// registry (which keys are live) and the editor's working copy.

#include "ShortcutEditor.h"
#include "ShortcutRegistry.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QTemporaryDir>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QWindow>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using namespace spatialae::shortcuts;
using spatialae::ui::ShortcutEditor;
using spatialae::ui::ShortcutRegistry;

namespace {

QString L(const char *s)
{
    return QString::fromLatin1(s);
}

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

} // namespace

class TestShortcuts : public QObject
{
    Q_OBJECT

private slots:
    void everyBuiltInPresetIsSound()
    {
        QCOMPARE(builtInPresets().size(), 5);
        QSet<QString> ids;
        for (const Command &c : commands()) {
            QVERIFY2(!ids.contains(c.id), qPrintable(c.id));
            ids << c.id;
            QVERIFY(!c.label.isEmpty() && !c.category.isEmpty());
        }
        for (const Preset &p : builtInPresets()) {
            QVERIFY(p.builtIn());
            QSet<QString> used;
            for (const Command &c : commands()) {
                for (const QString &k : p.bindings.keysOf(c.id)) {
                    QCOMPARE(normalizeKeys(k), k);
                    QVERIFY2(c.fixed || whyReserved(k).isEmpty(), qPrintable(p.name + L(" ") + k));
                    const QString slot = scopeId(c.scope) + L("/") + k;
                    QVERIFY2(!used.contains(slot), qPrintable(p.name + L(": ") + slot));
                    used << slot;
                }
            }
            QCOMPARE(p.bindings.keysOf(L("edit.cancel")), QStringList{L("Esc")});
            // No preset leaves these without keys.
            for (const char *id : {"transform.move", "transform.rotate", "transform.scale", "view.frameSelection",
                                   "view.frameAll", "time.play", "keys.delete", "edit.undo", "edit.redo", "keys.reveal",
                                   "keys.easyEase", "keys.copyEase", "keys.pasteEase", "edit.commit", "edit.shortcuts"})
                QVERIFY2(!p.bindings.keysOf(L(id)).isEmpty(), qPrintable(p.name + L(": ") + L(id)));
            // What a preset takes from a command it does not mention.
            for (const Command &c : commands())
                if (p.bindings.keysOf(c.id).isEmpty() && !builtInPresets().first().bindings.keysOf(c.id).isEmpty())
                    qInfo().noquote() << p.name << "leaves without keys:" << c.id;
        }
    }

    void presetsHaveTheirAppsKeys_data()
    {
        QTest::addColumn<QString>("preset");
        QTest::addColumn<QString>("keys");
        QTest::addColumn<QString>("command");
        const struct { const char *p, *k, *c; } rows[] = {
            {"after-effects", "V", "transform.move"}, {"after-effects", "P", "transform.move"},
            {"after-effects", "W", "transform.rotate"}, {"after-effects", "R", "transform.rotate"},
            {"after-effects", "S", "transform.scale"}, {"after-effects", "U", "keys.reveal"},
            {"after-effects", "F9", "keys.easyEase"}, {"after-effects", "Shift+C", "keys.copyEase"},
            {"after-effects", "Shift+V", "keys.pasteEase"}, {"after-effects", "Space", "time.play"},
            {"after-effects", "Delete", "keys.delete"}, {"after-effects", "F2", "edit.deselectAll"},
            {"blender", "G", "transform.move"}, {"blender", "R", "transform.rotate"}, {"blender", "S", "transform.scale"},
            {"blender", "Num+0", "view.lookThrough"}, {"blender", "Num+.", "view.frameSelection"},
            {"blender", "Home", "view.frameAll"}, {"blender", "Space", "time.play"}, {"blender", "X", "keys.delete"},
            {"blender", "Delete", "keys.delete"},
            {"maya", "Q", "transform.move"}, {"maya", "W", "transform.move"}, {"maya", "E", "transform.rotate"},
            {"maya", "R", "transform.scale"}, {"maya", "F", "view.frameSelection"}, {"maya", "A", "view.frameAll"},
            {"3ds-max", "Q", "transform.move"}, {"3ds-max", "W", "transform.move"}, {"3ds-max", "E", "transform.rotate"},
            {"3ds-max", "R", "transform.scale"}, {"3ds-max", "Z", "view.frameSelection"},
            {"3ds-max", "Alt+W", "view.maximize"}, {"3ds-max", "P", "view.orthographic"},
            {"houdini", "S", "transform.move"}, {"houdini", "T", "transform.move"}, {"houdini", "R", "transform.rotate"},
            {"houdini", "E", "transform.scale"}, {"houdini", "F", "view.frameSelection"}, {"houdini", "G", "view.frameAll"}};
        for (const auto &r : rows)
            QTest::addRow("%s %s", r.p, r.k) << L("builtin:") + L(r.p) << L(r.k) << L(r.c);
    }
    void presetsHaveTheirAppsKeys()
    {
        QFETCH(QString, preset);
        QFETCH(QString, keys);
        QFETCH(QString, command);
        const Preset *p = builtInPreset(preset);
        QVERIFY(p);
        QCOMPARE(p->bindings.commandIn(Scope::Application, normalizeKeys(keys)), command);
    }

    void modifiersResolve()
    {
        QCOMPARE(withModifiers(L("R"), Qt::ControlModifier | Qt::ShiftModifier), L("Ctrl+Shift+R"));
        QCOMPARE(withModifiers(L("Num+5"), Qt::ControlModifier), normalizeKeys(L("Ctrl+Num+5")));
        QCOMPARE(withoutNumpad(normalizeKeys(L("Ctrl+Num+5"))), L("Ctrl+5"));
        QCOMPARE(withoutNumpad(L("Ctrl+5")), QString());
        QCOMPARE(normalizeKeys(L("shift+ctrl+k")), L("Ctrl+Shift+K"));
        QCOMPARE(normalizeKeys(L("Ctrl+K, Ctrl+L")), QString()); // one combination only
        QCOMPARE(normalizeKeys(L("Num++")), L("Num++"));

        // A key press, whatever the layout (Hebrew zayin on Z; Shift+1 is "!").
        using R = ShortcutRegistry;
        QCOMPARE(R::keysFromPress(Qt::Key_Control, Qt::ControlModifier, 0x11), QString());
        QCOMPARE(R::keysFromPress(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier, 'K'), L("Ctrl+Shift+K"));
        QCOMPARE(R::keysFromPress(0x05D6, Qt::NoModifier, 'Z'), L("Z"));
        QCOMPARE(R::keysFromPress(Qt::Key_Exclam, Qt::ShiftModifier, '1'), L("Shift+1"));
        QCOMPARE(R::keysFromPress(Qt::Key_5, Qt::KeypadModifier, 0x65), L("Num+5"));
        QCOMPARE(R::keysFromPress(Qt::Key_Backtab, Qt::ShiftModifier, 0x09), L("Shift+Tab"));
        QCOMPARE(R::keysFromPress(Qt::Key_F5, Qt::NoModifier, 0x74), L("F5"));

        // The drawn keyboard follows held and clicked modifiers.
        ShortcutRegistry registry({});
        ShortcutEditor e;
        e.setRegistry(&registry);
        e.begin();
        QCOMPARE(e.keyInfo(L("C")).value(L("label")).toString(), L("Look Through Camera"));
        e.toggleModifier(Qt::ShiftModifier);
        QCOMPARE(e.keyInfo(L("C")).value(L("label")).toString(), L("Copy Ease"));
        e.toggleModifier(Qt::ShiftModifier);
        QWindow window;
        QKeyEvent down(QEvent::KeyPress, Qt::Key_Control, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &down);
        QCOMPARE(e.modifiers(), int(Qt::ControlModifier));
        QCOMPARE(e.keyInfo(L("C")).value(L("label")).toString(), L("Copy Keyframes"));
        QKeyEvent up(QEvent::KeyRelease, Qt::Key_Control, Qt::ControlModifier);
        QCoreApplication::sendEvent(&window, &up);
        QCOMPARE(e.modifiers(), 0);
        // A number-pad key without a command shows the main key's.
        QCOMPARE(e.keyInfo(L("Num+5")).value(L("label")).toString(), L("Bookmark 5"));
        // F: frames the selection, and fits the graph in the Graph Editor.
        const QVariantMap f = e.keyInfo(L("F"));
        QVERIFY(f.value(L("app")).toBool() && f.value(L("panel")).toBool());
        e.setScope(L("graphEditor"));
        QCOMPARE(e.keyInfo(L("F")).value(L("label")).toString(), L("Fit Graph to View"));
        e.setScope(L("timeline"));
        QVERIFY(!e.keyInfo(L("F")).value(L("panel")).toBool());
    }

    void panelKeysWinWhileActive()
    {
        ShortcutRegistry r({});
        QCOMPARE(r.liveKeys(L("time.nextFrame")), QStringList{L("PgDown")});
        QCOMPARE(r.liveKeys(L("rig.flyDown")), QStringList());
        QSignalSpy live(&r, &ShortcutRegistry::liveChanged);
        r.setActivePanels({L("cameraRig"), L("viewport")});
        QCOMPARE(live.count(), 1);
        QCOMPARE(r.liveKeys(L("time.nextFrame")), QStringList());
        QCOMPARE(r.liveKeys(L("rig.flyDown")), QStringList{L("PgDown")});
        r.setActivePanels({L("graphEditor"), L("timeline")});
        QCOMPARE(r.liveKeys(L("view.frameSelection")), QStringList());
        QCOMPARE(r.liveKeys(L("graph.fit")), QStringList{L("F")});
        r.setActivePanels({});
        QCOMPARE(r.liveKeys(L("view.frameSelection")), QStringList{L("F")});
        // Never two live commands for one key, in any preset and panel.
        const QList<QStringList> panels{{}, {L("viewport")}, {L("cameraRig"), L("viewport")}, {L("timeline")},
                                        {L("graphEditor"), L("timeline")}, {L("cameraRig")}};
        for (const Preset &p : builtInPresets()) {
            r.use(p.id, p.bindings);
            for (const QStringList &active : panels) {
                r.setActivePanels(active);
                QSet<QString> seen;
                for (const QString &id : r.commandIds())
                    for (const QString &k : r.liveKeys(id)) {
                        QVERIFY2(!seen.contains(k), qPrintable(p.name + L(" ") + k));
                        seen << k;
                    }
            }
        }
    }

    void conflictsAskFirst()
    {
        ShortcutRegistry registry({});
        ShortcutEditor e;
        e.setRegistry(&registry);
        e.begin();
        QVERIFY(e.give(L("view.front"), -1, L("Ctrl+1")));
        // In the same scope: nothing changes until the answer.
        QVERIFY(!e.give(L("view.back"), -1, L("Ctrl+1")));
        QCOMPARE(e.conflict().value(L("others")).toString(), L("Front View"));
        QVERIFY(e.messageIsProblem());
        QCOMPARE(e.bindings().keysOf(L("view.back")), QStringList());
        e.resolveConflict(false);
        QVERIFY(e.conflict().isEmpty());
        QCOMPARE(e.bindings().keysOf(L("view.front")), QStringList{L("Ctrl+1")});
        QVERIFY(!e.give(L("view.back"), -1, L("Ctrl+1")));
        e.resolveConflict(true);
        QCOMPARE(e.bindings().keysOf(L("view.back")), QStringList{L("Ctrl+1")});
        QCOMPARE(e.bindings().keysOf(L("view.front")), QStringList());
        // A panel's command may share an application key; the note says so.
        QVERIFY(e.give(L("graph.toggleSpeed"), -1, L("G")));
        QVERIFY(e.give(L("view.grid"), -1, L("G")));
        QVERIFY(!e.messageIsProblem() && e.message().contains(L("Graph Editor")));
        // Replacing one of several keys keeps its place.
        QVERIFY(e.give(L("transform.move"), 0, L("Shift+M")));
        QCOMPARE(e.bindings().keysOf(L("transform.move")), (QStringList{L("Shift+M"), L("P")}));
        // Never a shortcut: Escape, Tab, Windows' and the menus' keys.
        for (const char *k : {"Esc", "Shift+Tab", "Alt+F4", "Ctrl+Alt+Del", "Alt+F", "Meta+K", "Ctrl"})
            QVERIFY2(!e.give(L("view.front"), -1, L(k)), k);
        QCOMPARE(e.bindings().keysOf(L("view.front")), QStringList());
        QVERIFY(!e.give(L("edit.cancel"), -1, L("K")));
        // Undo goes back step by step; nothing reached the app.
        int steps = 0;
        for (; e.canUndo(); ++steps)
            e.undo();
        QCOMPARE(steps, 5);
        QVERIFY(!e.modified());
        QVERIFY(registry.bindings() == builtInPresets().first().bindings);
    }

    void capturingTakesTheNextKeys()
    {
        ShortcutRegistry registry({});
        ShortcutEditor e;
        e.setRegistry(&registry);
        e.begin();
        QWindow window;
        e.capture(L("view.front"), -1);
        QCOMPARE(e.capturingId(), L("view.front"));
        QTest::keyClick(&window, Qt::Key_J, Qt::ControlModifier);
        QCOMPARE(e.capturingId(), QString());
        QCOMPARE(e.bindings().keysOf(L("view.front")), QStringList{L("Ctrl+J")});
        e.capture(L("view.front"), -1);
        QTest::keyClick(&window, Qt::Key_Escape);
        QCOMPARE(e.capturingId(), QString());
        QCOMPARE(e.bindings().keysOf(L("view.front")), QStringList{L("Ctrl+J")});
        e.capture(L("edit.cancel"), 0); // fixed
        QCOMPARE(e.capturingId(), QString());
    }

    void presetsAreSavedAndRemembered()
    {
        QTemporaryDir dir;
        const QString folder = dir.filePath(L("shortcuts"));
        QString mine;
        {
            ShortcutRegistry r(folder);
            QCOMPARE(r.presetName(), L("After Effects (Default)"));
            ShortcutEditor e;
            e.setRegistry(&r);
            e.begin();
            e.selectPreset(L("builtin:blender"));
            QVERIFY(e.give(L("view.grid"), -1, L("Shift+G")));
            QVERIFY(e.modified() && e.presetBuiltIn());
            QVERIFY(!e.saveAs(L("  ")).isEmpty());
            QVERIFY(!e.saveAs(L("blender")).isEmpty()); // taken, whatever the case
            QCOMPARE(e.saveAs(L("My / Blender: v2")), QString());
            mine = e.presetId();
            QVERIFY(!e.modified() && !e.presetBuiltIn());
            QCOMPARE(e.accept(), QString());
            QCOMPARE(r.presetName(), L("My / Blender: v2"));
        }
        {
            ShortcutRegistry r(folder); // the next start
            QCOMPARE(r.presetId(), mine);
            QCOMPARE(r.bindings().keysOf(L("view.grid")), QStringList{L("Shift+G")});
            QCOMPARE(r.text(L("transform.move")), L("G"));
            // OK on a changed preset of one's own saves it there.
            ShortcutEditor e;
            e.setRegistry(&r);
            e.begin();
            QVERIFY(e.give(L("view.names"), -1, L("Shift+H")));
            QCOMPARE(e.renamePreset(L("Mine")), QString());
            QCOMPARE(e.accept(), QString());
            QVERIFY(!r.presetModified());
        }
        {
            ShortcutRegistry r(folder);
            QCOMPARE(r.presetName(), L("Mine"));
            QCOMPARE(r.bindings().keysOf(L("view.names")), QStringList{L("Shift+H")});
            // A changed built-in preset stays changed, and unsaved.
            ShortcutEditor e;
            e.setRegistry(&r);
            e.begin();
            e.selectPreset(L("builtin:maya"));
            e.removeKeys(L("transform.move"), L("Q"));
            QCOMPARE(e.accept(), QString());
        }
        {
            ShortcutRegistry r(folder);
            QCOMPARE(r.presetId(), L("builtin:maya"));
            QVERIFY(r.presetModified());
            QCOMPARE(r.bindings().keysOf(L("transform.move")), QStringList{L("W")});
            QVERIFY(builtInPreset(L("builtin:maya"))->bindings.keysOf(L("transform.move")).contains(L("Q")));
            ShortcutEditor e;
            e.setRegistry(&r);
            e.begin();
            QCOMPARE(e.presets().size(), 6); // switching lost none of the user's
            // Leaving unsaved changes can be undone; Cancel changes nothing.
            e.selectPreset(mine);
            QVERIFY(e.message().contains(L("Undo")));
            e.undo();
            QVERIFY(e.modified());
            e.selectPreset(mine);
            e.cancel();
            QCOMPARE(r.presetId(), L("builtin:maya"));
            // Deleting the preset in use goes back to the one it came from.
            e.begin();
            e.selectPreset(mine);
            QCOMPARE(e.accept(), QString());
            e.begin();
            QCOMPARE(e.deletePreset(), QString());
            QCOMPARE(r.presetId(), L("builtin:blender"));
            QCOMPARE(e.presets().size(), 5);
            QVERIFY(!e.deletePreset().isEmpty()); // built-in
        }
        QCOMPARE(ShortcutRegistry(folder).presetId(), L("builtin:blender"));
    }

    void filesThatMakeNoSenseDoNoHarm()
    {
        QTemporaryDir dir;
        const auto at = [&](const char *n) { return dir.filePath(L(n)); };
        writeFile(at("broken.json"), "{ not json");
        writeFile(at("other.json"), R"({"name":"Something else"})");
        writeFile(at("newer.json"), R"({"format":"spatialae-shortcuts","version":99,"name":"Newer"})");
        writeFile(at("active.json"), "garbage");
        // Unknown command, invalid and reserved keys, a clash, one command
        // missing altogether.
        writeFile(at("odd.json"), R"({"format":"spatialae-shortcuts","version":1,"name":"Odd","basedOn":"builtin:maya","shortcuts":{
            "no.such":["K"], "view.front":["Ctrl+9"], "view.back":["Ctrl+9","Ctrl+8"], "view.left":["Nonsense+","Tab",7],
            "edit.cancel":["K"], "file.read":[]}})");
        ShortcutRegistry r(dir.path());
        QCOMPARE(r.presetId(), defaultPresetId());
        QCOMPARE(r.store().userPresets().size(), 1);
        const Preset &odd = r.store().userPresets().first();
        QCOMPARE(odd.bindings.keysOf(L("view.front")), QStringList{L("Ctrl+9")});
        QCOMPARE(odd.bindings.keysOf(L("view.back")), QStringList{L("Ctrl+8")});
        QCOMPARE(odd.bindings.keysOf(L("view.left")), QStringList());
        QCOMPARE(odd.bindings.keysOf(L("file.read")), QStringList());
        QCOMPARE(odd.bindings.keysOf(L("edit.cancel")), QStringList{L("Esc")});
        QCOMPARE(odd.bindings.keysOf(L("transform.rotate")), QStringList{L("E")}); // from Maya
        for (const char *n : {"broken.json", "other.json", "newer.json"})
            QVERIFY(QFile::exists(at(n)));
        QVERIFY(!QFile::exists(at("active.json"))); // set aside, not lost
        // Every binding survives the way to JSON and back.
        for (const Preset &p : builtInPresets())
            QVERIFY(bindingsFromJson(bindingsToJson(p.bindings), {}) == p.bindings);
    }

    void earlierChoicesAreTakenOver()
    {
        QTemporaryDir dir;
        const QString ini = dir.filePath(L("settings.ini"));
        // P and R are the default's too: nothing to keep apart.
        writeFile(ini, "[shortcuts]\ntransform.move=P\ntransform.rotate=R\n");
        QCOMPARE(ShortcutRegistry(dir.filePath(L("a")), ini).presetId(), defaultPresetId());
        writeFile(ini, "[shortcuts]\nview.top=Ctrl+7\ntransform.scale=\nview.front=F\n");
        {
            ShortcutRegistry r(dir.filePath(L("b")), ini);
            QCOMPARE(r.presetName(), L("My Shortcuts"));
            QCOMPARE(r.text(L("view.top")), L("Ctrl+7"));
            QCOMPARE(r.text(L("transform.scale")), QString());
            QCOMPARE(r.text(L("view.front")), L("F"));
            QCOMPARE(r.text(L("view.frameSelection")), QString());
        }
        QCOMPARE(ShortcutRegistry(dir.filePath(L("b")), ini).store().userPresets().size(), 1); // once
    }

    void searchAndClipboard()
    {
        ShortcutRegistry registry({});
        ShortcutEditor e;
        e.setRegistry(&registry);
        e.begin();
        QCOMPARE(e.commandCount(), int(commands().size()));
        e.setSearch(L("ease copy"));
        QCOMPARE(e.commandCount(), 1);
        e.setSearch(L("ctrl+alt+h"));
        QCOMPARE(e.commandCount(), 1);
        e.setSearch(L("zzzz"));
        QCOMPARE(e.rowCount(), 0);
        e.setSearch({});
        e.setScope(L("cameraRig"));
        QCOMPARE(e.commandCount(), 12);
        QVERIFY(e.asText().contains(L("Easy Ease\tF9")));
        // Every modifier combination of a key is listed.
        e.setSelectedKey(L("Z"));
        QCOMPARE(e.keyRows().size(), 8);
        QCOMPARE(e.keyRows().at(1).toMap().value(L("command")).toString(), L("Undo Edit"));
    }

    void holdingAModifierIsFast()
    {
        ShortcutRegistry registry({});
        ShortcutEditor e;
        e.setRegistry(&registry);
        e.begin();
        QBENCHMARK {
            for (int i = 0; i < 104; ++i)
                e.keyInfo(QString(QChar('A' + i % 26)));
        }
        QBENCHMARK { e.setSearch(e.search().isEmpty() ? L("e") : QString()); }
    }
};

QTEST_MAIN(TestShortcuts)
#include "tst_shortcuts.moc"
