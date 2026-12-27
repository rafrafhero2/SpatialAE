import QtQuick
import QtQuick.Controls

// The comp's timeline as read from After Effects: one track per layer (AE
// order), the layer's time span, and its transform keyframes, then SpatialAe's
// camera rigs. The playhead is SpatialAe's own: dragging in the ruler or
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
    signal filesDropped(var files)
    readonly property var timeline: sceneModel.timeline
    readonly property real duration: Math.max(timeline.duration || 0, 1e-3)
    readonly property real frameRate: timeline.frameRate || 0
    readonly property real readTime: sceneModel.readTime
    readonly property real time: sceneModel.time
    readonly property CameraRigs rigs: sceneModel.view.rigs

    // Keyframes (KeyframeEditor) and the rows shown: tracks, and the
    // properties of tracks twirled open ("L|<layerId>" or "R|<rigId>").
    readonly property KeyframeEditor keys: sceneModel.keys
    readonly property var expanded: {
        const out = {}
        for (const t of root.keys.expandedTracks)
            out[t] = true
        return out
    }
    property var rows: []
    // The Graph Editor replaces the tracks (UI state only).
    property bool graphOpen: false
    // Seconds the selected keys are being dragged by (0: not dragging).
    property real keyDragOffset: 0
    // Timeline marquee keyframe selection (in list-lane coordinates).
    QtObject {
        id: timelineMarquee
        property bool active: false
        property point from
        property point to
        property string mode: "replace"
        function rect() {
            return Qt.rect(Math.min(from.x, to.x), Math.min(from.y, to.y),
                           Math.abs(to.x - from.x), Math.abs(to.y - from.y))
        }
    }
    function startMarquee(x, y, mods) {
        timelineMarquee.active = true
        timelineMarquee.from = Qt.point(x, y)
        timelineMarquee.to = Qt.point(x, y)
        timelineMarquee.mode = (mods & Qt.ControlModifier) ? "toggle"
                             : (mods & Qt.ShiftModifier) ? "add" : "replace"
    }
    function updateMarquee(x, y) {
        if (!timelineMarquee.active)
            return
        timelineMarquee.to = Qt.point(x, y)
    }
    function finishMarquee() {
        if (!timelineMarquee.active)
            return
        const r = timelineMarquee.rect()
        const mode = timelineMarquee.mode
        timelineMarquee.active = false
        if (r.width < 3 && r.height < 3)
            return
        const t0 = root.timeOf(r.x)
        const t1 = root.timeOf(r.x + r.width)
        const targets = []
        let yCursor = -list.contentY
        for (const row of root.rows) {
            const h = row.type === "prop" ? Theme.rowHeight - 4 : Theme.rowHeight
            const rowTop = yCursor
            const rowBottom = yCursor + h
            yCursor = rowBottom
            if (rowBottom < r.y || rowTop > r.y + r.height)
                continue
            if (row.type === "prop")
                targets.push(row.data.channel)
            else
                targets.push(row.track)
        }
        if (targets.length > 0)
            root.keys.selectBetween(targets, t0, t1, mode)
        else if (mode === "replace")
            root.keys.clearSelection()
        root.keys.graphChannels = []
    }
    function cancelMarquee() {
        timelineMarquee.active = false
    }
    // Live trim / shift preview for unified rig layer bars (no C++ spam while dragging).
    property string trimRigId: ""
    property string trimEdge: "" // "in", "out", "shift"
    property real trimInPreview: 0
    property real trimOutPreview: 0
    function snapTime(t) {
        const fps = root.frameRate > 0 ? root.frameRate : 30
        return Math.round(t * fps) / fps
    }
    // U, as in After Effects: twirls open the selected layers and rigs (all
    // of them when nothing is selected) to show their keyframed properties;
    // again, when they are all open, closes them.
    function revealAnimated() {
        const toggle = root.keys.animatedTracksToggle(Object.keys(root.expanded))
        if (toggle.tracks.length === 0)
            return false
        const next = Object.assign({}, root.expanded)
        for (const t of toggle.tracks)
            next[t] = toggle.open
        root.setExpanded(next)
        return true
    }
    // The selection's names for a row (SceneViewModel.clickItem): layers and
    // rigs, as the Timeline shows them.
    function itemOf(row) {
        return row.type === "layer" ? "obj:" + row.data.objectId : row.type === "rig" ? "rig:" + row.data.rigId : ""
    }
    function clickItem(item, modifiers) {
        const shift = modifiers & Qt.ShiftModifier
        const ctrl = modifiers & Qt.ControlModifier
        root.sceneModel.clickItem(item, shift ? (ctrl ? "rangeAdd" : "range") : ctrl ? "toggle" : "replace",
                                  shift ? root.rows.map(root.itemOf).filter(i => i.length > 0) : [])
    }
    // Pressing a rig's bar: a selection it is part of stays, to be moved.
    function pressBar(item, modifiers) {
        if ((modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) || !root.selectedMap[item])
            root.clickItem(item, modifiers)
    }
    readonly property var selectedMap: {
        const out = {}
        for (const i of root.sceneModel.selectedItems)
            out[i] = true
        return out
    }
    function setExpanded(map) { root.keys.expandedTracks = Object.keys(map).filter(t => map[t]) }
    function toggleExpanded(track) {
        const next = Object.assign({}, root.expanded)
        next[track] = !next[track]
        root.setExpanded(next)
    }
    // The rows (KeyframeEditor.timelineRows), taken over when they change.
    function takeRows() {
        // A new model scrolls the list to the top: keep where it was.
        const y = list.contentY
        root.rows = Array.from(root.keys.timelineRows)
        list.contentY = y
        Qt.callLater(() => list.contentY = Math.max(0, Math.min(list.contentY, list.contentHeight - list.height)))
    }
    // Copied into plain script objects: a list or map from C++ is converted
    // again on every read, and every key's mark reads this.
    readonly property var selectedTimes: Object.assign({}, root.keys.selectedTimes)
    function isKeySelected(track, time) {
        const m = root.selectedTimes[track]
        return !!m && !!m[Math.round(time * 1000)]
    }
    function keyEdit(error) {
        if (error.length > 0)
            root.keyNote = error
    }
    property string keyNote
    Connections {
        target: root.keys
        function onChanged() { root.keyNote = "" }
        function onTimelineRowsChanged() { root.takeRows() }
    }
    Component.onCompleted: takeRows()

    // Horizontal zoom: pixels per second; 0 fits the comp to the width.
    property real zoom: 0
    readonly property real fitPxPerSec: Math.max(1, (lane.width - 2 * pad) / duration)
    readonly property real maxZoomPxPerSec: 4000
    readonly property real pxPerSec: zoom > 0 ? zoom : fitPxPerSec
    readonly property real zoomRatio: Math.max(1, maxZoomPxPerSec / fitPxPerSec)
    readonly property real zoomSliderValue: zoom <= 0 || zoomRatio <= 1.0001
                                          ? 0
                                          : Math.max(0, Math.min(1, Math.log(pxPerSec / fitPxPerSec) / Math.log(zoomRatio)))
    readonly property real pad: 10
    readonly property real contentWidth: duration * pxPerSec + 2 * pad
    property real scrollX: 0

    readonly property GraphEditor graph: graphEditor

    function fitTime() {
        zoom = 0
        scrollX = 0
    }
    function zoomAnchorX() {
        const ph = xOf(time)
        return (ph >= 0 && ph <= lane.width) ? ph : lane.width * 0.5
    }
    function zoomStep(factor) {
        zoomAt(factor, zoomAnchorX())
    }
    function setZoomSlider(v) {
        if (v <= 0.005 || zoomRatio <= 1.0001) {
            zoom = 0
            scrollX = 0
            return
        }
        const target = fitPxPerSec * Math.pow(zoomRatio, Math.min(1, Math.max(0, v)))
        zoomAt(target / pxPerSec, zoomAnchorX())
    }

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
        if (!(factor > 0) || !isFinite(factor))
            return
        const t = (anchorX + scrollX - pad) / pxPerSec
        const fit = fitPxPerSec
        const next = Math.min(Math.max(pxPerSec * factor, fit), maxZoomPxPerSec)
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
                 : keyMouse.containsMouse ? Theme.textOnAccent
                 : mark.dim ? Theme.textSecondary : Theme.keyframe
            // Filled blue is selected; a blue outline is an edit not in After Effects yet.
            border.width: mark.edited && !mark.selected ? 2 : 1
            border.color: mark.selected ? Theme.textOnAccent : mark.edited ? Theme.accent : Theme.windowBackground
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
    count: root.sceneModel.hasScene ? (root.timeline.trackCount || 0) : -1

    headerTools: [
        Row {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            visible: root.sceneModel.hasScene
            spacing: Theme.spacingSm
            rightPadding: Theme.spacingXs

            ToolbarButton {
                implicitHeight: 24
                iconName: "stepBack"
                toolTipText: qsTr("Previous frame%1").arg(Keymap.hint("time.previousFrame"))
                onClicked: root.sceneModel.stepFrames(-1)
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: root.sceneModel.playing ? "pause" : "play"
                checked: root.sceneModel.playing
                toolTipText: (root.sceneModel.playing ? qsTr("Pause") : qsTr("Play the comp in SpatialAe, looping"))
                             + Keymap.hint("time.play")
                onClicked: root.sceneModel.playing = !root.sceneModel.playing
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: "stepForward"
                toolTipText: qsTr("Next frame%1").arg(Keymap.hint("time.nextFrame"))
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
                ToolTip.text: qsTr("SpatialAe's playhead. After Effects was read at %1; its own time does not move. Double-click to go back to it.")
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
                             .arg(Keymap.text("keys.graphEditor"))
                onClicked: root.graphOpen = !root.graphOpen
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: "fit"
                checked: root.zoom === 0
                toolTipText: qsTr("Fit the comp's duration to the width (Alt+wheel or Ctrl+wheel zooms, wheel over the ruler scrolls)")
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

            // Windowed ticks: only create QML items for ticks currently visible on screen.
            readonly property int firstMajor: Math.max(0, Math.floor(root.timeOf(-80) / root.tickStep))
            readonly property int lastMajor: Math.min(Math.floor(root.duration / root.tickStep),
                                                      Math.ceil(root.timeOf(ruler.width + 10) / root.tickStep))
            readonly property int majorCount: Math.max(0, lastMajor - firstMajor + 1)
            readonly property real minorStep: root.tickStep / 5
            readonly property int firstMinor: Math.max(0, Math.floor(root.timeOf(-4) / minorStep))
            readonly property int lastMinor: Math.min(Math.floor(root.duration / minorStep),
                                                      Math.ceil(root.timeOf(ruler.width + 4) / minorStep))
            readonly property int minorCount: Math.max(0, lastMinor - firstMinor + 1)

            Repeater {
                model: ruler.majorCount
                delegate: Item {
                    required property int index
                    readonly property int tickIndex: ruler.firstMajor + index
                    readonly property real t: tickIndex * root.tickStep
                    x: root.xOf(t)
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
                model: ruler.minorCount
                delegate: Rectangle {
                    required property int index
                    readonly property int tickIndex: ruler.firstMinor + index
                    x: root.xOf(tickIndex * ruler.minorStep)
                    visible: tickIndex % 5 !== 0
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
            WheelHandler {
                id: rulerAltZoom
                acceptedModifiers: Qt.AltModifier
                orientation: Qt.Horizontal // Windows: Alt turns the wheel sideways
                onWheel: e => root.zoomAt((e.angleDelta.x || e.angleDelta.y) > 0 ? 1.25 : 0.8, rulerAltZoom.point.position.x)
            }
            WheelHandler {
                id: rulerCtrlZoom
                acceptedModifiers: Qt.ControlModifier
                onWheel: e => root.zoomAt(e.angleDelta.y > 0 ? 1.25 : 0.8, rulerCtrlZoom.point.position.x)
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

        // Tracks: layers, then camera rigs; under an open track its animated
        // properties, one row of keys each.
        ListView {
            id: list
            anchors.top: ruler.bottom
            anchors.topMargin: 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: bottomBar.top
            visible: !root.graphOpen
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.rows
            ScrollBar.vertical: StyledScrollBar {}

            // Empty space (both name column and lanes): click clears selection; drag in lanes draws marquee.
            MouseArea {
                id: emptyMarqueeMouse
                x: 0
                width: list.width
                height: list.height
                z: -1
                acceptedButtons: Qt.LeftButton
                preventStealing: true
                property point pressAt
                property bool draggingMarquee: false
                onPressed: mouse => {
                    list.forceActiveFocus()
                    pressAt = Qt.point(mouse.x, mouse.y)
                    draggingMarquee = false
                }
                onPositionChanged: mouse => {
                    if (!pressed || pressAt.x < Theme.timelineNameWidth)
                        return
                    if (!draggingMarquee && (Math.abs(mouse.x - pressAt.x) >= 4 || Math.abs(mouse.y - pressAt.y) >= 4)) {
                        draggingMarquee = true
                        root.startMarquee(pressAt.x - Theme.timelineNameWidth, pressAt.y, mouse.modifiers)
                    }
                    if (draggingMarquee)
                        root.updateMarquee(mouse.x - Theme.timelineNameWidth, mouse.y)
                }
                onReleased: {
                    if (draggingMarquee)
                        root.finishMarquee()
                    else
                        root.clearSelection()
                    draggingMarquee = false
                }
                onCanceled: {
                    root.cancelMarquee()
                    draggingMarquee = false
                }
            }

            delegate: Item {
                id: track
                required property var modelData
                required property int index
                readonly property string type: modelData.type
                readonly property var info: modelData.data
                readonly property bool isProp: type === "prop"
                readonly property bool selected: !isProp ? !!root.selectedMap[root.itemOf(modelData)]
                                               : root.keys.graphChannels.indexOf(info.channel) >= 0
                readonly property color tint: type === "rig" ? Theme.cameraRig
                                            : type === "layer" ? Theme.kindColor(info.kind) : Theme.textSecondary
                readonly property bool canOpen: type === "layer" ? (info.keys || []).length > 0
                                              : type === "rig" ? info.keyCount > 0 || info.motionLayers > 0 : false
                // A motion layer of a rig value that is turned off.
                readonly property bool muted: isProp && !!info.motionLayer && !info.enabled
                width: list.width
                height: isProp ? Theme.rowHeight - 4 : Theme.rowHeight

                Rectangle {
                    anchors.fill: parent
                    color: track.selected ? (trackMouse.containsMouse ? Theme.selectionHover : Theme.selection)
                         : trackMouse.containsMouse ? Theme.rowHover
                         : track.isProp ? Theme.surfaceSunken
                         : track.index % 2 ? Qt.rgba(1, 1, 1, 0.012) : "transparent"
                }
                Rectangle {
                    visible: track.selected && !track.isProp
                    width: 3
                    height: parent.height
                    color: track.type === "rig" ? Theme.cameraRig : Theme.selectionMark
                }

                MouseArea {
                    id: trackMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: mouseX >= Theme.timelineNameWidth
                    property point pressAt
                    property bool draggingMarquee: false
                    onPressed: mouse => {
                        pressAt = Qt.point(mouse.x, mouse.y)
                        draggingMarquee = false
                    }
                    onPositionChanged: mouse => {
                        if (!(mouse.buttons & Qt.LeftButton) || mouse.x < Theme.timelineNameWidth)
                            return
                        const p = mapToItem(list, mouse.x, mouse.y)
                        const p0 = mapToItem(list, pressAt.x, pressAt.y)
                        if (!draggingMarquee && (Math.abs(p.x - p0.x) >= 4 || Math.abs(p.y - p0.y) >= 4)) {
                            draggingMarquee = true
                            root.startMarquee(p0.x - Theme.timelineNameWidth, p0.y, mouse.modifiers)
                        }
                        if (draggingMarquee)
                            root.updateMarquee(p.x - Theme.timelineNameWidth, p.y)
                    }
                    onReleased: {
                        if (draggingMarquee) {
                            root.finishMarquee()
                            draggingMarquee = false
                        }
                    }
                    onCanceled: {
                        if (draggingMarquee) {
                            root.cancelMarquee()
                            draggingMarquee = false
                        }
                    }
                    onClicked: mouse => {
                        if (draggingMarquee)
                            return
                        if (!track.isProp) {
                            // As in the Scene panel: Shift selects the range of
                            // layers and rigs, Ctrl toggles; keyframes are
                            // deselected.
                            root.clickItem(root.itemOf(track.modelData), mouse.modifiers)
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
                        name: track.info.motionLayer ? "stack" : "stopwatch"
                        size: 12
                        color: track.muted ? Theme.textDisabled
                             : track.info.motionLayer ? Theme.cameraRig : Theme.keyframeAnimated
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - x - (lockIcon.visible ? 18 : 0) - (editDot.visible ? 12 : 0)
                               - (flatTag.visible ? flatTag.width + Theme.spacingXs : 0)
                               - (muteEye.visible ? muteEye.width + Theme.spacingXs : 0)
                        text: track.info.name !== undefined ? track.info.name : (track.info.label || "")
                        elide: Text.ElideRight
                        color: track.isProp ? (track.info.editable && !track.muted ? Theme.textPrimary : Theme.textDisabled)
                             : track.type === "layer" && !track.info.shown ? Theme.textDisabled : Theme.textPrimary
                        font.family: Theme.fontFamily
                        font.pixelSize: track.isProp ? Theme.fontSizeSm : Theme.fontSizeMd
                        font.weight: track.selected && !track.isProp ? Font.DemiBold : Font.Normal
                    }
                    // After Effects 2D layers, as in the Scene panel.
                    Tag {
                        id: flatTag
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.type === "layer" && !!track.info.flat
                        text: "2D"
                        tint: Theme.kindColor("2D layer")
                    }
                    // Turns a motion layer off and on.
                    Item {
                        id: muteEye
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.isProp && !!track.info.motionLayer
                        width: 16
                        height: 16
                        Icon {
                            anchors.centerIn: parent
                            name: track.muted ? "eyeOff" : "eye"
                            size: 12
                            color: muteMouse.containsMouse ? Theme.textPrimary
                                 : track.muted ? Theme.textDisabled : Theme.textSecondary
                        }
                        MouseArea {
                            id: muteMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: root.rigs.setMotionLayerEnabled(track.info.rigId, track.info.rigTrack, track.muted)
                            ToolTip.visible: containsMouse
                            ToolTip.delay: 600
                            ToolTip.text: track.muted ? qsTr("Turn this motion layer on")
                                                      : qsTr("Turn this motion layer off: it adds nothing, and Commit leaves it out")
                        }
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

                    // Unified rig layer bar: draggable body + left/right edge trim handles (AE-style in/out points).
                    Item {
                        id: rigBar
                        visible: track.type === "rig"
                        readonly property bool trimming: track.type === "rig" && root.trimRigId === track.info.rigId
                        readonly property real curIn: track.type !== "rig" ? 0
                                                     : trimming ? root.trimInPreview
                                                     : (track.info.inPoint !== undefined ? track.info.inPoint : 0)
                        readonly property real curOut: track.type !== "rig" ? root.duration
                                                      : trimming ? root.trimOutPreview
                                                      : (track.info.outPoint !== undefined ? track.info.outPoint : root.duration)
                        readonly property real x0: root.xOf(Math.max(0, curIn))
                        readonly property real x1: root.xOf(Math.min(root.duration, curOut))
                        readonly property color barTint: track.type === "rig" && track.info.mode === "path"
                                                         ? Theme.cameraPath : Theme.cameraRig
                        x: x0
                        width: Math.max(10, x1 - x0)
                        anchors.verticalCenter: parent.verticalCenter
                        height: 14

                        Rectangle {
                            anchors.fill: parent
                            radius: 3
                            color: Qt.rgba(rigBar.barTint.r, rigBar.barTint.g, rigBar.barTint.b,
                                           track.selected ? 0.36 : 0.22)
                            border.width: 1
                            border.color: Qt.rgba(rigBar.barTint.r, rigBar.barTint.g, rigBar.barTint.b,
                                                  track.selected ? 0.9 : 0.5)
                        }
                        // Drag bar body to shift rig bar + keyframes.
                        MouseArea {
                            id: rigBarMove
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            hoverEnabled: true
                            preventStealing: true
                            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                            property real pressX
                            property real startIn
                            property real startOut
                            onPressed: mouse => {
                                root.pressBar("rig:" + track.info.rigId, mouse.modifiers)
                                pressX = mapToItem(laneItem, mouse.x, 0).x
                                startIn = track.info.inPoint !== undefined ? track.info.inPoint : 0
                                startOut = track.info.outPoint !== undefined ? track.info.outPoint : root.duration
                                root.trimRigId = track.info.rigId
                                root.trimEdge = "shift"
                                root.trimInPreview = startIn
                                root.trimOutPreview = startOut
                            }
                            onPositionChanged: mouse => {
                                if (!pressed)
                                    return
                                const dx = mapToItem(laneItem, mouse.x, 0).x - pressX
                                let delta = root.snapTime(dx / root.pxPerSec)
                                if (startIn + delta < 0) delta = -startIn
                                if (startOut + delta > root.duration) delta = root.duration - startOut
                                root.trimInPreview = startIn + delta
                                root.trimOutPreview = startOut + delta
                            }
                            onReleased: {
                                const delta = root.trimInPreview - startIn
                                root.trimRigId = ""
                                root.trimEdge = ""
                                if (Math.abs(delta) > 1e-6)
                                    root.rigs.shiftRig(track.info.rigId, delta)
                            }
                            onCanceled: { root.trimRigId = ""; root.trimEdge = "" }
                            ToolTip.visible: containsMouse && !pressed
                            ToolTip.delay: 400
                            ToolTip.text: qsTr("%1 \u2013 %2 \u00b7 drag bar to shift \u00b7 drag edges to trim in/out")
                                              .arg(root.sceneModel.timecodeAt(rigBar.curIn))
                                              .arg(root.sceneModel.timecodeAt(rigBar.curOut))
                        }
                        // Left trim edge (In point).
                        Rectangle {
                            anchors.left: parent.left
                            width: 6
                            height: parent.height
                            radius: 2
                            color: leftTrimMouse.containsMouse || leftTrimMouse.pressed ? rigBar.barTint : "transparent"
                            opacity: 0.7
                            MouseArea {
                                id: leftTrimMouse
                                anchors.fill: parent
                                anchors.leftMargin: -2
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SizeHorCursor
                                property real pressX
                                property real startIn
                                property real startOut
                                onPressed: mouse => {
                                    root.pressBar("rig:" + track.info.rigId, mouse.modifiers)
                                    pressX = mapToItem(laneItem, mouse.x, 0).x
                                    startIn = track.info.inPoint !== undefined ? track.info.inPoint : 0
                                    startOut = track.info.outPoint !== undefined ? track.info.outPoint : root.duration
                                    root.trimRigId = track.info.rigId
                                    root.trimEdge = "in"
                                    root.trimInPreview = startIn
                                    root.trimOutPreview = startOut
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed)
                                        return
                                    const fd = root.frameRate > 0 ? 1.0 / root.frameRate : 1.0 / 30.0
                                    const dx = mapToItem(laneItem, mouse.x, 0).x - pressX
                                    root.trimInPreview = Math.max(0, Math.min(startOut - fd, root.snapTime(startIn + dx / root.pxPerSec)))
                                }
                                onReleased: {
                                    const nextIn = root.trimInPreview
                                    const nextOut = root.trimOutPreview
                                    root.trimRigId = ""
                                    root.trimEdge = ""
                                    root.rigs.setRigSpan(track.info.rigId, nextIn, nextOut)
                                }
                                onCanceled: { root.trimRigId = ""; root.trimEdge = "" }
                            }
                        }
                        // Right trim edge (Out point).
                        Rectangle {
                            anchors.right: parent.right
                            width: 6
                            height: parent.height
                            radius: 2
                            color: rightTrimMouse.containsMouse || rightTrimMouse.pressed ? rigBar.barTint : "transparent"
                            opacity: 0.7
                            MouseArea {
                                id: rightTrimMouse
                                anchors.fill: parent
                                anchors.rightMargin: -2
                                hoverEnabled: true
                                preventStealing: true
                                cursorShape: Qt.SizeHorCursor
                                property real pressX
                                property real startIn
                                property real startOut
                                onPressed: mouse => {
                                    root.pressBar("rig:" + track.info.rigId, mouse.modifiers)
                                    pressX = mapToItem(laneItem, mouse.x, 0).x
                                    startIn = track.info.inPoint !== undefined ? track.info.inPoint : 0
                                    startOut = track.info.outPoint !== undefined ? track.info.outPoint : root.duration
                                    root.trimRigId = track.info.rigId
                                    root.trimEdge = "out"
                                    root.trimInPreview = startIn
                                    root.trimOutPreview = startOut
                                }
                                onPositionChanged: mouse => {
                                    if (!pressed)
                                        return
                                    const fd = root.frameRate > 0 ? 1.0 / root.frameRate : 1.0 / 30.0
                                    const dx = mapToItem(laneItem, mouse.x, 0).x - pressX
                                    root.trimOutPreview = Math.min(root.duration, Math.max(startIn + fd, root.snapTime(startOut + dx / root.pxPerSec)))
                                }
                                onReleased: {
                                    const nextIn = root.trimInPreview
                                    const nextOut = root.trimOutPreview
                                    root.trimRigId = ""
                                    root.trimEdge = ""
                                    root.rigs.setRigSpan(track.info.rigId, nextIn, nextOut)
                                }
                                onCanceled: { root.trimRigId = ""; root.trimEdge = "" }
                            }
                        }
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
                            selected: root.isKeySelected(track.isProp ? track.info.channel : track.modelData.track,
                                                         modelData.time)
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
            WheelHandler {
                id: altZoomWheel
                acceptedModifiers: Qt.AltModifier
                orientation: Qt.Horizontal // Windows: Alt turns the wheel sideways
                onWheel: e => root.zoomAt((e.angleDelta.x || e.angleDelta.y) > 0 ? 1.25 : 0.8,
                                          altZoomWheel.point.position.x - Theme.timelineNameWidth)
            }
            PinchHandler {
                id: listPinch
                target: null
                onScaleChanged: delta => {
                    if (delta > 0 && Math.abs(delta - 1.0) > 1e-4)
                        root.zoomAt(delta, listPinch.centroid.position.x - Theme.timelineNameWidth)
                }
            }
        }

        // The Graph Editor, in place of the tracks.
        GraphEditor {
            id: graphEditor
            anchors.top: ruler.bottom
            anchors.topMargin: 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: bottomBar.top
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

            // Lightweight AE-style marquee box over the timeline lanes (zero Canvas repaints).
            Rectangle {
                visible: !root.graphOpen && timelineMarquee.active
                readonly property rect mr: timelineMarquee.rect()
                x: mr.x
                y: body.rulerHeight + 1 + mr.y
                width: mr.width
                height: mr.height
                z: 3
                color: Qt.rgba(Theme.keyframeSelected.r, Theme.keyframeSelected.g, Theme.keyframeSelected.b, 0.15)
                border.width: 1
                border.color: Theme.keyframeSelected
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

        // Bottom bar: After Effects-style horizontal zoom controls (shared by Timeline & Graph Editor) + scrollbar.
        Rectangle {
            id: bottomBar
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 24
            color: Theme.panelBackground

            Rectangle {
                anchors.top: parent.top
                width: parent.width
                height: 1
                color: Theme.divider
            }

            Row {
                id: zoomControls
                x: Theme.spacingSm
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.timelineNameWidth - Theme.spacingSm * 2
                spacing: Theme.spacingXxs

                ToolbarButton {
                    implicitWidth: 20
                    implicitHeight: 18
                    text: "\u2212"
                    enabled: root.zoom > 0
                    toolTipText: qsTr("Zoom out horizontally (Alt+wheel down)")
                    onClicked: root.zoomStep(0.75)
                }
                StyledSlider {
                    id: zoomSlider
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 20 * 2 - zoomLabel.width - Theme.spacingXxs * 3
                    height: 18
                    from: 0
                    to: 1
                    onMoved: root.setZoomSlider(value)
                    Binding {
                        target: zoomSlider
                        property: "value"
                        value: root.zoomSliderValue
                        when: !zoomSlider.pressed
                    }
                    ToolTip.visible: hovered || pressed
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Horizontal zoom (Alt+wheel, Ctrl+wheel, or pinch)")
                }
                ToolbarButton {
                    implicitWidth: 20
                    implicitHeight: 18
                    text: "+"
                    enabled: root.pxPerSec < root.maxZoomPxPerSec - 0.5
                    toolTipText: qsTr("Zoom in horizontally (Alt+wheel up)")
                    onClicked: root.zoomStep(1.3333)
                }
                Text {
                    id: zoomLabel
                    anchors.verticalCenter: parent.verticalCenter
                    width: 36
                    horizontalAlignment: Text.AlignRight
                    text: root.zoom <= 0 ? qsTr("Fit") : (Math.round(root.pxPerSec / root.fitPxPerSec * 100) + "%")
                    color: zoomLabelMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSizeXs
                    MouseArea {
                        id: zoomLabelMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.zoom = 0
                            root.scrollX = 0
                        }
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 400
                        ToolTip.text: qsTr("Click to fit the full composition width")
                    }
                }
            }

            Rectangle {
                x: Theme.timelineNameWidth
                width: 1
                height: parent.height
                color: Theme.divider
            }

            StyledScrollBar {
                id: hScroll
                anchors.left: parent.left
                anchors.leftMargin: Theme.timelineNameWidth + 1
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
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
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        title: qsTr("No timeline")
        message: qsTr("Layer spans and keyframes of the After Effects comp appear here.")
    }
    FileDrop {
        objectName: "timelineDrop"
        anchors.fill: parent
        enabled: root.sceneModel.hasScene
        onFilesDropped: files => root.filesDropped(files)
    }
}
