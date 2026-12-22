import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

// The drawn keyboard of the Keyboard Shortcuts dialog: a US (ANSI) keyboard
// with arrows and number pad, each key coloured by what it does with the
// modifiers held now (ShortcutEditor.keyInfo). Scales to its width.
Item {
    id: root

    required property ShortcutEditor editor

    // Laid out in key widths (1 = a letter key): [key, name shown, x, y, w, h].
    readonly property real columns: 22.75
    readonly property real rows: 6.2
    readonly property real unit: width / columns
    // Keys are a little lower than wide when there is not much height.
    property real rowHeight: unit
    implicitHeight: rowHeight * rows

    readonly property var layoutKeys: {
        const out = []
        function row(y, x, keys) {
            for (const k of keys) {
                const w = k[2] || 1
                if (k[0].length > 0)
                    out.push({ key: k[0], name: k[1] || k[0], x: x, y: y, w: w, h: k[3] || 1 })
                x += w
            }
        }
        const f = n => ["F" + n]
        row(0, 0, [["Esc"], ["", "", 1], f(1), f(2), f(3), f(4), ["", "", 0.5], f(5), f(6), f(7), f(8), ["", "", 0.5], f(9), f(10), f(11), f(12)])
        const y = 1.2
        row(y, 0, [["`"], ["1"], ["2"], ["3"], ["4"], ["5"], ["6"], ["7"], ["8"], ["9"], ["0"], ["-"], ["="], ["Backspace", "Backspace", 2]])
        row(y + 1, 0, [["Tab", "Tab", 1.5], ["Q"], ["W"], ["E"], ["R"], ["T"], ["Y"], ["U"], ["I"], ["O"], ["P"], ["["], ["]"], ["\\", "\\", 1.5]])
        row(y + 2, 0, [["CapsLock", "Caps Lock", 1.75], ["A"], ["S"], ["D"], ["F"], ["G"], ["H"], ["J"], ["K"], ["L"], [";"], ["'"], ["Return", "Enter", 2.25]])
        row(y + 3, 0, [["Shift", "Shift", 2.25], ["Z"], ["X"], ["C"], ["V"], ["B"], ["N"], ["M"], [","], ["."], ["/"], ["Shift", "Shift", 2.75]])
        row(y + 4, 0, [["Ctrl", "Ctrl", 1.25], ["Meta", "Win", 1.25], ["Alt", "Alt", 1.25], ["Space", "Space", 6.25], ["Alt", "Alt", 1.25], ["Meta", "Win", 1.25], ["Menu", "Menu", 1.25], ["Ctrl", "Ctrl", 1.25]])
        const nav = 15.25
        row(y, nav, [["Ins", "Insert"], ["Home"], ["PgUp", "Page Up"]])
        row(y + 1, nav, [["Del", "Delete"], ["End"], ["PgDown", "Page Down"]])
        row(y + 3, nav + 1, [["Up"]])
        row(y + 4, nav, [["Left"], ["Down"], ["Right"]])
        const pad = 18.5
        const u = 1.0625
        row(y, pad, [["NumLock", "Num Lock", u], ["Num+/", "/ (Num)", u], ["Num+*", "* (Num)", u], ["Num+-", "- (Num)", u]])
        row(y + 1, pad, [["Num+7", "7 (Num)", u], ["Num+8", "8 (Num)", u], ["Num+9", "9 (Num)", u], ["Num++", "+ (Num)", u, 2]])
        row(y + 2, pad, [["Num+4", "4 (Num)", u], ["Num+5", "5 (Num)", u], ["Num+6", "6 (Num)", u]])
        row(y + 3, pad, [["Num+1", "1 (Num)", u], ["Num+2", "2 (Num)", u], ["Num+3", "3 (Num)", u], ["Num+Enter", "Enter (Num)", u, 2]])
        row(y + 4, pad, [["Num+0", "0 (Num)", 2 * u], ["Num+.", ". (Num)", u]])
        return out
    }

    Repeater {
        model: root.layoutKeys
        delegate: Rectangle {
            id: cap
            required property var modelData
            readonly property int modifier: modelData.key === "Ctrl" ? Qt.ControlModifier
                                          : modelData.key === "Shift" ? Qt.ShiftModifier
                                          : modelData.key === "Alt" ? Qt.AltModifier : 0
            // Keys that cannot be a shortcut: modifiers, locks, Windows.
            readonly property bool dead: modifier !== 0
                || ["Meta", "Menu", "CapsLock", "NumLock"].includes(modelData.key)
            readonly property bool held: modifier !== 0 && (root.editor.modifiers & modifier) !== 0
            readonly property var info: dead || root.editor.keysRevision < 0 ? ({ label: "", app: false, panel: false, tip: "" })
                                                                             : root.editor.keyInfo(modelData.key)
            readonly property bool both: info.app && info.panel
            readonly property bool selected: !dead && root.editor.selectedKey === modelData.key

            x: modelData.x * root.unit
            y: modelData.y * root.rowHeight
            width: modelData.w * root.unit - 3
            height: modelData.h * root.rowHeight - 3
            radius: 2
            color: held ? Theme.keyHeld : dead ? Theme.keyModifier
                 : info.app ? Theme.keyApplication : info.panel ? Theme.keyPanel : Theme.keyFree

            // The panel's half of a key that both an application and a panel
            // command use.
            Loader {
                anchors.fill: parent
                active: cap.both
                sourceComponent: Shape {
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeWidth: -1
                        fillColor: Theme.keyPanel
                        startX: 0; startY: cap.height
                        PathLine { x: cap.width; y: 0 }
                        PathLine { x: cap.width; y: cap.height }
                        PathLine { x: 0; y: cap.height }
                    }
                }
            }
            Text {
                x: 3
                y: 2
                width: parent.width - 4
                height: parent.height - nameText.height - 2
                text: cap.info.label
                wrapMode: Text.WordWrap
                elide: Text.ElideRight
                maximumLineCount: Math.max(1, Math.floor(height / (font.pixelSize * 1.25)))
                clip: true
                lineHeight: 0.92
                color: Theme.textOnAccent
                font.family: Theme.fontFamily
                font.pixelSize: Math.max(8, Math.min(Theme.fontSizeXs, root.unit * 0.2))
                font.weight: Font.DemiBold
            }
            Text {
                id: nameText
                x: 4
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 1
                width: parent.width - 6
                text: cap.modelData.name
                elide: Text.ElideRight
                color: cap.held || cap.info.app && !cap.both ? Theme.textOnAccent : Theme.keyName
                opacity: cap.info.app && !cap.both ? 0.75 : 1
                font.family: Theme.fontFamily
                font.pixelSize: Math.max(8, Math.min(Theme.fontSizeSm, root.unit * 0.2))
            }
            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                color: capMouse.containsMouse && !(cap.dead && cap.modifier === 0) ? "#18ffffff" : "transparent"
                border.width: cap.selected ? 2 : 0
                border.color: Theme.textOnAccent
            }
            MouseArea {
                id: capMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: {
                    if (cap.modifier !== 0)
                        root.editor.toggleModifier(cap.modifier)
                    else if (!cap.dead)
                        root.editor.selectedKey = cap.modelData.key
                }
                ToolTip.visible: containsMouse && cap.info.tip.length > 0
                ToolTip.delay: 500
                ToolTip.text: cap.info.tip
            }
        }
    }
}
