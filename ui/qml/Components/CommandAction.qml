import QtQuick
import QtQuick.Controls

// An Action with a command id (ui/Shortcuts/ShortcutCommands.cpp). Its keys
// come from the ShortcutRegistry through CommandKeys, so `shortcut` is not
// set here; menus show shortcutText.
Action {
    id: root

    required property string command
    readonly property string shortcutText: Keymap.text(root.command)

    Component.onCompleted: Keymap.addAction(root.command, root)
}
