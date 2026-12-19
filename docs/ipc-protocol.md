# RAF 3D ↔ After Effects protocol (version 1)

```text
RAF3D.exe                          AfterFX.exe
┌────────────────────┐             ┌──────────────────────────────────────┐
│ UI thread          │             │ main thread                          │
│  AeLink (Qt)       │             │  idle hook: answers host requests    │
│    ▲ queued        │             │    ▲ AEGP_CauseIdleRoutinesToBeCalled│
│ I/O thread         │  named pipe │ I/O thread                           │
│  PipeClient ───────┼─────────────┼── PipeServer (RAF3D_Bridge.aex)      │
│  ClientSession     │             │   ServerSession                      │
└────────────────────┘             └──────────────────────────────────────┘
```

Code:

| Folder | Library | Contents | Depends on |
| --- | --- | --- | --- |
| `integration/protocol` | `raf3d_protocol` | JSON, message schema, framing, session state machines | standard C++ only |
| `integration/transport` | `raf3d_pipe` | Windows named-pipe client and server | protocol, Win32 |
| `integration/native` | `raf3d_ae_link` | `AeLink`, the application's Qt-facing link | transport, Qt Core |
| `plugins/after-effects/src/Bridge.cpp` | `RAF3D_Bridge.aex` | the AEGP that serves the pipe | transport, AE SDK |

The protocol and session code know nothing about pipes; the sessions are
driven with explicit time values, so they are unit-tested without I/O
(`tst_ipcprotocol`). The pipe code is tested end to end inside one process
(`tst_ipcpipe`). Scene logic in `core/` does not see any of this yet.

## Transport

- **Pipe:** `\\.\pipe\raf3d-ae-v1-s<session>`, where `<session>` is the
  Windows logon session id. Pipe names are machine-wide, so two signed-in
  users must not share one.
- **One client at a time.** A second RAF 3D gets `ERROR_PIPE_BUSY` and reports
  that After Effects is already connected to another RAF 3D window.
- **Byte mode, overlapped I/O** on both ends. Reads and writes are independent,
  so a peer that is sending never stops this side from reading.
- **Access control:**
  - The server creates the pipe with `FILE_FLAG_FIRST_PIPE_INSTANCE`, so it
    fails instead of joining a pipe someone else created.
  - `PIPE_REJECT_REMOTE_CLIENTS`: no network access.
  - A protected DACL grants access to the current user only.
  - The client opens it with `SECURITY_IDENTIFICATION`: the server can
    identify it but never act as it.

## Framing

Each message is one frame: a 4-byte little-endian length, then that many
bytes of UTF-8 JSON (one object).

- Length 0 or more than 1 MiB (`kMaxFrameBytes`) cannot be resynchronized: the
  receiver closes the connection.
- JSON is parsed strictly (RFC 8259):
  - invalid UTF-8, unpaired surrogates and duplicate keys are rejected;
  - nesting is limited to 32 levels and a frame to 250,000 values;
  - a string may use the whole frame.
- A sender never puts an oversized frame on the wire:
  - an oversized request fails locally with `invalid_params`;
  - an oversized response is replaced by an `invalid_params` error response.

## Messages

| Field | Request | Event | Response |
| --- | --- | --- | --- |
| `v` | protocol version (integer) | ✓ | ✓ |
| `kind` | `"request"` | `"event"` | `"response"` |
| `id` | ✓ | ✓ | ✓ |
| `method` | ✓ | ✓ | — |
| `params` | object (optional, default `{}`) | object | — |
| `replyTo` | — | — | id of the request |
| `result` / `error` | — | — | exactly one: an object, or `{"code", "message"}` |

- **`id`:** each side numbers its own messages 1, 2, 3, … per connection, as
  integers up to 2^53 − 1. The server refuses a request whose id is not
  higher than the previous one.
- **Responses** may arrive in any order. Clients match them by `replyTo`.
- **Malformed messages:**
  - A malformed request whose `id` can still be read is answered with an
    `invalid_message` (or `unsupported_version`) error, and the connection
    stays open.
  - A frame that is not a JSON object, or any malformed message before the
    handshake, closes the connection.

### Error codes

| Code | Meaning |
| --- | --- |
| `invalid_frame`, `invalid_json`, `invalid_message` | the peer does not follow this document |
| `unsupported_version` | no common protocol version |
| `handshake_required` | a request before `hello` (the connection is closed) |
| `already_connected` | a second `hello` |
| `identity_rejected` | wrong protocol name, executable, pid or application name |
| `unknown_method`, `invalid_params` | as named |
| `host_busy` | After Effects' main thread did not reach the request within 4 s |
| `host_error` | an After Effects API call failed; the message names it and its `A_Err` |
| `not_found` | the requested item does not exist: no active composition, or a comp id that is gone |
| `shutting_down` | reserved |
| `timeout`, `disconnected` | local only, never sent: no response in time / connection lost |

## Methods

| Method | Kind | Answered on | Result |
| --- | --- | --- | --- |
| `hello` | request, first message | server I/O thread | see Handshake |
| `ping` | request | server I/O thread | `{"serverTimeMs"}` |
| `test.echo` | request | server I/O thread | the params, unchanged |
| `test.hostEcho` | request | **AE main thread** | `{"params", "mainThread": true}` |
| `ae.getProjectInfo` | request | **AE main thread** | `{"open", "name", "path", "dirty", "itemCount", "compCount", "activeItem"}` |
| `ae.readComp` | request | **AE main thread** | one page of a composition and its layers; see below |
| `goodbye` | event, either side | — | `{"reason"}`; the sender then closes |

Both `ae.*` methods are read-only. Version 1 changes nothing in the project.

### `ae.readComp`

Params: `{"compId"?, "startIndex"?}`. `compId` 0 or absent means the active
composition (the active item, when it is a comp); `startIndex` is the first
layer to send (0-based, default 0).

Result: `{"comp", "startIndex", "layers", "nextIndex", "readMs"}`.
`nextIndex` is null on the last page; otherwise the client asks again with
`compId` set to `comp.id`, so the read stays on the same comp when the user
activates another one in between. A page ends after 384 KB of JSON or 100 ms of
reading (at least one layer each), so one request never holds AE's main
thread for long. Pages are separate idle-hook calls: the user can edit the comp
between them. The client (`AeCompReader`) restarts the read when the layer
count changes, at most 3 times; the parser (`AeCompSnapshot`) rejects
duplicate ids, gaps and parents outside the comp. Errors: `not_found` (no
active comp, or the comp is gone), `invalid_params`, `host_error`, `host_busy`.

Everything is read at the comp's **current time**. Values are AE's, in AE units
and axes, converted to RAF 3D only in `core/Sync/AeSceneImport`.

`comp`: `id`, `name`, `width`, `height`, `pixelAspect`, `frameRate`,
`frameDuration`, `duration`, `currentTime`, `displayStartTime`,
`workAreaStart`, `workAreaDuration`, `backgroundColor` `[r,g,b,a]`, `flagBits`,
`defaultCameraDistance` (AE's default camera zoom for this comp), `layerCount`.

Each layer:

| Field | Contents |
| --- | --- |
| `index`, `id` | stack position (0 = top) and `AEGP_LayerIDVal`, stable for the layer's life |
| `name`, `sourceName` | `name` is empty when the layer shows its source name |
| `objectType`, `objectTypeCode` | `av`, `camera`, `light`, `text`, `shape`, `3d-model`, `parametric-mesh`, `unknown`; and the SDK value |
| `flags`, `flagBits` | `AEGP_LayerFlags` by name (`videoActive`, `locked`, `is3D`, `null`, `lookAtPointOfInterest`, `autoOrientAlongPath`, ...); unknown bits as `0x...` |
| `parentId` | 0 = no parent |
| `inPoint`, `duration`, `startTime`, `stretch` | comp seconds |
| `quality`, `samplingQuality`, `label`, `transferMode` | kept, not used yet |
| `source` | `{id, name, kind, width, height, missing, color?}`; `kind` is `composition`, `footage`, `solid`, `placeholder` or `other` |
| `bounds` | masked content bounds `[left, top, right, bottom]` in layer pixels (not for cameras and lights) |
| `effectCount`, `maskCount` | counts only |
| `transform` | `anchorPoint`, `position`, `scale`, `orientation`, `rotationX/Y/Z`, `opacity` |
| `camera` | `cameraType`, `zoom`, `depthOfField`, `focusDistance`, `aperture`, `blurLevel`, film size |
| `light` | `lightType`, `intensity`, `color`, `coneAngle`, `coneFeather`, `castsShadows`, shadow and falloff |
| `toWorld` | `AEGP_GetLayerToWorldXform` at the read time: 16 numbers, row-major `A_Matrix4` (row vectors) |
| `readErrors` | non-fatal notes: a property that could not be read |

For cameras and lights the `anchorPoint` stream **is the Point of Interest**
(measured; see [coordinate-systems.md](coordinate-systems.md)).

Each property: `{"streamType", "value", "keys", "varying", "expression"?,
"preExpressionValue"?, "separated"?, "dimensions"?}`. `value` is AE's value
**after** expressions at the read time; `preExpressionValue` is added when an
enabled expression exists. `keys` counts keyframes (summed over separated
dimensions; `dimensions` lists each one's keys and expression). `expression`
is `{"text", "enabled", "truncated"?}`; text over 200 KB is cut at a UTF-8
boundary and marked `truncated` (shown, never to be written back). A property
the layer does not have is absent; one AE reports as not legal is null.

The application keeps every layer record whole in
`SyncInfo::preservedHostData`, so nothing AE sent is discarded. Keyframes,
interpolation and expressions are reported but not imported as animation yet.

## Handshake and identity

1. The client opens the pipe and checks the **server process**: the pipe
   server's executable must be `AfterFX.exe`.
2. The client sends `hello` with:
   - `protocol: "raf3d-ae"`;
   - `minVersion` and `maxVersion`;
   - `client: {name: "RAF 3D", version, pid}`.
3. The server checks, rejecting with an error and closing:
   - the protocol name;
   - the version range: it picks the highest common version;
   - that `client.pid` is the pid connected to the pipe;
   - that this process's executable is `RAF3D.exe`;
   - that `client.name` is `"RAF 3D"`.
4. The server answers with:
   - `protocol` and `protocolVersion`;
   - `server: {name: "RAF 3D AEGP Bridge", version, pid}`;
   - `host: {application, version, aegpApiVersion}`;
   - `timing`.
5. The client checks that `server.pid` is the pipe server's pid and that
   `server.name` is right.

These checks keep RAF 3D from talking to something else that took the pipe
name, and keep other programs from driving the Bridge by accident. They are
not a security boundary against software already running as the same user,
which could inject into either process anyway.

The server closes a connection that sends no `hello` within 3 s.

## Timing

| What | Value | Who |
| --- | --- | --- |
| Heartbeat (`ping`) interval | 2 s | client |
| Server considered gone after silence | 6 s | client |
| Client considered gone after silence | 8 s | server |
| Handshake timeout | 3 s | both |
| Default request timeout | 5 s | client |
| Host dispatch timeout (→ `host_busy`) | 4 s | server |
| A write making no progress | 2 s → close | both |
| Reconnect back-off | 250 ms doubling to 2 s | client |

## Threading in After Effects

- The Bridge's I/O thread does all pipe work. It answers `hello`, `ping` and
  `test.echo` itself, so heartbeats continue while After Effects is busy.
- Requests that need the SDK are queued. The I/O thread then calls
  `AEGP_CauseIdleRoutinesToBeCalled`, the one SDK call documented as
  thread-safe.
- AE's main thread answers them in the Bridge's idle hook.
- The idle hook only takes a short lock: the main thread never waits for the
  pipe or for RAF 3D.
- If the main thread does not reach a request within 4 s, the I/O thread
  answers `host_busy`. The request is then never handed to AE, so it is not run
  late.
- Responses for a connection that has since closed are dropped.

**Modal dialogs do not stop the idle hook.** In AE 26.3 the Bridge answered
548 of 548 main-thread requests while AE showed its modal "Crash in progress"
error dialog: AE calls idle hooks from inside that dialog's modal loop. The SDK
does not document this either way.

- `host_busy` therefore means the main thread is really busy (a long script,
  a render). It does not mean a dialog is open.
- Whether other dialogs (Composition Settings, Preferences) behave the same way
  is **not tested**.
- Before any method that **changes** the project is added, it must check that
  AE is in a state where a change is safe. Version 1's methods only read.

## Lifetime

- **RAF 3D starts:** the link searches every 250 ms to 2 s until After Effects
  appears. Requests made while it is not connected fail at once with
  `disconnected`. They are never held across reconnects.
- **After Effects quits:**
  - The death hook makes the Bridge send `goodbye` and close.
  - RAF 3D shows "not connected" with the reason and reconnects when After
    Effects is back.
  - Pending requests fail with `disconnected`.
- **After Effects or RAF 3D dies:**
  - The other side sees a broken pipe and closes.
  - If the process is hung instead, the heartbeat silence timeouts close the
    connection.
- **RAF 3D quits:** sends `goodbye`, then closes. The Bridge waits for the next
  client.
- **Shutdown:**
  - Neither side blocks shutdown for long.
  - The server waits at most 1 s for the client to read its last messages
    before `DisconnectNamedPipe`.
  - The death hook waits at most 2 s for the I/O thread.

## Versioning

`v` is on every message. Each build speaks a version range: version 1 only,
for now. The handshake picks the highest common version. After that, both
sides refuse messages outside their range (`unsupported_version`).

A future version may add methods freely. It must bump the version for
changes to existing fields or meanings.

## Testing it

| Test | What it covers |
| --- | --- |
| `tst_ipcprotocol` | JSON, schema, framing and both state machines, with simulated time |
| `tst_ipcpipe` | real pipes in one process: concurrency (2,300 requests in flight, frames larger than the pipe buffer), `host_busy` while heartbeats continue, server restart and reconnection, a second client turned away, a second server refused, identity checks, junk and silent clients, a silent server, and `AeLink` delivering on the UI thread |
| `RAF3D.exe --ae-link-test [--ae-link-soak S]` | the real application against a running After Effects with the Bridge installed (exit code 0 = all checks passed) |

Install the Bridge as described in
[plugins/after-effects/README.md](../plugins/after-effects/README.md).

## Live results (After Effects 26.3.0.87, 2026-12-19)

Logs: [ipc-live-ae26.3.txt](../tests/fixtures/ae-measurements/ipc-live-ae26.3.txt).

| Run | Result |
| --- | --- |
| Self-test, 8 runs over 6 AE sessions | all checks PASS in the 7 runs where AE stayed up; in the 8th, AE quit mid-test (an `AfterFX.exe -r` launch) and the remaining requests failed correctly with `disconnected`, none with a wrong answer |
| Round trips | `test.echo` and `test.hostEcho` (AE main thread) median under 1 ms, max 6 ms; 500 concurrent echoes in 12–16 ms |
| Soak 120 s, one request every 100 ms | 1096 ok, 0 failed |
| AE quit during a soak | goodbye "After Effects is quitting" seen at once; 200 requests failed with `disconnected` while AE was down; reconnected about 1 s after the Bridge loaded in the restarted AE; 634 ok afterwards |
| Client killed (`Stop-Process`) | Bridge saw the closed pipe within 31 ms; the next client connected and passed |
| AE closed normally | death hook sent goodbye and stopped the server in about 2 ms |

### Not shown live

- **`host_busy` from a really busy AE main thread.** Tested only inside one
  process (`tst_ipcpipe`). `AfterFX.exe -r` does not run a script in an AE that
  is already running, so no long script could be started from outside.
- **Two signed-in users, or two AE instances in one session.** The second AE
  reports in its Bridge log that the pipe is in use and serves nobody.
- **Hung (not dead) processes in real AE.** Covered by the silence timeouts in
  the unit tests only.

### After Effects crashes seen during testing

AE 26.3 crashed three times during these sessions. Two crashes show the same
signature: AE's "Crash in progress" dialog, last log line
`BEE_WorkQueue_PreCloseProject end`, and an access violation in
`BEE_Project::GetRoot` on the main thread. A third instance, started directly
from a test shell, exited without any record; it may have been ended along
with that shell.

The evidence points away from the Bridge:

- One crash happened before any RAF 3D client had connected. The Bridge had
  made no project call; its idle hook had nothing to do.
- Both recorded crashes followed, by about 3 s, a UI-automation tool reading
  AE's accessibility tree (used during testing to open a dialog).
- About 15 minutes of traffic without UI automation caused no crash.

But it is not proven: AE writes no local dump, and AE was not tested over the
same period without the Bridge installed.
