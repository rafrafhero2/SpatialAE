#include "ViewModels/ShortcutRegistry.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QFile>
#include <QtCore/QSettings>
#include <QtGui/QKeySequence>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <algorithm>

namespace spatialae::ui {

using shortcuts::Command;
using shortcuts::Preset;
using shortcuts::PresetStore;
using shortcuts::Scope;
using shortcuts::ShortcutBindings;

ShortcutRegistry::ShortcutRegistry(const QString &folder, const QString &oldSettingsFile, QObject *parent)
    : QObject(parent)
    , m_store(folder)
{
    m_presetId = shortcuts::defaultPresetId();
    m_bindings = shortcuts::builtInPresets().first().bindings;
    if (const std::optional<PresetStore::Active> active = m_store.loadActive()) {
        if (const Preset *preset = m_store.find(active->presetId)) {
            m_presetId = preset->id;
            m_bindings = active->changes ? *active->changes : preset->bindings;
        } else {
            qCWarning(lcUi).noquote() << "The shortcut preset in use is gone:" << active->presetId << "- using the default";
        }
    } else if (!folder.isEmpty()) {
        takeOldSettings(oldSettingsFile);
    }
}

void ShortcutRegistry::takeOldSettings(const QString &file)
{
    if (file.isEmpty() || !QFile::exists(file))
        return;
    QSettings old(file, QSettings::IniFormat);
    old.beginGroup(QStringLiteral("shortcuts"));
    ShortcutBindings bindings = m_bindings;
    bool differs = false;
    for (const QString &id : old.childKeys()) {
        const Command *command = shortcuts::findCommand(id);
        const QString raw = old.value(id).toString();
        const QString keys = shortcuts::normalizeKeys(raw);
        if (!command || command->fixed || (!raw.isEmpty() && (keys.isEmpty() || !shortcuts::whyReserved(keys).isEmpty())))
            continue;
        // Keys the default has for that command anyway need no preset.
        if (!keys.isEmpty() && m_bindings.keysOf(id).contains(keys))
            continue;
        if (keys.isEmpty() && m_bindings.keysOf(id).isEmpty())
            continue;
        bindings.setKeys(id, {});
        if (!keys.isEmpty())
            bindings.assign(id, keys);
        differs = true;
    }
    if (!differs)
        return;
    QString id;
    const QString why = m_store.create(tr("My Shortcuts"), m_presetId, bindings, &id);
    if (!why.isEmpty()) {
        qCWarning(lcUi).noquote() << "Earlier shortcut changes were not taken over:" << why;
        return;
    }
    use(id, bindings);
    qCInfo(lcUi) << "Earlier shortcut changes are now the preset My Shortcuts";
}

QString ShortcutRegistry::presetName() const
{
    const Preset *p = m_store.find(m_presetId);
    return p ? p->name : QString();
}

bool ShortcutRegistry::presetModified() const
{
    const Preset *p = m_store.find(m_presetId);
    return p && !(p->bindings == m_bindings);
}

QStringList ShortcutRegistry::commandIds() const
{
    QStringList ids;
    for (const Command &c : shortcuts::commands())
        ids << c.id;
    return ids;
}

QStringList ShortcutRegistry::liveKeys(const QString &id) const
{
    const Command *command = shortcuts::findCommand(id);
    if (!command || (command->scope != Scope::Application && !m_activePanels.contains(command->scope)))
        return {};
    QStringList keys = m_bindings.keysOf(id);
    keys.removeIf([&](const QString &k) { return m_bindings.resolve(k, m_activePanels) != id; });
    return keys;
}

QString ShortcutRegistry::text(const QString &id) const
{
    return shortcuts::displayKeys(m_bindings.keysOf(id).value(0));
}

QString ShortcutRegistry::hint(const QString &id) const
{
    const QString t = text(id);
    return t.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(t);
}

bool ShortcutRegistry::isHeld(const QString &id) const
{
#ifdef Q_OS_WIN
    for (const QString &keys : liveKeys(id)) {
        const Qt::Key key = QKeySequence::fromString(keys, QKeySequence::PortableText)[0].key();
        int vk = key == Qt::Key_Space ? VK_SPACE : 0;
        for (quint32 candidate = 0x30; vk == 0 && candidate < 0xE0; ++candidate)
            if (latinKeyForVirtualKey(candidate) == key)
                vk = static_cast<int>(candidate);
        if (vk != 0 && (GetAsyncKeyState(vk) & 0x8000))
            return true;
    }
#else
    Q_UNUSED(id);
#endif
    return false;
}

void ShortcutRegistry::setActivePanels(const QStringList &scopeIds)
{
    QList<Scope> panels;
    for (const QString &name : scopeIds)
        for (const Scope s : shortcuts::allScopes())
            if (s != Scope::Application && shortcuts::scopeId(s) == name && !panels.contains(s))
                panels << s;
    if (panels == m_activePanels)
        return;
    m_activePanels = panels;
    ++m_liveRevision;
    emit liveChanged();
}

QString ShortcutRegistry::use(const QString &presetId, const ShortcutBindings &bindings)
{
    const Preset *preset = m_store.find(presetId);
    if (!preset)
        return tr("the preset is gone");
    PresetStore::Active active{preset->id, std::nullopt};
    if (!(preset->bindings == bindings))
        active.changes = bindings;
    const bool same = m_presetId == preset->id && m_bindings == bindings;
    m_presetId = preset->id;
    m_bindings = bindings;
    const QString why = m_store.saveActive(active);
    if (!same) {
        ++m_liveRevision;
        emit liveChanged();
    }
    // The preset's name or saved state may have changed all the same.
    ++m_revision;
    emit changed();
    return why;
}

int ShortcutRegistry::latinKeyForVirtualKey(quint32 vk)
{
    if (vk >= 'A' && vk <= 'Z')
        return Qt::Key_A + static_cast<int>(vk - 'A');
    if (vk >= '0' && vk <= '9')
        return Qt::Key_0 + static_cast<int>(vk - '0');
    switch (vk) { // the US layout's VK_OEM_* keys
    case 0xBA: return Qt::Key_Semicolon;
    case 0xBB: return Qt::Key_Equal;
    case 0xBC: return Qt::Key_Comma;
    case 0xBD: return Qt::Key_Minus;
    case 0xBE: return Qt::Key_Period;
    case 0xBF: return Qt::Key_Slash;
    case 0xC0: return Qt::Key_QuoteLeft;
    case 0xDB: return Qt::Key_BracketLeft;
    case 0xDC: return Qt::Key_Backslash;
    case 0xDD: return Qt::Key_BracketRight;
    case 0xDE: return Qt::Key_Apostrophe;
    default: return 0;
    }
}

QString ShortcutRegistry::keysFromPress(int key, Qt::KeyboardModifiers modifiers, quint32 virtualKey)
{
    if (key == 0)
        return {};
    if (const int latin = latinKeyForVirtualKey(virtualKey))
        key = latin;
    if (key == Qt::Key_Backtab) // Shift+Tab arrives as Backtab
        key = Qt::Key_Tab;
    const Qt::KeyboardModifiers mods = modifiers & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier |
                                                    Qt::MetaModifier | Qt::KeypadModifier);
    return shortcuts::normalizeKeys(
        QKeySequence(QKeyCombination(mods, static_cast<Qt::Key>(key))).toString(QKeySequence::PortableText));
}

} // namespace spatialae::ui
