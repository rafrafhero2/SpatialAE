import QtQuick
import QtQuick3D

// Orientation indicator: a tiny View3D whose camera copies the main camera's
// rotation. Clicking an axis tip emits axisClicked("+x" ... "-z").
Item {
    id: root

    required property quaternion cameraRotation
    signal axisClicked(string axis)

    width: 96
    height: 96

    View3D {
        id: axisView
        anchors.fill: parent
        camera: cam
        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Transparent
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }

        Node {
            rotation: root.cameraRotation
            OrthographicCamera {
                id: cam
                z: 300
                horizontalMagnification: 0.33
                verticalMagnification: 0.33
            }
        }

        component AxisTip: Node {
            id: tip
            property string axisName
            property color color
            property bool negative: false
            Model {
                visible: !tip.negative
                source: "#Cylinder"
                y: 50
                scale: Qt.vector3d(0.05, 1.0, 0.05)
                pickable: false
                materials: PrincipledMaterial { lighting: PrincipledMaterial.NoLighting; baseColor: tip.color }
            }
            Model {
                property string axisName: tip.axisName
                source: "#Sphere"
                y: 100
                scale: tip.negative ? Qt.vector3d(0.16, 0.16, 0.16) : Qt.vector3d(0.3, 0.3, 0.3)
                pickable: true
                materials: PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    baseColor: tip.negative ? Qt.darker(tip.color, 2.2) : tip.color
                }
            }
        }

        AxisTip { axisName: "+x"; color: "#e5534b"; eulerRotation.z: -90 }
        AxisTip { axisName: "+y"; color: "#6cc04a" }
        AxisTip { axisName: "+z"; color: "#4c8dff"; eulerRotation.x: 90 }
        AxisTip { axisName: "-x"; color: "#e5534b"; eulerRotation.z: 90; negative: true }
        AxisTip { axisName: "-y"; color: "#6cc04a"; eulerRotation.x: 180; negative: true }
        AxisTip { axisName: "-z"; color: "#4c8dff"; eulerRotation.x: -90; negative: true }
    }

    // Labels follow the projected tips; recomputed only when the rotation changes.
    property var labelPoints: []
    function updateLabels() {
        const tips = [Qt.vector3d(100, 0, 0), Qt.vector3d(0, 100, 0), Qt.vector3d(0, 0, 100)]
        labelPoints = tips.map(t => axisView.mapFrom3DScene(t))
    }
    onCameraRotationChanged: Qt.callLater(updateLabels)
    Component.onCompleted: Qt.callLater(updateLabels)

    Repeater {
        model: 3
        delegate: Text {
            required property int index
            readonly property var p: root.labelPoints[index]
            visible: p !== undefined
            x: (p ? p.x : 0) - width / 2
            y: (p ? p.y : 0) - height / 2
            text: ["X", "Y", "Z"][index]
            color: "#ffffff"
            font.pixelSize: 10
            font.bold: true
        }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: (m) => {
            const r = axisView.pick(m.x, m.y)
            if (r.objectHit && r.objectHit.axisName !== undefined)
                root.axisClicked(r.objectHit.axisName)
        }
    }
}
