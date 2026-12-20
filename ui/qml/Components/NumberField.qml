import QtQuick
import QtQuick.Controls

// A number the user types (AE units). Emits committed(value) on Enter or
// when focus leaves with a changed number; Escape restores the value.
TextField {
    id: root

    property real value
    property int decimals: 2
    property bool edited: false
    signal committed(real value)

    function format(v) {
        if (!isFinite(v))
            return "?"
        let s = v.toFixed(root.decimals)
        if (s.indexOf(".") >= 0)
            s = s.replace(/0+$/, "").replace(/\.$/, "")
        return s === "-0" ? "0" : s
    }

    function restore() {
        root.text = Qt.binding(() => root.format(root.value))
    }

    text: format(value)
    implicitWidth: 52
    implicitHeight: 22
    leftPadding: 4
    rightPadding: 4
    topPadding: 1
    bottomPadding: 1
    selectByMouse: true
    horizontalAlignment: TextInput.AlignRight
    color: enabled ? (edited ? Theme.accent : Theme.textPrimary) : Theme.textSecondary
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeSm
    validator: DoubleValidator {
        locale: "C"
        notation: DoubleValidator.StandardNotation
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.activeFocus ? Theme.windowBackground
             : root.hovered && root.enabled ? Theme.surfaceHover
             : root.enabled ? Theme.surfaceRaised : "transparent"
        border.width: root.activeFocus ? 1 : 0
        border.color: Theme.accent
    }

    onEditingFinished: {
        const v = parseFloat(root.text)
        const changed = !isNaN(v) && root.format(v) !== root.format(root.value)
        root.restore()
        if (changed)
            root.committed(v)
    }
    Keys.onEscapePressed: {
        root.restore()
        root.focus = false
    }
}
