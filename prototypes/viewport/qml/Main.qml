import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window

    width: 1600
    height: 940
    visible: true
    title: "SpatialAe — Viewport prototype"
    color: "#16171a"

    palette {
        window: "#1d1f23"
        windowText: "#e6e8eb"
        base: "#16171a"
        text: "#e6e8eb"
        button: "#2a2d33"
        buttonText: "#e6e8eb"
        highlight: "#4c8dff"
        highlightedText: "#ffffff"
        mid: "#2c2f35"
        light: "#32363d"
        dark: "#16171a"
    }

    ProtoSceneModel {
        id: sceneModel
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        SidePanel {
            Layout.preferredWidth: 300
            Layout.fillHeight: true
            sceneModel: sceneModel
            viewport: editorViewport
            onBenchmarkRequested: benchmark.start()
        }

        EditorViewport {
            id: editorViewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            sceneModel: sceneModel
        }
    }

    BenchmarkRunner {
        id: benchmark
        window: window
        sceneModel: sceneModel
        viewport: editorViewport
        onFinished: (report) => {
            if (PerfProbe.benchmarkOutput.length > 0)
                PerfProbe.exitApp(0)
        }
    }

    SmokeTestRunner {
        id: smoke
        sceneModel: sceneModel
        viewport: editorViewport
    }

    Component.onCompleted: {
        sceneModel.buildDemoScene()
        editorViewport.frameAll()
        editorViewport.forceActiveFocus()
        if (PerfProbe.smokeTest)
            Qt.callLater(smoke.start)
        else if (PerfProbe.benchmarkOutput.length > 0)
            Qt.callLater(benchmark.start)
    }
}
