import QtQuick
import QtQuick.Controls

// A modal dialog: title, content, and buttons at the bottom right. Buttons
// come from `standardButtons`, or from a StyledButtonBox as its footer.
Dialog {
    id: root

    modal: true
    anchors.centerIn: Overlay.overlay
    padding: Theme.spacingLg
    topPadding: 0
    closePolicy: Popup.CloseOnEscape

    background: Rectangle {
        color: Theme.panelBackground
        radius: Theme.radiusLg
        border.width: 1
        border.color: Theme.surfaceHover
    }

    header: Text {
        text: root.title
        padding: Theme.spacingLg
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXl
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }

    footer: StyledButtonBox { visible: count > 0 }

    Overlay.modal: Rectangle { color: "#99000000" }

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durationFast }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.durationFast }
    }
}
