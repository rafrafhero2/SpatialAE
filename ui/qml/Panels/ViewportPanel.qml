import QtQuick

// Placeholder for the Qt Quick 3D viewport (Milestone 1, next step).
PanelFrame {
    title: qsTr("Viewport")
    color: Theme.viewportBackground

    EmptyState {
        anchors.fill: parent
        title: qsTr("Viewport")
        message: qsTr("The Qt Quick 3D viewport is not implemented yet.")
    }
}
