import QtQuick
import QtQuick.Controls

// The Graph Editor (the Timeline's second view): the value or speed graph
// of animated properties, as After Effects draws them, from
// KeyframeEditor.graph(). It shows the properties picked in the Timeline
// (a property's name), or those of the selected keys.
//
// Keys: click selects (Shift adds, Ctrl toggles), drag across empty space
// selects inside a box, dragging a key retimes the selected keys (whole
// frames). Handles of the selected keys: drag to change the ease's
// influence (horizontal) and speed (vertical); Shift locks to the direction
// moved first, Ctrl keeps both sides' speeds equal, Escape cancels. One
// undo step per drag. Everything is the same temporal ease After Effects
// keeps (speed and influence per side), so it commits as it shows.
//
// Time runs as in the Timeline (pxPerSec, scrollX): the ruler and the
// playhead above and over it stay valid.
Item {
    id: root

    required property SceneViewModel sceneModel
    readonly property KeyframeEditor keys: sceneModel.keys
    // The Timeline's time mapping.
    property real pxPerSec: 100
    property real scrollX: 0
    property real pad: 10
    // Asks the Timeline to zoom time about a lane x, or to scroll it.
    signal zoomRequested(real factor, real laneX)
    signal scrollRequested(real dx)

    property string mode: "value" // or "speed"
    property var graphData: ({ curves: [], channels: [], tMin: 0, tMax: 1, vMin: 0, vMax: 1 })
    // The value range shown; refitted unless a drag is under way.
    property real vLo: 0
    property real vHi: 1
    property bool autoFit: true
    // An ease handle is being dragged: Escape puts it back.
    property bool handleDragging: false
    onHandleDraggingChanged: Keymap.setDragging(root, root.handleDragging)
    function cancelDrag() {
        handleThrottle.stop()
        root.pendingHandleMove = null
        handleDrag.active = false
        root.keys.cancelHandleDrag()
        root.readout = ""
        root.refresh()
    }
    function fitToView() {
        root.autoFit = true
        root.refresh()
    }
    function toggleSpeed() {
        root.mode = root.mode === "speed" ? "value" : "speed"
    }
    // Live readout while a handle is dragged.
    property string readout
    property point readoutAt
    // Marquee-selected ease handles: array of "keyId|side|dimension" strings.
    property var selectedHandles: []
    function handleToken(keyId, side, dim) { return keyId + "|" + side + "|" + dim }
    function isHandleSelected(keyId, side, dim) {
        return root.selectedHandles.indexOf(handleToken(keyId, side, dim)) >= 0
    }
    // Throttled handle drag state (~30 Hz updates during drag; exact final on release).
    property var pendingHandleMove: null
    Timer {
        id: handleThrottle
        interval: 33
        onTriggered: {
            if (root.pendingHandleMove) {
                const m = root.pendingHandleMove
                root.pendingHandleMove = null
                root.applyHandleMove(m)
            }
        }
    }
    function applyHandleMove(m) {
        const r = root.keys.dragHandles(m.keyId, m.side, m.dimension, root.mode, m.t, m.v, m.lock, m.smooth, m.snap)
        if (r.ok) {
            const count = r.count || 1
            root.readout = (count > 1 ? qsTr("%1 handles  \u00b7  ").arg(count) : "")
                + qsTr("Influence %1%  \u00b7  Speed %2 %3%4%5").arg(r.influence.toFixed(1))
                      .arg(root.format(r.speed)).arg(r.unit || "")
                      .arg(m.lock === "influence" ? qsTr("  \u00b7  influence only")
                           : m.lock === "speed" ? qsTr("  \u00b7  speed only") : "")
                      .arg(r.snapped ? qsTr("  \u00b7  zero speed (Alt: no snap)") : "")
        } else {
            root.readout = r.why || ""
        }
        root.readoutAt = Qt.point(m.mx + 14, m.my + 14)
    }

    function xOf(t) { return root.pad + t * root.pxPerSec - root.scrollX }
    function timeOf(x) { return (x - root.pad + root.scrollX) / root.pxPerSec }
    readonly property real plotTop: 14
    readonly property real plotBottom: canvas.height - 14
    function yOf(v) { return root.plotBottom - (v - root.vLo) / (root.vHi - root.vLo) * (root.plotBottom - root.plotTop) }
    function valueOf(y) { return root.vLo + (root.plotBottom - y) / (root.plotBottom - root.plotTop) * (root.vHi - root.vLo) }

    function colorFor(index) {
        const curves = root.graphData.curves || []
        const c = curves[index]
        if (!c)
            return Theme.textSecondary
        // The same axis of another channel (a stacked motion layer): lighter.
        let same = 0
        for (let i = 0; i < index; ++i)
            if (curves[i].color === c.color && curves[i].channel !== c.channel)
                ++same
        const shade = 1 + 0.3 * (same % 4)
        switch (c.color) {
        case "x": return Qt.lighter(Theme.axisX, shade)
        case "y": return Qt.lighter(Theme.axisY, shade)
        case "z": return Qt.lighter(Theme.axisZ, shade)
        case "w": return Qt.lighter(Theme.graphW, shade)
        }
        // One-dimensional curves: told apart when there are several.
        let ordinal = 0, count = 0
        for (let i = 0; i < curves.length; ++i) {
            if (curves[i].color === "a" || !curves[i].color) {
                if (i < index)
                    ++ordinal
                ++count
            }
        }
        if (count <= 1)
            return Theme.graphSpeed
        const palette = [Theme.cameraRig, Theme.cameraPath, Theme.graphW, Theme.axisZ, Theme.axisY, Theme.axisX, Theme.graphSpeed]
        return palette[ordinal % palette.length]
    }

    function refresh() {
        if (!root.visible)
            return
        const t0 = root.timeOf(0), t1 = root.timeOf(canvas.width)
        root.graphData = root.keys.graph(root.mode, t0, t1, Math.max(32, Math.round(canvas.width / 2)))
        if (root.autoFit && !handleDrag.active)
            root.fit()
        canvas.requestPaint()
    }
    function fit() {
        let lo = root.graphData.vMin, hi = root.graphData.vMax
        if (!isFinite(lo) || !isFinite(hi)) {
            lo = 0
            hi = 1
        }
        if (root.mode === "speed")
            lo = Math.min(lo, 0)
        let span = hi - lo
        if (span < 1e-6) {
            span = Math.max(1, Math.abs(hi) * 0.2)
            lo -= span / 2
            hi += span / 2
        }
        root.vLo = lo - span * 0.08
        root.vHi = hi + span * 0.08
    }
    // A "nice" grid step for a span drawn over `pixels`.
    function niceStep(span, pixels, minGap) {
        const raw = span / Math.max(1, pixels / minGap)
        const p = Math.pow(10, Math.floor(Math.log10(raw)))
        for (const m of [1, 2, 5, 10])
            if (m * p >= raw)
                return m * p
        return 10 * p
    }
    function format(v) {
        const a = Math.abs(v)
        return a >= 1000 ? v.toFixed(0) : a >= 10 ? v.toFixed(1) : v.toFixed(2)
    }

    // Coalesce rapid zoom/scroll/resize refreshes so Canvas only re-samples and repaints once per frame.
    Timer {
        id: refreshTimer
        interval: 16
        onTriggered: root.refresh()
    }
    function scheduleRefresh() {
        if (!root.visible)
            return
        if (!refreshTimer.running)
            refreshTimer.start()
    }

    onModeChanged: { root.autoFit = true; refresh() }
    onPxPerSecChanged: scheduleRefresh()
    onScrollXChanged: scheduleRefresh()
    onVisibleChanged: if (visible) { root.autoFit = true; refresh() }
    Connections {
        target: root.keys
        function onChanged() { root.scheduleRefresh() }
        function onSelectionChanged() { root.scheduleRefresh() }
    }
    Connections {
        target: root.sceneModel
        function onSceneChanged() { root.scheduleRefresh() }
    }

    // --- Left column: graph type, the curves, notes ----------------------------
    Rectangle {
        id: legend
        width: Theme.timelineNameWidth
        height: parent.height
        color: Theme.panelBackground

        Column {
            x: Theme.spacingSm
            y: Theme.spacingSm
            width: parent.width - Theme.spacingSm * 2
            spacing: Theme.spacingXs

            Row {
                spacing: Theme.spacingXxs
                ToolbarButton {
                    text: qsTr("Value")
                    checked: root.mode === "value"
                    toolTipText: qsTr("Value graph: each value over time (one curve per dimension)")
                    onClicked: root.mode = "value"
                }
                ToolbarButton {
                    text: qsTr("Speed")
                    checked: root.mode === "speed"
                    toolTipText: qsTr("Speed graph: how fast each value changes; a motion path is one curve, its speed along the path")
                    onClicked: root.mode = "speed"
                }
                ToolbarButton {
                    iconName: "fit"
                    checked: root.autoFit
                    toolTipText: qsTr("Fit the curves to the height (on: keeps fitting as they change)")
                    onClicked: {
                        root.autoFit = !root.autoFit
                        if (root.autoFit)
                            root.refresh()
                    }
                }
            }
            Repeater {
                model: (root.graphData.curves || []).length
                delegate: Row {
                    id: legendRow
                    required property int index
                    readonly property var curve: root.graphData.curves[index] || ({})
                    spacing: Theme.spacingXs
                    width: parent.width
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 10
                        height: 3
                        radius: 1
                        color: root.colorFor(legendRow.index)
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 10 - Theme.spacingXs
                        text: legendRow.curve.label + (legendRow.curve.unit ? "  (" + legendRow.curve.unit + ")" : "")
                        elide: Text.ElideRight
                        color: legendRow.curve.editable ? Theme.textPrimary : Theme.textDisabled
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                    }
                }
            }
            Text {
                width: parent.width
                visible: (root.graphData.curves || []).length === 0
                wrapMode: Text.Wrap
                text: qsTr("Select keyframes in the Timeline, or click an animated property's name there, to see its curves.")
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }
            Repeater {
                model: {
                    const notes = []
                    for (const c of (root.graphData.curves || []))
                        if (c.handlesNote && notes.indexOf(c.handlesNote) < 0)
                            notes.push(c.handlesNote)
                    return notes
                }
                delegate: Text {
                    required property string modelData
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: modelData
                    color: Theme.warning
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                }
            }
        }
    }

    // --- Ease strip: one-click eases, presets, copy/paste ----------------------
    Rectangle {
        id: strip
        anchors.left: legend.right
        anchors.right: parent.right
        height: 30
        color: Theme.surfaceSunken
        Flickable {
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingSm
            contentWidth: stripRow.implicitWidth
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Row {
                id: stripRow
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXxs
                Repeater {
                    model: root.keys.easePresets
                    delegate: Row {
                        id: presetItem
                        required property var modelData
                        required property int index
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.spacingXxs
                        // A gap before the curated presets.
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: presetItem.modelData.curated
                                     && (presetItem.index === 0 || !root.keys.easePresets[presetItem.index - 1].curated)
                            width: 1
                            height: 16
                            color: Theme.divider
                        }
                        ToolbarButton {
                            implicitHeight: 24
                            text: presetItem.modelData.name
                            enabled: root.keys.selectionCount > 0
                            toolTipText: {
                                const tips = {
                                    linear: qsTr("Linear: constant speed into and out of the selected keys"),
                                    easyEase: qsTr("Easy Ease%1: both sides slow to a stop, 33% influence").arg(Keymap.hint("keys.easyEase")),
                                    easeIn: qsTr("Easy Ease In%1: slows into the keys").arg(Keymap.hint("keys.easeIn")),
                                    easeOut: qsTr("Easy Ease Out%1: starts slowly out of the keys").arg(Keymap.hint("keys.easeOut")),
                                    hold: qsTr("Hold: the value stays until the next key"),
                                    snappyPop: qsTr("Snappy pop: a fast start out of the key, a soft landing into the next"),
                                    smoothSettle: qsTr("Smooth settle: long, gentle eases on both sides"),
                                    overshoot: qsTr("Strong overshoot: goes past the next key and comes back (not on motion paths, whose speed cannot be negative)")
                                }
                                return tips[presetItem.modelData.id] || presetItem.modelData.name
                            }
                            onClicked: window_keyEdit(root.keys.applyEase(presetItem.modelData.id))
                        }
                    }
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: 16
                    color: Theme.divider
                }
                ToolbarButton {
                    implicitHeight: 24
                    text: qsTr("Copy Ease")
                    enabled: root.keys.selectionCount > 0
                    toolTipText: qsTr("Copy the first selected key's ease%1: influence and speed of each side").arg(Keymap.hint("keys.copyEase"))
                    onClicked: window_keyEdit(root.keys.copyEase())
                }
                ToolbarButton {
                    implicitHeight: 24
                    text: qsTr("Paste Ease")
                    enabled: root.keys.selectionCount > 0 && root.keys.canPasteEase
                    toolTipText: qsTr("Give the selected keys the copied ease%1").arg(Keymap.hint("keys.pasteEase"))
                    onClicked: window_keyEdit(root.keys.pasteEase())
                }
            }
        }
    }
    // A refused edit shows in the readout line.
    function window_keyEdit(error) {
        if (error.length > 0) {
            root.readout = error
            root.readoutAt = Qt.point(8, canvas.height - 24)
            readoutTimer.restart()
        }
    }
    Timer {
        id: readoutTimer
        interval: 4000
        onTriggered: if (!handleDrag.active) root.readout = ""
    }

    // --- The graph ------------------------------------------------------------
    Canvas {
        id: canvas
        anchors.left: legend.right
        anchors.right: parent.right
        anchors.top: strip.bottom
        anchors.bottom: parent.bottom
        renderTarget: Canvas.FramebufferObject
        onWidthChanged: root.scheduleRefresh()
        onHeightChanged: canvas.requestPaint()

        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.fillStyle = Theme.graphBackground
            ctx.fillRect(0, 0, width, height)

            // Value grid and labels.
            const span = root.vHi - root.vLo
            const step = root.niceStep(span, root.plotBottom - root.plotTop, 32)
            ctx.lineWidth = 1
            ctx.font = "10px '" + Theme.monoFamily + "'"
            ctx.textBaseline = "bottom"
            for (let v = Math.ceil(root.vLo / step) * step; v <= root.vHi; v += step) {
                const y = Math.round(root.yOf(v)) + 0.5
                ctx.strokeStyle = Math.abs(v) < step * 1e-6 ? Theme.graphGridStrong : Theme.graphGrid
                ctx.beginPath()
                ctx.moveTo(0, y)
                ctx.lineTo(width, y)
                ctx.stroke()
                ctx.fillStyle = Theme.textDisabled
                ctx.fillText(root.format(v), 4, y - 1)
            }

            const curves = root.graphData.curves || []
            // Curves.
            for (let i = 0; i < curves.length; ++i) {
                const c = curves[i]
                const p = c.points || []
                if (p.length < 4)
                    continue
                ctx.strokeStyle = root.colorFor(i)
                ctx.globalAlpha = c.editable ? 1 : 0.5
                ctx.lineWidth = 1.5
                ctx.beginPath()
                ctx.moveTo(root.xOf(p[0]), root.yOf(p[1]))
                for (let k = 2; k < p.length; k += 2)
                    ctx.lineTo(root.xOf(p[k]), root.yOf(p[k + 1]))
                ctx.stroke()
            }
            ctx.globalAlpha = 1
            // Keys, and the handles of selected keys.
            for (let i = 0; i < curves.length; ++i) {
                const c = curves[i]
                for (const k of (c.keys || [])) {
                    const x = root.xOf(k.t), y = root.yOf(k.v)
                    if (k.selected) {
                        for (const sideName of ["in", "out"]) {
                            const h = k[sideName]
                            if (!h || !h.valid)
                                continue
                            const hx = root.xOf(h.t), hy = root.yOf(h.v)
                            const hSel = root.isHandleSelected(k.id, sideName, c.dimension)
                            ctx.strokeStyle = hSel ? Theme.keyframeSelected : Theme.graphHandle
                            ctx.lineWidth = hSel ? 1.5 : 1
                            ctx.beginPath()
                            ctx.moveTo(x, y)
                            ctx.lineTo(hx, hy)
                            ctx.stroke()
                            ctx.fillStyle = hSel ? Theme.keyframeSelected : Theme.graphHandle
                            ctx.beginPath()
                            ctx.arc(hx, hy, hSel ? 5 : 4, 0, Math.PI * 2)
                            ctx.fill()
                            if (hSel) {
                                ctx.strokeStyle = Theme.textOnAccent
                                ctx.lineWidth = 1
                                ctx.stroke()
                            }
                        }
                    }
                    ctx.fillStyle = k.selected ? Theme.keyframeSelected : Theme.keyframe
                    ctx.strokeStyle = Theme.graphBackground
                    ctx.lineWidth = 1
                    ctx.beginPath()
                    if (k.interpolation === "hold") {
                        ctx.rect(x - 4, y - 4, 8, 8)
                    } else {
                        ctx.moveTo(x, y - 5)
                        ctx.lineTo(x + 5, y)
                        ctx.lineTo(x, y + 5)
                        ctx.lineTo(x - 5, y)
                        ctx.closePath()
                    }
                    ctx.fill()
                    ctx.stroke()
                }
            }
            // Box selection.
            if (marquee.active) {
                ctx.fillStyle = Qt.rgba(Theme.keyframeSelected.r, Theme.keyframeSelected.g, Theme.keyframeSelected.b, 0.15)
                ctx.strokeStyle = Theme.keyframeSelected
                const r = marquee.rect()
                ctx.fillRect(r.x, r.y, r.width, r.height)
                ctx.strokeRect(r.x + 0.5, r.y + 0.5, r.width, r.height)
            }
        }

        // What is under a point: a handle of a selected key first (the
        // larger grab target), then a key.
        function hit(px, py) {
            const curves = root.graphData.curves || []
            let best = null
            let bestD = 1e9
            for (let i = 0; i < curves.length; ++i) {
                const c = curves[i]
                for (const k of (c.keys || [])) {
                    if (k.selected) {
                        for (const side of ["in", "out"]) {
                            const h = k[side]
                            if (!h || !h.valid)
                                continue
                            const d = Math.hypot(root.xOf(h.t) - px, root.yOf(h.v) - py)
                            if (d <= 10 && d < bestD) {
                                bestD = d
                                best = { kind: "handle", key: k, side: side, curve: c }
                            }
                        }
                    }
                }
            }
            if (best)
                return best
            for (let i = 0; i < curves.length; ++i) {
                const c = curves[i]
                for (const k of (c.keys || [])) {
                    const d = Math.hypot(root.xOf(k.t) - px, root.yOf(k.v) - py)
                    if (d <= 8 && d < bestD) {
                        bestD = d
                        best = { kind: "key", key: k, curve: c }
                    }
                }
            }
            return best
        }

        QtObject {
            id: handleDrag
            property bool active: false
            onActiveChanged: root.handleDragging = active
            property var target: null // {key, side, curve}
            property point pressAt
            property string lock: "none"
            property real keyX
            property real keyY
        }
        QtObject {
            id: keyDrag
            property bool active: false
            property real pressX
            property real offset: 0 // seconds
        }
        QtObject {
            id: marquee
            property bool active: false
            property point from
            property point to
            property string selectMode: "replace"
            function rect() {
                return Qt.rect(Math.min(from.x, to.x), Math.min(from.y, to.y),
                               Math.abs(to.x - from.x), Math.abs(to.y - from.y))
            }
        }

        MouseArea {
            id: graphMouse
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton
            property var hovered: null
            cursorShape: handleDrag.active || (hovered && hovered.kind === "handle") ? Qt.CrossCursor
                       : keyDrag.active || (hovered && hovered.kind === "key") ? Qt.SizeHorCursor
                       : Qt.ArrowCursor

            onPressed: mouse => {
                forceActiveFocus()
                const h = canvas.hit(mouse.x, mouse.y)
                const additive = mouse.modifiers & Qt.ShiftModifier
                const toggle = mouse.modifiers & Qt.ControlModifier
                if (h && h.kind === "handle") {
                    const tok = root.handleToken(h.key.id, h.side, h.curve.dimension)
                    const dragList = []
                    if (root.selectedHandles.indexOf(tok) >= 0 && root.selectedHandles.length > 0) {
                        // Move all marquee-selected handles together across properties/keyframes.
                        for (const c of (root.graphData.curves || [])) {
                            for (const k of (c.keys || [])) {
                                for (const s of ["in", "out"]) {
                                    const hk = k[s]
                                    if (hk && hk.valid && root.isHandleSelected(k.id, s, c.dimension))
                                        dragList.push({ keyId: k.id, side: s, dimension: c.dimension })
                                }
                            }
                        }
                    } else if (root.keys.selectionCount > 1) {
                        // Multiple keyframes selected: drag the same side across all of them together.
                        for (const c of (root.graphData.curves || [])) {
                            for (const k of (c.keys || [])) {
                                const hk = k[h.side]
                                if (k.selected && hk && hk.valid)
                                    dragList.push({ keyId: k.id, side: h.side, dimension: c.dimension })
                            }
                        }
                    } else {
                        dragList.push({ keyId: h.key.id, side: h.side, dimension: h.curve.dimension })
                        root.selectedHandles = [tok]
                    }
                    if (!root.keys.beginMultiHandleDrag(dragList, h.key.id, h.side, h.curve.dimension, root.mode)) {
                        root.window_keyEdit(root.keys.message)
                        return
                    }
                    handleDrag.active = true
                    handleDrag.target = h
                    handleDrag.pressAt = Qt.point(mouse.x, mouse.y)
                    handleDrag.lock = "none"
                    handleDrag.keyX = root.xOf(h.key.t)
                    handleDrag.keyY = root.yOf(h.key.v)
                    return
                }
                if (h && h.kind === "key") {
                    // Keep the shown curves while the selection changes.
                    root.keys.graphChannels = root.graphData.channels
                    if (toggle)
                        root.keys.select([h.key.id], "toggle")
                    else if (additive)
                        root.keys.select([h.key.id], "add")
                    else if (!h.key.selected)
                        root.keys.select([h.key.id], "replace")
                    keyDrag.active = !toggle
                    keyDrag.pressX = mouse.x
                    keyDrag.offset = 0
                    return
                }
                marquee.active = true
                marquee.from = Qt.point(mouse.x, mouse.y)
                marquee.to = marquee.from
                marquee.selectMode = toggle ? "toggle" : additive ? "add" : "replace"
            }
            onPositionChanged: mouse => {
                if (handleDrag.active) {
                    let lock = "none"
                    if (mouse.modifiers & Qt.ShiftModifier) {
                        const dx = Math.abs(mouse.x - handleDrag.pressAt.x)
                        const dy = Math.abs(mouse.y - handleDrag.pressAt.y)
                        if (handleDrag.lock === "none" && Math.max(dx, dy) > 3)
                            handleDrag.lock = dx >= dy ? "influence" : "speed"
                        lock = handleDrag.lock
                    } else {
                        handleDrag.lock = "none"
                    }
                    const t = handleDrag.target
                    // Soft snap to zero speed within a few pixels (Alt: off).
                    const snap = (mouse.modifiers & Qt.AltModifier) ? 0
                        : Math.abs(root.valueOf(mouse.y) - root.valueOf(mouse.y + Theme.graphSnapPx))
                    root.pendingHandleMove = {
                        keyId: t.key.id,
                        side: t.side,
                        dimension: t.curve.dimension,
                        t: root.timeOf(mouse.x),
                        v: root.valueOf(mouse.y),
                        lock: lock,
                        smooth: (mouse.modifiers & Qt.ControlModifier) !== 0,
                        snap: snap,
                        mx: mouse.x,
                        my: mouse.y
                    }
                    if (!handleThrottle.running)
                        handleThrottle.start()
                    return
                }
                if (keyDrag.active && pressed) {
                    keyDrag.offset = (mouse.x - keyDrag.pressX) / root.pxPerSec
                    const fps = root.sceneModel.timeline.frameRate || 30
                    const frames = Math.round(keyDrag.offset * fps)
                    root.readout = frames === 0 ? "" : qsTr("%1%2 frame(s)").arg(frames > 0 ? "+" : "").arg(frames)
                    root.readoutAt = Qt.point(mouse.x + 14, mouse.y + 14)
                    return
                }
                if (marquee.active) {
                    marquee.to = Qt.point(mouse.x, mouse.y)
                    canvas.requestPaint()
                    return
                }
                hovered = canvas.hit(mouse.x, mouse.y)
            }
            onReleased: mouse => {
                if (handleDrag.active) {
                    handleThrottle.stop()
                    if (root.pendingHandleMove) {
                        const m = root.pendingHandleMove
                        root.pendingHandleMove = null
                        root.applyHandleMove(m)
                    }
                    handleDrag.active = false
                    root.keys.endHandleDrag()
                    root.readout = ""
                    root.refresh()
                    return
                }
                if (keyDrag.active) {
                    keyDrag.active = false
                    root.readout = ""
                    const fps = root.sceneModel.timeline.frameRate || 30
                    if (Math.abs(keyDrag.offset) >= 0.5 / fps)
                        root.window_keyEdit(root.keys.moveSelected(keyDrag.offset))
                    return
                }
                if (marquee.active) {
                    marquee.active = false
                    const r = marquee.rect()
                    const ids = []
                    const hToks = []
                    for (const c of (root.graphData.curves || [])) {
                        for (const k of (c.keys || [])) {
                            const x = root.xOf(k.t), y = root.yOf(k.v)
                            if (x >= r.x && x <= r.x + r.width && y >= r.y && y <= r.y + r.height && ids.indexOf(k.id) < 0)
                                ids.push(k.id)
                            for (const s of ["in", "out"]) {
                                const hk = k[s]
                                if (k.selected && hk && hk.valid) {
                                    const hx = root.xOf(hk.t), hy = root.yOf(hk.v)
                                    if (hx >= r.x && hx <= r.x + r.width && hy >= r.y && hy <= r.y + r.height) {
                                        const tok = root.handleToken(k.id, s, c.dimension)
                                        if (hToks.indexOf(tok) < 0)
                                            hToks.push(tok)
                                        if (ids.indexOf(k.id) < 0)
                                            ids.push(k.id)
                                    }
                                }
                            }
                        }
                    }
                    if (marquee.selectMode === "replace") {
                        root.selectedHandles = hToks
                    } else if (marquee.selectMode === "add") {
                        const next = root.selectedHandles.slice()
                        for (const tok of hToks)
                            if (next.indexOf(tok) < 0) next.push(tok)
                        root.selectedHandles = next
                    } else if (marquee.selectMode === "toggle") {
                        const next = root.selectedHandles.slice()
                        for (const tok of hToks) {
                            const at = next.indexOf(tok)
                            if (at >= 0) next.splice(at, 1)
                            else next.push(tok)
                        }
                        root.selectedHandles = next
                    }
                    root.keys.graphChannels = root.graphData.channels
                    if (ids.length > 0 || marquee.selectMode === "replace")
                        root.keys.select(ids, marquee.selectMode)
                    canvas.requestPaint()
                }
            }
            onDoubleClicked: mouse => {
                const h = canvas.hit(mouse.x, mouse.y)
                if (h && h.kind === "key")
                    root.sceneModel.setTime(h.key.t)
            }
            onCanceled: {
                handleThrottle.stop()
                root.pendingHandleMove = null
                if (handleDrag.active) {
                    handleDrag.active = false
                    root.keys.cancelHandleDrag()
                }
                keyDrag.active = false
                marquee.active = false
                root.readout = ""
                root.refresh()
            }
        }
        WheelHandler {
            id: graphWheel
            acceptedModifiers: Qt.ControlModifier
            onWheel: e => root.zoomRequested(e.angleDelta.y > 0 ? 1.25 : 0.8, graphWheel.point.position.x)
        }
        WheelHandler {
            id: graphAltWheel
            acceptedModifiers: Qt.AltModifier
            orientation: Qt.Horizontal // Windows: Alt turns the wheel sideways
            onWheel: e => root.zoomRequested((e.angleDelta.x || e.angleDelta.y) > 0 ? 1.25 : 0.8, graphAltWheel.point.position.x)
        }
        PinchHandler {
            id: graphPinch
            target: null
            onScaleChanged: delta => {
                if (delta > 0 && Math.abs(delta - 1.0) > 1e-4)
                    root.zoomRequested(delta, graphPinch.centroid.position.x)
            }
        }
        WheelHandler {
            acceptedModifiers: Qt.NoModifier
            onWheel: e => root.scrollRequested(-(e.angleDelta.x !== 0 ? e.angleDelta.x : e.angleDelta.y) / 2)
        }

        // The live readout.
        Rectangle {
            visible: root.readout.length > 0
            x: Math.min(root.readoutAt.x, canvas.width - width - 4)
            y: Math.min(root.readoutAt.y, canvas.height - height - 4)
            width: readoutText.implicitWidth + Theme.spacingSm * 2
            height: readoutText.implicitHeight + Theme.spacingXs * 2
            radius: Theme.radiusSm
            color: Theme.overlay
            border.width: 1
            border.color: Theme.border
            Text {
                id: readoutText
                anchors.centerIn: parent
                text: root.readout
                color: Theme.textPrimary
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }
}
