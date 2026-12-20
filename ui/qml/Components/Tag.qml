import QtQuick

// A small text label with a tinted background ("2D", "edited", counts).
Rectangle {
    id: root

    property string text
    property color tint: Theme.textSecondary
    property bool strong: false

    implicitWidth: label.implicitWidth + Theme.spacingXs * 2 + 2
    implicitHeight: 16
    radius: 3
    color: Qt.rgba(tint.r, tint.g, tint.b, strong ? 0.22 : 0.12)

    Text {
        id: label
        anchors.centerIn: parent
        text: root.text
        color: root.tint
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
        font.weight: Font.DemiBold
    }
}
