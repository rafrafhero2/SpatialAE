import QtQuick
import QtQuick.Controls

// Scrolls a StyledTextArea, in a field's frame unless `framed` is off.
ScrollView {
    id: root

    property bool framed: true
    property bool active: false

    clip: true
    background: FieldBackground {
        visible: root.framed
        active: root.active
    }
    ScrollBar.vertical: StyledScrollBar {
        parent: root
        x: root.width - width - 1
        y: 1
        height: root.height - 2
        active: root.hovered || pressed
    }
    ScrollBar.horizontal: StyledScrollBar { policy: ScrollBar.AlwaysOff }
}
