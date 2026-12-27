import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

// The preset browser: the camera rig presets of the library folder, and
// opening one from anywhere. RigPresets (C++) reads and places them.
StyledDialog {
    id: root

    required property SceneViewModel sceneModel
    readonly property RigPresets presets: sceneModel.view.rigPresets
    property string selected // a file url, as text
    // A preset was chosen; the window loads it (as it does dropped files).
    signal chosen(url file, bool atPlayhead)

    function choose(file) {
        root.close()
        root.chosen(file, playhead.checked)
    }

    title: qsTr("Camera Rig Presets")
    width: 520
    onAboutToShow: {
        root.selected = ""
        root.presets.refresh()
    }

    contentItem: Column {
        spacing: Theme.spacingSm
        Rectangle {
            width: parent.width
            height: 280
            radius: Theme.radiusSm
            color: Theme.surfaceSunken
            ListView {
                id: list
                objectName: "presetList"
                anchors.fill: parent
                anchors.margins: 2
                clip: true
                model: root.presets.presets
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: StyledScrollBar {}
                delegate: Rectangle {
                    id: row
                    required property var modelData
                    readonly property bool usable: modelData.problem.length === 0
                    readonly property bool current: root.selected === modelData.file.toString()
                    width: list.width
                    height: 42
                    radius: Theme.radiusSm
                    color: current ? Theme.accentMuted : rowMouse.containsMouse ? Theme.surfaceRaised : "transparent"
                    Icon {
                        x: Theme.spacingSm
                        anchors.verticalCenter: parent.verticalCenter
                        name: !row.usable ? "warning" : row.modelData.mode === "path" ? "path" : "rig"
                        color: !row.usable ? Theme.warning
                             : row.modelData.mode === "path" ? Theme.cameraPath : Theme.cameraRig
                    }
                    Column {
                        x: 34
                        width: parent.width - 34 - Theme.spacingMd
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            width: parent.width
                            text: row.modelData.name
                            elide: Text.ElideRight
                            color: row.usable ? Theme.textPrimary : Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMd
                        }
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            color: Theme.textSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                            text: {
                                const m = row.modelData
                                if (!row.usable)
                                    return m.problem
                                const parts = [m.mode === "path" ? qsTr("Motion path") : m.mode === "orbit" ? qsTr("Orbit")
                                               : m.mode === "advanced" ? qsTr("Advanced") : qsTr("Free"),
                                               m.duration > 0 ? qsTr("%1 s").arg(m.duration.toFixed(2)) : qsTr("still"), m.aspect]
                                if (m.motionLayers > 0)
                                    parts.push(qsTr("%1 motion layers").arg(m.motionLayers))
                                if (m.shake)
                                    parts.push(qsTr("shake"))
                                if (m.author.length > 0)
                                    parts.push(qsTr("by %1").arg(m.author))
                                return parts.join("  \u00b7  ")
                            }
                        }
                    }
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: row.usable
                        onClicked: root.selected = row.modelData.file.toString()
                        onDoubleClicked: if (root.sceneModel.hasScene) root.choose(row.modelData.file)
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                width: parent.width - Theme.spacingLg * 2
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No presets saved yet. Right-click a camera rig in the Scene panel and choose Save Rig Preset, or drop a .spae file on the viewport.")
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
        }
        Row {
            spacing: Theme.spacingLg
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Start at")
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
            StyledSwitch {
                id: playhead
                objectName: "presetAtPlayhead"
                checked: true
                text: checked ? qsTr("the playhead") : qsTr("the comp's start")
            }
        }
        Text {
            visible: !root.sceneModel.hasScene
            text: qsTr("Open a composition to add a rig to it.")
            color: Theme.warning
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }

    footer: StyledButtonBox {
        StyledButton {
            text: qsTr("Show Folder")
            visible: root.presets.folder.toString().length > 0 && list.count > 0
            onClicked: Qt.openUrlExternally(root.presets.folder)
        }
        StyledButton {
            text: qsTr("Browse\u2026")
            enabled: root.sceneModel.hasScene
            onClicked: fileDialog.open()
        }
        StyledButton {
            text: qsTr("Cancel")
            onClicked: root.close()
        }
        StyledButton {
            objectName: "presetAdd"
            text: qsTr("Add Rig")
            primary: true
            enabled: root.selected.length > 0 && root.sceneModel.hasScene
            onClicked: root.choose(root.selected)
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Open Rig Preset")
        nameFilters: [qsTr("SpatialAe rig preset (*.spae)"), qsTr("All files (*)")]
        onAccepted: root.choose(selectedFile)
    }
}
