import QtQuick
import QtQuick.Controls

CheckBox {
    id: root

    property color textColor: Theme.textPrimary

    implicitHeight: 22
    padding: 0
    spacing: Theme.spacingSm
    hoverEnabled: true
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    indicator: Rectangle {
        readonly property bool on: root.checkState !== Qt.Unchecked
        implicitWidth: 15
        implicitHeight: 15
        x: root.leftPadding
        y: (root.height - height) / 2
        radius: 3
        opacity: root.enabled ? 1 : 0.45
        color: on ? (root.down ? Theme.accentPressed : root.hovered ? Theme.accentHover : Theme.accent)
                  : Theme.surfaceSunken
        border.width: 1
        border.color: root.visualFocus ? Theme.textOnAccent : on ? "transparent"
                    : root.hovered ? Theme.textDisabled : Theme.surfacePressed

        Behavior on color { ColorAnimation { duration: Theme.durationFast } }

        Icon {
            visible: root.checkState === Qt.Checked
            anchors.centerIn: parent
            size: 12
            strokeWidth: 2
            name: "check"
            color: Theme.textOnAccent
        }
        Rectangle { // some of several layers
            visible: root.checkState === Qt.PartiallyChecked
            anchors.centerIn: parent
            width: 7
            height: 2
            radius: 1
            color: Theme.textOnAccent
        }
    }

    contentItem: Text {
        leftPadding: root.indicator.width + root.spacing
        text: root.text
        color: root.enabled ? root.textColor : Theme.textDisabled
        font: root.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
