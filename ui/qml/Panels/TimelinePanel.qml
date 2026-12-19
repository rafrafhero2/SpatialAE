import QtQuick

PanelFrame {
    title: qsTr("Timeline")

    EmptyState {
        anchors.fill: parent
        title: qsTr("No animation")
        message: qsTr("Keyframes and playback controls will appear here.")
    }
}
