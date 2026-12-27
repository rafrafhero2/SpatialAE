import QtQuick
import QtQuick.Controls

// The Inspector's section of an image made 3D: depth, bevel, outline detail,
// lines, stroke and spin. ImageSolids (C++) holds the values; a drag shows
// the solid at once and becomes one undo step when it ends.
Column {
    id: root

    required property SceneViewModel sceneModel
    readonly property ImageSolids solids: sceneModel.solids
    property var solid: ({ available: false })
    property string error
    readonly property int labelWidth: 96

    spacing: Theme.spacingXs
    visible: !!solid.available

    function refresh() {
        root.solid = root.solids.settings(root.sceneModel.selectedId)
    }
    function set(field, value, live) {
        root.error = root.solids.setValue(root.sceneModel.selectedId, field, value, !!live)
        root.refresh()
    }
    Component.onCompleted: refresh()
    Connections {
        target: root.sceneModel
        function onSelectionChanged() { root.error = ""; root.refresh() }
        function onSceneChanged() { root.refresh() }
    }

    component Label: Text {
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
        elide: Text.ElideRight
    }
    component Hint: Text {
        width: root.width
        wrapMode: Text.Wrap
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
    }
    component ValueRow: Row {
        id: row
        property string label
        property string field
        property string unit: "px"
        property int decimals: 1
        property real step: 1
        property real minimum
        property real maximum
        property real sliderMin: minimum
        property real sliderMax: maximum
        property string toolTip
        readonly property real value: root.solid[field] !== undefined ? root.solid[field] : NaN
        spacing: Theme.spacingXxs
        height: 24
        enabled: !!root.solid.editable
        opacity: enabled ? 1 : 0.6
        Label {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth
            text: row.label
            HoverHandler { id: labelHover }
            ToolTip.visible: labelHover.hovered && row.toolTip.length > 0
            ToolTip.delay: 600
            ToolTip.text: row.toolTip
        }
        StyledSlider {
            objectName: "solidSlider_" + row.field
            anchors.verticalCenter: parent.verticalCenter
            width: root.width - root.labelWidth - 62 - 26 - Theme.spacingXxs * 3
            from: row.sliderMin
            to: row.sliderMax
            value: isNaN(row.value) ? 0 : Math.max(from, Math.min(to, row.value))
            onMoved: root.set(row.field, value, pressed)
            onPressedChanged: if (!pressed) root.set(row.field, value, false)
        }
        NumberField {
            property real startValue: 0
            anchors.verticalCenter: parent.verticalCenter
            width: 62
            value: row.value
            decimals: row.decimals
            step: row.step
            minimum: row.minimum
            maximum: row.maximum
            onCommitted: v => root.set(row.field, v)
            onScrubStarted: startValue = value
            onScrubbed: d => root.set(row.field, startValue + d, true)
            onScrubFinished: d => root.set(row.field, startValue + d)
            onScrubCanceled: root.set(row.field, startValue)
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            width: 26
            text: row.unit
            color: Theme.textDisabled
        }
    }

    Text {
        text: qsTr("3D Extrusion")
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
        font.weight: Font.DemiBold
    }
    Label {
        width: root.width
        text: qsTr("%1 \u00b7 %2 shapes, %3 points").arg(root.solid.image || "").arg(root.solid.shapes || 0).arg(root.solid.points || 0)
    }
    ValueRow { label: qsTr("Extrusion Depth"); field: "depth"; minimum: 5; maximum: 150 }
    ValueRow { label: qsTr("Bevel Depth"); field: "bevel"; minimum: 0; maximum: 10; step: 0.5 }
    ValueRow {
        label: qsTr("Simplify")
        field: "simplify"
        decimals: 2
        step: 0.1
        minimum: 0.2
        maximum: 4
        toolTip: qsTr("How far the traced outline may leave the image's: higher gives fewer points and smoother shapes")
    }
    StyledSwitch {
        objectName: "solidLines"
        enabled: !!root.solid.editable
        text: qsTr("Auto-detect Stroke / Inner Lines")
        checked: !!root.solid.detectLines
        onToggled: root.set("detectLines", checked)
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Dark lines become shapes of their own with their own colour")
    }
    StyledSwitch {
        objectName: "solidStroke"
        enabled: !!root.solid.editable
        text: qsTr("Extra Stroke")
        checked: !!root.solid.stroke
        onToggled: root.set("stroke", checked)
    }
    ValueRow {
        visible: !!root.solid.stroke
        label: qsTr("Stroke Width")
        field: "strokeWidth"
        minimum: 1
        maximum: 20
    }
    ValueRow {
        label: qsTr("Auto-Spin")
        field: "spin"
        unit: qsTr("\u00b0/s")
        minimum: -720
        maximum: 720
        sliderMin: -180
        sliderMax: 180
        toolTip: qsTr("Turns around its Y axis as time goes on; play the timeline to see it")
    }
    Hint {
        visible: (root.solid.problem || "").length > 0 || root.error.length > 0
        color: Theme.warning
        text: root.error.length > 0 ? root.error : (root.solid.problem || "")
    }
    Hint {
        text: root.solid.editable
              ? qsTr("Commit makes this one 3D shape layer above the image, with sliders for depth, bevel and spin, "
                     + "and sets the composition's renderer to Advanced 3D (for all of its layers).")
              : qsTr("This is an After Effects shape layer now: change it with the sliders in its Effect Controls, then read the comp again.")
    }
}
