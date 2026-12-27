import QtQuick
import QtQuick.Shapes

// A line icon drawn from SVG path data on a 16 x 16 grid (no image files).
// `name` picks one of the paths below; unknown names draw nothing.
Item {
    id: root

    property string name
    property color color: Theme.textSecondary
    property real size: Theme.iconSize
    property real strokeWidth: 1.35
    // Filled icons (keyframe diamond, dot) fill instead of stroking.
    readonly property bool filled: root.name === "key" || root.name === "dot" || root.name === "play"
                                   || root.name === "pause"

    implicitWidth: size
    implicitHeight: size

    readonly property var paths: ({
        "stopwatch": "M8 4.4a4.7 4.7 0 1 1 0 9.4 4.7 4.7 0 1 1 0-9.4z M6.4 1.8h3.2 M8 1.8v2.6 M8 9.1V6.6 M12.1 4.1l1.1-1.1",
        "graph": "M2.2 2.2v11.6h11.6 M3.6 11.6C6.4 11.6 6.2 4.4 9 4.4s2.6 3.4 4.2 3.4",
        "refresh": "M13.5 2.8v3.4h-3.4 M13.1 6.1A5.5 5.5 0 1 0 13.5 9.6",
        "undo": "M5.2 3.2L2.4 6l2.8 2.8 M2.6 6h7.1a3.8 3.8 0 0 1 0 7.6H7",
        "redo": "M10.8 3.2L13.6 6l-2.8 2.8 M13.4 6H6.3a3.8 3.8 0 0 0 0 7.6H9",
        "commit": "M8 10.8V2.6 M4.8 5.8L8 2.6l3.2 3.2 M2.6 9.6v3.8h10.8V9.6",
        "discard": "M3 4.2h10 M6.2 4.2V2.6h3.6v1.6 M4.3 4.2l.7 9.2h6l.7-9.2",
        "feedback": "M2.5 3h11v8H7.5L4.5 13.6V11h-2z M5.2 5.8h5.6 M5.2 8.2h3.6",
        "close": "M4 4l8 8 M12 4l-8 8",
        "camera": "M1.8 5h8.6v6.4H1.8z M10.4 7.2L14.2 5v6.4l-3.8-2.2",
        "light": "M8 4.6a3.1 3.1 0 1 1 0 6.2 3.1 3.1 0 1 1 0-6.2z M8 1.2v1.4 M8 12.8v1.8 M1.4 7.7h1.4 M13.2 7.7h1.4 M3.2 2.9l1 1 M12.8 2.9l-1 1 M3.2 12.5l1-1 M12.8 12.5l-1-1",
        "null": "M3.2 3.2h9.6v9.6H3.2z",
        "layer": "M2.4 4.2h11.2v7.6H2.4z",
        "model": "M8 1.8l5.6 3.1v6.2L8 14.2l-5.6-3.1V4.9z M2.4 4.9L8 8l5.6-3.1 M8 8v6.2",
        "wireframe": "M3 5h7v7H3z M6 2h7v7 M3 5l3-3 M10 5l3-3 M10 12l3-3",
        "textured": "M8 1.8a6.2 6.2 0 1 1 0 12.4 6.2 6.2 0 1 1 0-12.4z M4.6 5.4a4 4 0 0 1 3.4-1.8 M3.2 9.8c2 1.4 7.6 1.4 9.6 0",
        "image": "M2.2 3h11.6v10H2.2z M2.2 11l3.6-3.6 2.8 2.8 1.8-1.8 3.4 3.4 M10.6 5.2a.9.9 0 1 1 0 1.8.9.9 0 1 1 0-1.8z",
        "comp": "M2.2 3.4h11.6v9.2H2.2z M2.2 6.2h11.6 M5.2 3.4l-1.2 2.8 M9.2 3.4L8 6.2 M13.2 3.4L12 6.2",
        "project": "M1.6 3.4h4.6l1.5 1.6h6.7v7.8H1.6z",
        "home": "M2.4 7.6L8 2.6l5.6 5 M4 6.4v7h8v-7",
        "frame": "M2.4 5.6V2.4h3.2 M10.4 2.4h3.2v3.2 M13.6 10.4v3.2h-3.2 M5.6 13.6H2.4v-3.2 M6 6h4v4H6z",
        "eye": "M1.4 8S3.8 3.6 8 3.6 14.6 8 14.6 8 12.2 12.4 8 12.4 1.4 8 1.4 8z M8 6.1a1.9 1.9 0 1 1 0 3.8 1.9 1.9 0 1 1 0-3.8z",
        "guides": "M1.8 3.2h12.4v9.6H1.8z M5.9 3.2v9.6 M10.1 3.2v9.6 M1.8 6.4h12.4 M1.8 9.6h12.4",
        "eyeOff": "M1.4 8S3.8 3.6 8 3.6 14.6 8 14.6 8 12.2 12.4 8 12.4 1.4 8 1.4 8z M2.6 2.6l10.8 10.8",
        "lock": "M4.2 7.2h7.6v6.4H4.2z M5.8 7.2V5.4a2.2 2.2 0 0 1 4.4 0v1.8",
        "warning": "M8 2.2l6.2 11.2H1.8z M8 6.4v3.4 M8 11.4v.6",
        "chevronDown": "M4.6 6.4L8 9.8l3.4-3.4",
        "chevronRight": "M6.4 4.6L9.8 8l-3.4 3.4",
        "views": "M8 1.8l5.6 3.1v6.2L8 14.2l-5.6-3.1V4.9z M2.4 4.9L8 8l5.6-3.1 M8 8v6.2",
        "plug": "M6 1.8v3 M10 1.8v3 M4.2 4.8h7.6v2.6a3.8 3.8 0 0 1-7.6 0z M8 11.2v3",
        "move": "M8 1.6v12.8 M1.6 8h12.8 M6.2 3.4L8 1.6l1.8 1.8 M6.2 12.6L8 14.4l1.8-1.8 M3.4 6.2L1.6 8l1.8 1.8 M12.6 6.2L14.4 8l-1.8 1.8",
        "rotate": "M13.4 8A5.4 5.4 0 1 1 11.8 4.2 M12.2 1.6v2.9H9.3",
        "scale": "M2.4 6.6v7h7 M2.4 13.6l11.2-11.2 M8.8 2.4h4.8v4.8",
        "world": "M8 1.8a6.2 6.2 0 1 1 0 12.4 6.2 6.2 0 1 1 0-12.4z M1.8 8h12.4 M8 1.8c-3.2 3.4-3.2 9 0 12.4 M8 1.8c3.2 3.4 3.2 9 0 12.4",
        "local": "M3 13V3.4 M3 13h9.6 M3 13l6.6-6.6 M1.6 4.8L3 3.4l1.4 1.4 M11.2 11.6l1.4 1.4-1.4 1.4",
        "perspective": "M2 3l12-1.4v12.8L2 13z M2 8h12 M6 2.5v11 M10 2v12",
        "orthographic": "M2.4 2.4h11.2v11.2H2.4z M2.4 8h11.2 M8 2.4v11.2",
        "grid": "M2 2h12v12H2z M2 6h12 M2 10h12 M6 2v12 M10 2v12",
        "link": "M6.6 9.4l2.8-2.8 M7.4 4.4l1.3-1.3a2.6 2.6 0 0 1 3.7 3.7l-1.3 1.3 M8.6 11.6l-1.3 1.3a2.6 2.6 0 0 1-3.7-3.7l1.3-1.3",
        "frameAll": "M2.4 5.6V2.4h3.2 M10.4 2.4h3.2v3.2 M13.6 10.4v3.2h-3.2 M5.6 13.6H2.4v-3.2 M5.2 5.2h2.4v2.4H5.2z M8.4 8.4h2.4v2.4H8.4z",
        "fit": "M2.2 3.6v8.8 M13.8 3.6v8.8 M5 8h6 M6.6 6.4L5 8l1.6 1.6 M9.4 6.4L11 8l-1.6 1.6",
        "info": "M8 1.8a6.2 6.2 0 1 1 0 12.4 6.2 6.2 0 1 1 0-12.4z M8 7.2v4 M8 4.8v.6",
        "check": "M3.2 8.4l3 3 6.6-6.8",
        "key": "M8 3l5 5-5 5-5-5z",
        "dot": "M8 5a3 3 0 1 1 0 6 3 3 0 1 1 0-6z",
        "rig": "M2.2 3.4h7.2v5H2.2z M9.4 5l3.6-1.8v5.4L9.4 6.8 M5.8 8.4v2.4 M5.8 10.8l-2.6 3.6 M5.8 10.8l2.6 3.6",
        "bookmark": "M4.2 2.2h7.6v11.6L8 10.8l-3.8 3z",
        "plus": "M8 3v10 M3 8h10",
        "focus": "M8 5.4a2.6 2.6 0 1 1 0 5.2 2.6 2.6 0 1 1 0-5.2z M2.2 5V2.2H5 M11 2.2h2.8V5 M13.8 11v2.8H11 M5 13.8H2.2V11",
        "target": "M8 3.4a4.6 4.6 0 1 1 0 9.2 4.6 4.6 0 1 1 0-9.2z M8 1v3.2 M8 11.8V15 M1 8h3.2 M11.8 8H15",
        "layer2d": "M2 3.5h12v9H2z M4.5 6.5q1.2 -1.2 2 0q.5 1 -2 3h2.4 M9 6v3.5h1q1.6 0 1.6 -1.75t-1.6 -1.75z",
        "stack": "M8 2.4l6 3-6 3-6-3z M2 8.2l6 3 6-3 M2 11l6 3 6-3",
        "duplicate": "M5.6 5.6h7.8v7.8H5.6z M2.6 10.4V2.6h7.8",
        "play": "M4.6 2.8l8.4 5.2-8.4 5.2z",
        "path": "M2 13c3 0 2.6-9.6 6-9.6S11 13 14 13 M2 13h.01 M14 13h.01",
        "pause": "M4 3h2.8v10H4z M9.2 3H12v10H9.2z",
        "stepForward": "M3.6 3.4l6 4.6-6 4.6 M12.4 3.4v9.2",
        "stepBack": "M12.4 3.4l-6 4.6 6 4.6 M3.6 3.4v9.2"
    })

    Shape {
        anchors.fill: parent
        visible: !!root.paths[root.name]
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            scale: Qt.size(root.size / 16, root.size / 16)
            strokeColor: root.filled ? "transparent" : root.color
            strokeWidth: root.filled ? 0 : root.strokeWidth
            fillColor: root.filled ? root.color : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.paths[root.name] || "" }
        }
    }
}
