#pragma once

#include "ViewModels/ShortcutRegistry.h"

#include <QtCore/QAbstractListModel>
#include <QtCore/QList>
#include <QtCore/QSet>
#include <QtCore/QVariant>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

// Edit > Keyboard Shortcuts: a working copy of the keys in use. Nothing
// changes for the app until accept(); cancel() drops the copy. Presets saved,
// renamed or deleted here are files, so those happen at once.
//
// The model is the command list: a header row per group, then its commands,
// filtered by `scope` and `search`.
class ShortcutEditor : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(ShortcutRegistry *registry READ registry WRITE setRegistry NOTIFY registryChanged)
    // While open, key presses are watched (held modifiers, capture).
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)

    // [{id, name, builtIn}]
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString presetId READ presetId NOTIFY edited)
    Q_PROPERTY(QString presetName READ presetName NOTIFY edited)
    Q_PROPERTY(bool presetBuiltIn READ presetBuiltIn NOTIFY edited)
    // Differs from the preset as saved; from the keys in use.
    Q_PROPERTY(bool modified READ modified NOTIFY edited)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY edited)

    // [{id, label}]; "all" first.
    Q_PROPERTY(QVariantList scopes READ scopes CONSTANT)
    Q_PROPERTY(QString scope READ scope WRITE setScope NOTIFY scopeChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    Q_PROPERTY(int commandCount READ commandCount NOTIFY rowsChanged)

    // The keyboard. keysRevision changes whenever keyInfo() may.
    Q_PROPERTY(int keysRevision READ keysRevision NOTIFY keysChanged)
    // Held or clicked modifiers, as Qt.KeyboardModifiers.
    Q_PROPERTY(int modifiers READ modifiers NOTIFY keysChanged)
    Q_PROPERTY(QString selectedKey READ selectedKey WRITE setSelectedKey NOTIFY selectedKeyChanged)
    // For the selected key: [{modifiers, keys, command, commandId, scope,
    // panel, inherited}], one row per modifier combination and command.
    Q_PROPERTY(QVariantList keyRows READ keyRows NOTIFY keyRowsChanged)

    // The shortcut being recorded (empty: none) and its place in the
    // command's list (-1: one more).
    Q_PROPERTY(QString capturingId READ capturingId NOTIFY captureChanged)
    Q_PROPERTY(int capturingIndex READ capturingIndex NOTIFY captureChanged)
    // Keys just pressed that another command has: {id, keys, text, command,
    // others}; empty when there is nothing to decide.
    Q_PROPERTY(QVariantMap conflict READ conflict NOTIFY messageChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsProblem READ messageIsProblem NOTIFY messageChanged)

public:
    enum Role { TypeRole = Qt::UserRole + 1, IdRole, LabelRole, KeysRole, OpenRole, CountRole, FixedRole, ChangedRole };

    explicit ShortcutEditor(QObject *parent = nullptr);
    ~ShortcutEditor() override;

    [[nodiscard]] ShortcutRegistry *registry() const { return m_registry; }
    void setRegistry(ShortcutRegistry *registry);
    [[nodiscard]] bool isOpen() const { return m_open; }

    [[nodiscard]] QVariantList presets() const;
    [[nodiscard]] QString presetId() const { return m_now.presetId; }
    [[nodiscard]] QString presetName() const;
    [[nodiscard]] bool presetBuiltIn() const;
    [[nodiscard]] bool modified() const;
    [[nodiscard]] bool canUndo() const { return !m_undo.isEmpty(); }
    [[nodiscard]] QVariantList scopes() const;
    [[nodiscard]] QString scope() const { return m_scope; }
    void setScope(const QString &scope);
    [[nodiscard]] QString search() const { return m_search; }
    void setSearch(const QString &search);
    [[nodiscard]] int commandCount() const;
    [[nodiscard]] int keysRevision() const { return m_keysRevision; }
    [[nodiscard]] int modifiers() const { return int((m_held | m_latched).toInt()); }
    [[nodiscard]] QString selectedKey() const { return m_selectedKey; }
    void setSelectedKey(const QString &key);
    [[nodiscard]] QVariantList keyRows() const;
    [[nodiscard]] QString capturingId() const { return m_capturingId; }
    [[nodiscard]] int capturingIndex() const { return m_capturingIndex; }
    [[nodiscard]] QVariantMap conflict() const { return m_conflict; }
    [[nodiscard]] QString message() const { return m_message; }
    [[nodiscard]] bool messageIsProblem() const { return m_problem; }
    [[nodiscard]] const shortcuts::ShortcutBindings &bindings() const { return m_now.bindings; }

    // Copies the keys in use; puts the copy to use (a change to one of the
    // user's presets is saved in it) and returns why it could not be saved;
    // drops the copy.
    Q_INVOKABLE void begin();
    Q_INVOKABLE QString accept();
    Q_INVOKABLE void cancel();

    Q_INVOKABLE void selectPreset(const QString &id);
    // These return why not, or an empty string.
    Q_INVOKABLE QString saveAs(const QString &name);
    Q_INVOKABLE QString renamePreset(const QString &name);
    // Deleting the preset the app is using puts its built-in one to use.
    Q_INVOKABLE QString deletePreset();
    // The keys as a table (text) for the clipboard.
    Q_INVOKABLE void copyToClipboard() const;
    [[nodiscard]] QString asText() const;

    // Records a shortcut: the next key press goes to give(). Escape stops.
    Q_INVOKABLE void capture(const QString &commandId, int index);
    Q_INVOKABLE void stopCapture();
    // Gives a command keys at `index` (-1: one more). When another command
    // of its scope has them nothing changes and `conflict` says which.
    bool give(const QString &commandId, int index, const QString &keys);
    // The answer to a conflict: take the keys from the other, or leave it.
    Q_INVOKABLE void resolveConflict(bool reassign);
    Q_INVOKABLE void removeKeys(const QString &commandId, const QString &keys);
    Q_INVOKABLE void undo();

    // What a key of the drawn keyboard does with the current modifiers:
    // {label, app, panel, tip}. A number-pad key without a command of its
    // own does what the main key does, and shows that.
    Q_INVOKABLE QVariantMap keyInfo(const QString &key) const;
    // Clicking Ctrl, Shift or Alt on the drawn keyboard keeps it down.
    Q_INVOKABLE void toggleModifier(int modifier);
    Q_INVOKABLE void toggleGroup(const QString &group);

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void registryChanged();
    void openChanged();
    void presetsChanged();
    void edited();
    void scopeChanged();
    void searchChanged();
    void rowsChanged();
    void keysChanged();
    void selectedKeyChanged();
    void keyRowsChanged();
    void captureChanged();
    void messageChanged();

private:
    struct State
    {
        QString presetId;
        shortcuts::ShortcutBindings bindings;
    };
    struct Row
    {
        const shortcuts::Command *command = nullptr; // nullptr: a group's header
        QString group;
        int count = 0;
    };

    [[nodiscard]] const shortcuts::Preset *preset() const;
    void setOpen(bool open);
    void push();
    void afterEdit();
    void rebuildRows();
    void bumpKeys();
    void say(const QString &message, bool problem, const QVariantMap &conflict = {});
    void place(const QString &commandId, int index, const QString &keys);
    void setHeld(Qt::KeyboardModifiers modifiers);
    [[nodiscard]] QVariantList keysOf(const QString &commandId) const;

    ShortcutRegistry *m_registry = nullptr;
    bool m_open = false;
    State m_now;
    QList<State> m_undo;
    QString m_scope = QStringLiteral("all");
    QString m_search;
    QList<Row> m_rows;
    QSet<QString> m_closedGroups;
    int m_keysRevision = 0;
    Qt::KeyboardModifiers m_held;
    Qt::KeyboardModifiers m_latched;
    QString m_selectedKey;
    QString m_capturingId;
    int m_capturingIndex = -1;
    QVariantMap m_conflict;
    QString m_message;
    bool m_problem = false;
};

} // namespace spatialae::ui
