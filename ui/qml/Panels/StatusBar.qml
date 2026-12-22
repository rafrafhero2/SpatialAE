import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Messages on the left; problems, edits and live sync on the right.
Rectangle {
    id: root

    required property AppViewModel appModel
    property SceneViewModel sceneModel
    signal feedbackRequested()

    implicitHeight: Theme.statusBarHeight
    color: Theme.toolbarBackground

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

        Row {
            visible: root.appModel.errorCount > 0
            spacing: Theme.spacingXs
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "warning"
                size: 12
                color: Theme.warning
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("%n problem(s)", "", root.appModel.errorCount)
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }

        Text {
            visible: !!root.sceneModel && root.sceneModel.editCount > 0
            text: root.sceneModel ? qsTr("%n pending edit(s)", "", root.sceneModel.editCount) : ""
            color: Theme.accent
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }

        // Live sync with After Effects. Click to turn it on or off.
        Item {
            visible: !!root.sceneModel && root.sceneModel.syncStatus.length > 0
            implicitWidth: syncRow.implicitWidth
            implicitHeight: syncRow.implicitHeight
            readonly property bool stale: !!root.sceneModel && root.sceneModel.staleReason.length > 0
            readonly property bool offline: !root.appModel.hostConnected

            Row {
                id: syncRow
                spacing: Theme.spacingXs + 2
                StatusDot {
                    anchors.verticalCenter: parent.verticalCenter
                    diameter: 7
                    level: parent.parent.stale ? "warning"
                         : parent.parent.offline ? "off"
                         : root.sceneModel && root.sceneModel.liveSync ? "good" : "off"
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: parent.parent.stale ? qsTr("Sync stopped")
                        : parent.parent.offline ? qsTr("Not syncing")
                        : root.sceneModel && root.sceneModel.liveSync ? qsTr("Live sync") : qsTr("Sync paused")
                    color: syncMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }
            MouseArea {
                id: syncMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.sceneModel.liveSync = !root.sceneModel.liveSync
                ToolTip.visible: containsMouse
                ToolTip.delay: 500
                ToolTip.text: (root.sceneModel ? root.sceneModel.syncStatus : "") + qsTr("\nClick to turn live sync on or off.")
            }
        }

        Text {
            text: root.appModel.diagnosticsEnabled ? "v%1 \u00b7 %2".arg(root.appModel.version).arg(root.appModel.buildConfiguration)
                                                   : "v" + root.appModel.version
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }

        ToolbarButton {
            Layout.preferredWidth: 22
            Layout.preferredHeight: 20
            iconName: "feedback"
            toolTipText: qsTr("Send Feedback")
            onClicked: root.feedbackRequested()
        }
    }
}
