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
                         ? qsTr("Read the active composition from After Effects (read-only: nothing is changed in AE)")
                         : qsTr("Connect After Effects first")
            onClicked: root.sceneModel.readActiveComp()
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
