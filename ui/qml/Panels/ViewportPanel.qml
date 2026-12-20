import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import QtQuick3D

// The 3D viewport. Draws what C++ computes from the scene (DrawingGeometry);
// navigation goes through the ViewportController and never changes the
// scene or After Effects.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    readonly property ViewportController view: sceneModel.view
    // The preset last chosen, until the view is moved by hand.
    property string presetName

    title: qsTr("Viewport")
    iconName: "views"
    color: Theme.viewportBackground

    headerTools: [
        Text {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            visible: root.sceneModel.hasScene
            rightPadding: Theme.spacingSm
            text: root.view.lookingThrough.length > 0 ? qsTr("Looking through %1").arg(root.view.lookingThrough)
                : root.presetName.length > 0 ? qsTr("%1 view, perspective").arg(root.presetName)
                : qsTr("Free view, perspective")
            color: root.view.lookingThrough.length > 0 ? Theme.success : Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    ]

    function lookThrough() {
        if (root.view.lookThroughCamera())
            root.presetName = ""
        else
            hint.flash(qsTr("No camera to look through: the comp has no active camera"))
    }
    function showPreset(name, label) {
        if (root.view.showPreset(name))
            root.presetName = label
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
        cursorShape: mode === 1 ? Qt.ClosedHandCursor : mode === 2 ? Qt.SizeAllCursor
                   : mode === 3 ? Qt.SizeVerCursor : Qt.ArrowCursor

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
            if (mode === 1) {
                root.view.orbit(dx, dy)
                root.presetName = ""
            } else if (mode === 2) {
                root.view.pan(dx, dy, view3d.height)
            } else if (mode === 3) {
                root.view.dolly(-dy / 40)
            }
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
                root.presetName = ""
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

    // --- Overlays ------------------------------------------------------------

    // Floating view toolbar.
    Rectangle {
        id: viewBar
        visible: root.sceneModel.hasScene
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.spacingSm
        width: viewRow.implicitWidth + Theme.spacingXs * 2
        height: viewRow.implicitHeight + Theme.spacingXs * 2
        radius: Theme.radiusMd
        color: Theme.overlay
        border.width: 1
        border.color: Theme.border

        Row {
            id: viewRow
            anchors.centerIn: parent
            spacing: Theme.spacingXxs

            ToolbarButton {
                iconName: "home"
                toolTipText: qsTr("Comp view: After Effects' default view of the comp (Home)")
                onClicked: {
                    root.view.resetToComp()
                    root.presetName = ""
                }
            }
            ToolbarButton {
                iconName: "frame"
                toolTipText: qsTr("Frame the selection, or everything (F)")
                onClicked: root.view.frameSelection()
            }
            ToolbarButton {
                iconName: "camera"
                checked: root.view.lookingThrough.length > 0
                toolTipText: qsTr("Look through the selected camera, or the comp's active camera (C)")
                onClicked: root.lookThrough()
            }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 18
                color: Theme.divider
            }
            ToolbarButton {
                id: presetButton
                text: root.presetName.length > 0 ? root.presetName : qsTr("View")
                iconName: "views"
                checked: presetMenu.visible
                toolTipText: qsTr("Turn the view to one of After Effects' fixed views (shown in perspective)")
                onClicked: presetMenu.visible ? presetMenu.close() : presetMenu.popup(presetButton, 0, presetButton.height + 4)

                Menu {
                    id: presetMenu
                    Repeater {
                        model: [
                            { name: "front", label: qsTr("Front") }, { name: "back", label: qsTr("Back") },
                            { name: "left", label: qsTr("Left") }, { name: "right", label: qsTr("Right") },
                            { name: "top", label: qsTr("Top") }, { name: "bottom", label: qsTr("Bottom") }
                        ]
                        delegate: MenuItem {
                            required property var modelData
                            text: modelData.label
                            checkable: true
                            checked: root.presetName === modelData.label
                            onTriggered: root.showPreset(modelData.name, modelData.label)
                        }
                    }
                }
            }
        }
    }

    // Pending edits: the viewport is a preview, not After Effects.
    Rectangle {
        visible: root.sceneModel.hasScene && root.sceneModel.editCount > 0
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: Theme.spacingSm
        width: previewRow.implicitWidth + Theme.spacingMd * 2
        height: 26
        radius: 13
        color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.16)
        border.width: 1
        border.color: Theme.accentMuted
        Row {
            id: previewRow
            anchors.centerIn: parent
            spacing: Theme.spacingSm
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 6
                height: 6
                radius: 3
                color: Theme.accent
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Preview: %n edit(s) not in After Effects yet", "", root.sceneModel.editCount)
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    // After Effects' axes as the view shows them (X red, Y green, Z blue;
    // AE's Y points down). Drawn from ViewportController.axes.
    Item {
        id: axisGizmo
        visible: root.sceneModel.hasScene
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingMd
        width: 72
        height: 72

        readonly property real reach: 24
        readonly property var axes: root.view.axes
        readonly property var colors: ({ "X": Theme.axisX, "Y": Theme.axisY, "Z": Theme.axisZ })

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: Theme.overlay
            opacity: 0.6
        }

        Repeater {
            model: axisGizmo.axes
            delegate: Item {
                id: axis
                required property var modelData
                readonly property real ex: axisGizmo.width / 2 + modelData.x * axisGizmo.reach
                readonly property real ey: axisGizmo.height / 2 + modelData.y * axisGizmo.reach
                readonly property bool away: modelData.depth < -0.01
                readonly property color tint: axisGizmo.colors[modelData.label]
                anchors.fill: parent
                z: modelData.depth

                Shape {
                    anchors.fill: parent
                    preferredRendererType: Shape.CurveRenderer
                    opacity: axis.away ? 0.45 : 1
                    ShapePath {
                        strokeColor: axis.tint
                        strokeWidth: 2
                        capStyle: ShapePath.RoundCap
                        startX: axisGizmo.width / 2
                        startY: axisGizmo.height / 2
                        PathLine { x: axis.ex; y: axis.ey }
                    }
                }
                Rectangle {
                    x: axis.ex - width / 2
                    y: axis.ey - height / 2
                    width: 16
                    height: 16
                    radius: 8
                    color: axis.away ? Theme.surfaceRaised : axis.tint
                    border.width: axis.away ? 1 : 0
                    border.color: axis.tint
                    Text {
                        anchors.centerIn: parent
                        text: axis.modelData.label
                        color: axis.away ? axis.tint : "#101113"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        font.weight: Font.Bold
                    }
                }
            }
        }
    }

    Rectangle {
        visible: hint.visible
        x: hint.x - Theme.spacingSm
        y: hint.y - 3
        width: Math.min(hint.implicitWidth, hint.width) + Theme.spacingSm * 2
        height: hint.height + 6
        radius: height / 2
        color: Theme.overlay
        opacity: 0.85
    }
    Text {
        id: hint
        visible: root.sceneModel.hasScene
        anchors.left: parent.left
        anchors.right: axisGizmo.left
        anchors.bottom: parent.bottom
        anchors.leftMargin: Theme.spacingLg
        anchors.rightMargin: Theme.spacingLg
        anchors.bottomMargin: Theme.spacingMd
        elide: Text.ElideRight
        property string flashText
        text: flashText.length > 0 ? flashText
            : qsTr("Drag orbit \u00b7 Middle or Shift+drag pan \u00b7 Wheel or right-drag zoom \u00b7 F frame \u00b7 Home comp view \u00b7 C look through")
        color: flashText.length > 0 ? Theme.warning : Theme.textSecondary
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
        iconName: root.sceneModel.reading ? "refresh" : root.sceneModel.readFailed ? "warning" : "comp"
        busy: root.sceneModel.reading
        title: root.sceneModel.reading ? qsTr("Reading the composition\u2026")
             : root.sceneModel.readFailed ? qsTr("The composition could not be read") : qsTr("No composition")
        message: root.sceneModel.reading ? ""
               : root.sceneModel.readFailed ? root.sceneModel.readStatus
               : root.sceneModel.canRead ? qsTr("Open a composition in After Effects, then click Read Comp (Ctrl+R).")
               : qsTr("Start After Effects with the RAF 3D plug-in installed. Its active composition appears here.")
    }
}
