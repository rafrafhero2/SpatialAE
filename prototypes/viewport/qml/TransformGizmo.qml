import QtQuick
import QtQuick3D

// Move / rotate / scale gizmo. Lives in the overlay View3D so it is always
// drawn on top of the scene. The caller positions, orients and scales it
// (scale = world units per pixel, so the gizmo has constant screen size).
Node {
    id: gizmo

    property string mode: "move" // move | rotate | scale
    property string hoveredHandle
    property string activeHandle

    readonly property color xColor: "#e5534b"
    readonly property color yColor: "#6cc04a"
    readonly property color zColor: "#4c8dff"

    component Handle: GizmoHandle {
        hoveredHandle: gizmo.hoveredHandle
        activeHandle: gizmo.activeHandle
    }

    // Y-up modelling: X = rotate Z by -90, Z = rotate X by +90.
    Node {
        visible: gizmo.mode === "move"
        Handle { active: gizmo.mode === "move"; handleId: "move-x"; shape: "arrow"; color: gizmo.xColor; eulerRotation.z: -90 }
        Handle { active: gizmo.mode === "move"; handleId: "move-y"; shape: "arrow"; color: gizmo.yColor }
        Handle { active: gizmo.mode === "move"; handleId: "move-z"; shape: "arrow"; color: gizmo.zColor; eulerRotation.x: 90 }
        // Plane handles: the id names the plane they move in (xz = ground plane).
        Handle { active: gizmo.mode === "move"; handleId: "move-xz"; shape: "plane"; color: gizmo.yColor }
        Handle { active: gizmo.mode === "move"; handleId: "move-xy"; shape: "plane"; color: gizmo.zColor; eulerRotation.x: -90 }
        Handle { active: gizmo.mode === "move"; handleId: "move-yz"; shape: "plane"; color: gizmo.xColor; eulerRotation.z: 90 }
        Handle { active: gizmo.mode === "move"; handleId: "move-screen"; shape: "center"; color: "#e6e8eb" }
    }

    Node {
        visible: gizmo.mode === "rotate"
        Handle { active: gizmo.mode === "rotate"; handleId: "rotate-x"; shape: "ring"; color: gizmo.xColor; eulerRotation.z: -90 }
        Handle { active: gizmo.mode === "rotate"; handleId: "rotate-y"; shape: "ring"; color: gizmo.yColor }
        Handle { active: gizmo.mode === "rotate"; handleId: "rotate-z"; shape: "ring"; color: gizmo.zColor; eulerRotation.x: 90 }
    }

    Node {
        visible: gizmo.mode === "scale"
        Handle { active: gizmo.mode === "scale"; handleId: "scale-x"; shape: "cubeTip"; color: gizmo.xColor; eulerRotation.z: -90 }
        Handle { active: gizmo.mode === "scale"; handleId: "scale-y"; shape: "cubeTip"; color: gizmo.yColor }
        Handle { active: gizmo.mode === "scale"; handleId: "scale-z"; shape: "cubeTip"; color: gizmo.zColor; eulerRotation.x: 90 }
        Handle { active: gizmo.mode === "scale"; handleId: "scale-uniform"; shape: "centerCube"; color: "#e6e8eb" }
    }
}
