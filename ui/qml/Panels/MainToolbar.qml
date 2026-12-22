import QtQuick
import QtQuick.Layouts

// Main editor toolbar: where you are (project > comp), the read / edit /
// commit actions, and the After Effects connection.
Rectangle {
    id: root

    required property AppViewModel appModel
    required property SceneViewModel sceneModel

    implicitHeight: Theme.toolbarHeight
    color: Theme.toolbarBackground

    component Separator: Rectangle {
        Layout.preferredWidth: 1
        Layout.preferredHeight: 20
        Layout.leftMargin: Theme.spacingXs
        Layout.rightMargin: Theme.spacingXs
        color: Theme.divider
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.spacingMd
        anchors.rightMargin: Theme.spacingSm
        spacing: Theme.spacingXs

        // Product mark.
        Row {
            Layout.rightMargin: Theme.spacingSm
            spacing: Theme.spacingSm
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 22
                height: 22
                radius: Theme.radiusSm
                gradient: Gradient {
                    GradientStop { position: 0; color: Theme.accentHover }
                    GradientStop { position: 1; color: Theme.accentPressed }
                }
                Icon {
                    anchors.centerIn: parent
                    name: "model"
                    size: 14
                    strokeWidth: 1.6
                    color: Theme.textOnAccent
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.appModel.applicationName
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeLg
                font.weight: Font.DemiBold
            }
        }

        Separator {}

        // Where the scene comes from: project > comp, and the comp's format.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingXs
            spacing: Theme.spacingSm

            Icon {
                visible: root.sceneModel.hasScene && root.sceneModel.projectName.length > 0
                name: "project"
                size: 14
            }
            Text {
                visible: root.sceneModel.hasScene && root.sceneModel.projectName.length > 0
                Layout.maximumWidth: 220
                text: root.sceneModel.projectName
                elide: Text.ElideMiddle
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
            Icon {
                visible: root.sceneModel.hasScene && root.sceneModel.projectName.length > 0
                name: "chevronRight"
                size: 12
                color: Theme.textDisabled
            }
            Icon {
                visible: root.sceneModel.hasScene
                name: "comp"
                size: 14
                color: Theme.textPrimary
            }
            Text {
                visible: root.sceneModel.hasScene
                Layout.maximumWidth: 260
                text: root.sceneModel.compName
                elide: Text.ElideRight
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
                font.weight: Font.DemiBold
            }
            Text {
                visible: root.sceneModel.hasScene
                Layout.fillWidth: true
                Layout.leftMargin: Theme.spacingXs
                text: root.sceneModel.compSummary
                elide: Text.ElideRight
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            Text {
                visible: !root.sceneModel.hasScene
                Layout.fillWidth: true
                text: root.sceneModel.reading ? qsTr("Reading the composition\u2026")
                    : root.appModel.hostConnected ? qsTr("No composition read yet")
                    : qsTr("Not connected to After Effects")
                elide: Text.ElideRight
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
        }

        ToolbarButton {
            iconName: "refresh"
            text: root.sceneModel.reading ? qsTr("Reading\u2026")
                : root.sceneModel.hasScene ? qsTr("Refresh") : qsTr("Read Comp")
            enabled: root.sceneModel.canRead
            toolTipText: root.sceneModel.canRead
                         ? (root.sceneModel.editCount > 0
                            ? qsTr("Read this composition again%1; pending edits stay unless After Effects changed what they touch").arg(Keymap.hint("file.read"))
                            : qsTr("Read the active composition from After Effects%1. Reading changes nothing in AE.").arg(Keymap.hint("file.read")))
                         : qsTr("Connect After Effects first")
            onClicked: root.sceneModel.refreshAll()
        }

        Separator { visible: root.sceneModel.hasScene }

        ToolbarButton {
            visible: root.sceneModel.hasScene
            iconName: "undo"
            enabled: root.sceneModel.canUndoEdit
            toolTipText: qsTr("Undo the last edit in RAF 3D%1. After Effects is not affected.").arg(Keymap.hint("edit.undo"))
            onClicked: root.sceneModel.undoEdit()
        }
        ToolbarButton {
            visible: root.sceneModel.hasScene
            iconName: "redo"
            enabled: root.sceneModel.canRedoEdit
            toolTipText: qsTr("Redo the last undone edit in RAF 3D%1. After Effects is not affected.").arg(Keymap.hint("edit.redo"))
            onClicked: root.sceneModel.redoEdit()
        }
        ToolbarButton {
            visible: root.sceneModel.hasScene
            iconName: "discard"
            enabled: root.sceneModel.editCount > 0 && !root.sceneModel.committing
            toolTipText: qsTr("Discard every pending edit. After Effects is not affected.")
            onClicked: root.sceneModel.discardEdits()
        }
        ToolbarButton {
            visible: root.sceneModel.hasScene
            Layout.leftMargin: Theme.spacingXs
            primary: true
            iconName: "commit"
            text: root.sceneModel.committing ? qsTr("Committing\u2026")
                : root.sceneModel.commitCount > 0 ? qsTr("Commit %1").arg(root.sceneModel.commitCount)
                : qsTr("Commit")
            enabled: root.sceneModel.canCommit
            toolTipText: root.sceneModel.commitCount > 0
                         ? qsTr("Write these changes to After Effects as one undo step%1, then read the comp back to verify:\n").arg(Keymap.hint("edit.commit"))
                           + root.sceneModel.editSummary.join("\n")
                         : qsTr("No pending edits. Edit values in the Inspector: they are previewed here and written to After Effects only on Commit.")
            onClicked: root.sceneModel.commitEdits()
        }

        Separator {}

        ConnectionIndicator {
            appModel: root.appModel
            sceneModel: root.sceneModel
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Theme.divider
    }
}
