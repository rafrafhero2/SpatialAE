import QtQuick
import QtQuick.Controls

// A menu item that also shows its action's keyboard shortcut on the right.
MenuItem {
    id: root

    readonly property string shortcutText: root.action && root.action.shortcutText ? root.action.shortcutText : ""
    readonly property color foreground: !root.enabled ? Theme.textDisabled
                                      : root.highlighted ? Theme.textOnAccent : Theme.textPrimary

    // Room for the check mark and the submenu arrow.
    readonly property real leadSpace: root.checkable || (root.menu?.hasChecks ?? false) ? 20 : 0
    readonly property real trailSpace: root.subMenu ? 20 : 0

    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: visible ? Theme.rowHeight : 0
    padding: 0
    leftPadding: Theme.spacingSm
    rightPadding: Theme.spacingSm
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    contentItem: Item {
        implicitWidth: root.leadSpace + label.implicitWidth + root.trailSpace
                       + (keys.text.length > 0 ? keys.implicitWidth + 32 : 0)
        implicitHeight: Math.max(label.implicitHeight, keys.implicitHeight)
        Text {
            id: label
            anchors.left: parent.left
            anchors.leftMargin: root.leadSpace
            anchors.right: keys.left
            anchors.verticalCenter: parent.verticalCenter
            text: root.text.replace(/&(?!&)/g, "")
            color: root.foreground
            font: root.font
            elide: Text.ElideRight
        }
        Text {
            id: keys
            anchors.right: parent.right
            anchors.rightMargin: root.trailSpace
            anchors.verticalCenter: parent.verticalCenter
            text: root.shortcutText
            color: root.highlighted && root.enabled ? Theme.textOnAccent : Theme.textDisabled
            font.family: root.font.family
            font.pixelSize: root.font.pixelSize - 1
        }
    }

    indicator: Icon {
        x: root.leftPadding - 2
        y: (root.height - height) / 2
        visible: root.checkable && root.checked
        size: 14
        name: "check"
        color: !root.enabled || root.highlighted ? root.foreground : Theme.accentHover
    }
    arrow: Icon {
        x: root.width - width - Theme.spacingXs
        y: (root.height - height) / 2
        visible: root.subMenu
        size: 14
        name: "chevronRight"
        color: root.foreground
    }
    background: Rectangle {
        radius: Theme.radiusSm - 1
        color: root.highlighted && root.enabled ? Theme.accentPressed : "transparent"
    }
}
