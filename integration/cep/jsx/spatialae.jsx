// SpatialAe CEP panel: the ExtendScript side.
//
// Reads After Effects and returns data, nothing else: no scene logic, no
// writes. Every function returns a JSON string, either a result in the same
// shape as the native SpatialAe Bridge (docs/ipc-protocol.md) or
// {"error": {"code", "message"}}. The panel (js/panel.js) calls
// SpatialAe.handle(method, params) through CEP's evalScript and forwards the
// answer to SpatialAe over the pipe; fingerprints are added there.
//
// ExtendScript is ECMAScript 3: no JSON object, no Array.prototype.indexOf.
// Docs: After Effects Scripting Guide (Layer, AVLayer, CameraLayer,
// LightLayer, Property, CompItem, Project).

(function (global) {
    "use strict";

    var MAX_LISTED_KEYS = 1000;          // as the Bridge
    var PAGE_BYTES = 384 * 1024;         // as the Bridge: a page ends after 384 KB of JSON
    var PAGE_MS = 100;                   //   or 100 ms of reading
    var MAX_LAYER_IDS = 100;
    var MAX_EXPRESSION_CHARS = 200 * 1024;

    // --- JSON -------------------------------------------------------------

    function quote(s) {
        var out = '"';
        for (var i = 0; i < s.length; i++) {
            var c = s.charAt(i);
            var code = s.charCodeAt(i);
            if (c === '"') out += '\\"';
            else if (c === '\\') out += '\\\\';
            else if (code < 0x20 || code === 0x2028 || code === 0x2029 || code === 0x7f) {
                var h = code.toString(16);
                out += '\\u' + '0000'.substring(h.length) + h;
            } else out += c;
        }
        return out + '"';
    }

    function stringify(v) {
        if (v === null || v === undefined) return 'null';
        var t = typeof v;
        if (t === 'boolean') return v ? 'true' : 'false';
        if (t === 'number') return isFinite(v) ? String(v) : 'null';
        if (t === 'string') return quote(v);
        if (isArray(v)) {
            var a = [];
            for (var i = 0; i < v.length; i++) a.push(stringify(v[i]));
            return '[' + a.join(',') + ']';
        }
        var parts = [];
        for (var k in v) {
            if (v.hasOwnProperty(k) && v[k] !== undefined) parts.push(quote(k) + ':' + stringify(v[k]));
        }
        return '{' + parts.join(',') + '}';
    }

    function isArray(v) {
        return Object.prototype.toString.call(v) === '[object Array]';
    }

    function Failure(code, message) {
        this.code = code;
        this.message = message;
    }

    // --- Values -------------------------------------------------------------

    function streamTypeName(p) {
        switch (p.propertyValueType) {
        case PropertyValueType.ThreeD_SPATIAL: return '3d-spatial';
        case PropertyValueType.ThreeD: return '3d';
        case PropertyValueType.TwoD_SPATIAL: return '2d-spatial';
        case PropertyValueType.TwoD: return '2d';
        case PropertyValueType.OneD: return '1d';
        case PropertyValueType.COLOR: return 'color';
        case PropertyValueType.CUSTOM_VALUE: return 'arbitrary';
        case PropertyValueType.MARKER: return 'marker';
        case PropertyValueType.LAYER_INDEX: return 'layer-id';
        case PropertyValueType.MASK_INDEX: return 'mask-id';
        case PropertyValueType.SHAPE: return 'mask';
        case PropertyValueType.TEXT_DOCUMENT: return 'text';
        case PropertyValueType.NO_VALUE: return 'none';
        }
        return 'other';
    }

    // Numbers as the Bridge sends them: a number for 1-D, else an array.
    function numbers(v) {
        if (isArray(v)) {
            var a = [];
            for (var i = 0; i < v.length; i++) a.push(Number(v[i]));
            return a;
        }
        if (typeof v === 'boolean') return v ? 1 : 0;
        return Number(v);
    }

    function interpolationName(t) {
        if (t === KeyframeInterpolationType.LINEAR) return 'linear';
        if (t === KeyframeInterpolationType.BEZIER) return 'bezier';
        if (t === KeyframeInterpolationType.HOLD) return 'hold';
        return 'other';
    }

    function eases(list) {
        var out = [];
        for (var i = 0; i < list.length; i++) out.push({speed: list[i].speed, influence: list[i].influence});
        return out;
    }

    // Keyframe times are seconds only: ExtendScript has no exact A_Time.
    function keyframes(p, notes, path) {
        var out = [];
        var n = p.numKeys;
        try {
            for (var k = 1; k <= n && out.length < MAX_LISTED_KEYS; k++) {
                var flags = [];
                if (p.keyTemporalContinuous(k)) flags.push('temporalContinuous');
                if (p.keyTemporalAutoBezier(k)) flags.push('temporalAutoBezier');
                if (p.isSpatial) {
                    if (p.keySpatialContinuous(k)) flags.push('spatialContinuous');
                    if (p.keySpatialAutoBezier(k)) flags.push('spatialAutoBezier');
                    if (p.keyRoving(k)) flags.push('roving');
                }
                out.push({
                    time: p.keyTime(k),
                    value: numbers(p.keyValue(k)),
                    'in': interpolationName(p.keyInInterpolationType(k)),
                    out: interpolationName(p.keyOutInterpolationType(k)),
                    inEase: eases(p.keyInTemporalEase(k)),
                    outEase: eases(p.keyOutTemporalEase(k)),
                    flags: flags
                });
            }
        } catch (e) {
            notes.push(path + ' keyframes: ' + e.toString());
        }
        return {list: out, truncated: n > MAX_LISTED_KEYS};
    }

    function expressionOf(p) {
        if (!p.canSetExpression || p.expression === '') return null;
        var text = p.expression;
        var e = {text: text, enabled: p.expressionEnabled};
        if (text.length > MAX_EXPRESSION_CHARS) {
            e.text = text.substring(0, MAX_EXPRESSION_CHARS);
            e.truncated = true;
        }
        return e;
    }

    // One property, as the Bridge's: {"streamType", "value", "keys",
    // "varying", "expression"?, "preExpressionValue"?, "separated"?,
    // "dimensions"?, "keyframes"?}.
    function property(p, time, notes, path, listKeys) {
        var r = {streamType: streamTypeName(p), value: numbers(p.valueAtTime(time, false)), varying: p.isTimeVarying};
        var keys = p.numKeys;
        if (listKeys && keys > 0) {
            var kf = keyframes(p, notes, path);
            r.keyframes = kf.list;
            if (kf.truncated) r.keyframesTruncated = true;
        }
        var e = expressionOf(p);
        if (e) {
            if (e.enabled) r.preExpressionValue = numbers(p.valueAtTime(time, true));
            r.expression = e;
        }
        if (p.isSeparationLeader) {
            r.separated = p.dimensionsSeparated;
            if (p.dimensionsSeparated) {
                var dims = [];
                var count = isArray(p.value) ? p.value.length : 1;
                for (var d = 0; d < count; d++) {
                    var f = p.getSeparationFollower(d);
                    var fj = {streamType: streamTypeName(f), value: numbers(f.valueAtTime(time, false)), keys: f.numKeys};
                    keys += f.numKeys;
                    if (listKeys && f.numKeys > 0) {
                        var fk = keyframes(f, notes, path + '.dimensions[' + d + ']');
                        fj.keyframes = fk.list;
                        if (fk.truncated) fj.keyframesTruncated = true;
                    }
                    var fe = expressionOf(f);
                    if (fe) fj.expression = fe;
                    dims.push(fj);
                }
                r.dimensions = dims;
            }
        }
        r.keys = keys;
        return r;
    }

    // Finds a child property by match name (several spellings across AE
    // versions are tried).
    function child(group, matchNames) {
        if (!group) return null;
        for (var i = 0; i < matchNames.length; i++) {
            try {
                var p = group.property(matchNames[i]);
                if (p) return p;
            } catch (e) { /* not this one */ }
        }
        return null;
    }

    function readGroup(layer, groupMatchName, props, time, notes, path, listKeys) {
        var group = layer.property(groupMatchName);
        var out = {};
        for (var i = 0; i < props.length; i++) {
            var p = child(group, props[i][1]);
            if (!p) continue; // the layer has no such property: absent, as the Bridge
            try {
                out[props[i][0]] = property(p, time, notes, path + '.' + props[i][0], listKeys);
            } catch (e) {
                notes.push(path + '.' + props[i][0] + ': ' + e.toString());
            }
        }
        return out;
    }

    var TRANSFORM = [
        ['anchorPoint', ['ADBE Anchor Point']],
        ['position', ['ADBE Position']],
        ['scale', ['ADBE Scale']],
        ['orientation', ['ADBE Orientation']],
        ['rotationX', ['ADBE Rotate X']],
        ['rotationY', ['ADBE Rotate Y']],
        ['rotationZ', ['ADBE Rotate Z']],
        ['opacity', ['ADBE Opacity']]
    ];
    var CAMERA = [
        ['zoom', ['ADBE Camera Zoom']],
        ['depthOfField', ['ADBE Camera Depth of Field']],
        ['focusDistance', ['ADBE Camera Focus Distance']],
        ['aperture', ['ADBE Camera Aperture']],
        ['blurLevel', ['ADBE Camera Blur Level']]
    ];
    var LIGHT = [
        ['intensity', ['ADBE Light Intensity']],
        ['color', ['ADBE Light Color']],
        ['coneAngle', ['ADBE Light Cone Angle']],
        ['coneFeather', ['ADBE Light Cone Feather 2', 'ADBE Light Cone Feather']],
        ['castsShadows', ['ADBE Casts Shadows', 'ADBE Light Casts Shadows']],
        ['shadowDarkness', ['ADBE Light Shadow Darkness']],
        ['shadowDiffusion', ['ADBE Light Shadow Diffusion']],
        ['falloffType', ['ADBE Light Falloff Type']],
        ['falloffStart', ['ADBE Light Falloff Start', 'ADBE Light Falloff Radius']],
        ['falloffDistance', ['ADBE Light Falloff Distance']]
    ];

    // --- Layers -------------------------------------------------------------

    function objectType(layer) {
        if (layer instanceof CameraLayer) return ['camera', 2];
        if (layer instanceof LightLayer) return ['light', 1];
        if (layer instanceof TextLayer) return ['text', 3];
        if (layer instanceof ShapeLayer) return ['shape', 4];
        if (typeof ThreeDModelLayer !== 'undefined' && layer instanceof ThreeDModelLayer) return ['3d-model', 5];
        if (layer instanceof AVLayer) return ['av', 0];
        return ['unknown', -1];
    }

    function lightTypeName(t) {
        if (t === LightType.PARALLEL) return 'parallel';
        if (t === LightType.SPOT) return 'spot';
        if (t === LightType.POINT) return 'point';
        if (t === LightType.AMBIENT) return 'ambient';
        if (typeof LightType.ENVIRONMENT !== 'undefined' && t === LightType.ENVIRONMENT) return 'environment';
        return 'unknown';
    }

    function qualityCode(q) {
        if (q === LayerQuality.WIREFRAME) return 0;
        if (q === LayerQuality.DRAFT) return 1;
        if (q === LayerQuality.BEST) return 2;
        return -1;
    }

    function has(obj, name) {
        try {
            return obj[name] !== undefined;
        } catch (e) {
            return false;
        }
    }

    // AEGP_LayerFlags by name, as far as scripting exposes them.
    function flags(layer, type) {
        var f = [];
        var camOrLight = type === 'camera' || type === 'light';
        if (layer.enabled) f.push('videoActive');
        if (has(layer, 'audioEnabled') && layer.audioEnabled) f.push('audioActive');
        if (has(layer, 'effectsActive') && layer.effectsActive) f.push('effectsActive');
        if (has(layer, 'motionBlur') && layer.motionBlur) f.push('motionBlur');
        if (has(layer, 'frameBlendingType') && layer.frameBlendingType !== FrameBlendingType.NO_FRAME_BLEND)
            f.push('frameBlending');
        if (layer.locked) f.push('locked');
        if (layer.shy) f.push('shy');
        if (has(layer, 'collapseTransformation') && layer.collapseTransformation) f.push('collapse');
        if (layer.autoOrient === AutoOrientType.ALONG_PATH) f.push('autoOrientAlongPath');
        if (has(layer, 'adjustmentLayer') && layer.adjustmentLayer) f.push('adjustment');
        if (has(layer, 'timeRemapEnabled') && layer.timeRemapEnabled) f.push('timeRemapping');
        if (camOrLight || (has(layer, 'threeDLayer') && layer.threeDLayer)) f.push('is3D');
        if (layer.autoOrient === AutoOrientType.CAMERA_OR_POINT_OF_INTEREST)
            f.push(camOrLight ? 'lookAtPointOfInterest' : 'lookAtCamera');
        if (layer.solo) f.push('solo');
        if (layer.nullLayer) f.push('null');
        if (has(layer, 'guideLayer') && layer.guideLayer) f.push('guide');
        if (has(layer, 'environmentLayer') && layer.environmentLayer) f.push('environment');
        return f;
    }

    function sourceRecord(item) {
        var kind = 'other';
        var s = {id: item.id, name: item.name};
        if (item instanceof CompItem) {
            kind = 'composition';
        } else if (item instanceof FootageItem) {
            kind = 'footage';
            if (item.mainSource instanceof SolidSource) {
                kind = 'solid';
                var c = item.mainSource.color;
                s.color = [c[0], c[1], c[2], 1];
            } else if (item.mainSource instanceof PlaceholderSource) {
                kind = 'placeholder';
            }
        }
        if (has(item, 'width')) {
            s.width = item.width;
            s.height = item.height;
        }
        s.missing = (item instanceof FootageItem) ? !!item.footageMissing : false;
        s.kind = kind;
        return s;
    }

    function count(layer, matchName) {
        try {
            var g = layer.property(matchName);
            return g ? g.numProperties : 0;
        } catch (e) {
            return 0;
        }
    }

    // One layer, as the Bridge's record (without "fp": the panel adds it,
    // and without "toWorld", "bounds", "flagBits", "transferMode",
    // "samplingQuality", which scripting does not give).
    function readLayer(comp, index, time) {
        var layer = comp.layer(index + 1);
        var notes = [];
        var t = objectType(layer);
        var L = {
            id: layer.id,
            name: layer.isNameSet ? layer.name : '',
            sourceName: layer.source ? layer.source.name : '',
            objectType: t[0],
            objectTypeCode: t[1],
            flags: flags(layer, t[0]),
            parentId: layer.parent ? layer.parent.id : 0,
            inPoint: layer.inPoint,
            duration: layer.outPoint - layer.inPoint,
            startTime: layer.startTime,
            stretch: layer.stretch / 100,
            label: layer.label,
            effectCount: count(layer, 'ADBE Effect Parade'),
            maskCount: count(layer, 'ADBE Mask Parade')
        };
        if (has(layer, 'quality')) L.quality = qualityCode(layer.quality);
        if (layer.source) L.source = sourceRecord(layer.source);
        L.transform = readGroup(layer, 'ADBE Transform Group', TRANSFORM, time, notes, 'transform', true);
        if (t[0] === 'camera') {
            L.camera = readGroup(layer, 'ADBE Camera Options Group', CAMERA, time, notes, 'camera', false);
        } else if (t[0] === 'light') {
            L.light = readGroup(layer, 'ADBE Light Options Group', LIGHT, time, notes, 'light', false);
            L.light.lightType = lightTypeName(layer.lightType);
            // The layer an environment light takes its image from.
            if (L.light.lightType === 'environment' && has(layer, 'lightSource') && layer.lightSource)
                L.light.sourceLayerId = layer.lightSource.id;
        }
        if (notes.length > 0) L.readErrors = notes;
        L.index = index;
        return L;
    }

    // --- Project and comps --------------------------------------------------

    function projectIdentity() {
        var f = app.project.file;
        return {name: f ? File.decode(f.name) : 'Untitled Project.aep', path: f ? f.fsName : ''};
    }

    function findComp(compId) {
        if (!compId) {
            var a = app.project.activeItem;
            if (a instanceof CompItem) return a;
            throw new Failure('not_found', 'no active composition');
        }
        var item = app.project.itemByID(compId);
        if (item instanceof CompItem) return item;
        throw new Failure('not_found', 'composition ' + compId + ' does not exist');
    }

    function compRecord(comp) {
        var bg = comp.bgColor;
        return {
            adapter: 'cep',
            id: comp.id,
            name: comp.name,
            width: comp.width,
            height: comp.height,
            pixelAspect: comp.pixelAspect,
            frameRate: comp.frameRate,
            frameDuration: comp.frameDuration,
            duration: comp.duration,
            currentTime: comp.time,
            displayStartTime: comp.displayStartTime,
            workAreaStart: comp.workAreaStart,
            workAreaDuration: comp.workAreaDuration,
            backgroundColor: [bg[0], bg[1], bg[2], 1],
            layerCount: comp.numLayers,
            project: projectIdentity()
        };
    }

    function now() {
        return new Date().getTime();
    }

    function integerParam(params, name, min) {
        var v = params[name];
        if (v === undefined || v === null) return undefined;
        if (typeof v !== 'number' || v !== Math.floor(v) || v < min || v > 2147483647)
            throw new Failure('invalid_params', name + ' must be an integer >= ' + min);
        return v;
    }

    function readComp(params) {
        var began = now();
        var compId = integerParam(params, 'compId', 0) || 0;
        var startIndex = integerParam(params, 'startIndex', 0);
        var ids = params.layerIds;
        if (ids !== undefined && ids !== null) {
            if (!isArray(ids) || ids.length > MAX_LAYER_IDS)
                throw new Failure('invalid_params', 'layerIds must be an array of at most ' + MAX_LAYER_IDS + ' layer ids');
            if (startIndex !== undefined)
                throw new Failure('invalid_params', 'layerIds and startIndex cannot be combined');
            var seen = {};
            for (var i = 0; i < ids.length; i++) {
                if (typeof ids[i] !== 'number' || ids[i] !== Math.floor(ids[i]) || ids[i] < 1 || seen[ids[i]])
                    throw new Failure('invalid_params', 'layerIds must be unique integers >= 1');
                seen[ids[i]] = true;
            }
        }
        var comp = findComp(compId);
        var time = comp.time;
        var layers = [];
        var result = {comp: compRecord(comp), layers: layers, nextIndex: null};
        if (ids !== undefined && ids !== null) {
            var wanted = {};
            for (var w = 0; w < ids.length; w++) wanted[ids[w]] = true;
            for (var j = 1; j <= comp.numLayers; j++) {
                var id = comp.layer(j).id;
                if (wanted[id]) {
                    layers.push(readLayer(comp, j - 1, time));
                    delete wanted[id];
                }
            }
            var missing = [];
            for (var m = 0; m < ids.length; m++) if (wanted[ids[m]]) missing.push(ids[m]);
            result.missingIds = missing;
        } else {
            var start = startIndex || 0;
            result.startIndex = start;
            var bytes = 0;
            for (var n = start; n < comp.numLayers; n++) {
                if (n > start && (bytes >= PAGE_BYTES || now() - began >= PAGE_MS)) {
                    result.nextIndex = n;
                    break;
                }
                var L = readLayer(comp, n, time);
                bytes += stringify(L).length;
                layers.push(L);
            }
        }
        result.readMs = now() - began;
        return result;
    }

    // Every layer in full: the panel fingerprints them (ae.compState).
    function compState(params) {
        var began = now();
        var compId = integerParam(params, 'compId', 0) || 0;
        var active = app.project.activeItem;
        var result = {
            project: projectIdentity(),
            activeCompId: (active instanceof CompItem) ? active.id : null,
            comp: null,
            layers: []
        };
        var comp = null;
        try {
            comp = findComp(compId);
        } catch (e) {
            if (!(e instanceof Failure)) throw e;
        }
        if (comp) {
            result.comp = compRecord(comp);
            for (var i = 0; i < comp.numLayers; i++) result.layers.push(readLayer(comp, i, comp.time));
        }
        result.readMs = now() - began;
        return result;
    }

    function projectInfo() {
        var p = app.project;
        var comps = 0;
        for (var i = 1; i <= p.numItems; i++) if (p.item(i) instanceof CompItem) comps++;
        // The Bridge counts the root folder as an item (AEGP_GetFirstProjItem
        // starts there; measured: one more than numItems).
        var r = {open: true, name: projectIdentity().name, path: projectIdentity().path, itemCount: p.numItems + 1,
                 compCount: comps};
        if (has(p, 'dirty')) r.dirty = !!p.dirty;
        var a = p.activeItem;
        if (!a) {
            r.activeItem = null;
        } else {
            var type = 'other';
            if (a instanceof CompItem) type = 'composition';
            else if (a instanceof FolderItem) type = 'folder';
            else if (a instanceof FootageItem) type = 'footage';
            var item = {name: a.name, id: a.id, type: type};
            if (a instanceof CompItem) {
                item.width = a.width;
                item.height = a.height;
                item.frameRate = a.frameRate;
                item.durationSeconds = a.duration;
                item.layerCount = a.numLayers;
            }
            r.activeItem = item;
        }
        return r;
    }

    // AE's own answer: the front-most enabled camera at the comp's current
    // time (CompItem.activeCamera). The AEGP API has no equivalent outside
    // rendering.
    function activeCamera(params) {
        var comp = findComp(integerParam(params, 'compId', 0) || 0);
        var cam = comp.activeCamera;
        var r = {compId: comp.id, layerId: 0, time: comp.time};
        if (!cam) return r;
        // Measured in AE 26.3: in a comp without camera layers activeCamera
        // is not null but a camera that is not one of the comp's layers
        // (AE's default camera, id 3 there). Only a camera layer of this
        // comp is taken; anything else is reported, not used.
        var inComp = false;
        for (var i = 1; i <= comp.numLayers && !inComp; i++) inComp = comp.layer(i).id === cam.id;
        if (inComp && cam instanceof CameraLayer) r.layerId = cam.id;
        else r.notCamera = {id: cam.id, name: cam.name, type: objectType(cam)[0], inComp: inComp};
        return r;
    }

    var METHODS = {
        'ae.getProjectInfo': projectInfo,
        'ae.readComp': readComp,
        'ae.compState': compState,
        'ae.getActiveCamera': activeCamera
    };

    global.SpatialAe = {
        version: '1',
        handle: function (method, params) {
            try {
                var f = METHODS[method];
                if (!f) throw new Failure('unknown_method', 'unknown method "' + method + '"');
                return stringify({result: f(params || {})});
            } catch (e) {
                if (e instanceof Failure) return stringify({error: {code: e.code, message: e.message}});
                return stringify({error: {code: 'host_error', message: 'ExtendScript: ' + e.toString() +
                    (e.line ? ' (line ' + e.line + ')' : '')}});
            }
        }
    };
}($.global));
