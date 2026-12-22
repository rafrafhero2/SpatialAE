import QtQuick
import QtQuick.Controls

// A number the user types or drags (AE units), as in After Effects.
//
// Typing: a click without dragging focuses the field. Enter, or focus
// leaving with a changed number, emits committed(value); Escape restores.
//
// Scrubbing (when `scrubbable`): drag left/right (or up/down when
// `vertical`; up increases) to change the value by `step` per pixel; Shift
// is 10x, Ctrl 0.1x, and a modifier pressed mid-drag only changes the rate
// from there on. Emits scrubStarted() once the pointer has moved a few
// pixels, scrubbed(delta) as it moves (delta from the start value), and
// scrubFinished(delta) on release, or scrubCanceled() on Escape or a lost
// grab. The owner applies them; the field shows start + delta meanwhile.
TextField {
    id: root

    property real value
    property int decimals: 2
    property bool edited: false
    property bool scrubbable: true
    property bool vertical: false
    property real step: 1
    // Shown while dragging is kept within these (the owner applies the same range).
    property real minimum: -Infinity
    property real maximum: Infinity
    readonly property bool scrubbing: scrubArea.dragging
    signal committed(real value)
    signal scrubStarted()
    signal scrubbed(real delta)
    signal scrubFinished(real delta)
    signal scrubCanceled()

    function format(v) {
        if (!isFinite(v))
            return "\u2014" // mixed (several layers) or unknown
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
    // As in After Effects: editable numbers in blue; a pending edit stands out in white on blue.
    readonly property color valueColor: !enabled ? Theme.textSecondary : edited ? Theme.textOnAccent : Theme.valueText
    // Shown by `shownValue` below unless typing: a TextInput lays out text
    // without letters (like "-350") in the keyboard's direction, so with a
    // right-to-left keyboard layout (Hebrew, Arabic) it read "350-".
    color: activeFocus ? valueColor : "transparent"
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeSm
    validator: DoubleValidator {
        locale: "C"
        notation: DoubleValidator.StandardNotation
    }

    background: Rectangle {
        radius: Theme.radiusSm
        color: root.activeFocus ? Theme.surfaceSunken
             : root.edited && root.enabled ? Theme.accentMuted
             : (root.hovered || scrubArea.containsMouse || root.scrubbing) && root.enabled ? Theme.surfaceRaised
             : "transparent"
        border.width: root.activeFocus || root.scrubbing ? 1 : 0
        border.color: Theme.accent
    }

    onEditingFinished: {
        const v = parseFloat(root.text)
        const changed = !isNaN(v) && root.format(v) !== root.format(root.value)
        root.restore()
        if (changed)
            root.committed(v)
    }
    // Enter commits and leaves the field, so Ctrl+Z then undoes the edit.
    onAccepted: root.focus = false
    Keys.onEscapePressed: {
        root.restore()
        root.focus = false
    }

    Text {
        id: shownValue
        visible: !root.activeFocus
        anchors.fill: parent
        anchors.leftMargin: root.leftPadding
        anchors.rightMargin: root.rightPadding
        // Left-to-right whatever the keyboard: a number, not prose.
        text: "\u202a" + root.text + "\u202c"
        color: root.valueColor
        font: root.font
        horizontalAlignment: Text.AlignRight
        verticalAlignment: Text.AlignVCenter
        // A narrow field (three values in a row) shrinks a long number,
        // down to a readable size, rather than hiding its sign or first
        // digits; past that the end (the decimals) is cut.
        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 8
        elide: Text.ElideRight
    }

    // Over the field until it is focused for typing (then the text takes
    // the mouse: selecting, placing the cursor).
    MouseArea {
        id: scrubArea

        readonly property int threshold: 3 // pixels before a press becomes a drag
        property bool pressedHere: false
        property bool dragging: false
        property real lastPos: 0
        property real travel: 0
        property real delta: 0
        property real startValue: 0

        function along(mouse) {
            return root.vertical ? -mouse.y : mouse.x
        }
        // The delta sent: rounded so float sums do not show as 12.300000001.
        function rounded(d) {
            return Math.round(d * 10000) / 10000
        }
        function finish(cancel) {
            const wasDragging = dragging
            pressedHere = false
            dragging = false
            if (!wasDragging)
                return
            if (cancel)
                root.scrubCanceled()
            else
                root.scrubFinished(rounded(delta))
            root.restore()
        }

        anchors.fill: parent
        enabled: root.enabled && root.scrubbable && !root.activeFocus
        hoverEnabled: true
        preventStealing: true
        cursorShape: root.vertical ? Qt.SizeVerCursor : Qt.SizeHorCursor
        acceptedButtons: Qt.LeftButton

        onPressed: mouse => {
            pressedHere = true
            dragging = false
            lastPos = along(mouse)
            travel = 0
            delta = 0
            startValue = root.value
        }
        onPositionChanged: mouse => {
            if (!pressedHere)
                return
            const pos = along(mouse)
            const moved = pos - lastPos
            lastPos = pos
            if (!dragging) {
                travel += moved
                if (Math.abs(travel) < threshold)
                    return
                dragging = true
                root.scrubStarted()
                if (!dragging) // the owner refused (and canceled)
                    return
            }
            const rate = (mouse.modifiers & Qt.ShiftModifier) ? 10
                       : (mouse.modifiers & Qt.ControlModifier) ? 0.1 : 1
            delta += moved * root.step * rate
            root.text = root.format(Math.min(root.maximum, Math.max(root.minimum, startValue + rounded(delta))))
            root.scrubbed(rounded(delta))
        }
        onReleased: {
            if (dragging) {
                finish(false)
            } else if (pressedHere) {
                // A click: type an exact number.
                pressedHere = false
                root.forceActiveFocus()
                root.selectAll()
            }
        }
        onCanceled: finish(true)
    }

    // Escape while dragging puts the value back.
    function cancelDrag() { scrubArea.finish(true) }
    onScrubbingChanged: Keymap.setDragging(root, root.scrubbing)

    // If the field goes away mid-drag (the Inspector changed shape), keep
    // what was dragged so far rather than leaving the drag open.
    Component.onDestruction: {
        Keymap.setDragging(root, false)
        if (scrubArea.dragging)
            root.scrubFinished(scrubArea.rounded(scrubArea.delta))
    }

    // For the owner when it cannot scrub (e.g. a locked layer): stop at once.
    function cancelScrub() {
        scrubArea.dragging = false
        scrubArea.pressedHere = false
        root.restore()
    }
}
