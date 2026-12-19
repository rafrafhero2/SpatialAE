import QtQuick
import QtQuick3D

// Minimal repro: N plain Models created by Repeater3D, then removed at once.
// Usage: qml teardown_repro.qml -- <count> <nested 0|1>
Window {
    id: win
    width: 800; height: 600; visible: true
    property int n: Number(Qt.application.arguments[Qt.application.arguments.length - 2])
    property bool nested: Qt.application.arguments[Qt.application.arguments.length - 1] === "1"
    property int count: 0
    property int phase: 0
    property int frame: 0
    property real last: 0
    property real worst: 0
    property int worstAt: -1

    View3D {
        anchors.fill: parent
        environment: SceneEnvironment { clearColor: "#202020"; backgroundMode: SceneEnvironment.Color }
        PerspectiveCamera { z: 6000 }
        DirectionalLight {}
        Repeater3D {
            model: win.nested ? 0 : win.count
            Model {
                required property int index
                source: "#Cube"
                position: Qt.vector3d((index % 70) * 120 - 4200, Math.floor(index / 70) * 120 - 4200, 0)
                materials: PrincipledMaterial { baseColor: "steelblue" }
            }
        }
        Repeater3D {
            model: win.nested ? win.count / 10 : 0
            Node {
                required property int index
                position: Qt.vector3d((index % 22) * 380 - 4200, Math.floor(index / 22) * 380 - 4200, 0)
                Repeater3D {
                    model: 10
                    Model {
                        required property int index
                        source: "#Cube"
                        x: index * 35
                        materials: PrincipledMaterial { baseColor: "orange" }
                    }
                }
            }
        }
    }

    FrameAnimation {
        running: true
        onTriggered: {
            const now = Date.now()
            ++win.frame
            if (win.phase === 0 && win.frame === 5) { win.count = win.n; win.phase = 1; win.frame = 0 }
            else if (win.phase === 1 && win.frame === 30) { win.count = 0; win.phase = 2; win.frame = 0; win.last = now; return }
            else if (win.phase === 2) {
                const dt = now - win.last
                if (dt > win.worst) { win.worst = dt; win.worstAt = win.frame }
                if (win.frame === 60) {
                    console.log("REPRO n=" + win.n + " nested=" + win.nested + " worstFrameAfterRemoval=" + win.worst + "ms at frame " + win.worstAt)
                    Qt.quit()
                }
            }
            win.last = now
        }
    }
}
