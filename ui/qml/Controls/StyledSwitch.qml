import QtQuick
import QtQuick.Controls

Switch {
    id: root

    padding: 0
    hoverEnabled: true
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    indicator: Rectangle {
        implicitWidth: 32
        implicitHeight: 18
        x: root.leftPadding
        y: (root.height - height) / 2
        radius: height / 2
        opacity: root.enabled ? 1 : 0.45
        color: root.checked ? (root.hovered ? Theme.accentHover : Theme.accent) : Theme.surfaceSunken
        border.width: 1
        border.color: root.visualFocus ? Theme.textOnAccent : root.checked ? "transparent" : Theme.surfacePressed
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }

        Rectangle {
            x: root.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: 12
            height: 12
            radius: 6
            color: root.checked ? Theme.textOnAccent : Theme.textSecondary
            Behavior on x { NumberAnimation { duration: Theme.durationFast; easing.type: Easing.OutCubic } }
        }
    }

    contentItem: Text {
        leftPadding: root.text.length > 0 ? root.indicator.width + Theme.spacingSm : root.indicator.width
        text: root.text
        color: root.enabled ? Theme.textPrimary : Theme.textDisabled
        font: root.font
        verticalAlignment: Text.AlignVCenter
    }
}
