#include "ViewModels/ShortcutRegistry.h"

#include <QtCore/QSettings>
#include <QtGui/QKeySequence>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace raf3d::ui {

const QList<ShortcutRegistry::Definition> &ShortcutRegistry::definitions()
{
    // Defaults follow After Effects where AE has the same command.
    static const QList<Definition> defs = [] {
        const QString file = tr("File"), edit = tr("Edit"), layer = tr("Layer"), view = tr("View"),
                      transform = tr("Transform"), time = tr("Time"), keys = tr("Keyframes"), cameraCat = tr("Camera"), sync = tr("Sync"), help = tr("Help");
        return QList<Definition>{
            {QStringLiteral("file.read"), file, tr("Read Active Comp"), QStringLiteral("Ctrl+R")},
            {QStringLiteral("file.importModel"), file, tr("Import 3D Model"), QStringLiteral("Ctrl+I")},
            {QStringLiteral("file.exit"), file, tr("Exit"), QStringLiteral("Ctrl+Q")},
            {QStringLiteral("edit.undo"), edit, tr("Undo Edit"), QStringLiteral("Ctrl+Z")},
            {QStringLiteral("edit.redo"), edit, tr("Redo Edit"), QStringLiteral("Ctrl+Shift+Z")},
            {QStringLiteral("edit.selectAll"), edit, tr("Select All"), QStringLiteral("Ctrl+A")},
            {QStringLiteral("edit.deselectAll"), edit, tr("Deselect All"), QStringLiteral("Ctrl+Shift+A")},
            {QStringLiteral("edit.commit"), edit, tr("Commit to After Effects"), QStringLiteral("Ctrl+Return")},
            {QStringLiteral("edit.discard"), edit, tr("Discard Edits"), QString()},
            {QStringLiteral("edit.preferences"), edit, tr("Preferences"), QStringLiteral("Ctrl+,")},
            {QStringLiteral("layer.rename"), layer, tr("Rename"), QString()},
            {QStringLiteral("layer.video"), layer, tr("Show / Hide (Video)"), QStringLiteral("Ctrl+Alt+V")},
            {QStringLiteral("layer.lock"), layer, tr("Lock / Unlock"), QStringLiteral("Ctrl+L")},
            {QStringLiteral("layer.unparent"), layer, tr("Unparent"), QString()},
            {QStringLiteral("layer.bringToFront"), layer, tr("Bring to Front"), QStringLiteral("Ctrl+Shift+]")},
            {QStringLiteral("layer.bringForward"), layer, tr("Bring Forward"), QStringLiteral("Ctrl+]")},
            {QStringLiteral("layer.sendBackward"), layer, tr("Send Backward"), QStringLiteral("Ctrl+[")},
            {QStringLiteral("layer.sendToBack"), layer, tr("Send to Back"), QStringLiteral("Ctrl+Shift+[")},
            {QStringLiteral("view.compView"), view, tr("Comp View"), QStringLiteral("Home")},
            {QStringLiteral("view.frameSelection"), view, tr("Frame Selection"), QStringLiteral("F")},
            {QStringLiteral("view.frameAll"), view, tr("Frame All"), QStringLiteral("A")},
            {QStringLiteral("view.lookThrough"), view, tr("Look Through Camera"), QStringLiteral("C")},
            {QStringLiteral("view.orthographic"), view, tr("Orthographic"), QStringLiteral("O")},
            {QStringLiteral("view.front"), view, tr("Front View"), QString()},
            {QStringLiteral("view.back"), view, tr("Back View"), QString()},
            {QStringLiteral("view.left"), view, tr("Left View"), QString()},
            {QStringLiteral("view.right"), view, tr("Right View"), QString()},
            {QStringLiteral("view.top"), view, tr("Top View"), QString()},
            {QStringLiteral("view.bottom"), view, tr("Bottom View"), QString()},
            {QStringLiteral("view.grid"), view, tr("Grid and Axes"), QString()},
            {QStringLiteral("view.parentLinks"), view, tr("Parent Links"), QString()},
            {QStringLiteral("view.names"), view, tr("Camera and Light Names"), QString()},
            {QStringLiteral("view.textured"), view, tr("Textured View"), QStringLiteral("Shift+Z")},
            {QStringLiteral("view.refreshTextures"), view, tr("Refresh Textures"), QString()},
            {QStringLiteral("transform.move"), transform, tr("Move"), QStringLiteral("V")},
            {QStringLiteral("transform.rotate"), transform, tr("Rotate"), QStringLiteral("W")},
            {QStringLiteral("transform.scale"), transform, tr("Scale"), QStringLiteral("S")},
            {QStringLiteral("transform.localAxes"), transform, tr("Local Axes"), QStringLiteral("L")},
            // After Effects' keys.
            {QStringLiteral("time.play"), time, tr("Play / Pause"), QStringLiteral("Space")},
            {QStringLiteral("time.nextFrame"), time, tr("Next Frame"), QStringLiteral("PgDown")},
            {QStringLiteral("time.previousFrame"), time, tr("Previous Frame"), QStringLiteral("PgUp")},
            {QStringLiteral("time.forward10"), time, tr("Forward 10 Frames"), QStringLiteral("Shift+PgDown")},
            {QStringLiteral("time.back10"), time, tr("Back 10 Frames"), QStringLiteral("Shift+PgUp")},
            {QStringLiteral("time.start"), time, tr("Go to Start"), QStringLiteral("Ctrl+Alt+Left")},
            {QStringLiteral("time.end"), time, tr("Go to End"), QStringLiteral("Ctrl+Alt+Right")},
            {QStringLiteral("time.readTime"), time, tr("Go to After Effects' Time"), QString()},
            {QStringLiteral("keys.easyEase"), keys, tr("Easy Ease"), QStringLiteral("F9")},
            {QStringLiteral("keys.easeIn"), keys, tr("Easy Ease In"), QStringLiteral("Shift+F9")},
            {QStringLiteral("keys.easeOut"), keys, tr("Easy Ease Out"), QStringLiteral("Ctrl+Shift+F9")},
            {QStringLiteral("keys.linear"), keys, tr("Linear"), QString()},
            {QStringLiteral("keys.hold"), keys, tr("Hold Keyframe"), QStringLiteral("Ctrl+Alt+H")},
            {QStringLiteral("keys.copy"), keys, tr("Copy Keyframes"), QStringLiteral("Ctrl+C")},
            {QStringLiteral("keys.paste"), keys, tr("Paste Keyframes"), QStringLiteral("Ctrl+V")},
            {QStringLiteral("keys.delete"), edit, tr("Delete (keyframes, layers or rig)"), QStringLiteral("Delete")},
            {QStringLiteral("keys.reveal"), keys, tr("Reveal Animated Properties"), QStringLiteral("U")},
            {QStringLiteral("keys.copyEase"), keys, tr("Copy Ease"), QStringLiteral("Shift+C")},
            {QStringLiteral("keys.pasteEase"), keys, tr("Paste Ease"), QStringLiteral("Shift+V")},
            {QStringLiteral("keys.graphEditor"), keys, tr("Graph Editor"), QStringLiteral("Shift+F3")},
            {QStringLiteral("camera.next"), cameraCat, tr("Next Camera"), QStringLiteral("N")},
            {QStringLiteral("camera.previous"), cameraCat, tr("Previous Camera"), QStringLiteral("Shift+N")},
            {QStringLiteral("camera.freeView"), cameraCat, tr("Free View"), QString()},
            {QStringLiteral("camera.newFree"), cameraCat, tr("New Free Rig"), QString()},
            {QStringLiteral("camera.newOrbit"), cameraCat, tr("New Orbit Rig"), QString()},
            {QStringLiteral("camera.newAdvanced"), cameraCat, tr("New Advanced Rig"), QString()},
            {QStringLiteral("camera.aimAtSelection"), cameraCat, tr("Aim Rig at Selection"), QString()},
            {QStringLiteral("camera.rigPanel"), cameraCat, tr("Show Rig in Inspector"), QString()},
            {QStringLiteral("camera.focusPanel"), cameraCat, tr("Focus Panel"), QStringLiteral("Shift+F")},
            {QStringLiteral("camera.clickToFocus"), cameraCat, tr("Click to Focus"), QStringLiteral("Ctrl+Shift+F")},
            {QStringLiteral("camera.focusSelection"), cameraCat, tr("Focus on Selection"), QString()},
            {QStringLiteral("camera.focusPlane"), cameraCat, tr("Focus Plane"), QString()},
            {QStringLiteral("camera.focusPeaking"), cameraCat, tr("Focus Peaking"), QStringLiteral("Shift+P")},
            {QStringLiteral("camera.addBookmark"), cameraCat, tr("Add Bookmark"), QStringLiteral("Ctrl+B")},
            {QStringLiteral("camera.bookmark1"), cameraCat, tr("Go to Bookmark 1"), QStringLiteral("1")},
            {QStringLiteral("camera.bookmark2"), cameraCat, tr("Go to Bookmark 2"), QStringLiteral("2")},
            {QStringLiteral("camera.bookmark3"), cameraCat, tr("Go to Bookmark 3"), QStringLiteral("3")},
            {QStringLiteral("camera.bookmark4"), cameraCat, tr("Go to Bookmark 4"), QStringLiteral("4")},
            {QStringLiteral("camera.bookmark5"), cameraCat, tr("Go to Bookmark 5"), QStringLiteral("5")},
            {QStringLiteral("camera.bookmark6"), cameraCat, tr("Go to Bookmark 6"), QStringLiteral("6")},
            {QStringLiteral("camera.bookmark7"), cameraCat, tr("Go to Bookmark 7"), QStringLiteral("7")},
            {QStringLiteral("camera.bookmark8"), cameraCat, tr("Go to Bookmark 8"), QStringLiteral("8")},
            {QStringLiteral("camera.bookmark9"), cameraCat, tr("Go to Bookmark 9"), QStringLiteral("9")},
            {QStringLiteral("sync.live"), sync, tr("Live Sync with After Effects"), QString()},
            {QStringLiteral("help.feedback"), help, tr("Send Feedback"), QString()},
            {QStringLiteral("help.logFolder"), help, tr("Open Log Folder"), QString()},
            {QStringLiteral("help.about"), help, tr("About RAF 3D"), QString()},
        };
    }();
    return defs;
}

ShortcutRegistry::ShortcutRegistry(const QString &filePath, QObject *parent)
    : QObject(parent)
    , m_filePath(filePath)
{
    for (const Definition &d : definitions())
        m_current.insert(d.id, normalize(d.defaultSequence));
    if (m_filePath.isEmpty())
        return;
    m_store = std::make_unique<QSettings>(m_filePath, QSettings::IniFormat);
    m_store->beginGroup(QStringLiteral("shortcuts"));
    // Saved choices that no longer make sense (unknown action, keys that do
    // not parse, keys another action already took) are ignored.
    for (const QString &id : m_store->childKeys()) {
        if (!find(id))
            continue;
        const QString raw = m_store->value(id).toString();
        const QString seq = normalize(raw);
        if (!raw.isEmpty() && seq.isEmpty())
            continue;
        m_current.insert(id, seq);
    }
    m_store->endGroup();
    for (const Definition &d : definitions()) {
        const QString seq = m_current.value(d.id);
        if (!seq.isEmpty() && !actionUsing(seq, d.id).isEmpty() &&
            normalize(d.defaultSequence) != seq) // a custom choice that clashes: back to none
            m_current.insert(d.id, QString());
    }
}

ShortcutRegistry::~ShortcutRegistry() = default;

const ShortcutRegistry::Definition *ShortcutRegistry::find(const QString &id) const
{
    for (const Definition &d : definitions())
        if (d.id == id)
            return &d;
    return nullptr;
}

QString ShortcutRegistry::normalize(const QString &sequence)
{
    const QString s = sequence.trimmed();
    if (s.isEmpty())
        return {};
    const QKeySequence k = QKeySequence::fromString(s, QKeySequence::PortableText);
    if (k.count() != 1 || k[0].key() == Qt::Key_unknown || k[0].key() == 0)
        return {};
    return k.toString(QKeySequence::PortableText);
}

QVariantMap ShortcutRegistry::keys() const
{
    QVariantMap m;
    for (auto it = m_current.cbegin(); it != m_current.cend(); ++it)
        m.insert(it.key(), it.value());
    return m;
}

QVariantList ShortcutRegistry::actions() const
{
    QVariantList list;
    for (const Definition &d : definitions()) {
        const QString seq = m_current.value(d.id);
        const QString def = normalize(d.defaultSequence);
        const QString other = seq.isEmpty() ? QString() : actionUsing(seq, d.id);
        list << QVariantMap{{QStringLiteral("id"), d.id},
                            {QStringLiteral("category"), d.category},
                            {QStringLiteral("label"), d.label},
                            {QStringLiteral("sequence"), seq},
                            {QStringLiteral("text"), displayText(seq)},
                            {QStringLiteral("defaultSequence"), def},
                            {QStringLiteral("defaultText"), displayText(def)},
                            {QStringLiteral("isDefault"), seq == def},
                            {QStringLiteral("conflict"), other.isEmpty() ? QString() : label(other)}};
    }
    return list;
}

int ShortcutRegistry::customCount() const
{
    int n = 0;
    for (const Definition &d : definitions())
        n += m_current.value(d.id) != normalize(d.defaultSequence) ? 1 : 0;
    return n;
}

QString ShortcutRegistry::sequence(const QString &id) const
{
    return m_current.value(id);
}

QString ShortcutRegistry::label(const QString &id) const
{
    const Definition *d = find(id);
    return d ? d->label : QString();
}

QString ShortcutRegistry::actionUsing(const QString &sequence, const QString &exceptId) const
{
    const QString seq = normalize(sequence);
    if (seq.isEmpty())
        return {};
    for (const Definition &d : definitions())
        if (d.id != exceptId && m_current.value(d.id) == seq)
            return d.id;
    return {};
}

void ShortcutRegistry::apply(const QString &id, const QString &sequence)
{
    m_current.insert(id, sequence);
    if (!m_store)
        return;
    const Definition *d = find(id);
    m_store->beginGroup(QStringLiteral("shortcuts"));
    if (d && sequence == normalize(d->defaultSequence))
        m_store->remove(id);
    else
        m_store->setValue(id, sequence); // "" saves "no shortcut"
    m_store->endGroup();
    m_store->sync();
}

QString ShortcutRegistry::setSequence(const QString &id, const QString &sequence, bool replace)
{
    if (!find(id))
        return tr("unknown action");
    const QString seq = normalize(sequence);
    if (seq.isEmpty())
        return sequence.trimmed().isEmpty() ? tr("press the keys for the shortcut") : tr("these keys cannot be a shortcut");
    const QKeySequence k = QKeySequence::fromString(seq, QKeySequence::PortableText);
    const Qt::Key key = k[0].key();
    const Qt::KeyboardModifiers mods = k[0].keyboardModifiers();
    if (key == Qt::Key_Escape || key == Qt::Key_Tab || key == Qt::Key_Backtab)
        return tr("%1 is reserved (it cancels and moves focus)").arg(displayText(seq));
    if ((key == Qt::Key_F4 && mods == Qt::AltModifier) || (key == Qt::Key_Delete && mods == (Qt::ControlModifier | Qt::AltModifier)))
        return tr("%1 is reserved by Windows").arg(displayText(seq));
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta)
        return tr("add a key to the modifiers");
    if (m_current.value(id) == seq)
        return {};
    const QString other = actionUsing(seq, id);
    if (!other.isEmpty()) {
        if (!replace)
            return tr("%1 is used by %2").arg(displayText(seq), label(other));
        apply(other, QString());
    }
    apply(id, seq);
    emit changed();
    return {};
}

void ShortcutRegistry::clearSequence(const QString &id)
{
    if (!find(id) || m_current.value(id).isEmpty())
        return;
    apply(id, QString());
    emit changed();
}

void ShortcutRegistry::resetToDefault(const QString &id)
{
    const Definition *d = find(id);
    if (!d)
        return;
    const QString def = normalize(d->defaultSequence);
    if (m_current.value(id) == def)
        return;
    // Another action that took the default loses it.
    if (const QString other = actionUsing(def, id); !other.isEmpty())
        apply(other, QString());
    apply(id, def);
    emit changed();
}

void ShortcutRegistry::resetAll()
{
    for (const Definition &d : definitions())
        m_current.insert(d.id, normalize(d.defaultSequence));
    if (m_store) {
        m_store->remove(QStringLiteral("shortcuts"));
        m_store->sync();
    }
    emit changed();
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

int ShortcutRegistry::latinKeyForScanCode(quint32 scanCode)
{
#ifdef Q_OS_WIN
    if (scanCode == 0)
        return 0;
    // The US layout's key at that place, whatever layout is active.
    static const HKL us = LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
    const UINT vk = MapVirtualKeyExW(scanCode, MAPVK_VSC_TO_VK, us ? us : GetKeyboardLayout(0));
    return latinKeyForVirtualKey(vk);
#else
    Q_UNUSED(scanCode);
    return 0;
#endif
}

QString ShortcutRegistry::sequenceFromKey(int key, int modifiers, int nativeScanCode) const
{
    switch (key) {
    case 0:
    case Qt::Key_unknown:
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr:
        return {};
    default: break;
    }
    const Qt::KeyboardModifiers mods = Qt::KeyboardModifiers(modifiers) &
                                       (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    Qt::Key k = static_cast<Qt::Key>(key);
    // A letter of a non-Latin layout: record the Latin key at that place.
    if (key > 0x7f && key < Qt::Key_Escape)
        if (const int latin = latinKeyForScanCode(static_cast<quint32>(nativeScanCode)))
            k = static_cast<Qt::Key>(latin);
    // Shift+Tab arrives as Backtab.
    if (k == Qt::Key_Backtab)
        k = Qt::Key_Tab;
    return QKeySequence(QKeyCombination(mods, k)).toString(QKeySequence::PortableText);
}

QString ShortcutRegistry::displayText(const QString &sequence) const
{
    if (sequence.isEmpty())
        return {};
    return QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

} // namespace raf3d::ui
