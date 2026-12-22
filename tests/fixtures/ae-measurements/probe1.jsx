// SpatialAe After Effects measurement script (see README.md in this folder).
// Run in AE: File > Scripts > Run Script File. Results: results1.json next to this file.
// Measures After Effects' own transform and camera math for SpatialAe.
// Creates a throwaway project, evaluates toWorld/toComp through expressions,
// writes results as JSON next to this script and closes the project without saving.
(function () {
    var OUT = (new File($.fileName)).parent.fsName + "/results1.json";
    var lines = [];
    var errors = [];

    function num(v) { return (Math.round(v * 1e9) / 1e9).toString(); }
    function arr(a) { var s = []; for (var i = 0; i < a.length; i++) s.push(num(a[i])); return "[" + s.join(",") + "]"; }
    function record(key, value) { lines.push('"' + key + '": ' + value); }

    function makeComp(name, w, h, par) {
        return app.project.items.addComp(name, w, h, par, 10, 30);
    }
    function null3d(comp, name) {
        var l = comp.layers.addNull();
        l.name = name;
        l.threeDLayer = true;
        l.transform.anchorPoint.setValue([0, 0, 0]);
        return l;
    }
    function setT(l, t) {
        if (t.a) l.transform.anchorPoint.setValue(t.a);
        if (t.p) l.transform.position.setValue(t.p);
        if (t.s) l.transform.scale.setValue(t.s);
        if (t.o) l.transform.orientation.setValue(t.o);
        if (t.rx !== undefined) l.transform.xRotation.setValue(t.rx);
        if (t.ry !== undefined) l.transform.yRotation.setValue(t.ry);
        if (t.rz !== undefined) l.transform.zRotation.setValue(t.rz);
    }
    // Evaluates a 3D-point expression on a probe layer in `comp`.
    function evalExpr(comp, key, expr) {
        var probe = comp.layers.addNull();
        probe.name = "probe_" + key;
        var fx = probe.property("ADBE Effect Parade").addProperty("ADBE Point3D Control");
        var prop = fx.property(1);
        prop.expression = expr;
        var v = prop.valueAtTime(0, false);
        if (prop.expressionError && prop.expressionError.length > 0) {
            errors.push(key + ": " + prop.expressionError);
        }
        record(key, arr(v));
        probe.remove();
    }
    // World positions of the layer origin and its unit axes (layer space).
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
        record("aeVersion", '"' + app.version + '"');

        // --- Layers: single rotations, order, full transform, parenting ----
        var c = makeComp("layers", 1920, 1080, 1.0);
        var cases = [
            ["rx90", {rx: 90}], ["ry90", {ry: 90}], ["rz90", {rz: 90}],
            ["ox90", {o: [90, 0, 0]}], ["oy90", {o: [0, 90, 0]}], ["oz90", {o: [0, 0, 90]}],
            ["rxyz", {rx: 30, ry: 40, rz: 50}],
            ["ori", {o: [10, 20, 30]}],
            ["oriRot", {o: [10, 20, 30], rx: 30, ry: 40, rz: 50}],
            ["full", {a: [10, 20, 30], p: [100, 200, 300], s: [200, 50, 150], o: [15, 25, 35], rx: -20, ry: 45, rz: 70}]
        ];
        for (var i = 0; i < cases.length; i++) {
            var l = null3d(c, cases[i][0]);
            setT(l, cases[i][1]);
            frame(c, cases[i][0], cases[i][0]);
        }
        // Parent chain: P -> C -> G
        var P = null3d(c, "P");
        setT(P, {a: [5, -5, 10], p: [960, 540, 100], s: [150, 150, 150], o: [0, 30, 0], rz: 20});
        var C = null3d(c, "C");
        C.parent = P;
        setT(C, {a: [0, 0, 0], p: [100, 0, 0], s: [100, 200, 100], rx: 40});
        var G = null3d(c, "G");
        G.parent = C;
        setT(G, {a: [1, 2, 3], p: [10, 20, -30], o: [5, 10, 15], ry: -25, s: [80, 80, 120]});
        frame(c, "C", "parentC");
        frame(c, "G", "parentG");

        // Shear: rotated child under a non-uniformly scaled parent.
        var SP = null3d(c, "SP");
        setT(SP, {p: [0, 0, 0], s: [300, 100, 100]});
        var SC = null3d(c, "SC");
        SC.parent = SP;
        setT(SC, {p: [0, 0, 0], rz: 30});
        frame(c, "SC", "shear");

        // --- Cameras: frames --------------------------------------------------
        var cc = makeComp("cameras", 1920, 1080, 1.0);
        var cam1 = cc.layers.addCamera("cam1", [960, 540]);
        cam1.autoOrient = AutoOrientType.NO_AUTO_ORIENT;
        setT(cam1, {p: [500, 300, -1000], o: [10, 20, 30], rx: 5, ry: 15, rz: 25});
        frame(cc, "cam1", "cam1");

        var cam2 = cc.layers.addCamera("cam2", [960, 540]);
        cam2.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        setT(cam2, {p: [500, 300, -1000]});
        cam2.transform.pointOfInterest.setValue([960, 540, 0]);
        frame(cc, "cam2", "cam2");

        var cam3 = cc.layers.addCamera("cam3", [960, 540]);
        cam3.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        setT(cam3, {p: [500, 300, -1000], o: [10, 20, 30], rx: 5, ry: 15, rz: 25});
        cam3.transform.pointOfInterest.setValue([960, 540, 0]);
        frame(cc, "cam3", "cam3");

        // Straight down (POI below along +Y).
        var cam4 = cc.layers.addCamera("cam4", [960, 540]);
        cam4.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        setT(cam4, {p: [960, -1000, 0]});
        cam4.transform.pointOfInterest.setValue([960, 540, 0]);
        frame(cc, "cam4", "cam4");

        // Two-node camera with a parent.
        var camP = null3d(cc, "camParent");
        setT(camP, {p: [100, 50, -200], o: [0, 0, 0], ry: 30, s: [100, 100, 100]});
        var cam5 = cc.layers.addCamera("cam5", [960, 540]);
        cam5.autoOrient = AutoOrientType.CAMERA_OR_POINT_OF_INTEREST;
        cam5.parent = camP;
        setT(cam5, {p: [400, 200, -800]});
        cam5.transform.pointOfInterest.setValue([800, 500, 100]);
        frame(cc, "cam5", "cam5");

        // --- Projection: toComp through the active camera ---------------------
        function projectionComp(name, w, h, par, zoom, camT) {
            var pc = makeComp(name, w, h, par);
            var pts = [[0, 0, 0], [100, -50, 200], [-300, 120, 500], [w, h, 0], [37, 11, -400]];
            for (var k = 0; k < pts.length; k++) {
                var n = null3d(pc, "pt" + k);
                n.transform.position.setValue(pts[k]);
            }
            var cam = pc.layers.addCamera("cam", [w / 2, h / 2]);
            cam.autoOrient = AutoOrientType.NO_AUTO_ORIENT;
            setT(cam, camT);
            cam.property("ADBE Camera Options Group").property("ADBE Camera Zoom").setValue(zoom);
            for (var k2 = 0; k2 < pts.length; k2++) {
                evalExpr(pc, name + ".pt" + k2, 'thisComp.layer("pt' + k2 + '").toComp([0,0,0])');
            }
            record(name + ".par", num(pc.pixelAspect));
        }
        var camT = {p: [700, 400, -1500], o: [5, -10, 0], rx: 3, ry: 8, rz: 12};
        projectionComp("projSquare", 1920, 1080, 1.0, 2000, camT);
        projectionComp("projD1", 720, 480, 0.9091, 1000, {p: [300, 200, -1200], o: [5, -10, 0], rx: 3, ry: 8, rz: 12});
        projectionComp("projHDV", 1440, 1080, 1.3333, 1500, {p: [600, 500, -1500], o: [5, -10, 0], rx: 3, ry: 8, rz: 12});

        // Default zoom of a new camera in a 1920-wide comp.
        var dz = makeComp("defaultZoom", 1920, 1080, 1.0);
        var dcam = dz.layers.addCamera("dcam", [960, 540]);
        record("defaultZoom1920", num(dcam.property("ADBE Camera Options Group").property("ADBE Camera Zoom").value));
        record("defaultCamPos1920", arr(dcam.transform.position.value));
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
