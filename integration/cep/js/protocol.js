// SpatialAe CEP panel: the protocol side (docs/ipc-protocol.md, "CEP fallback").
//
// The panel plays the server role of the SpatialAe <-> After Effects protocol,
// exactly as the native Bridge does: SpatialAe sends hello and heartbeats, the
// panel answers. Only the direction of the pipe differs: SpatialAe creates
// \\.\pipe\spatialae-cep-v1-<user> and the panel connects to it.
//
// This module has no CEP or After Effects dependency, so it runs (and is
// tested) in plain Node: tests/integration/cep_protocol_test.js runs it
// against SpatialAe's C++ listening client. Methods that need After Effects are
// passed in as async handlers.

'use strict';

const PROTOCOL_NAME = 'spatialae-ae';
const PROTOCOL_VERSION = 1;
const MIN_PROTOCOL_VERSION = 1;
const MAX_FRAME_BYTES = 1024 * 1024;
const MAX_ID = 9007199254740991; // 2^53 - 1
const HANDSHAKE_TIMEOUT_MS = 3000;
const CLIENT_SILENCE_TIMEOUT_MS = 8000;
const HEARTBEAT_INTERVAL_MS = 2000;
const HOST_DISPATCH_TIMEOUT_MS = 4000;
const CLIENT_NAME = 'SpatialAe';
const SERVER_NAME = 'SpatialAe CEP Panel';

// Same rule as spatialae::ipc::win::cepPipeNameFor (PipeConnection.cpp): each
// UTF-16 unit of the user name, ASCII letters lowercased, digits and . _ -
// kept, anything else '_'.
function pipeNameFor(userName) {
    let out = '';
    for (let i = 0; i < userName.length; i++) {
        const c = userName.charCodeAt(i);
        if (c >= 0x41 && c <= 0x5a) out += String.fromCharCode(c + 0x20);
        else if ((c >= 0x61 && c <= 0x7a) || (c >= 0x30 && c <= 0x39) || c === 0x2e || c === 0x5f || c === 0x2d)
            out += String.fromCharCode(c);
        else out += '_';
    }
    return '\\\\.\\pipe\\spatialae-cep-v1-' + out;
}

// --- Framing: 4-byte little-endian length, then UTF-8 JSON -----------------

function encodeFrame(message) {
    const body = Buffer.from(JSON.stringify(message), 'utf8');
    if (body.length === 0 || body.length > MAX_FRAME_BYTES) return null;
    const head = Buffer.alloc(4);
    head.writeUInt32LE(body.length, 0);
    return Buffer.concat([head, body]);
}

class FrameDecoder {
    constructor() {
        this.buffer = Buffer.alloc(0);
        this.failed = false;
    }

    // Returns the complete frames' bodies (strings); throws on an invalid
    // length (the connection cannot be resynchronized).
    push(chunk) {
        if (this.failed) return [];
        this.buffer = this.buffer.length ? Buffer.concat([this.buffer, chunk]) : chunk;
        const frames = [];
        while (this.buffer.length >= 4) {
            const n = this.buffer.readUInt32LE(0);
            if (n === 0 || n > MAX_FRAME_BYTES) {
                this.failed = true;
                throw new Error('invalid frame length ' + n);
            }
            if (this.buffer.length < 4 + n) break;
            frames.push(this.buffer.subarray(4, 4 + n).toString('utf8'));
            this.buffer = this.buffer.subarray(4 + n);
        }
        return frames;
    }
}

// --- Fingerprints ------------------------------------------------------------

// JSON with object keys sorted: the same data gives the same text.
function canonical(v) {
    if (v === null || typeof v !== 'object') return JSON.stringify(v === undefined ? null : v);
    if (Array.isArray(v)) return '[' + v.map(canonical).join(',') + ']';
    return '{' + Object.keys(v).sort().filter((k) => v[k] !== undefined)
        .map((k) => JSON.stringify(k) + ':' + canonical(v[k])).join(',') + '}';
}

// FNV-1a 64 over the UTF-8 of canonical(v), as 16 hex digits. Fingerprints
// are compared only with others from this panel (the Bridge's hash a
// different text), so the adapter that answers ae.compState must be the one
// that answered the read (AeRouter enforces this).
function fingerprint(v) {
    const bytes = Buffer.from(canonical(v), 'utf8');
    let h = 0xcbf29ce484222325n;
    const prime = 0x100000001b3n;
    const mask = 0xffffffffffffffffn;
    for (const b of bytes) {
        h ^= BigInt(b);
        h = (h * prime) & mask;
    }
    return h.toString(16).padStart(16, '0');
}

// Adds "fp" to a comp record and each layer record (layers without
// "index": a layer moved in the stack is not a changed layer).
function withFingerprints(comp, layers) {
    if (comp) {
        delete comp.fp;
        comp.fp = fingerprint(comp);
    }
    for (const l of layers || []) {
        delete l.fp;
        const index = l.index;
        delete l.index;
        l.fp = fingerprint(l);
        l.index = index;
    }
}

// --- Errors --------------------------------------------------------------

class ProtocolError extends Error {
    constructor(code, message) {
        super(message);
        this.code = code;
    }
}

function isId(v) {
    return Number.isInteger(v) && v >= 1 && v <= MAX_ID;
}

// Checks one decoded message against the schema; returns
// {message} or {error, code, requestId}.
function validate(text) {
    let m;
    try {
        m = JSON.parse(text);
    } catch (e) {
        return {code: 'invalid_json', error: 'not JSON: ' + e.message, requestId: 0};
    }
    if (m === null || typeof m !== 'object' || Array.isArray(m))
        return {code: 'invalid_json', error: 'a message must be a JSON object', requestId: 0};
    const requestId = m.kind === 'request' && isId(m.id) ? m.id : 0;
    if (!Number.isInteger(m.v)) return {code: 'invalid_message', error: '"v" must be an integer', requestId};
    if (m.v < MIN_PROTOCOL_VERSION || m.v > PROTOCOL_VERSION)
        return {code: 'unsupported_version', error: 'protocol version ' + m.v + ' is not supported', requestId};
    if (m.kind !== 'request' && m.kind !== 'event' && m.kind !== 'response')
        return {code: 'invalid_message', error: '"kind" must be request, event or response', requestId};
    if (!isId(m.id)) return {code: 'invalid_message', error: '"id" must be an integer 1..2^53-1', requestId};
    if (m.kind !== 'response') {
        if (typeof m.method !== 'string' || m.method.length === 0)
            return {code: 'invalid_message', error: '"method" must be a string', requestId};
        if (m.params !== undefined && (m.params === null || typeof m.params !== 'object' || Array.isArray(m.params)))
            return {code: 'invalid_message', error: '"params" must be an object', requestId};
    }
    return {message: m};
}

// --- The server session over one connection ---------------------------------

// One connection to SpatialAe. `handlers` maps method names to
// async (params) => result; a thrown ProtocolError becomes that error
// response, anything else host_error.
class Session {
    constructor(socket, options) {
        this.socket = socket;
        this.options = options;
        this.decoder = new FrameDecoder();
        this.nextId = 1;
        this.lastPeerId = 0;
        this.connected = false;
        this.closed = false;
        this.onClose = null;
        this.client = null;
        socket.on('data', (chunk) => this.onData(chunk));
        socket.on('error', (e) => this.close('pipe error: ' + e.message, false));
        socket.on('close', () => this.close('SpatialAe closed the connection', false));
        this.handshakeTimer = setTimeout(() => this.close('no hello within ' + HANDSHAKE_TIMEOUT_MS + ' ms', true),
            HANDSHAKE_TIMEOUT_MS);
        this.lastReceived = Date.now();
        this.silenceTimer = setInterval(() => {
            if (Date.now() - this.lastReceived > CLIENT_SILENCE_TIMEOUT_MS)
                this.close('SpatialAe went silent', true);
        }, 1000);
    }

    log(line) {
        if (this.options.log) this.options.log(line);
    }

    send(message) {
        if (this.closed) return;
        message.v = PROTOCOL_VERSION;
        message.id = this.nextId++;
        let frame = encodeFrame(message);
        if (!frame && message.kind === 'response') {
            // Never put an oversized frame on the wire.
            frame = encodeFrame({v: PROTOCOL_VERSION, kind: 'response', id: message.id, replyTo: message.replyTo,
                error: {code: 'invalid_params', message: 'the response is larger than 1 MiB'}});
        }
        if (frame) this.socket.write(frame);
    }

    respond(request, result) {
        this.send({kind: 'response', replyTo: request.id, result});
    }

    fail(requestId, code, message) {
        this.send({kind: 'response', replyTo: requestId, error: {code, message}});
    }

    close(reason, sayGoodbye) {
        if (this.closed) return;
        if (sayGoodbye && this.connected) this.send({kind: 'event', method: 'goodbye', params: {reason}});
        this.closed = true;
        clearTimeout(this.handshakeTimer);
        clearInterval(this.silenceTimer);
        this.log('connection closed: ' + reason);
        try {
            this.socket.end();
        } catch (e) { /* already gone */ }
        if (this.onClose) this.onClose(reason);
    }

    onData(chunk) {
        let frames;
        try {
            frames = this.decoder.push(chunk);
        } catch (e) {
            this.close(e.message, false);
            return;
        }
        for (const text of frames) {
            if (this.closed) return;
            this.onFrame(text);
        }
    }

    onFrame(text) {
        this.lastReceived = Date.now();
        const v = validate(text);
        if (!v.message) {
            if (v.requestId) this.fail(v.requestId, v.code, v.error);
            if (v.code === 'invalid_json' || !v.requestId || !this.connected) this.close('invalid message: ' + v.error, false);
            return;
        }
        const m = v.message;
        if (m.id <= this.lastPeerId) {
            if (m.kind === 'request') this.fail(m.id, 'invalid_message', 'message ids must increase');
            return;
        }
        this.lastPeerId = m.id;
        if (m.kind === 'event') {
            if (m.method === 'goodbye') this.close('SpatialAe said goodbye: ' + ((m.params && m.params.reason) || ''), false);
            return;
        }
        if (m.kind === 'response') return; // the panel sends no requests
        if (m.method === 'hello') {
            if (this.connected) {
                this.fail(m.id, 'already_connected', 'hello was already answered');
                return;
            }
            this.hello(m);
            return;
        }
        if (!this.connected) {
            this.fail(m.id, 'handshake_required', 'send hello first');
            this.close('request before hello', false);
            return;
        }
        const params = m.params || {};
        if (m.method === 'ping') {
            this.respond(m, {serverTimeMs: Date.now()});
        } else if (m.method === 'test.echo') {
            this.respond(m, params);
        } else if (Object.prototype.hasOwnProperty.call(this.options.handlers, m.method)) {
            this.dispatch(m, params);
        } else {
            this.fail(m.id, 'unknown_method', 'unknown method "' + m.method + '"');
        }
    }

    hello(m) {
        const p = m.params || {};
        const reject = (code, message, reason) => {
            this.fail(m.id, code, message);
            this.close(reason, false);
        };
        if (p.protocol !== PROTOCOL_NAME)
            return reject('identity_rejected', 'expected protocol "' + PROTOCOL_NAME + '"', 'client spoke another protocol');
        const min = p.minVersion, max = p.maxVersion;
        if (!Number.isInteger(min) || !Number.isInteger(max) || min > PROTOCOL_VERSION || max < MIN_PROTOCOL_VERSION)
            return reject('unsupported_version', 'no common protocol version (panel supports ' + MIN_PROTOCOL_VERSION +
                '-' + PROTOCOL_VERSION + ')', 'no common protocol version');
        const c = p.client;
        if (!c || typeof c.name !== 'string' || typeof c.version !== 'string' || !Number.isInteger(c.pid) || c.pid < 1)
            return reject('invalid_params', 'hello needs client {"name": string, "version": string, "pid": integer}',
                'malformed hello');
        // SpatialAe created the pipe with a current-user DACL as the first
        // instance; Node cannot ask which process serves a pipe, so the name
        // is the only further check here (docs/ipc-protocol.md).
        if (c.name !== CLIENT_NAME)
            return reject('identity_rejected', 'expected client "' + CLIENT_NAME + '"', 'client rejected: ' + c.name);
        clearTimeout(this.handshakeTimer);
        this.connected = true;
        this.client = c;
        const version = Math.min(max, PROTOCOL_VERSION);
        this.respond(m, {
            protocol: PROTOCOL_NAME,
            protocolVersion: version,
            server: this.options.serverInfo,
            host: this.options.hostInfo,
            timing: {
                heartbeatIntervalMs: HEARTBEAT_INTERVAL_MS,
                serverSilenceTimeoutMs: CLIENT_SILENCE_TIMEOUT_MS,
                hostDispatchTimeoutMs: HOST_DISPATCH_TIMEOUT_MS
            },
            methods: ['ping', 'test.echo'].concat(Object.keys(this.options.handlers))
        });
        this.log('connected to ' + c.name + ' ' + c.version + ' (pid ' + c.pid + ')');
        if (this.options.onConnected) this.options.onConnected(c);
    }

    dispatch(m, params) {
        let answered = false;
        const timer = setTimeout(() => {
            // AE's main thread did not run the script in time (a render, a
            // long script). The script may still run later: reads only, and
            // its answer is dropped.
            answered = true;
            this.fail(m.id, 'host_busy', 'After Effects did not run the panel script within ' +
                HOST_DISPATCH_TIMEOUT_MS + ' ms');
        }, HOST_DISPATCH_TIMEOUT_MS);
        Promise.resolve()
            .then(() => this.options.handlers[m.method](params))
            .then((result) => {
                if (answered) return;
                answered = true;
                clearTimeout(timer);
                this.respond(m, result);
            }, (e) => {
                if (answered) return;
                answered = true;
                clearTimeout(timer);
                if (e instanceof ProtocolError) this.fail(m.id, e.code, e.message);
                else this.fail(m.id, 'host_error', String(e && e.message ? e.message : e));
            });
    }
}

// Connects to SpatialAe's pipe and reconnects whenever the connection ends
// (SpatialAe not running yet, closed, restarted). One connection at a time.
class PanelServer {
    constructor(options) {
        this.options = options; // {pipeName, serverInfo, hostInfo, handlers, net, log, onState}
        this.session = null;
        this.stopped = true;
        this.retryMs = 250;
        this.timer = null;
        this.state = 'stopped';
        this.detail = '';
    }

    setState(state, detail) {
        this.state = state;
        this.detail = detail || '';
        if (this.options.onState) this.options.onState(state, this.detail);
    }

    start() {
        if (!this.stopped) return;
        this.stopped = false;
        this.connect();
    }

    stop(reason) {
        this.stopped = true;
        clearTimeout(this.timer);
        if (this.session) this.session.close(reason || 'the panel is closing', true);
        this.session = null;
        this.setState('stopped', reason);
    }

    retry(detail) {
        if (this.stopped) return;
        this.setState('waiting', detail);
        clearTimeout(this.timer);
        this.timer = setTimeout(() => this.connect(), this.retryMs);
        this.retryMs = Math.min(this.retryMs * 2, 2000);
    }

    connect() {
        if (this.stopped || this.session) return;
        const socket = this.options.net.connect(this.options.pipeName);
        let opened = false;
        socket.once('error', (e) => {
            if (!opened) this.retry(e.code === 'ENOENT' ? 'SpatialAe is not running' : e.message);
        });
        socket.once('connect', () => {
            opened = true;
            this.retryMs = 250;
            const session = new Session(socket, {
                serverInfo: this.options.serverInfo,
                hostInfo: this.options.hostInfo,
                handlers: this.options.handlers,
                log: this.options.log,
                onConnected: (client) => this.setState('connected', client.name + ' ' + client.version)
            });
            session.onClose = (reason) => {
                if (this.session === session) this.session = null;
                this.retry(reason);
            };
            this.session = session;
            this.setState('handshaking', 'pipe open');
        });
    }
}

module.exports = {
    PROTOCOL_NAME,
    PROTOCOL_VERSION,
    SERVER_NAME,
    CLIENT_NAME,
    MAX_FRAME_BYTES,
    pipeNameFor,
    encodeFrame,
    FrameDecoder,
    canonical,
    fingerprint,
    withFingerprints,
    validate,
    ProtocolError,
    Session,
    PanelServer
};
