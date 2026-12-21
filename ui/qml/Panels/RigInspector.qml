import QtQuick
import QtQuick.Controls

// The selected camera rig (CameraRigs.selectedRig) in the Inspector: its
// mode (Free, Orbit, Advanced or a Motion Path), target, values, lens and
// depth of field, an animation preset, the path's spline, and the way to
// After Effects.
//
// A rig is RAF 3D's own camera: nothing here changes the scene or After
// Effects. Values are those at the playhead (CameraRigs.rig()); every
// change is one undo step (Ctrl+Z). A value with its stopwatch on is keyed:
// changing it keys it at the playhead, as in After Effects; its keys show
// in the Timeline and the Graph Editor. A rig made of layers reaches After
// Effects with the main Commit, like any other edit (docs/decisions/0002,
// D1). Only a Path rig (not made of layers yet) still uses Write Keys.
Column {
    id: root

    required property SceneViewModel sceneModel
    readonly property ViewportController view: sceneModel.view
    readonly property CameraRigs rigs: view.rigs
    readonly property string rigId: rigs.selectedRig

    property var rig: ({})
    property var path: ({})
    // Keyed state of each animatable value: {id: {used, animated, keyAtTime, keyCount, ...}}.
    property var params: ({})
    readonly property string mode: rig.mode || ""
    readonly property bool isPath: mode === "path"
    readonly property bool lookingThrough: view.activeRig === rigId && rigId.length > 0
    readonly property int pointIndex: rigs.editedPath === rigId ? rigs.editedPoint : -1
    readonly property var point: (path.points && pointIndex >= 0 && pointIndex < path.points.length)
                                 ? path.points[pointIndex] : null
    // Where Write Keys takes the rig: a new two-node camera, or one of the comp's.
    readonly property var aeTargets: [{ name: qsTr("New camera"), layerId: 0 }]
        .concat(view.cameraChoices.filter(c => c.kind === "ae" && c.layerId > 0))

    readonly property real labelWidth: 74
    readonly property real keyWidth: 16   // the stopwatch column
    readonly property real navWidth: 46   // previous key, key at the playhead, next key

    // What the last action did or why it was refused (UI state only).
    property string note
    property bool noteIsWarning: false

    function refresh() {
        if (root.rigId.length === 0) {
            root.rig = ({})
            root.path = ({})
            root.params = ({})
            return
        }
        const r = root.rigs.rig(root.rigId)
        root.rig = r
        const map = {}
        for (const p of (r.params || []))
            map[p.id] = p
        root.params = map
        root.path = r.mode === "path" ? root.rigs.path(root.rigId) : ({})
    }
    function report(why) {
        root.note = why
        root.noteIsWarning = why.length > 0
    }
    function tell(text, warning) {
        root.note = text
        root.noteIsWarning = warning
    }
    function set(field, value) {
        root.report(root.rigs.setRigValue(root.rigId, field, value))
    }
    // Path values by name, point values as "p.<name>".
    function setPath(field, value) {
        if (field.startsWith("p."))
            root.report(root.rigs.setPointValue(root.rigId, root.pointIndex, field.substring(2), value))
        else
            root.report(root.rigs.setPathValue(root.rigId, field, value))
    }
    // A rig value by setRigValue() field name (NaN when unknown).
    function valueOf(field) {
        const r = root.rig
        const vector = { positionX: ["position", 0], positionY: ["position", 1], positionZ: ["position", 2],
                         targetPointX: ["targetPoint", 0], targetPointY: ["targetPoint", 1], targetPointZ: ["targetPoint", 2] }
        if (vector[field])
            return r[vector[field][0]] ? r[vector[field][0]][vector[field][1]] : NaN
        return r[field] !== undefined ? r[field] : NaN
    }
    function pathValueOf(field) {
        const vectors = { X: 0, Y: 1, Z: 2 }
        const isPoint = field.startsWith("p.")
        const name = isPoint ? field.substring(2) : field
        const source = isPoint ? root.point : root.path
        if (!source)
            return NaN
        const axis = vectors[name.charAt(name.length - 1)]
        const base = name.substring(0, name.length - 1)
        const vectorNames = { position: "position", target: "target", "in": "inTangent", out: "outTangent" }
        if (axis !== undefined && vectorNames[base] !== undefined) {
            const v = source[vectorNames[base]]
            return v ? v[axis] : NaN
        }
        return source[name] !== undefined ? source[name] : NaN
    }
    function paramInfo(id) { return root.params[id] || ({ used: false, animated: false, keyAtTime: false, keyCount: 0 }) }
    // Looks through the rig and plays it from where its animation starts.
    function preview() {
        if (root.sceneModel.playing && root.lookingThrough) {
            root.sceneModel.playing = false
            return
        }
        root.view.switchTo("rig:" + root.rigId)
        const info = root.view.rigWriteInfo(root.rigId)
        root.sceneModel.setTime(info.kind === "static" ? 0 : (info.first || 0))
        root.sceneModel.playing = true
    }
    // Write Keys: a path as one key per point; other animation only after
    // the user agrees to one linear key per frame.
    function writeKeys(bake) {
        const target = root.aeTargets[aeTargetBox.currentIndex]
        const r = root.view.writeRigToAeCamera(root.rigId, target.layerId, root.rig.name || "", replaceBox.checked, bake)
        if (r.needsBake && !bake) {
            bakeDialog.text = r.message
            bakeDialog.open()
            return
        }
        root.tell(r.message, !r.ok)
    }

    onRigIdChanged: {
        root.note = ""
        refresh()
    }
    Connections {
        target: root.rigs
        function onRigChanged(id) { if (id === root.rigId) root.refresh() }
        function onPathChanged(id) { if (id === root.rigId) root.refresh() }
        function onRigsChanged() { root.refresh() }
        function onEditedPathChanged() { root.refresh() }
        function onTargetChoicesChanged() { root.refresh() }
    }
    Connections {
        target: root.sceneModel
        function onSceneChanged() { root.refresh() } // frames, default zoom, targets
    }
    Component.onCompleted: refresh()

    spacing: 3

    component SectionTitle: Column {
        id: sectionTitle
        property string text
        width: root.width
        spacing: 0
        topPadding: Theme.spacingXs
        Rectangle {
            width: parent.width
            height: 1
            color: Theme.divider
        }
        Text {
            topPadding: Theme.spacingXs
            bottomPadding: Theme.spacingXxs
            text: sectionTitle.text
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            font.weight: Font.DemiBold
            font.capitalization: Font.AllUppercase
            font.letterSpacing: 0.7
        }
    }

    // A value of the rig: stopwatch, label, one to three numbers and a unit,
    // then the previous key, the key at the playhead and the next key.
    // Without `param` (not animatable) the key controls stay empty.
    component ParamRow: Item {
        id: paramRow
        property string label
        property string param             // camera::rigParams() id, or "" when not animatable
        property var fields: []           // setRigValue() field names
        property int decimals: 1
        property real step: 1
        property string unit
        property real minimum: -Infinity
        property real maximum: Infinity
        property string toolTip
        readonly property var info: root.paramInfo(paramRow.param)
        readonly property bool keyed: paramRow.param.length > 0 && !!paramRow.info.animated
        readonly property real unitWidth: 18
        width: root.width
        height: 24

        // Stopwatch: keys this value (or removes its keys).
        Item {
            id: watch
            width: root.keyWidth
            height: parent.height
            visible: paramRow.param.length > 0
            Icon {
                anchors.centerIn: parent
                name: "stopwatch"
                size: 14
                color: paramRow.keyed ? Theme.keyframeAnimated
                     : watchMouse.containsMouse ? Theme.textPrimary : Theme.textDisabled
            }
            MouseArea {
                id: watchMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.report(root.rigs.setRigAnimated(root.rigId, paramRow.param, !paramRow.keyed))
                ToolTip.visible: containsMouse
                ToolTip.delay: 500
                ToolTip.text: paramRow.keyed
                              ? qsTr("Stop animating %1: its %n key(s) go and it keeps its value at the playhead (Ctrl+Z brings them back)",
                                     "", paramRow.info.keyCount || 0).arg(paramRow.label)
                              : qsTr("Animate %1: keys it at the playhead; changing it at other times keys it there").arg(paramRow.label)
            }
        }
        Text {
            id: rowLabel
            x: root.keyWidth + 2
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth - 2
            text: paramRow.label
            elide: Text.ElideRight
            color: paramRow.keyed ? Theme.textPrimary : Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            MouseArea {
                id: labelMouse
                anchors.fill: parent
                hoverEnabled: paramRow.toolTip.length > 0
                acceptedButtons: Qt.NoButton
            }
            ToolTip.visible: labelMouse.containsMouse
            ToolTip.delay: 600
            ToolTip.text: paramRow.toolTip
        }
        Row {
            x: root.keyWidth + root.labelWidth
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingXxs
            Repeater {
                model: paramRow.fields
                delegate: NumberField {
                    required property string modelData
                    anchors.verticalCenter: parent.verticalCenter
                    width: (root.width - root.keyWidth - root.labelWidth - paramRow.unitWidth - root.navWidth
                            - Theme.spacingXxs * (paramRow.fields.length + 1)) / Math.max(1, paramRow.fields.length)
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
        KeyNav {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: paramRow.keyed
            param: paramRow.param
            label: paramRow.label
            keyAtTime: !!paramRow.info.keyAtTime
        }
    }

    // A key-navigation arrow of KeyNav.
    component KeyArrow: Text {
        id: arrow
        property int direction
        property string param
        property string label
        width: 14
        height: 20
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        text: direction < 0 ? "\u25C2" : "\u25B8"
        color: arrowMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
        font.pixelSize: Theme.fontSizeMd
        MouseArea {
            id: arrowMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: root.rigs.goToRigKey(root.rigId, arrow.param, arrow.direction)
        }
        ToolTip.visible: arrowMouse.containsMouse
        ToolTip.delay: 600
        ToolTip.text: arrow.direction < 0 ? qsTr("Previous key of %1").arg(arrow.label)
                                          : qsTr("Next key of %1").arg(arrow.label)
    }

    // As in After Effects: go to the previous key, add or remove the key at
    // the playhead, go to the next key.
    component KeyNav: Row {
        id: nav
        property string param
        property string label
        property bool keyAtTime
        width: root.navWidth
        spacing: 0
        KeyArrow { direction: -1; param: nav.param; label: nav.label }
        Item {
            width: 18
            height: 20
            Rectangle {
                anchors.centerIn: parent
                width: 9
                height: 9
                rotation: 45
                color: nav.keyAtTime ? Theme.keyframeAnimated : "transparent"
                border.width: 1
                border.color: diamondMouse.containsMouse ? Theme.textPrimary
                            : nav.keyAtTime ? Theme.keyframeAnimated : Theme.textSecondary
            }
            MouseArea {
                id: diamondMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.report(root.rigs.toggleRigKey(root.rigId, nav.param))
                ToolTip.visible: containsMouse
                ToolTip.delay: 500
                ToolTip.text: nav.keyAtTime ? qsTr("Remove the key of %1 at the playhead").arg(nav.label)
                                            : qsTr("Key %1 at the playhead").arg(nav.label)
            }
        }
        KeyArrow { direction: 1; param: nav.param; label: nav.label }
    }

    // A path value (not keyed: the path's own points are its keys).
    component PathRow: Row {
        id: pathRow
        property string label
        property var fields: []
        property int decimals: 1
        property real step: 1
        property string unit
        property real minimum: -Infinity
        property real maximum: Infinity
        readonly property real unitWidth: 18
        x: root.keyWidth
        spacing: Theme.spacingXxs
        height: 24
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth
            text: pathRow.label
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        Repeater {
            model: pathRow.fields
            delegate: NumberField {
                required property string modelData
                anchors.verticalCenter: parent.verticalCenter
                width: (root.width - root.keyWidth - root.labelWidth - pathRow.unitWidth - root.navWidth
                        - Theme.spacingXxs * (pathRow.fields.length + 1)) / Math.max(1, pathRow.fields.length)
                value: root.pathValueOf(modelData)
                decimals: pathRow.decimals
                step: pathRow.step
                minimum: pathRow.minimum
                maximum: pathRow.maximum
                onCommitted: v => root.setPath(modelData, v)
                onScrubbed: d => root.setPath(modelData, startValue + d)
                onScrubFinished: d => root.setPath(modelData, startValue + d)
                onScrubCanceled: root.setPath(modelData, startValue)
                onScrubStarted: startValue = value
                property real startValue: 0
            }
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: pathRow.unitWidth
            text: pathRow.unit
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
        }
    }

    // A label and a ComboBox of {value, label} choices.
    component ChoiceRow: Row {
        id: choiceRow
        property string label
        property var choices: []
        property string current
        property string toolTip
        signal chosen(string value)
        x: root.keyWidth
        spacing: Theme.spacingXxs
        height: 24
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth
            text: choiceRow.label
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        ComboBox {
            anchors.verticalCenter: parent.verticalCenter
            width: root.width - root.keyWidth - root.labelWidth - Theme.spacingXxs
            height: 24
            model: choiceRow.choices
            textRole: "label"
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            currentIndex: choiceRow.choices.findIndex(c => c.value === choiceRow.current)
            onActivated: index => choiceRow.chosen(choiceRow.choices[index].value)
            ToolTip.visible: hovered && choiceRow.toolTip.length > 0
            ToolTip.delay: 600
            ToolTip.text: choiceRow.toolTip
        }
    }
    component Check: CheckBox {
        x: root.keyWidth
        height: 24
        padding: 0
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }
    component Hint: Text {
        width: root.width
        wrapMode: Text.Wrap
        color: Theme.textDisabled
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
    }

    // --- Name and what can be done with the rig -------------------------------
    Row {
        width: parent.width
        spacing: Theme.spacingXs
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: root.isPath ? "path" : "rig"
            color: root.isPath ? Theme.cameraPath : Theme.cameraRig
        }
        TextField {
            id: nameField
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 16 - 4 * 26 - Theme.spacingXs * 5
            text: root.rig.name || ""
            selectByMouse: true
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeLg
            font.weight: Font.DemiBold
            background: Rectangle {
                radius: Theme.radiusSm
                color: nameField.activeFocus ? Theme.surfaceSunken : nameField.hovered ? Theme.surfaceRaised : "transparent"
                border.width: nameField.activeFocus ? 1 : 0
                border.color: Theme.accent
            }
            onEditingFinished: {
                if (text !== root.rig.name)
                    root.report(root.rigs.renameRig(root.rigId, text))
                text = Qt.binding(() => root.rig.name || "")
            }
            onAccepted: focus = false
            Keys.onEscapePressed: {
                text = Qt.binding(() => root.rig.name || "")
                focus = false
            }
        }
        ToolbarButton {
            iconName: "camera"
            checked: root.lookingThrough
            toolTipText: root.lookingThrough ? qsTr("Stop looking through the rig (free view; the rig stays)")
                                             : qsTr("Look through the rig at the playhead")
            onClicked: root.lookingThrough ? root.view.freeView() : root.view.switchTo("rig:" + root.rigId)
        }
        ToolbarButton {
            iconName: "duplicate"
            toolTipText: qsTr("Duplicate this rig, with its keys and path")
            onClicked: {
                const id = root.rigs.duplicateRig(root.rigId)
                if (id.length > 0)
                    root.rigs.selectedRig = id
            }
        }
        ToolbarButton {
            iconName: "discard"
            toolTipText: qsTr("Delete this rig (Ctrl+Z brings it back)")
            onClicked: root.rigs.deleteRig(root.rigId)
        }
        ToolbarButton {
            iconName: "close"
            toolTipText: qsTr("Close: the Inspector shows the layer selection again (the rig stays)")
            onClicked: root.rigs.selectedRig = ""
        }
    }
    Text {
        width: parent.width
        text: qsTr("RAF 3D camera rig \u00b7 %1").arg(root.isPath ? qsTr("motion path")
                                                           : root.mode === "orbit" ? qsTr("orbit")
                                                           : root.mode === "advanced" ? qsTr("advanced") : qsTr("free"))
              + (root.rig.animated ? qsTr(" \u00b7 animated") : "")
        color: Theme.textSecondary
        elide: Text.ElideRight
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }

    // What the last action did, or why it was refused.
    Rectangle {
        width: parent.width
        visible: root.note.length > 0
        implicitHeight: noteText.implicitHeight + Theme.spacingSm * 2
        radius: Theme.radiusSm
        color: Theme.surfaceRaised
        border.width: 1
        border.color: root.noteIsWarning ? Theme.warning : Theme.success
        Text {
            id: noteText
            x: Theme.spacingSm
            y: Theme.spacingSm
            width: parent.width - Theme.spacingSm * 2 - 14
            text: root.note
            wrapMode: Text.Wrap
            color: root.noteIsWarning ? Theme.warning : Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        Icon {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 5
            name: "close"
            size: 12
            MouseArea {
                anchors.fill: parent
                anchors.margins: -4
                onClicked: root.note = ""
            }
        }
    }

    // --- Mode -------------------------------------------------------------
    Row {
        spacing: Theme.spacingXxs
        topPadding: Theme.spacingXs
        Repeater {
            model: [
                { mode: "free", label: qsTr("Free"),
                  tip: qsTr("Free: a camera you carry anywhere and turn by pan, tilt and roll; it can look at its target") },
                { mode: "orbit", label: qsTr("Orbit"),
                  tip: qsTr("Orbit: circles its target at a distance, always looking at it") },
                { mode: "advanced", label: qsTr("Advanced"),
                  tip: qsTr("Advanced: a crane around its target, with truck and pedestal offsets and a head that turns away") },
                { mode: "path", label: qsTr("Motion Path"),
                  tip: qsTr("Motion path: the camera follows a 3D spline with editable points and handles, timed on the timeline") }
            ]
            delegate: ToolbarButton {
                required property var modelData
                text: modelData.label
                checked: root.mode === modelData.mode
                toolTipText: modelData.tip + qsTr(". Changing mode keeps the view; keys stay.")
                onClicked: root.report(root.rigs.setRigMode(root.rigId, modelData.mode))
            }
        }
    }

    // --- Animation preset: a motion path from where the rig is -----------------
    SectionTitle { text: qsTr("Animation preset") }
    Row {
        x: root.keyWidth
        width: root.width - root.keyWidth
        spacing: Theme.spacingXxs
        ComboBox {
            id: presetBox
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - amountField.width - durationField.width - applyPresetButton.width - Theme.spacingXxs * 3
            height: 24
            model: root.rigs.pathPresets
            textRole: "name"
            valueRole: "id"
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            currentIndex: Math.max(0, root.rigs.pathPresets.findIndex(p => p.id === root.path.preset))
            onActivated: amountField.value = root.rigs.rigPresetAmount(root.rigId, currentValue)
        }
        NumberField {
            id: amountField
            anchors.verticalCenter: parent.verticalCenter
            width: 46
            decimals: 0
            step: presetBox.currentValue === "orbit" ? 1 : 5
            value: root.rigs.rigPresetAmount(root.rigId, presetBox.currentValue || "dollyIn")
            onCommitted: v => value = v
            onScrubbed: d => value = startValue + d
            onScrubFinished: d => value = startValue + d
            onScrubStarted: startValue = value
            property real startValue: 0
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: presetBox.currentIndex >= 0 && presetBox.currentIndex < root.rigs.pathPresets.length
                          ? root.rigs.pathPresets[presetBox.currentIndex].amountLabel : ""
        }
        NumberField {
            id: durationField
            anchors.verticalCenter: parent.verticalCenter
            width: 40
            decimals: 1
            step: 0.1
            minimum: 0.1
            value: root.isPath && root.path.duration > 0 ? root.path.duration : 5
            onCommitted: v => value = Math.max(0.1, v)
            onScrubbed: d => value = Math.max(0.1, startValue + d)
            onScrubFinished: d => value = Math.max(0.1, startValue + d)
            onScrubStarted: startValue = value
            property real startValue: 0
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("Duration (seconds)")
        }
        ToolbarButton {
            id: applyPresetButton
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Apply")
            toolTipText: root.isPath
                         ? qsTr("Replace the path with the preset's, from where it starts (Ctrl+Z undoes it). Preview plays it.")
                         : qsTr("Give the rig this motion path from where it is at the playhead: it becomes a Motion Path rig "
                                + "(Ctrl+Z undoes it). Preview plays it; nothing reaches After Effects.")
            onClicked: {
                const why = root.rigs.applyRigPreset(root.rigId, presetBox.currentValue, amountField.value, durationField.value)
                if (why.length > 0)
                    root.report(why)
                else
                    root.tell(qsTr("Preset applied: Preview plays it. Nothing reaches After Effects until Write Keys and Commit."), false)
            }
        }
    }
    Row {
        x: root.keyWidth
        spacing: Theme.spacingXs
        ToolbarButton {
            text: root.sceneModel.playing && root.lookingThrough ? qsTr("Stop") : qsTr("Preview")
            iconName: root.sceneModel.playing && root.lookingThrough ? "pause" : "play"
            primary: true
            toolTipText: qsTr("Look through the rig and play its animation from the start (Space plays and pauses). "
                              + "Nothing reaches After Effects.")
            onClicked: root.preview()
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.isPath
            text: qsTr("%1 px \u00b7 %2 points").arg(Math.round(root.path.length || 0))
                                                .arg(root.path.points ? root.path.points.length : 0)
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
        }
    }

    // --- Target (free, orbit, advanced) ------------------------------------
    SectionTitle {
        visible: !root.isPath
        text: qsTr("Target")
    }
    Row {
        visible: !root.isPath
        x: root.keyWidth
        width: root.width - root.keyWidth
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
            onActivated: index => root.report(root.rigs.setRigTarget(root.rigId, root.rigs.targetChoices[index].layerId))
        }
        ToolbarButton {
            anchors.verticalCenter: parent.verticalCenter
            iconName: "target"
            enabled: root.lookingThrough
            toolTipText: qsTr("Aim at the selected layer, following it as it moves (while looking through the rig)")
            onClicked: root.report(root.view.aimRigAtSelection())
        }
    }
    Hint {
        visible: !root.isPath && !!root.rig.targetMissing
        text: qsTr("The target layer is not in this comp: its offset is used as a fixed point.")
        color: Theme.warning
    }
    Check {
        visible: root.mode === "free"
        text: qsTr("Look at the target")
        checked: !!root.rig.lookAt
        onToggled: root.set("lookAt", checked)
    }
    ParamRow {
        visible: !root.isPath && (root.mode !== "free" || !!root.rig.lookAt)
        label: (root.rig.targetLayerId || 0) !== 0 ? qsTr("Offset") : qsTr("Point")
        param: "targetPoint"
        fields: ["targetPointX", "targetPointY", "targetPointZ"]
        unit: qsTr("px")
    }

    // --- Camera / boom ------------------------------------------------------
    SectionTitle {
        visible: !root.isPath
        text: root.mode === "free" ? qsTr("Camera") : qsTr("Boom")
    }
    ParamRow {
        visible: root.mode === "free"
        label: qsTr("Position")
        param: "position"
        fields: ["positionX", "positionY", "positionZ"]
        unit: qsTr("px")
    }
    ParamRow {
        visible: root.mode === "free" && !root.rig.lookAt
        label: qsTr("Pan")
        param: "pan"
        fields: ["pan"]
        unit: "\u00b0"
    }
    ParamRow {
        visible: root.mode === "free" && !root.rig.lookAt
        label: qsTr("Tilt")
        param: "tilt"
        fields: ["tilt"]
        unit: "\u00b0"
        minimum: -89.9
        maximum: 89.9
    }
    ParamRow {
        visible: root.mode === "orbit" || root.mode === "advanced"
        label: qsTr("Azimuth")
        param: "azimuth"
        fields: ["azimuth"]
        unit: "\u00b0"
        toolTip: qsTr("Orbit: the angle around the target")
    }
    ParamRow {
        visible: root.mode === "orbit" || root.mode === "advanced"
        label: qsTr("Elevation")
        param: "elevation"
        fields: ["elevation"]
        unit: "\u00b0"
        minimum: -89.9
        maximum: 89.9
        toolTip: qsTr("Orbit: the angle above the target")
    }
    ParamRow {
        visible: root.mode === "orbit" || root.mode === "advanced"
        label: qsTr("Distance")
        param: "distance"
        fields: ["distance"]
        unit: qsTr("px")
        step: 5
        minimum: 1
    }
    ParamRow {
        visible: root.mode === "advanced"
        label: qsTr("Truck")
        param: "truck"
        fields: ["truck"]
        unit: qsTr("px")
    }
    ParamRow {
        visible: root.mode === "advanced"
        label: qsTr("Pedestal")
        param: "pedestal"
        fields: ["pedestal"]
        unit: qsTr("px")
    }
    ParamRow {
        visible: root.mode === "advanced"
        label: qsTr("Head pan")
        param: "headPan"
        fields: ["headPan"]
        unit: "\u00b0"
    }
    ParamRow {
        visible: root.mode === "advanced"
        label: qsTr("Head tilt")
        param: "headTilt"
        fields: ["headTilt"]
        unit: "\u00b0"
        minimum: -89.9
        maximum: 89.9
    }
    ParamRow {
        visible: !root.isPath
        label: qsTr("Roll")
        param: "roll"
        fields: ["roll"]
        unit: "\u00b0"
    }
    ParamRow {
        visible: root.mode === "free"
        label: qsTr("Fly step")
        fields: ["flyStep"]
        unit: qsTr("px")
        minimum: 0.01
        toolTip: qsTr("How far the arrow keys and the wheel fly the camera")
    }

    // --- Motion path (Path rigs) ----------------------------------------------
    SectionTitle {
        visible: root.isPath
        text: qsTr("Motion path")
    }
    ParamRow {
        visible: root.isPath
        label: qsTr("Progress")
        param: "progress"
        fields: ["progress"]
        unit: "%"
        minimum: 0
        maximum: 100
        toolTip: qsTr("Where the camera is along the path. Without keys the camera follows the path's own timing; "
                      + "with keys (stopwatch) it is where Progress says, so you can hold, reverse or retime it.")
    }
    Row {
        visible: root.isPath
        x: root.keyWidth
        spacing: Theme.spacingXs
        height: 24
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth
            text: qsTr("Span")
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.sceneModel.timecodeAt(root.path.start || 0) + " \u2013 "
                  + root.sceneModel.timecodeAt(root.path.end || 0)
            color: Theme.textPrimary
            font.family: Theme.monoFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }
    PathRow {
        visible: root.isPath
        label: qsTr("Start")
        fields: ["start"]
        unit: qsTr("s")
        decimals: 2
        step: 0.04
        minimum: 0
    }
    PathRow {
        visible: root.isPath
        label: qsTr("Duration")
        fields: ["duration"]
        unit: qsTr("s")
        decimals: 2
        step: 0.04
        minimum: 0.04
    }
    ChoiceRow {
        visible: root.isPath
        label: qsTr("Speed")
        choices: [{ value: "constantSpeed", label: qsTr("Constant speed") },
                  { value: "manual", label: qsTr("Point times") }]
        current: root.path.timing || ""
        toolTip: qsTr("Constant speed: the points' times follow from the path's length. Point times: each "
                      + "point's own time (dragging its key in the timeline sets it).")
        onChosen: v => root.setPath("timing", v)
    }
    PathRow {
        visible: root.isPath
        label: qsTr("Ease out")
        fields: ["easeOut"]
        unit: "%"
        minimum: 0
        maximum: 90
    }
    PathRow {
        visible: root.isPath
        label: qsTr("Ease in")
        fields: ["easeIn"]
        unit: "%"
        minimum: 0
        maximum: 90
    }
    ChoiceRow {
        visible: root.isPath
        label: qsTr("Looks at")
        choices: [{ value: "target", label: qsTr("One target") },
                  { value: "perPoint", label: qsTr("Each point's target") },
                  { value: "alongPath", label: qsTr("Along the path") }]
        current: root.path.aim || ""
        onChosen: v => root.setPath("aim", v)
    }
    PathRow {
        visible: root.isPath && root.path.aim === "target"
        label: qsTr("Target")
        fields: ["targetX", "targetY", "targetZ"]
        unit: qsTr("px")
    }
    PathRow {
        visible: root.isPath && root.path.aim === "alongPath"
        label: qsTr("Look ahead")
        fields: ["lookAhead"]
        unit: qsTr("px")
        step: 5
        minimum: 1
    }
    PathRow {
        visible: root.isPath && !root.path.animateZoom
        label: qsTr("Zoom")
        fields: ["zoom"]
        unit: qsTr("px")
        step: 5
        minimum: 1
    }
    Check {
        visible: root.isPath
        text: qsTr("Zoom per point (Zoom keys)")
        checked: !!root.path.animateZoom
        onToggled: root.setPath("animateZoom", checked)
    }
    Check {
        visible: root.isPath
        text: qsTr("Roll per point (Z Rotation keys)")
        checked: !!root.path.animateRoll
        onToggled: root.setPath("animateRoll", checked)
    }

    // The spline's points: select one in the viewport or step through them.
    SectionTitle {
        visible: root.isPath
        text: root.point ? qsTr("Point %1 of %2").arg(root.pointIndex + 1).arg(root.path.points.length)
                         : qsTr("Points (%1)").arg(root.path.points ? root.path.points.length : 0)
    }
    Row {
        visible: root.isPath
        x: root.keyWidth
        spacing: Theme.spacingXs
        ToolbarButton {
            iconName: "stepBack"
            enabled: !!root.path.points && root.path.points.length > 0
            toolTipText: qsTr("Previous point")
            onClicked: root.rigs.editedPoint = Math.max(0, root.pointIndex - 1)
        }
        ToolbarButton {
            iconName: "stepForward"
            enabled: !!root.path.points && root.path.points.length > 0
            toolTipText: qsTr("Next point")
            onClicked: root.rigs.editedPoint = Math.min(root.path.points.length - 1, root.pointIndex + 1)
        }
        ToolbarButton {
            iconName: "plus"
            toolTipText: root.point && root.pointIndex > 0 ? qsTr("Add a point half way before this one")
                                                           : qsTr("Add a point after the last")
            onClicked: root.report(root.rigs.insertPoint(root.rigId, root.point && root.pointIndex > 0
                                                                     ? root.pointIndex : root.path.points.length))
        }
        ToolbarButton {
            iconName: "discard"
            enabled: !!root.point && root.path.points.length > 2
            toolTipText: qsTr("Delete this point")
            onClicked: root.report(root.rigs.deletePoint(root.rigId, root.pointIndex))
        }
        ToolbarButton {
            text: qsTr("Go to")
            enabled: !!root.point
            toolTipText: qsTr("Move the playhead to this point's time")
            onClicked: root.sceneModel.setTime(root.point.absoluteTime)
        }
    }
    Hint {
        visible: root.isPath && !root.point
        text: qsTr("Click a point in the viewport (or step through them) to edit it; drag points, handles and "
                   + "targets there (Ctrl+drag breaks a handle pair).")
    }
    PathRow {
        visible: root.isPath && !!root.point
        label: qsTr("Position")
        fields: ["p.positionX", "p.positionY", "p.positionZ"]
        unit: qsTr("px")
    }
    PathRow {
        visible: root.isPath && !!root.point && root.pointIndex > 0
        label: qsTr("Time")
        fields: ["p.time"]
        unit: qsTr("s")
        decimals: 2
        step: 0.04
        minimum: 0
    }
    ChoiceRow {
        visible: root.isPath && !!root.point
        label: qsTr("Tangents")
        choices: [{ value: "auto", label: qsTr("Smooth (auto)") },
                  { value: "manual", label: qsTr("Handles") },
                  { value: "corner", label: qsTr("Corner") }]
        current: root.point ? root.point.tangents : ""
        toolTip: qsTr("Drag a handle in the viewport to set it; Ctrl+drag moves it without its partner.")
        onChosen: v => root.setPath("p.tangents", v)
    }
    PathRow {
        visible: root.isPath && !!root.point && root.point.tangents === "manual" && root.pointIndex > 0
        label: qsTr("In handle")
        fields: ["p.inX", "p.inY", "p.inZ"]
        unit: qsTr("px")
    }
    PathRow {
        visible: root.isPath && !!root.point && root.point.tangents === "manual"
                 && root.pointIndex < (root.path.points ? root.path.points.length - 1 : 0)
        label: qsTr("Out handle")
        fields: ["p.outX", "p.outY", "p.outZ"]
        unit: qsTr("px")
    }
    PathRow {
        visible: root.isPath && !!root.point && root.path.aim === "perPoint"
        label: qsTr("Target")
        fields: ["p.targetX", "p.targetY", "p.targetZ"]
        unit: qsTr("px")
    }
    PathRow {
        visible: root.isPath && !!root.point && !!root.path.animateZoom
        label: qsTr("Zoom")
        fields: ["p.zoom"]
        unit: qsTr("px")
        step: 5
        minimum: 1
    }
    PathRow {
        visible: root.isPath && !!root.point && !!root.path.animateRoll
        label: qsTr("Roll")
        fields: ["p.roll"]
        unit: "\u00b0"
    }

    // --- Lens, as After Effects' Camera Options ---------------------------------
    SectionTitle { text: qsTr("Lens") }
    ParamRow {
        visible: !root.isPath
        label: qsTr("Zoom")
        param: "zoom"
        fields: ["zoom"]
        unit: qsTr("px")
        step: 5
        minimum: 1
    }
    ParamRow {
        visible: !root.isPath
        label: qsTr("Angle of view")
        fields: ["angleOfView"]
        unit: "\u00b0"
        decimals: 2
        step: 0.1
        minimum: 0.01
        maximum: 179.9
        toolTip: qsTr("Horizontal, as After Effects shows it: another way to set Zoom (keyed with Zoom)")
    }
    ParamRow {
        visible: !root.isPath
        label: qsTr("Focal length")
        fields: ["focalLength"]
        unit: qsTr("mm")
        decimals: 2
        step: 0.2
        minimum: 0.01
        toolTip: qsTr("After Effects' 36 mm film: another way to set Zoom (keyed with Zoom)")
    }
    Check {
        text: qsTr("Depth of field")
        checked: !!root.rig.depthOfField
        onToggled: root.set("depthOfField", checked)
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Written to the After Effects camera's Depth of Field, Focus Distance and Aperture "
                           + "(the viewport does not blur)")
    }
    ParamRow {
        visible: !!root.rig.depthOfField
        label: qsTr("Focus dist.")
        param: "focusDistance"
        fields: ["focusDistance"]
        unit: qsTr("px")
        step: 5
        minimum: 1
        toolTip: qsTr("Focus Distance, in pixels from the camera")
    }
    ParamRow {
        visible: !!root.rig.depthOfField
        label: qsTr("Aperture")
        param: "aperture"
        fields: ["aperture"]
        unit: qsTr("px")
        step: 0.5
        minimum: 0
    }

    // --- After Effects ---------------------------------------------------------------
    SectionTitle { text: qsTr("After Effects") }
    Hint {
        visible: !!root.rig.native
        text: root.sceneModel.commitCount > 0
              ? qsTr("Every change to this rig is pending: Commit writes the rig's layers, values and keys to After "
                     + "Effects as one undo step.")
              : qsTr("This rig is in After Effects. Changes are pending until Commit.")
    }
    Row {
        visible: !root.rig.native
        x: root.keyWidth
        width: root.width - root.keyWidth
        spacing: Theme.spacingXs
        ComboBox {
            id: aeTargetBox
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - writeButton.width - applyButton.width - Theme.spacingXs * 2
            height: 24
            model: root.aeTargets
            textRole: "name"
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        ToolbarButton {
            id: writeButton
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Write Keys")
            primary: true
            enabled: aeTargetBox.currentIndex >= 0 && aeTargetBox.currentIndex < root.aeTargets.length
                     && (root.isPath || !!root.rig.animated)
            toolTipText: root.isPath && !(root.params.progress && root.params.progress.animated)
                         ? qsTr("Key the path on the camera: one Position and Point of Interest key per point, with the "
                                + "path's handles and timing, so After Effects plays exactly the preview. Pending: "
                                + "Commit writes them; Ctrl+Z undoes them.")
                         : qsTr("Key the rig's animation on the camera as one linear key per frame over its keys (you "
                                + "are asked first). Pending: Commit writes them; Ctrl+Z undoes them.")
            onClicked: root.writeKeys(false)
        }
        ToolbarButton {
            id: applyButton
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Apply")
            enabled: aeTargetBox.currentIndex > 0 && aeTargetBox.currentIndex < root.aeTargets.length
            toolTipText: qsTr("Set this After Effects camera to what the rig sees at the playhead: Position, Point of "
                              + "Interest, X/Y/Z Rotation and Zoom, as pending edits (keyed at the playhead where the "
                              + "camera is keyed). Commit writes them; Ctrl+Z undoes them.")
            onClicked: {
                const r = root.view.applyRigToAeCamera(root.rigId, root.aeTargets[aeTargetBox.currentIndex].layerId)
                root.tell(r.message, !r.ok)
            }
        }
    }
    Check {
        id: replaceBox
        visible: !root.rig.native
        text: qsTr("Replace keys in the rig's range")
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: qsTr("Off: a camera with keys in the range is refused, so its animation is never lost by "
                           + "accident. Keys outside the range always stay.")
    }

    Hint {
        topPadding: Theme.spacingXs
        text: (root.isPath ? qsTr("Drag points, handles and targets in the viewport. ")
               : root.mode === "free"
               ? (root.rig.lookAt ? qsTr("Alt+drag circles the target \u00b7 Middle-drag moves \u00b7 Wheel closer or farther. ")
                                  : qsTr("Alt+drag looks around \u00b7 Middle-drag moves \u00b7 Wheel flies forward. "))
               : root.mode === "orbit"
               ? qsTr("Alt+drag circles the target \u00b7 Middle-drag moves the target \u00b7 Wheel changes the distance. ")
               : qsTr("Alt+drag swings the boom \u00b7 Ctrl+Alt+drag turns the head \u00b7 Middle-drag trucks and pedestals. "))
              + qsTr("While looking through it, steering a keyed value keys it at the playhead. Keys: Timeline "
                     + "(twirl the rig open), F9 eases them, Shift+F3 opens the Graph Editor.")
    }

    // Writing a non-path animation flattens its eases into per-frame keys:
    // asked first, every time.
    Dialog {
        id: bakeDialog
        property alias text: bakeText.text
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent ? parent.width - 40 : 420)
        modal: true
        title: qsTr("Write one key per frame?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        Text {
            id: bakeText
            width: bakeDialog.availableWidth
            wrapMode: Text.Wrap
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
        }
        onAccepted: root.writeKeys(true)
    }
}
