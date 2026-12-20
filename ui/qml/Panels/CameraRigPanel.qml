import QtQuick
import QtQuick.Controls

// The camera rig being looked through: its mode, target and parameters.
//
// A rig is RAF 3D's own camera (CameraRigs): nothing here changes the scene
// or After Effects. Values come from CameraRigs.rig() and go back through
// setRigValue(), which keeps them within range. Every change is one undo
// step (Ctrl+Z). "Apply to AE camera" is the one way a rig reaches After
// Effects: it sets an AE camera to the rig's view as pending edits, which
// only Commit writes.
Rectangle {
    id: root

    required property ViewportController view
    // Something to tell the user (a reason a change was refused).
    signal message(string text)

    readonly property CameraRigs rigs: view.rigs
    property var rig: ({})
    readonly property string mode: rig.mode || ""
    readonly property real labelWidth: 78
    readonly property real contentWidth: width - Theme.spacingMd * 2
    // The comp's After Effects cameras: [{layerId, name}].
    readonly property var aeCameras: root.view.cameraChoices.filter(c => c.kind === "ae" && c.layerId > 0)

    function refresh() {
        root.rig = root.view.activeRig.length > 0 ? root.rigs.rig(root.view.activeRig) : ({})
    }
    function set(field, value) {
        const why = root.rigs.setRigValue(root.view.activeRig, field, value)
        if (why.length > 0)
            root.message(why)
    }
    // A value of the rig by setRigValue() field name (NaN when unknown).
    function valueOf(field) {
        const r = root.rig
        const vector = { positionX: ["position", 0], positionY: ["position", 1], positionZ: ["position", 2],
                         targetPointX: ["targetPoint", 0], targetPointY: ["targetPoint", 1], targetPointZ: ["targetPoint", 2] }
        if (vector[field])
            return r[vector[field][0]] ? r[vector[field][0]][vector[field][1]] : NaN
        return r[field] !== undefined ? r[field] : NaN
    }
    function report(why) {
        if (why.length > 0)
            root.message(why)
    }

    Connections {
        target: root.view
        function onViewChanged() { root.refresh() }
    }
    Connections {
        target: root.rigs
        function onRigChanged(id) {
            if (id === root.view.activeRig)
                root.refresh()
        }
        function onTargetChoicesChanged() { root.refresh() }
    }
    Component.onCompleted: refresh()

    // The panel scrolls when the viewport is shorter than its content.
    property real maximumHeight: Infinity

    width: 272
    height: Math.min(column.implicitHeight + Theme.spacingMd * 2, maximumHeight)
    clip: true
    radius: Theme.radiusMd
    color: Theme.overlay
    border.width: 1
    border.color: Theme.border

    // A label, one to three numbers and a unit; drag or type the numbers.
    component ParamRow: Row {
        id: paramRow
        property string label
        property var fields: [] // setRigValue() field names (a fixed list, so dragging keeps its field)
        property int decimals: 1
        property real step: 1
        property string unit
        property real minimum: -Infinity
        property real maximum: Infinity
        readonly property real unitWidth: 22
        spacing: Theme.spacingXs
        height: 24

        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth
            text: paramRow.label
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        Repeater {
            model: paramRow.fields
            delegate: NumberField {
                required property string modelData
                anchors.verticalCenter: parent.verticalCenter
                width: (root.contentWidth - root.labelWidth - paramRow.unitWidth
                        - paramRow.spacing * (paramRow.fields.length + 1)) / Math.max(1, paramRow.fields.length)
                value: root.valueOf(modelData)
                decimals: paramRow.decimals
                step: paramRow.step
                minimum: paramRow.minimum
                maximum: paramRow.maximum
                onCommitted: v => root.set(modelData, v)
                onScrubbed: d => root.set(modelData, startValue + d)
                onScrubFinished: d => root.set(modelData, startValue + d)
                onScrubCanceled: root.set(modelData, startValue)
                onScrubStarted: startValue = value
                property real startValue: 0
            }
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: paramRow.unitWidth
            text: paramRow.unit
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
        }
    }
    component SectionTitle: Text {
        topPadding: Theme.spacingXs
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
    }

    // Clicks and the wheel on the panel stay on the panel (not the view behind).
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.margins: Theme.spacingMd
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        // Always takes the wheel: over the panel it scrolls, never the view.
        interactive: true
        ScrollBar.vertical: ScrollBar {
            policy: flick.contentHeight > flick.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
        }

        Column {
            id: column
            width: root.contentWidth
            spacing: Theme.spacingXs

            // Name, and what can be done with the rig.
            Row {
                width: parent.width
                spacing: Theme.spacingXs
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "rig"
                    color: Theme.cameraRig
                }
                TextField {
                    id: nameField
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 16 - 3 * 26 - Theme.spacingXs * 4
                    text: root.rig.name || ""
                    selectByMouse: true
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    background: Rectangle {
                        radius: Theme.radiusSm
                        color: nameField.activeFocus ? Theme.surfaceSunken : nameField.hovered ? Theme.surfaceRaised : "transparent"
                        border.width: nameField.activeFocus ? 1 : 0
                        border.color: Theme.accent
                    }
                    onEditingFinished: {
                        if (text !== root.rig.name)
                            root.report(root.rigs.renameRig(root.view.activeRig, text))
                        text = Qt.binding(() => root.rig.name || "")
                    }
                    onAccepted: focus = false
                    Keys.onEscapePressed: {
                        text = Qt.binding(() => root.rig.name || "")
                        focus = false
                    }
                }
                ToolbarButton {
                    iconName: "duplicate"
                    toolTipText: qsTr("Duplicate this rig and look through the copy")
                    onClicked: {
                        const id = root.rigs.duplicateRig(root.view.activeRig)
                        if (id.length > 0)
                            root.view.switchTo("rig:" + id)
                    }
                }
                ToolbarButton {
                    iconName: "discard"
                    toolTipText: qsTr("Delete this rig (the view stays where it is; Ctrl+Z brings it back)")
                    onClicked: root.rigs.deleteRig(root.view.activeRig)
                }
                ToolbarButton {
                    iconName: "close"
                    toolTipText: qsTr("Stop looking through the rig: back to the free view (the rig stays)")
                    onClicked: root.view.freeView()
                }
            }

            // Mode.
            Row {
                spacing: Theme.spacingXxs
                Repeater {
                    model: [
                        { mode: "free", label: qsTr("Free"),
                          tip: qsTr("Free: a camera you carry anywhere and turn by pan, tilt and roll; it can look at its target") },
                        { mode: "orbit", label: qsTr("Orbit"),
                          tip: qsTr("Orbit: circles its target at a distance, always looking at it") },
                        { mode: "advanced", label: qsTr("Advanced"),
                          tip: qsTr("Advanced: a crane around its target, with truck and pedestal offsets and a head that turns away") }
                    ]
                    delegate: ToolbarButton {
                        required property var modelData
                        text: modelData.label
                        checked: root.mode === modelData.mode
                        toolTipText: modelData.tip + qsTr(". Changing mode keeps the view.")
                        onClicked: root.report(root.rigs.setRigMode(root.view.activeRig, modelData.mode))
                    }
                }
            }

            // Target.
            SectionTitle { text: qsTr("Target") }
            Row {
                width: parent.width
                spacing: Theme.spacingXs
                ComboBox {
                    id: targetBox
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 26 - Theme.spacingXs
                    height: 24
                    model: root.rigs.targetChoices
                    textRole: "name"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    currentIndex: {
                        const choices = root.rigs.targetChoices
                        for (let i = 0; i < choices.length; ++i)
                            if (choices[i].layerId === root.rig.targetLayerId)
                                return i
                        return -1
                    }
                    displayText: currentIndex >= 0 ? currentText : (root.rig.targetName || "")
                    onActivated: index => root.report(root.rigs.setRigTarget(root.view.activeRig,
                                                                             root.rigs.targetChoices[index].layerId))
                }
                ToolbarButton {
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "target"
                    toolTipText: qsTr("Aim at the selected layer, following it as it moves")
                    onClicked: root.report(root.view.aimRigAtSelection())
                }
            }
            Text {
                visible: !!root.rig.targetMissing
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("The target layer is not in this comp: its offset is used as a fixed point.")
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }
            CheckBox {
                visible: root.mode === "free"
                height: 24
                padding: 0
                text: qsTr("Look at the target")
                checked: !!root.rig.lookAt
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                onToggled: root.set("lookAt", checked)
            }
            ParamRow {
                visible: root.mode !== "free" || !!root.rig.lookAt
                label: (root.rig.targetLayerId || 0) !== 0 ? qsTr("Offset") : qsTr("Point")
                fields: ["targetPointX", "targetPointY", "targetPointZ"]
                unit: qsTr("px")
            }

            // Camera.
            SectionTitle { text: root.mode === "free" ? qsTr("Camera") : qsTr("Boom") }
            ParamRow {
                visible: root.mode === "free"
                label: qsTr("Position")
                fields: ["positionX", "positionY", "positionZ"]
                unit: qsTr("px")
            }
            ParamRow {
                visible: root.mode === "free" && !root.rig.lookAt
                label: qsTr("Pan")
                fields: ["pan"]
                unit: "\u00b0"
            }
            ParamRow {
                visible: root.mode === "free" && !root.rig.lookAt
                label: qsTr("Tilt")
                fields: ["tilt"]
                unit: "\u00b0"
                minimum: -89.9
                maximum: 89.9
            }
            ParamRow {
                visible: root.mode !== "free"
                label: qsTr("Azimuth")
                fields: ["azimuth"]
                unit: "\u00b0"
            }
            ParamRow {
                visible: root.mode !== "free"
                label: qsTr("Elevation")
                fields: ["elevation"]
                unit: "\u00b0"
                minimum: -89.9
                maximum: 89.9
            }
            ParamRow {
                visible: root.mode !== "free"
                label: qsTr("Distance")
                fields: ["distance"]
                unit: qsTr("px")
                step: 5
                minimum: 1
            }
            ParamRow {
                visible: root.mode === "advanced"
                label: qsTr("Truck")
                fields: ["truck"]
                unit: qsTr("px")
            }
            ParamRow {
                visible: root.mode === "advanced"
                label: qsTr("Pedestal")
                fields: ["pedestal"]
                unit: qsTr("px")
            }
            ParamRow {
                visible: root.mode === "advanced"
                label: qsTr("Head pan")
                fields: ["headPan"]
                unit: "\u00b0"
            }
            ParamRow {
                visible: root.mode === "advanced"
                label: qsTr("Head tilt")
                fields: ["headTilt"]
                unit: "\u00b0"
                minimum: -89.9
                maximum: 89.9
            }
            ParamRow {
                label: qsTr("Roll")
                fields: ["roll"]
                unit: "\u00b0"
            }
            ParamRow {
                visible: root.mode === "free"
                label: qsTr("Fly step")
                fields: ["flyStep"]
                unit: qsTr("px")
                minimum: 0.01
            }

            // Lens, as After Effects' Camera Options.
            SectionTitle { text: qsTr("Lens") }
            ParamRow {
                label: qsTr("Zoom")
                fields: ["zoom"]
                unit: qsTr("px")
                step: 5
                minimum: 1
            }
            ParamRow {
                label: qsTr("Angle of view")
                fields: ["angleOfView"]
                unit: "\u00b0"
                decimals: 2
                step: 0.1
                minimum: 0.01
                maximum: 179.9
            }
            ParamRow {
                label: qsTr("Focal length")
                fields: ["focalLength"]
                unit: qsTr("mm")
                decimals: 2
                step: 0.2
                minimum: 0.01
            }

            // After Effects: set an AE camera to this view (pending until Commit).
            SectionTitle { text: qsTr("After Effects camera") }
            Row {
                width: parent.width
                spacing: Theme.spacingXs
                ComboBox {
                    id: aeCameraBox
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - applyButton.width - Theme.spacingXs
                    height: 24
                    enabled: root.aeCameras.length > 0
                    model: root.aeCameras
                    textRole: "name"
                    displayText: root.aeCameras.length === 0 ? qsTr("No camera in this comp") : currentText
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
                ToolbarButton {
                    id: applyButton
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Apply")
                    primary: true
                    enabled: aeCameraBox.currentIndex >= 0 && aeCameraBox.currentIndex < root.aeCameras.length
                    toolTipText: qsTr("Set this After Effects camera to see what the rig sees: Position, Point of "
                                      + "Interest, X/Y/Z Rotation and Zoom, as pending edits. Commit writes them to "
                                      + "After Effects; Ctrl+Z undoes them.")
                    onClicked: {
                        const r = root.view.applyRigToAeCamera(root.view.activeRig,
                                                               root.aeCameras[aeCameraBox.currentIndex].layerId)
                        root.message(r.message)
                    }
                }
            }

            Text {
                width: parent.width
                topPadding: Theme.spacingXs
                wrapMode: Text.Wrap
                text: (root.mode === "free"
                       ? (root.rig.lookAt ? qsTr("Alt+drag circles the target \u00b7 Middle-drag moves \u00b7 Wheel closer or farther")
                                          : qsTr("Alt+drag looks around \u00b7 Middle-drag moves \u00b7 Wheel flies forward"))
                       : root.mode === "orbit"
                       ? qsTr("Alt+drag circles the target \u00b7 Middle-drag moves the target \u00b7 Wheel changes the distance")
                       : qsTr("Alt+drag swings the boom \u00b7 Ctrl+Alt+drag turns the head \u00b7 Middle-drag trucks and pedestals"))
                      + qsTr(" \u00b7 Arrow keys and Page Up/Down fly (Shift: 10\u00d7). A RAF 3D rig: After Effects changes only through Apply and Commit.")
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }
        }
    }
}
