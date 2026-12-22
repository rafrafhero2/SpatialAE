// The CEP panel's Launch SpatialAe button, without After Effects: the real
// panel.js and launcher.js with a stand-in page, connection and spawn; then
// one real detached process.
//
//   node cep_launch_test.js <integration/cep>

'use strict';

const assert = require('assert');
const childProcess = require('child_process');
const {EventEmitter} = require('events');
const fs = require('fs');
const os = require('os');
const path = require('path');
const vm = require('vm');

if (process.argv[2] === '--parent') { // for the last test: starts one and quits
    require(process.argv[3]).launch(
        (file, args, options) => childProcess.spawn(file, ['-e', process.argv[5]], options), process.argv[4], () => {});
    return;
}

const panel = path.resolve(process.argv[2]);
const launcherFile = path.join(panel, 'js', 'launcher.js');
const {findApp} = require(launcherFile);
const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'spatialae launch \u00e9-'));

function put(file, text) {
    fs.mkdirSync(path.dirname(file), {recursive: true});
    fs.writeFileSync(file, text);
    return file;
}

function testFinding() {
    const local = path.join(temp, 'local');
    const root = path.join(temp, 'panel');
    const note = path.join(local, 'SpatialAe', 'app.json');
    const build = path.join(temp, 'my build');
    put(path.join(root, 'build-dir.txt'), '\uFEFF' + build + '\r\n');
    let r = findApp(local, root);
    assert.strictEqual(r.executable, '');
    assert.strictEqual(r.tried.length, 2);

    const debug = put(path.join(build, 'bin', 'Debug', 'SpatialAe.exe'), '');
    assert.strictEqual(findApp(local, root).executable, debug);

    // What the installer noted comes first, unless it is gone.
    const setup = path.join(temp, 'Program Files', 'SpatialAe', 'SpatialAe.exe');
    put(path.join(root, 'install-path.txt'), '\uFEFF' + setup);
    assert.strictEqual(findApp(local, root).executable, debug);
    put(setup, '');
    assert.strictEqual(findApp(local, root).executable, setup);
    fs.unlinkSync(path.join(root, 'install-path.txt'));
    const release = put(path.join(build, 'bin', 'Release', 'SpatialAe.exe'), '');
    assert.strictEqual(findApp(local, root).executable, release);

    // The one that ran last wins; when it is gone, the build.
    const installed = put(path.join(temp, 'installed', 'SpatialAe.exe'), '');
    put(note, JSON.stringify({executable: installed}));
    assert.strictEqual(findApp(local, root).executable, installed);
    fs.unlinkSync(installed);
    r = findApp(local, root);
    assert.strictEqual(r.executable, release);
    assert.strictEqual(r.tried[0], installed);
    // Damaged, or not SpatialAe.exe.
    for (const bad of ['{', 'null', '{"executable": 5}', '{"executable": "SpatialAe.exe"}',
        JSON.stringify({executable: put(path.join(temp, 'other.exe'), '')})]) {
        put(note, bad);
        assert.strictEqual(findApp(local, root).executable, release, bad);
    }
    assert.strictEqual(findApp(undefined, root).executable, release);
}

function openPanel(localAppData, root) {
    const page = {};
    for (const id of ['state', 'detail', 'stats', 'dot', 'launch', 'error'])
        page[id] = {textContent: '', className: '', disabled: false, addEventListener(name, f) { this[name] = f; }};
    // The panel is run from a copy, so that the build folder is ours.
    fs.mkdirSync(path.join(root, 'js'), {recursive: true});
    for (const f of ['panel.js', 'protocol.js', 'launcher.js'])
        fs.copyFileSync(path.join(panel, 'js', f), path.join(root, 'js', f));
    const o = {page, spawned: [], timers: []};
    class PanelServer {
        constructor(options) { o.state = options.onState; }
        start() { o.state('waiting', ''); }
        stop() {}
    }
    const load = (name) => {
        if (name === 'child_process')
            return {spawn: (file, args, options) => {
                const child = new EventEmitter();
                child.unref = () => { child.unrefed = true; };
                o.spawned.push({file, args, options, child});
                return child;
            }};
        const m = require(name);
        return path.basename(name) === 'protocol.js' ? Object.assign({}, m, {PanelServer}) : m;
    };
    const cep = {getSystemPath: () => encodeURI('file:///' + root.replace(/\\/g, '/')), getHostEnvironment: () => '{}',
        evalScript() {}};
    vm.runInNewContext(fs.readFileSync(path.join(root, 'js', 'panel.js'), 'utf8'), {
        window: {__adobe_cep__: cep, addEventListener() {}}, document: {getElementById: (id) => page[id]},
        require: load, process: {env: {LOCALAPPDATA: localAppData}, pid: 1}, console,
        setTimeout: (f) => o.timers.push(f), clearTimeout() {}
    });
    return o;
}

function testButton() {
    const local = path.join(temp, 'local2');
    const root = path.join(temp, 'panel2');
    const o = openPanel(local, root);
    const {launch, error} = o.page;
    assert.strictEqual(launch.textContent, 'Launch SpatialAe');
    assert.strictEqual(launch.disabled, false);

    // Nothing to start: says so, and can be tried again.
    launch.click();
    assert.strictEqual(o.spawned.length, 0);
    assert.ok(error.textContent.startsWith('SpatialAe.exe was not found'));
    assert.strictEqual(launch.disabled, false);

    const exe = put(path.join(temp, 'app', 'SpatialAe.exe'), '');
    put(path.join(local, 'SpatialAe', 'app.json'), JSON.stringify({executable: exe}));
    launch.click();
    launch.click(); // off while it starts
    assert.strictEqual(o.spawned.length, 1);
    const {file, options, child} = o.spawned[0];
    assert.strictEqual(file, exe);
    assert.strictEqual(options.detached, true);
    assert.strictEqual(options.stdio, 'ignore');
    assert.strictEqual(child.unrefed, true);
    assert.strictEqual(error.textContent, '');
    assert.strictEqual(launch.disabled, true);

    o.state('handshaking', '');
    assert.strictEqual(launch.disabled, true);
    o.state('connected', 'SpatialAe');
    assert.strictEqual(launch.textContent, 'Connected to SpatialAe');
    assert.strictEqual(launch.disabled, true);
    launch.click();
    assert.strictEqual(o.spawned.length, 1);

    // Closed: it can be started again, and that is no error.
    child.emit('exit', 1);
    o.state('waiting', '');
    assert.strictEqual(error.textContent, '');
    assert.strictEqual(launch.textContent, 'Launch SpatialAe');
    assert.strictEqual(launch.disabled, false);

    // Refused by Windows; quits while starting; never connects.
    launch.click();
    o.spawned[1].child.emit('error', new Error('spawn EACCES'));
    assert.ok(error.textContent.includes('spawn EACCES'));
    assert.strictEqual(launch.disabled, false);
    launch.click();
    assert.strictEqual(error.textContent, '');
    o.spawned[2].child.emit('exit', 3);
    assert.ok(error.textContent.includes('code 3'));
    launch.click();
    o.timers[o.timers.length - 1]();
    assert.ok(error.textContent.includes('not connected'));
    assert.strictEqual(launch.disabled, false);
}

// The process started outlives the one that started it.
function testDetached() {
    const mark = path.join(temp, 'alive.txt');
    const script = 'setTimeout(() => require("fs").writeFileSync(' + JSON.stringify(mark) + ', "x"), 700)';
    const parent = childProcess.spawnSync(process.execPath, [__filename, '--parent', launcherFile, process.execPath, script],
        {timeout: 10000});
    assert.strictEqual(parent.status, 0, String(parent.stderr));
    assert.ok(!fs.existsSync(mark), 'the parent waited');
    const until = Date.now() + 10000;
    while (!fs.existsSync(mark) && Date.now() < until) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 50);
    assert.ok(fs.existsSync(mark), 'it ended with its parent');
}

try {
    testFinding();
    testButton();
    testDetached();
    console.log('PASS');
} finally {
    fs.rmSync(temp, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
}
