import QtQml
import QtQuick

// Listens for every shortcut of the window: one Shortcut per command, with
// the keys the ShortcutRegistry gives it now (panel keys only while their
// panel is active), which triggers the command's action. Modal dialogs and
// open menus keep their keys, as Qt blocks window shortcuts under them.
Item {
    id: root

    required property ShortcutRegistry registry
    // While a text or number is typed, no shortcut fires.
    property bool typing: false

    // After every CommandAction of the window has registered.
    Component.onCompleted: Qt.callLater(root.build)
    function build() {
        const ids = root.registry.commandIds()
        const missing = ids.filter(id => !Keymap.actions[id])
        if (missing.length > 0)
            console.warn("Shortcuts: no action for", missing.join(", "))
        commands.model = ids.filter(id => !!Keymap.actions[id])
    }

    Instantiator {
        id: commands
        delegate: Shortcut {
            required property string modelData
            readonly property var action: Keymap.actions[modelData]
            sequences: root.registry.liveRevision >= 0 ? root.registry.liveKeys(modelData) : []
            enabled: !root.typing && !!action && action.enabled
            onActivated: action.trigger()
            onActivatedAmbiguously: console.warn("Shortcuts: keys used twice, by", modelData)
        }
    }
}
