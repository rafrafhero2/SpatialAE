#pragma once

#include "Shortcuts/ShortcutPresets.h"

#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

// The keyboard shortcuts in use: the one place that knows which keys run
// which command (ui/Shortcuts: commands, presets, files).
//
// CommandKeys.qml has one Shortcut per command, bound to liveKeys(id), and
// runs the CommandAction with that id; nothing else in the app listens for a
// shortcut. Menus and tooltips show text(id).
//
// A panel's keys work while the panel has the keyboard (setActivePanels) and
// then win over an application command with the same keys. Keys are changed
// in Edit > Keyboard Shortcuts (ShortcutEditor).
class ShortcutRegistry final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("ShortcutRegistry is provided by the application.")

    // Changes with the keys: read it in a binding that calls text().
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // Changes with the keys and the active panels: for liveKeys().
    Q_PROPERTY(int liveRevision READ liveRevision NOTIFY liveChanged)
    // The preset in use ("Blender"), and whether it has unsaved changes.
    Q_PROPERTY(QString presetName READ presetName NOTIFY changed)
    Q_PROPERTY(bool presetModified READ presetModified NOTIFY changed)

public:
    // `folder`: where presets are kept ("": nowhere). `oldSettingsFile`: the
    // INI file that held shortcuts before presets existed; its choices are
    // taken over once, as the preset "My Shortcuts".
    explicit ShortcutRegistry(const QString &folder, const QString &oldSettingsFile = {}, QObject *parent = nullptr);

    [[nodiscard]] int revision() const { return m_revision; }
    [[nodiscard]] int liveRevision() const { return m_liveRevision; }
    [[nodiscard]] QString presetId() const { return m_presetId; }
    [[nodiscard]] QString presetName() const;
    [[nodiscard]] bool presetModified() const;
    [[nodiscard]] const shortcuts::ShortcutBindings &bindings() const { return m_bindings; }
    [[nodiscard]] shortcuts::PresetStore &store() { return m_store; }

    // Every command id, in list order.
    Q_INVOKABLE QStringList commandIds() const;
    // The keys that run a command now, given the active panels.
    Q_INVOKABLE QStringList liveKeys(const QString &id) const;
    // A command's first keys as Windows shows them ("" for none), for menus
    // and tooltips; hint() is the same in brackets with a space before.
    Q_INVOKABLE QString text(const QString &id) const;
    Q_INVOKABLE QString hint(const QString &id) const;
    // Whether one of a command's keys is held down (for keys that are held
    // while the mouse drags).
    Q_INVOKABLE bool isHeld(const QString &id) const;

    // The panel scopes with the keyboard ("viewport", "cameraRig"...), the
    // one that wins first.
    Q_INVOKABLE void setActivePanels(const QStringList &scopeIds);

    // Puts a set of keys to use and saves the choice. Returns why it could
    // not be saved (it is in use all the same).
    QString use(const QString &presetId, const shortcuts::ShortcutBindings &bindings);

    // Shortcuts follow the key's place, not the layout's letter: the Qt key
    // of the US layout for a Windows virtual-key code (letters, digits and
    // the punctuation keys), or 0 when it has none.
    static int latinKeyForVirtualKey(quint32 virtualKey);
    // A key press as keys (portable text); empty while only modifiers are
    // down. With a layout whose letters are not Latin the virtual key gives
    // the key's place, and Shift+1 is recorded as that, not as "!".
    static QString keysFromPress(int key, Qt::KeyboardModifiers modifiers, quint32 virtualKey);

signals:
    void changed();
    void liveChanged();

private:
    void takeOldSettings(const QString &file);

    shortcuts::PresetStore m_store;
    QString m_presetId;
    shortcuts::ShortcutBindings m_bindings;
    QList<shortcuts::Scope> m_activePanels;
    int m_revision = 0;
    int m_liveRevision = 0;
};

} // namespace spatialae::ui
