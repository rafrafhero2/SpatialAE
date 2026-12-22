import QtQuick
import QtQuick.Controls

// Thin and flat; wider under the pointer.
ScrollBar {
    id: root

    readonly property bool wide: root.hovered || root.pressed

    padding: 2
    minimumSize: 0.06
    hoverEnabled: true

    contentItem: Rectangle {
        implicitWidth: 6
        implicitHeight: 6
        radius: 3
        color: root.pressed ? Theme.textDisabled : root.wide ? Theme.surfacePressed : Theme.surfaceHover
        opacity: root.policy === ScrollBar.AlwaysOn || root.size < 1 ? 1 : 0
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
    }
    background: null
}
