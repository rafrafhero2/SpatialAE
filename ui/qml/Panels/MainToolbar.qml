import QtQuick
import QtQuick.Layouts

// Main editor toolbar. Tool buttons are disabled until the corresponding
// editor features exist.
Rectangle {
    id: root

    required property AppViewModel appModel
    required property SceneViewModel sceneModel

    implicitHeight: Theme.toolbarHeight
    color: Theme.panelHeader

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.spacingMd
        anchors.rightMargin: Theme.spacingMd
        spacing: Theme.spacingSm

        Text {
            text: root.appModel.applicationName
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeLg
            font.weight: Font.DemiBold
        }

        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: 18
            Layout.leftMargin: Theme.spacingSm
            Layout.rightMargin: Theme.spacingSm
            color: Theme.divider
        }

        Repeater {
            model: [qsTr("Select"), qsTr("Move"), qsTr("Rotate"), qsTr("Scale")]

            delegate: ToolbarButton {
                required property string modelData
                text: modelData
                enabled: false
                toolTipText: qsTr("%1 tool — not implemented yet").arg(modelData)
            }
        }

        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: 18
            Layout.leftMargin: Theme.spacingSm
            Layout.rightMargin: Theme.spacingSm
            color: Theme.divider
        }

        ToolbarButton {
            text: root.sceneModel.reading ? qsTr("Reading…")
                : root.sceneModel.hasScene ? qsTr("Refresh Comp") : qsTr("Read Comp")
            enabled: root.sceneModel.canRead
            toolTipText: root.sceneModel.canRead
                         ? (root.sceneModel.editCount > 0
                            ? qsTr("Read this composition again; pending edits stay unless After Effects changed what they touch")
                            : qsTr("Read the active composition from After Effects (reading changes nothing in AE)"))
                         : qsTr("Connect After Effects first")
            onClicked: root.sceneModel.readActiveComp()
        }

        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: 18
            Layout.leftMargin: Theme.spacingSm
            Layout.rightMargin: Theme.spacingSm
            color: Theme.divider
            visible: root.sceneModel.hasScene
        }

        ToolbarButton {
            visible: root.sceneModel.hasScene
            text: qsTr("Undo")
            enabled: root.sceneModel.canUndoEdit
            toolTipText: qsTr("Undo the last edit in RAF 3D (Ctrl+Z); After Effects is not affected")
            onClicked: root.sceneModel.undoEdit()
        }

        ToolbarButton {
            visible: root.sceneModel.hasScene
            text: qsTr("Discard")
            enabled: root.sceneModel.editCount > 0 && !root.sceneModel.committing
            toolTipText: qsTr("Drop every pending edit; After Effects is not affected")
            onClicked: root.sceneModel.discardEdits()
        }

        ToolbarButton {
            id: commitButton
            visible: root.sceneModel.hasScene
            text: root.sceneModel.committing ? qsTr("Committing\u2026")
                : root.sceneModel.editCount > 0 ? qsTr("Commit to AE (%1)").arg(root.sceneModel.editCount)
                : qsTr("Commit to AE")
            enabled: root.sceneModel.canCommit
            checked: root.sceneModel.editCount > 0
            toolTipText: root.sceneModel.editCount > 0
                         ? qsTr("Write these changes to After Effects as one undo step, then read the comp back to verify:\n")
                           + root.sceneModel.editSummary.join("\n")
                         : qsTr("No pending edits. Edit values in the Inspector; they are previewed here and written to After Effects only on Commit.")
            onClicked: root.sceneModel.commitEdits()
        }

        Text {
            Layout.leftMargin: Theme.spacingSm
            Layout.fillWidth: true
            visible: root.sceneModel.hasScene
            text: root.sceneModel.compName + "  ·  " + root.sceneModel.compSummary
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }

        Item {
            Layout.fillWidth: true
            visible: !root.sceneModel.hasScene
        }

        Text {
            text: root.appModel.buildConfiguration
            visible: root.appModel.diagnosticsEnabled
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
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
