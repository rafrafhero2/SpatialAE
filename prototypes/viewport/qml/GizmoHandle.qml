import QtQuick
import QtQuick3D
import QtQuick3D.Helpers

// One gizmo handle, modelled along +Y in "pixel units" (the gizmo root is
// scaled so 1 unit == 1 screen pixel). Rotate the handle to point it along X/Z.
// Every pickable Model carries `handleId` so a pick result identifies it.
Node {
    id: handle

    property string handleId
    property color color: "white"
    property string shape: "arrow" // arrow | cubeTip | ring | plane | center | centerCube
    property string hoveredHandle
    property string activeHandle
    // Picking ignores `visible` on ancestors, so hidden handles must also be
    // made non-pickable explicitly.
    property bool active: true

    readonly property bool hot: hoveredHandle === handleId || activeHandle === handleId
    readonly property color shownColor: hot ? "#ffe066" : color

    PrincipledMaterial {
        id: solid
        lighting: PrincipledMaterial.NoLighting
        baseColor: handle.shownColor
    }
    PrincipledMaterial {
        id: translucent
        lighting: PrincipledMaterial.NoLighting
        baseColor: handle.shownColor
        opacity: handle.hot ? 0.75 : 0.45
        cullMode: Material.NoCulling
    }
    // Invisible but pickable proxies make thin handles easy to grab.
    PrincipledMaterial {
        id: invisible
        lighting: PrincipledMaterial.NoLighting
        opacity: 0.0
    }

    // --- arrow / scale shaft ---------------------------------------------------
    Model {
        visible: handle.shape === "arrow" || handle.shape === "cubeTip"
        source: "#Cylinder"
        y: 40
        scale: Qt.vector3d(0.025, 0.8, 0.025)
        pickable: false
        materials: solid
    }
    Model {
        property string handleId: handle.handleId
        visible: handle.shape === "arrow" || handle.shape === "cubeTip"
        source: "#Cylinder"
        y: 55
        scale: Qt.vector3d(0.12, 0.9, 0.12)
        pickable: handle.active
        materials: invisible
    }
    Model {
        visible: handle.shape === "arrow"
        source: "#Cone"
        y: 80
        scale: Qt.vector3d(0.09, 0.22, 0.09)
        pickable: false
        materials: solid
    }
    Model {
        visible: handle.shape === "cubeTip"
        source: "#Cube"
        y: 86
        scale: Qt.vector3d(0.11, 0.11, 0.11)
        pickable: false
        materials: solid
    }

    // --- rotation ring (torus around +Y) --------------------------------------
    Model {
        visible: handle.shape === "ring"
        geometry: TorusGeometry {
            radius: 90
            tubeRadius: handle.hot ? 2.4 : 1.6
            rings: 96
            segments: 8
        }
        pickable: false
        materials: solid
    }
    Model {
        property string handleId: handle.handleId
        visible: handle.shape === "ring"
        geometry: TorusGeometry {
            radius: 90
            tubeRadius: 7
            rings: 64
            segments: 6
        }
        pickable: handle.active
        materials: invisible
    }

    // --- plane handle (square in the XZ plane of this node) --------------------
    Model {
        property string handleId: handle.handleId
        visible: handle.shape === "plane"
        source: "#Rectangle"
        position: Qt.vector3d(30, 0, 30)
        eulerRotation.x: -90
        scale: Qt.vector3d(0.18, 0.18, 1)
        pickable: handle.active
        materials: translucent
    }

    // --- centre handles ------------------------------------------------------------
    Model {
        property string handleId: handle.handleId
        visible: handle.shape === "center"
        source: "#Sphere"
        scale: Qt.vector3d(0.11, 0.11, 0.11)
        pickable: handle.active
        materials: translucent
    }
    Model {
        property string handleId: handle.handleId
        visible: handle.shape === "centerCube"
        source: "#Cube"
        scale: Qt.vector3d(0.14, 0.14, 0.14)
        pickable: handle.active
        materials: solid
    }
}
