// SpatialAe: builds the composition the write self-test changes (ae.applyEdits).
//
// Run in After Effects: File > Scripts > Run Script File, pick this file.
// It adds the comp "SpatialAe Write Test" to the open project, in a folder
// "SpatialAe Write Test", as one undo step, and opens it in the Composition
// panel. Then run, with After Effects still open on that comp:
//
//     SpatialAe.exe --ae-write-test --log-stderr
//
// The self-test changes only the comp named "SpatialAe Write Test" (it refuses
// to run on any other active comp). Every commit it makes is one step in
// After Effects' Edit > Undo history; delete the folder afterwards, or run
// this script again for a fresh comp.
//
// Layers (1920x1080, 25 fps, 10 s, current time 0):
//   W Static      3D solid, static transform
//   W Keyed       3D solid, Position keys at 0 s and 2 s
//   W Separated   3D solid, separated Position, X keys at 0 s and 1 s
//   W Parent      3D null, Y Rotation 30, Scale 150 %
//   W Child       3D solid, Z Rotation 20, no parent
//   W Locked      3D solid, locked
//   W Expression  3D solid, Position driven by an expression
//   W Flat        2D solid
//   W Camera      one-node camera, zoom 2666.67
//   W Light       spot light, intensity 100, cone 90
(function () {
    function solid3d(comp, name, color) {
        var l = comp.layers.addSolid(color, name, 200, 200, 1.0);
        l.threeDLayer = true;
        return l;
    }

    if (!app.project) {
        alert("SpatialAe: open or create a project first.");
        return;
    }
    app.beginUndoGroup("SpatialAe write test comp");
    try {
        var folder = app.project.items.addFolder("SpatialAe Write Test");
        var c = app.project.items.addComp("SpatialAe Write Test", 1920, 1080, 1.0, 10, 25);
        c.parentFolder = folder;
        c.bgColor = [0.08, 0.08, 0.1];

        var light = c.layers.addLight("W Light", [960, 300]);
        light.lightType = LightType.SPOT;
        light.autoOrient = AutoOrientType.NO_AUTO_ORIENT;
        light.transform.position.setValue([960, 300, -600]);

        var cam = c.layers.addCamera("W Camera", [960, 540]);
        cam.autoOrient = AutoOrientType.NO_AUTO_ORIENT;
        cam.transform.position.setValue([960, 540, -2666.67]);

        var flat = c.layers.addSolid([0.5, 0.5, 0.5], "W Flat", 200, 200, 1.0);
        flat.transform.position.setValue([200, 900]);

        var expr = solid3d(c, "W Expression", [0.6, 0.2, 0.6]);
        expr.transform.position.expression = "value + [0, 0, 10]";

        var locked = solid3d(c, "W Locked", [0.3, 0.3, 0.3]);
        locked.transform.position.setValue([1700, 900, 0]);
        locked.locked = true;

        var child = solid3d(c, "W Child", [0.2, 0.6, 0.3]);
        child.transform.position.setValue([700, 700, -100]);
        child.transform.zRotation.setValue(20);

        var parent = c.layers.addNull();
        parent.name = "W Parent";
        parent.threeDLayer = true;
        parent.transform.position.setValue([1200, 400, 200]);
        parent.transform.yRotation.setValue(30);
        parent.transform.scale.setValue([150, 150, 150]);

        var sep = solid3d(c, "W Separated", [0.2, 0.4, 0.8]);
        sep.transform.position.dimensionsSeparated = true;
        sep.transform.xPosition.setValueAtTime(0, 300);
        sep.transform.xPosition.setValueAtTime(1, 900);
        sep.transform.yPosition.setValue(300);
        sep.transform.zPosition.setValue(0);

        var keyed = solid3d(c, "W Keyed", [0.8, 0.5, 0.2]);
        keyed.transform.position.setValueAtTime(0, [400, 540, 0]);
        keyed.transform.position.setValueAtTime(2, [1500, 540, 0]);

        var st = solid3d(c, "W Static", [0.8, 0.2, 0.2]);
        st.transform.position.setValue([960, 540, 0]);

        c.time = 0;
        c.openInViewer();
    } catch (e) {
        alert("SpatialAe: building the write test comp failed: " + e.toString());
    } finally {
        app.endUndoGroup();
    }
})();
