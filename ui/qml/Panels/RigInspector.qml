import QtQuick
import QtQuick.Controls

// The selected camera rig (CameraRigs.selectedRig) in the Inspector: its
// mode (Free, Orbit, Advanced or a Motion Path), target, values, lens and
// depth of field, an animation preset, the path's spline, and the way to
// After Effects.
//
// A rig is SpatialAe's own camera: inside SpatialAe it always lives as a single
// unified rig layer (Scene panel + Timeline) with all its controls and
// keyframes directly on that layer. Values are those at the playhead
// (CameraRigs.rig()); every change is one undo step (Ctrl+Z). A value with
// its stopwatch on is keyed: changing it keys it at the playhead, as in After
// Effects; its keys show in the Timeline and the Graph Editor. Only when
// committing to After Effects does the unified rig layer compile/expand into
// the actual After Effects null hierarchy and camera.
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
    // Where Apply matches a rig's current pose onto an existing AE camera.
    readonly property var aeTargets: view.cameraChoices.filter(c => c.kind === "ae" && c.layerId > 0)

    // Throttled scrub state so low-end PCs never stutter while dragging numbers.
    property string pendingScrubField: ""
    property var pendingScrubValue: undefined
    Timer {
        id: scrubThrottle
        interval: 33
        onTriggered: {
            if (root.pendingScrubField.length > 0 && root.pendingScrubValue !== undefined) {
                const f = root.pendingScrubField
                const v = root.pendingScrubValue
                root.pendingScrubField = ""
                root.pendingScrubValue = undefined
                root.set(f, v)
            }
        }
    }
    function setThrottled(field, value) {
        root.pendingScrubField = field
        root.pendingScrubValue = value
        if (!scrubThrottle.running)
            scrubThrottle.start()
    }
    function flushScrub(field, value) {
        scrubThrottle.stop()
        root.pendingScrubField = ""
        root.pendingScrubValue = undefined
        root.set(field, value)
    }

    readonly property real labelWidth: 74
    readonly property real keyWidth: 16   // the stopwatch column
    readonly property real navWidth: 46   // previous key, key at the playhead, next key

    // What the last action did or why it was refused (UI state only).
    property string note
    property bool noteIsWarning: false
    readonly property var shake: rig.shake || ({})
    property bool shakeOpen: false
    // Asks the window for the Save Rig Preset dialog.
    signal savePreset(string rigId)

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
        if (field.startsWith("track:")) { // one track alone: "track:<track>:<dimension>"
            const parts = field.split(":")
            root.report(root.rigs.setTrackValue(root.rigId, parts[1], parseInt(parts[2]), value))
        } else {
            root.report(root.rigs.setRigValue(root.rigId, field, value))
        }
    }
    function setShake(field, value) { root.report(root.rigs.setShakeValue(root.rigId, field, value)) }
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
        if (field.startsWith("track:")) {
            const parts = field.split(":")
            const info = root.paramInfo(parts[1].split("#")[0])
            const track = parts[1].indexOf("#") < 0 ? info
                          : (info.layers || []).find(l => l.track === parts[1])
            return track && track.value ? track.value[parseInt(parts[2])] : NaN
        }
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
    // The fields of a value's row: with motion layers they are its own track
    // (what the layers add to), without them the value itself.
    function ownFields(param, fields) {
        const layers = param.length > 0 ? root.paramInfo(param).layers || [] : []
        return layers.length > 0 ? fields.map((f, i) => "track:" + param + ":" + i) : fields
    }
    function addMotionLayer(param) {
        const track = root.rigs.addMotionLayer(root.rigId, param)
        if (track.length === 0)
            return
        // Its (still empty) row shows in the Timeline.
        const keys = root.sceneModel.keys
        const open = "R|" + root.rigId
        if (keys.expandedTracks.indexOf(open) < 0)
            keys.expandedTracks = keys.expandedTracks.concat([open])
    }
    // Looks through the rig and plays it from where its animation starts.
    function preview() {
        if (root.sceneModel.playing && root.lookingThrough) {
            root.sceneModel.playing = false
            return
        }
        root.view.switchTo("rig:" + root.rigId)
        root.sceneModel.setTime(root.rigs.rigStartTime(root.rigId))
        root.sceneModel.playing = true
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
    // Its motion layers (the + beside the label adds one) follow below.
    component ParamRow: Column {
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
        readonly property var ownFields: root.ownFields(paramRow.param, paramRow.fields)
        width: root.width

        Item {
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
                              ? qsTr("Stop animating %1: its %n key(s) go and it keeps its value at the playhead (Undo brings them back)",
                                     "", paramRow.info.keyCount || 0).arg(paramRow.label)
                              : qsTr("Animate %1: keys it at the playhead; changing it at other times keys it there").arg(paramRow.label)
            }
        }
        Text {
            id: rowLabel
            x: root.keyWidth + 2
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth - 2 - (addLayer.visible ? addLayer.width : 0)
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
        AddLayer { id: addLayer; param: paramRow.param; label: paramRow.label }
        Row {
            x: root.keyWidth + root.labelWidth
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingXxs
            Repeater {
                model: paramRow.ownFields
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
                    onCommitted: v => root.flushScrub(modelData, v)
                    onScrubbed: d => root.setThrottled(modelData, startValue + d)
                    onScrubFinished: d => root.flushScrub(modelData, startValue + d)
                    onScrubCanceled: root.flushScrub(modelData, startValue)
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
        MotionLayers {
            param: paramRow.param
            decimals: paramRow.decimals
            step: paramRow.step
            unit: paramRow.unit
        }
    }

    // AE-style multi-revolution rotation row (Revolutions x Degrees).
    component RotationParamRow: Column {
        id: rotRow
        property string label
        property string param
        property string field
        property int decimals: 1
        property real degStep: 1
        property string toolTip
        readonly property var info: root.paramInfo(rotRow.param)
        readonly property bool keyed: rotRow.param.length > 0 && !!rotRow.info.animated
        property real startTotal: 0
        readonly property string ownField: root.ownFields(rotRow.param, [rotRow.field])[0]
        width: root.width

        Item {
        width: root.width
        height: 24
        Item {
            width: root.keyWidth
            height: parent.height
            visible: rotRow.param.length > 0
            Icon {
                anchors.centerIn: parent
                name: "stopwatch"
                size: 14
                color: rotRow.keyed ? Theme.keyframeAnimated
                     : rotWatchMouse.containsMouse ? Theme.textPrimary : Theme.textDisabled
            }
            MouseArea {
                id: rotWatchMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.report(root.rigs.setRigAnimated(root.rigId, rotRow.param, !rotRow.keyed))
                ToolTip.visible: containsMouse
                ToolTip.delay: 500
                ToolTip.text: rotRow.keyed
                              ? qsTr("Stop animating %1: its %n key(s) go and it keeps its value at the playhead (Undo brings them back)",
                                     "", rotRow.info.keyCount || 0).arg(rotRow.label)
                              : qsTr("Animate %1: keys it at the playhead; changing it at other times keys it there").arg(rotRow.label)
            }
        }
        Text {
            x: root.keyWidth + 2
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth - 2 - (addRotLayer.visible ? addRotLayer.width : 0)
            text: rotRow.label
            elide: Text.ElideRight
            color: rotRow.keyed ? Theme.textPrimary : Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            MouseArea {
                id: rotLabelMouse
                anchors.fill: parent
                hoverEnabled: rotRow.toolTip.length > 0
                acceptedButtons: Qt.NoButton
            }
            ToolTip.visible: rotLabelMouse.containsMouse
            ToolTip.delay: 600
            ToolTip.text: rotRow.toolTip
        }
        AddLayer { id: addRotLayer; param: rotRow.param; label: rotRow.label }
        RotationField {
            x: root.keyWidth + root.labelWidth
            anchors.verticalCenter: parent.verticalCenter
            width: root.width - root.keyWidth - root.labelWidth - root.navWidth - Theme.spacingXxs
            value: root.valueOf(rotRow.ownField)
            decimals: rotRow.decimals
            degStep: rotRow.degStep
            onCommitted: total => root.flushScrub(rotRow.ownField, total)
            onScrubStarted: rotRow.startTotal = root.valueOf(rotRow.ownField)
            onScrubbed: total => root.setThrottled(rotRow.ownField, total)
            onScrubFinished: total => root.flushScrub(rotRow.ownField, total)
            onScrubCanceled: root.flushScrub(rotRow.ownField, rotRow.startTotal)
        }
        KeyNav {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: rotRow.keyed
            param: rotRow.param
            label: rotRow.label
            keyAtTime: !!rotRow.info.keyAtTime
        }
        }
        MotionLayers { param: rotRow.param; rotation: true; decimals: rotRow.decimals; step: rotRow.degStep }
    }

    // The + at the end of a value's label: stacks another track on it.
    component AddLayer: Item {
        id: addItem
        objectName: "addMotionLayer"
        property string param
        property string label
        x: root.keyWidth + root.labelWidth - width - 1
        width: 14
        height: 24
        visible: addItem.param.length > 0 && !!root.paramInfo(addItem.param).canStack
        Icon {
            anchors.centerIn: parent
            name: "plus"
            size: 10
            color: addMouse.containsMouse ? Theme.cameraRig : Theme.textDisabled
        }
        MouseArea {
            id: addMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: root.addMotionLayer(addItem.param)
            ToolTip.visible: containsMouse
            ToolTip.delay: 400
            ToolTip.text: qsTr("Add a motion layer to %1: more keyframes on top of the ones it has, as parenting to "
                               + "another null would. As many as you like; each has its own curve.").arg(addItem.label)
        }
    }

    // The motion layers stacked on a value, one row each: on/off, name
    // (double-click renames), its own stopwatch, numbers and keys, delete.
    // Rows are told apart by position, so a refresh keeps the one in use.
    component MotionLayers: Column {
        id: stack
        property string param
        property bool rotation: false
        property int decimals: 1
        property real step: 1
        property string unit
        readonly property var info: root.paramInfo(stack.param)
        readonly property var layers: stack.param.length > 0 ? stack.info.layers || [] : []
        width: root.width
        Repeater {
            model: stack.layers.length
            delegate: Item {
                id: layerRow
                required property int index
                readonly property var entry: stack.layers[index] || ({ track: "", name: "", enabled: true, value: [] })
                readonly property bool keyed: !!entry.animated
                readonly property real fieldsWidth: root.width - root.keyWidth - root.labelWidth - root.navWidth - 16
                                                    - Theme.spacingXxs
                property real startTotal: 0
                function field(d) { return "track:" + layerRow.entry.track + ":" + d }
                objectName: "motionLayerRow"
                width: root.width
                height: 24
                HoverHandler { id: rowHover }
                Rectangle { // ties the rows to the value above them
                    x: root.keyWidth / 2 - 1
                    width: 2
                    height: parent.height
                    color: Theme.cameraRig
                    opacity: layerRow.entry.enabled ? 0.45 : 0.15
                }
                Item {
                    id: eye
                    objectName: "motionLayerEye"
                    x: root.keyWidth
                    width: 14
                    height: parent.height
                    Icon {
                        anchors.centerIn: parent
                        name: layerRow.entry.enabled ? "eye" : "eyeOff"
                        size: 12
                        color: eyeMouse.containsMouse ? Theme.textPrimary
                             : layerRow.entry.enabled ? Theme.textSecondary : Theme.textDisabled
                    }
                    MouseArea {
                        id: eyeMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.report(root.rigs.setMotionLayerEnabled(root.rigId, layerRow.entry.track,
                                                                               !layerRow.entry.enabled))
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 500
                        ToolTip.text: layerRow.entry.enabled ? qsTr("Turn off: it adds nothing, and Commit leaves it out")
                                                             : qsTr("Turn on")
                    }
                }
                Item {
                    id: layerWatch
                    anchors.left: eye.right
                    width: 14
                    height: parent.height
                    Icon {
                        anchors.centerIn: parent
                        name: "stopwatch"
                        size: 12
                        color: layerRow.keyed ? Theme.keyframeAnimated
                             : layerWatchMouse.containsMouse ? Theme.textPrimary : Theme.textDisabled
                    }
                    MouseArea {
                        id: layerWatchMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.report(root.rigs.setRigAnimated(root.rigId, layerRow.entry.track, !layerRow.keyed))
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 500
                        ToolTip.text: layerRow.keyed
                                      ? qsTr("Stop animating %1: its %n key(s) go (Undo brings them back)", "",
                                             layerRow.entry.keyCount || 0).arg(layerRow.entry.name)
                                      : qsTr("Animate %1: keys it at the playhead; changing it at other times keys it there")
                                            .arg(layerRow.entry.name)
                    }
                }
                Text {
                    id: layerName
                    objectName: "motionLayerName"
                    anchors.left: layerWatch.right
                    anchors.leftMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.keyWidth + root.labelWidth - x - 2
                    visible: !renameLayer.visible
                    text: layerRow.entry.name
                    elide: Text.ElideLeft // the number at the end tells them apart
                    color: layerRow.entry.enabled ? Theme.textSecondary : Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    MouseArea {
                        id: nameMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onDoubleClicked: {
                            renameLayer.text = layerRow.entry.name
                            renameLayer.visible = true
                            renameLayer.forceActiveFocus()
                            renameLayer.selectAll()
                        }
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 500
                        ToolTip.text: qsTr("%1 (double-click to rename)").arg(layerRow.entry.name)
                    }
                }
                StyledTextField {
                    id: renameLayer
                    anchors.left: layerWatch.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(root.width - x, 180)
                    height: 22
                    z: 2
                    visible: false
                    selectByMouse: true
                    maximumLength: 60
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    onAccepted: {
                        visible = false
                        if (text.trim() !== layerRow.entry.name)
                            root.report(root.rigs.renameMotionLayer(root.rigId, layerRow.entry.track, text))
                    }
                    onActiveFocusChanged: if (!activeFocus) visible = false
                    Keys.onEscapePressed: visible = false
                }
                Row {
                    visible: !stack.rotation
                    x: root.keyWidth + root.labelWidth
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingXxs
                    opacity: layerRow.entry.enabled ? 1 : 0.5
                    Repeater {
                        model: stack.rotation ? 0 : stack.info.dimensions || 1
                        delegate: NumberField {
                            required property int index
                            readonly property string field: layerRow.field(index)
                            property real startValue: 0
                            anchors.verticalCenter: parent.verticalCenter
                            width: (layerRow.fieldsWidth - Theme.spacingXxs * (stack.info.dimensions - 1)) / Math.max(1, stack.info.dimensions)
                            value: root.valueOf(field)
                            decimals: stack.decimals
                            step: stack.step
                            onCommitted: v => root.flushScrub(field, v)
                            onScrubStarted: startValue = value
                            onScrubbed: d => root.setThrottled(field, startValue + d)
                            onScrubFinished: d => root.flushScrub(field, startValue + d)
                            onScrubCanceled: root.flushScrub(field, startValue)
                        }
                    }
                }
                RotationField {
                    visible: stack.rotation
                    x: root.keyWidth + root.labelWidth
                    anchors.verticalCenter: parent.verticalCenter
                    width: layerRow.fieldsWidth
                    opacity: layerRow.entry.enabled ? 1 : 0.5
                    value: stack.rotation ? root.valueOf(layerRow.field(0)) : 0
                    decimals: stack.decimals
                    degStep: stack.step
                    onCommitted: total => root.flushScrub(layerRow.field(0), total)
                    onScrubStarted: layerRow.startTotal = root.valueOf(layerRow.field(0))
                    onScrubbed: total => root.setThrottled(layerRow.field(0), total)
                    onScrubFinished: total => root.flushScrub(layerRow.field(0), total)
                    onScrubCanceled: root.flushScrub(layerRow.field(0), layerRow.startTotal)
                }
                KeyNav {
                    anchors.right: remove.left
                    anchors.verticalCenter: parent.verticalCenter
                    visible: layerRow.keyed
                    param: layerRow.entry.track
                    label: layerRow.entry.name
                    keyAtTime: !!layerRow.entry.keyAtTime
                }
                Item {
                    id: remove
                    objectName: "motionLayerRemove"
                    anchors.right: parent.right
                    width: 16
                    height: parent.height
                    Icon {
                        anchors.centerIn: parent
                        name: "close"
                        size: 11
                        visible: rowHover.hovered
                        color: removeMouse.containsMouse ? Theme.textPrimary : Theme.textDisabled
                    }
                    MouseArea {
                        id: removeMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.report(root.rigs.removeMotionLayer(root.rigId, layerRow.entry.track))
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 500
                        ToolTip.text: qsTr("Delete %1 and its keys (Undo brings them back)").arg(layerRow.entry.name)
                    }
                }
            }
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
        StyledComboBox {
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
    component Check: StyledCheckBox {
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
        StyledTextField {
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
            toolTipText: qsTr("Delete this rig (Undo brings it back)")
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
        text: qsTr("SpatialAe camera rig \u00b7 %1").arg(root.isPath ? qsTr("motion path")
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
        StyledComboBox {
            id: presetBox
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - amountField.width - applyPresetButton.width - Theme.spacingXxs * 2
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
            width: 52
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
        ToolbarButton {
            id: applyPresetButton
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Apply")
            toolTipText: root.isPath
                         ? qsTr("Replace the path with the preset's keyframes (freely movable on the timeline; Undo takes it back).")
                         : qsTr("Apply this animation preset directly onto this unified rig layer (freely movable keyframes; Undo takes it back).")
            onClicked: {
                const why = root.rigs.applyRigPreset(root.rigId, presetBox.currentValue, amountField.value, 5.0)
                if (why.length > 0)
                    root.report(why)
                else
                    root.tell(qsTr("Preset applied: move any keyframe or trim the rig bar on the timeline. Commit expands it into After Effects."), false)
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
            toolTipText: qsTr("Look through the rig and play its animation from the start (the Time menu plays and pauses). "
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
        StyledComboBox {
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
    RotationParamRow {
        visible: root.mode === "free" && !root.rig.lookAt
        label: qsTr("Pan")
        param: "pan"
        field: "pan"
        toolTip: qsTr("Orientation yaw: revolutions \u00d7 degrees")
    }
    RotationParamRow {
        visible: root.mode === "free" && !root.rig.lookAt
        label: qsTr("Tilt")
        param: "tilt"
        field: "tilt"
        toolTip: qsTr("Orientation pitch: revolutions \u00d7 degrees")
    }
    RotationParamRow {
        visible: root.mode === "orbit" || root.mode === "advanced"
        label: qsTr("Azimuth")
        param: "azimuth"
        field: "azimuth"
        toolTip: qsTr("Orbit angle around the target (revolutions \u00d7 degrees)")
    }
    RotationParamRow {
        visible: root.mode === "orbit" || root.mode === "advanced"
        label: qsTr("Elevation")
        param: "elevation"
        field: "elevation"
        toolTip: qsTr("Orbit angle above the target (revolutions \u00d7 degrees)")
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
    RotationParamRow {
        visible: root.mode === "advanced"
        label: qsTr("Head pan")
        param: "headPan"
        field: "headPan"
        toolTip: qsTr("Head yaw away from target (revolutions \u00d7 degrees)")
    }
    RotationParamRow {
        visible: root.mode === "advanced"
        label: qsTr("Head tilt")
        param: "headTilt"
        field: "headTilt"
        toolTip: qsTr("Head pitch away from target (revolutions \u00d7 degrees)")
    }
    RotationParamRow {
        visible: !root.isPath
        label: qsTr("Roll")
        param: "roll"
        field: "roll"
        toolTip: qsTr("Camera roll about view axis (revolutions \u00d7 degrees)")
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
    ChoiceRow {
        visible: root.isPath
        label: qsTr("Timing")
        choices: [{ value: "manual", label: qsTr("Free keyframes") },
                  { value: "constantSpeed", label: qsTr("Constant speed") }]
        current: root.path.timing || ""
        toolTip: qsTr("Free keyframes: drag every keyframe independently on the timeline. Constant speed: spaces keys by path length.")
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

    // --- Handheld / Shake: motion on top of the rig's own (camera::CameraShake) -------
    component ShakeRow: Row {
        id: shakeRow
        property string label
        property string field
        property string unit
        property int decimals: 1
        property real step: 0.1
        property real minimum: 0
        property real maximum: Infinity
        property real sliderMax: 1 // the usual range; the number takes more
        property string toolTip
        readonly property real value: root.shake[field] !== undefined ? root.shake[field] : NaN
        x: root.keyWidth
        spacing: Theme.spacingXxs
        height: 24
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: root.labelWidth
            text: shakeRow.label
            elide: Text.ElideRight
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            HoverHandler { id: labelHover }
            ToolTip.visible: labelHover.hovered && shakeRow.toolTip.length > 0
            ToolTip.delay: 600
            ToolTip.text: shakeRow.toolTip
        }
        StyledSlider {
            objectName: "shakeSlider_" + shakeRow.field
            anchors.verticalCenter: parent.verticalCenter
            width: root.width - root.keyWidth - root.labelWidth - 62 - 22 - Theme.spacingXxs * 4
            from: shakeRow.minimum
            to: shakeRow.sliderMax
            value: isNaN(shakeRow.value) ? 0 : Math.min(to, shakeRow.value)
            onMoved: root.setShake(shakeRow.field, value)
        }
        NumberField {
            property real startValue: 0
            anchors.verticalCenter: parent.verticalCenter
            width: 62
            value: shakeRow.value
            decimals: shakeRow.decimals
            step: shakeRow.step
            minimum: shakeRow.minimum
            maximum: shakeRow.maximum
            onCommitted: v => root.setShake(shakeRow.field, v)
            onScrubStarted: startValue = value
            onScrubbed: d => root.setShake(shakeRow.field, startValue + d)
            onScrubFinished: d => root.setShake(shakeRow.field, startValue + d)
            onScrubCanceled: root.setShake(shakeRow.field, startValue)
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: 22
            text: shakeRow.unit
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
        }
    }
    SectionTitle {
        visible: !!root.shake.available
        text: qsTr("Handheld / Shake")
    }
    Item {
        id: shakeHeader
        visible: !!root.shake.available
        width: root.width
        height: 24
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: "chevronRight"
            rotation: root.shakeOpen ? 90 : 0
            size: 12
            color: Theme.textSecondary
        }
        Text {
            x: root.keyWidth
            anchors.verticalCenter: parent.verticalCenter
            text: root.shake.enabled ? qsTr("On top of the rig's own motion") : qsTr("Off")
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        MouseArea {
            objectName: "shakeHeaderArea"
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: root.shakeOpen = !root.shakeOpen
        }
        StyledSwitch {
            id: shakeSwitch
            objectName: "shakeSwitch"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            checked: !!root.shake.enabled
            onToggled: {
                root.setShake("enabled", checked)
                if (checked)
                    root.shakeOpen = true
            }
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("Adds a handheld motion on top of the rig. Its keyframes are not touched: "
                               + "switched off, the rig moves exactly as before.")
        }
    }
    Column {
        objectName: "shakeSection"
        visible: !!root.shake.available && root.shakeOpen
        width: root.width
        spacing: root.spacing
        opacity: root.shake.enabled ? 1 : 0.6
        ShakeRow {
            label: qsTr("Frequency")
            field: "frequency"
            unit: qsTr("Hz")
            decimals: 2
            step: 0.05
            minimum: 0.05
            maximum: 30
            sliderMax: 8
            toolTip: qsTr("How fast it moves: about how many times a second it changes direction")
        }
        ShakeRow {
            label: qsTr("Amplitude")
            field: "amplitude"
            unit: qsTr("px")
            step: 0.5
            maximum: 10000
            sliderMax: 100
            toolTip: qsTr("How far the camera moves from its place, at most, on each axis")
        }
        ShakeRow {
            label: qsTr("Rotation")
            field: "rotation"
            unit: "\u00b0"
            decimals: 2
            step: 0.05
            maximum: 180
            sliderMax: 5
            toolTip: qsTr("How far the camera turns, at most, on each axis")
        }
        Row {
            x: root.keyWidth
            height: 24
            spacing: Theme.spacingXxs
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: root.labelWidth
                text: qsTr("Seed")
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            NumberField {
                property real startValue: 0
                anchors.verticalCenter: parent.verticalCenter
                width: 62
                value: root.shake.seed !== undefined ? root.shake.seed : NaN
                decimals: 0
                step: 1
                minimum: 0
                maximum: 99999
                onCommitted: v => root.setShake("seed", v)
                onScrubStarted: startValue = value
                onScrubbed: d => root.setShake("seed", startValue + d)
                onScrubFinished: d => root.setShake("seed", startValue + d)
                onScrubCanceled: root.setShake("seed", startValue)
            }
            ToolbarButton {
                objectName: "shakeRoll"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "refresh"
                text: qsTr("Roll")
                toolTipText: qsTr("Another take: the same shake with other random numbers")
                onClicked: root.setShake("seed", 1 + Math.floor(Math.random() * 99998))
            }
        }
        ChoiceRow {
            objectName: "shakeCommit"
            label: qsTr("Commit as")
            choices: [{ value: "bake", label: qsTr("Bake Keyframes") }, { value: "wiggle", label: qsTr("AE wiggle() Expression") }]
            current: root.shake.commit || "bake"
            toolTip: qsTr("What After Effects gets")
            onChosen: v => root.setShake("commit", v)
        }
        Hint {
            text: root.shake.commit === "wiggle"
                  ? qsTr("After Effects moves the camera with its own random numbers: the same speed and size as here, not the same frames.")
                  : qsTr("One keyframe per frame on the camera After Effects gets: exactly what you see here. The rig in SpatialAe keeps its own keys.")
        }
    }

    // --- Preset: this rig as a file, to keep and to share --------------------------------
    SectionTitle {
        visible: !!root.shake.available
        text: qsTr("Preset")
    }
    StyledButton {
        objectName: "saveRigPreset"
        visible: !!root.shake.available
        x: root.keyWidth
        text: qsTr("Save Rig Preset\u2026")
        onClicked: root.savePreset(root.rigId)
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: qsTr("Saves the rig with its keyframes, eases, motion layers and shake as a .spae file. "
                           + "Drop it on the viewport or the Timeline to use it in another comp.")
    }

    // --- After Effects ---------------------------------------------------------------
    SectionTitle { text: qsTr("After Effects") }
    Hint {
        text: root.rig.committedToAe
              ? qsTr("Synced to After Effects. Generated AE camera/null layers stay hidden inside SpatialAe; editing this rig marks it ready to re-commit and replace them.")
              : qsTr("Single unified rig layer inside SpatialAe. Trim its in/out bar or move keyframes freely in the Timeline; Commit compiles and expands it into the After Effects null hierarchy and camera as one undo step.")
    }
    Row {
        visible: root.aeTargets.length > 0
        x: root.keyWidth
        width: root.width - root.keyWidth
        spacing: Theme.spacingXs
        StyledComboBox {
            id: aeTargetBox
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - applyButton.width - Theme.spacingXs
            height: 24
            model: root.aeTargets
            textRole: "name"
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        ToolbarButton {
            id: applyButton
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Apply Pose")
            enabled: aeTargetBox.currentIndex >= 0 && aeTargetBox.currentIndex < root.aeTargets.length
            toolTipText: qsTr("Match the selected After Effects camera to what this rig sees at the playhead, as pending edits.")
            onClicked: {
                const r = root.view.applyRigToAeCamera(root.rigId, root.aeTargets[aeTargetBox.currentIndex].layerId)
                root.tell(r.message, !r.ok)
            }
        }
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
                     + "(twirl the rig open); the Keyframes menu eases them, copies and pastes eases and opens the Graph Editor.")
    }
}
