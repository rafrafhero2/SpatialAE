import QtQuick
import QtQuick.Controls

// The comp's timeline as read from After Effects: one track per layer (AE
// order), the layer's time span, and its transform keyframes. The playhead
// is AE's time when the comp was read: RAF 3D shows values at that moment
// only (no scrubbing until keyframes are imported as RAF 3D animation).
// Clicking a track selects its layer.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    readonly property var timeline: sceneModel.timeline
    readonly property var tracks: timeline.tracks || []
    readonly property real duration: Math.max(timeline.duration || 0, 1e-3)
    readonly property real frameRate: timeline.frameRate || 0
    readonly property real readTime: timeline.time || 0

    // Horizontal zoom: pixels per second; 0 fits the comp to the width.
    property real zoom: 0
    readonly property real pxPerSec: zoom > 0 ? zoom : Math.max(1, (lane.width - 2 * pad) / duration)
    readonly property real pad: 10
    readonly property real contentWidth: duration * pxPerSec + 2 * pad
    property real scrollX: 0

    function xOf(t) { return pad + t * pxPerSec - scrollX }
    function clampScroll() { scrollX = Math.max(0, Math.min(scrollX, contentWidth - lane.width)) }
    function zoomAt(factor, anchorX) {
        const t = (anchorX + scrollX - pad) / pxPerSec
        const fit = Math.max(1, (lane.width - 2 * pad) / duration)
        const next = Math.min(Math.max(pxPerSec * factor, fit), 4000)
        zoom = next <= fit * 1.0001 ? 0 : next
        scrollX = pad + t * pxPerSec - anchorX
        clampScroll()
    }

    // Ruler step: the smallest "round" interval at least ~90 px apart.
    readonly property real tickStep: {
        const fps = frameRate > 0 ? frameRate : 30
        const steps = [1 / fps, 2 / fps, 5 / fps, 10 / fps, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600]
        for (let i = 0; i < steps.length; ++i)
            if (steps[i] * pxPerSec >= 90)
                return steps[i]
        return steps[steps.length - 1]
    }

    title: qsTr("Timeline")
    count: root.sceneModel.hasScene ? root.tracks.length : -1

    headerTools: [
        Row {
            anchors.verticalCenter: parent ? parent.verticalCenter : undefined
            visible: root.sceneModel.hasScene
            spacing: Theme.spacingSm
            rightPadding: Theme.spacingXs

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.sceneModel.timecodeAt(root.readTime)
                color: Theme.playhead
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSizeMd
                MouseArea {
                    id: timeMouse
                    anchors.fill: parent
                    hoverEnabled: true
                }
                ToolTip.visible: timeMouse.containsMouse
                ToolTip.delay: 400
                ToolTip.text: qsTr("After Effects' time when the comp was read. RAF 3D shows every value at this moment; moving through time needs keyframes imported as RAF 3D animation, which is not implemented yet.")
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.frameRate > 0 ? qsTr("%1 fps").arg(Number(root.frameRate.toFixed(3))) : ""
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
            ToolbarButton {
                implicitHeight: 24
                iconName: "fit"
                checked: root.zoom === 0
                toolTipText: qsTr("Fit the comp's duration to the width (Ctrl+wheel zooms, wheel over the ruler scrolls)")
                onClicked: {
                    root.zoom = 0
                    root.scrollX = 0
                }
            }
        }
    ]

    // --- Layout: names on the left, ruler and tracks on the right -------------
    Item {
        id: body
        anchors.fill: parent
        visible: root.sceneModel.hasScene

        readonly property int rulerHeight: 26

        // Column header and ruler.
        Rectangle {
            id: nameHeader
            width: Theme.timelineNameWidth
            height: body.rulerHeight
            color: Theme.panelBackground
            Text {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Layer")
                color: Theme.textDisabled
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeXs
                font.weight: Font.DemiBold
                font.capitalization: Font.AllUppercase
                font.letterSpacing: 0.6
            }
        }

        Item {
            id: ruler
            anchors.left: nameHeader.right
            anchors.right: parent.right
            height: body.rulerHeight
            clip: true

            Rectangle { anchors.fill: parent; color: Theme.surfaceSunken }

            Repeater {
                model: Math.floor(root.duration / root.tickStep) + 1
                delegate: Item {
                    required property int index
                    readonly property real t: index * root.tickStep
                    x: root.xOf(t)
                    visible: x > -80 && x < ruler.width + 10
                    height: ruler.height
                    Rectangle {
                        y: ruler.height - 7
                        width: 1
                        height: 7
                        color: Theme.textDisabled
                    }
                    Text {
                        x: 4
                        y: 4
                        // No label cut off at the right edge.
                        visible: parent.x + x + implicitWidth < ruler.width - 2
                        text: root.sceneModel.timecodeAt(parent.t)
                        color: Theme.textSecondary
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.fontSizeXs
                    }
                }
            }
            // Minor ticks: five between labels.
            Repeater {
                model: Math.floor(root.duration / (root.tickStep / 5)) + 1
                delegate: Rectangle {
                    required property int index
                    x: root.xOf(index * root.tickStep / 5)
                    visible: index % 5 !== 0 && x > -2 && x < ruler.width + 2
                    y: ruler.height - 4
                    width: 1
                    height: 4
                    color: Theme.divider
                }
            }

            // The comp's end.
            Rectangle {
                x: root.xOf(root.duration)
                width: Math.max(0, ruler.width - x)
                height: parent.height
                color: Theme.windowBackground
                opacity: 0.7
            }

            WheelHandler {
                acceptedModifiers: Qt.NoModifier
                onWheel: e => {
                    root.scrollX -= (e.angleDelta.x !== 0 ? e.angleDelta.x : e.angleDelta.y) / 2
                    root.clampScroll()
                }
            }
        }

        Rectangle {
            anchors.top: ruler.bottom
            width: parent.width
            height: 1
            color: Theme.divider
        }

        // Tracks.
        ListView {
            id: list
            anchors.top: ruler.bottom
            anchors.topMargin: 1
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: hScroll.visible ? hScroll.top : parent.bottom
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.tracks
            ScrollBar.vertical: ScrollBar {}

            delegate: Item {
                id: track
                required property var modelData
                required property int index
                readonly property bool selected: root.sceneModel.selectedId === modelData.objectId
                readonly property color tint: Theme.kindColor(modelData.kind)
                width: list.width
                height: Theme.rowHeight

                Rectangle {
                    anchors.fill: parent
                    color: track.selected ? (trackMouse.containsMouse ? Theme.selectionHover : Theme.selection)
                         : trackMouse.containsMouse ? Theme.surfaceHover
                         : track.index % 2 ? Qt.rgba(1, 1, 1, 0.012) : "transparent"
                    Behavior on color { ColorAnimation { duration: Theme.durationFast } }
                }
                Rectangle {
                    visible: track.selected
                    width: 2
                    height: parent.height
                    color: Theme.selectionMark
                }

                MouseArea {
                    id: trackMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: root.sceneModel.select(track.modelData.objectId)
                }

                // Name column.
                Row {
                    x: Theme.spacingMd
                    width: Theme.timelineNameWidth - Theme.spacingMd * 2
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.spacingSm
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16
                        text: track.modelData.index
                        color: Theme.textDisabled
                        horizontalAlignment: Text.AlignRight
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.fontSizeXs
                    }
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: Theme.kindIcon(track.modelData.kind)
                        size: 14
                        color: track.tint
                        opacity: track.modelData.shown ? 1 : 0.4
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - x - (lockIcon.visible ? 18 : 0) - (editDot.visible ? 12 : 0)
                        text: track.modelData.name
                        elide: Text.ElideRight
                        color: track.modelData.shown ? Theme.textPrimary : Theme.textDisabled
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMd
                        font.weight: track.selected ? Font.DemiBold : Font.Normal
                    }
                    Rectangle {
                        id: editDot
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.modelData.edited
                        width: 6
                        height: 6
                        radius: 3
                        color: Theme.accent
                    }
                    Icon {
                        id: lockIcon
                        anchors.verticalCenter: parent.verticalCenter
                        visible: track.modelData.locked
                        name: "lock"
                        size: 12
                    }
                }

                // Lane.
                Item {
                    id: laneItem
                    x: Theme.timelineNameWidth
                    width: parent.width - x
                    height: parent.height
                    clip: true

                    Rectangle {
                        x: 0
                        width: 1
                        height: parent.height
                        color: Theme.divider
                    }

                    // The layer's time span (in to out point).
                    Rectangle {
                        readonly property real x0: root.xOf(Math.max(0, track.modelData.inPoint))
                        readonly property real x1: root.xOf(Math.min(root.duration, track.modelData.outPoint))
                        x: x0
                        width: Math.max(2, x1 - x0)
                        anchors.verticalCenter: parent.verticalCenter
                        height: 14
                        radius: 3
                        color: Qt.rgba(track.tint.r, track.tint.g, track.tint.b,
                                       !track.modelData.shown ? 0.08 : track.selected ? 0.32 : 0.2)
                        border.width: 1
                        border.color: Qt.rgba(track.tint.r, track.tint.g, track.tint.b, track.selected ? 0.75 : 0.35)
                    }

                    // Keyframes: diamond linear, circle Bezier, square hold.
                    Repeater {
                        model: track.modelData.keys
                        delegate: Item {
                            id: keyItem
                            required property var modelData
                            readonly property string interp: modelData.interpolation
                            x: root.xOf(modelData.time) - width / 2
                            visible: x > -10 && x < laneItem.width + 10
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14
                            height: 14

                            Rectangle {
                                anchors.centerIn: parent
                                width: keyItem.interp === "bezier" ? 10 : 9
                                height: width
                                radius: keyItem.interp === "bezier" ? width / 2 : 1
                                rotation: keyItem.interp === "hold" || keyItem.interp === "bezier" ? 0 : 45
                                color: keyItem.modelData.edited ? Theme.accent
                                     : keyMouse.containsMouse ? Theme.textOnAccent
                                     : track.selected ? Theme.textPrimary : Theme.textSecondary
                                border.width: 1
                                border.color: Theme.windowBackground
                            }
                            MouseArea {
                                id: keyMouse
                                anchors.fill: parent
                                anchors.margins: -2
                                hoverEnabled: true
                                onClicked: root.sceneModel.select(track.modelData.objectId)
                            }
                            ToolTip.visible: keyMouse.containsMouse
                            ToolTip.delay: 250
                            ToolTip.text: root.sceneModel.timecodeAt(modelData.time) + "  \u00b7  "
                                          + modelData.props.join(", ") + "\n"
                                          + (keyItem.interp === "mixed" ? qsTr("mixed interpolation") : keyItem.interp)
                                          + (modelData.edited ? qsTr(" \u00b7 pending edit") : "")
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.spacingSm
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Theme.spacingXs
                        Tag {
                            visible: track.modelData.keysUnlisted > 0
                            text: qsTr("%n key(s), times not read", "", track.modelData.keysUnlisted)
                            tint: Theme.textSecondary
                        }
                        Tag {
                            visible: track.modelData.expression
                            text: qsTr("expression")
                            tint: Theme.warning
                        }
                    }
                }
            }

            WheelHandler {
                id: zoomWheel
                acceptedModifiers: Qt.ControlModifier
                onWheel: e => root.zoomAt(e.angleDelta.y > 0 ? 1.25 : 0.8,
                                          zoomWheel.point.position.x - Theme.timelineNameWidth)
            }
        }

        // The lane area, for sizing (same width as the ruler).
        Item {
            id: lane
            anchors.left: nameHeader.right
            anchors.right: parent.right
            height: 1
            onWidthChanged: root.clampScroll()
        }

        // Comp end and playhead over the tracks.
        Item {
            anchors.left: nameHeader.right
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: list.bottom
            clip: true

            Rectangle {
                x: root.xOf(root.duration)
                y: body.rulerHeight + 1
                width: Math.max(0, parent.width - x)
                height: parent.height - y
                color: Theme.windowBackground
                opacity: 0.55
            }

            Rectangle {
                id: playhead
                x: root.xOf(root.readTime) - width / 2
                width: 1
                height: parent.height
                color: Theme.playhead
            }
            Rectangle {
                x: root.xOf(root.readTime) - width / 2
                y: 3
                width: 9
                height: 9
                rotation: 45
                color: Theme.playhead
            }
        }

        ScrollBar {
            id: hScroll
            anchors.left: nameHeader.right
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            orientation: Qt.Horizontal
            visible: root.contentWidth > lane.width + 1
            size: lane.width / root.contentWidth
            position: root.scrollX / root.contentWidth
            onPositionChanged: if (pressed) {
                root.scrollX = position * root.contentWidth
                root.clampScroll()
            }
        }
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        title: qsTr("No timeline")
        message: qsTr("Layer spans and keyframes of the After Effects comp appear here.")
    }
}
