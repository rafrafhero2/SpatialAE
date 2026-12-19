import QtQuick
import QtQuick.Controls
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

        // After Effects connection. Click to send test messages.
        Item {
            implicitWidth: hostRow.implicitWidth
            implicitHeight: hostRow.implicitHeight

            Row {
                id: hostRow
                spacing: Theme.spacingXs

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 7
                    height: 7
                    radius: 3.5
                    color: root.appModel.hostState === "connected" ? Theme.success
                         : root.appModel.hostState === "connecting" ? Theme.warning
                         : Theme.textDisabled
                    Behavior on color { ColorAnimation { duration: 150 } }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.appModel.hostTestRunning ? qsTr("Testing...") : root.appModel.hostStatusText
                    color: hostMouse.containsMouse && root.appModel.hostConnected ? Theme.textPrimary
                                                                                   : Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            MouseArea {
                id: hostMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: root.appModel.hostConnected ? Qt.PointingHandCursor : Qt.ArrowCursor
                onClicked: root.appModel.testHostConnection()

                ToolTip.visible: containsMouse
                ToolTip.delay: 500
                ToolTip.text: root.appModel.hostDetail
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
