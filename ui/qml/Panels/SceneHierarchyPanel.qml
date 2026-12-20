import QtQuick
import QtQuick.Controls

// Scene hierarchy: the comp's layers in AE order, children under their
// parents. Selection goes to the scene (C++); this panel only shows it.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel

    title: root.sceneModel.hasScene ? qsTr("Scene (%1)").arg(root.sceneModel.objectCount) : qsTr("Scene")

    // The composition row: selecting it shows the comp in the inspector.
    Rectangle {
        id: compRow
        visible: root.sceneModel.hasScene
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: visible ? 28 : 0
        color: root.sceneModel.selectedId === 0 ? Theme.accentMuted
             : compMouse.containsMouse ? Theme.surfaceHover : "transparent"

        Text {
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingSm
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            text: root.sceneModel.compName
            elide: Text.ElideRight
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
            font.weight: Font.DemiBold
        }
        MouseArea {
            id: compMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: root.sceneModel.select(0)
        }
    }

    TreeView {
        id: tree
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: compRow.bottom
        anchors.bottom: parent.bottom
        visible: root.sceneModel.hasScene
        clip: true
        model: root.sceneModel.tree
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        // A comp loaded before this panel existed gets no sceneChanged.
        Component.onCompleted: Qt.callLater(expandRecursively)

        delegate: Rectangle {
            id: item

            required property TreeView treeView
            required property bool isTreeNode
            required property bool expanded
            required property bool hasChildren
            required property int depth
            required property int row
            required property string name
            required property var objectId
            required property string kind
            required property string detail
            required property int aeIndex
            required property bool shown
            required property bool locked
            required property bool is3D
            required property bool warning
            required property bool selected
            required property bool edited

            implicitWidth: tree.width
            implicitHeight: 26
            color: item.selected ? Theme.accentMuted
                 : rowMouse.containsMouse ? Theme.surfaceHover : "transparent"

            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.sceneModel.select(item.objectId)
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingXs + item.depth * 14
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                Text {
                    width: 12
                    text: item.hasChildren ? (item.expanded ? "\u25be" : "\u25b8") : ""
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSizeSm
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -4
                        enabled: item.hasChildren
                        onClicked: tree.toggleExpanded(item.row)
                    }
                }
                Text {
                    width: 18
                    text: item.aeIndex > 0 ? item.aeIndex : ""
                    color: Theme.textDisabled
                    horizontalAlignment: Text.AlignRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8
                    height: 8
                    radius: item.kind === "camera" || item.kind === "light" ? 4 : 1
                    color: item.kind === "camera" ? "#cfd3da"
                         : item.kind === "light" ? "#f5d45a"
                         : item.kind === "null" ? "#e05a4f"
                         : item.kind === "model" ? "#b39ce6" : "#8c9eb7"
                    opacity: item.shown ? 1 : 0.35
                }
                Text {
                    text: item.name
                    color: item.shown ? Theme.textPrimary : Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    width: Math.max(40, tree.width - x - 90 - item.depth * 14)
                    elide: Text.ElideRight
                }
            }

            Row {
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                Text {
                    visible: item.edited
                    text: qsTr("edited")
                    color: Theme.accent
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
                Rectangle {
                    visible: item.warning
                    anchors.verticalCenter: parent.verticalCenter
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.warning
                }
                Text {
                    visible: !item.is3D
                    text: "2D"
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
                Text {
                    visible: item.locked
                    text: qsTr("locked")
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            ToolTip.visible: rowMouse.containsMouse && item.detail.length > 0
            ToolTip.delay: 700
            ToolTip.text: item.detail + (item.shown ? "" : qsTr(", video off"))
                          + (item.edited ? qsTr("; has edits not committed to After Effects") : "")
        }
    }

    Connections {
        target: root.sceneModel
        function onSceneChanged() {
            Qt.callLater(tree.expandRecursively)
        }
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        title: qsTr("No scene")
        message: qsTr("Layers, cameras and lights of the After Effects comp will be listed here.")
    }
}
