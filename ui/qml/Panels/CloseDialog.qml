import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Asked when the window closes with edits that were not committed. Keeping
// them writes the recovery file; RAF 3D offers them again next time.
Dialog {
    id: root

    required property SceneViewModel sceneModel
    // Called after the choice was applied: closes the window.
    signal decided()

    title: qsTr("Uncommitted edits")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: 460
    closePolicy: Popup.CloseOnEscape

    background: Rectangle {
        color: Theme.surfaceRaised
        radius: Theme.radiusMd
        border.width: 1
        border.color: Theme.divider
    }

    header: Text {
        text: root.title
        padding: Theme.spacingLg
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXl
        font.weight: Font.DemiBold
    }

    contentItem: Text {
        text: qsTr("%n edit(s) have not been committed to After Effects.", "", root.sceneModel.editCount)
              + "\n\n" + qsTr("Keep them to restore them the next time RAF 3D starts, or discard them. After Effects is not changed either way.")
        color: Theme.textPrimary
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMd
    }

    footer: DialogButtonBox {
        background: null
        Button {
            text: qsTr("Keep for Next Time")
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            onClicked: {
                root.sceneModel.prepareToClose(true)
                root.decided()
            }
        }
        Button {
            text: qsTr("Discard Edits")
            DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
            onClicked: {
                root.sceneModel.prepareToClose(false)
                root.decided()
            }
        }
        Button {
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            onClicked: root.close()
        }
    }
}
