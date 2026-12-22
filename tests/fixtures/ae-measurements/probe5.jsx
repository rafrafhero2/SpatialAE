// SpatialAe After Effects measurement script (see README.md in this folder).
// Run in AE: File > Scripts > Run Script File. Results: results5.json next to this file.
// Pass 5: keyframe sampling. Builds animated properties, then records every
// key exactly as AE reports it (time, value, interpolation, temporal ease,
// spatial tangents, flags) and valueAtTime() samples, so the SpatialAe sampler can be
// checked against AE from AE's own key data. Also records time/frame-rate
// facts and expression state. Does not quit After Effects.
(function () {
    var OUT = (new File($.fileName)).parent.fsName + "/results5.json";
    var errors = [];
    var out = {};

    function q(s) {
        return '"' + String(s).replace(/\\/g, "\\\\").replace(/"/g, '\\"').replace(/\n/g, "\\n").replace(/\r/g, "\\r").replace(/\t/g, "\\t") + '"';
    }
    function toJson(v) {
        if (v === null || v === undefined) return "null";
        if (typeof v === "number") return isFinite(v) ? String(v) : "null";
        if (typeof v === "boolean") return v ? "true" : "false";
        if (typeof v === "string") return q(v);
        if (v instanceof Array) {
            var a = [];
            for (var i = 0; i < v.length; i++) a.push(toJson(v[i]));
            return "[" + a.join(",") + "]";
        }
        var parts = [];
        for (var k in v) {
            if (v.hasOwnProperty(k)) parts.push(q(k) + ":" + toJson(v[k]));
        }
        return "{" + parts.join(",") + "}";
    }
    function arr(v) { return (v instanceof Array) ? v : [v]; }
    function interpName(t) {
        if (t === KeyframeInterpolationType.LINEAR) return "linear";
        if (t === KeyframeInterpolationType.BEZIER) return "bezier";
        if (t === KeyframeInterpolationType.HOLD) return "hold";
        return "unknown:" + t;
    }
    function easeList(e) {
        var r = [];
        for (var i = 0; i < e.length; i++) r.push({speed: e[i].speed, influence: e[i].influence});
        return r;
    }
    function isSpatial(prop) {
        return prop.propertyValueType === PropertyValueType.TwoD_SPATIAL ||
               prop.propertyValueType === PropertyValueType.ThreeD_SPATIAL;
    }
    function dumpKeys(prop) {
        var keys = [];
        for (var i = 1; i <= prop.numKeys; i++) {
            var k = {
                time: prop.keyTime(i),
                value: arr(prop.keyValue(i)),
                "in": interpName(prop.keyInInterpolationType(i)),
                out: interpName(prop.keyOutInterpolationType(i)),
                inEase: easeList(prop.keyInTemporalEase(i)),
                outEase: easeList(prop.keyOutTemporalEase(i)),
                temporalContinuous: prop.keyTemporalContinuous(i),
                temporalAutoBezier: prop.keyTemporalAutoBezier(i)
            };
            if (isSpatial(prop)) {
                k.inTangent = arr(prop.keyInSpatialTangent(i));
                k.outTangent = arr(prop.keyOutSpatialTangent(i));
                k.spatialContinuous = prop.keySpatialContinuous(i);
                k.spatialAutoBezier = prop.keySpatialAutoBezier(i);
                k.roving = prop.keyRoving(i);
            }
            keys.push(k);
        }
        return keys;
    }
    // Records keys and samples of `prop` under `name`.
    function record(name, prop, times) {
        try {
            var samples = [];
            for (var i = 0; i < times.length; i++)
                samples.push({t: times[i], v: arr(prop.valueAtTime(times[i], true))});
            out[name] = {
                matchName: prop.matchName,
                spatial: isSpatial(prop),
                dimensions: arr(prop.value).length,
                keys: dumpKeys(prop),
                samples: samples
            };
        } catch (e) {
            errors.push(name + ": " + e.toString() + " line " + e.line);
        }
    }
    function grid(from, to, n) {
        var t = [];
        for (var i = 0; i <= n; i++) t.push(from + (to - from) * i / n);
        return t;
    }
    function ease(speed, influence) { return new KeyframeEase(speed, influence); }
    function nullLayer(comp, name) {
        var l = comp.layers.addNull();
        l.name = name;
        l.threeDLayer = true;
        return l;
    }
    // Two keys on a 1D property with given interpolation and ease.
    function twoKeys(prop, t0, v0, t1, v1, out0, in1, outEase0, inEase1) {
        prop.setValueAtTime(t0, v0);
        prop.setValueAtTime(t1, v1);
        if (outEase0 || inEase1) {
            prop.setTemporalEaseAtKey(1, prop.keyInTemporalEase(1), outEase0 || prop.keyOutTemporalEase(1));
            prop.setTemporalEaseAtKey(2, inEase1 || prop.keyInTemporalEase(2), prop.keyOutTemporalEase(2));
        }
        prop.setInterpolationTypeAtKey(1, prop.keyInInterpolationType(1), out0);
        prop.setInterpolationTypeAtKey(2, in1, prop.keyOutInterpolationType(2));
    }

    if (app.project && app.project.dirty) {
        alert("SpatialAe probe: save or close the current project first. This script replaces it with a new, unsaved project.");
        return;
    }
    app.beginSuppressDialogs();
    try {
        app.newProject();
        out.aeVersion = app.version;
        var L = KeyframeInterpolationType.LINEAR, B = KeyframeInterpolationType.BEZIER, H = KeyframeInterpolationType.HOLD;
        var c = app.project.items.addComp("anim", 1920, 1080, 1.0, 10, 30);
        var T = grid(-0.5, 2.5, 60);

        // 1D: both linear.
        var a = nullLayer(c, "linear").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, L, L);
        record("linear", a, T);

        // 1D: bezier ease-in/out, zero speed.
        a = nullLayer(c, "easy").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, B, B, [ease(0, 33)], [ease(0, 75)]);
        record("easy", a, T);

        // 1D: bezier with non-zero speeds (overshoot).
        a = nullLayer(c, "overshoot").transform.zRotation;
        twoKeys(a, 0, 0, 2, 50, B, B, [ease(200, 50)], [ease(-100, 20)]);
        record("overshoot", a, T);

        // 1D: equal values, non-zero speeds (curve leaves and returns).
        a = nullLayer(c, "flatSpeed").transform.zRotation;
        twoKeys(a, 0, 10, 2, 10, B, B, [ease(60, 40)], [ease(60, 40)]);
        record("flatSpeed", a, T);

        // 1D: influences adding up to more than 100%.
        a = nullLayer(c, "bigInfluence").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, B, B, [ease(0, 90)], [ease(0, 90)]);
        record("bigInfluence", a, T);

        // Mixed: linear out of key 1, bezier into key 2.
        a = nullLayer(c, "linearToBezier").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, L, B, null, [ease(0, 80)]);
        record("linearToBezier", a, T);

        // Mixed: bezier out of key 1 (with ease), linear into key 2.
        a = nullLayer(c, "bezierToLinear").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, B, L, [ease(0, 60)], null);
        record("bezierToLinear", a, T);

        // Hold out of key 1.
        a = nullLayer(c, "holdOut").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, H, L);
        record("holdOut", a, T);

        // Hold only into key 2.
        a = nullLayer(c, "holdIn").transform.zRotation;
        twoKeys(a, 0, 0, 2, 100, L, H);
        record("holdIn", a, T);

        // Three keys, middle one bezier with non-zero speed.
        a = nullLayer(c, "threeKeys").transform.zRotation;
        a.setValueAtTime(0, 0);
        a.setValueAtTime(1, 40);
        a.setValueAtTime(2.5, -30);
        a.setInterpolationTypeAtKey(2, B, B);
        a.setTemporalEaseAtKey(2, [ease(-20, 40)], [ease(-20, 25)]);
        record("threeKeys", a, grid(-0.25, 3, 52));

        // 3D non-spatial (scale): ease per dimension.
        var s = nullLayer(c, "scale").transform.scale;
        s.setValueAtTime(0, [100, 100, 100]);
        s.setValueAtTime(2, [200, 50, 100]);
        s.setInterpolationTypeAtKey(1, B, B);
        s.setInterpolationTypeAtKey(2, B, B);
        s.setTemporalEaseAtKey(1, s.keyInTemporalEase(1), [ease(0, 33), ease(0, 80), ease(0, 10)]);
        s.setTemporalEaseAtKey(2, [ease(0, 50), ease(30, 20), ease(0, 90)], s.keyOutTemporalEase(2));
        record("scale", s, T);

        // Spatial: position along a bezier path with temporal ease.
        var p = nullLayer(c, "pathEase").transform.position;
        p.setValueAtTime(0, [100, 100, 0]);
        p.setValueAtTime(2, [500, 400, 100]);
        p.setSpatialAutoBezierAtKey(1, false);
        p.setSpatialAutoBezierAtKey(2, false);
        p.setSpatialContinuousAtKey(1, false);
        p.setSpatialContinuousAtKey(2, false);
        p.setSpatialTangentsAtKey(1, [0, 0, 0], [300, 0, 0]);
        p.setSpatialTangentsAtKey(2, [0, -250, 50], [0, 0, 0]);
        p.setInterpolationTypeAtKey(1, B, B);
        p.setInterpolationTypeAtKey(2, B, B);
        p.setTemporalEaseAtKey(1, p.keyInTemporalEase(1), [ease(0, 50)]);
        p.setTemporalEaseAtKey(2, [ease(0, 50)], p.keyOutTemporalEase(2));
        record("pathEase", p, T);

        // Spatial: straight path, linear temporal.
        p = nullLayer(c, "pathLinear").transform.position;
        p.setValueAtTime(0, [100, 100, 0]);
        p.setValueAtTime(2, [500, 400, 100]);
        p.setSpatialAutoBezierAtKey(1, false);
        p.setSpatialAutoBezierAtKey(2, false);
        p.setSpatialTangentsAtKey(1, [0, 0, 0], [0, 0, 0]);
        p.setSpatialTangentsAtKey(2, [0, 0, 0], [0, 0, 0]);
        record("pathLinear", p, T);

        // Spatial: curved path, linear temporal (constant speed along the arc?).
        p = nullLayer(c, "pathCurveLinear").transform.position;
        p.setValueAtTime(0, [100, 100, 0]);
        p.setValueAtTime(2, [500, 100, 0]);
        p.setSpatialAutoBezierAtKey(1, false);
        p.setSpatialAutoBezierAtKey(2, false);
        p.setSpatialTangentsAtKey(1, [0, 0, 0], [0, 400, 0]);
        p.setSpatialTangentsAtKey(2, [0, 400, 0], [0, 0, 0]);
        record("pathCurveLinear", p, T);

        // Spatial: three keys with AE's own auto-bezier tangents.
        p = nullLayer(c, "pathAuto").transform.position;
        p.setValueAtTime(0, [100, 100, 0]);
        p.setValueAtTime(1, [400, 300, 0]);
        p.setValueAtTime(2.5, [800, 100, 200]);
        record("pathAuto", p, grid(-0.25, 3, 52));

        // Orientation (3D, non-spatial): componentwise or slerp?
        var o = nullLayer(c, "orientation").transform.orientation;
        o.setValueAtTime(0, [0, 0, 0]);
        o.setValueAtTime(2, [0, 90, 90]);
        record("orientation", o, T);
        var o2 = nullLayer(c, "orientationWrap").transform.orientation;
        o2.setValueAtTime(0, [0, 0, 350]);
        o2.setValueAtTime(2, [0, 0, 10]);
        record("orientationWrap", o2, T);

        // Separated dimensions: X Position with bezier ease.
        var sep = nullLayer(c, "separated");
        var pos = sep.transform.position;
        pos.dimensionsSeparated = true;
        var xp = sep.transform.xPosition;
        twoKeys(xp, 0, 100, 2, 700, B, B, [ease(0, 70)], [ease(0, 30)]);
        record("separatedX", xp, T);
        var yp = sep.transform.yPosition;
        yp.setValue(250);
        out.separatedY = {value: yp.value, numKeys: yp.numKeys, matchName: yp.matchName};
        out.separatedPositionMatchName = pos.matchName;

        // Expressions: state only (SpatialAe does not evaluate them).
        var ex = nullLayer(c, "expr").transform.zRotation;
        ex.setValue(5);
        ex.expression = "value + time * 10";
        out.exprGood = {text: ex.expression, enabled: ex.expressionEnabled, error: ex.expressionError,
                        valueAt1: ex.valueAtTime(1, false), preExpressionAt1: ex.valueAtTime(1, true)};
        var bad = nullLayer(c, "exprBad").transform.zRotation;
        bad.expression = "thisDoesNotExist + 1";
        out.exprBad = {text: bad.expression, enabled: bad.expressionEnabled, error: bad.expressionError,
                       valueAt1: bad.valueAtTime(1, false)};

        // Time: NTSC frame rate and key times on frames.
        var ntsc = app.project.items.addComp("ntsc", 1920, 1080, 1.0, 10, 29.97);
        var n = nullLayer(ntsc, "n").transform.zRotation;
        n.setValueAtTime(ntsc.frameDuration * 1, 0);
        n.setValueAtTime(ntsc.frameDuration * 300, 100);
        out.ntsc = {frameRate: ntsc.frameRate, frameDuration: ntsc.frameDuration,
                    key1: n.keyTime(1), key2: n.keyTime(2),
                    displayStartTime: ntsc.displayStartTime, dropFrame: ntsc.dropFrame};
        var r2398 = app.project.items.addComp("r2398", 1920, 1080, 1.0, 10, 23.976);
        out.r2398 = {frameRate: r2398.frameRate, frameDuration: r2398.frameDuration};
        out.timecode = {
            at1001: timeToCurrentFormat(1001 / 30000 * 1800, 29.97, false),
            at1800frames: timeToCurrentFormat(1800 * 1001 / 30000, 29.97),
            at17982frames: timeToCurrentFormat(17982 * 1001 / 30000, 29.97)
        };
    } catch (e) {
        errors.push("exception: " + e.toString() + " line " + e.line);
    }
    out.errors = errors;
    var f = new File(OUT);
    f.encoding = "UTF-8";
    f.open("w");
    f.write(toJson(out));
    f.close();
    app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
    app.endSuppressDialogs(false);
})();
