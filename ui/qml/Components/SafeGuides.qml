import QtQuick

// Framing guides over the comp's frame as the camera shows it
// (ViewportController.frameGuides computes every place). Lines are whole
// device pixels, so they stay crisp at any display scale.
Item {
    id: root

    required property var guides // {visible, frame, action, title: rects; thirds: [x, x, y, y]}
    property bool thirds: false
    property bool safeAreas: false
    property bool crosshair: false
    readonly property bool active: (root.thirds || root.safeAreas || root.crosshair) && root.guides.visible === true

    visible: root.active

    readonly property real px: 1 / Math.max(1, Screen.devicePixelRatio)
    function snap(v) {
        return Math.round(v / root.px) * root.px
    }

    // The length between two snapped ends.
    function span(from, length) {
        return root.snap(from + length) - root.snap(from)
    }

    component Line: Rectangle {
        color: Theme.guideLine
        antialiasing: false
    }
    // An outline of a rectangle of the frame, inside its edges.
    component Outline: Item {
        property var area: ({})
        property color tint: Theme.guideLine
        readonly property real x0: root.snap(area.x || 0)
        readonly property real y0: root.snap(area.y || 0)
        readonly property real x1: root.snap((area.x || 0) + (area.width || 0))
        readonly property real y1: root.snap((area.y || 0) + (area.height || 0))
        x: x0
        y: y0
        width: x1 - x0
        height: y1 - y0
        Line { color: parent.tint; width: parent.width; height: root.px }
        Line { color: parent.tint; y: parent.height - root.px; width: parent.width; height: root.px }
        Line { color: parent.tint; width: root.px; height: parent.height }
        Line { color: parent.tint; x: parent.width - root.px; width: root.px; height: parent.height }
    }
    component AreaName: Text {
        color: Theme.guideLine
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
    }

    Loader {
        active: root.active
        sourceComponent: Item {
            // The frame itself: what After Effects renders.
            Outline { objectName: "guideFrame"; area: root.guides.frame; tint: Theme.guideFrame }

            Item {
                objectName: "guideThirds"
                visible: root.thirds
                readonly property var at: root.guides.thirds
                readonly property var frame: root.guides.frame
                Line { x: root.snap(parent.at[0]); y: root.snap(parent.frame.y); width: root.px; height: root.span(parent.frame.y, parent.frame.height) }
                Line { x: root.snap(parent.at[1]); y: root.snap(parent.frame.y); width: root.px; height: root.span(parent.frame.y, parent.frame.height) }
                Line { x: root.snap(parent.frame.x); y: root.snap(parent.at[2]); width: root.span(parent.frame.x, parent.frame.width); height: root.px }
                Line { x: root.snap(parent.frame.x); y: root.snap(parent.at[3]); width: root.span(parent.frame.x, parent.frame.width); height: root.px }
            }

            Outline {
                objectName: "guideAction"
                visible: root.safeAreas
                area: root.guides.action
                AreaName { x: 4; y: 2; text: qsTr("Action 90%") }
            }
            Outline {
                objectName: "guideTitle"
                visible: root.safeAreas
                area: root.guides.title
                AreaName { x: 4; y: 2; text: qsTr("Title 80%") }
            }

            Item {
                id: cross
                objectName: "guideCenter"
                visible: root.crosshair
                readonly property var frame: root.guides.frame
                readonly property real cx: root.snap(frame.x + frame.width / 2)
                readonly property real cy: root.snap(frame.y + frame.height / 2)
                readonly property real reach: root.snap(Math.max(8, Math.min(frame.width, frame.height) * 0.04))
                Line { x: cross.cx - cross.reach; y: cross.cy; width: cross.reach * 2; height: root.px }
                Line { x: cross.cx; y: cross.cy - cross.reach; width: root.px; height: cross.reach * 2 }
            }
        }
    }
}
