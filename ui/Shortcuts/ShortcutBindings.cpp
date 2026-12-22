#include "Shortcuts/ShortcutBindings.h"

#include <QtCore/QCoreApplication>
#include <QtGui/QKeySequence>

#include <algorithm>

namespace spatialae::shortcuts {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Shortcuts", text);
}

QKeyCombination combination(const QString &keys)
{
    const QKeySequence k = QKeySequence::fromString(keys, QKeySequence::PortableText);
    return k.count() == 1 ? k[0] : QKeyCombination(Qt::Key_unknown);
}

// The letters that open a menu with Alt (the "&" in Main.qml's menu titles).
constexpr QStringView kMenuLetters = u"FELVTIKCSH";

} // namespace

QString normalizeKeys(const QString &keys)
{
    const QString s = keys.trimmed();
    if (s.isEmpty())
        return {};
    const QKeySequence k = QKeySequence::fromString(s, QKeySequence::PortableText);
    if (k.count() != 1 || k[0].key() == Qt::Key_unknown || k[0].key() == 0)
        return {};
    switch (k[0].key()) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr: return {};
    default: return k.toString(QKeySequence::PortableText);
    }
}

QString displayKeys(const QString &keys)
{
    if (keys.isEmpty())
        return {};
    QString text = QKeySequence::fromString(keys, QKeySequence::PortableText).toString(QKeySequence::NativeText);
    if (combination(keys).key() == Qt::Key_Return) // as the key is labelled
        text.replace(QLatin1String("Return"), QLatin1String("Enter"));
    return text;
}

QString whyReserved(const QString &keys)
{
    const QKeyCombination k = combination(keys);
    const Qt::Key key = k.key();
    const Qt::KeyboardModifiers mods = k.keyboardModifiers();
    if (key == Qt::Key_Escape)
        return tr("%1 is fixed: it cancels").arg(displayKeys(keys));
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab)
        return tr("%1 is reserved: it moves between fields").arg(displayKeys(keys));
    if ((key == Qt::Key_F4 && mods == Qt::AltModifier) ||
        (key == Qt::Key_Delete && mods == (Qt::ControlModifier | Qt::AltModifier)) || (mods & Qt::MetaModifier))
        return tr("%1 is reserved by Windows").arg(displayKeys(keys));
    if (mods == Qt::AltModifier && key >= Qt::Key_A && key <= Qt::Key_Z && kMenuLetters.contains(QChar(int(key))))
        return tr("%1 opens a menu").arg(displayKeys(keys));
    return {};
}

QString withModifiers(const QString &key, Qt::KeyboardModifiers modifiers)
{
    const QKeyCombination k = combination(key);
    return QKeySequence(QKeyCombination(k.keyboardModifiers() | modifiers, k.key())).toString(QKeySequence::PortableText);
}

QString withoutNumpad(const QString &keys)
{
    const QKeyCombination k = combination(keys);
    if (!(k.keyboardModifiers() & Qt::KeypadModifier))
        return {};
    return QKeySequence(QKeyCombination(k.keyboardModifiers() & ~Qt::KeypadModifier, k.key()))
        .toString(QKeySequence::PortableText);
}

void ShortcutBindings::take(const QString &commandId, const QString &keys)
{
    if (const auto it = m_commands.find(keys); it != m_commands.end()) {
        it->removeAll(commandId);
        if (it->isEmpty())
            m_commands.erase(it);
    }
    if (const auto it = m_keys.find(commandId); it != m_keys.end()) {
        it->removeAll(keys);
        if (it->isEmpty())
            m_keys.erase(it);
    }
}

void ShortcutBindings::setKeys(const QString &commandId, const QStringList &keys)
{
    const Command *command = findCommand(commandId);
    if (!command)
        return;
    for (const QString &old : keysOf(commandId))
        take(commandId, old);
    QStringList list;
    if (command->fixed) {
        list << QStringLiteral("Esc");
    } else {
        for (const QString &k : keys) {
            const QString n = normalizeKeys(k);
            if (!n.isEmpty() && whyReserved(n).isEmpty() && !list.contains(n))
                list << n;
        }
    }
    if (list.isEmpty())
        return;
    m_keys.insert(commandId, list);
    for (const QString &k : std::as_const(list))
        m_commands[k] << commandId;
}

QStringList ShortcutBindings::commandsWith(const QString &keys) const
{
    QStringList ids = m_commands.value(keys);
    if (ids.size() > 1) {
        const QList<Command> &all = commands();
        std::sort(ids.begin(), ids.end(), [&](const QString &a, const QString &b) {
            return findCommand(a) - all.constData() < findCommand(b) - all.constData();
        });
    }
    return ids;
}

QString ShortcutBindings::commandIn(Scope scope, const QString &keys) const
{
    const auto it = m_commands.constFind(keys);
    if (it == m_commands.cend())
        return {};
    for (const QString &id : *it)
        if (findCommand(id)->scope == scope)
            return id;
    return {};
}

QStringList ShortcutBindings::conflictsOf(const QString &commandId, const QString &keys) const
{
    const Command *command = findCommand(commandId);
    QStringList others;
    if (!command)
        return others;
    for (const QString &id : commandsWith(keys))
        if (id != commandId && findCommand(id)->scope == command->scope)
            others << id;
    return others;
}

QString ShortcutBindings::resolve(const QString &keys, const QList<Scope> &activePanels) const
{
    for (const Scope scope : activePanels)
        if (const QString id = commandIn(scope, keys); !id.isEmpty())
            return id;
    return commandIn(Scope::Application, keys);
}

void ShortcutBindings::assign(const QString &commandId, const QString &keys)
{
    const Command *command = findCommand(commandId);
    const QString k = normalizeKeys(keys);
    if (!command || command->fixed || k.isEmpty() || !whyReserved(k).isEmpty())
        return;
    for (const QString &other : conflictsOf(commandId, k))
        take(other, k);
    QStringList list = keysOf(commandId);
    if (!list.contains(k))
        setKeys(commandId, list << k);
}

} // namespace spatialae::shortcuts
