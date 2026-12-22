// SpatialAe CEP panel: finds SpatialAe.exe and starts it on its own. Plain Node,
// so it can be tested without After Effects.
//
// Where SpatialAe.exe is, first that exists:
//   1. install-path.txt beside the panel: the installer writes the path of
//      the SpatialAe.exe it installed with this panel.
//   2. %LOCALAPPDATA%\SpatialAe\app.json, {"executable": "..."}: SpatialAe writes
//      its own path there each time it starts, wherever it is installed.
//   3. The build output, for development: build-dir.txt beside the panel
//      (written by scripts/install-cep-panel.ps1), or the repository the
//      panel is run from.

'use strict';

const fs = require('fs');
const path = require('path');

const EXECUTABLE = 'SpatialAe.exe';

function readText(file) {
    try {
        return fs.readFileSync(file, 'utf8').replace(/^\uFEFF/, '').trim();
    } catch (e) {
        return '';
    }
}

function isExecutable(file) {
    try {
        return path.isAbsolute(file) && path.basename(file).toLowerCase() === EXECUTABLE.toLowerCase() &&
            fs.statSync(file).isFile();
    } catch (e) {
        return false;
    }
}

// {executable, tried}: executable is '' when there is none.
function findApp(localAppData, panelRoot) {
    const tried = [];
    const installed = readText(path.join(panelRoot, 'install-path.txt'));
    if (installed) tried.push(path.normalize(installed));
    if (localAppData) {
        try {
            const saved = JSON.parse(readText(path.join(localAppData, 'SpatialAe', 'app.json'))).executable;
            if (typeof saved === 'string' && saved) tried.push(path.normalize(saved));
        } catch (e) { /* not written yet, or damaged: the build output */ }
    }
    const build = readText(path.join(panelRoot, 'build-dir.txt')) ||
        path.join(panelRoot, '..', '..', 'build', 'windows-msvc');
    for (const config of ['Release', 'Debug']) tried.push(path.join(build, 'bin', config, EXECUTABLE));
    return {executable: tried.find(isExecutable) || '', tried};
}

// Starts it detached: it neither blocks After Effects nor closes with it.
// onEnd(message) is called once if it cannot start or quits.
function launch(spawn, executable, onEnd) {
    let ended = false;
    const end = (message) => {
        if (!ended) onEnd(message);
        ended = true;
    };
    try {
        const child = spawn(executable, [], {cwd: path.dirname(executable), detached: true, stdio: 'ignore'});
        child.on('error', (e) => end('SpatialAe could not be started: ' + e.message));
        child.on('exit', (code) => end(code ? 'SpatialAe closed unexpectedly (code ' + code + ').' : ''));
        child.unref();
    } catch (e) {
        end('SpatialAe could not be started: ' + e.message);
    }
}

module.exports = {findApp, launch};
