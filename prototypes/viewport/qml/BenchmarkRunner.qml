import QtQuick

// Scripted performance run. Each scenario builds a scene through the C++
// model (so node creation cost is included), then measures:
//   build time, first frame, orbiting frame times, picking, selection with
//   outlines, and interactive transform (drag) frame times.
// Results are logged and written as a Markdown report.
Item {
    id: runner

    required property var window
    required property ProtoSceneModel sceneModel
    required property EditorViewport viewport
    signal finished(string report)

    property bool active: false
    property var results: []
    property var queue: []
    property var current: null

    // --- frame-driven async helper -------------------------------------------
    property int framesLeft: 0
    property var perFrame: null
    property var onDone: null
    property int frameIndex: 0
    FrameAnimation {
        running: runner.framesLeft > 0
        onTriggered: {
            if (runner.perFrame)
                runner.perFrame(runner.frameIndex)
            ++runner.frameIndex
            if (--runner.framesLeft === 0) {
                const cb = runner.onDone
                runner.onDone = null
                runner.perFrame = null
                Qt.callLater(cb)
            }
        }
    }
    function frames(n, each, done) {
        frameIndex = 0
        perFrame = each
        onDone = done
        framesLeft = n
    }

    readonly property var scenarios: [
        { name: "Demo scene", demo: true },
        { name: "100 objects", count: 100 },
        { name: "1,000 objects", count: 1000 },
        { name: "2,500 objects", count: 2500 },
        { name: "5,000 objects", count: 5000 },
        { name: "10,000 instances", instances: 10000 },
        { name: "50,000 instances", instances: 50000 }
    ]

    function start() {
        if (active)
            return
        active = true
        results = []
        // SPATIALAE_BENCH_SCENARIOS='[{"name":"3000","count":3000,"fresh":true}]' overrides the list.
        const custom = PerfProbe.env("SPATIALAE_BENCH_SCENARIOS")
        queue = custom.length > 0 ? JSON.parse(custom) : scenarios.slice()
        viewport.showHud = true
        viewport.showLabels = false
        PerfProbe.log("Benchmark started: " + JSON.stringify(PerfProbe.environmentInfo(window)))
        nextScenario()
    }

    function nextScenario() {
        if (queue.length === 0) {
            finish()
            return
        }
        current = { scenario: queue.shift() }
        sceneModel.clearSelection()
        viewport.tool = "move"
        viewport.orthographic = false

        // Phase 1: tear down the previous scene and render one frame, so its
        // cost is not attributed to the next scenario's first frame.
        const tc = PerfProbe.nowMs()
        sceneModel.clear()
        viewport.instanceCount = 0
        current.clearMs = PerfProbe.nowMs() - tc
        if (current.scenario.gc) {
            const tg = PerfProbe.nowMs()
            gc()
            current.gcMs = PerfProbe.nowMs() - tg
        }
        const tcf = PerfProbe.nowMs()
        let prev = tcf, worst = 0, worstAt = -1
        frames(current.scenario.settleFrames || 2, () => {
            const now = PerfProbe.nowMs()
            if (now - prev > worst) { worst = now - prev; worstAt = runner.frameIndex }
            prev = now
        }, () => {
            current.clearFrameMs = PerfProbe.nowMs() - tcf
            current.clearWorstFrameMs = worst
            current.clearWorstFrameIndex = worstAt
            buildScenario()
        })
    }

    function buildScenario() {
        const sc = current.scenario
        const t0 = PerfProbe.nowMs()
        if (sc.instances) {
            viewport.instanceCount = sc.instances
        } else {
            viewport.instanceCount = 0
            if (sc.demo)
                sceneModel.buildDemoScene()
            else
                sceneModel.buildStressScene(sc.count)
        }
        current.buildMs = PerfProbe.nowMs() - t0
        current.nodeCreationMs = viewport.bridge.lastCreationMs()
        current.objects = sceneModel.count
        if (sc.instances) {
            viewport.target = Qt.vector3d(0, 0, 0)
            viewport.distance = Math.sqrt(sc.instances) * 150 * 1.2
        } else {
            viewport.frameAll()
        }
        viewport.yaw = 35
        viewport.pitch = -30

        const tFirst = PerfProbe.nowMs()
        frames(1, null, () => {
            current.firstFrameMs = PerfProbe.nowMs() - tFirst
            frames(30, null, measureOrbit) // warm-up: pipelines, shaders
        })
    }

    function measureOrbit() {
        const render = [], prep = [], sync = [], draws = [], gpu = []
        PerfProbe.startFrameCapture(window)
        frames(240, (i) => {
            viewport.yaw += 1.5
            const s = viewport.view.renderStats
            render.push(s.renderTime)
            prep.push(s.renderPrepareTime)
            sync.push(s.syncTime)
            draws.push(s.drawCallCount)
            if (s.lastCompletedGpuTime > 0)
                gpu.push(s.lastCompletedGpuTime)
        }, () => {
            current.orbit = PerfProbe.stopFrameCapture()
            current.renderMs = PerfProbe.summarize(render).avg
            current.prepMs = PerfProbe.summarize(prep).avg
            current.syncMs = PerfProbe.summarize(sync).avg
            current.drawCalls = Math.round(PerfProbe.summarize(draws).max)
            current.gpuMs = gpu.length > 0 ? PerfProbe.summarize(gpu).avg : NaN
            measurePicking()
        })
    }

    function measurePicking() {
        const times = []
        let hits = 0
        const w = viewport.view.width, h = viewport.view.height
        let seed = 12345
        const rand = () => { seed = (seed * 1103515245 + 12345) % 2147483648; return seed / 2147483648 }
        for (let i = 0; i < 200; ++i) {
            const x = w * (0.1 + 0.8 * rand()), y = h * (0.1 + 0.8 * rand())
            const t0 = PerfProbe.nowMs()
            const r = viewport.view.pick(x, y)
            times.push(PerfProbe.nowMs() - t0)
            if (r.objectHit)
                ++hits
        }
        const s = PerfProbe.summarize(times)
        current.pickAvgMs = s.avg
        current.pickP95Ms = s.p95
        current.pickHits = hits
        measureSelection()
    }

    function measureSelection() {
        if (sceneModel.count === 0) {
            measureMemory()
            return
        }
        const ids = sceneModel.ids().filter(id => sceneModel.kind(id) !== "null").slice(0, 100)
        const t0 = PerfProbe.nowMs()
        sceneModel.setSelection(ids)
        current.selectCallMs = PerfProbe.nowMs() - t0
        const tf = PerfProbe.nowMs()
        frames(1, null, () => {
            current.selectFrameMs = PerfProbe.nowMs() - tf // includes outline material/pipeline creation
            current.selected = ids.length
            measureDrag()
        })
    }

    function measureDrag() {
        // Drag a parent (moves its children too) through the real model path.
        const parents = sceneModel.ids().filter(id => sceneModel.childrenOf(id).length > 0)
        const id = parents.length > 0 ? parents[0] : sceneModel.ids()[0]
        sceneModel.select(id)
        const start = sceneModel.position(id)
        const writes = []
        PerfProbe.startFrameCapture(window)
        frames(120, (i) => {
            const t0 = PerfProbe.nowMs()
            sceneModel.setPosition(id, start.plus(Qt.vector3d(i * 2, 0, 0)))
            writes.push(PerfProbe.nowMs() - t0)
        }, () => {
            current.drag = PerfProbe.stopFrameCapture()
            current.writeMs = PerfProbe.summarize(writes).avg
            sceneModel.setPosition(id, start)
            measureMemory()
        })
    }

    function measureMemory() {
        current.workingSetMB = PerfProbe.workingSetMB()
        results.push(current)
        PerfProbe.log("Benchmark scenario done: " + JSON.stringify(current))
        nextScenario()
    }

    function fmt(v, d) { return v === undefined || isNaN(v) ? "–" : Number(v).toFixed(d === undefined ? 2 : d) }

    function finish() {
        const env = PerfProbe.environmentInfo(window)
        let md = "# Viewport prototype benchmark\n\n"
        md += "| Environment | |\n|---|---|\n"
        for (const k of Object.keys(env))
            md += "| " + k + " | " + env[k] + " |\n"
        md += "\nAll times in milliseconds. Orbit = 240 frames rotating the camera. "
            + "Drag = 120 frames moving a parent object through ProtoSceneModel → SceneBridge.\n\n"
        md += "| Scenario | Objects | Clear prev. (call / frames) | Build | Node creation | First frame | Orbit avg | Orbit p95 | Orbit fps"
            + " | Render/prep/sync (CPU) | GPU | Draw calls | Pick avg | Pick p95 | Select 100: call / next frame"
            + " | Drag avg | Drag p95 | Write/frame | Working set MB |\n"
        md += "|" + "---|".repeat(19) + "\n"
        for (const r of results) {
            const o = r.orbit || {}, d = r.drag || {}
            md += "| " + r.scenario.name
                + " | " + (r.scenario.instances ? r.scenario.instances + " inst." : r.objects)
                + " | " + fmt(r.clearMs, 1) + " / " + fmt(r.clearFrameMs, 1)
                + " | " + fmt(r.buildMs, 1) + " | " + (r.scenario.instances ? "–" : fmt(r.nodeCreationMs, 1)) + " | " + fmt(r.firstFrameMs, 1)
                + " | " + fmt(o.avg) + " | " + fmt(o.p95) + " | " + fmt(o.fps, 0)
                + " | " + fmt(r.renderMs) + " / " + fmt(r.prepMs) + " / " + fmt(r.syncMs)
                + " | " + fmt(r.gpuMs) + " | " + (r.drawCalls ?? "–")
                + " | " + fmt(r.pickAvgMs, 3) + " | " + fmt(r.pickP95Ms, 3)
                + " | " + (r.selected ? fmt(r.selectCallMs) + " / " + fmt(r.selectFrameMs, 1) : "–")
                + " | " + fmt(d.avg) + " | " + fmt(d.p95) + " | " + fmt(r.writeMs, 3)
                + " | " + fmt(r.workingSetMB, 0) + " |\n"
        }
        PerfProbe.log(md)
        if (PerfProbe.benchmarkOutput.length > 0)
            PerfProbe.writeTextFile(PerfProbe.benchmarkOutput, md)
        active = false
        viewport.statusText = "Benchmark finished" + (PerfProbe.benchmarkOutput.length > 0 ? " → " + PerfProbe.benchmarkOutput : " (see log)")
        finished(md)
    }
}
