// SpatialAe After Effects measurement script (see README.md in this folder).
// Run in AE: File > Scripts > Run Script File. Results: results4.json next to this file.
// Pass 4: two-node camera and parented spot light in a 0.9091 PAR comp,
// including toComp() projection of five points.
(function () {
    var OUT = (new File($.fileName)).parent.fsName + "/results4.json";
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
        var d1 = app.project.items.addComp("d1", 720, 480, 0.9091, 10, 30);
        record("d1.par", num(d1.pixelAspect));
        var pts = [[0, 0, 0], [100, -50, 200], [-300, 120, 500], [720, 480, 0], [37, 11, -400]];
        for (var k = 0; k < pts.length; k++) {
            var n = null3d(d1, "pt" + k);
            setAll(n, {p: pts[k]});
        }
        var cam = d1.layers.addCamera("cam", [360, 240]);
        cam.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        setAll(cam, {p: [100, 50, -800], o: [10, 20, 30], rx: 5});
        cam.transform.pointOfInterest.setValue([500, 300, 100]);
        cam.property("ADBE Camera Options Group").property("ADBE Camera Zoom").setValue(900);
        frame(d1, "cam", "parCam");
        for (var k2 = 0; k2 < pts.length; k2++) {
            evalExpr(d1, "parCam.pt" + k2, 'thisComp.layer("pt' + k2 + '").toComp([0,0,0])');
        }
        var lp = null3d(d1, "lp");
        setAll(lp, {p: [50, 20, -100], rz: 25, s: [110, 110, 110]});
        var light = d1.layers.addLight("spot", [360, 240]);
        light.lightType = LightType.SPOT;
        light.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        light.parent = lp;
        setAll(light, {p: [200, 100, -500], ry: 15});
        light.transform.pointOfInterest.setValue([300, 200, 50]);
        frame(d1, "spot", "parSpot");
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
