import QtQuick
import QtQuick.Controls

TextField {
    id: root

    implicitHeight: Theme.controlHeight
    topPadding: 0
    bottomPadding: 0
    leftPadding: Theme.spacingSm
    rightPadding: Theme.spacingSm
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    color: enabled ? Theme.textPrimary : Theme.textDisabled
    placeholderTextColor: Theme.textDisabled
    selectionColor: Theme.accentPressed
    selectedTextColor: Theme.textOnAccent
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    background: FieldBackground {
        active: root.activeFocus
        hovered: root.hovered
    }
}
