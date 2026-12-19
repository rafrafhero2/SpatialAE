import QtQuick

PanelFrame {
    title: qsTr("Scene")

    EmptyState {
        anchors.fill: parent
        title: qsTr("No scene")
        message: qsTr("The scene hierarchy will list layers, cameras and lights.")
    }
}
