import QtQuick
import QtQuick.Controls

// Scene hierarchy: the comp's layers in AE order, children under their
// parents. Selection and every edit go to SceneViewModel (C++): renames,
// the eye (Video) and lock switches, reordering and parenting are pending
// edits, previewed here until Commit.
//
// Drag rows: dropping on the upper or lower quarter of a row moves the
// layers above or below it in AE's layer stack; on the middle, parents them
// to it; on the comp row, removes their parent. Parenting keeps the layers'
// position or their values as Preferences say; Alt does the other.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    required property AppSettings settings
    // The object being renamed in place (0: none).
    property var renamingId: 0
    // Drag state (UI only).
    property bool dragging: false
    property var dragIds: []
    property var dropTargetId: 0
    property string dropWhere: ""
    // Why the last change here was refused, shown under the list.
    property string editError

    function report(error) {
        root.editError = error
    }
    // Starts renaming the active object (F2, Layer > Rename).
    function renameSelection() {
        if (root.sceneModel.selectedId > 0)
            root.renamingId = root.sceneModel.selectedId
    }
    // The objects a row action applies to: the selection when the row is
    // part of it, else that row alone.
    function idsFor(objectId, selected) {
        return selected ? root.sceneModel.selectedIds : [objectId]
    }

    // Where a drag at `p` (in the tree's coordinates) would drop.
    function updateDrop(p) {
        root.dropTargetId = 0
        root.dropWhere = ""
        if (p.y < 0) {
            root.dropWhere = "root"
            return
        }
        const c = tree.cellAtPosition(tree.contentItem.mapFromItem(tree, p.x, p.y), true)
        const target = c.y >= 0 ? tree.itemAtCell(Qt.point(0, c.y)) : null
        if (!target) {
            root.dropWhere = "root"
            return
        }
        const local = target.mapFromItem(tree, p.x, p.y)
        root.dropTargetId = target.objectId
        root.dropWhere = local.y < target.height * 0.25 ? "above"
                       : local.y > target.height * 0.75 ? "below" : "onto"
        if (root.dropWhere === "onto" && root.dragIds.indexOf(target.objectId) >= 0)
            root.dropWhere = ""
    }
    function finishDrag(modifiers) {
        if (root.dropWhere.length > 0)
            root.report(root.sceneModel.dropObjects(root.dragIds, root.dropTargetId, root.dropWhere,
                                                    root.settings.parentKeepsPosition !== !!(modifiers & Qt.AltModifier)))
        root.dragging = false
        root.dragIds = []
        root.dropTargetId = 0
        root.dropWhere = ""
    }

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
        // Dropping here removes the parent.
        Rectangle {
            anchors.fill: parent
            visible: root.dragging && root.dropWhere === "root"
            color: "transparent"
            border.width: 1
            border.color: Theme.accent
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
        interactive: !root.dragging
        ScrollBar.vertical: ScrollBar {}
        // A comp loaded before this panel existed gets no sceneChanged.
        Component.onCompleted: Qt.callLater(expandRecursively)

        delegate: Item {
            id: rowItem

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
                selected: rowItem.selected
                hovered: rowMouse.containsMouse
            }

            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                property point pressAt
                // Ctrl toggles, Shift selects the range from the active object.
                onPressed: mouse => pressAt = Qt.point(mouse.x, mouse.y)
                onClicked: mouse => {
                    if (mouse.button === Qt.RightButton) {
                        if (!rowItem.selected)
                            root.sceneModel.select(rowItem.objectId)
                        rowMenu.popup()
                        return
                    }
                    root.sceneModel.selectObject(rowItem.objectId,
                        (mouse.modifiers & Qt.ShiftModifier) ? SceneViewModel.Range
                        : (mouse.modifiers & Qt.ControlModifier) ? SceneViewModel.Toggle : SceneViewModel.Replace)
                }
                // On the name: rename; elsewhere: frame the object in the viewport.
                onDoubleClicked: mouse => {
                    if (mouse.button !== Qt.LeftButton)
                        return
                    root.sceneModel.select(rowItem.objectId)
                    if (mouse.x >= lead.x + nameText.x && mouse.x <= lead.x + nameText.x + nameText.width)
                        root.renamingId = rowItem.objectId
                    else
                        root.sceneModel.view.frameSelection()
                }
                onPositionChanged: mouse => {
                    if (!(mouse.buttons & Qt.LeftButton))
                        return
                    if (!root.dragging) {
                        if (Math.abs(mouse.y - pressAt.y) < 6 && Math.abs(mouse.x - pressAt.x) < 6)
                            return
                        if (!rowItem.selected)
                            root.sceneModel.select(rowItem.objectId)
                        root.dragIds = root.sceneModel.selectedIds
                        root.dragging = true
                    }
                    root.updateDrop(mapToItem(tree, mouse.x, mouse.y))
                }
                onReleased: mouse => {
                    if (root.dragging)
                        root.finishDrag(mouse.modifiers)
                }
                onCanceled: root.finishDrag(0)
            }

            // Where a drag would drop.
            Rectangle {
                visible: root.dragging && root.dropTargetId === rowItem.objectId && root.dropWhere.length > 0
                anchors.fill: parent
                color: root.dropWhere === "onto" ? Theme.accentMuted : "transparent"
                border.width: root.dropWhere === "onto" ? 1 : 0
                border.color: Theme.accent
                Rectangle {
                    visible: root.dropWhere === "above" || root.dropWhere === "below"
                    x: lead.anchors.leftMargin
                    y: root.dropWhere === "above" ? 0 : parent.height - 2
                    width: parent.width - x
                    height: 2
                    color: Theme.accent
                }
            }


            // Guides from parents down to their children.
            Repeater {
                model: rowItem.depth
                delegate: Rectangle {
                    required property int index
                    x: Theme.spacingMd + 5 + index * rowItem.indent
                    width: 1
                    height: rowItem.height
                    color: Theme.divider
                }
            }

            Row {
                id: lead
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingSm + rowItem.depth * rowItem.indent
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs

                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 14
                    height: 14
                    Icon {
                        anchors.centerIn: parent
                        visible: rowItem.hasChildren
                        name: "chevronRight"
                        size: 12
                        color: expanderMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                        rotation: rowItem.expanded ? 90 : 0
                        Behavior on rotation { NumberAnimation { duration: Theme.durationFast } }
                    }
                    MouseArea {
                        id: expanderMouse
                        anchors.fill: parent
                        anchors.margins: -3
                        enabled: rowItem.hasChildren
                        hoverEnabled: true
                        onClicked: tree.toggleExpanded(rowItem.row)
                    }
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: Theme.kindIcon(rowItem.kind)
                    color: Theme.kindColor(rowItem.kind)
                    opacity: rowItem.shown ? 1 : 0.4
                }
                Text {
                    id: nameText
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.renamingId !== rowItem.objectId
                    width: Math.max(30, rowItem.width - lead.anchors.leftMargin - x - marks.width - Theme.spacingMd * 2)
                    text: rowItem.name
                    color: !rowItem.shown ? Theme.textDisabled : rowItem.selected ? Theme.textPrimary : Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    font.weight: rowItem.selected ? Font.DemiBold : Font.Normal
                    elide: Text.ElideRight
                }
                // Inline rename: Enter applies, Escape (or a refused name)
                // cancels. Created only while renaming.
                Loader {
                    anchors.verticalCenter: parent.verticalCenter
                    active: root.renamingId === rowItem.objectId
                    visible: active
                    width: nameText.width
                    height: Theme.rowHeight - 2
                    sourceComponent: TextField {
                        id: renameField
                        padding: 1
                        leftPadding: 3
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMd
                        selectByMouse: true
                        text: rowItem.name
                        Component.onCompleted: {
                            selectAll()
                            forceActiveFocus()
                        }
                        function finish(apply) {
                            if (root.renamingId !== rowItem.objectId)
                                return
                            const name = text
                            root.renamingId = 0
                            // Give the keys back to the window (Ctrl+Z undoes edits, not text).
                            root.forceActiveFocus()
                            if (apply && name !== rowItem.name)
                                root.report(root.sceneModel.renameObject(rowItem.objectId, name))
                        }
                        onAccepted: finish(true)
                        onActiveFocusChanged: if (!activeFocus) finish(true)
                        Keys.onEscapePressed: finish(false)
                    }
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
                    visible: rowItem.edited
                    width: 6
                    height: 6
                    radius: 3
                    color: Theme.accent
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: rowItem.warning
                    name: "warning"
                    size: 13
                    color: Theme.warning
                }
                Tag {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !rowItem.is3D
                    text: "2D"
                }
                // AE's lock and eye (Video) switches: a click is a pending edit
                // (of the whole selection when this row is selected).
                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 15
                    height: 15
                    Icon {
                        anchors.centerIn: parent
                        visible: rowItem.locked || lockMouse.containsMouse
                        name: "lock"
                        size: 13
                        color: lockMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                        opacity: rowItem.locked ? 1 : 0.45
                    }
                    MouseArea {
                        id: lockMouse
                        anchors.fill: parent
                        anchors.margins: -2
                        hoverEnabled: true
                        onClicked: root.report(root.sceneModel.setLayerSwitch(root.idsFor(rowItem.objectId, rowItem.selected),
                                                                              "locked", !rowItem.locked))
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 600
                        ToolTip.text: rowItem.locked ? qsTr("Unlock") : qsTr("Lock")
                    }
                }
                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 15
                    height: 15
                    Icon {
                        anchors.centerIn: parent
                        name: rowItem.shown ? "eye" : "eyeOff"
                        size: 13
                        color: eyeMouse.containsMouse ? Theme.textPrimary
                             : rowItem.shown ? Theme.textSecondary : Theme.textDisabled
                    }
                    MouseArea {
                        id: eyeMouse
                        anchors.fill: parent
                        anchors.margins: -2
                        hoverEnabled: true
                        onClicked: root.report(root.sceneModel.setLayerSwitch(root.idsFor(rowItem.objectId, rowItem.selected),
                                                                              "video", !rowItem.shown))
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 600
                        ToolTip.text: rowItem.shown ? qsTr("Hide (Video switch off)") : qsTr("Show (Video switch on)")
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16
                    text: rowItem.aeIndex > 0 ? rowItem.aeIndex : ""
                    color: Theme.textDisabled
                    horizontalAlignment: Text.AlignRight
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSizeXs
                }
            }

            ToolTip.visible: rowMouse.containsMouse && !root.dragging && root.renamingId !== rowItem.objectId
                             && rowItem.detail.length > 0
            ToolTip.delay: 700
            ToolTip.text: rowItem.detail + (rowItem.shown ? "" : qsTr(", video off")) + (rowItem.locked ? qsTr(", locked") : "")
                          + (rowItem.edited ? qsTr("; has edits not committed to After Effects") : "")
                          + qsTr("\nDrag to reorder (row edges) or parent (row middle); double-click the name to rename")
        }
    }

    // The rows' context menu (one for the panel; it acts on the selection).
    Menu {
        id: rowMenu
        MenuItem {
            text: qsTr("Rename")
            enabled: root.sceneModel.selectionCount === 1
            onTriggered: root.renameSelection()
        }
        MenuSeparator {}
        MenuItem {
            text: root.sceneModel.selectionVisible ? qsTr("Hide (Video off)") : qsTr("Show (Video on)")
            onTriggered: root.report(root.sceneModel.setLayerSwitch(root.sceneModel.selectedIds, "video",
                                                                    !root.sceneModel.selectionVisible))
        }
        MenuItem {
            text: root.sceneModel.selectionLocked ? qsTr("Unlock") : qsTr("Lock")
            onTriggered: root.report(root.sceneModel.setLayerSwitch(root.sceneModel.selectedIds, "locked",
                                                                    !root.sceneModel.selectionLocked))
        }
        MenuItem {
            text: qsTr("Unparent")
            onTriggered: root.report(root.sceneModel.setParents(root.sceneModel.selectedIds, 0,
                                                                root.settings.parentKeepsPosition))
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Bring to Front")
            onTriggered: root.report(root.sceneModel.arrangeSelection("front"))
        }
        MenuItem {
            text: qsTr("Bring Forward")
            onTriggered: root.report(root.sceneModel.arrangeSelection("forward"))
        }
        MenuItem {
            text: qsTr("Send Backward")
            onTriggered: root.report(root.sceneModel.arrangeSelection("backward"))
        }
        MenuItem {
            text: qsTr("Send to Back")
            onTriggered: root.report(root.sceneModel.arrangeSelection("back"))
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Frame in Viewport")
            onTriggered: root.sceneModel.view.frameSelection()
        }
    }

    // Why the last change here was refused.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingSm
        visible: root.editError.length > 0
        implicitHeight: errorText.implicitHeight + Theme.spacingSm * 2
        radius: Theme.radiusSm
        color: Theme.surfaceRaised
        border.width: 1
        border.color: Theme.warning
        Text {
            id: errorText
            x: Theme.spacingSm
            y: Theme.spacingSm
            width: parent.width - Theme.spacingSm * 2 - 14
            text: qsTr("Not changed: %1").arg(root.editError)
            color: Theme.warning
            wrapMode: Text.Wrap
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        MouseArea {
            anchors.fill: parent
            onClicked: root.editError = ""
        }
    }

    // Rows are updated in place on edits; expand again only when the
    // hierarchy itself changed (a reset of the model).
    Connections {
        target: root.sceneModel.tree
        function onModelReset() {
            Qt.callLater(tree.expandRecursively)
        }
    }

    Connections {
        target: root.sceneModel
        function onSelectionChanged() {
            root.editError = ""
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
