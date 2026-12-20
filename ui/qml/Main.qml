import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Editor shell. Owns layout only; application state comes from appModel,
// the scene from sceneModel.
ApplicationWindow {
    id: window

    // Provided by C++ (raf3d::app::Application) through initial properties.
    required property AppViewModel appModel
    required property SceneViewModel sceneModel
    required property AppSettings settings
    required property ShortcutRegistry shortcuts

    // A refused menu edit (Layer menu) is shown as a warning toast.
    function report(error) {
        if (error.length > 0)
            errorToast.show("warning", qsTr("Edit"), qsTr("Not changed: %1").arg(error))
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

    // Every shortcut comes from the ShortcutRegistry (Edit > Preferences >
    // Shortcuts), so a change applies at once.
    menuBar: MenuBar {
        Menu {
            title: qsTr("&File")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Read Active Comp")
                shortcut: window.shortcuts.keys["file.read"] || ""
                enabled: window.sceneModel.canRead
                onTriggered: window.sceneModel.readActiveComp()
            }
            MenuSeparator {}
            Action {
                text: qsTr("E&xit")
                shortcut: window.shortcuts.keys["file.exit"] || ""
                onTriggered: window.close()
            }
        }
        Menu {
            title: qsTr("&Edit")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Undo Edit")
                shortcut: window.shortcuts.keys["edit.undo"] || ""
                enabled: window.sceneModel.canUndoEdit
                onTriggered: window.sceneModel.undoEdit()
            }
            MenuSeparator {}
            Action {
                text: qsTr("Select &All")
                shortcut: window.shortcuts.keys["edit.selectAll"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.selectAll()
            }
            Action {
                text: qsTr("Deselect All")
                shortcut: window.shortcuts.keys["edit.deselectAll"] || ""
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.sceneModel.select(0)
            }
            MenuSeparator {}
            Action {
                text: qsTr("&Commit to After Effects")
                shortcut: window.shortcuts.keys["edit.commit"] || ""
                enabled: window.sceneModel.canCommit
                onTriggered: window.sceneModel.commitEdits()
            }
            Action {
                text: qsTr("&Discard Edits")
                shortcut: window.shortcuts.keys["edit.discard"] || ""
                enabled: window.sceneModel.editCount > 0 && !window.sceneModel.committing
                onTriggered: window.sceneModel.discardEdits()
            }
            MenuSeparator {}
            Action {
                text: qsTr("&Preferences\u2026")
                shortcut: window.shortcuts.keys["edit.preferences"] || ""
                onTriggered: preferencesDialog.open()
            }
        }
        Menu {
            title: qsTr("&Layer")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Rename")
                shortcut: window.shortcuts.keys["layer.rename"] || ""
                enabled: window.sceneModel.selectionCount === 1
                onTriggered: hierarchyPanel.renameSelection()
            }
            MenuSeparator {}
            Action {
                text: qsTr("&Video (Show)")
                shortcut: window.shortcuts.keys["layer.video"] || ""
                checkable: true
                checked: window.sceneModel.selectionVisible
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.report(window.sceneModel.setLayerSwitch(window.sceneModel.selectedIds, "video",
                                                                            !window.sceneModel.selectionVisible))
            }
            Action {
                text: qsTr("&Lock")
                shortcut: window.shortcuts.keys["layer.lock"] || ""
                checkable: true
                checked: window.sceneModel.selectionLocked
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.report(window.sceneModel.setLayerSwitch(window.sceneModel.selectedIds, "locked",
                                                                            !window.sceneModel.selectionLocked))
            }
            Action {
                text: qsTr("&Unparent")
                shortcut: window.shortcuts.keys["layer.unparent"] || ""
                enabled: window.sceneModel.selectionCount > 0
                onTriggered: window.report(window.sceneModel.setParents(window.sceneModel.selectedIds, 0,
                                                                        window.settings.parentKeepsPosition))
            }
            Menu {
                title: qsTr("&Arrange")
                delegate: ShortcutMenuItem {}
                enabled: window.sceneModel.selectionCount > 0
                Action {
                    text: qsTr("Bring Layer to &Front")
                    shortcut: window.shortcuts.keys["layer.bringToFront"] || ""
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("front"))
                }
                Action {
                    text: qsTr("Bring Layer For&ward")
                    shortcut: window.shortcuts.keys["layer.bringForward"] || ""
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("forward"))
                }
                Action {
                    text: qsTr("Send Layer Back&ward")
                    shortcut: window.shortcuts.keys["layer.sendBackward"] || ""
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("backward"))
                }
                Action {
                    text: qsTr("Send Layer to &Back")
                    shortcut: window.shortcuts.keys["layer.sendToBack"] || ""
                    enabled: window.sceneModel.selectionCount > 0
                    onTriggered: window.report(window.sceneModel.arrangeSelection("back"))
                }
            }
        }
        Menu {
            title: qsTr("&View")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Comp View")
                shortcut: window.shortcuts.keys["view.compView"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.compView()
            }
            Action {
                text: qsTr("&Frame Selection")
                shortcut: window.shortcuts.keys["view.frameSelection"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.view.frameSelection()
            }
            Action {
                text: qsTr("Frame &All")
                shortcut: window.shortcuts.keys["view.frameAll"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: window.sceneModel.view.frameAll()
            }
            Action {
                text: qsTr("&Look Through Camera")
                shortcut: window.shortcuts.keys["view.lookThrough"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.lookThrough()
            }
            MenuSeparator {}
            Action {
                text: qsTr("&Orthographic")
                shortcut: window.shortcuts.keys["view.orthographic"] || ""
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.orthographic
                onTriggered: viewportPanel.toggleProjection()
            }
            Action { text: qsTr("Front"); shortcut: window.shortcuts.keys["view.front"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("front", qsTr("Front")) }
            Action { text: qsTr("Back"); shortcut: window.shortcuts.keys["view.back"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("back", qsTr("Back")) }
            Action { text: qsTr("Left"); shortcut: window.shortcuts.keys["view.left"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("left", qsTr("Left")) }
            Action { text: qsTr("Right"); shortcut: window.shortcuts.keys["view.right"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("right", qsTr("Right")) }
            Action { text: qsTr("Top"); shortcut: window.shortcuts.keys["view.top"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("top", qsTr("Top")) }
            Action { text: qsTr("Bottom"); shortcut: window.shortcuts.keys["view.bottom"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.showPreset("bottom", qsTr("Bottom")) }
            MenuSeparator {}
            Action {
                text: qsTr("&Grid and Axes")
                shortcut: window.shortcuts.keys["view.grid"] || ""
                checkable: true
                checked: window.settings.showGrid
                onTriggered: window.settings.showGrid = !window.settings.showGrid
            }
            Action {
                text: qsTr("&Parent Links")
                shortcut: window.shortcuts.keys["view.parentLinks"] || ""
                checkable: true
                checked: window.sceneModel.parentLinks
                onTriggered: window.sceneModel.parentLinks = !window.sceneModel.parentLinks
            }
            Action {
                text: qsTr("Camera and Light &Names")
                shortcut: window.shortcuts.keys["view.names"] || ""
                checkable: true
                checked: window.settings.showLabels
                onTriggered: window.settings.showLabels = !window.settings.showLabels
            }
        }
        Menu {
            title: qsTr("&Transform")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Move")
                shortcut: window.shortcuts.keys["transform.move"] || ""
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.tool === "move"
                onTriggered: window.sceneModel.view.tool = "move"
            }
            Action {
                text: qsTr("&Rotate")
                shortcut: window.shortcuts.keys["transform.rotate"] || ""
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.tool === "rotate"
                onTriggered: window.sceneModel.view.tool = "rotate"
            }
            Action {
                text: qsTr("&Scale")
                shortcut: window.shortcuts.keys["transform.scale"] || ""
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.tool === "scale"
                onTriggered: window.sceneModel.view.tool = "scale"
            }
            MenuSeparator {}
            Action {
                text: qsTr("&Local Axes")
                shortcut: window.shortcuts.keys["transform.localAxes"] || ""
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.localSpace
                onTriggered: window.sceneModel.view.localSpace = !window.sceneModel.view.localSpace
            }
        }
        Menu {
            title: qsTr("&Camera")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Next Camera")
                shortcut: window.shortcuts.keys["camera.next"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.nextCamera(1)
            }
            Action {
                text: qsTr("&Previous Camera")
                shortcut: window.shortcuts.keys["camera.previous"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.nextCamera(-1)
            }
            Action {
                text: qsTr("&Free View")
                shortcut: window.shortcuts.keys["camera.freeView"] || ""
                enabled: window.sceneModel.hasScene
                checkable: true
                checked: window.sceneModel.view.camera === "free"
                onTriggered: viewportPanel.freeView()
            }
            MenuSeparator {}
            Action {
                text: qsTr("New Free &Rig")
                shortcut: window.shortcuts.keys["camera.newFree"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.newRig("free")
            }
            Action {
                text: qsTr("New &Orbit Rig")
                shortcut: window.shortcuts.keys["camera.newOrbit"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.newRig("orbit")
            }
            Action {
                text: qsTr("New &Advanced Rig")
                shortcut: window.shortcuts.keys["camera.newAdvanced"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.newRig("advanced")
            }
            Action {
                text: qsTr("Aim Rig at &Selection")
                shortcut: window.shortcuts.keys["camera.aimAtSelection"] || ""
                enabled: window.sceneModel.hasScene && window.sceneModel.view.activeRig.length > 0
                         && window.sceneModel.selectionCount > 0
                onTriggered: viewportPanel.aimRigAtSelection()
            }
            // Sets an AE camera to the rig's view as pending edits (Commit writes them).
            Menu {
                id: applyRigMenu
                title: qsTr("Apply Rig to AE &Camera")
                readonly property var aeCameras: window.sceneModel.view.cameraChoices.filter(c => c.kind === "ae" && c.layerId > 0)
                enabled: window.sceneModel.hasScene && window.sceneModel.view.activeRig.length > 0
                         && aeCameras.length > 0
                Instantiator {
                    model: applyRigMenu.aeCameras
                    delegate: MenuItem {
                        required property var modelData
                        text: modelData.name
                        onTriggered: viewportPanel.applyRig(window.sceneModel.view.activeRig, modelData.layerId)
                    }
                    onObjectAdded: (index, object) => applyRigMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => applyRigMenu.removeItem(object)
                }
            }
            Action {
                text: qsTr("Rig &Panel")
                shortcut: window.shortcuts.keys["camera.rigPanel"] || ""
                checkable: true
                checked: viewportPanel.rigPanelOpen
                onTriggered: viewportPanel.rigPanelOpen = !viewportPanel.rigPanelOpen
            }
            MenuSeparator {}
            Action {
                text: qsTr("Add &Bookmark")
                shortcut: window.shortcuts.keys["camera.addBookmark"] || ""
                enabled: window.sceneModel.hasScene
                onTriggered: viewportPanel.addBookmark()
            }
            Menu {
                title: qsTr("&Go to Bookmark")
                delegate: ShortcutMenuItem {}
                Action { text: qsTr("Bookmark &1"); shortcut: window.shortcuts.keys["camera.bookmark1"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(1) }
                Action { text: qsTr("Bookmark &2"); shortcut: window.shortcuts.keys["camera.bookmark2"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(2) }
                Action { text: qsTr("Bookmark &3"); shortcut: window.shortcuts.keys["camera.bookmark3"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(3) }
                Action { text: qsTr("Bookmark &4"); shortcut: window.shortcuts.keys["camera.bookmark4"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(4) }
                Action { text: qsTr("Bookmark &5"); shortcut: window.shortcuts.keys["camera.bookmark5"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(5) }
                Action { text: qsTr("Bookmark &6"); shortcut: window.shortcuts.keys["camera.bookmark6"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(6) }
                Action { text: qsTr("Bookmark &7"); shortcut: window.shortcuts.keys["camera.bookmark7"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(7) }
                Action { text: qsTr("Bookmark &8"); shortcut: window.shortcuts.keys["camera.bookmark8"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(8) }
                Action { text: qsTr("Bookmark &9"); shortcut: window.shortcuts.keys["camera.bookmark9"] || ""; enabled: window.sceneModel.hasScene; onTriggered: viewportPanel.goToBookmark(9) }
            }
        }
        Menu {
            title: qsTr("&Sync")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("&Live Sync with After Effects")
                shortcut: window.shortcuts.keys["sync.live"] || ""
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
        Menu {
            title: qsTr("&Help")
            delegate: ShortcutMenuItem {}
            Action {
                text: qsTr("Open &Log Folder")
                shortcut: window.shortcuts.keys["help.logFolder"] || ""
                onTriggered: window.appModel.openLogFolder()
            }
            Menu {
                title: qsTr("&Diagnostics")
                delegate: ShortcutMenuItem {}
                Action {
                    text: qsTr("Raise &Test Error")
                    onTriggered: window.appModel.raiseTestError()
                }
            }
            MenuSeparator {}
            Action {
                text: qsTr("&About RAF 3D")
                shortcut: window.shortcuts.keys["help.about"] || ""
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
            sceneModel: window.sceneModel
            settings: window.settings
            onOpenRig: rigId => viewportPanel.openRig(rigId)
            onApplyRig: (rigId, layerId) => viewportPanel.applyRig(rigId, layerId)
            onNewRig: mode => viewportPanel.newRig(mode)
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
                SplitView.fillHeight: true
                SplitView.minimumHeight: 200
            }

            TimelinePanel {
                sceneModel: window.sceneModel
                SplitView.preferredHeight: Theme.timelineHeight
                SplitView.minimumHeight: Theme.timelineMinHeight
            }
        }

        InspectorPanel {
            sceneModel: window.sceneModel
            settings: window.settings
            SplitView.preferredWidth: Theme.sidePanelWidth
            SplitView.minimumWidth: Theme.sidePanelMinWidth
        }
    }

    ErrorToast {
        id: errorToast
        z: 100
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacingLg
    }

    AboutDialog {
        id: aboutDialog
        appModel: window.appModel
    }

    PreferencesDialog {
        id: preferencesDialog
        settings: window.settings
        shortcuts: window.shortcuts
    }

    CloseDialog {
        id: closeDialog
        sceneModel: window.sceneModel
        onDecided: {
            window.closeDecided = true
            window.close()
        }
    }

    Connections {
        target: window.appModel
        function onErrorRaised(severity, source, message) {
            errorToast.show(severity, source, message)
        }
    }
}
