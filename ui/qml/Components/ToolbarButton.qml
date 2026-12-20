import QtQuick
import QtQuick.Controls

// Toolbar button: an icon, a label, or both. `primary` makes it the
// window's main action (filled with the accent color).
AbstractButton {
    id: root

    property string toolTipText
    property string iconName
    property bool primary: false
    // Icon only: square, label used as the tooltip when none is given.
    readonly property bool iconOnly: iconName.length > 0 && text.length === 0

    implicitHeight: Theme.controlHeight
    implicitWidth: iconOnly ? implicitHeight
                            : content.implicitWidth + (root.primary ? Theme.spacingMd : Theme.spacingSm + 2) * 2
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    // Icon-only buttons are named by their tooltip for screen readers.
    Accessible.name: text.length > 0 ? text : toolTipText

    ToolTip.visible: hovered && toolTipText.length > 0
    ToolTip.delay: 600
    ToolTip.text: toolTipText

    readonly property color foreground: !root.enabled ? Theme.textDisabled
                                       : root.primary ? Theme.textOnAccent
                                       : root.checked ? Theme.textPrimary
                                       : root.hovered ? Theme.textPrimary : Theme.textSecondary

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.primary ? (!root.enabled ? Theme.surfaceRaised
                               : root.pressed ? Theme.accentPressed
                               : root.hovered ? Theme.accentHover : Theme.accent)
             : !root.enabled ? "transparent"
             : root.pressed ? Theme.surfacePressed
             : root.checked ? Theme.surfaceRaised
             : root.hovered ? Theme.surfaceHover
             : "transparent"
        border.width: root.checked && !root.primary ? 1 : 0
        border.color: Theme.border

        Behavior on color {
            ColorAnimation { duration: Theme.durationFast }
        }
    }

    contentItem: Item {
        implicitWidth: content.implicitWidth
        implicitHeight: content.implicitHeight

        Row {
            id: content
            anchors.centerIn: parent
            spacing: Theme.spacingXs + 2

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.iconName.length > 0
                name: root.iconName
                color: root.foreground
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.text.length > 0
                text: root.text
                color: root.foreground
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
                font.weight: root.primary ? Font.DemiBold : Font.Normal
            }
        }
    }
}
