import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

// Saves a camera rig as a .spae preset: into the library the preset browser
// shows, or anywhere (to share it). RigPresets (C++) writes the file.
StyledDialog {
    id: root

    required property SceneViewModel sceneModel
    required property AppSettings settings
    readonly property RigPresets presets: sceneModel.view.rigPresets
    property string rigId
    property string problem
    signal saved(string message)

    function openFor(rigId) {
        if (!root.presets.canSave(rigId))
            return
        root.rigId = rigId
        root.problem = ""
        nameField.text = root.sceneModel.view.rigs.rig(rigId).name || ""
        authorField.text = root.settings.presetAuthor
        root.open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function save(file) {
        const r = root.presets.save(root.rigId, file, nameField.text, authorField.text)
        if (!r.ok) {
            root.problem = r.message
            return
        }
        root.settings.presetAuthor = authorField.text.trim()
        root.close()
        root.saved(r.message)
    }

    title: qsTr("Save Rig Preset")
    width: 440

    component Label: Text {
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }

    contentItem: Column {
        spacing: Theme.spacingSm
        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("Everything the rig has goes with it: keyframes and their eases, motion layers, the path and the shake. "
                       + "A target layer becomes a fixed point.")
        }
        Label { text: qsTr("Name") }
        StyledTextField {
            id: nameField
            objectName: "presetName"
            width: parent.width
            maximumLength: 120
            onAccepted: if (libraryButton.enabled) libraryButton.clicked()
        }
        Label { text: qsTr("Author (optional)") }
        StyledTextField {
            id: authorField
            objectName: "presetAuthor"
            width: parent.width
            maximumLength: 120
        }
        Label {
            width: parent.width
            visible: root.problem.length > 0
            wrapMode: Text.Wrap
            color: Theme.warning
            text: root.problem
        }
    }

    footer: StyledButtonBox {
        StyledButton {
            text: qsTr("Cancel")
            onClicked: root.close()
        }
        StyledButton {
            text: qsTr("Save As\u2026")
            enabled: nameField.text.trim().length > 0
            onClicked: {
                fileDialog.selectedFile = root.presets.libraryFile(nameField.text)
                fileDialog.open()
            }
        }
        StyledButton {
            id: libraryButton
            objectName: "saveToLibrary"
            text: qsTr("Save to Library")
            primary: true
            enabled: nameField.text.trim().length > 0 && root.presets.folder.toString().length > 0
            onClicked: root.save(root.presets.libraryFile(nameField.text))
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Save Rig Preset")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "spae"
        nameFilters: [qsTr("SpatialAe rig preset (*.spae)")]
        onAccepted: root.save(selectedFile)
    }
}
