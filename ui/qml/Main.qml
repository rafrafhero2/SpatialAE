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

    component SplitterHandle: Rectangle {
        required property bool vertical
        implicitWidth: vertical ? 0 : 5
        implicitHeight: vertical ? 5 : 0
        color: SplitHandle.pressed ? Theme.accentMuted
             : SplitHandle.hovered ? Theme.surfaceHover
             : Theme.windowBackground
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
