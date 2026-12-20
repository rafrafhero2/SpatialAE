#pragma once

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QSettings;

namespace raf3d::ui {

// Every RAF 3D keyboard shortcut: its action id, menu category, label and
// default, and the user's choice (Edit > Preferences > Shortcuts).
//
// Main.qml binds each menu Action's shortcut to `keys[id]`, so a change
// applies at once. Sequences are Qt portable text ("Ctrl+R", "F2"); an empty
// sequence means the action has no shortcut. Only changes from the default
// are saved (INI group "shortcuts"); with an empty path nothing is saved.
//
// All shortcuts are window-wide; a text field that has focus keeps the keys
// it types (Qt gives it the key first), so single-letter keys such as F or V
// work everywhere except while typing. Escape is fixed: it cancels a drag or
// a rename, and in the viewport clears the selection.
class ShortcutRegistry final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("ShortcutRegistry is provided by the application.")

    // id -> sequence (portable text), for Action.shortcut bindings.
    Q_PROPERTY(QVariantMap keys READ keys NOTIFY changed)
    // [{id, category, label, sequence, text, defaultSequence, defaultText,
    //   isDefault, conflict}] in menu order; text is the sequence as Windows
    //   shows it, conflict names another action with the same keys.
    Q_PROPERTY(QVariantList actions READ actions NOTIFY changed)
    Q_PROPERTY(int customCount READ customCount NOTIFY changed)

public:
    struct Definition
    {
        QString id;
        QString category;
        QString label;
        QString defaultSequence;
    };

    explicit ShortcutRegistry(const QString &filePath, QObject *parent = nullptr);
    ~ShortcutRegistry() override;

    // The actions, in menu order.
    static const QList<Definition> &definitions();

    [[nodiscard]] QVariantMap keys() const;
    [[nodiscard]] QVariantList actions() const;
    [[nodiscard]] int customCount() const;

    // The sequence of an action (empty: none or unknown id).
    Q_INVOKABLE QString sequence(const QString &id) const;
    // Sets an action's keys. Returns why not (unknown action, invalid or
    // reserved keys, or "used by <label>" when another action has them and
    // `replace` is false); with `replace` the other action loses them.
    Q_INVOKABLE QString setSequence(const QString &id, const QString &sequence, bool replace = false);
    Q_INVOKABLE void clearSequence(const QString &id);
    Q_INVOKABLE void resetToDefault(const QString &id);
    Q_INVOKABLE void resetAll();
    // The action that uses these keys, other than `exceptId` (empty: none).
    Q_INVOKABLE QString actionUsing(const QString &sequence, const QString &exceptId = {}) const;
    // A key press as a sequence (portable text) for the key-capture field;
    // empty while only modifiers are down. With a keyboard layout whose
    // letters are not Latin (Hebrew, Russian...), `nativeScanCode` gives the
    // key's place, so the shortcut is recorded as the Latin key there (as
    // it is matched; see latinKeyForVirtualKey).
    Q_INVOKABLE QString sequenceFromKey(int key, int modifiers, int nativeScanCode = 0) const;

    // Shortcuts follow the key's place, not the layout's letter: the Qt key
    // of the US layout for a Windows virtual-key code (letters, digits and
    // the punctuation keys), or 0 when it has none.
    static int latinKeyForVirtualKey(quint32 virtualKey);
    // The same from a keyboard scan code (0 when unknown).
    static int latinKeyForScanCode(quint32 scanCode);
    // How Windows shows a sequence ("Ctrl+Shift+]").
    Q_INVOKABLE QString displayText(const QString &sequence) const;
    // The label of an action ("" when unknown).
    Q_INVOKABLE QString label(const QString &id) const;

    // Normalized portable text of a sequence; empty when it does not parse
    // to exactly one key combination.
    static QString normalize(const QString &sequence);

signals:
    void changed();

private:
    const Definition *find(const QString &id) const;
    void apply(const QString &id, const QString &sequence);

    QString m_filePath;
    std::unique_ptr<QSettings> m_store;
    QHash<QString, QString> m_current;
};

} // namespace raf3d::ui
