#include "ViewModels/ShortcutEditor.h"

#include "ViewModels/ShortcutRegistry.h"

#include <QtCore/QCoreApplication>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>

#include <array>
#include <optional>

namespace spatialae::ui {

using shortcuts::Command;
using shortcuts::Preset;
using shortcuts::Scope;

namespace {

constexpr qsizetype kUndoLimit = 200;

// "Cannot" + reason, as a sentence.
QString sentence(QString text)
{
    if (!text.isEmpty())
        text[0] = text[0].toUpper();
    return text.endsWith(QLatin1Char('.')) ? text : text + QLatin1Char('.');
}

struct ModifierRow
{
    Qt::KeyboardModifiers modifiers;
    const char *text;
};
const std::array<ModifierRow, 8> kModifierRows{{{Qt::NoModifier, QT_TRANSLATE_NOOP("spatialae::ui::ShortcutEditor", "None")},
                                                {Qt::ControlModifier, "Ctrl"},
                                                {Qt::AltModifier, "Alt"},
                                                {Qt::ShiftModifier, "Shift"},
                                                {Qt::ControlModifier | Qt::AltModifier, "Ctrl+Alt"},
                                                {Qt::ControlModifier | Qt::ShiftModifier, "Ctrl+Shift"},
                                                {Qt::AltModifier | Qt::ShiftModifier, "Alt+Shift"},
                                                {Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier, "Ctrl+Alt+Shift"}}};

} // namespace

ShortcutEditor::ShortcutEditor(QObject *parent)
    : QAbstractListModel(parent)
{
}

ShortcutEditor::~ShortcutEditor() = default;

void ShortcutEditor::setRegistry(ShortcutRegistry *registry)
{
    if (m_registry == registry)
        return;
    m_registry = registry;
    emit registryChanged();
    emit presetsChanged();
    begin();
    setOpen(false);
}

void ShortcutEditor::setOpen(bool open)
{
    if (m_open == open)
        return;
    m_open = open;
    if (open)
        qApp->installEventFilter(this);
    else
        qApp->removeEventFilter(this);
    emit openChanged();
}

const Preset *ShortcutEditor::preset() const
{
    return m_registry ? m_registry->store().find(m_now.presetId) : nullptr;
}

// --- The copy ---------------------------------------------------------------

void ShortcutEditor::begin()
{
    if (!m_registry)
        return;
    m_now = {m_registry->presetId(), m_registry->bindings()};
    m_undo.clear();
    m_latched = {};
    m_held = {};
    m_capturingId.clear();
    m_closedGroups.clear();
    say({}, false);
    rebuildRows();
    setOpen(true);
    emit captureChanged();
    emit edited();
    bumpKeys();
}

QString ShortcutEditor::accept()
{
    if (!m_registry)
        return {};
    stopCapture();
    if (modified() && !presetBuiltIn()) {
        // On failure the changes stay in use, unsaved (use() keeps them).
        if (const QString why = m_registry->store().update(m_now.presetId, m_now.bindings); !why.isEmpty()) {
            say(sentence(why), true);
            m_registry->use(m_now.presetId, m_now.bindings);
            return why;
        }
    }
    const QString why = m_registry->use(m_now.presetId, m_now.bindings);
    if (why.isEmpty())
        setOpen(false);
    else
        say(sentence(why), true);
    return why;
}

void ShortcutEditor::cancel()
{
    stopCapture();
    setOpen(false);
}

void ShortcutEditor::push()
{
    m_undo << m_now;
    if (m_undo.size() > kUndoLimit)
        m_undo.removeFirst();
}

void ShortcutEditor::afterEdit()
{
    // Searching by keys changes which rows match; otherwise the rows stay
    // and the list keeps its place.
    if (m_search.isEmpty()) {
        if (!m_rows.isEmpty())
            emit dataChanged(index(0), index(int(m_rows.size()) - 1), {KeysRole, ChangedRole});
    } else {
        rebuildRows();
    }
    emit edited();
    bumpKeys();
}

void ShortcutEditor::undo()
{
    if (m_undo.isEmpty())
        return;
    stopCapture();
    m_now = m_undo.takeLast();
    say(tr("Undone."), false);
    afterEdit();
}

void ShortcutEditor::say(const QString &message, bool problem, const QVariantMap &conflict)
{
    if (m_message == message && m_problem == problem && m_conflict == conflict)
        return;
    m_message = message;
    m_problem = problem;
    m_conflict = conflict;
    emit messageChanged();
}

// --- Presets ----------------------------------------------------------------

QVariantList ShortcutEditor::presets() const
{
    QVariantList list;
    if (!m_registry)
        return list;
    for (const QList<Preset> *presets : {&shortcuts::builtInPresets(), &m_registry->store().userPresets()})
        for (const Preset &p : *presets)
            list << QVariantMap{{QStringLiteral("id"), p.id}, {QStringLiteral("name"), p.name}, {QStringLiteral("builtIn"), p.builtIn()}};
    return list;
}

QString ShortcutEditor::presetName() const
{
    const Preset *p = preset();
    return p ? p->name : QString();
}

bool ShortcutEditor::presetBuiltIn() const
{
    const Preset *p = preset();
    return !p || p->builtIn();
}

bool ShortcutEditor::modified() const
{
    const Preset *p = preset();
    return p && !(p->bindings == m_now.bindings);
}

void ShortcutEditor::selectPreset(const QString &id)
{
    const Preset *p = m_registry ? m_registry->store().find(id) : nullptr;
    if (!p || (p->id == m_now.presetId && !modified()))
        return;
    stopCapture();
    const bool lost = modified();
    const QString before = presetName();
    push();
    m_now = {p->id, p->bindings};
    say(lost ? tr("Changes to %1 were not saved as a preset. Undo brings them back.").arg(before) : QString(), false);
    afterEdit();
}

QString ShortcutEditor::saveAs(const QString &name)
{
    if (!m_registry)
        return tr("not ready");
    const Preset *p = preset();
    QString id;
    if (const QString why = m_registry->store().create(name, p ? p->base : QString(), m_now.bindings, &id); !why.isEmpty())
        return why;
    m_now.presetId = id;
    emit presetsChanged();
    say(tr("Saved as %1.").arg(presetName()), false);
    afterEdit();
    return {};
}

QString ShortcutEditor::renamePreset(const QString &name)
{
    if (!m_registry)
        return tr("not ready");
    if (const QString why = m_registry->store().rename(m_now.presetId, name); !why.isEmpty())
        return why;
    emit presetsChanged();
    emit edited();
    return {};
}

QString ShortcutEditor::deletePreset()
{
    const Preset *p = preset();
    if (!m_registry || !p)
        return tr("not ready");
    const QString id = p->id;
    const QString name = p->name;
    const Preset *base = shortcuts::builtInPreset(p->base);
    if (const QString why = m_registry->store().remove(id); !why.isEmpty())
        return why;
    const State fallback{base->id, base->bindings};
    QString why;
    if (m_registry->presetId() == id)
        why = m_registry->use(fallback.presetId, fallback.bindings);
    m_undo.clear(); // its steps may lead back to the deleted preset
    m_now = fallback;
    emit presetsChanged();
    say(why.isEmpty() ? tr("%1 was deleted.").arg(name) : sentence(why), !why.isEmpty());
    afterEdit();
    return why;
}

QString ShortcutEditor::asText() const
{
    QString text = tr("SpatialAe keyboard shortcuts: %1").arg(presetName()) + (modified() ? tr(" (modified)") : QString()) +
                   QLatin1Char('\n');
    QString group;
    for (const Command &c : shortcuts::commands()) {
        if (c.category != group) {
            group = c.category;
            text += QLatin1Char('\n') + group + QLatin1Char('\n');
        }
        QStringList keys;
        for (const QString &k : m_now.bindings.keysOf(c.id))
            keys << shortcuts::displayKeys(k);
        text += c.label + QLatin1Char('\t') + keys.join(QStringLiteral(", ")) + QLatin1Char('\n');
    }
    return text;
}

void ShortcutEditor::copyToClipboard() const
{
    QGuiApplication::clipboard()->setText(asText());
    const_cast<ShortcutEditor *>(this)->say(tr("Every shortcut was copied to the clipboard as text."), false);
}

// --- Changing keys ----------------------------------------------------------

void ShortcutEditor::capture(const QString &commandId, int index)
{
    const Command *command = shortcuts::findCommand(commandId);
    if (!command)
        return;
    if (command->fixed) {
        say(tr("Escape is fixed: it cancels a drag or a rename, leaves click to focus, then clears the selection."), false);
        return;
    }
    m_capturingId = commandId;
    m_capturingIndex = index;
    say(tr("Press the new keys for %1. Escape stops.").arg(command->label), false);
    emit captureChanged();
}

void ShortcutEditor::stopCapture()
{
    if (m_capturingId.isEmpty())
        return;
    m_capturingId.clear();
    m_capturingIndex = -1;
    say({}, false);
    emit captureChanged();
}

void ShortcutEditor::place(const QString &commandId, int index, const QString &keys)
{
    push();
    const QStringList before = m_now.bindings.keysOf(commandId);
    m_now.bindings.assign(commandId, keys); // takes them from others
    QStringList list = before;
    list.removeAll(keys);
    if (index >= 0 && index < before.size() && before[index] != keys)
        list[list.indexOf(before[index])] = keys;
    else
        list << keys;
    m_now.bindings.setKeys(commandId, list);
}

bool ShortcutEditor::give(const QString &commandId, int index, const QString &keys)
{
    const Command *command = shortcuts::findCommand(commandId);
    const QString k = shortcuts::normalizeKeys(keys);
    if (!command || command->fixed || k.isEmpty()) {
        say(tr("These keys cannot be a shortcut."), true);
        return false;
    }
    if (const QString why = shortcuts::whyReserved(k); !why.isEmpty()) {
        say(sentence(why), true);
        return false;
    }
    const QStringList now = m_now.bindings.keysOf(commandId);
    if (now.contains(k)) {
        say(tr("%1 already has %2.").arg(command->label, shortcuts::displayKeys(k)), false);
        return true;
    }
    if (const QStringList others = m_now.bindings.conflictsOf(commandId, k); !others.isEmpty()) {
        const QString other = shortcuts::findCommand(others.first())->label;
        say(tr("%1 is used by %2.").arg(shortcuts::displayKeys(k), other), true,
            {{QStringLiteral("id"), commandId},
             {QStringLiteral("index"), index},
             {QStringLiteral("keys"), k},
             {QStringLiteral("text"), shortcuts::displayKeys(k)},
             {QStringLiteral("command"), command->label},
             {QStringLiteral("others"), other}});
        return false;
    }
    place(commandId, index, k);
    // Another scope with the same keys is allowed; say which one wins.
    QString note;
    for (const QString &id : m_now.bindings.commandsWith(k)) {
        const Command *other = shortcuts::findCommand(id);
        if (other->scope == command->scope)
            continue;
        if (command->scope == Scope::Application)
            note = tr("While the %1 is active, %2 still runs %3 there.")
                       .arg(shortcuts::scopeLabel(other->scope), shortcuts::displayKeys(k), other->label);
        else if (other->scope == Scope::Application)
            note = tr("While the %1 is active, %2 runs %3 instead of %4.")
                       .arg(shortcuts::scopeLabel(command->scope), shortcuts::displayKeys(k), command->label, other->label);
    }
    say(note, false);
    afterEdit();
    return true;
}

void ShortcutEditor::resolveConflict(bool reassign)
{
    const QVariantMap c = m_conflict;
    say({}, false);
    if (!reassign || c.isEmpty())
        return;
    place(c.value(QStringLiteral("id")).toString(), c.value(QStringLiteral("index")).toInt(), c.value(QStringLiteral("keys")).toString());
    say(tr("%1 now runs %2; %3 no longer has it.")
            .arg(c.value(QStringLiteral("text")).toString(), c.value(QStringLiteral("command")).toString(),
                 c.value(QStringLiteral("others")).toString()),
        false);
    afterEdit();
}

void ShortcutEditor::removeKeys(const QString &commandId, const QString &keys)
{
    const Command *command = shortcuts::findCommand(commandId);
    QStringList list = m_now.bindings.keysOf(commandId);
    if (!command || command->fixed || !list.contains(keys))
        return;
    stopCapture();
    push();
    list.removeAll(keys);
    m_now.bindings.setKeys(commandId, list);
    say(tr("%1 no longer has %2.").arg(command->label, shortcuts::displayKeys(keys)), false);
    afterEdit();
}

// --- The keyboard -----------------------------------------------------------

void ShortcutEditor::bumpKeys()
{
    ++m_keysRevision;
    emit keysChanged();
    emit keyRowsChanged();
}

QVariantMap ShortcutEditor::keyInfo(const QString &key) const
{
    QString keys = shortcuts::withModifiers(key, m_held | m_latched);
    QStringList ids = m_now.bindings.commandsWith(keys);
    if (ids.isEmpty()) {
        keys = shortcuts::withoutNumpad(keys);
        if (!keys.isEmpty())
            ids = m_now.bindings.commandsWith(keys);
    }
    QString app;
    QString panel;
    QStringList tip;
    for (const QString &id : std::as_const(ids)) {
        const Command *c = shortcuts::findCommand(id);
        if (c->scope == Scope::Application) {
            app = c->label;
            tip << tr("%1: %2").arg(shortcuts::scopeLabel(c->scope), c->label);
        } else if (m_scope == QLatin1String("all") || m_scope == QLatin1String("application") ||
                   m_scope == shortcuts::scopeId(c->scope)) {
            if (panel.isEmpty())
                panel = c->label;
            tip << tr("%1: %2").arg(shortcuts::scopeLabel(c->scope), c->label);
        }
    }
    const bool panelFirst = m_scope != QLatin1String("all") && m_scope != QLatin1String("application");
    const QString label = panelFirst ? (panel.isEmpty() ? app : panel) : (app.isEmpty() ? panel : app);
    if (!tip.isEmpty())
        tip.prepend(shortcuts::displayKeys(keys));
    return {{QStringLiteral("label"), label},
            {QStringLiteral("app"), !app.isEmpty()},
            {QStringLiteral("panel"), !panel.isEmpty()},
            {QStringLiteral("tip"), tip.join(QLatin1Char('\n'))}};
}

QVariantList ShortcutEditor::keyRows() const
{
    QVariantList rows;
    if (m_selectedKey.isEmpty())
        return rows;
    for (const ModifierRow &m : kModifierRows) {
        QString keys = shortcuts::withModifiers(m_selectedKey, m.modifiers);
        QStringList ids = m_now.bindings.commandsWith(keys);
        bool inherited = false;
        if (ids.isEmpty()) {
            const QString plain = shortcuts::withoutNumpad(keys);
            if (!plain.isEmpty() && !m_now.bindings.commandsWith(plain).isEmpty()) {
                keys = plain;
                ids = m_now.bindings.commandsWith(plain);
                inherited = true;
            }
        }
        const QString label = m.modifiers == Qt::NoModifier ? tr(m.text) : QString::fromLatin1(m.text);
        if (ids.isEmpty())
            rows << QVariantMap{{QStringLiteral("modifiers"), label},    {QStringLiteral("keys"), keys},
                                {QStringLiteral("command"), QString()},  {QStringLiteral("commandId"), QString()},
                                {QStringLiteral("scope"), QString()},    {QStringLiteral("panel"), false},
                                {QStringLiteral("inherited"), false},    {QStringLiteral("fixed"), false}};
        for (const QString &id : std::as_const(ids)) {
            const Command *c = shortcuts::findCommand(id);
            rows << QVariantMap{{QStringLiteral("modifiers"), label},
                                {QStringLiteral("keys"), keys},
                                {QStringLiteral("command"), c->label},
                                {QStringLiteral("commandId"), id},
                                {QStringLiteral("scope"), shortcuts::scopeLabel(c->scope)},
                                {QStringLiteral("panel"), c->scope != Scope::Application},
                                {QStringLiteral("inherited"), inherited},
                                {QStringLiteral("fixed"), c->fixed}};
        }
    }
    return rows;
}

void ShortcutEditor::setSelectedKey(const QString &key)
{
    if (m_selectedKey == key)
        return;
    m_selectedKey = key;
    emit selectedKeyChanged();
    emit keyRowsChanged();
}

void ShortcutEditor::setHeld(Qt::KeyboardModifiers modifiers)
{
    modifiers &= Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier;
    if (m_held == modifiers)
        return;
    m_held = modifiers;
    ++m_keysRevision;
    emit keysChanged();
}

void ShortcutEditor::toggleModifier(int modifier)
{
    m_latched ^= Qt::KeyboardModifiers::fromInt(modifier);
    ++m_keysRevision;
    emit keysChanged();
}

bool ShortcutEditor::eventFilter(QObject *watched, QEvent *event)
{
    // Key events reach the window first, then item by item: handle them once.
    if (!watched->isWindowType())
        return false;
    switch (event->type()) {
    case QEvent::WindowDeactivate:
    case QEvent::FocusOut: setHeld({}); return false;
    case QEvent::KeyPress:
    case QEvent::KeyRelease: break;
    default: return false;
    }
    auto *press = static_cast<QKeyEvent *>(event);
    // modifiers() is the state before the key itself changes it.
    Qt::KeyboardModifiers held = press->modifiers();
    const Qt::KeyboardModifier own = press->key() == Qt::Key_Shift     ? Qt::ShiftModifier
                                     : press->key() == Qt::Key_Control ? Qt::ControlModifier
                                     : press->key() == Qt::Key_Alt     ? Qt::AltModifier
                                                                       : Qt::NoModifier;
    held.setFlag(own, own != Qt::NoModifier && event->type() == QEvent::KeyPress);
    setHeld(held);
    if (m_capturingId.isEmpty())
        return false;
    if (event->type() == QEvent::KeyPress && !press->isAutoRepeat()) {
        if (press->key() == Qt::Key_Escape) {
            stopCapture();
            return true;
        }
        const QString keys = ShortcutRegistry::keysFromPress(press->key(), press->modifiers(), press->nativeVirtualKey());
        if (!keys.isEmpty()) {
            const QString id = m_capturingId;
            const int index = m_capturingIndex;
            stopCapture();
            give(id, index, keys);
        }
    }
    return true;
}

// --- The command list -------------------------------------------------------

QVariantList ShortcutEditor::scopes() const
{
    QVariantList list{QVariantMap{{QStringLiteral("id"), QStringLiteral("all")}, {QStringLiteral("label"), tr("All Commands")}}};
    for (const Scope s : shortcuts::allScopes())
        list << QVariantMap{{QStringLiteral("id"), shortcuts::scopeId(s)}, {QStringLiteral("label"), shortcuts::scopeLabel(s)}};
    return list;
}

void ShortcutEditor::setScope(const QString &scope)
{
    if (m_scope == scope)
        return;
    m_scope = scope;
    emit scopeChanged();
    rebuildRows();
    ++m_keysRevision;
    emit keysChanged();
}

void ShortcutEditor::setSearch(const QString &search)
{
    if (m_search == search)
        return;
    m_search = search;
    emit searchChanged();
    rebuildRows();
}

void ShortcutEditor::toggleGroup(const QString &group)
{
    if (!m_closedGroups.remove(group))
        m_closedGroups.insert(group);
    rebuildRows();
}

void ShortcutEditor::rebuildRows()
{
    // Every word must be found in the command's group, name or keys.
    const QStringList words = m_search.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QList<Row> rows;
    qsizetype header = -1;
    for (const Command &c : shortcuts::commands()) {
        // A search looks everywhere, whatever the scope chosen.
        if (words.isEmpty() && m_scope != QLatin1String("all") && shortcuts::scopeId(c.scope) != m_scope)
            continue;
        if (!words.isEmpty()) {
            QString text = c.category + QLatin1Char(' ') + c.label;
            for (const QString &k : m_now.bindings.keysOf(c.id))
                text += QLatin1Char(' ') + k + QLatin1Char(' ') + shortcuts::displayKeys(k);
            if (!std::all_of(words.cbegin(), words.cend(),
                             [&](const QString &w) { return text.contains(w, Qt::CaseInsensitive); }))
                continue;
        }
        if (header < 0 || rows[header].group != c.category) {
            header = rows.size();
            rows << Row{nullptr, c.category, 0};
        }
        ++rows[header].count;
        if (!words.isEmpty() || !m_closedGroups.contains(c.category))
            rows << Row{&c, c.category, 0};
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
    emit rowsChanged();
}

int ShortcutEditor::commandCount() const
{
    int n = 0;
    for (const Row &r : m_rows)
        n += r.count;
    return n;
}

int ShortcutEditor::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariantList ShortcutEditor::keysOf(const QString &commandId) const
{
    QVariantList list;
    for (const QString &k : m_now.bindings.keysOf(commandId))
        list << QVariantMap{{QStringLiteral("keys"), k}, {QStringLiteral("text"), shortcuts::displayKeys(k)}};
    return list;
}

QVariant ShortcutEditor::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows[index.row()];
    switch (role) {
    case TypeRole: return row.command ? QStringLiteral("command") : QStringLiteral("group");
    case IdRole: return row.command ? row.command->id : row.group;
    case LabelRole: return row.command ? row.command->label : row.group;
    case KeysRole: return row.command ? keysOf(row.command->id) : QVariantList();
    case OpenRole: return !m_search.simplified().isEmpty() || !m_closedGroups.contains(row.group);
    case CountRole: return row.count;
    case FixedRole: return row.command && row.command->fixed;
    case ChangedRole: {
        const Preset *p = preset();
        return row.command && p && p->bindings.keysOf(row.command->id) != m_now.bindings.keysOf(row.command->id);
    }
    default: return {};
    }
}

QHash<int, QByteArray> ShortcutEditor::roleNames() const
{
    return {{TypeRole, "type"},   {IdRole, "rowId"},      {LabelRole, "label"}, {KeysRole, "keys"},
            {OpenRole, "opened"}, {CountRole, "count"},   {FixedRole, "fixed"}, {ChangedRole, "changed"}};
}

} // namespace spatialae::ui
