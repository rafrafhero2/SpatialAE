import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Prototype controls: scene presets, view toggles, hierarchy and inspector.
Rectangle {
    id: panel

    required property ProtoSceneModel sceneModel
    required property EditorViewport viewport
    signal benchmarkRequested()

    color: "#1d1f23"

    // Flattened hierarchy, refreshed when the scene structure changes.
    property var outlineRows: []
    function refreshOutline() { outlineRows = sceneModel.outline(3000) }
    Connections {
        target: panel.sceneModel
        function onStructureChanged() { Qt.callLater(panel.refreshOutline) }
    }
    Component.onCompleted: refreshOutline()

    component SectionLabel: Label {
        color: "#9aa0a8"
        font.pixelSize: 11
        font.bold: true
        font.capitalization: Font.AllUppercase
        topPadding: 6
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 4

        SectionLabel { text: "Scene" }
        Flow {
            Layout.fillWidth: true
            spacing: 4
            Button { text: "Demo"; onClicked: { panel.viewport.instanceCount = 0; panel.sceneModel.buildDemoScene(); panel.viewport.frameAll() } }
            Button { text: "1k"; onClicked: panel.buildStress(1000) }
            Button { text: "5k"; onClicked: panel.buildStress(5000) }
            Button { text: "20k inst."; onClicked: { panel.sceneModel.clear(); panel.viewport.instanceCount = 20000; panel.viewport.target = Qt.vector3d(0, 0, 0); panel.viewport.distance = 26000 } }
            Button { text: "Clear"; onClicked: { panel.viewport.instanceCount = 0; panel.sceneModel.clear() } }
        }

        SectionLabel { text: "Tool" }
        RowLayout {
            spacing: 2
            Repeater {
                model: ["select", "move", "rotate", "scale"]
                delegate: Button {
                    required property string modelData
                    text: modelData
                    checkable: true
                    checked: panel.viewport.tool === modelData
                    onClicked: panel.viewport.tool = modelData
                    implicitWidth: 58
                }
            }
        }

        SectionLabel { text: "View" }
        GridLayout {
            columns: 2
            columnSpacing: 4
            rowSpacing: 0
            CheckBox { text: "Orthographic"; checked: panel.viewport.orthographic; onToggled: panel.viewport.orthographic = checked }
            CheckBox { text: "Local space"; checked: panel.viewport.localSpace; onToggled: panel.viewport.localSpace = checked }
            CheckBox { text: "Grid"; checked: panel.viewport.showGrid; onToggled: panel.viewport.showGrid = checked }
            CheckBox { text: "InfiniteGrid"; checked: panel.viewport.useInfiniteGrid; onToggled: panel.viewport.useInfiniteGrid = checked }
            CheckBox { text: "Outline"; checked: ViewportState.outlineEnabled; onToggled: ViewportState.outlineEnabled = checked }
            CheckBox { text: "Labels"; checked: panel.viewport.showLabels; onToggled: panel.viewport.showLabels = checked }
            CheckBox { text: "Parent links"; checked: panel.viewport.showParentLinks; onToggled: panel.viewport.showParentLinks = checked }
            CheckBox { text: "HUD"; checked: panel.viewport.showHud; onToggled: panel.viewport.showHud = checked }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 4
            Button { text: "Frame all"; onClicked: panel.viewport.frameAll() }
            Button { text: "Look through cam"; enabled: panel.sceneModel.kind(panel.sceneModel.primarySelection) === "camera"; onClicked: panel.viewport.lookThroughCamera(panel.sceneModel.primarySelection) }
            Button { text: "Parent → active"; enabled: panel.sceneModel.selection.length > 1; onClicked: panel.viewport.parentSelectionToPrimary() }
            Button { text: "Clear parent"; enabled: panel.sceneModel.selection.length > 0; onClicked: panel.viewport.clearParentOfSelection() }
            Button { text: "Run benchmark"; onClicked: panel.benchmarkRequested() }
        }

        SectionLabel { text: "Hierarchy (" + panel.sceneModel.count + ")" }
        ListView {
            id: tree
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.outlineRows.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: Rectangle {
                id: row
                required property int index
                readonly property var modelData: panel.outlineRows[index] ?? ({ id: -1, name: "", kind: "", depth: 0 })
                readonly property bool sel: panel.sceneModel.selection.indexOf(modelData.id) >= 0
                width: tree.width
                height: 20
                color: sel ? "#2b4a80" : (hover.hovered ? "#262a30" : "transparent")
                Text {
                    x: 6 + row.modelData.depth * 14
                    anchors.verticalCenter: parent.verticalCenter
                    text: (row.modelData.kind === "null" ? "◇ " : row.modelData.kind === "camera" ? "▣ " : "■ ") + row.modelData.name
                    color: row.sel ? "#ffffff" : "#c9ced6"
                    font.pixelSize: 12
                }
                HoverHandler { id: hover }
                TapHandler {
                    onTapped: (point) => panel.sceneModel.select(row.modelData.id,
                        (point.modifiers & Qt.ControlModifier) ? ProtoSceneModel.Toggle
                        : (point.modifiers & Qt.ShiftModifier) ? ProtoSceneModel.Add : ProtoSceneModel.Replace)
                    onDoubleTapped: panel.viewport.focusSelection()
                }
            }
        }

        SectionLabel { text: "Inspector" }
        Text {
            Layout.fillWidth: true
            color: "#c9ced6"
            font.family: "Consolas"
            font.pixelSize: 11
            wrapMode: Text.WrapAnywhere
            text: {
                panel.viewport.bridge.transformRevision // dependency: refresh on transform changes
                const id = panel.sceneModel.primarySelection
                if (id < 0)
                    return "Nothing selected"
                const f = v => v.x.toFixed(1) + ", " + v.y.toFixed(1) + ", " + v.z.toFixed(1)
                const parent = panel.sceneModel.parentOf(id)
                return panel.sceneModel.name(id) + "  [" + panel.sceneModel.kind(id) + " #" + id + "]"
                    + "\nparent  " + (parent < 0 ? "—" : panel.sceneModel.name(parent))
                    + "\nlocal   " + f(panel.sceneModel.position(id))
                    + "\nrot     " + f(panel.sceneModel.eulerRotation(id)) + " (Qt euler)"
                    + "\nscale   " + panel.sceneModel.scale(id).x.toFixed(2) + ", " + panel.sceneModel.scale(id).y.toFixed(2) + ", " + panel.sceneModel.scale(id).z.toFixed(2)
                    + "\nworld   " + f(panel.viewport.bridge.scenePositionOf(id))
                    + "\nselected " + panel.sceneModel.selection.length
            }
        }
    }

    function buildStress(n) {
        viewport.instanceCount = 0
        const t0 = PerfProbe.nowMs()
        sceneModel.buildStressScene(n)
        const ms = PerfProbe.nowMs() - t0
        viewport.frameAll()
        viewport.statusText = n + " objects built in " + ms.toFixed(0) + " ms (node creation "
            + viewport.bridge.lastCreationMs().toFixed(0) + " ms)"
    }
}
