import QtQuick
import QtQuick.Controls

// A menu item that also shows its action's keyboard shortcut on the right
// (the Fusion style shows only the text). Used as Menu.delegate.
MenuItem {
    id: root

    readonly property string shortcutText: root.action && root.action.shortcutText ? root.action.shortcutText : ""

    // Room for the check mark and the submenu arrow, as Fusion's own item.
    readonly property real leadSpace: root.checkable && root.indicator ? root.indicator.width + root.spacing : 0
    readonly property real trailSpace: root.subMenu && root.arrow ? root.arrow.width + root.spacing : 0

    contentItem: Item {
        implicitWidth: root.leadSpace + label.implicitWidth + root.trailSpace
                       + (keys.text.length > 0 ? keys.implicitWidth + 32 : 0)
        implicitHeight: Math.max(label.implicitHeight, keys.implicitHeight)
        Text {
            id: label
            anchors.left: parent.left
            anchors.leftMargin: root.leadSpace
            anchors.verticalCenter: parent.verticalCenter
            text: root.text.replace(/&(?!&)/g, "")
            color: root.enabled ? Theme.textPrimary : Theme.textDisabled
            font: root.font
        }
        Text {
            id: keys
            anchors.right: parent.right
            anchors.rightMargin: root.trailSpace
            anchors.verticalCenter: parent.verticalCenter
            text: root.shortcutText
            color: Theme.textDisabled
            font.family: root.font.family
            font.pixelSize: root.font.pixelSize - 1
        }
    }
}
