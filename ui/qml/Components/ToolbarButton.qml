import QtQuick
import QtQuick.Controls

// Compact text button used in the main toolbar.
AbstractButton {
    id: root

    property string toolTipText

    implicitHeight: 28
    implicitWidth: Math.max(28, label.implicitWidth + Theme.spacingMd * 2)
    hoverEnabled: true
    focusPolicy: Qt.NoFocus

    ToolTip.visible: hovered && toolTipText.length > 0
    ToolTip.delay: 600
    ToolTip.text: toolTipText

    background: Rectangle {
        radius: Theme.radiusSm
        color: !root.enabled ? "transparent"
             : root.checked ? Theme.accentMuted
             : root.pressed ? Theme.surfacePressed
             : root.hovered ? Theme.surfaceHover
             : "transparent"

        Behavior on color {
            ColorAnimation { duration: Theme.durationFast }
        }
    }

    contentItem: Text {
        id: label
        text: root.text
        color: root.enabled ? Theme.textPrimary : Theme.textDisabled
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMd
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
}
