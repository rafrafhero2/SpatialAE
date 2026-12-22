import QtQuick

// The well behind text fields, text areas and drop-downs.
Rectangle {
    property bool active: false
    property bool hovered: false

    implicitWidth: 120
    implicitHeight: Theme.controlHeight
    radius: Theme.radiusSm
    color: Theme.surfaceSunken
    border.width: 1
    border.color: active ? Theme.accent : hovered && enabled ? Theme.surfacePressed : Theme.border
}
