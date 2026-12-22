import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The After Effects connection at a glance (a pill in the toolbar). Click it
// for the details: plug-in, CEP panel, live sync, project, and a test.
AbstractButton {
    id: root

    required property AppViewModel appModel
    required property SceneViewModel sceneModel

    readonly property bool nativeLink: appModel.hostState === "connected"
    readonly property bool panelOnly: !nativeLink && appModel.cepState === "connected"
    readonly property string level: nativeLink ? (sceneModel.staleReason.length > 0 ? "warning" : "good")
                                   : panelOnly ? "warning"
                                   : appModel.hostState === "connecting" ? "busy" : "off"
    readonly property string label: nativeLink ? appModel.hostName
                                   : panelOnly ? qsTr("Panel only")
                                   : appModel.hostState === "connecting" ? qsTr("Connecting\u2026")
                                   : appModel.hostState === "off" ? qsTr("Offline") : qsTr("Not connected")

    implicitHeight: Theme.controlHeight
    implicitWidth: pill.implicitWidth + Theme.spacingMd * 2
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    Accessible.name: qsTr("After Effects connection: %1").arg(label)
    checked: details.visible

    ToolTip.visible: hovered && !details.visible
    ToolTip.delay: 600
    ToolTip.text: appModel.hostStatusText

    background: Rectangle {
        radius: height / 2
        color: root.pressed || root.checked ? Theme.surfacePressed
             : root.hovered ? Theme.surfaceHover : Theme.surfaceRaised
        border.width: 1
        border.color: Theme.border
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
    }

    contentItem: Item {
        implicitWidth: pill.implicitWidth
        implicitHeight: pill.implicitHeight
        Row {
            id: pill
            anchors.centerIn: parent
            spacing: Theme.spacingSm
            StatusDot {
                anchors.verticalCenter: parent.verticalCenter
                level: root.level
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.label
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "chevronDown"
                size: 12
                color: Theme.textSecondary
            }
        }
    }

    onClicked: details.visible ? details.close() : details.open()

    component DetailRow: RowLayout {
        id: detailRow
        property string title
        property string level
        property string stateText
        property string detail
        Layout.fillWidth: true
        spacing: Theme.spacingSm

        StatusDot {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 5
            level: detailRow.level
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: detailRow.title
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    font.weight: Font.DemiBold
                }
                Text {
                    text: detailRow.stateText
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }
            Text {
                Layout.fillWidth: true
                visible: text.length > 0
                text: detailRow.detail
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    Popup {
        id: details
        y: root.height + Theme.spacingXs
        x: root.width - width
        width: 340
        padding: Theme.spacingLg
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durationFast }
            NumberAnimation { property: "y"; from: root.height; to: root.height + Theme.spacingXs; duration: Theme.durationNormal; easing.type: Easing.OutCubic }
        }
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.durationFast }
        }

        background: Rectangle {
            radius: Theme.radiusLg
            color: Theme.surfaceRaised
            border.width: 1
            border.color: Theme.border
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMd

            DetailRow {
                title: qsTr("SpatialAe plug-in")
                level: root.nativeLink ? "good" : root.appModel.hostState === "connecting" ? "busy" : "off"
                stateText: root.nativeLink ? root.appModel.hostName
                     : root.appModel.hostState === "connecting" ? qsTr("Connecting") : qsTr("Not connected")
                detail: root.appModel.hostDetail
            }
            DetailRow {
                visible: root.appModel.cepState !== "off"
                title: qsTr("CEP panel (optional)")
                level: root.appModel.cepState === "connected" ? "good" : "off"
                stateText: root.appModel.cepState === "connected" ? qsTr("Connected") : qsTr("Waiting")
                detail: root.appModel.cepDetail
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.divider }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingSm
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Text {
                        text: qsTr("Live sync")
                        color: Theme.textPrimary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMd
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true
                        text: root.sceneModel.syncStatus.length > 0 ? root.sceneModel.syncStatus
                            : qsTr("Follows changes made in After Effects once a comp is read.")
                        color: root.sceneModel.staleReason.length > 0 ? Theme.warning : Theme.textSecondary
                        wrapMode: Text.Wrap
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                    }
                }
                StyledSwitch {
                    Layout.alignment: Qt.AlignTop
                    checked: root.sceneModel.liveSync
                    onToggled: root.sceneModel.liveSync = checked
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: Theme.divider
                visible: root.sceneModel.projectName.length > 0
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.sceneModel.projectName.length > 0
                spacing: 1
                Text {
                    text: qsTr("Project")
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    text: root.sceneModel.projectPath.length > 0 ? root.sceneModel.projectPath
                        : qsTr("%1 (not saved yet)").arg(root.sceneModel.projectName)
                    color: Theme.textSecondary
                    wrapMode: Text.WrapAnywhere
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.spacingXs
                Item { Layout.fillWidth: true }
                ToolbarButton {
                    text: root.appModel.hostTestRunning ? qsTr("Testing\u2026") : qsTr("Test Connection")
                    iconName: "plug"
                    checked: true
                    enabled: root.nativeLink && !root.appModel.hostTestRunning
                    toolTipText: qsTr("Send test messages to the plug-in and report the round trip in the status bar")
                    onClicked: root.appModel.testHostConnection()
                }
            }
        }
    }
}
