pragma Singleton

import QtQuick

// The window's one link between commands, their keys and the panel that has
// the keyboard. Commands register here (CommandAction); CommandKeys listens
// for the keys of the ShortcutRegistry and triggers them.
QtObject {
    id: root

    property ShortcutRegistry registry: null
    // The PanelFrame clicked last: its own shortcuts work, and win.
    property Item activePanel: null
    // {command id: Action}
    property var actions: ({})
    // What is being dragged and can be put back: Escape calls its
    // cancelDrag().
    property Item dragOwner: null
    function setDragging(item, on) {
        if (on)
            root.dragOwner = item
        else if (root.dragOwner === item)
            root.dragOwner = null
    }

    function addAction(id, action) {
        if (root.actions[id])
            console.warn("Shortcuts: two actions for the command", id)
        root.actions[id] = action
    }
    // A command's keys, for menus and tooltips: "Ctrl+R" and " (Ctrl+R)".
    function text(id) {
        return root.registry && root.registry.revision >= 0 ? root.registry.text(id) : ""
    }
    function hint(id) {
        return root.registry && root.registry.revision >= 0 ? root.registry.hint(id) : ""
    }
}
