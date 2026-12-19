import QtQuick

// Automated end-to-end checks run with --smoke-test. Exit code 0 = pass,
// 1 = a check failed (details are logged).
Item {
    id: runner

    required property ProtoSceneModel sceneModel
    required property EditorViewport viewport

    property var failures: []
    property int checks: 0

    function check(cond, what) {
        ++checks
        if (cond)
            PerfProbe.log("smoke ok: " + what)
        else {
            failures.push(what)
            PerfProbe.log("smoke FAIL: " + what)
        }
    }
    function near(a, b, eps) { return Math.abs(a - b) <= (eps === undefined ? 0.01 : eps) }
    function nearV(a, b, eps) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps) }
    function idByName(n) { return sceneModel.ids().find(id => sceneModel.name(id) === n) }

    property int framesToWait: 0
    property var next: null
    FrameAnimation {
        running: runner.framesToWait > 0
        onTriggered: if (--runner.framesToWait === 0) Qt.callLater(runner.next)
    }
    function after(n, fn) { next = fn; framesToWait = n }

    function start() {
        viewport.frameAll()
        after(5, stepPicking)
    }

    function stepPicking() {
        check(sceneModel.count >= 10, "demo scene has objects (" + sceneModel.count + ")")
        check(viewport.bridge.nodeCount === sceneModel.count, "one render node per object")

        const sphere = idByName("Green Sphere")
        const p = viewport.view.mapFrom3DScene(viewport.bridge.scenePositionOf(sphere))
        const hit = viewport.pickObjectAt(p.x, p.y)
        check(hit === sphere, "pick at projected centre returns Green Sphere (got " + hit + ")")
        sceneModel.select(hit)
        check(sceneModel.primarySelection === sphere, "selection follows pick")
        check(viewport.pickObjectAt(2, 2) === -1, "pick in empty corner hits nothing")

        // Hierarchy: a child's world position follows its parent.
        const rig = idByName("Rig"), hand = idByName("Rig Hand")
        const handBefore = viewport.bridge.scenePositionOf(hand)
        sceneModel.setPosition(rig, sceneModel.position(rig).plus(Qt.vector3d(100, 0, 0)))
        const handAfter = viewport.bridge.scenePositionOf(hand)
        check(nearV(handAfter.minus(handBefore), Qt.vector3d(100, 0, 0), 0.05), "child follows parent translation")

        // Reparent keeping world transform.
        const cube = idByName("Red Cube")
        const worldBefore = viewport.bridge.scenePositionOf(cube)
        const r = viewport.bridge.reparentKeepWorld(cube, rig)
        check(r.ok && sceneModel.parentOf(cube) === rig, "reparent under Rig")
        check(nearV(viewport.bridge.scenePositionOf(cube), worldBefore, 0.05), "reparent keeps world position")
        check(!viewport.bridge.reparentKeepWorld(rig, cube).ok, "cycle (parent under own child) rejected")
        viewport.bridge.reparentKeepWorld(cube, -1)
        check(nearV(viewport.bridge.scenePositionOf(cube), worldBefore, 0.05), "unparent keeps world position")

        // Gizmo drag through the real drag code path (move along X).
        sceneModel.select(sphere)
        viewport.tool = "move"
        viewport.localSpace = false
        viewport.updateGizmoPlacement()
        after(3, stepGizmo)
    }

    function stepGizmo() {
        const sphere = sceneModel.primarySelection
        const c = viewport.gizmoCenter
        const tip = viewport.view.mapFrom3DScene(c.plus(Qt.vector3d(80 * viewport.gizmoScale, 0, 0)))
        const handle = viewport.pickGizmoAt(tip.x, tip.y)
        check(handle === "move-x", "gizmo X arrow is pickable in overlay view (got '" + handle + "')")
        const before = viewport.bridge.scenePositionOf(sphere)
        if (viewport.beginDrag("move-x", tip.x, tip.y)) {
            viewport.updateDrag(tip.x + 60, tip.y, false)
            viewport.endDrag()
        }
        const after_ = viewport.bridge.scenePositionOf(sphere)
        check(Math.abs(after_.minus(before).x) > 1 && near(after_.y, before.y, 0.05) && near(after_.z, before.z, 0.05),
              "X-axis drag moves only along X (Δ=" + after_.minus(before).x.toFixed(2) + ")")

        // Orthographic toggle keeps the framed size and still picks.
        viewport.orthographic = true
        after(3, stepOrtho)
    }

    function stepOrtho() {
        const sphere = idByName("Green Sphere")
        const p = viewport.view.mapFrom3DScene(viewport.bridge.scenePositionOf(sphere))
        check(viewport.pickObjectAt(p.x, p.y) === sphere, "pick works in orthographic view")
        viewport.orthographic = false

        // Navigation must never write into the scene model.
        const revBefore = viewport.bridge.transformRevision
        viewport.orbit(40, 10)
        viewport.pan(30, 30)
        viewport.dolly(1.3)
        check(viewport.bridge.transformRevision === revBefore, "navigation does not modify scene objects")

        finish()
    }

    function finish() {
        PerfProbe.log("Smoke test " + (failures.length === 0 ? "PASSED" : "FAILED") + ": "
                      + (checks - failures.length) + "/" + checks + " checks"
                      + (failures.length ? " — " + failures.join("; ") : ""))
        PerfProbe.exitApp(failures.length === 0 ? 0 : 1)
    }
}
