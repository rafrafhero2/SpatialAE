import QtQuick
import QtQuick.Layouts

Rectangle {
    id: root

    required property AppViewModel appModel

    implicitHeight: Theme.statusBarHeight
    color: Theme.panelHeader

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: 1
        color: Theme.divider
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.spacingMd
        anchors.rightMargin: Theme.spacingMd
        spacing: Theme.spacingLg

        Text {
            Layout.fillWidth: true
            text: root.appModel.statusMessage
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }

        Text {
            visible: root.appModel.errorCount > 0
            text: qsTr("%n problem(s)", "", root.appModel.errorCount)
            color: Theme.warning
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }

        Row {
            spacing: Theme.spacingXs

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 7
                height: 7
                radius: 3.5
                color: root.appModel.hostConnected ? Theme.success : Theme.textDisabled
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.appModel.hostConnected ? qsTr("After Effects: connected")
                                                  : qsTr("After Effects: not connected")
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }

        Text {
            text: "v" + root.appModel.version
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }
}
