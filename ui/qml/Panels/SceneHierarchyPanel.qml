import QtQuick
import QtQuick.Controls

// Scene hierarchy: the comp's layers in AE order, children under their
// parents. Selection goes to the scene (C++); this panel only shows it.
// The eye and lock marks show AE's switches; they are not toggles.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel

    title: qsTr("Scene")
    count: root.sceneModel.hasScene ? root.sceneModel.objectCount : -1

    // A row's background: hover, selection (fill plus an accent edge).
    component RowBackground: Rectangle {
        property bool selected
        property bool hovered
        color: selected ? (hovered ? Theme.selectionHover : Theme.selection)
             : hovered ? Theme.surfaceHover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
        Rectangle {
            visible: parent.selected
            width: 2
            height: parent.height
            color: Theme.selectionMark
        }
    }

    // The composition row: selecting it shows the comp in the inspector.
    Item {
        id: compRow
        visible: root.sceneModel.hasScene
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.topMargin: visible ? Theme.spacingXs : 0
        height: visible ? Theme.rowHeight + 2 : 0

        RowBackground {
            anchors.fill: parent
            selected: root.sceneModel.selectedId === 0
            hovered: compMouse.containsMouse
        }
        Row {
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingMd
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingSm
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "comp"
                color: Theme.textPrimary
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: compRow.width - x - Theme.spacingXl * 2
                text: root.sceneModel.compName
                elide: Text.ElideRight
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
                font.weight: Font.DemiBold
            }
        }
        MouseArea {
            id: compMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: root.sceneModel.select(0)
            ToolTip.visible: containsMouse
            ToolTip.delay: 700
            ToolTip.text: root.sceneModel.compSummary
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

        delegate: Item {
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

            readonly property int indent: 16

            implicitWidth: tree.width
            implicitHeight: Theme.rowHeight

            RowBackground {
                anchors.fill: parent
                selected: item.selected
                hovered: rowMouse.containsMouse
            }

            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.sceneModel.select(item.objectId)
                onDoubleClicked: {
                    root.sceneModel.select(item.objectId)
                    root.sceneModel.view.frameSelection()
                }
            }

            // Guides from parents down to their children.
            Repeater {
                model: item.depth
                delegate: Rectangle {
                    required property int index
                    x: Theme.spacingMd + 5 + index * item.indent
                    width: 1
                    height: item.height
                    color: Theme.divider
                }
            }

            Row {
                id: lead
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingSm + item.depth * item.indent
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    Icon {
                        anchors.centerIn: parent
                        visible: item.hasChildren
                        name: "chevronRight"
                        size: 12
                        color: expanderMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                        rotation: item.expanded ? 90 : 0
                        Behavior on rotation { NumberAnimation { duration: Theme.durationFast } }
                    }
                    MouseArea {
                        id: expanderMouse
                        anchors.fill: parent
                        anchors.margins: -3
                        enabled: item.hasChildren
                        hoverEnabled: true
                        onClicked: tree.toggleExpanded(item.row)
                    }
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: Theme.kindIcon(item.kind)
                    color: Theme.kindColor(item.kind)
                    opacity: item.shown ? 1 : 0.4
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(30, item.width - lead.anchors.leftMargin - x - marks.width - Theme.spacingMd * 2)
                    text: item.name
                    color: !item.shown ? Theme.textDisabled : item.selected ? Theme.textPrimary : Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    font.weight: item.selected ? Font.DemiBold : Font.Normal
                    elide: Text.ElideRight
                }
            }

            Row {
                id: marks
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs + 2

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: item.edited
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.accent
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: item.warning
                    name: "warning"
                    size: 13
                    color: Theme.warning
                }
                Tag {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !item.is3D
                    text: "2D"
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: item.locked
                    name: "lock"
                    size: 13
                    color: Theme.textSecondary
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !item.shown
                    name: "eyeOff"
                    size: 13
                    color: Theme.textDisabled
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    text: item.aeIndex > 0 ? item.aeIndex : ""
                    color: Theme.textDisabled
                    horizontalAlignment: Text.AlignRight
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSizeXs
                }
            }

            ToolTip.visible: rowMouse.containsMouse && item.detail.length > 0
            ToolTip.delay: 700
            ToolTip.text: item.detail + (item.shown ? "" : qsTr(", video off")) + (item.locked ? qsTr(", locked") : "")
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
        iconName: "layer"
        title: qsTr("No scene")
        message: qsTr("The layers, cameras and lights of the After Effects comp appear here.")
    }
}
