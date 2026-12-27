import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

// Editor shell. Owns layout only; application state comes from appModel,
// the scene from sceneModel.
ApplicationWindow {
    id: window

    // Provided by C++ (spatialae::app::Application) through initial properties.
    required property AppViewModel appModel
    required property SceneViewModel sceneModel
    required property AppSettings settings
    required property ShortcutRegistry shortcuts
    required property Feedback feedback
    required property Updater updater

    // The installer's Update button starts SpatialAe with --check-for-updates.
    function checkForUpdates() { updateDialog.checkNow() }

    // A refused menu edit (Layer menu) is shown as a warning toast.
    function report(error) {
        if (error.length > 0)
            errorToast.show(errorToast.severityWarning, qsTr("Edit"), qsTr("Not changed: %1").arg(error))
    }

    // A refused keyframe edit (Keyframes menu, F9...) is shown as a warning toast.
    function keyEdit(error) {
        if (error.length > 0)
            errorToast.show(errorToast.severityWarning, qsTr("Keyframes"), error)
    }
    // The Delete key, as in After Effects: selected keyframes first, else
    // every selected layer and camera rig (one undo step).
    // While a text or number field is being typed in, no shortcut fires.
    readonly property bool textInputFocused: {
        const item = window.activeFocusItem
        return !!item && item.readOnly === false && item.selectByMouse !== undefined
    }
    readonly property bool canDelete: sceneModel.hasScene && !sceneModel.committing
                                      && anySelected
    readonly property bool anySelected: sceneModel.selectedItems.length > 0 || sceneModel.keys.selectionCount > 0
    function deleteSelection() {
        if (window.sceneModel.keys.selectionCount > 0) {
            window.keyEdit(window.sceneModel.keys.deleteSelected())
        } else if (window.anySelected) {
            const why = window.sceneModel.deleteSelected()
            if (why.length > 0)
                errorToast.show(errorToast.severityWarning, qsTr("Delete"), why)
        }
    }

    // Escape, wherever the keyboard is: puts back what is being dragged,
    // else leaves click to focus, else clears the selection.
    function cancel() {
        if (Keymap.dragOwner)
            Keymap.dragOwner.cancelDrag()
        else if (window.sceneModel.view.pathDragging || window.sceneModel.view.gizmoDragging)
            viewportPanel.cancelDrag()
        else if (window.sceneModel.focus.pickMode.length > 0)
            window.sceneModel.focus.pickMode = ""
        else if (window.anySelected)
            window.sceneModel.clearSelection()
    }

    // The panels whose own shortcuts work now, the one that wins first:
    // those of the panel clicked last. Looking through a rig, the viewport
    // and the rig's Inspector steer it.
    readonly property var activePanels: {
        const steering = window.sceneModel.view.activeRig.length > 0
        switch (Keymap.activePanel) {
        case viewportPanel: return steering ? ["cameraRig", "viewport"] : ["viewport"]
        case timelinePanel: return timelinePanel.graphOpen ? ["graphEditor", "timeline"] : ["timeline"]
        case inspectorPanel: return steering && window.sceneModel.showsRig ? ["cameraRig"] : []
        default: return []
        }
    }
    onActivePanelsChanged: window.shortcuts.setActivePanels(window.activePanels)
    // Only the viewport shows (UI state only).
    property bool viewportMaximized: false
    Component.onCompleted: {
        Keymap.registry = window.shortcuts
        Keymap.activePanel = viewportPanel
    }

    width: 1600
    height: 900
    minimumWidth: 960
    minimumHeight: 600
    visible: true
    title: appModel.applicationName
    color: Theme.windowBackground

    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    // Uncommitted edits are kept or discarded deliberately, never lost.
    property bool closeDecided: false
    onClosing: (close) => {
        if (window.closeDecided)
            return
        if (window.sceneModel.editCount > 0) {
            close.accepted = false
            closeDialog.open()
        } else {
            window.sceneModel.prepareToClose(true)
        }
    }

    palette {
        window: Theme.panelBackground
        windowText: Theme.textPrimary
        base: Theme.panelBackground
        alternateBase: Theme.panelHeader
        text: Theme.textPrimary
        button: Theme.surfaceRaised
        buttonText: Theme.textPrimary
        accent: Theme.accent // not the Windows accent colour
        highlight: Theme.accent
        highlightedText: Theme.textOnAccent
        light: Theme.surfaceHover
        midlight: Theme.surfaceRaised
        mid: Theme.divider
        dark: Theme.windowBackground
        shadow: Theme.windowBackground
        toolTipBase: Theme.surfaceRaised
        toolTipText: Theme.textPrimary
        placeholderText: Theme.textDisabled
    }

    // Each CommandAction gets its keys from the ShortcutRegistry (Edit >
    // Keyboard Shortcuts) through CommandKeys, below.
    menuBar: StyledMenuBar {
        StyledMenu {
            title: qsTr("&File")
            CommandAction {
                text: qsTr("&Read Active Comp")
                command: "file.read"
                enabled: window.sceneModel.canRead
                onTriggered: window.sceneModel.readActiveComp()
            }
            CommandAction {
                text: qsTr("&Import 3D Model\u2026")
                command: "file.importModel"
                enabled: window.sceneModel.hasScene
                onTriggered: modelDialog.open()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("E&xit")
                command: "file.exit"
                onTriggered: window.close()
            }
        }
        StyledMenu {
            title: qsTr("&Edit")
            CommandAction {
                text: qsTr("&Undo Edit")
                command: "edit.undo"
                enabled: window.sceneModel.canUndoEdit
                onTriggered: window.sceneModel.undoEdit()
            }
            CommandAction {
                text: qsTr("&Redo Edit")
                command: "edit.redo"
                enabled: window.sceneModel.canRedoEdit
                onTriggered: window.sceneModel.redoEdit()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Select &All")
                command: "edit.selectAll"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.selectAll()
            }
            CommandAction {
                text: qsTr("Deselect All")
                command: "edit.deselectAll"
                enabled: window.anySelected
                onTriggered: window.sceneModel.clearSelection()
            }
            CommandAction {
                text: qsTr("Ca&ncel / Clear Selection")
                command: "edit.cancel"
                enabled: window.sceneModel.hasScene
                onTriggered: window.cancel()
            }
            CommandAction {
                text: qsTr("&Delete")
                command: "keys.delete"
                enabled: window.canDelete
                onTriggered: window.deleteSelection()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Commit to After Effects")
                command: "edit.commit"
                enabled: window.sceneModel.canCommit
                onTriggered: window.sceneModel.commitEdits()
            }
            CommandAction {
                text: qsTr("&Discard Edits")
                command: "edit.discard"
                enabled: window.sceneModel.editCount > 0 && !window.sceneModel.committing
                onTriggered: window.sceneModel.discardEdits()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Keyboard Shortcuts\u2026")
                command: "edit.shortcuts"
                onTriggered: shortcutsDialog.open()
            }
            CommandAction {
                text: qsTr("&Preferences\u2026")
                command: "edit.preferences"
                onTriggered: preferencesDialog.open()
            }
        }
        StyledMenu {
            title: qsTr("&Layer")
            CommandAction {
                text: qsTr("&Rename")
                command: "layer.rename"
                enabled: window.sceneModel.selectionCount === 1
                onTriggered: hierarchyPanel.renameSelection()
            }
            CommandAction {
                text: qsTr("&Convert to 3D")
                command: "layer.convertTo3D"
                enabled: window.sceneModel.solids.canConvert
                onTriggered: window.convertTo3D()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Video (Show)")
                command: "layer.video"
                checkable: true
                checked: window.sceneModel.selectionVisible
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.report(window.sceneModel.setLayerSwitch(window.sceneModel.selectedIds, "video",
                                                                            !window.sceneModel.selectionVisible))
            }
            CommandAction {
                text: qsTr("&Lock")
                command: "layer.lock"
                checkable: true
                checked: window.sceneModel.selectionLocked
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.report(window.sceneModel.setLayerSwitch(window.sceneModel.selectedIds, "locked",
                                                                            !window.sceneModel.selectionLocked))
            }
            CommandAction {
                text: qsTr("&Unparent")
                command: "layer.unparent"
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.report(window.sceneModel.setParents(window.sceneModel.selectedIds, 0,
                                                                        window.settings.parentKeepsPosition))
            }
            StyledMenu {
                title: qsTr("&Arrange")
                enabled: window.sceneModel.selectionCount > 0
                CommandAction {
                    text: qsTr("Bring Layer to &Front")
                    command: "layer.bringToFront"
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("front"))
                }
                CommandAction {
                    text: qsTr("Bring Layer For&ward")
                    command: "layer.bringForward"
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("forward"))
                }
                CommandAction {
                    text: qsTr("Send Layer Back&ward")
                    command: "layer.sendBackward"
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("backward"))
                }
                CommandAction {
                    text: qsTr("Send Layer to &Back")
                    command: "layer.sendToBack"
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("back"))
                }
            }
        }
        StyledMenu {
            title: qsTr("&View")
            CommandAction {
                text: qsTr("&Comp View")
                command: "view.compView"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.compView()
            }
            CommandAction {
                text: qsTr("&Frame Selection")
                command: "view.frameSelection"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.view.frameSelection()
            }
            CommandAction {
                text: qsTr("Frame &All")
                command: "view.frameAll"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.view.frameAll()
            }
            CommandAction {
                text: qsTr("&Look Through Camera")
                command: "view.lookThrough"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.lookThrough()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Orthographic")
                command: "view.orthographic"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.orthographic
                onTriggered: viewportPanel.toggleProjection()
            }
            CommandAction { text: qsTr("Front"); command: "view.front"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("front", qsTr("Front")) }
            CommandAction { text: qsTr("Back"); command: "view.back"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("back", qsTr("Back")) }
            CommandAction { text: qsTr("Left"); command: "view.left"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("left", qsTr("Left")) }
            CommandAction { text: qsTr("Right"); command: "view.right"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("right", qsTr("Right")) }
            CommandAction { text: qsTr("Top"); command: "view.top"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("top", qsTr("Top")) }
            CommandAction { text: qsTr("Bottom"); command: "view.bottom"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("bottom", qsTr("Bottom")) }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Grid and Axes")
                command: "view.grid"
                checkable: true
                checked: window.settings.showGrid
                onTriggered: window.settings.showGrid = !window.settings.showGrid
            }
            CommandAction {
                text: qsTr("&Parent Links")
                command: "view.parentLinks"
                checkable: true
                checked: window.sceneModel.parentLinks
                onTriggered: window.sceneModel.parentLinks = !window.sceneModel.parentLinks
            }
            CommandAction {
                text: qsTr("Camera and Light &Names")
                command: "view.names"
                checkable: true
                checked: window.settings.showLabels
                onTriggered: window.settings.showLabels = !window.settings.showLabels
            }
            CommandAction {
                text: qsTr("Show &2D Layers")
                command: "view.show2D"
                checkable: true
                checked: window.settings.show2DLayers
                onTriggered: window.settings.show2DLayers = !window.settings.show2DLayers
            }
            StyledMenu {
                title: qsTr("Camera &Overlays")
                CommandAction {
                    text: qsTr("Rule of &Thirds")
                    command: "view.guideThirds"
                    checkable: true
                    checked: window.settings.guideThirds
                    onTriggered: window.settings.guideThirds = !window.settings.guideThirds
                }
                CommandAction {
                    text: qsTr("Title / Action &Safe")
                    command: "view.guideSafe"
                    checkable: true
                    checked: window.settings.guideSafeAreas
                    onTriggered: window.settings.guideSafeAreas = !window.settings.guideSafeAreas
                }
                CommandAction {
                    text: qsTr("&Center Crosshair")
                    command: "view.guideCenter"
                    checkable: true
                    checked: window.settings.guideCenter
                    onTriggered: window.settings.guideCenter = !window.settings.guideCenter
                }
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Use &After Effects Lights")
                command: "view.aeLights"
                checkable: true
                checked: window.settings.useAeLights
                onTriggered: window.settings.useAeLights = !window.settings.useAeLights
            }
            CommandAction {
                text: qsTr("&Textured View")
                command: "view.textured"
                checkable: true
                checked: window.settings.texturedView
                onTriggered: window.settings.texturedView = !window.settings.texturedView
            }
            CommandAction {
                text: qsTr("&Refresh Textures")
                command: "view.refreshTextures"
                enabled: window.sceneModel.assets.canRefresh && !window.sceneModel.assets.refreshing
                onTriggered: window.sceneModel.assets.refreshTextures()
            }
            Action {
                text: qsTr("Clear Texture Cache")
                onTriggered: window.sceneModel.assets.clearCache()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Ma&ximize Viewport")
                command: "view.maximize"
                checkable: true
                checked: window.viewportMaximized
                onTriggered: window.viewportMaximized = !window.viewportMaximized
            }
        }
        StyledMenu {
            title: qsTr("&Transform")
            CommandAction {
                text: qsTr("&Move")
                command: "transform.move"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.tool === "move"
                onTriggered: window.sceneModel.view.tool = "move"
            }
            CommandAction {
                text: qsTr("&Rotate")
                command: "transform.rotate"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.tool === "rotate"
                onTriggered: window.sceneModel.view.tool = "rotate"
            }
            CommandAction {
                text: qsTr("&Scale")
                command: "transform.scale"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.tool === "scale"
                onTriggered: window.sceneModel.view.tool = "scale"
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Local Axes")
                command: "transform.localAxes"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.localSpace
                onTriggered: window.sceneModel.view.localSpace = !window.sceneModel.view.localSpace
            }
        }
        StyledMenu {
            title: qsTr("T&ime")
            CommandAction {
                text: window.sceneModel.playing ? qsTr("&Pause") : qsTr("&Play")
                command: "time.play"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.playing = !window.sceneModel.playing
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Next Frame")
                command: "time.nextFrame"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.stepFrames(1)
            }
            CommandAction {
                text: qsTr("P&revious Frame")
                command: "time.previousFrame"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.stepFrames(-1)
            }
            CommandAction {
                text: qsTr("&Forward 10 Frames")
                command: "time.forward10"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.stepFrames(10)
            }
            CommandAction {
                text: qsTr("&Back 10 Frames")
                command: "time.back10"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.stepFrames(-10)
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Go to &Start")
                command: "time.start"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.setTime(0)
            }
            CommandAction {
                text: qsTr("Go to &End")
                command: "time.end"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.setTime(1e9)
            }
            CommandAction {
                text: qsTr("Go to &After Effects' Time")
                command: "time.readTime"
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.goToReadTime()
            }
        }
        // Keyframes selected in the Timeline or the Graph Editor (KeyframeEditor):
        // After Effects keys as pending edits, rig keys as SpatialAe's own.
        StyledMenu {
            title: qsTr("&Keyframes")
            CommandAction {
                text: qsTr("&Easy Ease")
                command: "keys.easyEase"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.applyEase("easyEase"))
            }
            CommandAction {
                text: qsTr("Easy Ease &In")
                command: "keys.easeIn"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.applyEase("easeIn"))
            }
            CommandAction {
                text: qsTr("Easy Ease &Out")
                command: "keys.easeOut"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.applyEase("easeOut"))
            }
            CommandAction {
                text: qsTr("&Linear")
                command: "keys.linear"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.applyEase("linear"))
            }
            CommandAction {
                text: qsTr("&Hold")
                command: "keys.hold"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.applyEase("hold"))
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Copy Keyframes")
                command: "keys.copy"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.copySelected())
            }
            CommandAction {
                text: qsTr("&Paste Keyframes at the Playhead")
                command: "keys.paste"
                enabled: window.sceneModel.keys.canPasteKeys
                onTriggered: window.keyEdit(window.sceneModel.keys.paste())
            }
            Action {
                text: qsTr("&Delete Keyframes")
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.deleteSelected())
            }
            CommandAction {
                text: qsTr("&Reveal Animated Properties")
                command: "keys.reveal"
                enabled: window.sceneModel.hasScene
                onTriggered: timelinePanel.revealAnimated()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Copy E&ase")
                command: "keys.copyEase"
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.keyEdit(window.sceneModel.keys.copyEase())
            }
            CommandAction {
                text: qsTr("Paste Ea&se")
                command: "keys.pasteEase"
                enabled: window.sceneModel.keys.selectionCount > 0
                         && window.sceneModel.keys.canPasteEase
                onTriggered: window.keyEdit(window.sceneModel.keys.pasteEase())
            }
            Action {
                text: qsTr("Deselect Keyframes")
                enabled: window.sceneModel.keys.selectionCount > 0
                onTriggered: window.sceneModel.keys.clearSelection()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&Graph Editor")
                command: "keys.graphEditor"
                checkable: true
                checked: timelinePanel.graphOpen
                enabled: window.sceneModel.hasScene
                onTriggered: timelinePanel.graphOpen = !timelinePanel.graphOpen
            }
        }
        StyledMenu {
            title: qsTr("&Camera")
            CommandAction {
                text: qsTr("&Next Camera")
                command: "camera.next"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.nextCamera(1)
            }
            CommandAction {
                text: qsTr("&Previous Camera")
                command: "camera.previous"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.nextCamera(-1)
            }
            CommandAction {
                text: qsTr("&Free View")
                command: "camera.freeView"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.camera === "free"
                onTriggered: viewportPanel.freeView()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("New Free &Rig")
                command: "camera.newFree"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.newRig("free")
            }
            CommandAction {
                text: qsTr("New &Orbit Rig")
                command: "camera.newOrbit"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.newRig("orbit")
            }
            CommandAction {
                text: qsTr("New &Advanced Rig")
                command: "camera.newAdvanced"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.newRig("advanced")
            }
            CommandAction {
                text: qsTr("Rig Prese&ts\u2026")
                command: "camera.presets"
                enabled: window.sceneModel.hasScene
                onTriggered: rigPresetsDialog.open()
            }
            CommandAction {
                text: qsTr("Sa&ve Rig Preset\u2026")
                command: "camera.savePreset"
                readonly property string rig: window.sceneModel.view.rigs.selectedRig || window.sceneModel.view.activeRig
                enabled: window.sceneModel.hasScene && rig.length > 0 && window.sceneModel.view.rigPresets.canSave(rig)
                onTriggered: saveRigPresetDialog.openFor(rig)
            }
            CommandAction {
                text: qsTr("Aim Rig at &Selection")
                command: "camera.aimAtSelection"
                enabled: window.sceneModel.hasScene && window.sceneModel.view.activeRig.length > 0
                         && window.sceneModel.selectionCount > 0
                onTriggered: viewportPanel.aimRigAtSelection()
            }
            // Sets an AE camera to the rig's view as pending edits (Commit writes them).
            StyledMenu {
                id: applyRigMenu
                title: qsTr("Apply Rig to AE &Camera")
                readonly property var aeCameras: window.sceneModel.view.cameraChoices.filter(c => c.kind === "ae" && c.layerId > 0)
                enabled: window.sceneModel.hasScene && window.sceneModel.view.activeRig.length > 0
                         && aeCameras.length > 0
                Instantiator {
                    model: applyRigMenu.aeCameras
                    delegate: StyledMenuItem {
                        required property var modelData
                        text: modelData.name
                        onTriggered: viewportPanel.applyRig(window.sceneModel.view.activeRig, modelData.layerId)
                    }
                    onObjectAdded: (index, object) => applyRigMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => applyRigMenu.removeItem(object)
                }
            }
            // A new Path rig from an animation preset, from the current view at the playhead.
            StyledMenu {
                id: newPathMenu
                title: qsTr("New Rig from Animation &Preset")
                enabled: window.sceneModel.hasScene
                Instantiator {
                    model: window.sceneModel.view.rigs.pathPresets
                    delegate: StyledMenuItem {
                        required property var modelData
                        text: modelData.name
                        onTriggered: viewportPanel.newPath(modelData.id)
                    }
                    onObjectAdded: (index, object) => newPathMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => newPathMenu.removeItem(object)
                }
            }
            CommandAction {
                text: qsTr("Show Rig in &Inspector")
                command: "camera.rigPanel"
                enabled: window.sceneModel.view.activeRig.length > 0
                onTriggered: window.sceneModel.view.rigs.selectedRig = window.sceneModel.view.activeRig
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Focus Pane&l")
                command: "camera.focusPanel"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: viewportPanel.focusOpen
                onTriggered: viewportPanel.toggleFocusPanel()
            }
            CommandAction {
                text: qsTr("Click &to Focus")
                command: "camera.clickToFocus"
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.focus.pickMode === "focus"
                onTriggered: viewportPanel.toggleClickToFocus()
            }
            CommandAction {
                text: qsTr("Focus on Selection")
                command: "camera.focusSelection"
                enabled: window.sceneModel.hasScene && window.sceneModel.selectionCount > 0
                onTriggered: viewportPanel.focusOnSelection()
            }
            CommandAction {
                text: qsTr("Focus Plane (viewport)")
                command: "camera.focusPlane"
                checkable: true
                enabled: window.sceneModel.focus.state.available === true
                checked: window.sceneModel.focus.planeShown
                onTriggered: window.sceneModel.focus.planeShown = !window.sceneModel.focus.planeShown
            }
            CommandAction {
                text: qsTr("Focus Peaking (viewport)")
                command: "camera.focusPeaking"
                checkable: true
                enabled: window.sceneModel.focus.state.available === true
                checked: window.sceneModel.focus.peakingShown
                onTriggered: window.sceneModel.focus.peakingShown = !window.sceneModel.focus.peakingShown
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Add &Bookmark")
                command: "camera.addBookmark"
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.addBookmark()
            }
            StyledMenu {
                title: qsTr("&Go to Bookmark")
                CommandAction { text: qsTr("Bookmark &1"); command: "camera.bookmark1"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(1) }
                CommandAction { text: qsTr("Bookmark &2"); command: "camera.bookmark2"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(2) }
                CommandAction { text: qsTr("Bookmark &3"); command: "camera.bookmark3"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(3) }
                CommandAction { text: qsTr("Bookmark &4"); command: "camera.bookmark4"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(4) }
                CommandAction { text: qsTr("Bookmark &5"); command: "camera.bookmark5"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(5) }
                CommandAction { text: qsTr("Bookmark &6"); command: "camera.bookmark6"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(6) }
                CommandAction { text: qsTr("Bookmark &7"); command: "camera.bookmark7"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(7) }
                CommandAction { text: qsTr("Bookmark &8"); command: "camera.bookmark8"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(8) }
                CommandAction { text: qsTr("Bookmark &9"); command: "camera.bookmark9"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(9) }
            }
        }
        StyledMenu {
            title: qsTr("&Sync")
            CommandAction {
                text: qsTr("&Live Sync with After Effects")
                command: "sync.live"
                checkable: true
                checked: window.sceneModel.liveSync
                onTriggered: window.sceneModel.liveSync = checked
            }
            Action {
                text: qsTr("&Read Active Comp Now")
                enabled: window.sceneModel.canRead
                onTriggered: window.sceneModel.readActiveComp()
            }
        }
        StyledMenu {
            title: qsTr("&Help")
            Action {
                text: qsTr("&Keyboard Shortcuts\u2026")
                onTriggered: shortcutsDialog.open()
            }
            CommandAction {
                text: qsTr("Send &Feedback...")
                command: "help.feedback"
                onTriggered: feedbackDialog.open()
            }
            CommandAction {
                text: qsTr("Check for &Updates\u2026")
                command: "help.update"
                onTriggered: updateDialog.checkNow()
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("Open &Log Folder")
                command: "help.logFolder"
                onTriggered: window.appModel.openLogFolder()
            }
            StyledMenu {
                title: qsTr("&Diagnostics")
                Action {
                    text: qsTr("Raise &Test Error")
                    onTriggered: window.appModel.raiseTestError()
                }
            }
            StyledMenuSeparator {}
            CommandAction {
                text: qsTr("&About SpatialAe")
                command: "help.about"
                onTriggered: aboutDialog.open()
            }
        }
    }

    header: MainToolbar {
        appModel: window.appModel
        sceneModel: window.sceneModel
    }

    footer: StatusBar {
        appModel: window.appModel
        sceneModel: window.sceneModel
        onFeedbackRequested: feedbackDialog.open()
    }

    // A thin divider between panels that highlights when it can be dragged.
    component SplitterHandle: Rectangle {
        required property bool vertical
        implicitWidth: vertical ? 0 : 3
        implicitHeight: vertical ? 3 : 0
        color: SplitHandle.pressed ? Theme.accent
             : SplitHandle.hovered ? Theme.accentMuted
             : Theme.windowBackground
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
    }

    SplitView {
        id: mainSplit
        anchors.fill: parent
        orientation: Qt.Horizontal
        handle: SplitterHandle { vertical: false }

        SceneHierarchyPanel {
            id: hierarchyPanel
            visible: !window.viewportMaximized
            sceneModel: window.sceneModel
            settings: window.settings
            onOpenRig: rigId => viewportPanel.openRig(rigId)
            onApplyRig: (rigId, layerId) => viewportPanel.applyRig(rigId, layerId)
            onNewRig: mode => viewportPanel.newRig(mode)
            onNewPath: preset => viewportPanel.newPath(preset)
            onSavePreset: rigId => saveRigPresetDialog.openFor(rigId)
            onBrowsePresets: rigPresetsDialog.open()
            onConvertTo3D: window.convertTo3D()
            onFilesDropped: files => window.openDropped(files)
            SplitView.preferredWidth: Theme.sidePanelWidth
            SplitView.minimumWidth: Theme.sidePanelMinWidth
        }

        SplitView {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 320
            orientation: Qt.Vertical
            handle: SplitterHandle { vertical: true }

            ViewportPanel {
                id: viewportPanel
                sceneModel: window.sceneModel
                settings: window.settings
                onFilesDropped: files => window.openDropped(files)
                SplitView.fillHeight: true
                SplitView.minimumHeight: 200
            }

            TimelinePanel {
                id: timelinePanel
                visible: !window.viewportMaximized
                sceneModel: window.sceneModel
                onFilesDropped: files => window.openDropped(files)
                SplitView.preferredHeight: Theme.timelineHeight
                SplitView.minimumHeight: Theme.timelineMinHeight
            }
        }

        InspectorPanel {
            id: inspectorPanel
            visible: !window.viewportMaximized
            sceneModel: window.sceneModel
            onSavePreset: rigId => saveRigPresetDialog.openFor(rigId)
            settings: window.settings
            SplitView.preferredWidth: Theme.sidePanelWidth
            SplitView.minimumWidth: Theme.sidePanelMinWidth
        }
    }

    // A preset into the comp; looks through its rig, as a new rig does.
    function loadPreset(file, atPlayhead) {
        const r = window.sceneModel.view.rigPresets.load(file, atPlayhead)
        if (!r.ok) {
            errorToast.show(errorToast.severityWarning, qsTr("Rig Preset"), r.message)
            return
        }
        viewportPanel.openRig(r.rigId)
        viewportPanel.flash(r.message)
    }
    function convertTo3D() {
        window.reportSolid(window.sceneModel.solids.convertSelection())
    }
    function reportSolid(why) {
        if (why.length > 0)
            errorToast.show(errorToast.severityWarning, qsTr("Convert to 3D"), why)
        else
            viewportPanel.flash(qsTr("Made 3D: change its depth, bevel and spin in the Inspector"))
    }
    // Files opened from Explorer. They need a comp to go into: without one yet,
    // they wait for it.
    property var waitingFiles: []
    readonly property bool hasScene: window.sceneModel.hasScene
    onHasSceneChanged: if (window.hasScene) Qt.callLater(window.openWaiting)
    function openFiles(files) {
        const known = files.filter(f => window.sceneModel.view.rigPresets.isPresetFile(f))
        if (known.length === 0) {
            errorToast.show(errorToast.severityWarning, qsTr("Open"), qsTr("SpatialAe opens camera rig presets (.spae)."))
            return
        }
        window.waitingFiles = window.waitingFiles.concat(known)
        if (window.hasScene)
            window.openWaiting()
        else
            errorToast.show(errorToast.severityWarning, qsTr("Rig Preset"),
                            qsTr("It is added as soon as a composition is open: open one in After Effects."))
    }
    function openWaiting() {
        const files = window.waitingFiles
        window.waitingFiles = []
        window.openDropped(files)
    }
    // Files dragged onto the viewport, the Timeline or the Scene panel.
    function openDropped(files) {
        for (const file of files)
            if (window.sceneModel.view.rigPresets.isPresetFile(file))
                window.loadPreset(file, true)
        const images = files.filter(f => window.sceneModel.solids.isImageFile(f))
        if (images.length > 0)
            window.reportSolid(window.sceneModel.solids.importImages(images))
    }
    RigPresetsDialog {
        id: rigPresetsDialog
        sceneModel: window.sceneModel
        onChosen: (file, atPlayhead) => window.loadPreset(file, atPlayhead)
    }
    SaveRigPresetDialog {
        id: saveRigPresetDialog
        sceneModel: window.sceneModel
        settings: window.settings
        onSaved: message => viewportPanel.flash(message)
    }

    // File > Import 3D Model: the system's file dialog.
    FileDialog {
        id: modelDialog
        title: qsTr("Import 3D Model")
        nameFilters: [qsTr("3D models (*.glb *.gltf *.obj *.fbx)"), qsTr("All files (*)")]
        onAccepted: {
            const why = window.sceneModel.importModel(selectedFile)
            if (why.length > 0)
                errorToast.show(errorToast.severityWarning, qsTr("Import 3D Model"), why)
            else
                window.settings.texturedView = true // models only show there
        }
    }

    ErrorToast {
        id: errorToast
        z: 100
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingLg
    }

    CrashNotice {
        z: 99
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingLg
        appModel: window.appModel
        onReportRequested: feedbackDialog.open()
    }

    UpdateNotice {
        z: 98
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingLg
        updater: window.updater
        onDetailsRequested: updateDialog.open()
    }
    UpdateDialog {
        id: updateDialog
        updater: window.updater
        // As closing the window: uncommitted edits are asked about first.
        onRestartRequested: {
            window.updater.installOnClose(true)
            window.close()
        }
    }
    Connections {
        target: window.updater
        function onReadyToInstall() { window.close() }
    }

    AboutDialog {
        id: aboutDialog
        appModel: window.appModel
    }

    FeedbackDialog {
        id: feedbackDialog
        feedback: window.feedback
    }

    PreferencesDialog {
        id: preferencesDialog
        settings: window.settings
        onShortcutsRequested: shortcutsDialog.open()
    }

    ShortcutsDialog {
        id: shortcutsDialog
        registry: window.shortcuts
    }

    CloseDialog {
        id: closeDialog
        // Staying open also puts off an update that was to be installed.
        onClosed: {
            if (!window.closeDecided)
                window.updater.installOnClose(false)
        }
        sceneModel: window.sceneModel
        onDecided: {
            window.closeDecided = true
            window.close()
        }
    }

    // Commands of single panels that no menu lists.
    CommandAction { command: "viewport.zoomIn"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.dolly(1) }
    CommandAction { command: "viewport.zoomOut"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.dolly(-1) }
    // 15 degrees, or 40 pixels, a press.
    CommandAction { command: "viewport.orbitLeft"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.orbitBy(50, 0) }
    CommandAction { command: "viewport.orbitRight"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.orbitBy(-50, 0) }
    CommandAction { command: "viewport.orbitUp"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.orbitBy(0, 50) }
    CommandAction { command: "viewport.orbitDown"; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.orbitBy(0, -50) }
    CommandAction { command: "viewport.panLeft"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.pan(40, 0) }
    CommandAction { command: "viewport.panRight"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.pan(-40, 0) }
    CommandAction { command: "viewport.panUp"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.pan(0, 40) }
    CommandAction { command: "viewport.panDown"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.pan(0, -40) }
    // Held while dragging: the viewport asks the registry (isHeld). Taken
    // here so that the key does nothing else.
    CommandAction { command: "viewport.navigate"; enabled: window.sceneModel.hasScene }
    CommandAction { command: "timeline.zoomIn"; enabled: window.sceneModel.hasScene; onTriggered: timelinePanel.zoomStep(1.3333) }
    CommandAction { command: "timeline.zoomOut"; enabled: window.sceneModel.hasScene; onTriggered: timelinePanel.zoomStep(0.75) }
    CommandAction { command: "timeline.fit"; enabled: window.sceneModel.hasScene; onTriggered: timelinePanel.fitTime() }
    CommandAction { command: "graph.fit"; enabled: window.sceneModel.hasScene; onTriggered: timelinePanel.graph.fitToView() }
    CommandAction { command: "graph.toggleSpeed"; enabled: window.sceneModel.hasScene; onTriggered: timelinePanel.graph.toggleSpeed() }
    CommandAction { command: "rig.flyForward"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(1, 0, 0) }
    CommandAction { command: "rig.flyBack"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(-1, 0, 0) }
    CommandAction { command: "rig.flyLeft"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, -1, 0) }
    CommandAction { command: "rig.flyRight"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, 1, 0) }
    CommandAction { command: "rig.flyUp"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, 0, 1) }
    CommandAction { command: "rig.flyDown"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, 0, -1) }
    CommandAction { command: "rig.fastForward"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(10, 0, 0) }
    CommandAction { command: "rig.fastBack"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(-10, 0, 0) }
    CommandAction { command: "rig.fastLeft"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, -10, 0) }
    CommandAction { command: "rig.fastRight"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, 10, 0) }
    CommandAction { command: "rig.fastUp"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, 0, 10) }
    CommandAction { command: "rig.fastDown"; enabled: window.sceneModel.hasScene; onTriggered: window.sceneModel.view.fly(0, 0, -10) }

    CommandKeys {
        registry: window.shortcuts
        typing: window.textInputFocused
    }

    Connections {
        target: window.appModel
        function onErrorRaised(severity, source, message) {
            errorToast.show(severity, source, message)
        }
    }
}
