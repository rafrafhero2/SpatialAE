import QtQuick

// Centered message shown when a panel has nothing to display yet.
Item {
    id: root

    property string title
    property string message
    property string iconName
    property bool busy: false

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - Theme.spacingXl * 2, 320)
        spacing: Theme.spacingSm

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: root.iconName.length > 0
            width: 44
            height: 44
            radius: 22
            color: Theme.surfaceRaised
            Icon {
                anchors.centerIn: parent
                name: root.iconName
                size: 20
                color: Theme.textSecondary
            }
            SequentialAnimation on opacity {
                running: root.busy
                loops: Animation.Infinite
                alwaysRunToEnd: true
                NumberAnimation { to: 0.4; duration: 650; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1.0; duration: 650; easing.type: Easing.InOutSine }
            }
        }

        Text {
            width: parent.width
            text: root.title
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeLg
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }

        Text {
            width: parent.width
            visible: text.length > 0
            text: root.message
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            lineHeight: 1.15
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
    }
}
