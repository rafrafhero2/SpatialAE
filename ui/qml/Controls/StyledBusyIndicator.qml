import QtQuick
import QtQuick.Controls

// A turning arc.
BusyIndicator {
    id: root

    implicitWidth: 18
    implicitHeight: 18
    padding: 0
    contentItem: Icon {
        size: root.width
        name: "refresh"
        color: Theme.accentHover
        visible: root.running
        RotationAnimation on rotation {
            running: root.running && root.visible
            from: 0
            to: 360
            duration: 900
            loops: Animation.Infinite
        }
    }
}
