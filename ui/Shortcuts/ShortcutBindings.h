#pragma once

#include "Shortcuts/ShortcutCommands.h"

#include <QtCore/QHash>
#include <QtCore/QString>
#include <QtCore/QStringList>

namespace spatialae::shortcuts {

// Keys are one key with its modifiers as Qt portable text: "Ctrl+R", "F9",
// "Num+0" (the number pad's own key).

// Normalized text; empty when it is not exactly one key combination.
[[nodiscard]] QString normalizeKeys(const QString &keys);
// As Windows shows it.
[[nodiscard]] QString displayKeys(const QString &keys);
// Why these keys can never be a shortcut (Escape, Tab, keys Windows or the
// menu bar takes); empty when they can.
[[nodiscard]] QString whyReserved(const QString &keys);
// "Ctrl+Shift" + "R" in the order normalizeKeys writes them.
[[nodiscard]] QString withModifiers(const QString &key, Qt::KeyboardModifiers modifiers);
// A number-pad key falls back to the main key of the same name when it has
// no command of its own (Qt matches it so): "Ctrl+Num+5" -> "Ctrl+5".
// Empty for any other key.
[[nodiscard]] QString withoutNumpad(const QString &keys);

// Which keys run which command: a complete set, for every command.
//
// Two commands of one scope never share keys. A panel's command may use an
// application command's keys: it wins while its panel has the keyboard.
class ShortcutBindings
{
public:
    [[nodiscard]] QStringList keysOf(const QString &commandId) const { return m_keys.value(commandId); }
    // Replaces a command's keys. Unknown commands, fixed commands and keys
    // that do not parse are left out; the caller resolves conflicts first
    // (conflictsOf), as this does not.
    void setKeys(const QString &commandId, const QStringList &keys);

    // The commands with exactly these keys, in list order.
    [[nodiscard]] QStringList commandsWith(const QString &keys) const;
    // The command of one scope with these keys (empty: none).
    [[nodiscard]] QString commandIn(Scope scope, const QString &keys) const;
    // Other commands of the same scope that have these keys already.
    [[nodiscard]] QStringList conflictsOf(const QString &commandId, const QString &keys) const;
    // What a key press runs: the first active panel scope that has these
    // keys, else the application's command.
    [[nodiscard]] QString resolve(const QString &keys, const QList<Scope> &activePanels) const;
    // Takes these keys from every other command of the same scope, then adds
    // them to this one.
    void assign(const QString &commandId, const QString &keys);

    bool operator==(const ShortcutBindings &other) const { return m_keys == other.m_keys; }

private:
    void take(const QString &commandId, const QString &keys);

    QHash<QString, QStringList> m_keys;     // no entry: no keys
    QHash<QString, QStringList> m_commands; // keys -> commands
};

} // namespace spatialae::shortcuts
