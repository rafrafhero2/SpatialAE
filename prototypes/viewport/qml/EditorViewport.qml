import QtQuick
import QtQuick3D
import QtQuick3D.Helpers

// The prototype editor viewport.
//
// Layers (back to front):
//   1. `view`       main View3D: grid, scene objects (from SceneBridge), links
//   2. `gizmoView`  overlay View3D, transparent, same camera pose: gizmo on top
//   3. `overlay`    2D Qt Quick items: labels, marquee, HUD, axis indicator
//   4. `input`      MouseArea + key handling
//
// The viewport camera is presentation state only. It never writes into the
// scene model unless the user explicitly runs "copy view to camera".
Item {
    id: viewport

    required property ProtoSceneModel sceneModel
    property alias bridge: bridge
    property alias view: view
    property alias gizmoView: gizmoView

    // --- Viewport camera (navigation) state ----------------------------------
    property vector3d target: Qt.vector3d(0, 50, 0)
    property real yaw: 35
    property real pitch: -22
    property real distance: 1500
    property real fov: 45
    property bool orthographic: false
    readonly property real orthoMagnification:
        GizmoMath.matchingOrthoMagnification(distance, fov, Math.max(1, view.height))
    readonly property Camera activeCamera: orthographic ? orthoCam : perspCam

    // --- Tool state -------------------------------------------------------------
    property string tool: "move" // select | move | rotate | scale
    property bool localSpace: false
    property bool showGrid: true
    property bool useInfiniteGrid: false
    property bool showParentLinks: true
    property bool showLabels: true
    property bool showHud: true
    property int instanceCount: 0

    // --- Diagnostics -----------------------------------------------------------
    property real lastPickMs: 0
    property string lastPickInfo: ""
    property string statusText: ""
    property int navigationWrites: 0 // model writes caused by navigation (must stay 0)

    readonly property bool hasSelection: sceneModel.selection.length > 0
    readonly property bool gizmoVisible: hasSelection && tool !== "select"

    // =========================================================================
    // Main 3D view
    // =========================================================================
    View3D {
        id: view
        anchors.fill: parent
        camera: viewport.activeCamera
        renderStats.extendedDataCollectionEnabled: viewport.showHud

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: "#1b1d21"
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High

            InfiniteGrid {
                visible: viewport.showGrid && viewport.useInfiniteGrid
                gridInterval: 100
            }
        }

        Node {
            id: cameraRig
            position: viewport.target
            eulerRotation: Qt.vector3d(viewport.pitch, viewport.yaw, 0)

            PerspectiveCamera {
                id: perspCam
                z: viewport.distance
                fieldOfView: viewport.fov
                clipNear: Math.max(0.5, viewport.distance * 0.0005)
                clipFar: 200000
            }
            OrthographicCamera {
                id: orthoCam
                // Far behind the pivot so nothing in front of the target is clipped.
                z: viewport.distance + 50000
                clipNear: 1
                clipFar: 200000
                horizontalMagnification: viewport.orthoMagnification
                verticalMagnification: viewport.orthoMagnification
            }
        }

        DirectionalLight {
            eulerRotation: Qt.vector3d(-50, -35, 0)
            brightness: 1.0
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(-15, 145, 0)
            brightness: 0.35
        }

        // --- Custom grid + axes (QQuick3DGeometry, works in ortho views) ------
        Node {
            visible: viewport.showGrid && !viewport.useInfiniteGrid

            Model {
                pickable: false
                geometry: EditorGridGeometry { major: false; spacing: 100; halfExtent: 10000; majorEvery: 10 }
                materials: PrincipledMaterial { lighting: PrincipledMaterial.NoLighting; baseColor: "#2a2e34" }
            }
            Model {
                pickable: false
                geometry: EditorGridGeometry { major: true; spacing: 100; halfExtent: 10000; majorEvery: 10 }
                materials: PrincipledMaterial { lighting: PrincipledMaterial.NoLighting; baseColor: "#3d434c" }
            }
            Model {
                pickable: false
                geometry: LineGeometry { points: [Qt.vector3d(-10000, 0, 0), Qt.vector3d(10000, 0, 0)] }
                materials: PrincipledMaterial { lighting: PrincipledMaterial.NoLighting; baseColor: "#b5463f" }
            }
            Model {
                pickable: false
                geometry: LineGeometry { points: [Qt.vector3d(0, 0, -10000), Qt.vector3d(0, 0, 10000)] }
                materials: PrincipledMaterial { lighting: PrincipledMaterial.NoLighting; baseColor: "#3f6fc4" }
            }
        }

        // Root for bridge-created objects.
        Node { id: sceneRoot }

        // Parent -> child link lines.
        Model {
            visible: viewport.showParentLinks
            pickable: false
            geometry: LineGeometry { id: linkGeometry }
            materials: PrincipledMaterial { lighting: PrincipledMaterial.NoLighting; baseColor: "#8a6fd1" }
        }

        // Instancing comparison: N cubes, one draw call.
        Model {
            visible: viewport.instanceCount > 0
            source: "#Cube"
            pickable: true
            instancing: GridInstancing { count: viewport.instanceCount }
            materials: PrincipledMaterial { baseColor: "white"; roughness: 0.6 }
        }
    }

    SceneBridge {
        id: bridge
        model: viewport.sceneModel
        root: sceneRoot
        delegate: objectDelegate
    }
    Component {
        id: objectDelegate
        ProtoObject {}
    }

    // =========================================================================
    // Gizmo overlay view: transparent, camera mirrors the main camera pose.
    // =========================================================================
    View3D {
        id: gizmoView
        anchors.fill: parent
        camera: viewport.orthographic ? gizmoOrtho : gizmoPersp
        visible: viewport.gizmoVisible

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Transparent
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }

        PerspectiveCamera {
            id: gizmoPersp
            position: perspCam.scenePosition
            rotation: perspCam.sceneRotation
            fieldOfView: perspCam.fieldOfView
            clipNear: perspCam.clipNear
            clipFar: perspCam.clipFar
        }
        OrthographicCamera {
            id: gizmoOrtho
            position: orthoCam.scenePosition
            rotation: orthoCam.sceneRotation
            clipNear: orthoCam.clipNear
            clipFar: orthoCam.clipFar
            horizontalMagnification: orthoCam.horizontalMagnification
            verticalMagnification: orthoCam.verticalMagnification
        }

        TransformGizmo {
            id: gizmo
            mode: viewport.tool
            position: viewport.gizmoCenter
            rotation: viewport.gizmoRotation
            scale: Qt.vector3d(viewport.gizmoScale, viewport.gizmoScale, viewport.gizmoScale)
        }
    }

    // --- Gizmo placement ---------------------------------------------------------
    property vector3d gizmoCenter: Qt.vector3d(0, 0, 0)
    property quaternion gizmoRotation: Qt.quaternion(1, 0, 0, 0)
    readonly property real gizmoDepth: {
        const c = activeCamera.scenePosition
        const f = activeCamera.forward
        return Math.max(1, gizmoCenter.minus(c).dotProduct(f))
    }
    // World units per screen pixel at the gizmo; the gizmo is modelled in pixels.
    readonly property real gizmoScale:
        GizmoMath.worldUnitsPerPixel(orthographic, gizmoDepth, fov, Math.max(1, view.height), orthoMagnification)

    function updateGizmoPlacement() {
        const id = sceneModel.primarySelection
        if (id < 0)
            return
        gizmoCenter = bridge.scenePositionOf(id)
        const useLocal = localSpace || tool === "scale"
        gizmoRotation = useLocal ? bridge.sceneRotationOf(id) : Qt.quaternion(1, 0, 0, 0)
    }

    // =========================================================================
    // Navigation
    // =========================================================================
    function unitsPerPixelAtTarget() {
        return GizmoMath.worldUnitsPerPixel(orthographic, distance, fov, Math.max(1, view.height), orthoMagnification)
    }
    function orbit(dx, dy) {
        yaw -= dx * 0.3
        pitch = Math.max(-89.9, Math.min(89.9, pitch - dy * 0.3))
    }
    function pan(dx, dy) {
        const upp = unitsPerPixelAtTarget()
        target = target.minus(cameraRig.right.times(dx * upp)).plus(cameraRig.up.times(dy * upp))
    }
    function dolly(factor) {
        distance = Math.max(1, Math.min(1e6, distance * factor))
    }
    // Rotate the view around the camera position (fly / first-person look).
    function look(dx, dy) {
        const camPos = perspCam.scenePosition
        yaw -= dx * 0.2
        pitch = Math.max(-89.9, Math.min(89.9, pitch - dy * 0.2))
        target = camPos.plus(cameraRig.forward.times(distance))
    }
    function setView(newYaw, newPitch) {
        yaw = newYaw
        pitch = newPitch
    }
    function focusOn(ids) {
        const b = bridge.sceneBounds(ids)
        if (!b.valid)
            return
        target = b.center
        const radius = Math.max(b.radius, 10)
        distance = radius / Math.tan(fov * Math.PI / 360) * 1.3
    }
    function frameAll() { focusOn([]) }
    function focusSelection() {
        if (sceneModel.selection.length > 0)
            focusOn(sceneModel.selection)
        else
            frameAll()
    }
    // Put the viewport camera where a scene camera object is (no model write).
    function lookThroughCamera(id) {
        if (sceneModel.kind(id) !== "camera")
            return false
        const pos = bridge.scenePositionOf(id)
        const f = bridge.sceneRotationOf(id).times(Qt.vector3d(0, 0, -1)).normalized()
        yaw = Math.atan2(-f.x, -f.z) * 180 / Math.PI
        pitch = Math.asin(Math.max(-1, Math.min(1, f.y))) * 180 / Math.PI
        distance = 500
        target = pos.plus(f.times(distance))
        statusText = "Viewing through " + sceneModel.name(id) + " (viewport only; camera object unchanged)"
        return true
    }
    // Explicit, user-requested write of the viewport pose into a camera object.
    function copyViewToCamera(id) {
        if (sceneModel.kind(id) !== "camera")
            return false
        const worldPos = perspCam.scenePosition
        sceneModel.setPosition(id, bridge.sceneToParentSpace(id, worldPos))
        const parentRot = bridge.parentSceneRotationOf(id)
        sceneModel.setRotation(id, parentRot.inverted().times(perspCam.sceneRotation))
        statusText = "Copied viewport pose into " + sceneModel.name(id)
        return true
    }

    // Fly mode (RMB held + WASD/QE).
    property var flyKeys: ({})
    property bool flying: false
    FrameAnimation {
        running: viewport.flying
        onTriggered: {
            const k = viewport.flyKeys
            const fwd = (k[Qt.Key_W] ? 1 : 0) - (k[Qt.Key_S] ? 1 : 0)
            const right = (k[Qt.Key_D] ? 1 : 0) - (k[Qt.Key_A] ? 1 : 0)
            const up = (k[Qt.Key_E] ? 1 : 0) - (k[Qt.Key_Q] ? 1 : 0)
            if (fwd === 0 && right === 0 && up === 0)
                return
            const speed = Math.max(50, viewport.distance) * (k[Qt.Key_Shift] ? 2.5 : 0.8) * frameTime
            const move = cameraRig.forward.times(fwd).plus(cameraRig.right.times(right))
                             .plus(Qt.vector3d(0, up, 0))
            viewport.target = viewport.target.plus(move.times(speed))
        }
    }

    // =========================================================================
    // Picking, selection and gizmo dragging
    // =========================================================================
    function pickObjectAt(x, y) {
        const t0 = PerfProbe.nowMs()
        const r = view.pick(x, y)
        lastPickMs = PerfProbe.nowMs() - t0
        if (r.objectHit && r.objectHit.objectId !== undefined) {
            lastPickInfo = "object " + r.objectHit.objectId + " @ " + r.distance.toFixed(1)
            return r.objectHit.objectId
        }
        if (r.objectHit && r.instanceIndex >= 0) {
            lastPickInfo = "instance #" + r.instanceIndex + " (instanced model)"
            return -2
        }
        lastPickInfo = "nothing"
        return -1
    }
    function pickGizmoAt(x, y) {
        if (!gizmoVisible)
            return ""
        const r = gizmoView.pick(x, y)
        return r.objectHit && r.objectHit.handleId !== undefined ? r.objectHit.handleId : ""
    }
    function screenRay(x, y) {
        const p0 = view.mapTo3DScene(Qt.vector3d(x, y, 0))
        const p1 = view.mapTo3DScene(Qt.vector3d(x, y, 1000))
        return { origin: p0, dir: p1.minus(p0).normalized() }
    }
    function axisVector(name) {
        const base = name === "x" ? Qt.vector3d(1, 0, 0) : name === "y" ? Qt.vector3d(0, 1, 0) : Qt.vector3d(0, 0, 1)
        return gizmoRotation.times(base).normalized()
    }
    function screenPoint(p) {
        const s = view.mapFrom3DScene(p)
        return Qt.point(s.x, s.y)
    }

    property var drag: null

    function beginDrag(handleId, x, y) {
        const parts = handleId.split("-")
        const kind = parts[0]
        const axis = parts[1]
        const ids = sceneModel.topLevelSelection()
        const starts = ids.map(id => ({
            id: id,
            world: bridge.scenePositionOf(id),
            local: sceneModel.position(id),
            localRot: sceneModel.rotation(id),
            parentRot: bridge.parentSceneRotationOf(id),
            scale: sceneModel.scale(id)
        }))
        const ray = screenRay(x, y)
        const d = { handleId: handleId, kind: kind, axis: axis, starts: starts, center: gizmoCenter,
                    startMouse: Qt.point(x, y), screenCenter: screenPoint(gizmoCenter), info: "" }

        if (kind === "move") {
            if (axis.length === 1) {
                d.axisDir = axisVector(axis)
                d.t0 = GizmoMath.closestAxisParameter(ray.origin, ray.dir, d.center, d.axisDir)
                if (d.t0 === undefined)
                    return false
            } else {
                d.planeNormal = axis === "screen" ? activeCamera.forward
                              : axisVector(axis === "xz" ? "y" : axis === "xy" ? "z" : "x")
                d.hit0 = GizmoMath.rayPlaneIntersection(ray.origin, ray.dir, d.center, d.planeNormal)
                if (d.hit0 === undefined)
                    return false
            }
        } else if (kind === "rotate") {
            d.axisDir = axisVector(axis)
            // Screen CCW is a positive rotation when the axis points at the viewer.
            d.sign = d.axisDir.dotProduct(activeCamera.forward) < 0 ? 1 : -1
        } else if (kind === "scale") {
            if (axis !== "uniform") {
                const tip = screenPoint(d.center.plus(axisVector(axis).times(100 * gizmoScale)))
                const dx = tip.x - d.screenCenter.x, dy = tip.y - d.screenCenter.y
                const len = Math.hypot(dx, dy)
                if (len < 1)
                    return false
                d.screenAxis = Qt.point(dx / len, dy / len)
                d.proj0 = (x - d.screenCenter.x) * d.screenAxis.x + (y - d.screenCenter.y) * d.screenAxis.y
            } else {
                d.proj0 = Math.hypot(x - d.screenCenter.x, y - d.screenCenter.y)
            }
            if (Math.abs(d.proj0) < 2)
                return false
        }
        drag = d
        gizmo.activeHandle = handleId
        return true
    }

    function updateDrag(x, y, snap) {
        const d = drag
        if (!d)
            return
        if (d.kind === "move") {
            const ray = screenRay(x, y)
            let delta
            if (d.axisDir !== undefined) {
                const t = GizmoMath.closestAxisParameter(ray.origin, ray.dir, d.center, d.axisDir)
                if (t === undefined)
                    return
                let dt = t - d.t0
                if (snap)
                    dt = Math.round(dt / 10) * 10
                delta = d.axisDir.times(dt)
            } else {
                const hit = GizmoMath.rayPlaneIntersection(ray.origin, ray.dir, d.center, d.planeNormal)
                if (hit === undefined)
                    return
                delta = hit.minus(d.hit0)
            }
            for (const s of d.starts)
                sceneModel.setPosition(s.id, bridge.sceneToParentSpace(s.id, s.world.plus(delta)))
            d.info = "Δ " + delta.x.toFixed(1) + ", " + delta.y.toFixed(1) + ", " + delta.z.toFixed(1)
        } else if (d.kind === "rotate") {
            let angle = GizmoMath.screenAngle(d.screenCenter, d.startMouse, Qt.point(x, y)) * d.sign
            if (snap)
                angle = Math.round(angle / 15) * 15
            for (const s of d.starts) {
                const offset = s.world.minus(d.center)
                const newWorld = d.center.plus(GizmoMath.rotateVector(offset, d.axisDir, angle))
                sceneModel.setPosition(s.id, bridge.sceneToParentSpace(s.id, newWorld))
                sceneModel.setRotation(s.id, GizmoMath.rotateLocalAroundWorldAxis(s.localRot, s.parentRot, d.axisDir, angle))
            }
            d.info = angle.toFixed(1) + "°"
        } else if (d.kind === "scale") {
            let factor
            if (d.axis === "uniform")
                factor = Math.hypot(x - d.screenCenter.x, y - d.screenCenter.y) / d.proj0
            else
                factor = ((x - d.screenCenter.x) * d.screenAxis.x + (y - d.screenCenter.y) * d.screenAxis.y) / d.proj0
            if (snap)
                factor = Math.round(factor * 10) / 10
            for (const s of d.starts) {
                const sc = s.scale
                const n = d.axis === "uniform" ? sc.times(factor)
                        : d.axis === "x" ? Qt.vector3d(sc.x * factor, sc.y, sc.z)
                        : d.axis === "y" ? Qt.vector3d(sc.x, sc.y * factor, sc.z)
                        : Qt.vector3d(sc.x, sc.y, sc.z * factor)
                sceneModel.setScale(s.id, n)
            }
            d.info = "×" + factor.toFixed(2)
        }
        dragInfo.text = d.info
    }

    function endDrag() {
        drag = null
        gizmo.activeHandle = ""
        dragInfo.text = ""
    }

    function cancelDrag() {
        if (!drag)
            return
        for (const s of drag.starts) {
            sceneModel.setPosition(s.id, s.local)
            sceneModel.setRotation(s.id, s.localRot)
            sceneModel.setScale(s.id, s.scale)
        }
        endDrag()
    }

    function marqueeSelect(rect, mode) {
        const t0 = PerfProbe.nowMs()
        const hits = []
        for (const id of sceneModel.ids()) {
            const s = view.mapFrom3DScene(bridge.scenePositionOf(id))
            if (s.z > 0 && s.x >= rect.x && s.x <= rect.x + rect.width && s.y >= rect.y && s.y <= rect.y + rect.height)
                hits.push(id)
        }
        if (mode === "add")
            sceneModel.setSelection(sceneModel.selection.concat(hits))
        else
            sceneModel.setSelection(hits)
        statusText = "Marquee: " + hits.length + " objects in " + (PerfProbe.nowMs() - t0).toFixed(1) + " ms"
    }

    // Parent all other selected objects to the primary selection, keeping world transforms.
    function parentSelectionToPrimary() {
        const parentId = sceneModel.primarySelection
        let sheared = 0, failed = 0, done = 0
        for (const id of sceneModel.selection) {
            if (id === parentId)
                continue
            const r = bridge.reparentKeepWorld(id, parentId)
            if (!r.ok) ++failed; else ++done
            if (r.sheared) ++sheared
        }
        statusText = "Parented " + done + (failed ? ", rejected " + failed + " (cycle)" : "")
                   + (sheared ? ", " + sheared + " with shear (approximate)" : "")
    }
    function clearParentOfSelection() {
        for (const id of sceneModel.selection)
            bridge.reparentKeepWorld(id, -1)
        statusText = "Cleared parent of " + sceneModel.selection.length + " object(s)"
    }

    // =========================================================================
    // Overlay maintenance (on demand: no continuous redraw when idle)
    // =========================================================================
    property bool linksDirty: true
    property var labelIds: []
    property var labelPositions: []

    function refreshOverlay() {
        if (gizmoVisible)
            updateGizmoPlacement()
        if (showParentLinks && linksDirty) {
            linkGeometry.points = bridge.parentLinkSegments(4000)
            linksDirty = false
        }
        if (showLabels) {
            const ids = sceneModel.count <= 60 ? sceneModel.ids() : sceneModel.selection.slice(0, 60)
            const pos = []
            for (const id of ids) {
                const s = view.mapFrom3DScene(bridge.scenePositionOf(id))
                pos.push(Qt.point(s.x, s.y - 16 - (s.z > 0 ? 0 : 100000)))
            }
            labelIds = ids
            labelPositions = pos
        } else if (labelIds.length) {
            labelIds = []
        }
        ViewportState.viewportSize = Qt.vector2d(view.width, view.height)
    }
    function scheduleOverlay() { Qt.callLater(refreshOverlay) }

    Connections {
        target: bridge
        function onSceneTransformsChanged() { viewport.linksDirty = true; viewport.scheduleOverlay() }
    }
    Connections {
        target: viewport.sceneModel
        function onSelectionChanged() { viewport.scheduleOverlay() }
    }
    Connections {
        target: perspCam
        function onScenePositionChanged() { viewport.scheduleOverlay() }
        function onSceneRotationChanged() { viewport.scheduleOverlay() }
    }
    onOrthoMagnificationChanged: scheduleOverlay()
    onWidthChanged: scheduleOverlay()
    onHeightChanged: scheduleOverlay()
    onShowLabelsChanged: scheduleOverlay()
    onShowParentLinksChanged: { linksDirty = true; scheduleOverlay() }
    onToolChanged: scheduleOverlay()
    onLocalSpaceChanged: scheduleOverlay()

    // =========================================================================
    // 2D overlay
    // =========================================================================
    Item {
        id: overlay
        anchors.fill: parent

        Repeater {
            model: viewport.labelIds.length
            delegate: Text {
                required property int index
                readonly property int objId: viewport.labelIds[index] ?? -1
                readonly property point p: viewport.labelPositions[index] ?? Qt.point(-1000, -1000)
                x: p.x - width / 2
                y: p.y - height
                text: viewport.sceneModel.name(objId)
                color: viewport.sceneModel.selection.indexOf(objId) >= 0 ? "#ffd27a" : "#c9ced6"
                font.pixelSize: 11
                style: Text.Outline
                styleColor: "#0d0e10"
            }
        }

        Rectangle {
            id: marquee
            visible: false
            color: "#204c8dff"
            border.color: "#4c8dff"
            border.width: 1
        }

        Text {
            id: dragInfo
            x: mouse.mouseX + 18
            y: mouse.mouseY + 14
            color: "#ffe066"
            font.pixelSize: 12
            style: Text.Outline
            styleColor: "#000000"
        }

        // Performance HUD.
        Rectangle {
            visible: viewport.showHud
            x: 10; y: 10
            width: hudText.implicitWidth + 16
            height: hudText.implicitHeight + 12
            radius: 4
            color: "#c0101114"
            Text {
                id: hudText
                x: 8; y: 6
                color: "#d7dbe0"
                font.family: "Consolas"
                font.pixelSize: 11
                text: {
                    const s = view.renderStats
                    return "fps " + s.fps + "   frame " + s.frameTime.toFixed(2) + " ms"
                        + "\nrender " + s.renderTime.toFixed(2) + "  prep " + s.renderPrepareTime.toFixed(2)
                        + "  sync " + s.syncTime.toFixed(2) + " ms"
                        + "\ndraw calls " + s.drawCallCount + "   verts " + s.drawVertexCount
                        + "\nobjects " + viewport.sceneModel.count + "   nodes " + bridge.nodeCount
                        + (viewport.instanceCount > 0 ? "   instances " + viewport.instanceCount : "")
                        + "\npick " + viewport.lastPickMs.toFixed(2) + " ms (" + viewport.lastPickInfo + ")"
                        + "\n" + (viewport.orthographic ? "orthographic" : "perspective")
                        + "   " + s.graphicsApiName
                }
            }
        }

        ViewAxisIndicator {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 8
            cameraRotation: cameraRig.sceneRotation
            onAxisClicked: (axis) => {
                if (axis === "+x") viewport.setView(90, 0)
                else if (axis === "-x") viewport.setView(-90, 0)
                else if (axis === "+y") viewport.setView(viewport.yaw, -89.9)
                else if (axis === "-y") viewport.setView(viewport.yaw, 89.9)
                else if (axis === "+z") viewport.setView(0, 0)
                else if (axis === "-z") viewport.setView(180, 0)
            }
        }

        Text {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 8
            color: "#7d848e"
            font.pixelSize: 11
            text: "LMB select/drag gizmo · drag empty = box select · MMB orbit · Shift+MMB pan · wheel zoom · Alt+LMB/MMB/RMB orbit/pan/dolly\n"
                + "RMB+WASDQE fly · Q/W/E/R tools · T local/global · F focus · Home frame all · 5 ortho · 1/3/7 views (Ctrl = opposite)\n"
                + "C look through camera · Shift+C copy view to camera · Ctrl+P parent to active · Alt+P clear parent · Ctrl+drag snap · Esc cancel"
        }

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 56
            visible: viewport.statusText.length > 0
            text: viewport.statusText
            color: "#ffe066"
            font.pixelSize: 12
            style: Text.Outline
            styleColor: "#000000"
        }
    }

    // =========================================================================
    // Input
    // =========================================================================
    MouseArea {
        id: mouse
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        hoverEnabled: true
        preventStealing: true

        property string action: ""   // orbit | pan | dolly | look | gizmo | marquee | click
        property real lastX
        property real lastY
        property real pressX
        property real pressY

        onPressed: (m) => {
            viewport.forceActiveFocus()
            lastX = pressX = m.x
            lastY = pressY = m.y
            const alt = m.modifiers & Qt.AltModifier
            const shift = m.modifiers & Qt.ShiftModifier
            const ctrl = m.modifiers & Qt.ControlModifier
            if (alt) {
                action = m.button === Qt.LeftButton ? "orbit" : m.button === Qt.MiddleButton ? "pan" : "dolly"
            } else if (m.button === Qt.MiddleButton) {
                action = shift ? "pan" : ctrl ? "dolly" : "orbit"
            } else if (m.button === Qt.RightButton) {
                action = "look"
                viewport.flying = true
            } else {
                const handle = viewport.pickGizmoAt(m.x, m.y)
                if (handle !== "" && viewport.beginDrag(handle, m.x, m.y))
                    action = "gizmo"
                else
                    action = "click"
            }
        }
        onPositionChanged: (m) => {
            const dx = m.x - lastX
            const dy = m.y - lastY
            lastX = m.x
            lastY = m.y
            if (action === "orbit") viewport.orbit(dx, dy)
            else if (action === "pan") viewport.pan(dx, dy)
            else if (action === "dolly") viewport.dolly(Math.pow(1.005, dy))
            else if (action === "look") viewport.look(dx, dy)
            else if (action === "gizmo") viewport.updateDrag(m.x, m.y, m.modifiers & Qt.ControlModifier)
            else if (action === "click" || action === "marquee") {
                if (action === "click" && Math.hypot(m.x - pressX, m.y - pressY) > 4)
                    action = "marquee"
                if (action === "marquee") {
                    marquee.visible = true
                    marquee.x = Math.min(pressX, m.x)
                    marquee.y = Math.min(pressY, m.y)
                    marquee.width = Math.abs(m.x - pressX)
                    marquee.height = Math.abs(m.y - pressY)
                }
            } else if (!pressed) {
                gizmo.hoveredHandle = viewport.pickGizmoAt(m.x, m.y)
            }
        }
        onReleased: (m) => {
            if (action === "click") {
                const id = viewport.pickObjectAt(m.x, m.y)
                const mode = (m.modifiers & Qt.ControlModifier) ? ProtoSceneModel.Toggle
                           : (m.modifiers & Qt.ShiftModifier) ? ProtoSceneModel.Add : ProtoSceneModel.Replace
                if (id >= 0)
                    viewport.sceneModel.select(id, mode)
                else if (mode === ProtoSceneModel.Replace)
                    viewport.sceneModel.clearSelection()
            } else if (action === "marquee") {
                viewport.marqueeSelect(Qt.rect(marquee.x, marquee.y, marquee.width, marquee.height),
                                       (m.modifiers & Qt.ShiftModifier) ? "add" : "replace")
                marquee.visible = false
            } else if (action === "gizmo") {
                viewport.endDrag()
            }
            if (action === "look")
                viewport.flying = false
            action = ""
        }
        onWheel: (w) => viewport.dolly(Math.pow(0.85, w.angleDelta.y / 120))
    }

    focus: true
    Keys.onPressed: (e) => {
        if (flying) {
            const k = flyKeys
            k[e.key] = true
            flyKeys = k
            e.accepted = true
            return
        }
        if (e.isAutoRepeat)
            return
        const ctrl = e.modifiers & Qt.ControlModifier
        const shift = e.modifiers & Qt.ShiftModifier
        const alt = e.modifiers & Qt.AltModifier
        switch (e.key) {
        case Qt.Key_Q: tool = "select"; break
        case Qt.Key_W: tool = "move"; break
        case Qt.Key_E: tool = "rotate"; break
        case Qt.Key_R: tool = "scale"; break
        case Qt.Key_T: localSpace = !localSpace; statusText = localSpace ? "Local space" : "Global space"; break
        case Qt.Key_F: focusSelection(); break
        case Qt.Key_Home: frameAll(); break
        case Qt.Key_5: orthographic = !orthographic; break
        case Qt.Key_1: setView(ctrl ? 180 : 0, 0); break
        case Qt.Key_3: setView(ctrl ? -90 : 90, 0); break
        case Qt.Key_7: setView(yaw, ctrl ? 89.9 : -89.9); break
        case Qt.Key_G: showGrid = !showGrid; break
        case Qt.Key_L: showLabels = !showLabels; break
        case Qt.Key_C:
            if (shift) copyViewToCamera(sceneModel.primarySelection)
            else lookThroughCamera(sceneModel.primarySelection)
            break
        case Qt.Key_P:
            if (ctrl) parentSelectionToPrimary()
            else if (alt) clearParentOfSelection()
            break
        case Qt.Key_A:
            if (ctrl) sceneModel.setSelection(sceneModel.ids())
            break
        case Qt.Key_Escape:
            if (drag) cancelDrag(); else sceneModel.clearSelection()
            break
        default:
            return
        }
        e.accepted = true
    }
    Keys.onReleased: (e) => {
        if (e.isAutoRepeat)
            return
        const k = flyKeys
        delete k[e.key]
        flyKeys = k
    }
    onFlyingChanged: if (!flying) flyKeys = ({})
}
