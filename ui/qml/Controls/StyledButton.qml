import QtQuick
import QtQuick.Controls

// A dialog or panel button. `primary` fills it with the accent color: the
// main action, one per dialog. (Toolbars use ToolbarButton.)
Button {
    id: root

    property bool primary: false

    implicitWidth: Math.max(72, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Theme.controlHeight
    leftPadding: Theme.spacingMd
    rightPadding: Theme.spacingMd
    topPadding: 0
    bottomPadding: 0
    hoverEnabled: true
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd
    font.weight: root.primary ? Font.DemiBold : Font.Normal

    contentItem: Text {
        text: root.text
        color: !root.enabled ? Theme.textDisabled : root.primary ? Theme.textOnAccent : Theme.textPrimary
        font: root.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: !root.enabled ? Theme.rowHover
             : root.primary ? (root.down ? Theme.accentPressed : root.hovered ? Theme.accentHover : Theme.accent)
             : root.down ? Theme.surfacePressed : root.hovered ? Theme.surfaceHover : Theme.surfaceRaised
        border.width: 1
        border.color: root.visualFocus ? (root.primary ? Theme.textOnAccent : Theme.accent)
                    : root.primary || !root.enabled ? "transparent" : Theme.surfaceHover

        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
    }
}
