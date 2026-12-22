import QtQuick
import QtQuick.Controls

Slider {
    id: root

    implicitWidth: 120
    implicitHeight: 18
    padding: 0
    hoverEnabled: true

    background: Rectangle {
        x: root.leftPadding
        y: (root.height - height) / 2
        width: root.availableWidth
        height: 3
        radius: 1.5
        color: Theme.surfaceHover
        Rectangle {
            width: root.visualPosition * parent.width
            height: parent.height
            radius: parent.radius
            color: root.enabled ? Theme.accent : Theme.surfacePressed
        }
    }
    handle: Rectangle {
        x: root.leftPadding + root.visualPosition * (root.availableWidth - width)
        y: (root.height - height) / 2
        implicitWidth: 11
        implicitHeight: 11
        radius: 5.5
        color: !root.enabled ? Theme.textDisabled : root.pressed || root.hovered ? Theme.textOnAccent : Theme.textPrimary
        border.width: root.visualFocus ? 2 : 0
        border.color: Theme.accent
    }
}
