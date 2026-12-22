// SpatialAe After Effects measurement script (see README.md in this folder).
// Run in AE: File > Scripts > Run Script File. Results: results3.json next to this file.
// Pass 3: probe2 without the parent cases, camera-safe setters: parented
// two-node camera, look-at singularities, spot light, non-square-pixel layers.
(function () {
    var OUT = (new File($.fileName)).parent.fsName + "/results3.json";
    var lines = [];
    var errors = [];
    function num(v) { return (Math.round(v * 1e9) / 1e9).toString(); }
    function arr(a) { var s = []; for (var i = 0; i < a.length; i++) s.push(num(a[i])); return "[" + s.join(",") + "]"; }
    function record(key, value) { lines.push('"' + key + '": ' + value); }
    function null3d(comp, name) {
        var l = comp.layers.addNull();
        l.name = name;
        l.threeDLayer = true;
        return l;
    }
    // Sets EVERY transform property, so nothing compensated by parenting survives.
    function setAll(l, t) {
        var tr = l.transform;
        var hasSource = !(l instanceof CameraLayer) && !(l instanceof LightLayer);
        if (hasSource) tr.anchorPoint.setValue(t.a || [0, 0, 0]);
        tr.position.setValue(t.p || [0, 0, 0]);
        if (hasSource) tr.scale.setValue(t.s || [100, 100, 100]);
        tr.orientation.setValue(t.o || [0, 0, 0]);
        tr.xRotation.setValue(t.rx || 0);
        tr.yRotation.setValue(t.ry || 0);
        tr.zRotation.setValue(t.rz || 0);
    }
    function evalExpr(comp, key, expr) {
        var probe = comp.layers.addNull();
        var fx = probe.property("ADBE Effect Parade").addProperty("ADBE Point3D Control");
        var prop = fx.property(1);
        prop.expression = expr;
        var v = prop.valueAtTime(0, false);
        if (prop.expressionError && prop.expressionError.length > 0) errors.push(key + ": " + prop.expressionError);
        record(key, arr(v));
        probe.remove();
    }
    function frame(comp, layerName, key) {
        var L = 'thisComp.layer("' + layerName + '")';
        evalExpr(comp, key + ".o", L + ".toWorld([0,0,0])");
        evalExpr(comp, key + ".x", L + ".toWorld([1,0,0])");
        evalExpr(comp, key + ".y", L + ".toWorld([0,1,0])");
        evalExpr(comp, key + ".z", L + ".toWorld([0,0,1])");
    }

    if (app.project && app.project.dirty) {
        alert("SpatialAe probe: save or close the current project first. This script replaces it with a new, unsaved project.");
        return;
    }
    app.beginSuppressDialogs();
    try {
        app.newProject();
        var c = app.project.items.addComp("layers", 1920, 1080, 1.0, 10, 30);
        // Camera parented, explicit values.
        var camP = null3d(c, "camParent");
        var cam5 = c.layers.addCamera("cam5", [960, 540]);
        cam5.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        cam5.parent = camP;
        setAll(camP, {p: [100, 50, -200], ry: 30});
        setAll(cam5, {p: [400, 200, -800]});
        cam5.transform.pointOfInterest.setValue([800, 500, 100]);
        frame(c, "cam5", "cam5");

        // Look-at singularities and near-singular.
        function lookCam(name, eye, poi) {
            var cam = c.layers.addCamera(name, [960, 540]);
            cam.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
            setAll(cam, {p: eye});
            cam.transform.pointOfInterest.setValue(poi);
            frame(c, name, name);
        }
        lookCam("camDown", [960, -1000, 0], [960, 540, 0]);
        lookCam("camUp", [960, 2000, 0], [960, 540, 0]);
        lookCam("camNearDown", [960.001, -1000, 0], [960, 540, 0]);
        lookCam("camNearDownZ", [960, -1000, 0.001], [960, 540, 0]);
        lookCam("camBack", [960, 540, 1000], [960, 540, 0]);

        // Spot light with point of interest.
        var light = c.layers.addLight("spot", [960, 540]);
        light.lightType = LightType.SPOT;
        light.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        setAll(light, {p: [200, 100, -500], o: [10, 20, 30], rx: 5});
        light.transform.pointOfInterest.setValue([960, 540, 0]);
        frame(c, "spot", "spot");

        // Rotation inside a non-square-pixel comp.
        var d1 = app.project.items.addComp("d1", 720, 480, 0.9091, 10, 30);
        record("d1.par", num(d1.pixelAspect));
        var r1 = null3d(d1, "r1");
        setAll(r1, {p: [360, 240, 0], rz: 90});
        frame(d1, "r1", "parRz90");
        var r2 = null3d(d1, "r2");
        setAll(r2, {a: [10, 20, 30], p: [100, 200, 300], s: [200, 50, 150], o: [15, 25, 35], rx: -20, ry: 45, rz: 70});
        frame(d1, "r2", "parFull");
        var cp = null3d(d1, "cp");
        var cc = null3d(d1, "cc");
        cc.parent = cp;
        setAll(cp, {p: [300, 100, 0], rz: 30, s: [120, 120, 120]});
        setAll(cc, {p: [50, 0, 0], ry: 40});
        frame(d1, "cc", "parParent");
    } catch (e) {
        errors.push("exception: " + e.toString() + " line " + e.line);
    }
    var esc = [];
    for (var j = 0; j < errors.length; j++) esc.push('"' + errors[j].replace(/\\/g, "\\\\").replace(/"/g, '\\"') + '"');
    lines.push('"errors": [' + esc.join(",") + "]");
    var f = new File(OUT);
    f.encoding = "UTF-8";
    f.open("w");
    f.write("{\n" + lines.join(",\n") + "\n}\n");
    f.close();
    app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
    app.endSuppressDialogs(false);
})();
