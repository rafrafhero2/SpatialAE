// SpatialAe: builds compositions for testing project reading (ae.readComp).
//
// Run in After Effects: File > Scripts > Run Script File, pick this file.
// It adds two comps to the open project, in a folder "SpatialAe Read Test",
// as one undo step (Edit > Undo removes them again), and opens
// "Read Test HD" in the Composition panel. Then click Read Comp in SpatialAe.
// Nothing else in the project is changed.
//
// What the comps contain (and what SpatialAe should show):
//   Read Test HD (1920x1080, square pixels, 25 fps, current time 2 s)
//     Camera Two-Node   two-node camera (point of interest), zoom 2000 px, DoF on
//     Camera One-Node   one-node camera with orientation and rotation (below
//                       the two-node one: not the active camera)
//     Key Light         spot light aimed at its point of interest
//     Fill Light        point light
//     Rig               3D null, rotated and scaled 120 %
//       Card A          3D solid, rotated, child of Rig
//         Card A Child  3D solid, non-uniform scale, grandchild of Rig
//       Card B          3D solid, keyframed position (separated dimensions)
//     Wiggler           3D solid whose position is an expression
//     Flyer             3D solid on a keyframed path with auto-orient along
//                       path (SpatialAe reports it does not reproduce it)
//     Squash Parent     3D null with scale 300/100/100
//       Sheared         rotated child: sheared in AE, matched exactly
//     Title             2D text layer
//     Badge             2D shape layer, parented to a 2D solid
//     Hidden            3D solid with its video switch off
//     Background        2D solid, locked
//   Read Test D1 (720x480, pixel aspect 0.9091, 29.97 fps)
//     Camera            two-node camera parented to a rotated null
//     Rig, Card         parented 3D layers in non-square pixels
(function () {
    function null3d(comp, name) {
        var l = comp.layers.addNull();
        l.name = name;
        l.threeDLayer = true;
        return l;
    }
    function solid3d(comp, name, color, w, h) {
        var l = comp.layers.addSolid(color, name, w, h, comp.pixelAspect);
        l.threeDLayer = true;
        return l;
    }
    // Layers only (not cameras or lights): every transform value.
    function setLayer(l, t) {
        var tr = l.transform;
        if (t.a) tr.anchorPoint.setValue(t.a);
        if (t.p) tr.position.setValue(t.p);
        if (t.s) tr.scale.setValue(t.s);
        if (t.o) tr.orientation.setValue(t.o);
        if (t.rx !== undefined) tr.xRotation.setValue(t.rx);
        if (t.ry !== undefined) tr.yRotation.setValue(t.ry);
        if (t.rz !== undefined) tr.zRotation.setValue(t.rz);
    }

    if (!app.project) {
        alert("SpatialAe: open or create a project first.");
        return;
    }
    app.beginUndoGroup("SpatialAe read test comps");
    try {
        var folder = app.project.items.addFolder("SpatialAe Read Test");

        // --- HD comp ---------------------------------------------------------------
        var c = app.project.items.addComp("Read Test HD", 1920, 1080, 1.0, 10, 25);
        c.parentFolder = folder;
        c.bgColor = [0.08, 0.08, 0.1];

        var bg = c.layers.addSolid([0.12, 0.12, 0.14], "Background", 1920, 1080, 1.0);
        bg.locked = true;

        var hidden = solid3d(c, "Hidden", [1, 0, 1], 300, 300);
        setLayer(hidden, {p: [960, 540, 400]});
        hidden.enabled = false;

        var badgeParent = c.layers.addSolid([0.9, 0.7, 0.2], "Badge Holder", 200, 200, 1.0);
        badgeParent.transform.position.setValue([1700, 900]);
        badgeParent.transform.rotation.setValue(15);
        var badge = c.layers.addShape();
        badge.name = "Badge";
        var rect = badge.property("ADBE Root Vectors Group").addProperty("ADBE Vector Shape - Rect");
        rect.property("ADBE Vector Rect Size").setValue([120, 60]);
        badge.property("ADBE Root Vectors Group").addProperty("ADBE Vector Graphic - Fill");
        badge.parent = badgeParent;
        badge.transform.position.setValue([50, 50]);

        var title = c.layers.addText("SpatialAe read test");
        title.name = "Title";
        title.transform.position.setValue([960, 140]);

        var squash = null3d(c, "Squash Parent");
        setLayer(squash, {p: [1500, 300, 0], s: [300, 100, 100]});
        var sheared = solid3d(c, "Sheared", [0.6, 0.3, 0.9], 100, 100);
        sheared.parent = squash;
        setLayer(sheared, {p: [0, 0, 0], rz: 30, a: [50, 50, 0]});

        var flyer = solid3d(c, "Flyer", [0.9, 0.9, 0.3], 120, 80);
        flyer.transform.position.setValueAtTime(0, [200, 800, 0]);
        flyer.transform.position.setValueAtTime(4, [1700, 300, -600]);
        flyer.autoOrient = AutoOrientType.ALONG_PATH;

        var wiggler = solid3d(c, "Wiggler", [0.3, 0.9, 0.9], 150, 150);
        setLayer(wiggler, {p: [400, 300, 100]});
        wiggler.transform.position.expression = "value + [100 * Math.sin(time * 3), 50, -20 * time]";

        var rig = null3d(c, "Rig");
        setLayer(rig, {p: [960, 600, 200], s: [120, 120, 120], o: [0, 20, 0], rz: 5});

        var cardB = solid3d(c, "Card B", [0.2, 0.5, 0.9], 400, 250);
        cardB.parent = rig;
        cardB.transform.position.dimensionsSeparated = true;
        cardB.transform.xPosition.setValueAtTime(0, -100);
        cardB.transform.xPosition.setValueAtTime(5, 300);
        cardB.transform.yPosition.setValue(-150);
        cardB.transform.zPosition.setValue(150);
        cardB.transform.yRotation.setValue(-25);

        var cardA = solid3d(c, "Card A", [0.85, 0.25, 0.2], 500, 300);
        cardA.parent = rig;
        setLayer(cardA, {a: [250, 150, 0], p: [-350, 0, 0], ry: 35, rx: -10});
        var cardAChild = solid3d(c, "Card A Child", [0.95, 0.6, 0.5], 120, 120);
        cardAChild.parent = cardA;
        setLayer(cardAChild, {a: [60, 60, 0], p: [250, -80, -50], s: [150, 60, 100], o: [10, 0, 30]});

        var fill = c.layers.addLight("Fill Light", [960, 540]);
        fill.lightType = LightType.POINT;
        fill.transform.position.setValue([1500, 200, -700]);
        fill.lightOption.intensity.setValue(40);

        var key = c.layers.addLight("Key Light", [960, 540]);
        key.lightType = LightType.SPOT;
        key.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        key.transform.position.setValue([400, 100, -900]);
        key.transform.pointOfInterest.setValue([960, 600, 200]);
        key.lightOption.coneAngle.setValue(70);
        key.lightOption.color.setValue([1, 0.85, 0.7]);

        var cam1 = c.layers.addCamera("Camera One-Node", [960, 540]);
        cam1.autoOrient = AutoOrientType.NO_AUTO_ORIENT;
        cam1.transform.position.setValue([300, 400, -1800]);
        cam1.transform.orientation.setValue([5, 20, 0]);
        cam1.transform.zRotation.setValue(3);

        var cam2 = c.layers.addCamera("Camera Two-Node", [960, 540]);
        cam2.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        cam2.transform.position.setValue([1500, 250, -1900]);
        cam2.transform.pointOfInterest.setValue([960, 600, 150]);
        cam2.cameraOption.zoom.setValue(2000);
        cam2.cameraOption.depthOfField.setValue(1);
        cam2.cameraOption.focusDistance.setValue(2100);

        c.time = 2;

        // --- D1 comp (non-square pixels) ------------------------------------------
        var d = app.project.items.addComp("Read Test D1", 720, 480, 0.9091, 5, 29.97);
        d.parentFolder = folder;
        var dRig = null3d(d, "Rig");
        setLayer(dRig, {p: [300, 200, 0], rz: 30, s: [120, 120, 120]});
        var dCard = solid3d(d, "Card", [0.3, 0.8, 0.4], 200, 120);
        dCard.parent = dRig;
        setLayer(dCard, {p: [50, 0, 0], ry: 40});
        var dCamParent = null3d(d, "Camera Rig");
        setLayer(dCamParent, {p: [100, 50, -200], ry: 30});
        var dCam = d.layers.addCamera("Camera", [360, 240]);
        dCam.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        dCam.parent = dCamParent;
        dCam.transform.position.setValue([400, 200, -800]);
        dCam.transform.pointOfInterest.setValue([300, 250, 100]);
        d.time = 1;

        c.openInViewer();
    } catch (e) {
        alert("SpatialAe read test: " + e.toString() + " (line " + e.line + ")");
    } finally {
        app.endUndoGroup();
    }
})();
