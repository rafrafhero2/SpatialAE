#include "Shortcuts/ShortcutPresets.h"

#include "Diagnostics/Logging.h"
#include "Serialization/DamagedFile.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>

#include <algorithm>
#include <span>

namespace spatialae::shortcuts {

namespace {

constexpr auto kFormat = "spatialae-shortcuts";
constexpr int kVersion = 1;
constexpr qint64 kMaxFileSize = 1024 * 1024;

QString tr(const char *text)
{
    return QCoreApplication::translate("Shortcuts", text);
}

struct Keys
{
    const char *command;
    const char *keys; // separated by "|"; the first is the one menus show
};

// After Effects' own keys where it has the command. P, R and S reach the
// tool that edits that property; 1 to 9 go to bookmarks, so AE's 4, 5 and 6
// are left out. It is complete: the other presets list what they change.
constexpr Keys kAfterEffects[] = {
        {"file.read", "Ctrl+R"},
        {"file.importModel", "Ctrl+I"},
        {"file.exit", "Ctrl+Q"},
        {"edit.undo", "Ctrl+Z"},
        {"edit.redo", "Ctrl+Shift+Z"},
        {"edit.selectAll", "Ctrl+A"},
        {"edit.deselectAll", "Ctrl+Shift+A|F2"},
        {"edit.cancel", "Esc"},
        {"edit.commit", "Ctrl+Return"},
        {"edit.preferences", "Ctrl+,"},
        {"edit.shortcuts", "Ctrl+Alt+'"},
        {"layer.rename", "Return"},
        {"layer.video", "Ctrl+Alt+V"},
        {"layer.lock", "Ctrl+L"},
        {"layer.bringToFront", "Ctrl+Shift+]"},
        {"layer.bringForward", "Ctrl+]"},
        {"layer.sendBackward", "Ctrl+["},
        {"layer.sendToBack", "Ctrl+Shift+["},
        {"view.compView", "Home"},
        {"view.frameSelection", "F"},
        {"view.frameAll", "A"},
        {"view.lookThrough", "C"},
        {"view.orthographic", "O"},
        {"view.textured", "Shift+Z"},
        {"view.maximize", "`"},
        {"transform.move", "V|P"},
        {"transform.rotate", "W|R"},
        {"transform.scale", "S"},
        {"transform.localAxes", "L"},
        {"time.play", "Space"},
        {"time.nextFrame", "PgDown"},
        {"time.previousFrame", "PgUp"},
        {"time.forward10", "Shift+PgDown"},
        {"time.back10", "Shift+PgUp"},
        {"time.start", "Ctrl+Alt+Left"},
        {"time.end", "Ctrl+Alt+Right"},
        {"keys.easyEase", "F9"},
        {"keys.easeIn", "Shift+F9"},
        {"keys.easeOut", "Ctrl+Shift+F9"},
        {"keys.hold", "Ctrl+Alt+H"},
        {"keys.copy", "Ctrl+C"},
        {"keys.paste", "Ctrl+V"},
        {"keys.delete", "Delete|Backspace"},
        {"keys.reveal", "U"},
        {"keys.copyEase", "Shift+C"},
        {"keys.pasteEase", "Shift+V"},
        {"keys.graphEditor", "Shift+F3"},
        {"camera.next", "N"},
        {"camera.previous", "Shift+N"},
        {"camera.focusPanel", "Shift+F"},
        {"camera.clickToFocus", "Ctrl+Shift+F"},
        {"camera.focusPeaking", "Shift+P"},
        {"camera.addBookmark", "Ctrl+B"},
        {"camera.bookmark1", "1"},
        {"camera.bookmark2", "2"},
        {"camera.bookmark3", "3"},
        {"camera.bookmark4", "4"},
        {"camera.bookmark5", "5"},
        {"camera.bookmark6", "6"},
        {"camera.bookmark7", "7"},
        {"camera.bookmark8", "8"},
        {"camera.bookmark9", "9"},
        {"viewport.zoomIn", "."},
        {"viewport.zoomOut", ","},
        {"timeline.zoomIn", "="},
        {"timeline.zoomOut", "-"},
        {"timeline.fit", ";"},
        {"graph.fit", "F"},
        {"rig.flyForward", "Up"},
        {"rig.flyBack", "Down"},
        {"rig.flyLeft", "Left"},
        {"rig.flyRight", "Right"},
        {"rig.flyUp", "PgUp"},
        {"rig.flyDown", "PgDown"},
        {"rig.fastForward", "Shift+Up"},
        {"rig.fastBack", "Shift+Down"},
        {"rig.fastLeft", "Shift+Left"},
        {"rig.fastRight", "Shift+Right"},
        {"rig.fastUp", "Shift+PgUp"},
        {"rig.fastDown", "Shift+PgDown"},
};

// Numpad views, G / R / S.
constexpr Keys kBlender[] = {
        {"transform.move", "G"},
        {"transform.rotate", "R"},
        {"transform.scale", "S"},
        {"transform.localAxes", ","},
        {"view.lookThrough", "Num+0"},
        {"view.frameSelection", "Num+."},
        {"view.frameAll", "Home"},
        {"view.compView", "Ctrl+Home"},
        {"view.orthographic", "Num+5"},
        {"view.front", "Num+1"},
        {"view.back", "Ctrl+Num+1"},
        {"view.right", "Num+3"},
        {"view.left", "Ctrl+Num+3"},
        {"view.top", "Num+7"},
        {"view.bottom", "Ctrl+Num+7"},
        {"view.textured", "Z"},
        {"view.maximize", "Ctrl+Space"},
        {"edit.selectAll", "A"},
        {"edit.deselectAll", "Alt+A"},
        {"keys.delete", "X|Delete"},
        {"layer.rename", "F2"},
        {"layer.video", "H"},
        {"layer.unparent", "Alt+P"},
        {"time.nextFrame", "Right|PgDown"},
        {"time.previousFrame", "Left|PgUp"},
        {"time.start", "Shift+Left"},
        {"time.end", "Shift+Right"},
        {"viewport.zoomIn", "Num++"},
        {"viewport.zoomOut", "Num+-"},
        {"viewport.orbitLeft", "Num+4"},
        {"viewport.orbitRight", "Num+6"},
        {"viewport.orbitUp", "Num+8"},
        {"viewport.orbitDown", "Num+2"},
        {"viewport.panLeft", "Ctrl+Num+4"},
        {"viewport.panRight", "Ctrl+Num+6"},
        {"viewport.panUp", "Ctrl+Num+8"},
        {"viewport.panDown", "Ctrl+Num+2"},
        {"timeline.zoomIn", "Num++"},
        {"timeline.zoomOut", "Num+-"},
        {"timeline.fit", "Home"},
        {"graph.fit", "Home"},
};

// SpatialAe has no separate select tool (every tool selects), so Q is Move.
constexpr Keys kMaya[] = {
        {"transform.move", "W|Q"},
        {"transform.rotate", "E"},
        {"transform.scale", "R"},
        {"view.frameSelection", "F"},
        {"view.frameAll", "A"},
        {"edit.undo", "Ctrl+Z|Z"},
        {"edit.redo", "Ctrl+Y|Ctrl+Shift+Z"},
        {"keys.delete", "Delete|Backspace"},
        {"layer.video", "Ctrl+H"},
        {"layer.unparent", "Shift+P"},
        {"camera.focusPeaking", "Ctrl+Shift+P"},
        {"time.nextFrame", "Alt+.|PgDown"},
        {"time.previousFrame", "Alt+,|PgUp"},
        {"view.maximize", "Ctrl+Space"},
        {"graph.fit", "A|F"},
        {"timeline.fit", "A"},
};

// Q as in Maya. P toggles perspective.
constexpr Keys kMax[] = {
        {"transform.move", "W|Q"},
        {"transform.rotate", "E"},
        {"transform.scale", "R"},
        {"transform.localAxes", "Ctrl+Shift+L"},
        {"view.frameSelection", "Z"},
        {"view.frameAll", "Ctrl+Alt+Z"},
        {"view.maximize", "Alt+W"},
        {"view.orthographic", "P"},
        {"view.front", "F"},
        {"view.back", "K"},
        {"view.left", "L"},
        {"view.top", "T"},
        {"view.bottom", "B"},
        {"view.lookThrough", "C"},
        {"view.grid", "G"},
        {"view.textured", "F3|Shift+Z"},
        {"view.compView", "Shift+Home"},
        {"edit.redo", "Ctrl+Y|Ctrl+Shift+Z"},
        {"edit.deselectAll", "Ctrl+D"},
        {"keys.delete", "Delete"},
        {"time.play", "/|Space"},
        {"time.nextFrame", ".|PgDown"},
        {"time.previousFrame", ",|PgUp"},
        {"time.start", "Home"},
        {"time.end", "End"},
        {"viewport.zoomIn", "["},
        {"viewport.zoomOut", "]"},
        {"graph.fit", "Z"},
        {"timeline.fit", "Z"},
};

// Space is held to navigate, so Up plays, as in Houdini. S as Q in Maya.
constexpr Keys kHoudini[] = {
        {"transform.move", "T|S"},
        {"transform.rotate", "R"},
        {"transform.scale", "E"},
        {"view.frameSelection", "F"},
        {"view.frameAll", "G"},
        {"view.maximize", "Ctrl+B"},
        {"camera.addBookmark", "Ctrl+Shift+B"},
        {"view.textured", "Shift+W"},
        {"edit.redo", "Ctrl+Y|Ctrl+Shift+Z"},
        {"keys.delete", "Delete"},
        {"time.play", "Up|Shift+Space"},
        {"time.nextFrame", "Right|PgDown"},
        {"time.previousFrame", "Left|PgUp"},
        {"time.start", "Ctrl+Up"},
        {"time.end", "Ctrl+Down"},
        {"viewport.navigate", "Space"},
        {"graph.fit", "G|F"},
        {"timeline.fit", "G"},
};

void apply(ShortcutBindings &bindings, std::span<const Keys> table)
{
    // First every listed command lets go of its old keys, so that the order
    // of the table does not matter.
    for (const Keys &k : table)
        bindings.setKeys(QLatin1String(k.command), {});
    for (const Keys &k : table)
        for (const QString &one : QString::fromLatin1(k.keys).split(QLatin1Char('|')))
            bindings.assign(QLatin1String(k.command), one);
}

Preset makePreset(const char *id, const char *name, std::span<const Keys> changes)
{
    Preset p;
    p.id = QStringLiteral("builtin:") + QLatin1String(id);
    p.name = QString::fromLatin1(name);
    p.base = p.id;
    apply(p.bindings, kAfterEffects);
    apply(p.bindings, changes);
    p.bindings.setKeys(QStringLiteral("edit.cancel"), {}); // fixed: Escape
    return p;
}

QString writeJson(const QString &path, const QJsonObject &json)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(json).toJson()) < 0 || !file.commit()) {
        qCWarning(lcUi).noquote() << "Shortcuts not saved to" << path << ":" << file.errorString();
        return tr("could not save %1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
    }
    return {};
}

// nullopt when the file is not one of ours or cannot be read.
std::optional<QJsonObject> readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileSize)
        return std::nullopt;
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    const int version = json.value(QLatin1String("version")).toInt();
    if (json.value(QLatin1String("format")).toString() != QLatin1String(kFormat) || version < 1 || version > kVersion)
        return std::nullopt;
    return json;
}

QJsonObject header()
{
    return {{QStringLiteral("format"), QLatin1String(kFormat)}, {QStringLiteral("version"), kVersion}};
}

const ShortcutBindings &baseBindings(const QString &base)
{
    const Preset *p = builtInPreset(base);
    return p ? p->bindings : builtInPresets().first().bindings;
}

} // namespace

const QList<Preset> &builtInPresets()
{
    static const QList<Preset> presets{
        makePreset("after-effects", "After Effects (Default)", {}),
        makePreset("blender", "Blender", kBlender),
        makePreset("maya", "Autodesk Maya", kMaya),
        makePreset("3ds-max", "3ds Max", kMax),
        makePreset("houdini", "Houdini", kHoudini),
    };
    return presets;
}

QString defaultPresetId()
{
    return builtInPresets().first().id;
}

const Preset *builtInPreset(const QString &id)
{
    for (const Preset &p : builtInPresets())
        if (p.id == id)
            return &p;
    return nullptr;
}

QJsonObject bindingsToJson(const ShortcutBindings &bindings)
{
    QJsonObject json;
    for (const Command &c : commands())
        if (!c.fixed)
            json.insert(c.id, QJsonArray::fromStringList(bindings.keysOf(c.id)));
    return json;
}

ShortcutBindings bindingsFromJson(const QJsonObject &json, const ShortcutBindings &base)
{
    ShortcutBindings out;
    for (const Command &c : commands()) {
        if (c.fixed) {
            out.setKeys(c.id, {});
            continue;
        }
        for (const QJsonValue &v : json.value(c.id).toArray()) {
            const QString keys = normalizeKeys(v.toString());
            if (!keys.isEmpty() && out.conflictsOf(c.id, keys).isEmpty())
                out.assign(c.id, keys);
        }
    }
    for (const Command &c : commands()) {
        if (c.fixed || json.value(c.id).isArray())
            continue;
        for (const QString &keys : base.keysOf(c.id))
            if (out.conflictsOf(c.id, keys).isEmpty())
                out.assign(c.id, keys);
    }
    return out;
}

PresetStore::PresetStore(const QString &folder)
    : m_folder(folder)
{
    load();
}

QString PresetStore::pathOf(const QString &id) const
{
    return QDir(m_folder).filePath(id.mid(id.indexOf(QLatin1Char(':')) + 1) + QStringLiteral(".json"));
}

void PresetStore::load()
{
    if (m_folder.isEmpty())
        return;
    for (const QFileInfo &file : QDir(m_folder).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        if (file.fileName().compare(QLatin1String("active.json"), Qt::CaseInsensitive) == 0)
            continue;
        const std::optional<QJsonObject> json = readJson(file.filePath());
        const QString name = json ? json->value(QLatin1String("name")).toString().trimmed() : QString();
        if (name.isEmpty() || !whyNotName(name).isEmpty()) {
            // Left as it is: it may be from a newer SpatialAe, or the user's own.
            qCWarning(lcUi).noquote() << "Shortcut preset ignored (not readable, or its name is taken):" << file.filePath();
            continue;
        }
        Preset p;
        p.id = QStringLiteral("user:") + file.completeBaseName();
        p.name = name;
        p.base = json->value(QLatin1String("basedOn")).toString();
        if (!builtInPreset(p.base))
            p.base = defaultPresetId();
        p.bindings = bindingsFromJson(json->value(QLatin1String("shortcuts")).toObject(), baseBindings(p.base));
        m_user << p;
    }
    std::sort(m_user.begin(), m_user.end(),
              [](const Preset &a, const Preset &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
}

const Preset *PresetStore::find(const QString &id) const
{
    for (const Preset &p : m_user)
        if (p.id == id)
            return &p;
    return builtInPreset(id);
}

QString PresetStore::whyNotName(const QString &name, const QString &exceptId) const
{
    const QString n = name.trimmed();
    if (n.isEmpty())
        return tr("give the preset a name");
    if (n.size() > 60)
        return tr("the name is too long");
    for (const QList<Preset> *list : {&builtInPresets(), &m_user})
        for (const Preset &p : *list)
            if (p.id != exceptId && p.name.compare(n, Qt::CaseInsensitive) == 0)
                return tr("there is already a preset named %1").arg(p.name);
    return {};
}

QString PresetStore::write(const Preset &preset) const
{
    if (m_folder.isEmpty())
        return {};
    QJsonObject json = header();
    json.insert(QStringLiteral("name"), preset.name);
    json.insert(QStringLiteral("basedOn"), preset.base);
    json.insert(QStringLiteral("shortcuts"), bindingsToJson(preset.bindings));
    return writeJson(pathOf(preset.id), json);
}

QString PresetStore::create(const QString &name, const QString &base, const ShortcutBindings &bindings, QString *id)
{
    if (const QString why = whyNotName(name); !why.isEmpty())
        return why;
    Preset p;
    p.name = name.trimmed();
    p.base = builtInPreset(base) ? base : defaultPresetId();
    p.bindings = bindings;
    // A file name from the preset's: letters and digits of any script.
    QString file;
    for (const QChar c : p.name)
        file += c.isLetterOrNumber() ? c.toLower() : QLatin1Char('-');
    // "preset-" keeps clear of active.json and of Windows' device names.
    file.prepend(QStringLiteral("preset-"));
    QString unique = file;
    const auto taken = [&](const QString &f) {
        const QString candidate = QStringLiteral("user:") + f;
        return find(candidate) || (!m_folder.isEmpty() && QFile::exists(pathOf(candidate)));
    };
    for (int n = 2; taken(unique); ++n)
        unique = file + QLatin1Char('-') + QString::number(n);
    p.id = QStringLiteral("user:") + unique;
    if (const QString why = write(p); !why.isEmpty())
        return why;
    const auto at = std::lower_bound(m_user.begin(), m_user.end(), p, [](const Preset &a, const Preset &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_user.insert(at, p);
    if (id)
        *id = p.id;
    return {};
}

QString PresetStore::update(const QString &id, const ShortcutBindings &bindings)
{
    for (Preset &p : m_user) {
        if (p.id != id)
            continue;
        Preset next = p;
        next.bindings = bindings;
        if (const QString why = write(next); !why.isEmpty())
            return why;
        p = next;
        return {};
    }
    return tr("built-in presets cannot be changed");
}

QString PresetStore::rename(const QString &id, const QString &name)
{
    if (const QString why = whyNotName(name, id); !why.isEmpty())
        return why;
    for (Preset &p : m_user) {
        if (p.id != id)
            continue;
        Preset next = p; // the file keeps its name: active.json refers to it
        next.name = name.trimmed();
        if (const QString why = write(next); !why.isEmpty())
            return why;
        p = next;
        std::sort(m_user.begin(), m_user.end(),
                  [](const Preset &a, const Preset &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        return {};
    }
    return tr("built-in presets cannot be renamed");
}

QString PresetStore::remove(const QString &id)
{
    for (qsizetype i = 0; i < m_user.size(); ++i) {
        if (m_user[i].id != id)
            continue;
        if (!m_folder.isEmpty()) {
            QFile file(pathOf(id));
            if (file.exists() && !file.remove())
                return tr("could not delete %1: %2").arg(QDir::toNativeSeparators(file.fileName()), file.errorString());
        }
        m_user.removeAt(i);
        return {};
    }
    return tr("built-in presets cannot be deleted");
}

std::optional<PresetStore::Active> PresetStore::loadActive() const
{
    const QString path = QDir(m_folder).filePath(QStringLiteral("active.json"));
    if (m_folder.isEmpty() || !QFile::exists(path))
        return std::nullopt;
    const std::optional<QJsonObject> json = readJson(path);
    if (!json) {
        qCWarning(lcUi).noquote() << "The active shortcuts could not be read; using the default. Kept as"
                                  << setAsideDamagedFile(path);
        return std::nullopt;
    }
    Active active;
    active.presetId = json->value(QLatin1String("preset")).toString();
    if (json->value(QLatin1String("shortcuts")).isObject())
        active.changes = bindingsFromJson(json->value(QLatin1String("shortcuts")).toObject(), baseBindings(active.presetId));
    return active;
}

QString PresetStore::saveActive(const Active &active) const
{
    if (m_folder.isEmpty())
        return {};
    QJsonObject json = header();
    json.insert(QStringLiteral("preset"), active.presetId);
    if (active.changes)
        json.insert(QStringLiteral("shortcuts"), bindingsToJson(*active.changes));
    return writeJson(QDir(m_folder).filePath(QStringLiteral("active.json")), json);
}

} // namespace spatialae::shortcuts
