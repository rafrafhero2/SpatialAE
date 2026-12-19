import QtQuick
import QtQuick3D

// Render delegate for one scene object. Created and driven by SceneBridge;
// it holds no authoritative state (transform/selection are pushed from C++).
Node {
    id: root

    property int objectId: -1
    property string kind
    property string displayName
    property color baseColor: "#9aa4b1"
    property bool selected: false
    property bool primary: false

    readonly property string meshSource: {
        switch (kind) {
        case "cube": return "#Cube"
        case "sphere": return "#Sphere"
        case "cylinder": return "#Cylinder"
        case "cone": return "#Cone"
        default: return "#Sphere"
        }
    }
    readonly property vector3d bodyScale: kind === "null" ? Qt.vector3d(0.16, 0.16, 0.16)
                                        : kind === "camera" ? Qt.vector3d(0.4, 0.3, 0.55)
                                        : Qt.vector3d(1, 1, 1)
    readonly property real bodyZ: kind === "camera" ? 30 : 0

    Model {
        id: body
        // Read by picking code: pick() returns this Model.
        property int objectId: root.objectId
        source: root.meshSource
        scale: root.bodyScale
        z: root.bodyZ
        pickable: true
        materials: PrincipledMaterial {
            baseColor: root.kind === "null" ? "#d0d4da" : root.baseColor
            roughness: 0.55
            metalness: 0.0
            emissiveFactor: !root.selected ? Qt.vector3d(0, 0, 0)
                          : root.primary ? Qt.vector3d(0.28, 0.17, 0.03)
                          : Qt.vector3d(0.14, 0.10, 0.02)
        }
    }

    // Selection outline, created only while selected (keeps 5k-object scenes light).
    Loader3D {
        active: root.selected && ViewportState.outlineEnabled
        sourceComponent: Model {
            source: root.meshSource
            scale: root.bodyScale
            z: root.bodyZ
            pickable: false
            materials: CustomMaterial {
                shadingMode: CustomMaterial.Unshaded
                cullMode: Material.FrontFaceCulling
                vertexShader: "outline.vert"
                fragmentShader: "outline.frag"
                property real outlineWidth: ViewportState.outlineWidth
                property vector2d viewportSize: ViewportState.viewportSize
                property real useVertexDirection: root.kind === "sphere" ? 0.0 : 1.0
                property color outlineColor: root.primary ? "#ffa630" : "#e8c547"
            }
        }
    }

    // Null object: axis cross. Camera: frustum + up indicator.
    Loader3D {
        active: root.kind === "null" || root.kind === "camera"
        sourceComponent: Model {
            pickable: false
            geometry: LineGeometry {
                points: root.kind === "camera" ? root.frustumPoints() : root.crossPoints()
            }
            materials: PrincipledMaterial {
                lighting: PrincipledMaterial.NoLighting
                baseColor: root.selected ? (root.primary ? "#ffa630" : "#e8c547") : "#b8bec6"
            }
        }
    }

    function crossPoints() {
        const s = 40
        return [Qt.vector3d(-s, 0, 0), Qt.vector3d(s, 0, 0),
                Qt.vector3d(0, -s, 0), Qt.vector3d(0, s, 0),
                Qt.vector3d(0, 0, -s), Qt.vector3d(0, 0, s)]
    }

    function frustumPoints() {
        // 39.6 deg vertical FOV (AE 50mm on a 36mm film), 16:9, 260 units long.
        const len = 260
        const h = Math.tan(39.6 * Math.PI / 360) * len
        const w = h * 16 / 9
        const o = Qt.vector3d(0, 0, 0)
        const c = [Qt.vector3d(-w, -h, -len), Qt.vector3d(w, -h, -len),
                   Qt.vector3d(w, h, -len), Qt.vector3d(-w, h, -len)]
        const pts = []
        for (let i = 0; i < 4; ++i) {
            pts.push(o, c[i])
            pts.push(c[i], c[(i + 1) % 4])
        }
        // Up marker triangle above the far plane.
        pts.push(Qt.vector3d(-w * 0.3, h * 1.1, -len), Qt.vector3d(0, h * 1.45, -len))
        pts.push(Qt.vector3d(0, h * 1.45, -len), Qt.vector3d(w * 0.3, h * 1.1, -len))
        return pts
    }
}
