import QtQuick
import QtQuick.Controls

MenuBar {
    padding: 2
    background: Rectangle { color: Theme.panelBackground }

    delegate: MenuBarItem {
        id: item

        implicitHeight: 24
        padding: 0
        leftPadding: Theme.spacingSm
        rightPadding: Theme.spacingSm
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMd

        contentItem: Text {
            // Alt shows nothing extra here: the letter still opens the menu.
            text: item.text.replace(/&(?!&)/g, "")
            color: item.enabled ? Theme.textPrimary : Theme.textDisabled
            font: item.font
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: Theme.radiusSm
            color: item.down ? Theme.surfacePressed : item.highlighted || item.hovered ? Theme.surfaceHover : "transparent"
        }
    }
}
