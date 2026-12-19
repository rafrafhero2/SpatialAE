import QtQuick

PanelFrame {
    title: qsTr("Inspector")

    EmptyState {
        anchors.fill: parent
        title: qsTr("Nothing selected")
        message: qsTr("Properties of the selected object will appear here.")
    }
}
