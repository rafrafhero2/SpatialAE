import QtQuick

// A small round status light: "good", "busy", "warning", "error" or "off".
// "busy" pulses gently.
Rectangle {
    id: root

    property string level: "off"
    property real diameter: 8

    implicitWidth: diameter
    implicitHeight: diameter
    radius: diameter / 2
    color: root.level === "good" ? Theme.success
         : root.level === "busy" || root.level === "warning" ? Theme.warning
         : root.level === "error" ? Theme.error
         : Theme.textDisabled

    Behavior on color {
        ColorAnimation { duration: Theme.durationNormal }
    }

    SequentialAnimation on opacity {
        running: root.level === "busy"
        loops: Animation.Infinite
        alwaysRunToEnd: true
        NumberAnimation { to: 0.35; duration: 600; easing.type: Easing.InOutSine }
        NumberAnimation { to: 1.0; duration: 600; easing.type: Easing.InOutSine }
    }
}
