import QtQuick
import QtQuick3D

// The 3D viewport. Draws what C++ computes from the scene (DrawingGeometry);
// navigation goes through the ViewportController and never changes the
// scene or After Effects.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    readonly property ViewportController view: sceneModel.view

    title: qsTr("Viewport")
    color: Theme.viewportBackground

    headerTools: [
        ToolbarButton {
            implicitHeight: 22
            text: qsTr("Comp View")
            enabled: root.sceneModel.hasScene
            toolTipText: qsTr("After Effects' default view of the comp (Home)")
            onClicked: root.view.resetToComp()
        },
        ToolbarButton {
            implicitHeight: 22
            text: qsTr("Frame")
            enabled: root.sceneModel.hasScene
            toolTipText: qsTr("Frame the selection, or everything (F)")
            onClicked: root.view.frameSelection()
        },
        ToolbarButton {
            implicitHeight: 22
            text: qsTr("Look Through")
            enabled: root.sceneModel.hasScene
            toolTipText: qsTr("View through the selected camera, or the comp's active camera (C)")
            onClicked: root.lookThrough()
        }
    ]

    function lookThrough() {
        if (!root.view.lookThroughCamera())
            hint.flash(qsTr("No camera to look through: the comp has no active camera"))
    }

    View3D {
        id: view3d
        anchors.fill: parent
        visible: root.sceneModel.hasScene
        camera: viewCamera

        onWidthChanged: root.updateAspect()
        onHeightChanged: root.updateAspect()

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: Theme.viewportBackground
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }

        PerspectiveCamera {
            id: viewCamera
            position: root.view.position
            rotation: root.view.rotation
            fieldOfView: root.view.fieldOfView
            fieldOfViewOrientation: PerspectiveCamera.Vertical
            clipNear: root.view.clipNear
            clipFar: root.view.clipFar
        }

        component LineModel: Model {
            property alias part: lineGeometry.part
            pickable: false
            geometry: DrawingGeometry {
                id: lineGeometry
                sceneModel: root.sceneModel
            }
            materials: DefaultMaterial {
                lighting: DefaultMaterial.NoLighting
                vertexColorsEnabled: true
                diffuseColor: "white"
            }
        }

        LineModel { part: DrawingGeometry.Grid }
        LineModel { part: DrawingGeometry.CompFrame }

        Model {
            pickable: false
            geometry: DrawingGeometry {
                sceneModel: root.sceneModel
                part: DrawingGeometry.ObjectFills
            }
            materials: DefaultMaterial {
                lighting: DefaultMaterial.NoLighting
                vertexColorsEnabled: true
                diffuseColor: "white"
                opacity: 0.22
                cullMode: Material.NoCulling
                depthDrawMode: Material.NeverDepthDraw
            }
        }

        LineModel { part: DrawingGeometry.ObjectLines }
    }

    function updateAspect() {
        if (view3d.width > 0 && view3d.height > 0)
            root.view.aspect = view3d.width / view3d.height
    }

    // Mouse: left drag orbits, middle (or Shift + left) drag pans, right drag
    // and the wheel zoom; a left click selects.
    MouseArea {
        id: input
        anchors.fill: view3d
        enabled: root.sceneModel.hasScene
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        hoverEnabled: false
        focus: true

        property point last
        property point pressPos
        property bool dragged: false
        property int mode: 0 // 1 orbit, 2 pan, 3 dolly

        onPressed: mouse => {
            forceActiveFocus()
            last = Qt.point(mouse.x, mouse.y)
            pressPos = last
            dragged = false
            if (mouse.button === Qt.MiddleButton || (mouse.button === Qt.LeftButton && (mouse.modifiers & Qt.ShiftModifier)))
                mode = 2
            else if (mouse.button === Qt.RightButton)
                mode = 3
            else
                mode = 1
        }
        onPositionChanged: mouse => {
            const dx = mouse.x - last.x
            const dy = mouse.y - last.y
            if (!dragged && Math.abs(mouse.x - pressPos.x) + Math.abs(mouse.y - pressPos.y) < 4)
                return
            dragged = true
            last = Qt.point(mouse.x, mouse.y)
            if (mode === 1)
                root.view.orbit(dx, dy)
            else if (mode === 2)
                root.view.pan(dx, dy, view3d.height)
            else if (mode === 3)
                root.view.dolly(-dy / 40)
        }
        onReleased: mouse => {
            if (!dragged && mouse.button === Qt.LeftButton) {
                const a = view3d.mapTo3DScene(Qt.vector3d(mouse.x, mouse.y, 0))
                const b = view3d.mapTo3DScene(Qt.vector3d(mouse.x, mouse.y, 100))
                root.sceneModel.pick(a, b)
            }
            mode = 0
        }
        onWheel: wheel => root.view.dolly(wheel.angleDelta.y / 120)

        Keys.onPressed: event => {
            if (event.key === Qt.Key_F) {
                root.view.frameSelection()
                event.accepted = true
            } else if (event.key === Qt.Key_Home) {
                root.view.resetToComp()
                event.accepted = true
            } else if (event.key === Qt.Key_C) {
                root.lookThrough()
                event.accepted = true
            } else if (event.key === Qt.Key_Escape) {
                root.sceneModel.select(0)
                event.accepted = true
            }
        }
    }

    // View state and the snapshot notice.
    Column {
        visible: root.sceneModel.hasScene
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: Theme.spacingSm
        spacing: 2

        Text {
            text: root.view.lookingThrough.length > 0 ? qsTr("Looking through %1").arg(root.view.lookingThrough)
                                                      : qsTr("Free view")
            color: root.view.lookingThrough.length > 0 ? Theme.success : Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        Text {
            text: root.sceneModel.editCount > 0
                  ? qsTr("%1: preview with %2 pending edit(s), not yet in After Effects").arg(root.sceneModel.compName).arg(root.sceneModel.editCount)
                  : qsTr("%1: as read from After Effects").arg(root.sceneModel.compName)
            color: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }

    Text {
        id: hint
        visible: root.sceneModel.hasScene
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingSm
        property string flashText
        text: flashText.length > 0 ? flashText
            : qsTr("Drag: orbit \u00b7 Middle / Shift drag: pan \u00b7 Wheel / right drag: zoom \u00b7 F frame \u00b7 Home comp view \u00b7 C look through")
        color: flashText.length > 0 ? Theme.warning : Theme.textDisabled
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm

        function flash(message) {
            flashText = message
            flashTimer.restart()
        }
        Timer {
            id: flashTimer
            interval: 4000
            onTriggered: hint.flashText = ""
        }
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        title: root.sceneModel.reading ? qsTr("Reading the composition\u2026") : qsTr("No composition")
        message: root.sceneModel.reading ? ""
               : root.sceneModel.readFailed ? root.sceneModel.readStatus
               : root.sceneModel.canRead ? qsTr("Open a composition in After Effects, then click Read Comp.")
               : qsTr("Start After Effects with the RAF 3D Bridge plug-in. Its active composition appears here.")
    }
}
