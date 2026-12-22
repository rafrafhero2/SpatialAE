// Preferences: the keyboard shortcut registry (defaults, changes, conflicts,
// reserved keys, saving) and the application settings (ranges, saving).
// Each test uses its own INI file in a temporary folder.
#include "AppSettings.h"
#include "ShortcutRegistry.h"

#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using raf3d::ui::AppSettings;
using raf3d::ui::ShortcutRegistry;

class TestPreferences : public QObject
{
    Q_OBJECT

private slots:
    // Older versions saved the focus aids for every camera: a file with them
    // switched on must not bring them back.
    void oldFocusAidSettingsAreDropped()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("settings.ini"));
        {
            QSettings s(path, QSettings::IniFormat);
            s.setValue(QStringLiteral("viewport/focusPlane"), true);
            s.setValue(QStringLiteral("viewport/blurMap"), true);
            s.setValue(QStringLiteral("viewport/textured"), true);
        }
        {
            const AppSettings settings(path);
            QVERIFY(settings.texturedView()); // the rest is kept
        }
        QSettings s(path, QSettings::IniFormat);
        QVERIFY(!s.contains(QStringLiteral("viewport/focusPlane")) && !s.contains(QStringLiteral("viewport/blurMap")));
        QVERIFY(s.contains(QStringLiteral("viewport/textured")));
    }

    // Shortcuts follow the key's place: the US key for a virtual-key code.
    void latinKeysByPlace()
    {
        QCOMPARE(ShortcutRegistry::latinKeyForVirtualKey('Z'), int(Qt::Key_Z));
        QCOMPARE(ShortcutRegistry::latinKeyForVirtualKey('A'), int(Qt::Key_A));
        QCOMPARE(ShortcutRegistry::latinKeyForVirtualKey('7'), int(Qt::Key_7));
        QCOMPARE(ShortcutRegistry::latinKeyForVirtualKey(0xBC), int(Qt::Key_Comma));
        QCOMPARE(ShortcutRegistry::latinKeyForVirtualKey(0xDD), int(Qt::Key_BracketRight));
        QCOMPARE(ShortcutRegistry::latinKeyForVirtualKey(0x70), 0); // F1: not a layout key
        QCOMPARE(ShortcutRegistry::latinKeyForScanCode(0x2C), int(Qt::Key_Z));
        QCOMPARE(ShortcutRegistry::latinKeyForScanCode(0), 0);
    }

    void defaultsAreUniqueAndValid()
    {
        ShortcutRegistry r({});
        QSet<QString> ids, keys;
        for (const ShortcutRegistry::Definition &d : ShortcutRegistry::definitions()) {
            QVERIFY2(!ids.contains(d.id), qPrintable(d.id));
            ids.insert(d.id);
            QVERIFY(!d.label.isEmpty());
            if (d.defaultSequence.isEmpty())
                continue;
            const QString seq = ShortcutRegistry::normalize(d.defaultSequence);
            QVERIFY2(!seq.isEmpty(), qPrintable(d.id));
            QVERIFY2(!keys.contains(seq), qPrintable(d.id + QStringLiteral(" duplicates ") + seq));
            keys.insert(seq);
        }
        QCOMPARE(r.sequence(QStringLiteral("file.read")), QStringLiteral("Ctrl+R"));
        QCOMPARE(r.sequence(QStringLiteral("edit.commit")), QStringLiteral("Ctrl+Return"));
        QCOMPARE(r.sequence(QStringLiteral("keys.copyEase")), QStringLiteral("Shift+C"));
        QCOMPARE(r.sequence(QStringLiteral("keys.pasteEase")), QStringLiteral("Shift+V"));
        QCOMPARE(r.keys().value(QStringLiteral("transform.move")).toString(), QStringLiteral("V"));
        QCOMPARE(r.customCount(), 0);
        for (const QVariant &a : r.actions())
            QVERIFY(a.toMap().value(QStringLiteral("conflict")).toString().isEmpty());
    }

    void changeConflictAndReplace()
    {
        ShortcutRegistry r({});
        QSignalSpy changed(&r, &ShortcutRegistry::changed);
        QCOMPARE(r.setSequence(QStringLiteral("view.front"), QStringLiteral("ctrl+1")), QString());
        QCOMPARE(r.sequence(QStringLiteral("view.front")), QStringLiteral("Ctrl+1"));
        QCOMPARE(changed.size(), 1);
        // Keys another command has: refused unless replacing.
        const QString why = r.setSequence(QStringLiteral("view.back"), QStringLiteral("Ctrl+1"));
        QVERIFY(why.contains(QStringLiteral("Front View")));
        QCOMPARE(r.sequence(QStringLiteral("view.back")), QString());
        QCOMPARE(r.actionUsing(QStringLiteral("Ctrl+1")), QStringLiteral("view.front"));
        QCOMPARE(r.setSequence(QStringLiteral("view.back"), QStringLiteral("Ctrl+1"), true), QString());
        QCOMPARE(r.sequence(QStringLiteral("view.front")), QString());
        QCOMPARE(r.sequence(QStringLiteral("view.back")), QStringLiteral("Ctrl+1"));
        // Reset takes the default back from whoever has it.
        QCOMPARE(r.setSequence(QStringLiteral("view.back"), QStringLiteral("F"), true), QString());
        QCOMPARE(r.sequence(QStringLiteral("view.frameSelection")), QString());
        r.resetToDefault(QStringLiteral("view.frameSelection"));
        QCOMPARE(r.sequence(QStringLiteral("view.frameSelection")), QStringLiteral("F"));
        QCOMPARE(r.sequence(QStringLiteral("view.back")), QString());
        r.clearSequence(QStringLiteral("file.read"));
        QCOMPARE(r.sequence(QStringLiteral("file.read")), QString());
        QVERIFY(r.customCount() > 0);
        r.resetAll();
        QCOMPARE(r.customCount(), 0);
        QCOMPARE(r.sequence(QStringLiteral("file.read")), QStringLiteral("Ctrl+R"));
    }

    void refusesWhatCannotBeAShortcut()
    {
        ShortcutRegistry r({});
        QVERIFY(!r.setSequence(QStringLiteral("nope"), QStringLiteral("Ctrl+1")).isEmpty());
        QVERIFY(!r.setSequence(QStringLiteral("view.front"), QStringLiteral("Esc")).isEmpty());
        QVERIFY(!r.setSequence(QStringLiteral("view.front"), QStringLiteral("Tab")).isEmpty());
        QVERIFY(!r.setSequence(QStringLiteral("view.front"), QStringLiteral("Alt+F4")).isEmpty());
        QVERIFY(!r.setSequence(QStringLiteral("view.front"), QStringLiteral("Ctrl+K, Ctrl+S")).isEmpty());
        QVERIFY(!r.setSequence(QStringLiteral("view.front"), QString()).isEmpty());
        QCOMPARE(r.sequence(QStringLiteral("view.front")), QString());
    }

    void keyPressesBecomeSequences()
    {
        ShortcutRegistry r({});
        QCOMPARE(r.sequenceFromKey(Qt::Key_Control, Qt::ControlModifier), QString());
        QCOMPARE(r.sequenceFromKey(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier), QStringLiteral("Ctrl+Shift+K"));
        QCOMPARE(r.sequenceFromKey(Qt::Key_F5, Qt::NoModifier), QStringLiteral("F5"));
        // A Hebrew letter (zayin, on the Z key: scan code 0x2C) is recorded
        // as the Latin key at its place, as shortcuts are matched.
        QCOMPARE(r.sequenceFromKey(0x05D6, Qt::NoModifier, 0x2C), QStringLiteral("Z"));
        QCOMPARE(r.sequenceFromKey(0x05EA, Qt::ControlModifier, 0x33), QStringLiteral("Ctrl+,")); // tav on ','
        QCOMPARE(r.sequenceFromKey(Qt::Key_K, Qt::ControlModifier, 0x25), QStringLiteral("Ctrl+K"));
        QCOMPARE(r.sequenceFromKey(Qt::Key_Backtab, Qt::ShiftModifier), QStringLiteral("Shift+Tab"));
        // The keypad flag is not part of a shortcut.
        QCOMPARE(r.sequenceFromKey(Qt::Key_5, Qt::KeypadModifier), QStringLiteral("5"));
    }

    void savedAndRestored()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("settings.ini"));
        {
            ShortcutRegistry r(path);
            QCOMPARE(r.setSequence(QStringLiteral("view.top"), QStringLiteral("Ctrl+7")), QString());
            r.clearSequence(QStringLiteral("transform.scale"));
        }
        {
            ShortcutRegistry r(path);
            QCOMPARE(r.sequence(QStringLiteral("view.top")), QStringLiteral("Ctrl+7"));
            QCOMPARE(r.sequence(QStringLiteral("transform.scale")), QString());
            QCOMPARE(r.customCount(), 2);
            // Back to the default: removed from the file.
            r.resetToDefault(QStringLiteral("view.top"));
        }
        {
            QSettings s(path, QSettings::IniFormat);
            QVERIFY(!s.contains(QStringLiteral("shortcuts/view.top")));
            QVERIFY(s.contains(QStringLiteral("shortcuts/transform.scale")));
            // A hand-edited file: unknown ids, junk and a clash are ignored.
            s.setValue(QStringLiteral("shortcuts/no.such"), QStringLiteral("Ctrl+9"));
            s.setValue(QStringLiteral("shortcuts/view.left"), QStringLiteral("Ctrl+K, Ctrl+K"));
            s.setValue(QStringLiteral("shortcuts/view.right"), QStringLiteral("Ctrl+R"));
        }
        ShortcutRegistry r(path);
        QCOMPARE(r.sequence(QStringLiteral("view.left")), QString());
        QCOMPARE(r.sequence(QStringLiteral("view.right")), QString());
        QCOMPARE(r.sequence(QStringLiteral("file.read")), QStringLiteral("Ctrl+R"));
    }

    void settingsRangesAndSaving()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("settings.ini"));
        {
            AppSettings s(path);
            QCOMPARE(s.snapMove(), 10.0);
            QCOMPARE(s.parentKeepsPosition(), true);
            QSignalSpy changed(&s, &AppSettings::changed);
            s.setSnapRotate(5.0);
            s.setSnapMove(-3.0); // clamped to the minimum
            s.setSnapScale(qQNaN()); // ignored
            s.setShowGrid(false);
            s.setParentKeepsPosition(false);
            s.setShowGrid(false); // no change, no signal
            QCOMPARE(changed.size(), 4);
            QCOMPARE(s.snapMove(), AppSettings::kSnapMoveMin);
            QCOMPARE(s.snapScale(), 10.0);
        }
        {
            AppSettings s(path);
            QCOMPARE(s.snapRotate(), 5.0);
            QCOMPARE(s.showGrid(), false);
            QCOMPARE(s.parentKeepsPosition(), false);
            s.resetAll();
        }
        {
            QSettings raw(path, QSettings::IniFormat);
            raw.setValue(QStringLiteral("viewport/snapRotate"), 99999);
        }
        AppSettings s(path);
        QCOMPARE(s.showGrid(), true);
        QCOMPARE(s.snapRotate(), AppSettings::kSnapRotateMax);
        AppSettings unsaved{QString()};
        QCOMPARE(unsaved.filePath(), QString());
        unsaved.setShowLabels(false);
        QCOMPARE(unsaved.showLabels(), false);
    }
};

QTEST_GUILESS_MAIN(TestPreferences)
#include "tst_preferences.moc"
