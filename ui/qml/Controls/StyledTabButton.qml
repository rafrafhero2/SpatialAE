import QtQuick
import QtQuick.Controls

// A tab with an accent line under the current one.
TabButton {
    id: root

    width: implicitWidth
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: 32
    padding: 0
    leftPadding: Theme.spacingMd
    rightPadding: Theme.spacingMd
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    contentItem: Text {
        text: root.text
        color: root.checked || root.hovered ? Theme.textPrimary : Theme.textSecondary
        font: root.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Item {
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 2
            color: root.checked ? Theme.accent : root.visualFocus ? Theme.textDisabled : "transparent"
        }
    }
}
