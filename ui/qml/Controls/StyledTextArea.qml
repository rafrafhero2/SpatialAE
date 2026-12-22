import QtQuick
import QtQuick.Controls

// Text of several lines; its frame is the StyledScrollView around it.
TextArea {
    selectByMouse: true
    textFormat: TextEdit.PlainText
    wrapMode: TextEdit.Wrap
    color: Theme.textPrimary
    placeholderTextColor: Theme.textDisabled
    selectionColor: Theme.accentPressed
    selectedTextColor: Theme.textOnAccent
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd
    background: null
}
