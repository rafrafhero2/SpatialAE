import QtQuick
import QtQuick.Controls

// After Effects-style multi-revolution rotation control:
// displays two values side by side — full revolutions ("x") and extra degrees
// (e.g. "2x 45.0°"). Typing or scrubbing high degree values cleanly rolls over
// into full revolutions so continuous multi-spin animation works seamlessly.
Row {
    id: root

    property real value: 0
    property int decimals: 1
    property real degStep: 1
    property bool edited: false
    property real unitWidth: 18

    signal committed(real totalDegrees)
    signal scrubStarted()
    signal scrubbed(real totalDegrees)
    signal scrubFinished(real totalDegrees)
    signal scrubCanceled()

    // Split total degrees matching core camera::splitRotation().
    function split(total) {
        if (!isFinite(total))
            return { rev: 0, deg: 0 }
        let rev = Math.trunc(total / 360.0)
        let deg = total - rev * 360.0
        if (Math.abs(deg) < 1e-9)
            deg = 0
        if (Math.abs(Math.abs(deg) - 360.0) < 1e-9) {
            rev += deg > 0 ? 1 : -1
            deg = 0
        }
        if (Object.is(rev, -0))
            rev = 0
        return { rev: rev, deg: deg }
    }

    // Track displayed total locally while scrubbing so rollover is immediate
    // and smooth without waiting for C++ round-trips.
    property bool scrubbingAny: revField.scrubbing || degField.scrubbing
    property real liveTotal: value
    onValueChanged: if (!scrubbingAny) liveTotal = value
    readonly property var parts: split(scrubbingAny ? liveTotal : value)

    spacing: 2
    height: 24

    readonly property real fieldsWidth: Math.max(40, width - unitWidth - xLabel.implicitWidth - spacing * 3)

    NumberField {
        id: revField
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(26, Math.round(root.fieldsWidth * 0.36))
        decimals: 0
        step: 1
        edited: root.edited
        value: root.parts.rev
        property real startDeg: 0
        property real startRev: 0
        onScrubStarted: {
            startRev = root.parts.rev
            startDeg = root.parts.deg
            root.liveTotal = root.value
            root.scrubStarted()
        }
        onScrubbed: d => {
            const total = Math.round(startRev + d) * 360.0 + startDeg
            root.liveTotal = total
            root.scrubbed(total)
        }
        onScrubFinished: d => {
            const total = Math.round(startRev + d) * 360.0 + startDeg
            root.liveTotal = total
            root.scrubFinished(total)
        }
        onScrubCanceled: {
            root.liveTotal = root.value
            root.scrubCanceled()
        }
        onCommitted: v => {
            const total = Math.round(v) * 360.0 + root.parts.deg
            root.liveTotal = total
            root.committed(total)
        }
    }

    Text {
        id: xLabel
        anchors.verticalCenter: parent.verticalCenter
        text: "x"
        color: Theme.textDisabled
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
    }

    NumberField {
        id: degField
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(36, root.fieldsWidth - revField.width)
        decimals: root.decimals
        step: root.degStep
        edited: root.edited
        value: root.parts.deg
        property real startTotal: 0
        onScrubStarted: {
            startTotal = root.value
            root.liveTotal = root.value
            root.scrubStarted()
        }
        onScrubbed: d => {
            const total = startTotal + d
            root.liveTotal = total
            root.scrubbed(total)
        }
        onScrubFinished: d => {
            const total = startTotal + d
            root.liveTotal = total
            root.scrubFinished(total)
        }
        onScrubCanceled: {
            root.liveTotal = root.value
            root.scrubCanceled()
        }
        onCommitted: v => {
            // Typing a high degree value (e.g. 765) rolls over cleanly into revolutions.
            const total = root.parts.rev * 360.0 + v
            root.liveTotal = total
            root.committed(total)
        }
    }

    Text {
        anchors.verticalCenter: parent.verticalCenter
        width: root.unitWidth
        text: "\u00b0"
        color: Theme.textDisabled
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
    }
}
