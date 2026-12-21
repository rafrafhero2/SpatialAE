import QtQuick
import QtQuick.Controls

// The comp's timeline as read from After Effects: one track per layer (AE
// order), the layer's time span, and its transform keyframes, then RAF 3D's
// camera rigs. The playhead is RAF 3D's own: dragging in the ruler or
// playing shows the scene at that time, sampled from the keyframes (After
// Effects' time does not change; a small marker in the ruler shows it).
// Clicking a track selects its layer (or rig).
//
// Twirling a track open lists its animated properties, one row of keys each
// (KeyframeEditor): click a key to select it (Shift adds, Ctrl toggles),
// drag to retime the selected keys, F9 eases them, Ctrl+C / Ctrl+V / Delete
// copy, paste at the playhead and delete them. Clicking a property's name
// shows it in the Graph Editor (the second view, Shift+F3).
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    property ShortcutRegistry shortcuts
    function shortcutText(id) { return shortcuts ? (shortcuts.keys[id] || "") : "" }
    readonly property var timeline: sceneModel.timeline
    readonly property var tracks: timeline.tracks || []
    readonly property real duration: Math.max(timeline.duration || 0, 1e-3)
    readonly property real frameRate: timeline.frameRate || 0
    readonly property real readTime: sceneModel.readTime
    readonly property real time: sceneModel.time
    // The camera path being edited, shown as a strip above the layers.
    readonly property CameraRigs rigs: sceneModel.view.rigs
    readonly property string pathId: rigs.editedPath
    property var path: ({})
    function refreshPath() { root.path = root.pathId.length > 0 ? root.rigs.path(root.pathId) : ({}) }
    onPathIdChanged: refreshPath()
    Connections {
        target: root.rigs
        function onPathChanged(id) { if (id === root.pathId) root.refreshPath() }
        function onRigsChanged() { root.refreshPath() }
    }

    // Keyframes (KeyframeEditor) and the rows shown: tracks, and the
    // properties of tracks twirled open ("L|<layerId>" or "R|<rigId>").
    readonly property KeyframeEditor keys: sceneModel.keys
    property var expanded: ({})
    property var rows: []
    // The Graph Editor replaces the tracks (UI state only).
    property bool graphOpen: false
    // Seconds the selected keys are being dragged by (0: not dragging).
    property real keyDragOffset: 0
    // U, as in After Effects: twirls open the selected layers and rigs (all
    // of them when nothing is selected) to show their keyframed properties;
    // again, when they are all open, closes them.
    function revealAnimated() {
        const selected = root.sceneModel.selectedIds || []
        const rig = root.rigs.selectedRig
        const all = selected.length === 0 && rig.length === 0
        const targets = []
        for (const t of root.tracks)
            if ((t.keys || []).length > 0 && (all || selected.indexOf(t.objectId) >= 0))
                targets.push("L|" + t.layerId)
        for (const rt of root.keys.rigTracks())
            if (rt.keyCount > 0 && (all || rt.rigId === rig))
                targets.push(rt.track)
        if (targets.length === 0)
            return false
        const open = !targets.every(t => !!root.expanded[t])
        const next = Object.assign({}, root.expanded)
        for (const t of targets)
            next[t] = open
        root.expanded = next
        return true
    }
    // The layers' objects in the Timeline's order (a Shift+click range).
    function layerOrder() {
        return root.rows.filter(r => r.type === "layer").map(r => r.data.objectId)
    }
    function toggleExpanded(track) {
        const next = Object.assign({}, root.expanded)
        next[track] = !next[track]
        root.expanded = next
    }
    function rebuildRows() {
        const out = []
        const keysOf = list => list.map(k => ({ id: k.id, time: k.time, interpolation: k.interpolation, edited: !!k.edited }))
        const propRows = track => root.keys.rows(track).map(r => ({
            type: "prop", track: track,
            data: { channel: r.channel, label: r.label, unit: r.unit, editable: r.editable, why: r.why, keys: keysOf(r.keys) } }))
        for (const t of root.tracks) {
            const track = "L|" + t.layerId
            out.push({ type: "layer", track: track, data: t, open: !!root.expanded[track] })
            if (root.expanded[track])
                out.push(...propRows(track))
        }
        for (const rt of root.keys.rigTracks()) {
            out.push({ type: "rig", track: rt.track, data: rt, open: !!root.expanded[rt.track],
                       keys: root.keys.trackKeys(rt.track).map(k => ({ time: k.time, interpolation: k.interpolation })) })
            if (root.expanded[rt.track])
                out.push(...propRows(rt.track))
        }
        // Selection changes alone keep the rows (and a key being pressed).
        const signature = JSON.stringify(out)
        if (signature !== root.rowsSignature) {
            root.rowsSignature = signature
            // A new model scrolls the list to the top: keep where it was.
            const y = list.contentY
            root.rows = out
            list.contentY = y
            Qt.callLater(() => list.contentY = Math.max(0, Math.min(list.contentY, list.contentHeight - list.height)))
        }
    }
    property string rowsSignature
    // Selected keys by track and time (ms): {"L|12": {"1000": true}}.
    readonly property var selectedTimes: {
        const out = {}
        for (const id of root.keys.selection) {
            const at = id.lastIndexOf("@")
            const parts = id.substring(0, at).split("|")
            const track = parts[0] + "|" + parts[1]
            if (!out[track])
                out[track] = {}
            out[track][Math.round(parseFloat(id.substring(at + 1)) * 1000)] = true
        }
        return out
    }
    function isKeySelected(track, time) {
        const m = root.selectedTimes[track]
        return !!m && !!m[Math.round(time * 1000)]
    }
    function keyEdit(error) {
        if (error.length > 0)
            root.keyNote = error
    }
    property string keyNote
    onTracksChanged: rebuildRows()
    onExpandedChanged: rebuildRows()
    Connections {
        target: root.keys
        function onChanged() {
            root.rebuildRows()
            root.keyNote = ""
        }
    }
    Component.onCompleted: rebuildRows()

    // Horizontal zoom: pixels per second; 0 fits the comp to the width.
    property real zoom: 0
    readonly property real pxPerSec: zoom > 0 ? zoom : Math.max(1, (lane.width - 2 * pad) / duration)
    readonly property real pad: 10
    readonly property real contentWidth: duration * pxPerSec + 2 * pad
    property real scrollX: 0

    function xOf(t) { return pad + t * pxPerSec - scrollX }
    function timeOf(x) { return (x - pad + scrollX) / pxPerSec }
    // Keeps the playhead in view while playing or stepping.
    onTimeChanged: {
        const x = xOf(time)
        if (zoom > 0 && (x < 0 || x > lane.width)) {
            scrollX += x < 0 ? x - lane.width * 0.1 : x - lane.width * 0.9
            clampScroll()
        }
    }
    function clampScroll() { scrollX = Math.max(0, Math.min(scrollX, contentWidth - lane.width)) }
    function zoomAt(factor, anchorX) {
        const t = (anchorX + scrollX - pad) / pxPerSec
        const fit = Math.max(1, (lane.width - 2 * pad) / duration)
        const next = Math.min(Math.max(pxPerSec * factor, fit), 4000)
        zoom = next <= fit * 1.0001 ? 0 : next
        scrollX = pad + t * pxPerSec - anchorX
        clampScroll()
    }

    // Ruler step: the smallest "round" interval at least ~90 px apart.
    readonly property real tickStep: {
        const fps = frameRate > 0 ? frameRate : 30
        const steps = [1 / fps, 2 / fps, 5 / fps, 10 / fps, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600]
        for (let i = 0; i < steps.length; ++i)
            if (steps[i] * pxPerSec >= 90)
                return steps[i]
        return steps[steps.length - 1]
    }

    // A key in a lane: diamond (linear), circle (Bezier), square (hold).
    // Press selects it (Shift adds, Ctrl toggles); dragging moves every
    // selected key by whole frames (shown live, applied on release).
    component KeyMark: Item {
        id: mark
        property real time
        property string interp
        property bool selected
        property bool edited
        property bool dim
        property real laneWidth
        property string tip
        signal picked(string mode) // "replace", "add", "toggle" or "keep" (already selected)
        signal goTo()
        x: root.xOf(time) - width / 2 + (selected ? root.keyDragOffset * root.pxPerSec : 0)
        visible: x > -10 && x < laneWidth + 10
        width: 14
        height: 14

        Rectangle {
            anchors.centerIn: parent
            width: mark.interp === "bezier" ? 10 : 9
            height: width
            radius: mark.interp === "bezier" ? width / 2 : 1
            rotation: mark.interp === "hold" || mark.interp === "bezier" ? 0 : 45
            color: mark.selected ? Theme.keyframeSelected
                 : mark.edited ? Theme.accent
                 : keyMouse.containsMouse ? Theme.textOnAccent
                 : mark.dim ? Theme.textSecondary : Theme.keyframe
            border.width: 1
            border.color: mark.selected ? Theme.textOnAccent : Theme.windowBackground
        }
        MouseArea {
            id: keyMouse
            anchors.fill: parent
            anchors.margins: -3
            hoverEnabled: true
            cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
            property real pressX
            property bool dragging: false
            onPressed: mouse => {
                pressX = mapToItem(null, mouse.x, 0).x
                dragging = !(mouse.modifiers & Qt.ControlModifier)
                if (mouse.modifiers & Qt.ControlModifier)
                    mark.picked("toggle")
                else if (mouse.modifiers & Qt.ShiftModifier)
                    mark.picked("add")
                else
                    mark.picked(mark.selected ? "keep" : "replace")
                root.keys.graphChannels = []
            }
            onPositionChanged: mouse => {
                if (!pressed || !dragging)
                    return
                const fps = root.frameRate > 0 ? root.frameRate : 30
                const raw = (mapToItem(null, mouse.x, 0).x - pressX) / root.pxPerSec
                root.keyDragOffset = Math.round(raw * fps) / fps
            }
            onReleased: {
                const offset = root.keyDragOffset
                root.keyDragOffset = 0
                dragging = false
                if (Math.abs(offset) > 1e-9)
                    root.keyEdit(root.keys.moveSelected(offset))
            }
            onCanceled: {
                root.keyDragOffset = 0
                dragging = false
            }
            onDoubleClicked: mark.goTo()
        }
        ToolTip.visible: keyMouse.containsMouse && !keyMouse.pressed
        ToolTip.delay: 250
        ToolTip.text: mark.tip + (root.keyDragOffset !== 0 ? "" : qsTr("\nClick selects \u00b7 drag retimes \u00b7 double-click: go to"))
    }

    // Moving keys: how far, in frames.
    readonly property string dragText: {
        if (root.keyDragOffset === 0)
            return ""
        const fps = root.frameRate > 0 ? root.frameRate : 30
        const frames = Math.round(root.keyDragOffset * fps)
        return qsTr("%1%2 frame(s)").arg(frames > 0 ? "+" : "").arg(frames)
    }

    title: qsTr("Timeline")
    count: root.sceneModel.hasScene ? root.tracks.length : -1

    headerTools: [
        Row {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            visible: root.sceneModel.hasScene
            spacing: Theme.spacingSm
            rightPadding: Theme.spacingXs

            ToolbarButton {
                implicitHeight: 24
                iconName: "stepBack"
                toolTipText: qsTr("Previous frame (%1)").arg(root.shortcutText("time.previousFrame"))
                onClicked: root.sceneModel.stepFrames(-1)
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: root.sceneModel.playing ? "pause" : "play"
                checked: root.sceneModel.playing
                toolTipText: (root.sceneModel.playing ? qsTr("Pause") : qsTr("Play the comp in RAF 3D, looping"))
                             + " (" + root.shortcutText("time.play") + ")"
                onClicked: root.sceneModel.playing = !root.sceneModel.playing
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: "stepForward"
                toolTipText: qsTr("Next frame (%1)").arg(root.shortcutText("time.nextFrame"))
                onClicked: root.sceneModel.stepFrames(1)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.sceneModel.timecodeAt(root.time)
                color: Theme.playhead
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSizeMd
                MouseArea {
                    id: timeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onDoubleClicked: root.sceneModel.goToReadTime()
                }
                ToolTip.visible: timeMouse.containsMouse
                ToolTip.delay: 400
                ToolTip.text: qsTr("RAF 3D's playhead. After Effects was read at %1; its own time does not move. Double-click to go back to it.")
                              .arg(root.sceneModel.timecodeAt(root.readTime))
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.sceneModel.timeNote !== ""
                name: "warning"
                color: Theme.warning
                MouseArea {
                    id: noteMouse
                    anchors.fill: parent
                    hoverEnabled: true
                }
                ToolTip.visible: noteMouse.containsMouse
                ToolTip.delay: 200
                ToolTip.text: root.sceneModel.timeNote
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.frameRate > 0 ? qsTr("%1 fps").arg(Number(root.frameRate.toFixed(3))) : ""
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.keyNote.length > 0
                width: Math.min(implicitWidth, 320)
                elide: Text.ElideRight
                text: root.keyNote
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.keys.selectionCount > 0
                text: qsTr("%n key(s) selected", "", root.keys.selectionCount)
                color: Theme.keyframeSelected
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: "graph"
                text: qsTr("Graph Editor")
                checked: root.graphOpen
                toolTipText: qsTr("Graph Editor (%1): the value or speed graph of the selected keys' properties, with their ease handles")
                             .arg(root.shortcutText("keys.graphEditor"))
                onClicked: root.graphOpen = !root.graphOpen
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: "fit"
                checked: root.zoom === 0
                toolTipText: qsTr("Fit the comp's duration to the width (Ctrl+wheel zooms, wheel over the ruler scrolls)")
                onClicked: {
                    root.zoom = 0
                    root.scrollX = 0
                }
            }
        }
    ]

    // --- Layout: names on the left, ruler and tracks on the right -------------
    Item {
        id: body
        anchors.fill: parent
        visible: root.sceneModel.hasScene

        readonly property int rulerHeight: 26

        // Column header and ruler.
        Rectangle {
            id: nameHeader
            width: Theme.timelineNameWidth
            height: body.rulerHeight
            color: Theme.panelBackground
            Text {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Layer")
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                font.weight: Font.DemiBold
                font.capitalization: Font.AllUppercase
                font.letterSpacing: 0.6
            }
        }

        Item {
            id: ruler
            anchors.left: nameHeader.right
            anchors.right: parent.right
            height: body.rulerHeight
            clip: true

            Rectangle { anchors.fill: parent; color: Theme.surfaceSunken }

            Repeater {
                model: Math.floor(root.duration / root.tickStep) + 1
                delegate: Item {
                    required property int index
                    readonly property real t: index * root.tickStep
                    x: root.xOf(t)
                    visible: x > -80 && x < ruler.width + 10
                    height: ruler.height
                    Rectangle {
                        y: ruler.height - 7
                        width: 1
                        height: 7
                        color: Theme.textDisabled
                    }
                    Text {
                        x: 4
                        y: 4
                        // No label cut off at the right edge.
                        visible: parent.x + x + implicitWidth < ruler.width - 2
                        text: root.sceneModel.timecodeAt(parent.t)
                        color: Theme.textSecondary
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.fontSizeXs
                    }
                }
            }
            // Minor ticks: five between labels.
            Repeater {
                model: Math.floor(root.duration / (root.tickStep / 5)) + 1
                delegate: Rectangle {
                    required property int index
                    x: root.xOf(index * root.tickStep / 5)
                    visible: index % 5 !== 0 && x > -2 && x < ruler.width + 2
                    y: ruler.height - 4
                    width: 1
                    height: 4
                    color: Theme.divider
                }
            }

            // The comp's end.
            Rectangle {
                x: root.xOf(root.duration)
                width: Math.max(0, ruler.width - x)
                height: parent.height
                color: Theme.windowBackground
                opacity: 0.7
            }

            // After Effects' time when read.
            Rectangle {
                x: root.xOf(root.readTime) - 1
                y: parent.height - 5
                width: 3
                height: 5
                color: Theme.textSecondary
                visible: Math.abs(root.readTime - root.time) > 1e-6
            }

            WheelHandler {
                acceptedModifiers: Qt.NoModifier
                onWheel: e => {
                    root.scrollX -= (e.angleDelta.x !== 0 ? e.angleDelta.x : e.angleDelta.y) / 2
                    root.clampScroll()
                }
            }
            // Scrubbing: press or drag in the ruler.
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.SizeHorCursor
                onPressed: mouse => {
                    root.sceneModel.playing = false
                    root.sceneModel.setTime(root.timeOf(mouse.x))
                }
                onPositionChanged: mouse => { if (pressed) root.sceneModel.setTime(root.timeOf(mouse.x)) }
            }
        }

        Rectangle {
            anchors.top: ruler.bottom
            width: parent.width
            height: 1
            color: Theme.divider
        }

        // The edited camera path: its span and keys. Drag the bar to move the
        // path in time, a key to set that point's time.
        Item {
            id: pathStrip
            anchors.top: ruler.bottom
            anchors.topMargin: 1
            anchors.left: parent.left
            anchors.right: parent.right
            visible: !root.graphOpen && root.pathId.length > 0 && !!root.path.points
            height: visible ? Theme.rowHeight + 4 : 0

            Rectangle { anchors.fill: parent; color: Theme.surfaceSunken }
            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.timelineNameWidth - Theme.spacingMd * 2
                spacing: Theme.spacingXs
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "path"
                    color: Theme.cameraPath
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 16 - Theme.spacingXs
                    text: root.path.name || ""
                    elide: Text.ElideRight
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                }
            }
            Item {
                id: pathLane
                anchors.left: parent.left
                anchors.leftMargin: Theme.timelineNameWidth
                anchors.right: parent.right
                height: parent.height
                clip: true

                Rectangle {
                    id: pathBar
                    readonly property real x0: root.xOf(root.path.start || 0)
                    x: x0
                    y: 5
                    width: Math.max(2, root.xOf(root.path.end || 0) - x0)
                    height: parent.height - 10
                    radius: Theme.radiusSm
                    color: Qt.rgba(Theme.cameraPath.r, Theme.cameraPath.g, Theme.cameraPath.b,
                                   barMouse.containsMouse || barMouse.pressed ? 0.45 : 0.3)
                    border.width: 1
                    border.color: Theme.cameraPath
                    MouseArea {
                        id: barMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.SizeHorCursor
                        property real pressX
                        property real startTime
                        onPressed: mouse => {
                            pressX = mapToItem(pathLane, mouse.x, 0).x
                            startTime = root.path.start || 0
                        }
                        onPositionChanged: mouse => {
                            if (!pressed)
                                return
                            const dx = mapToItem(pathLane, mouse.x, 0).x - pressX
                            const why = root.rigs.setPathValue(root.pathId, "start",
                                                               Math.max(0, startTime + dx / root.pxPerSec))
                        }
                        ToolTip.visible: containsMouse && !pressed
                        ToolTip.delay: 500
                        ToolTip.text: qsTr("%1 \u2013 %2 \u00b7 drag to move the path in time")
                                          .arg(root.sceneModel.timecodeAt(root.path.start || 0))
                                          .arg(root.sceneModel.timecodeAt(root.path.end || 0))
                    }
                }
                Repeater {
                    model: root.path.points || []
                    delegate: Item {
                        id: pathKey
                        required property var modelData
                        required property int index
                        readonly property bool selected: root.rigs.editedPoint === index
                        x: root.xOf(modelData.absoluteTime) - width / 2
                        y: (pathLane.height - height) / 2
                        width: 13
                        height: 13
                        Icon {
                            anchors.centerIn: parent
                            name: "key"
                            size: 13
                            color: pathKey.selected ? Theme.textPrimary : Theme.cameraPath
                        }
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -2
                            hoverEnabled: true
                            cursorShape: pathKey.index > 0 ? Qt.SizeHorCursor : Qt.PointingHandCursor
                            onPressed: root.rigs.editedPoint = pathKey.index
                            onPositionChanged: mouse => {
                                if (!pressed || pathKey.index === 0)
                                    return
                                const x = mapToItem(pathLane, mouse.x, 0).x
                                root.rigs.setPointValue(root.pathId, pathKey.index, "time",
                                                        root.timeOf(x) - (root.path.start || 0))
                            }
                            onDoubleClicked: root.sceneModel.setTime(pathKey.modelData.absoluteTime)
                            ToolTip.visible: containsMouse && !pressed
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("Point %1 at %2").arg(pathKey.index + 1)
                                              .arg(root.sceneModel.timecodeAt(pathKey.modelData.absoluteTime))
                                          + (pathKey.index > 0 ? qsTr(" \u00b7 drag to retime (the path's speed becomes point times)")
                                                               : qsTr(" \u00b7 the path's start"))
                                          + qsTr(" \u00b7 double-click: go to")
                        }
                    }
                }
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Theme.divider
            }
        }

        // Tracks: layers, then camera rigs; under an open track its animated
        // properties, one row of keys each.
        ListView {
            id: list
            anchors.top: pathStrip.visible ? pathStrip.bottom : ruler.bottom
            anchors.topMargin: 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: hScroll.visible ? hScroll.top : parent.bottom
            visible: !root.graphOpen
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.rows
            ScrollBar.vertical: ScrollBar {}

            delegate: Item {
                id: track
                required property var modelData
                required property int index
                readonly property string type: modelData.type
                readonly property var info: modelData.data
                readonly property bool isProp: type === "prop"
                readonly property bool selected: type === "layer" ? (root.sceneModel.selectedIds || []).indexOf(info.objectId) >= 0
                                               : type === "rig" ? root.rigs.selectedRig === info.rigId
                                               : root.keys.graphChannels.indexOf(info.channel) >= 0
                readonly property color tint: type === "rig" ? Theme.cameraRig
                                            : type === "layer" ? Theme.kindColor(info.kind) : Theme.textSecondary
                readonly property bool canOpen: type === "layer" ? (info.keys || []).length > 0
                                              : type === "rig" ? info.keyCount > 0 : false
                width: list.width
                height: isProp ? Theme.rowHeight - 4 : Theme.rowHeight

                Rectangle {
                    anchors.fill: parent
                    color: track.selected ? (trackMouse.containsMouse ? Theme.selectionHover : Theme.selection)
                         : trackMouse.containsMouse ? Theme.surfaceHover
                         : track.isProp ? Theme.surfaceSunken
                         : track.index % 2 ? Qt.rgba(1, 1, 1, 0.012) : "transparent"
                    Behavior on color { ColorAnimation { duration: Theme.durationFast } }
                }
                Rectangle {
                    visible: track.selected && !track.isProp
                    width: 2
                    height: parent.height
                    color: track.type === "rig" ? Theme.cameraRig : Theme.selectionMark
                }

                MouseArea {
                    id: trackMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: mouse => {
                        if (track.type === "layer") {
                            // As in the Scene panel: Shift selects the range in
                            // the Timeline's order, Ctrl toggles; keyframes are
                            // deselected.
                            root.keys.clearSelection()
                            if (mouse.modifiers & Qt.ShiftModifier)
                                root.sceneModel.selectRange(track.info.objectId, root.layerOrder(),
                                                            (mouse.modifiers & Qt.ControlModifier) !== 0)
                            else
                                root.sceneModel.selectObject(track.info.objectId, (mouse.modifiers & Qt.ControlModifier)
                                                             ? SceneViewModel.Toggle : SceneViewModel.Replace)
                        } else if (track.type === "rig") {
                            root.rigs.selectedRig = track.info.rigId
                        } else if (mouse.x < Theme.timelineNameWidth) {
                            // Show this property in the Graph Editor (Ctrl: as well).
                            const ch = track.info.channel
                            if (mouse.modifiers & Qt.ControlModifier) {
                                const next = root.keys.graphChannels.slice()
                                const at = next.indexOf(ch)
                                if (at >= 0)
                                    next.splice(at, 1)
                                else
                                    next.push(ch)
                                root.keys.graphChannels = next
                            } else {
                                root.keys.graphChannels = [ch]
                            }
                        } else if (!(mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))) {
                            root.keys.clearSelection()
                        }
                    }
                    ToolTip.visible: track.isProp && containsMouse && mouseX < Theme.timelineNameWidth
                    ToolTip.delay: 700
                    ToolTip.text: track.isProp ? (track.info.editable
                                                  ? qsTr("Click: show in the Graph Editor (Ctrl+click: as well)")
                                                  : qsTr("Not editable here: %1").arg(track.info.why)) : ""
                }

                // Name column.
                Row {
                    x: Theme.spacingMd + (track.isProp ? 26 : 0)
                    width: Theme.timelineNameWidth - x - Theme.spacingSm
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingXs
                    // Twirl.
                    Item {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !track.isProp
                        width: 12
                        height: 16
                        Icon {
                            anchors.centerIn: parent
                            visible: track.canOpen
                            name: "chevronRight"
                            size: 12
                            color: twirlMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                            rotation: track.modelData.open ? 90 : 0
                            Behavior on rotation { NumberAnimation { duration: Theme.durationFast } }
                        }
                        MouseArea {
                            id: twirlMouse
                            anchors.fill: parent
                            anchors.margins: -3
                            enabled: track.canOpen
                            hoverEnabled: true
                            onClicked: root.toggleExpanded(track.modelData.track)
                        }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.type === "layer"
                        width: 16
                        text: track.type === "layer" ? track.info.index : ""
                        color: Theme.textDisabled
                        horizontalAlignment: Text.AlignRight
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.fontSizeXs
                    }
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !track.isProp
                        name: track.type === "rig" ? (track.info.mode === "path" ? "path" : "rig")
                                                   : Theme.kindIcon(track.info.kind)
                        size: 14
                        color: track.type === "rig" && track.info.mode === "path" ? Theme.cameraPath : track.tint
                        opacity: track.type !== "layer" || track.info.shown ? 1 : 0.4
                    }
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.isProp
                        name: "stopwatch"
                        size: 12
                        color: Theme.keyframeAnimated
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - x - (lockIcon.visible ? 18 : 0) - (editDot.visible ? 12 : 0)
                        text: track.info.name !== undefined ? track.info.name : (track.info.label || "")
                        elide: Text.ElideRight
                        color: track.isProp ? (track.info.editable ? Theme.textPrimary : Theme.textDisabled)
                             : track.type === "layer" && !track.info.shown ? Theme.textDisabled : Theme.textPrimary
                        font.family: Theme.fontFamily
                        font.pixelSize: track.isProp ? Theme.fontSizeSm : Theme.fontSizeMd
                        font.weight: track.selected && !track.isProp ? Font.DemiBold : Font.Normal
                    }
                    Rectangle {
                        id: editDot
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.type === "layer" && !!track.info.edited
                        width: 6
                        height: 6
                        radius: 3
                        color: Theme.accent
                    }
                    Icon {
                        id: lockIcon
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.type === "layer" && !!track.info.locked
                        name: "lock"
                        size: 12
                    }
                }

                // Lane.
                Item {
                    id: laneItem
                    x: Theme.timelineNameWidth
                    width: parent.width - x
                    height: parent.height
                    clip: true

                    Rectangle {
                        x: 0
                        width: 1
                        height: parent.height
                        color: Theme.divider
                    }

                    // The layer's time span (in to out point).
                    Rectangle {
                        visible: track.type === "layer"
                        readonly property real x0: track.type === "layer" ? root.xOf(Math.max(0, track.info.inPoint)) : 0
                        readonly property real x1: track.type === "layer" ? root.xOf(Math.min(root.duration, track.info.outPoint)) : 0
                        x: x0
                        width: Math.max(2, x1 - x0)
                        anchors.verticalCenter: parent.verticalCenter
                        height: 14
                        radius: 3
                        color: Qt.rgba(track.tint.r, track.tint.g, track.tint.b,
                                       track.type === "layer" && !track.info.shown ? 0.08 : track.selected ? 0.32 : 0.2)
                        border.width: 1
                        border.color: Qt.rgba(track.tint.r, track.tint.g, track.tint.b, track.selected ? 0.75 : 0.35)
                    }

                    // Keys: diamond linear, circle Bezier, square hold.
                    Repeater {
                        model: track.type === "layer" ? (track.info.keys || [])
                             : track.type === "rig" ? (track.modelData.keys || [])
                             : (track.info.keys || [])
                        delegate: KeyMark {
                            required property var modelData
                            time: modelData.time
                            interp: modelData.interpolation
                            selected: track.isProp ? root.keys.selection.indexOf(modelData.id) >= 0
                                    : root.isKeySelected(track.modelData.track, modelData.time)
                            edited: !!modelData.edited
                            dim: !track.selected && !track.isProp
                            laneWidth: laneItem.width
                            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                            tip: root.sceneModel.timecodeAt(modelData.time)
                                 + (modelData.props ? "  \u00b7  " + modelData.props.join(", ") : "")
                                 + "\n" + (modelData.interpolation === "mixed" ? qsTr("mixed interpolation") : modelData.interpolation)
                                 + (modelData.edited ? qsTr(" \u00b7 pending edit") : "")
                            onPicked: mode => {
                                if (mode === "keep") // already selected: a drag moves the whole selection
                                    return
                                if (track.isProp)
                                    root.keys.select([modelData.id], mode)
                                else
                                    root.keys.selectAt(track.modelData.track, modelData.time, mode)
                            }
                            onGoTo: root.sceneModel.setTime(modelData.time)
                        }
                    }

                    Row {
                        visible: track.type === "layer"
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingSm
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.spacingXs
                        Tag {
                            visible: track.type === "layer" && track.info.keysUnlisted > 0
                            text: qsTr("%n key(s), times not read", "", track.type === "layer" ? track.info.keysUnlisted : 0)
                            tint: Theme.textSecondary
                        }
                        Tag {
                            visible: track.type === "layer" && !!track.info.expression
                            text: qsTr("expression")
                            tint: Theme.warning
                        }
                    }
                    Tag {
                        visible: track.isProp && !track.info.editable
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingSm
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("read only")
                        tint: Theme.textSecondary
                    }
                }
            }

            WheelHandler {
                id: zoomWheel
                acceptedModifiers: Qt.ControlModifier
                onWheel: e => root.zoomAt(e.angleDelta.y > 0 ? 1.25 : 0.8,
                                          zoomWheel.point.position.x - Theme.timelineNameWidth)
            }
        }

        // The Graph Editor, in place of the tracks.
        GraphEditor {
            id: graphEditor
            anchors.top: ruler.bottom
            anchors.topMargin: 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: hScroll.visible ? hScroll.top : parent.bottom
            visible: root.graphOpen
            sceneModel: root.sceneModel
            pxPerSec: root.pxPerSec
            scrollX: root.scrollX
            pad: root.pad
            onZoomRequested: (factor, laneX) => root.zoomAt(factor, laneX)
            onScrollRequested: dx => {
                root.scrollX += dx
                root.clampScroll()
            }
        }

        // The lane area, for sizing (same width as the ruler).
        Item {
            id: lane
            anchors.left: nameHeader.right
            anchors.right: parent.right
            height: 1
            onWidthChanged: root.clampScroll()
        }

        // Comp end and playhead over the tracks (and the graph).
        Item {
            anchors.left: nameHeader.right
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: list.bottom
            clip: true

            // How far the selected keys are being moved.
            Rectangle {
                visible: root.dragText.length > 0
                x: Math.max(2, Math.min(parent.width - width - 2, root.xOf(root.time) + 8))
                y: body.rulerHeight + 4
                z: 2
                width: dragLabel.implicitWidth + Theme.spacingSm * 2
                height: dragLabel.implicitHeight + 4
                radius: Theme.radiusSm
                color: Theme.overlay
                Text {
                    id: dragLabel
                    anchors.centerIn: parent
                    text: root.dragText
                    color: Theme.textPrimary
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            Rectangle {
                visible: !root.graphOpen
                x: root.xOf(root.duration)
                y: body.rulerHeight + 1
                width: Math.max(0, parent.width - x)
                height: parent.height - y
                color: Theme.windowBackground
                opacity: 0.55
            }

            Rectangle {
                id: playhead
                x: root.xOf(root.time) - width / 2
                width: 1
                height: parent.height
                color: Theme.playhead
            }
            Rectangle {
                x: root.xOf(root.time) - width / 2
                y: 3
                width: 9
                height: 9
                rotation: 45
                color: Theme.playhead
            }
        }

        ScrollBar {
            id: hScroll
            anchors.left: nameHeader.right
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            orientation: Qt.Horizontal
            visible: root.contentWidth > lane.width + 1
            size: lane.width / root.contentWidth
            position: root.scrollX / root.contentWidth
            onPositionChanged: if (pressed) {
                root.scrollX = position * root.contentWidth
                root.clampScroll()
            }
        }
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        title: qsTr("No timeline")
        message: qsTr("Layer spans and keyframes of the After Effects comp appear here.")
    }
}
