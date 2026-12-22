#pragma once

#include "Shortcuts/ShortcutBindings.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>

#include <optional>

namespace spatialae::shortcuts {

// A named, complete set of keys. Built-in presets ship with SpatialAe and are
// read-only; the user's own are JSON files (PresetStore).
struct Preset
{
    QString id;   // "builtin:blender", "user:<file name>"
    QString name;
    QString base; // for the user's: the built-in preset it started from
    ShortcutBindings bindings;

    [[nodiscard]] bool builtIn() const { return id.startsWith(QLatin1String("builtin:")); }
};

// After Effects (the default, first), Blender, Autodesk Maya, 3ds Max, Houdini.
[[nodiscard]] const QList<Preset> &builtInPresets();
[[nodiscard]] QString defaultPresetId();
// nullptr when it is not a built-in preset.
[[nodiscard]] const Preset *builtInPreset(const QString &id);

// {"command": ["Ctrl+R", ...]} for every command, so a file is complete on
// its own ([] is "no keys").
[[nodiscard]] QJsonObject bindingsToJson(const ShortcutBindings &bindings);
// Commands the file does not know (added to SpatialAe later) take the base's
// keys where those are free. Unknown commands and keys that make no sense
// are dropped; when a file gives keys to two commands of one scope, the
// first keeps them.
[[nodiscard]] ShortcutBindings bindingsFromJson(const QJsonObject &json, const ShortcutBindings &base);

// The user's presets and the active choice, in one folder:
//   <name>.json       one preset each
//   active.json       which preset is in use, and changes to it not saved as
//                     a preset
// With an empty folder path nothing is read or saved (tests).
class PresetStore
{
public:
    struct Active
    {
        QString presetId;
        std::optional<ShortcutBindings> changes; // unsaved changes to a built-in preset
    };

    explicit PresetStore(const QString &folder);

    [[nodiscard]] QString folder() const { return m_folder; }
    [[nodiscard]] const QList<Preset> &userPresets() const { return m_user; }
    // Built-in or the user's; nullptr when there is none.
    [[nodiscard]] const Preset *find(const QString &id) const;

    // Why a preset cannot have this name (empty, taken); empty when it can.
    // `exceptId`: the preset being renamed.
    [[nodiscard]] QString whyNotName(const QString &name, const QString &exceptId = {}) const;

    // These return what went wrong, or an empty string; on failure nothing
    // changed. `id` receives the new preset's id.
    [[nodiscard]] QString create(const QString &name, const QString &base, const ShortcutBindings &bindings, QString *id);
    [[nodiscard]] QString update(const QString &id, const ShortcutBindings &bindings);
    [[nodiscard]] QString rename(const QString &id, const QString &name);
    [[nodiscard]] QString remove(const QString &id);

    // nullopt: never saved (or damaged, which is logged and set aside).
    [[nodiscard]] std::optional<Active> loadActive() const;
    [[nodiscard]] QString saveActive(const Active &active) const;

private:
    void load();
    [[nodiscard]] QString write(const Preset &preset) const;
    [[nodiscard]] QString pathOf(const QString &id) const;

    QString m_folder;
    QList<Preset> m_user; // by name
};

} // namespace spatialae::shortcuts
