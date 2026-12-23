import QtQuick
import QtQuick3D

// The picture of a 2D layer, unlit, at a fixed depth: over or under all 3D
// layers (flatcard.vert). Cards order among themselves by their depth bias.
CustomMaterial {
    id: root

    property alias image: input.texture
    property real cardOpacity: 1
    property real cardDepth: 0.99999
    property TextureInput picture: TextureInput { id: input }

    shadingMode: CustomMaterial.Unshaded
    vertexShader: "flatcard.vert"
    fragmentShader: "flatcard.frag"
    sourceBlend: CustomMaterial.SrcAlpha
    destinationBlend: CustomMaterial.OneMinusSrcAlpha
    sourceAlphaBlend: CustomMaterial.One
    destinationAlphaBlend: CustomMaterial.OneMinusSrcAlpha
    cullMode: Material.NoCulling
    depthDrawMode: Material.NeverDepthDraw
}
