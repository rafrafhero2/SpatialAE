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
        highlightedText: "#ffffff"
        light: Theme.surfaceHover
        midlight: Theme.surfaceRaised
        mid: Theme.divider
        dark: Theme.windowBackground
        shadow: "#000000"
        toolTipBase: Theme.surfaceRaised
        toolTipText: Theme.textPrimary
        placeholderText: Theme.textDisabled
    }

    menuBar: MenuBar {
        Menu {
            title: qsTr("&File")
            Action {
                text: qsTr("&Read Active Comp")
                shortcut: "Ctrl+R"
                enabled: window.sceneModel.canRead
                onTriggered: window.sceneModel.readActiveComp()
            }
            MenuSeparator {}
            Action {
                text: qsTr("E&xit")
                shortcut: StandardKey.Quit
                onTriggered: window.close()
            }
        }
        Menu {
            title: qsTr("&Edit")
            Action {
                text: qsTr("&Undo Edit")
                shortcut: StandardKey.Undo
                enabled: window.sceneModel.canUndoEdit
                onTriggered: window.sceneModel.undoEdit()
            }
            MenuSeparator {}
            Action {
                text: qsTr("&Commit to After Effects")
                shortcut: "Ctrl+Return"
                enabled: window.sceneModel.canCommit
                onTriggered: window.sceneModel.commitEdits()
            }
            Action {
                text: qsTr("&Discard Edits")
                enabled: window.sceneModel.editCount > 0 && !window.sceneModel.committing
                onTriggered: window.sceneModel.discardEdits()
            }
        }
        Menu {
            title: qsTr("&View")
            enabled: window.sceneModel.hasScene
            Action {
                text: qsTr("&Comp View")
                onTriggered: window.sceneModel.view.resetToComp()
            }
            Action {
                text: qsTr("&Frame Selection")
                onTriggered: window.sceneModel.view.frameSelection()
            }
            Action {
                text: qsTr("&Look Through Camera")
                onTriggered: window.sceneModel.view.lookThroughCamera()
            }
            MenuSeparator {}
            Action { text: qsTr("Front"); onTriggered: window.sceneModel.view.showPreset("front") }
            Action { text: qsTr("Back"); onTriggered: window.sceneModel.view.showPreset("back") }
            Action { text: qsTr("Left"); onTriggered: window.sceneModel.view.showPreset("left") }
            Action { text: qsTr("Right"); onTriggered: window.sceneModel.view.showPreset("right") }
            Action { text: qsTr("Top"); onTriggered: window.sceneModel.view.showPreset("top") }
            Action { text: qsTr("Bottom"); onTriggered: window.sceneModel.view.showPreset("bottom") }
        }
        Menu {
            title: qsTr("&Sync")
            Action {
                text: qsTr("&Live Sync with After Effects")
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
            Action {
                text: qsTr("Open &Log Folder")
                onTriggered: window.appModel.openLogFolder()
            }
            Menu {
                title: qsTr("&Diagnostics")
                Action {
                    text: qsTr("Raise &Test Error")
                    onTriggered: window.appModel.raiseTestError()
                }
            }
            MenuSeparator {}
            Action {
                text: qsTr("&About RAF 3D")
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
            sceneModel: window.sceneModel
            SplitView.preferredWidth: Theme.sidePanelWidth
            SplitView.minimumWidth: Theme.sidePanelMinWidth
        }

        SplitView {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 320
            orientation: Qt.Vertical
            handle: SplitterHandle { vertical: true }

            ViewportPanel {
                sceneModel: window.sceneModel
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
