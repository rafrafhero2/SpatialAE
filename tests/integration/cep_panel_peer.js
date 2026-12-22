// Test peer for tst_cepprotocol: runs the CEP panel's protocol module
// (integration/cep/js/protocol.js) in plain Node, with fake After Effects
// handlers, against SpatialAe's C++ listening client.
//
//   node cep_panel_peer.js <protocol.js> <pipe name>
//
// Prints one JSON line first: {"pipeName", "fingerprint"} for the C++ side
// to compare with its own rules. Exits 0 after SpatialAe says goodbye, 2 on a
// timeout.

'use strict';

const net = require('net');
const protocol = require(process.argv[2]);
const {ProtocolError} = protocol;

console.log(JSON.stringify({
    pipeName: protocol.pipeNameFor('Ada L.\u00f6-x_9'),
    fingerprint: protocol.fingerprint({b: [1, 2.5, 'x'], a: {d: null, c: true}}),
    canonical: protocol.canonical({b: [1, 2.5, 'x'], a: {d: null, c: true}})
}));

function layer(id, index, name, x) {
    return {
        id, index, name, sourceName: '', objectType: 'av', objectTypeCode: 0, flags: ['videoActive', 'is3D'],
        parentId: 0, inPoint: 0, duration: 10, startTime: 0, stretch: 1,
        transform: {
            anchorPoint: {streamType: '3d-spatial', value: [0, 0, 0], keys: 0, varying: false},
            position: {
                streamType: '3d-spatial', value: [x, 200, 0], keys: 2, varying: true,
                keyframes: [
                    {time: 0, value: [0, 200, 0], in: 'linear', out: 'linear', inEase: [{speed: 0, influence: 16.666667}],
                        outEase: [{speed: 0, influence: 16.666667}], flags: []},
                    {time: 1.5, value: [300, 200, 0], in: 'bezier', out: 'hold', inEase: [{speed: 0, influence: 33.33}],
                        outEase: [{speed: 0, influence: 33.33}], flags: ['temporalContinuous']}
                ]
            },
            scale: {streamType: '3d', value: [100, 100, 100], keys: 0, varying: false},
            orientation: {streamType: '3d-spatial', value: [0, 0, 0], keys: 0, varying: false},
            rotationX: {streamType: '1d', value: 0, keys: 0, varying: false},
            rotationY: {streamType: '1d', value: 0, keys: 0, varying: false},
            rotationZ: {streamType: '1d', value: 0, keys: 0, varying: false},
            opacity: {streamType: '1d', value: 100, keys: 0, varying: false}
        }
    };
}

function comp() {
    return {
        adapter: 'cep', id: 7, name: 'Caf\u00e9 \u2028 Comp', width: 1920, height: 1080, pixelAspect: 1, frameRate: 25,
        frameDuration: 0.04, duration: 10, currentTime: 0.5, displayStartTime: 0, workAreaStart: 0,
        workAreaDuration: 10, backgroundColor: [0, 0, 0, 1], layerCount: 2,
        project: {name: 'Test.aep', path: 'C:\\Projects\\Test.aep'}
    };
}

const handlers = {
    'ae.getProjectInfo': async () => ({open: true, name: 'Test.aep', path: 'C:\\Projects\\Test.aep', itemCount: 3,
        compCount: 1, activeItem: {id: 7, name: 'Comp', type: 'composition'}}),
    'ae.readComp': async (params) => {
        const r = {comp: comp(), startIndex: 0, layers: [layer(11, 0, 'One', 10), layer(12, 1, 'Two', 20)],
            nextIndex: null, readMs: 3};
        if (params.compId === 99) throw new ProtocolError('not_found', 'composition 99 does not exist');
        protocol.withFingerprints(r.comp, r.layers);
        return r;
    },
    'ae.compState': async () => {
        const c = comp();
        const layers = [layer(11, 0, 'One', 10), layer(12, 1, 'Two', 20)];
        protocol.withFingerprints(c, layers);
        return {project: c.project, activeCompId: 7, comp: {id: 7, name: c.name, fp: c.fp, layerCount: 2},
            layers: layers.map((l) => ({id: l.id, fp: l.fp})), readMs: 2};
    },
    // Never answers: the session must answer host_busy after 4 s.
    'ae.getActiveCamera': () => new Promise(() => {}),
    'ae.fails': async () => { throw new Error('boom'); }
};

const server = new protocol.PanelServer({
    pipeName: process.argv[3],
    serverInfo: {name: protocol.SERVER_NAME, version: 'test', pid: process.pid},
    hostInfo: {application: 'After Effects', version: 'test', adapter: 'cep'},
    handlers,
    net,
    log: (line) => {
        console.log('peer: ' + line);
        if (line.indexOf('said goodbye') >= 0) {
            server.stop('test finished');
            process.exit(0);
        }
    }
});
server.start();
setTimeout(() => process.exit(2), 60000);
