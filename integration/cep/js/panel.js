// RAF 3D CEP panel: wires the protocol (protocol.js) to After Effects.
//
// Runs in the panel's mixed Node/browser context. Each request from RAF 3D
// becomes one RAF3D.handle(method, params) call in ExtendScript
// (jsx/raf3d.jsx) through CEP's own evalScript; nothing here interprets
// the project. Calls are run one at a time, in order.

/* global window, document, require, process */
'use strict';

(function () {
    const os = require('os');
    const net = require('net');
    const path = require('path');
    const cep = window.__adobe_cep__;
    // The extension folder, as CEP reports it (a file URL on Windows).
    const root = decodeURI(cep.getSystemPath('extension')).replace(/^file:\/{2,3}/, '');
    const protocol = require(path.join(root, 'js', 'protocol.js'));
    const {ProtocolError} = protocol;
    const PANEL_VERSION = '0.1.0';

    // --- The status view ---------------------------------------------------

    const stateText = document.getElementById('state');
    const detailText = document.getElementById('detail');
    const statsText = document.getElementById('stats');
    const dot = document.getElementById('dot');
    const stats = {requests: 0, errors: 0, lastMethod: '', lastMs: 0};

    function showState(state, detail) {
        const label = {
            connected: 'Connected to RAF 3D',
            handshaking: 'Connecting to RAF 3D\u2026',
            waiting: 'Waiting for RAF 3D',
            stopped: 'Stopped'
        }[state] || state;
        stateText.textContent = label;
        detailText.textContent = detail || '';
        dot.className = 'dot ' + state;
    }

    function showStats() {
        statsText.textContent = stats.requests === 0 ? '' :
            stats.requests + ' requests, ' + stats.errors + ' errors. Last: ' + stats.lastMethod + ' (' +
            stats.lastMs + ' ms in After Effects)';
    }

    // --- ExtendScript ----------------------------------------------------------

    // JSON for an ExtendScript (ES3) source literal: U+2028/9 are line
    // terminators there.
    function literal(v) {
        return JSON.stringify(v).replace(/\u2028/g, '\\u2028').replace(/\u2029/g, '\\u2029');
    }

    let chain = Promise.resolve();

    // Runs RAF3D.handle(method, params) in After Effects; one at a time.
    function host(method, params) {
        const run = () => new Promise((resolve, reject) => {
            const script = 'RAF3D.handle(' + literal(method) + ',' + literal(params || {}) + ')';
            cep.evalScript(script, (answer) => {
                let parsed;
                try {
                    parsed = JSON.parse(answer);
                } catch (e) {
                    // "EvalScript error." when the script itself did not load.
                    reject(new ProtocolError('host_error', 'the panel script did not answer: ' + String(answer).slice(0, 200)));
                    return;
                }
                if (parsed.error) reject(new ProtocolError(parsed.error.code, parsed.error.message));
                else resolve(parsed.result);
            });
        });
        const result = chain.then(run, run);
        chain = result.catch(() => undefined);
        return result;
    }

    function counted(method, f) {
        return async (params) => {
            stats.requests++;
            stats.lastMethod = method;
            try {
                const r = await f(params);
                stats.lastMs = r && typeof r.readMs === 'number' ? r.readMs : 0;
                return r;
            } catch (e) {
                stats.errors++;
                throw e;
            } finally {
                showStats();
            }
        };
    }

    // The methods RAF 3D can call (the same names and data as the Bridge's).
    const handlers = {
        'ae.getProjectInfo': counted('ae.getProjectInfo', (params) => host('ae.getProjectInfo', params)),
        'ae.readComp': counted('ae.readComp', async (params) => {
            const r = await host('ae.readComp', params);
            protocol.withFingerprints(r.comp, r.layers);
            return r;
        }),
        'ae.compState': counted('ae.compState', async (params) => {
            const r = await host('ae.compState', params);
            const layers = r.layers || [];
            protocol.withFingerprints(r.comp, layers);
            return {
                project: r.project,
                activeCompId: r.activeCompId,
                comp: r.comp ? {id: r.comp.id, name: r.comp.name, fp: r.comp.fp, layerCount: r.comp.layerCount} : null,
                layers: layers.map((l) => ({id: l.id, fp: l.fp})),
                readMs: r.readMs
            };
        }),
        'ae.getActiveCamera': counted('ae.getActiveCamera', (params) => host('ae.getActiveCamera', params))
    };

    // --- Start ------------------------------------------------------------------

    let hostEnv = {};
    try {
        hostEnv = JSON.parse(cep.getHostEnvironment());
    } catch (e) { /* shown as unknown */ }

    const server = new protocol.PanelServer({
        pipeName: protocol.pipeNameFor(os.userInfo().username),
        serverInfo: {name: protocol.SERVER_NAME, version: PANEL_VERSION, pid: process.pid},
        hostInfo: {application: 'After Effects', version: hostEnv.appVersion || 'unknown', adapter: 'cep'},
        handlers,
        net,
        log: (line) => console.log('[RAF 3D] ' + line),
        onState: showState
    });
    server.start();
    window.addEventListener('unload', () => server.stop('the panel was closed'));
}());
