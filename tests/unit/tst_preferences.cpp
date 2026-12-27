// Preferences: the application settings (ranges, saving) and the key's place
// on other keyboard layouts. Shortcuts: tst_shortcuts.
// Each test uses its own INI file in a temporary folder.
#include "AppSettings.h"
#include "ShortcutRegistry.h"

#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using spatialae::ui::AppSettings;
using spatialae::ui::ShortcutRegistry;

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
            QCOMPARE(s.guideThirds() || s.guideSafeAreas() || s.guideCenter(), false);
            s.setGuideThirds(true);
            s.setGuideCenter(true);
            QCOMPARE(s.snapMove(), AppSettings::kSnapMoveMin);
            QCOMPARE(s.snapScale(), 10.0);
        }
        {
            AppSettings s(path);
            QCOMPARE(s.snapRotate(), 5.0);
            QCOMPARE(s.showGrid(), false);
            QCOMPARE(s.parentKeepsPosition(), false);
            QCOMPARE(s.guideThirds(), true); // remembered between sessions
            QCOMPARE(s.guideSafeAreas(), false);
            QCOMPARE(s.guideCenter(), true);
            s.resetAll();
            QCOMPARE(s.guideThirds(), false);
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
