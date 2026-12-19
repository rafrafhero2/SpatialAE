import QtQuick

// Centered message shown when a panel has nothing to display yet.
Item {
    id: root

    property string title
    property string message

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - Theme.spacingXl * 2, 320)
        spacing: Theme.spacingXs

        Text {
            width: parent.width
            text: root.title
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeLg
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }

        Text {
            width: parent.width
            visible: text.length > 0
            text: root.message
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
    }
}
