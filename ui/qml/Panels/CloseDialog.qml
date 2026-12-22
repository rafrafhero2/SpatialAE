import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Asked when the window closes with edits that were not committed. Keeping
// them writes the recovery file; SpatialAe offers them again next time.
StyledDialog {
    id: root

    required property SceneViewModel sceneModel
    // Called after the choice was applied: closes the window.
    signal decided()

    title: qsTr("Uncommitted edits")
    width: 460

    contentItem: Text {
        text: qsTr("%n edit(s) have not been committed to After Effects.", "", root.sceneModel.editCount)
              + "\n\n" + qsTr("Keep them to restore them the next time SpatialAe starts, or discard them. After Effects is not changed either way.")
        color: Theme.textPrimary
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMd
    }

    footer: StyledButtonBox {
        StyledButton {
            primary: true
            text: qsTr("Keep for Next Time")
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            onClicked: {
                root.sceneModel.prepareToClose(true)
                root.decided()
            }
        }
        StyledButton {
            text: qsTr("Discard Edits")
            DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
            onClicked: {
                root.sceneModel.prepareToClose(false)
                root.decided()
            }
        }
        StyledButton {
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            onClicked: root.close()
        }
    }
}
