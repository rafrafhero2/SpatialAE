import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
import QtQuick3D
import QtQuick3D.Helpers

// The 3D viewport. Draws what C++ computes from the scene (DrawingGeometry);
// navigation goes through the ViewportController and never changes the
// scene or After Effects.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    readonly property ViewportController view: sceneModel.view
    // The preset last chosen, until the view is moved by hand.
    property string presetName
    // Grid and names are preferences (Edit > Preferences, View menu).
    required property AppSettings settings
    readonly property bool showGrid: root.settings.showGrid
    readonly property bool showLabels: root.settings.showLabels
    // The gizmo handle under the pointer ("" for none).
    property string hoverPart
    // Looking through a camera rig (its settings are in the Inspector).
    readonly property bool onRig: root.view.activeRig.length > 0
    // A Path rig's path is being edited (its points and handles show).
    readonly property bool onPath: root.view.rigs.editedPath.length > 0
    // Textured view: layer snapshots and model files (ViewportAssets). In
    // Cards mode none of it exists in the scene.
    readonly property ViewportAssets assets: sceneModel.assets
    readonly property bool textured: assets.textured
    // Focus tools and the viewport's focus aids (never AE's rendered blur).
    readonly property FocusTools focusTools: sceneModel.focus
    readonly property bool focusAids: root.focusTools.peakingShown || root.focusTools.blurMapShown
    property bool focusOpen: false
    readonly property bool focusPicking: root.focusTools.pickMode.length > 0

    title: qsTr("Viewport")
    iconName: "views"
    color: Theme.viewportBackground

    headerTools: [
        Text {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            visible: root.sceneModel.hasScene
            rightPadding: Theme.spacingSm
            readonly property string projection: root.view.orthographic ? qsTr("orthographic") : qsTr("perspective")
            text: root.onRig ? qsTr("Camera rig: %1 (SpatialAe only)").arg(root.view.cameraName)
                : root.view.lookingThrough.length > 0 ? qsTr("Looking through %1 (navigating leaves it)").arg(root.view.lookingThrough)
                : root.presetName.length > 0 ? qsTr("%1 view, %2").arg(root.presetName).arg(projection)
                : qsTr("Free view, %1").arg(projection)
            color: root.onRig ? Theme.cameraRig : root.view.lookingThrough.length > 0 ? Theme.success : Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    ]

    signal filesDropped(var files)
    function flash(message) { hint.flash(message, true) }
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
    function switchCamera(key) {
        if (root.view.switchTo(key))
            root.presetName = ""
    }
    function nextCamera(step) {
        root.view.nextCamera(step)
        root.presetName = ""
    }
    function freeView() {
        root.view.freeView()
    }
    function newRig(mode) {
        if (root.view.newRig(mode).length > 0)
            root.presetName = ""
    }
    // A new Path rig from an animation preset at the playhead; looks through it.
    function newPath(preset) {
        if (root.view.newPath(preset, NaN, 5).length > 0) {
            root.presetName = ""
            hint.flash(qsTr("New rig with a motion path: scrub or play the timeline to preview it; drag its points to change it"))
        }
    }
    // Looks through a rig and shows it in the Inspector (the Scene panel's double-click).
    function openRig(id) {
        if (root.view.switchTo("rig:" + id))
            root.presetName = ""
    }
    // Sets an AE camera to a rig's view, as pending edits.
    function applyRig(rigId, layerId) {
        hint.flash(root.view.applyRigToAeCamera(rigId, layerId).message)
    }
    function aimRigAtSelection() {
        const why = root.view.aimRigAtSelection()
        if (why.length > 0)
            hint.flash(why)
    }
    function addBookmark() {
        root.view.addBookmark()
        hint.flash(qsTr("View saved as bookmark %1").arg(root.view.rigs.bookmarks.length))
    }
    function goToBookmark(number) {
        if (root.view.goToBookmarkNumber(number))
            root.presetName = ""
        else
            hint.flash(qsTr("No bookmark %1 yet").arg(number))
    }
    // " \u00b7 F frame", or nothing when the command has no keys.
    function keyHint(id, what) {
        const keys = Keymap.text(id)
        return keys.length > 0 ? " \u00b7 " + keys + " " + what : ""
    }
    function orbitBy(dx, dy) {
        root.view.orbit(dx, dy)
        root.presetName = ""
    }
    // Puts back what the gizmo or a path handle changed in this drag.
    function cancelDrag() {
        if (root.view.pathDragging)
            root.view.cancelPathDrag()
        if (root.view.gizmoDragging)
            root.view.cancelGizmoDrag()
        input.mode = 0
    }
    function toggleFocusPanel() {
        root.focusOpen = !root.focusOpen
        if (!root.focusOpen)
            root.focusTools.pickMode = ""
    }
    function toggleClickToFocus() {
        root.focusTools.pickMode = root.focusTools.pickMode === "focus" ? "" : "focus"
        if (root.focusTools.pickMode !== "focus" && root.focusTools.problem)
            hint.flash(root.focusTools.message)
    }
    function focusOnSelection() {
        root.focusTools.focusOnSelection()
        hint.flash(root.focusTools.message, !root.focusTools.problem)
    }
    // A click while picking: models are hit on their surface.
    function focusClick(x, y) {
        const hit = root.textured ? view3d.pick(x, y) : null
        let owner = hit ? hit.objectHit : null
        while (owner && owner.modelObjectId === undefined)
            owner = owner.parent
        root.focusTools.pickAt(x, y, !!owner, owner ? hit.scenePosition : Qt.vector3d(0, 0, 0),
                               owner ? owner.modelObjectId : 0)
        hint.flash(root.focusTools.message, !root.focusTools.problem)
    }
    function compView() {
        root.view.resetToComp()
        root.presetName = ""
    }
    function toggleProjection() {
        root.view.orthographic = !root.view.orthographic
    }
    function axisColor(axis) {
        return axis === 0 ? Theme.axisX : axis === 1 ? Theme.axisY : axis === 2 ? Theme.axisZ : Theme.textPrimary
    }

    View3D {
        id: view3d
        objectName: "viewport3d"
        anchors.fill: parent
        visible: root.sceneModel.hasScene
        camera: root.view.orthographic ? orthoCamera : perspectiveCamera

        onWidthChanged: root.updateSize()
        onHeightChanged: root.updateSize()

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: Theme.viewportBackground
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
            // Something neutral for metals and glossy materials to reflect
            // (not drawn; snapshots and overlays are unlit).
            lightProbe: !root.textured ? null
                        : !root.aeLit ? studioProbe
                        : !aeLights.hasEnvironment ? null
                        : aeLights.environmentImage.toString().length > 0 ? environmentProbe : tintedProbe
            probeExposure: root.aeLit ? aeLights.environmentExposure : 0.7
            probeOrientation: root.aeLit ? aeLights.environmentRotation : Qt.vector3d(0, 0, 0)
            effects: root.focusAids && focusAssist.ready ? [focusAssist] : []
        }

        FocusAssist {
            id: focusAssist
            values: root.focusTools.effect
            upSign: root.GraphicsInfo.api === GraphicsInfo.OpenGL ? 1 : -1
            peaking: root.focusTools.peakingShown ? 1 : 0
            blurMap: root.focusTools.blurMapShown ? 1 : 0
        }

        // Both cameras take the ViewportController's values, which also
        // drive picking and the gizmo (viewport::ViewProjection).
        PerspectiveCamera {
            id: perspectiveCamera
            position: root.view.position
            rotation: root.view.rotation
            fieldOfView: root.view.fieldOfView
            fieldOfViewOrientation: PerspectiveCamera.Vertical
            clipNear: root.view.clipNear
            clipFar: root.view.clipFar
        }
        OrthographicCamera {
            id: orthoCamera
            position: root.view.position
            rotation: root.view.rotation
            horizontalMagnification: root.view.orthoMagnification
            verticalMagnification: root.view.orthoMagnification
            clipNear: root.view.clipNear
            clipFar: root.view.clipFar
        }

        component LineModel: Model {
            property alias part: lineGeometry.part
            property alias opacityValue: lineMaterial.opacity
            pickable: false
            castsShadows: false
            geometry: DrawingGeometry {
                id: lineGeometry
                sceneModel: root.sceneModel
            }
            materials: DefaultMaterial {
                id: lineMaterial
                lighting: DefaultMaterial.NoLighting
                vertexColorsEnabled: true
                diffuseColor: "white"
            }
        }

        LineModel { part: DrawingGeometry.Grid; visible: root.showGrid }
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

        // --- Textured view --------------------------------------------------
        // A neutral studio light for models: a key from above front-left, a
        // soft fill from the other side, and ambient light from the probe. The layer
        // snapshots are unlit and keep their After Effects colours.
        Texture {
            id: studioProbe
            textureData: ProceduralSkyTextureData {
                textureQuality: ProceduralSkyTextureData.SkyTextureQualityLow
                skyTopColor: "#f2f3f5"
                skyHorizonColor: "#9a9ca2"
                groundHorizonColor: "#6c6d72"
                groundBottomColor: "#3a3b3f"
                sunEnergy: 0
            }
        }
        DirectionalLight {
            visible: root.textured ? !root.aeLit : root.sceneModel.solids.count > 0
            eulerRotation: Qt.vector3d(-40, -35, 0)
            brightness: 0.85
            // Without the Textured view there is no environment to light the sides.
            ambientColor: root.textured ? "black" : "#5a5a5e"
        }
        DirectionalLight {
            visible: root.textured ? !root.aeLit : root.sceneModel.solids.count > 0
            eulerRotation: Qt.vector3d(-15, 145, 0)
            brightness: 0.3
        }

        // The comp's own lights instead, when it has any that are on
        // (scene::sceneLighting converts them).
        Texture {
            id: tintedProbe // an environment light without a readable image
            textureData: ProceduralSkyTextureData {
                textureQuality: ProceduralSkyTextureData.SkyTextureQualityLow
                skyTopColor: root.tinted("#f2f3f5")
                skyHorizonColor: root.tinted("#9a9ca2")
                groundHorizonColor: root.tinted("#6c6d72")
                groundBottomColor: root.tinted("#3a3b3f")
                sunEnergy: 0
            }
        }
        Texture {
            id: environmentProbe
            source: aeLights.environmentImage
            mappingMode: Texture.LightProbe
        }
        DirectionalLight { // carries the ambient lights
            visible: root.aeLit
            brightness: 0
            ambientColor: aeLights.ambient
        }
        Repeater3D {
            model: aeLights.directionalCount
            delegate: DirectionalLight {
                required property int index
                readonly property var light: aeLights.directional[index] || root.noLight
                rotation: light.rotation
                color: light.color
                brightness: light.brightness
                castsShadow: light.castsShadow
                shadowFactor: light.shadowFactor
                shadowMapQuality: Light.ShadowMapQualityMedium
                shadowMapFar: root.shadowReach
            }
        }
        Repeater3D {
            model: aeLights.pointCount
            delegate: PointLight {
                required property int index
                readonly property var light: aeLights.point[index] || root.noLight
                position: light.position
                color: light.color
                brightness: light.brightness
                constantFade: light.constantFade
                linearFade: light.linearFade
                quadraticFade: light.quadraticFade
                castsShadow: light.castsShadow
                shadowFactor: light.shadowFactor
                shadowMapQuality: Light.ShadowMapQualityMedium
                shadowMapFar: root.shadowReach
            }
        }
        Repeater3D {
            model: aeLights.spotCount
            delegate: SpotLight {
                required property int index
                readonly property var light: aeLights.spot[index] || root.noLight
                position: light.position
                rotation: light.rotation
                color: light.color
                brightness: light.brightness
                coneAngle: light.coneAngle
                innerConeAngle: light.innerConeAngle
                constantFade: light.constantFade
                linearFade: light.linearFade
                quadraticFade: light.quadraticFade
                castsShadow: light.castsShadow
                shadowFactor: light.shadowFactor
                shadowMapQuality: Light.ShadowMapQualityMedium
                shadowMapFar: root.shadowReach
            }
        }

        // Layer snapshots on their layers' planes (world-space corners from
        // C++; aspect, anchor and every transform included).
        Repeater3D {
            model: root.assets.layerItems
            delegate: Model {
                id: plane
                required property double objectId
                required property string file
                required property string placement // 2D layers: "behind", "front" or "plane"
                required property int order
                readonly property bool stacked: placement === "behind" || placement === "front"
                pickable: false
                castsShadows: false
                visible: quad.valid && snapshot.ready
                // Drawn from the largest to the smallest.
                depthBias: placement === "behind" ? 1e7 + order * 1000
                         : placement === "front" ? -1e7 + order * 1000
                         : placement === "plane" ? order * 0.01 : 0
                geometry: TexturedQuadGeometry {
                    id: quad
                    sceneModel: root.sceneModel
                    objectId: plane.objectId
                }
                Texture {
                    id: picture
                    textureData: CachedTexture {
                        id: snapshot
                        file: plane.file
                    }
                    generateMipmaps: true
                    mipFilter: Texture.Linear
                }
                PrincipledMaterial {
                    id: planeMaterial
                    lighting: PrincipledMaterial.NoLighting
                    cullMode: Material.NoCulling
                    alphaMode: PrincipledMaterial.Blend
                    opacity: quad.layerOpacity
                    baseColor: "white"
                    baseColorMap: picture
                }
                FlatCardMaterial {
                    id: cardMaterial
                    image: picture
                    cardOpacity: quad.layerOpacity
                    cardDepth: plane.placement === "front" ? 0.00001 : 0.99999
                }
                materials: plane.stacked ? cardMaterial : planeMaterial
            }
        }

        // Model files at their objects' places, sized by assets::modelFit.
        Repeater3D {
            model: root.assets.modelItems
            delegate: Node {
                id: placed
                required property double objectId
                readonly property double modelObjectId: objectId
                required property string file
                ObjectPlacement {
                    id: placement
                    sceneModel: root.sceneModel
                    objectId: placed.objectId
                }
                visible: placement.valid
                position: placement.position
                rotation: placement.rotation
                scale: placement.scale
                ModelNode {
                    file: placed.file
                    surfacePicking: root.focusPicking
                    onFinished: (file, ok, error) => root.assets.modelFinished(file, ok, error)
                }
            }
        }

        // Images made 3D (ImageSolids), in both shading modes.
        component SolidPart: Model {
            id: solidPart
            property alias part: solidGeometry.part
            required property double solidId
            property real layerOpacity: 1
            visible: !solidGeometry.empty
            pickable: root.focusPicking
            geometry: SolidGeometry {
                id: solidGeometry
                sceneModel: root.sceneModel
                objectId: solidPart.solidId
            }
            materials: PrincipledMaterial {
                baseColor: solidGeometry.color
                opacity: solidPart.layerOpacity
                roughness: 0.55
                metalness: 0
                cullMode: Material.NoCulling // a mirrored layer turns its faces around
            }
        }
        Repeater3D {
            model: root.sceneModel.solids.items
            delegate: Node {
                id: solidNode
                required property double objectId
                readonly property double modelObjectId: objectId
                readonly property real shownOpacity: {
                    root.sceneModel.time // keyed Opacity
                    return root.sceneModel.layerOpacity(objectId)
                }
                ObjectPlacement {
                    id: solidPlacement
                    sceneModel: root.sceneModel
                    objectId: solidNode.objectId
                }
                visible: solidPlacement.valid
                position: solidPlacement.position
                rotation: solidPlacement.rotation
                scale: solidPlacement.scale
                SolidPart { part: SolidGeometry.Fill; solidId: solidNode.objectId; layerOpacity: solidNode.shownOpacity }
                SolidPart { part: SolidGeometry.Lines; solidId: solidNode.objectId; layerOpacity: solidNode.shownOpacity }
                SolidPart { part: SolidGeometry.Stroke; solidId: solidNode.objectId; layerOpacity: solidNode.shownOpacity }
            }
        }

        LineModel { part: DrawingGeometry.Links; opacityValue: 0.85 }
        LineModel { part: DrawingGeometry.CameraRigs }
        // The focus plane. Its area is left out while peaking or the blur map
        // is on (they colour the picture themselves).
        LineModel { part: DrawingGeometry.FocusLines }
        Model {
            pickable: false
            visible: !root.focusAids
            geometry: DrawingGeometry {
                sceneModel: root.sceneModel
                part: DrawingGeometry.FocusFill
            }
            materials: DefaultMaterial {
                lighting: DefaultMaterial.NoLighting
                vertexColorsEnabled: true
                diffuseColor: "white"
                opacity: 0.12
                cullMode: Material.NoCulling
                depthDrawMode: Material.NeverDepthDraw
            }
        }
        // Drawn last while a 2D picture lies in front of everything, so the
        // outlines stay in sight.
        LineModel {
            part: DrawingGeometry.ObjectLines
            opacityValue: root.assets.pictureInFront ? 0.999 : 1
            depthBias: root.assets.pictureInFront ? -2e7 : 0
        }
    }

    // The comp's After Effects lights; idle in Cards mode.
    SceneLights {
        id: aeLights
        objectName: "aeLights"
        sceneModel: root.sceneModel
        active: root.textured && root.settings.useAeLights
    }
    // They light the models: some are on at the playhead.
    readonly property bool aeLit: root.textured && aeLights.count > 0
    // How far shadow maps reach, in pixels.
    readonly property real shadowReach: 10000
    readonly property var noLight: ({ position: Qt.vector3d(0, 0, 0), rotation: Qt.quaternion(1, 0, 0, 0), color: "white",
                                      brightness: 0, coneAngle: 90, innerConeAngle: 45, constantFade: 1, linearFade: 0,
                                      quadraticFade: 0, castsShadow: false, shadowFactor: 0 })
    function tinted(sky) {
        const c = Qt.color(sky), t = aeLights.environmentColor
        return Qt.rgba(c.r * t.r, c.g * t.g, c.b * t.b, 1)
    }

    // The shading mode follows the saved preference.
    Binding {
        target: root.assets
        property: "textured"
        value: root.settings.texturedView
    }
    function setTextured(on) {
        root.settings.texturedView = on
    }

    function updateSize() {
        if (view3d.width > 0 && view3d.height > 0)
            root.view.setViewportSize(view3d.width, view3d.height)
    }
    Component.onCompleted: updateSize()

    // Selection mode from the keyboard modifiers (SceneViewModel.SelectMode).
    function clickMode(modifiers) {
        return (modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) ? SceneViewModel.Toggle : SceneViewModel.Replace
    }
    function boxMode(modifiers) {
        return (modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) ? SceneViewModel.Add : SceneViewModel.Replace
    }

    // Mouse: left click selects (Shift or Ctrl toggles), left drag on empty
    // space draws a selection box, left drag on the gizmo transforms;
    // Alt + left drag orbits, Ctrl + Alt + left drag looks around (turns an
    // Advanced rig's head), middle drag pans, right drag (or Alt + right)
    // zooms, the wheel zooms. On a camera rig these steer the rig.
    MouseArea {
        id: input
        anchors.fill: view3d
        enabled: root.sceneModel.hasScene
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        hoverEnabled: true
        focus: true
        cursorShape: root.focusPicking && mode === 0 ? Qt.CrossCursor : mode === 1 || mode === 6 || mode === 7 ? Qt.ClosedHandCursor : mode === 2 ? Qt.SizeAllCursor
                   : mode === 3 ? Qt.SizeVerCursor : mode === 4 ? Qt.ClosedHandCursor
                   : root.hoverPart.length > 0 ? Qt.PointingHandCursor : Qt.ArrowCursor

        property point last
        property point pressPos
        property bool dragged: false
        property int mode: 0 // 1 orbit, 2 pan, 3 zoom, 4 gizmo, 5 click or box, 6 look, 7 path handle, 8 focus click

        onPressed: mouse => {
            forceActiveFocus()
            last = Qt.point(mouse.x, mouse.y)
            pressPos = last
            dragged = false
            // Alt, or the preset's own key held down (Houdini: Space).
            const held = Keymap.registry && Keymap.registry.isHeld("viewport.navigate")
            const alt = held || (mouse.modifiers & Qt.AltModifier)
            if (mouse.button === Qt.MiddleButton) {
                mode = 2
            } else if (mouse.button === Qt.RightButton) {
                if (root.view.pathDragging) {
                    root.view.cancelPathDrag()
                    mode = 0
                } else if (root.view.gizmoDragging) {
                    root.view.cancelGizmoDrag()
                    mode = 0
                } else {
                    mode = 3
                }
            } else if (alt) {
                mode = (mouse.modifiers & Qt.ControlModifier) ? 6 : 1
            } else if (root.focusPicking) {
                mode = 8
            } else if (root.view.beginPathDrag(mouse.x, mouse.y)) {
                mode = 7
            } else if (root.view.beginGizmoDrag(mouse.x, mouse.y)) {
                mode = 4
            } else {
                if (root.view.gizmoProblem.length > 0)
                    hint.flash(root.view.gizmoProblem)
                mode = 5
            }
        }
        onPositionChanged: mouse => {
            if (mode === 0 && root.focusPicking) {
                root.hoverPart = ""
                return
            }
            if (mode === 0) {
                const handle = root.onPath ? root.view.pathHandleAt(mouse.x, mouse.y) : ({})
                root.hoverPart = handle.part ? "path" : root.view.gizmoPartAt(mouse.x, mouse.y)
                return
            }
            const dx = mouse.x - last.x
            const dy = mouse.y - last.y
            if (!dragged && Math.abs(mouse.x - pressPos.x) + Math.abs(mouse.y - pressPos.y) < 4)
                return
            dragged = true
            last = Qt.point(mouse.x, mouse.y)
            if (mode === 1) {
                root.view.orbit(dx, dy)
                root.presetName = ""
            } else if (mode === 6) {
                root.view.look(dx, dy)
                root.presetName = ""
            } else if (mode === 2) {
                root.view.pan(dx, dy)
            } else if (mode === 3) {
                root.view.dolly(-dy / 40)
            } else if (mode === 4) {
                root.view.dragGizmo(mouse.x, mouse.y, mouse.modifiers & Qt.ControlModifier)
            } else if (mode === 7) {
                root.view.dragPath(mouse.x, mouse.y, mouse.modifiers & Qt.ControlModifier)
            }
        }
        onReleased: mouse => {
            if (mode === 7) {
                root.view.endPathDrag()
            } else if (mode === 4) {
                const problem = root.view.gizmoProblem
                root.view.endGizmoDrag()
                if (problem.length > 0)
                    hint.flash(problem)
            } else if (mode === 8) {
                if (!dragged)
                    root.focusClick(mouse.x, mouse.y)
            } else if (mode === 5) {
                if (dragged)
                    root.view.selectInRect(pressPos.x, pressPos.y, mouse.x, mouse.y, root.boxMode(mouse.modifiers))
                else
                    root.view.pickAt(mouse.x, mouse.y, root.clickMode(mouse.modifiers))
            }
            mode = 0
            dragged = false
        }
        onCanceled: {
            if (mode === 7)
                root.view.cancelPathDrag()
            if (mode === 4)
                root.view.cancelGizmoDrag()
            mode = 0
            dragged = false
        }
        onExited: if (mode === 0) root.hoverPart = ""
        onDoubleClicked: mouse => {
            if (mouse.button === Qt.LeftButton && !root.focusPicking && root.sceneModel.selectedId !== 0)
                root.view.frameSelection()
        }
        onWheel: wheel => root.view.dolly(wheel.angleDelta.y / 120)
    }

    // --- Overlays ------------------------------------------------------------

    // Framing guides in the camera view.
    SafeGuides {
        objectName: "safeGuides"
        anchors.fill: view3d
        guides: root.view.frameGuides
        thirds: root.settings.guideThirds
        safeAreas: root.settings.guideSafeAreas
        crosshair: root.settings.guideCenter
    }

    // Names of cameras, lights and the active object.
    Repeater {
        model: root.showLabels && root.sceneModel.hasScene ? root.view.labels : []
        delegate: Rectangle {
            required property var modelData
            x: modelData.x + 10
            y: modelData.y - height - 6
            width: labelText.implicitWidth + 10
            height: labelText.implicitHeight + 4
            radius: 3
            color: Theme.overlay
            opacity: 0.9
            border.width: modelData.selected ? 1 : 0
            border.color: Theme.selectionMark
            Text {
                id: labelText
                anchors.centerIn: parent
                text: parent.modelData.text
                color: parent.modelData.kind === "rig" ? Theme.cameraRig
                     : parent.modelData.selected ? Theme.textPrimary : Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }
        }
    }

    // The transform gizmo, drawn from screen polylines computed in C++.
    Item {
        id: gizmoLayer
        anchors.fill: view3d
        visible: root.sceneModel.hasScene

        Repeater {
            model: root.view.gizmo
            delegate: Shape {
                id: stroke
                required property var modelData
                readonly property bool plane: modelData.part.length === 2
                readonly property bool hot: modelData.part === (root.view.gizmoDragging ? root.view.gizmoDragPart : root.hoverPart)
                readonly property color tint: root.axisColor(modelData.axis)
                anchors.fill: parent
                preferredRendererType: Shape.CurveRenderer
                opacity: modelData.behind ? 0.25 : root.view.gizmoDragging && !hot ? 0.35 : 1
                ShapePath {
                    strokeColor: stroke.hot ? Qt.lighter(stroke.tint, 1.4) : stroke.tint
                    strokeWidth: stroke.modelData.filled ? 1 : stroke.hot ? 3.2 : 2
                    fillColor: !stroke.modelData.filled ? "transparent"
                             : stroke.plane ? Qt.rgba(stroke.tint.r, stroke.tint.g, stroke.tint.b, stroke.hot ? 0.6 : 0.32)
                             : stroke.modelData.part === "center" ? Qt.rgba(1, 1, 1, stroke.hot ? 0.55 : 0.18)
                             : (stroke.hot ? Qt.lighter(stroke.tint, 1.4) : stroke.tint)
                    joinStyle: ShapePath.RoundJoin
                    capStyle: ShapePath.RoundCap
                    PathPolyline {
                        path: stroke.modelData.filled ? stroke.modelData.points.concat([stroke.modelData.points[0]])
                                                      : stroke.modelData.points
                    }
                }
            }
        }
    }

    // Selection box.
    Rectangle {
        visible: input.mode === 5 && input.dragged
        x: Math.min(input.pressPos.x, input.last.x)
        y: Math.min(input.pressPos.y, input.last.y)
        width: Math.abs(input.last.x - input.pressPos.x)
        height: Math.abs(input.last.y - input.pressPos.y)
        color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.12)
        border.width: 1
        border.color: Theme.accent
    }

    // What the drag has changed so far.
    Rectangle {
        visible: root.view.gizmoDragging && root.view.gizmoReadout.length > 0
        x: Math.min(input.last.x + 18, parent.width - width - 4)
        y: Math.max(input.last.y - height - 10, 4)
        width: readoutColumn.implicitWidth + Theme.spacingSm * 2
        height: readoutColumn.implicitHeight + 6
        radius: Theme.radiusSm
        color: Theme.overlay
        border.width: 1
        border.color: Theme.border
        Column {
            id: readoutColumn
            anchors.centerIn: parent
            Text {
                text: root.view.gizmoReadout
                color: Theme.textPrimary
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSizeSm
            }
            Text {
                visible: root.view.gizmoProblem.length > 0
                width: Math.min(implicitWidth, 360)
                wrapMode: Text.Wrap
                text: root.view.gizmoProblem
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
            }
        }
    }
    component BarSeparator: Rectangle {
        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        width: 1
        height: 18
        color: Theme.divider
    }

    // Floating transform toolbar.
    Rectangle {
        id: toolBar
        visible: root.sceneModel.hasScene
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: Theme.spacingSm
        width: toolRow.implicitWidth + Theme.spacingXs * 2
        height: toolRow.implicitHeight + Theme.spacingXs * 2
        radius: Theme.radiusMd
        color: Theme.overlay
        border.width: 1
        border.color: Theme.border

        Row {
            id: toolRow
            anchors.centerIn: parent
            spacing: Theme.spacingXxs

            ToolbarButton {
                iconName: "move"
                checked: root.view.tool === "move"
                toolTipText: qsTr("Move%1: drag an arrow, a square for a plane, or the centre in the view plane. Ctrl snaps to 10 px").arg(Keymap.hint("transform.move"))
                onClicked: root.view.tool = "move"
            }
            ToolbarButton {
                iconName: "rotate"
                checked: root.view.tool === "rotate"
                toolTipText: qsTr("Rotate%1: drag a ring. Sets X, Y and Z Rotation; Orientation is kept. Ctrl snaps to 15\u00b0").arg(Keymap.hint("transform.rotate"))
                onClicked: root.view.tool = "rotate"
            }
            ToolbarButton {
                iconName: "scale"
                checked: root.view.tool === "scale"
                toolTipText: qsTr("Scale%1: drag a handle for one axis or the centre for all. Always along the layer's own axes. Ctrl snaps to 10 %").arg(Keymap.hint("transform.scale"))
                onClicked: root.view.tool = "scale"
            }
            BarSeparator {}
            ToolbarButton {
                iconName: root.view.localSpace ? "local" : "world"
                text: root.view.localSpace ? qsTr("Local") : qsTr("World")
                toolTipText: root.view.localSpace
                    ? qsTr("Local axes: move and rotate along the layer's own axes (L switches to World)")
                    : qsTr("World axes: move and rotate along the comp's X, Y and Z (L switches to Local)")
                onClicked: root.view.localSpace = !root.view.localSpace
            }
        }
    }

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
                onClicked: root.compView()
            }
            ToolbarButton {
                iconName: "frame"
                toolTipText: qsTr("Frame the selection, or everything%1").arg(Keymap.hint("view.frameSelection"))
                onClicked: root.view.frameSelection()
            }
            ToolbarButton {
                iconName: "frameAll"
                toolTipText: qsTr("Frame all objects%1").arg(Keymap.hint("view.frameAll"))
                onClicked: root.view.frameAll()
            }
            ToolbarButton {
                iconName: "camera"
                checked: root.view.lookingThrough.length > 0
                toolTipText: qsTr("Look through the selected camera, or the comp's active camera%1").arg(Keymap.hint("view.lookThrough"))
                onClicked: root.lookThrough()
            }
            ToolbarButton {
                id: cameraButton
                iconName: root.onRig ? "rig" : "chevronDown"
                text: root.view.cameraName.length > 0 ? root.view.cameraName : qsTr("Free View")
                checked: cameraMenu.visible
                toolTipText: qsTr("Switch cameras: the free view, After Effects cameras (looked through, never moved) and SpatialAe camera rigs%1").arg(Keymap.hint("camera.next"))
                onClicked: cameraMenu.visible ? cameraMenu.close() : cameraMenu.popup(cameraButton, 0, cameraButton.height + 4)

                StyledMenu {
                    id: cameraMenu
                    // The cameras go first, in order (a Repeater inside a Menu
                    // does not keep its place among the other items).
                    Instantiator {
                        model: root.view.cameraChoices
                        delegate: StyledMenuItem {
                            required property var modelData
                            text: modelData.kind === "ae" ? qsTr("%1  \u2014 AE camera").arg(modelData.name)
                                : modelData.kind === "rig" ? (modelData.mode === "path"
                                                              ? qsTr("%1  \u2014 rig, motion path").arg(modelData.name)
                                                              : qsTr("%1  \u2014 rig").arg(modelData.name))
                                : modelData.name
                            checkable: true
                            checked: root.view.camera === modelData.key
                            onTriggered: root.switchCamera(modelData.key)
                        }
                        onObjectAdded: (index, object) => cameraMenu.insertItem(index, object)
                        onObjectRemoved: (index, object) => cameraMenu.removeItem(object)
                    }
                    StyledMenuSeparator {}
                    StyledMenuItem { text: qsTr("New Free Rig from This View"); onTriggered: root.newRig("free") }
                    StyledMenuItem { text: qsTr("New Orbit Rig from This View"); onTriggered: root.newRig("orbit") }
                    StyledMenuItem { text: qsTr("New Advanced Rig from This View"); onTriggered: root.newRig("advanced") }
                    StyledMenuSeparator {}
                    StyledMenuItem {
                        text: qsTr("Show Rig in Inspector")
                        enabled: root.onRig
                        onTriggered: root.view.rigs.selectedRig = root.view.activeRig
                    }
                }
            }
            ToolbarButton {
                id: bookmarkButton
                iconName: "bookmark"
                checked: bookmarkPopup.visible
                toolTipText: qsTr("View bookmarks: save views and go back to them (saving: %1)").arg(Keymap.text("camera.addBookmark") || qsTr("Camera menu"))
                onClicked: bookmarkPopup.visible ? bookmarkPopup.close() : bookmarkPopup.open()

                Popup {
                    id: bookmarkPopup
                    y: bookmarkButton.height + 4
                    x: bookmarkButton.width - width
                    width: 300
                    padding: Theme.spacingSm
                    background: Rectangle {
                        radius: Theme.radiusMd
                        color: Theme.panelBackground
                        border.width: 1
                        border.color: Theme.border
                    }
                    contentItem: Column {
                        spacing: Theme.spacingXs
                        Row {
                            width: parent.width
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - addBookmarkButton.width
                                text: qsTr("Bookmarks")
                                color: Theme.textPrimary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMd
                            }
                            ToolbarButton {
                                id: addBookmarkButton
                                iconName: "plus"
                                text: qsTr("Add")
                                toolTipText: qsTr("Save the current view%1").arg(Keymap.hint("camera.addBookmark"))
                                onClicked: root.addBookmark()
                            }
                        }
                        Text {
                            visible: root.view.rigs.bookmarks.length === 0
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: qsTr("No bookmarks yet. The + button saves the current view%1.").arg(Keymap.hint("camera.addBookmark"))
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                        }
                        Repeater {
                            model: root.view.rigs.bookmarks
                            delegate: Row {
                                id: bookmarkRow
                                required property var modelData
                                width: parent.width
                                spacing: Theme.spacingXs
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 14
                                    text: bookmarkRow.modelData.number <= 9 ? bookmarkRow.modelData.number : ""
                                    color: Theme.textDisabled
                                    font.family: Theme.monoFamily
                                    font.pixelSize: Theme.fontSizeSm
                                }
                                StyledTextField {
                                    id: bookmarkName
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 14 - 3 * 26 - Theme.spacingXs * 4
                                    height: 24
                                    text: bookmarkRow.modelData.name
                                    selectByMouse: true
                                    color: Theme.textPrimary
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                    background: Rectangle {
                                        radius: Theme.radiusSm
                                        color: bookmarkName.activeFocus ? Theme.surfaceSunken
                                             : bookmarkName.hovered ? Theme.surfaceRaised : "transparent"
                                        border.width: bookmarkName.activeFocus ? 1 : 0
                                        border.color: Theme.accent
                                    }
                                    onEditingFinished: {
                                        if (text !== bookmarkRow.modelData.name) {
                                            const why = root.view.rigs.renameBookmark(bookmarkRow.modelData.id, text)
                                            if (why.length > 0) {
                                                text = bookmarkRow.modelData.name
                                                hint.flash(why)
                                            }
                                        }
                                    }
                                    onAccepted: focus = false
                                }
                                ToolbarButton {
                                    iconName: "eye"
                                    toolTipText: qsTr("Go to this view")
                                    onClicked: {
                                        if (root.view.goToBookmark(bookmarkRow.modelData.id))
                                            root.presetName = ""
                                    }
                                }
                                ToolbarButton {
                                    iconName: "refresh"
                                    toolTipText: qsTr("Replace with the current view")
                                    onClicked: root.view.updateBookmark(bookmarkRow.modelData.id)
                                }
                                ToolbarButton {
                                    iconName: "discard"
                                    toolTipText: qsTr("Delete this bookmark")
                                    onClicked: root.view.rigs.deleteBookmark(bookmarkRow.modelData.id)
                                }
                            }
                        }
                    }
                }
            }
            ToolbarButton {
                iconName: "focus"
                checked: root.focusOpen
                toolTipText: qsTr("Focus: focus plane, click to focus, rack focus and focus aids%1").arg(Keymap.hint("camera.focusPanel"))
                onClicked: root.toggleFocusPanel()
            }
            BarSeparator {}
            ToolbarButton {
                iconName: "wireframe"
                checked: !root.textured
                toolTipText: qsTr("Cards: wireframes and flat cards, the fastest view%1").arg(Keymap.hint("view.textured"))
                onClicked: root.setTextured(false)
            }
            ToolbarButton {
                iconName: "textured"
                checked: root.textured
                toolTipText: qsTr("Textured: layer snapshots from After Effects and 3D models with materials and light%1").arg(Keymap.hint("view.textured"))
                onClicked: root.setTextured(true)
            }
            ToolbarButton {
                objectName: "aeLightsButton"
                visible: root.textured
                iconName: "light"
                checked: root.settings.useAeLights
                toolTipText: (!root.settings.useAeLights
                              ? qsTr("Studio light: the comp's After Effects lights are not used. Click to use them%1")
                              : aeLights.count === 0
                              ? qsTr("After Effects lights: none are on here, so models have the studio light%1")
                              : aeLights.leftOut > 0
                              ? qsTr("After Effects lights light the models (%2 of %3: more than the renderer can use). Click for the studio light%1")
                                    .arg("%1").arg(aeLights.count - aeLights.leftOut).arg(aeLights.count)
                              : qsTr("After Effects lights light the models (%n on). Click for the studio light%1", "", aeLights.count))
                             .arg(Keymap.hint("view.aeLights"))
                onClicked: root.settings.useAeLights = !root.settings.useAeLights
            }
            ToolbarButton {
                objectName: "show2DButton"
                iconName: "layer2d"
                checked: root.settings.show2DLayers
                toolTipText: (root.settings.show2DLayers ? qsTr("2D layers are shown. Click to hide them from the viewport%1")
                                                         : qsTr("2D layers are hidden from the viewport. Click to show them%1"))
                             .arg(Keymap.hint("view.show2D"))
                onClicked: root.settings.show2DLayers = !root.settings.show2DLayers
            }
            ToolbarButton {
                visible: root.textured
                iconName: "refresh"
                enabled: !root.assets.refreshing
                toolTipText: root.assets.canRefresh
                             ? qsTr("Refresh Textures: render a new snapshot of each layer in After Effects (never on scrubbing)")
                             : qsTr("Refresh Textures needs After Effects with the current SpatialAe Bridge")
                onClicked: root.assets.refreshTextures()
            }
            BarSeparator {}
            ToolbarButton {
                iconName: root.view.orthographic ? "orthographic" : "perspective"
                text: root.view.orthographic ? qsTr("Ortho") : qsTr("Persp")
                toolTipText: qsTr("Switch between perspective and orthographic projection%1").arg(Keymap.hint("view.orthographic"))
                onClicked: root.toggleProjection()
            }
            ToolbarButton {
                id: presetButton
                text: root.presetName.length > 0 ? root.presetName : qsTr("View")
                iconName: "views"
                checked: presetMenu.visible
                toolTipText: qsTr("After Effects' fixed views, shown orthographic as in After Effects; orbiting returns to perspective")
                onClicked: presetMenu.visible ? presetMenu.close() : presetMenu.popup(presetButton, 0, presetButton.height + 4)

                StyledMenu {
                    id: presetMenu
                    Repeater {
                        model: [
                            { name: "front", label: qsTr("Front") }, { name: "back", label: qsTr("Back") },
                            { name: "left", label: qsTr("Left") }, { name: "right", label: qsTr("Right") },
                            { name: "top", label: qsTr("Top") }, { name: "bottom", label: qsTr("Bottom") }
                        ]
                        delegate: StyledMenuItem {
                            required property var modelData
                            text: modelData.label
                            checkable: true
                            checked: root.presetName === modelData.label
                            onTriggered: root.showPreset(modelData.name, modelData.label)
                        }
                    }
                }
            }
            ToolbarButton {
                id: overlaysButton
                objectName: "overlaysButton"
                iconName: "guides"
                checked: overlaysPopup.visible || root.settings.guideThirds || root.settings.guideSafeAreas || root.settings.guideCenter
                toolTipText: qsTr("Overlays: framing guides over the camera view (never in After Effects' output)")
                onClicked: overlaysPopup.visible ? overlaysPopup.close() : overlaysPopup.open()

                Popup {
                    id: overlaysPopup
                    objectName: "overlaysPopup"
                    y: overlaysButton.height + 4
                    x: overlaysButton.width - width
                    width: 250
                    padding: Theme.spacingMd
                    focus: true // for Escape
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                    background: Rectangle {
                        radius: Theme.radiusMd
                        color: Theme.panelBackground
                        border.width: 1
                        border.color: Theme.border
                    }
                    contentItem: Column {
                        spacing: Theme.spacingSm
                        Text {
                            text: qsTr("Overlays")
                            color: Theme.textPrimary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMd
                        }
                        StyledSwitch {
                            text: qsTr("Rule of Thirds")
                            checked: root.settings.guideThirds
                            onToggled: root.settings.guideThirds = checked
                        }
                        StyledSwitch {
                            text: qsTr("Title / Action Safe")
                            checked: root.settings.guideSafeAreas
                            onToggled: root.settings.guideSafeAreas = checked
                        }
                        StyledSwitch {
                            text: qsTr("Center Crosshair")
                            checked: root.settings.guideCenter
                            onToggled: root.settings.guideCenter = checked
                        }
                        Text {
                            visible: root.view.frameGuides.visible !== true
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: qsTr("Shown when you look through a camera or a camera rig%1.").arg(Keymap.hint("view.lookThrough"))
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                        }
                    }
                }
            }
            ToolbarButton {
                id: showButton
                iconName: "eye"
                checked: showMenu.visible
                toolTipText: qsTr("Show or hide the grid, parent links and names")
                onClicked: showMenu.visible ? showMenu.close() : showMenu.popup(showButton, 0, showButton.height + 4)

                StyledMenu {
                    id: showMenu
                    StyledMenuItem {
                        text: qsTr("Grid and Axes")
                        checkable: true
                        checked: root.showGrid
                        onTriggered: root.settings.showGrid = !root.settings.showGrid
                    }
                    StyledMenuItem {
                        text: qsTr("Parent Links")
                        checkable: true
                        checked: root.sceneModel.parentLinks
                        onTriggered: root.sceneModel.parentLinks = !root.sceneModel.parentLinks
                    }
                    StyledMenuItem {
                        text: qsTr("Camera and Light Names")
                        checkable: true
                        checked: root.showLabels
                        onTriggered: root.settings.showLabels = !root.settings.showLabels
                    }
                }
            }
        }
    }

    // The focus plane's distance, at the plane.
    Rectangle {
        readonly property var info: root.focusTools.label
        visible: root.sceneModel.hasScene && info.visible
        x: Math.max(Theme.spacingSm, Math.min((info.x || 0) - width / 2, root.width - width - Theme.spacingSm))
        y: Math.max(48, Math.min((info.y || 0) + 6, view3d.y + view3d.height - 64))
        width: focusText.implicitWidth + 12
        height: focusText.implicitHeight + 6
        radius: 3
        color: Theme.overlay
        Text {
            id: focusText
            anchors.centerIn: parent
            text: parent.info.text || ""
            color: root.focusTools.state.depthOfField ? Theme.focusPlane : Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
        }
    }

    // What the aids are, for as long as they colour the picture.
    Rectangle {
        id: aidChip
        visible: root.sceneModel.hasScene && root.focusAids && root.focusTools.effect.valid === true
        anchors.top: previewChip.visible && x < previewChip.x + previewChip.width + Theme.spacingSm
                     ? previewChip.bottom : viewBar.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.margins: Theme.spacingSm
        width: aidRow.implicitWidth + Theme.spacingMd * 2
        height: 26
        radius: 13
        color: Theme.overlay
        border.width: 1
        border.color: Theme.focusPlane
        Row {
            id: aidRow
            anchors.centerIn: parent
            spacing: Theme.spacingSm
            component Key: Row {
                property color tint
                property string name
                spacing: Theme.spacingXs
                anchors.verticalCenter: parent ? parent.verticalCenter : undefined
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8
                    height: 8
                    radius: 2
                    color: parent.tint
                }
                Text {
                    text: parent.name
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }
            Key { visible: root.focusTools.peakingShown; tint: Theme.focusPeaking; name: qsTr("in focus") }
            Key { visible: root.focusTools.blurMapShown; tint: Theme.blurInFront; name: qsTr("blurred, in front") }
            Key { visible: root.focusTools.blurMapShown; tint: Theme.blurBehind; name: qsTr("blurred, behind") }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.focusTools.state.depthOfField
                      ? qsTr("Viewport estimate, not After Effects' render")
                      : qsTr("Estimate. Depth of Field is off: After Effects renders everything sharp")
                color: root.focusTools.state.depthOfField ? Theme.textSecondary : Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }

    FocusPanel {
        z: 5 // above the axis widget
        visible: root.focusOpen && root.sceneModel.hasScene
        anchors.top: aidChip.visible ? aidChip.bottom : viewBar.bottom
        anchors.right: parent.right
        anchors.margins: Theme.spacingSm
        maximumHeight: root.height - y - Theme.spacingMd
        focusTools: root.focusTools
        hasSelection: root.sceneModel.selectionCount > 0
        onClosed: root.toggleFocusPanel()
    }

    // Pending edits: the viewport is a preview, not After Effects.
    Rectangle {
        id: previewChip
        visible: root.sceneModel.hasScene && root.sceneModel.editCount > 0
        anchors.top: toolBar.bottom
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

    // Textured view status: snapshot progress and problems.
    Rectangle {
        id: assetChip
        visible: root.sceneModel.hasScene && root.textured && root.assets.status.length > 0
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: Theme.spacingSm
        width: assetRow.width + Theme.spacingMd * 2
        height: 26
        radius: 13
        color: Theme.overlay
        border.width: 1
        border.color: Theme.border
        Row {
            id: assetRow
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingMd
            spacing: Theme.spacingSm
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "image"
                size: 14
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                // Limited by the panel, not the chip (which follows this row).
                width: Math.min(implicitWidth, Math.max(80, root.width - 260))
                elide: Text.ElideRight
                text: root.assets.status
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            Text {
                visible: root.assets.refreshing
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Cancel")
                color: Theme.accent
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.assets.cancelRefresh()
                }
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
                        color: axis.away ? axis.tint : Theme.windowBackground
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
            : root.focusTools.pickMode === "focus" ? qsTr("Click to focus: click what should be sharp \u00b7 Esc stops")
            : root.focusPicking ? qsTr("Rack focus: click what it %1 on \u00b7 Esc cancels").arg(root.focusTools.pickMode === "from" ? qsTr("starts") : qsTr("ends"))
            : root.view.gizmoUnavailable.length > 0 ? qsTr("No gizmo: %1").arg(root.view.gizmoUnavailable)
            : root.onRig ? qsTr("Steering the rig %1: Alt+drag \u00b7 Ctrl+Alt+drag look \u00b7 Middle-drag \u00b7 Wheel%2").arg(root.view.cameraName).arg(root.keyHint("rig.flyForward", qsTr("fly")) + root.keyHint("camera.next", qsTr("next camera")))
            : qsTr("Click select \u00b7 Drag box \u00b7 Alt+drag orbit \u00b7 Ctrl+Alt+drag look \u00b7 Middle-drag pan \u00b7 Wheel or right-drag zoom%1").arg(root.keyHint("view.frameSelection", qsTr("frame")) + root.keyHint("view.frameAll", qsTr("all"))
                + root.keyHint("camera.next", qsTr("cameras")) + root.keyHint("camera.addBookmark", qsTr("bookmark")))
        property bool flashGood: false
        color: flashText.length > 0 ? (flashGood ? Theme.textPrimary : Theme.warning) : Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm

        function flash(message, good) {
            flashGood = good === true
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
               : root.sceneModel.canRead ? qsTr("Open a composition in After Effects, then click Read Comp%1.").arg(Keymap.hint("file.read"))
               : qsTr("Start After Effects with the SpatialAe plug-in installed. Its active composition appears here.")
    }

    FileDrop {
        objectName: "viewportDrop"
        anchors.fill: parent
        enabled: root.sceneModel.hasScene
        onFilesDropped: files => root.filesDropped(files)
    }
}
