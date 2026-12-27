import QtQml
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
//
// Under the layers: the comp's camera rigs (SpatialAe's own cameras, not AE
// layers; ViewportController.rigs). Double-click one to look through it and
// open its panel; its menu applies it to an After Effects camera.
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
    // Camera rigs (UI only): the row clicked last, the one being renamed.
    readonly property CameraRigs rigs: root.sceneModel.view.rigs
    property string currentRigId
    property string renamingRigId
    property bool rigsExpanded: true

    // Asks the viewport to look through a rig and show its panel.
    signal openRig(string rigId)
    // Asks the viewport to set an AE camera to a rig's view (pending edits).
    signal applyRig(string rigId, var layerId)
    signal newRig(string mode)
    // Asks the viewport for a new rig with a motion path from an animation preset.
    signal newPath(string preset)
    // Asks the window for the preset dialogs, and to open dropped files.
    signal savePreset(string rigId)
    signal browsePresets()
    signal convertTo3D()
    signal filesDropped(var files)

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
             : hovered ? Theme.rowHover : "transparent"
        Rectangle {
            visible: parent.selected
            width: 3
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
            selected: root.sceneModel.selectedId === 0 && root.rigs.selectedRigs.length === 0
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
            onClicked: root.sceneModel.clearSelection()
            ToolTip.visible: containsMouse
            ToolTip.delay: 700
            ToolTip.text: root.sceneModel.compSummary
        }
    }

    // The objects as the tree shows them, top to bottom (collapsed
    // children left out), then the camera rigs: the order of a Shift+click
    // range. Items are named as SceneViewModel.clickItem takes them.
    function visibleOrder() {
        const out = []
        for (let r = 0; r < tree.rows; ++r) {
            const id = tree.model.data(tree.index(r, 0), SceneTreeModel.ObjectIdRole)
            if (id !== undefined && id !== null)
                out.push("obj:" + id)
        }
        if (root.rigsExpanded)
            for (const rig of root.rigs.rigs)
                out.push("rig:" + rig.id)
        return out
    }
    function clickItem(item, modifiers) {
        const shift = modifiers & Qt.ShiftModifier
        const ctrl = modifiers & Qt.ControlModifier
        root.sceneModel.clickItem(item, shift ? (ctrl ? "rangeAdd" : "range") : ctrl ? "toggle" : "replace",
                                  shift ? root.visibleOrder() : [])
    }

    TreeView {
        id: tree
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: compRow.bottom
        anchors.bottom: rigSection.top
        visible: root.sceneModel.hasScene
        clip: true
        model: root.sceneModel.tree
        boundsBehavior: Flickable.StopAtBounds
        interactive: !root.dragging
        ScrollBar.vertical: StyledScrollBar {}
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
            required property bool extruded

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
                    // Selecting layers deselects keyframes (After Effects):
                    // Delete then deletes the layers.
                    root.clickItem("obj:" + rowItem.objectId, mouse.modifiers)
                }
                // A camera rig's layer: open the rig. Otherwise on the name:
                // rename; elsewhere: frame the object in the viewport.
                onDoubleClicked: mouse => {
                    if (mouse.button !== Qt.LeftButton)
                        return
                    root.sceneModel.select(rowItem.objectId)
                    const rigId = root.sceneModel.rigOfObject(rowItem.objectId)
                    if (rigId !== "") {
                        root.currentRigId = rigId
                        root.rigs.selectedRig = rigId
                        root.openRig(rigId)
                        return
                    }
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
                    sourceComponent: StyledTextField {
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

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: rowItem.extruded
                    name: "model"
                    size: 12
                    color: Theme.textDisabled
                }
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
                          + (rowItem.extruded ? qsTr("; extruded in After Effects (shown flat in SpatialAe)") : "")
                          + qsTr("\nDrag to reorder (row edges) or parent (row middle); double-click the name to rename")
        }
    }

    // Camera rigs: SpatialAe's own cameras of this comp.
    Item {
        id: rigSection
        visible: root.sceneModel.hasScene
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: visible ? rigHeader.height + rigList.height : 0

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: Theme.divider
        }
        Item {
            id: rigHeader
            anchors.left: parent.left
            anchors.right: parent.right
            height: Theme.rowHeight + 4
            MouseArea {
                anchors.fill: parent
                onClicked: root.rigsExpanded = !root.rigsExpanded
            }
            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXs
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "chevronRight"
                    size: 12
                    color: Theme.textSecondary
                    rotation: root.rigsExpanded ? 90 : 0
                    Behavior on rotation { NumberAnimation { duration: Theme.durationFast } }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Camera Rigs")
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    font.weight: Font.DemiBold
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("SpatialAe \u00b7 %n rig(s)", "", root.rigs.rigs.length)
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                }
            }
            ToolbarButton {
                id: newRigButton
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingXs
                anchors.verticalCenter: parent.verticalCenter
                iconName: "plus"
                toolTipText: qsTr("New camera rig from the current view, or with a motion path from an animation preset")
                onClicked: newRigMenu.popup(newRigButton, 0, newRigButton.height)
                StyledMenu {
                    id: newRigMenu
                    StyledMenuItem { text: qsTr("New Free Rig"); onTriggered: root.newRig("free") }
                    StyledMenuItem { text: qsTr("New Orbit Rig"); onTriggered: root.newRig("orbit") }
                    StyledMenuItem { text: qsTr("New Advanced Rig"); onTriggered: root.newRig("advanced") }
                    StyledMenuSeparator {}
                    StyledMenu {
                        id: presetRigMenu
                        title: qsTr("New Rig from Animation Preset")
                        Instantiator {
                            model: root.rigs.pathPresets
                            delegate: StyledMenuItem {
                                required property var modelData
                                text: modelData.name
                                onTriggered: root.newPath(modelData.id)
                            }
                            onObjectAdded: (index, object) => presetRigMenu.insertItem(index, object)
                            onObjectRemoved: (index, object) => presetRigMenu.removeItem(object)
                        }
                    }
                    StyledMenuItem { text: qsTr("New Rig from Saved Preset\u2026"); onTriggered: root.browsePresets() }
                }
            }
        }

        ListView {
            id: rigList
            anchors.top: rigHeader.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            visible: root.rigsExpanded
            height: !root.rigsExpanded ? 0
                    : count === 0 ? emptyRigs.implicitHeight + Theme.spacingSm
                    : Math.min(count * Theme.rowHeight, Math.max(Theme.rowHeight * 2, root.height * 0.3))
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.rigs.rigs
            ScrollBar.vertical: StyledScrollBar {}

            Text {
                id: emptyRigs
                visible: rigList.count === 0
                x: Theme.spacingMd
                width: rigList.width - Theme.spacingMd * 2
                wrapMode: Text.Wrap
                text: qsTr("None yet. + (or Camera > New Rig) makes one from the current view.")
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }

            delegate: Item {
                id: rigRow
                required property var modelData
                readonly property bool active: root.sceneModel.view.activeRig === modelData.id
                width: rigList.width
                height: Theme.rowHeight

                RowBackground {
                    anchors.fill: parent
                    selected: root.rigs.selectedRigs.indexOf(rigRow.modelData.id) >= 0
                    hovered: rigMouse.containsMouse
                }
                MouseArea {
                    id: rigMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: mouse => {
                        root.currentRigId = rigRow.modelData.id
                        if (mouse.button === Qt.RightButton) {
                            if (root.rigs.selectedRigs.indexOf(rigRow.modelData.id) < 0)
                                root.clickItem("rig:" + rigRow.modelData.id, 0)
                            rigMenu.popup()
                            return
                        }
                        root.clickItem("rig:" + rigRow.modelData.id, mouse.modifiers)
                    }
                    onDoubleClicked: mouse => {
                        if (mouse.button !== Qt.LeftButton)
                            return
                        root.currentRigId = rigRow.modelData.id
                        root.openRig(rigRow.modelData.id)
                    }
                    ToolTip.visible: containsMouse
                    ToolTip.delay: 700
                    ToolTip.text: qsTr("Click to show it in the Inspector; double-click to look through it. Right-click for more.")
                }
                Row {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.spacingSm + 18
                    anchors.right: rigMarks.left
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingXs
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: rigRow.modelData.path ? "path" : "rig"
                        color: rigRow.modelData.path ? Theme.cameraPath : Theme.cameraRig
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.renamingRigId !== rigRow.modelData.id
                        width: parent.width - 16 - Theme.spacingXs
                        text: rigRow.modelData.name
                        elide: Text.ElideRight
                        color: Theme.textPrimary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMd
                        font.weight: rigRow.active ? Font.DemiBold : Font.Normal
                    }
                    Loader {
                        anchors.verticalCenter: parent.verticalCenter
                        active: root.renamingRigId === rigRow.modelData.id
                        visible: active
                        width: parent.width - 16 - Theme.spacingXs
                        height: Theme.rowHeight - 2
                        sourceComponent: StyledTextField {
                            padding: 1
                            leftPadding: 3
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMd
                            selectByMouse: true
                            text: rigRow.modelData.name
                            Component.onCompleted: {
                                selectAll()
                                forceActiveFocus()
                            }
                            function finish(apply) {
                                if (root.renamingRigId !== rigRow.modelData.id)
                                    return
                                const id = rigRow.modelData.id
                                const name = text
                                root.renamingRigId = ""
                                root.forceActiveFocus()
                                if (apply && name !== rigRow.modelData.name)
                                    root.report(root.rigs.renameRig(id, name))
                            }
                            onAccepted: finish(true)
                            onActiveFocusChanged: if (!activeFocus) finish(true)
                            Keys.onEscapePressed: finish(false)
                        }
                    }
                }
                Row {
                    id: rigMarks
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacingSm
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingXs
                    // Keyed values.
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !!rigRow.modelData.animated
                        name: "key"
                        size: 10
                        color: Theme.keyframe
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: rigRow.modelData.mode === "free" ? qsTr("Free")
                              : rigRow.modelData.mode === "orbit" ? qsTr("Orbit")
                              : rigRow.modelData.mode === "path" ? qsTr("Path") : qsTr("Advanced")
                        color: Theme.textDisabled
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                    }
                    // Looked through now.
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "eye"
                        size: 14
                        color: rigRow.active ? Theme.cameraRig : "transparent"
                    }
                }
            }
        }

    }

    // A camera rig's context menu (the row clicked last).
    StyledMenu {
        id: rigMenu
        readonly property var aeCameras: root.sceneModel.view.cameraChoices.filter(c => c.kind === "ae" && c.layerId > 0)
        StyledMenuItem {
            text: qsTr("Look Through")
            onTriggered: root.sceneModel.view.switchTo("rig:" + root.currentRigId)
        }
        StyledMenuItem {
            text: qsTr("Show in Inspector")
            onTriggered: root.rigs.selectedRig = root.currentRigId
        }
        StyledMenuSeparator {}
        StyledMenu {
            id: applyMenu
            title: qsTr("Apply to After Effects Camera")
            enabled: rigMenu.aeCameras.length > 0
            Instantiator {
                model: rigMenu.aeCameras
                delegate: StyledMenuItem {
                    required property var modelData
                    text: modelData.name
                    onTriggered: root.applyRig(root.currentRigId, modelData.layerId)
                }
                onObjectAdded: (index, object) => applyMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => applyMenu.removeItem(object)
            }
        }
        StyledMenuSeparator {}
        StyledMenuItem {
            text: qsTr("Rename")
            onTriggered: root.renamingRigId = root.currentRigId
        }
        StyledMenuItem {
            text: qsTr("Save Rig Preset\u2026")
            enabled: root.currentRigId.length > 0 && root.sceneModel.view.rigPresets.canSave(root.currentRigId)
            onTriggered: root.savePreset(root.currentRigId)
        }
        StyledMenuItem {
            text: qsTr("Duplicate")
            onTriggered: {
                const id = root.rigs.duplicateRig(root.currentRigId)
                if (id.length > 0)
                    root.currentRigId = id
            }
        }
        StyledMenuItem {
            text: qsTr("Delete")
            onTriggered: root.report(root.sceneModel.deleteSelected()) // the rig is part of the selection
        }
    }

    // The rows' context menu (one for the panel; it acts on the selection).
    StyledMenu {
        id: rowMenu
        StyledMenuItem {
            text: qsTr("Rename")
            enabled: root.sceneModel.selectionCount === 1
            onTriggered: root.renameSelection()
        }
        StyledMenuSeparator {}
        StyledMenuItem {
            text: root.sceneModel.selectionVisible ? qsTr("Hide (Video off)") : qsTr("Show (Video on)")
            onTriggered: root.report(root.sceneModel.setLayerSwitch(root.sceneModel.selectedIds, "video",
                                                                    !root.sceneModel.selectionVisible))
        }
        StyledMenuItem {
            text: qsTr("Convert to 3D")
            enabled: root.sceneModel.solids.canConvert
            onTriggered: root.convertTo3D()
        }
        StyledMenuItem {
            text: root.sceneModel.selectionLocked ? qsTr("Unlock") : qsTr("Lock")
            onTriggered: root.report(root.sceneModel.setLayerSwitch(root.sceneModel.selectedIds, "locked",
                                                                    !root.sceneModel.selectionLocked))
        }
        StyledMenuItem {
            text: qsTr("Unparent")
            onTriggered: root.report(root.sceneModel.setParents(root.sceneModel.selectedIds, 0,
                                                                root.settings.parentKeepsPosition))
        }
        StyledMenuSeparator {}
        StyledMenuItem {
            text: qsTr("Bring to Front")
            onTriggered: root.report(root.sceneModel.arrangeSelection("front"))
        }
        StyledMenuItem {
            text: qsTr("Bring Forward")
            onTriggered: root.report(root.sceneModel.arrangeSelection("forward"))
        }
        StyledMenuItem {
            text: qsTr("Send Backward")
            onTriggered: root.report(root.sceneModel.arrangeSelection("backward"))
        }
        StyledMenuItem {
            text: qsTr("Send to Back")
            onTriggered: root.report(root.sceneModel.arrangeSelection("back"))
        }
        StyledMenuSeparator {}
        StyledMenuItem {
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
    FileDrop {
        objectName: "sceneDrop"
        anchors.fill: parent
        enabled: root.sceneModel.hasScene
        onFilesDropped: files => root.filesDropped(files)
    }
}
