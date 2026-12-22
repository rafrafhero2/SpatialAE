import QtQuick
import QtQuick3D

// Focus peaking (edges in the estimated sharp range in one color) and the
// blur map (what is estimated to blur, tinted in front of and behind it), as
// a colouring of the finished picture. Viewport aids: they show no blur and
// are not After Effects' depth of field. `values` is FocusTools.effect.
Effect {
    id: root

    property var values: ({})
    readonly property bool ready: root.values.valid === true

    // Uniforms of focusassist.frag.
    property real peaking: 0
    property real blurMap: 0
    readonly property vector3d focusAxis: root.values.axis || Qt.vector3d(0, 0, -1)
    readonly property real focusOffset: root.values.offset || 0
    readonly property real focusDistance: root.values.focusDistance || 1
    readonly property real farBlur: root.values.farBlur || 0
    readonly property real sharpBlur: root.values.sharpBlur || 1
    readonly property real halfHeight: root.values.halfHeight || 1
    readonly property real viewAspect: root.values.aspect || 1
    readonly property real orthographic: root.values.orthographic || 0
    readonly property real clipNear: root.values.clipNear || 1
    readonly property real clipFar: root.values.clipFar || 100000
    // 1 where texture rows run up the screen (OpenGL), -1 where they run down.
    property real upSign: -1
    readonly property color peakColor: Theme.focusPeaking
    readonly property color frontColor: Theme.blurInFront
    readonly property color behindColor: Theme.blurBehind

    passes: Pass {
        shaders: Shader {
            stage: Shader.Fragment
            shader: "focusassist.frag"
        }
    }
}
