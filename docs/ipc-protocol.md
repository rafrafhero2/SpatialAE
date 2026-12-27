# SpatialAe ↔ After Effects protocol (version 1)

```text
SpatialAe.exe                          AfterFX.exe
┌────────────────────┐             ┌──────────────────────────────────────┐
│ UI thread          │             │ main thread                          │
│  AeLink (Qt)       │             │  idle hook: answers host requests    │
│    ▲ queued        │             │    ▲ AEGP_CauseIdleRoutinesToBeCalled│
│ I/O thread         │  named pipe │ I/O thread                           │
│  PipeClient ───────┼─────────────┼── PipeServer (SpatialAe_Bridge.aex)      │
│  ClientSession     │             │   ServerSession                      │
└────────────────────┘             └──────────────────────────────────────┘
```

Code:

| Folder | Library | Contents | Depends on |
| --- | --- | --- | --- |
| `integration/protocol` | `spatialae_protocol` | JSON, message schema, framing, session state machines | standard C++ only |
| `integration/transport` | `spatialae_pipe` | Windows named-pipe client and server | protocol, Win32 |
| `integration/native` | `spatialae_ae_link` | `AeLink`, the application's Qt-facing link | transport, Qt Core |
| `plugins/after-effects/src/Bridge.cpp` | `SpatialAe_Bridge.aex` | the AEGP that serves the pipe | transport, AE SDK |

The protocol and session code know nothing about pipes; the sessions are
driven with explicit time values, so they are unit-tested without I/O
(`tst_ipcprotocol`). The pipe code is tested end to end inside one process
(`tst_ipcpipe`). Scene logic in `core/` does not see any of this yet.

## Transport

- **Pipe:** `\\.\pipe\spatialae-ae-v1-s<session>`, where `<session>` is the
  Windows logon session id. Pipe names are machine-wide, so two signed-in
  users must not share one.
- **One client at a time.** A second SpatialAe gets `ERROR_PIPE_BUSY` and reports
  that After Effects is already connected to another SpatialAe window.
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
| `conflict` | `ae.applyEdits`: AE no longer holds what the request expects (the user changed it); nothing was written |
| `rejected` | `ae.applyEdits`: a target cannot be written (locked layer, enabled expression, a property a 2D layer does not use, ...); nothing was written |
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
| `ae.applyEdits` | request | **AE main thread** | writes transform values, keyframes and parents as one undo step; see below |
| `ae.compState` | request | **AE main thread** | fingerprints of a comp and its layers, for change detection; see below |
| `ae.renderLayerFrame` | request | **AE main thread** | renders one layer to a PNG file for the textured view; see below |
| `ae.getActiveCamera` | request | **AE main thread** | CEP panel only: `{"compId", "layerId", "time"}`, AE's active camera (`layerId` 0: none) |
| `goodbye` | event, either side | — | `{"reason"}`; the sender then closes |

`ae.applyEdits` is the only method that changes the project; every other one
only reads. Not every server answers every method: the `hello` answer lists
the methods it does (`methods`), and SpatialAe routes by that list
([sync.md](sync.md), "Adapters"). A server from before the list is taken to
answer `ae.getProjectInfo`, `ae.readComp` and `ae.applyEdits`.

### `ae.readComp`

Params: `{"compId"?, "startIndex"?, "layerIds"?}`. `compId` 0 or absent means
the active composition (the active item, when it is a comp); `startIndex` is
the first layer to send (0-based, default 0). `layerIds` (at most 100 unique
layer ids, not with `startIndex`) reads only those layers, in stack order, in
one answer; ids no longer in the comp are listed in `missingIds`. Live sync
uses it to read only what changed.

Result: `{"comp", "startIndex", "layers", "nextIndex", "readMs"}` (with
`layerIds`: `{"comp", "layers", "missingIds", "nextIndex": null, "readMs"}`).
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
and axes, converted to SpatialAe only in `core/Sync/AeSceneImport`.

`comp`: `id`, `name`, `width`, `height`, `pixelAspect`, `frameRate`,
`frameDuration`, `duration`, `currentTime`, `frameDurationExact` and
`currentTimeExact` (AE's `A_Time` as `[value, scale]`, for keyframe times
that must match exactly), `displayStartTime`,
`workAreaStart`, `workAreaDuration`, `backgroundColor` `[r,g,b,a]`, `flagBits`,
`defaultCameraDistance` (AE's default camera zoom for this comp), `layerCount`,
`project` (`{"name", "path"}`: item ids are unique only within a project),
`fp` (fingerprint, below).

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
| `geometry` | 3D layers: `{"extrusionDepth": property}` when AE has it (Advanced 3D); read only |
| `source` | `{id, name, kind, width, height, missing, color?, path?}` (`path`: the main footage file); `kind` is `composition`, `footage`, `solid`, `placeholder` or `other` |
| `bounds` | masked content bounds `[left, top, right, bottom]` in layer pixels (not for cameras and lights) |
| `effectCount`, `maskCount` | counts only |
| `transform` | `anchorPoint`, `position`, `scale`, `orientation`, `rotationX/Y/Z`, `opacity` |
| `camera` | `cameraType`, `zoom`, `depthOfField`, `focusDistance`, `aperture`, `blurLevel`, film size |
| `light` | `lightType`, `intensity`, `color`, `coneAngle`, `coneFeather`, `castsShadows`, shadow and falloff; `sourceLayerId`: the layer an environment light takes its image from |
| `toWorld` | `AEGP_GetLayerToWorldXform` at the read time: 16 numbers, row-major `A_Matrix4` (row vectors) |
| `readErrors` | non-fatal notes: a property that could not be read |
| `fp` | fingerprint of the record without `index` and `fp` (below) |

For cameras and lights the `anchorPoint` stream **is the Point of Interest**
(measured; see [coordinate-systems.md](coordinate-systems.md)).

Each property: `{"streamType", "value", "keys", "varying", "expression"?,
"preExpressionValue"?, "separated"?, "dimensions"?}`. `value` is AE's value
**after** expressions at the read time; `preExpressionValue` is added when an
enabled expression exists. `keys` counts keyframes (summed over separated
dimensions; `dimensions` lists each one's keys and expression). `expression`
is `{"text", "enabled", "truncated"?}`; text over 200 KB is cut at a UTF-8
boundary and marked `truncated` (shown, never to be written back).
Transform properties also carry `keyframes` (and, per separated dimension,
`dimensions[i].keyframes`): up to 1000 keys, `keyframesTruncated` beyond,
each `{"t": [value, scale], "time", "value", "in", "out", "inEase",
"outEase", "flags"}`. `in`/`out` are `linear`, `bezier`, `hold` (or `other`);
eases are `{speed, influence}` per temporal dimension, influence in percent;
`flags` name `AEGP_KeyframeFlags` (`temporalContinuous`,
`temporalAutoBezier`, `spatialContinuous`, `spatialAutoBezier`, `roving`). A property
the layer does not have is absent; one AE reports as not legal is null.

The application keeps every layer record whole in
`SyncInfo::preservedHostData`, so nothing AE sent is discarded. Keyframes,
interpolation and expressions are reported but not imported as animation yet.

### `ae.renderLayerFrame`

One still of one layer, for the [textured view](textured-view.md). Sent only
when the user asked for snapshots, one layer at a time: After Effects renders
it synchronously on its main thread. It changes nothing in the project.

Params: `{"compId", "layerId", "maxSize"?, "time"?}`: `maxSize` is the longest
side in pixels (64 to 2048, default 1024), `time` a comp time `[value, scale]`
(default: the comp's current time).

Result: `{"path", "width", "height", "downsample", "rect", "sourceWidth",
"sourceHeight", "renderedRegion", "renderMs"}`. `path` is a PNG (8-bit RGBA,
straight alpha) in `%TEMP%\SpatialAe\snapshots`; SpatialAe reads and deletes it, and
refuses a path anywhere else. `rect` is `[left, top, right, bottom]` in layer
pixels. The Bridge empties the folder when it starts. It lists the method in
`hello` only when AE has the render suites it needs. Errors: `not_found`,
`invalid_params`, `host_error`, `host_busy`.

### `ae.compState`

Params: `{"compId"?}` (0 or absent: the active comp). Result:
`{"project", "activeCompId", "comp", "layers", "readMs"}`:

- `project`: `{"name", "path"}`, or null when no project is open;
- `activeCompId`: the active item's id when it is a comp, else null;
- `comp`: `{"id", "name", "fp", "layerCount"}`, or null when that comp does
  not exist (no `not_found` error: a deleted comp is an answer here);
- `layers`: `[{"id", "fp"}]` in stack order.

A **fingerprint** is FNV-1a 64 over the record's JSON with sorted keys, as
16 hex digits: the comp record's (which includes the current time), and each
layer record's without `index`, so moving a layer in the stack does not
change it. The server computes the whole record to fingerprint it, so this
costs about as much main-thread time as a full read, but sends only a few
bytes. Fingerprints are compared only with records from the same server.

### `ae.applyEdits`

Params: `{"compId", "label", "ops"}`. `compId` must be given (> 0): edits
never follow the active comp. `label` (1–63 printable ASCII characters) names
the step in AE's Edit > Undo menu. `ops`: 1–2000 operations (500 before Bridge builds of December 2026), applied in order:

| `op` | Fields | Effect |
| --- | --- | --- |
| `setValue` | `layerId`, `property`, `dimension`?, `value` | static value; refused when the stream has keyframes |
| `setKey` | `layerId`, `property`, `dimension`?, `time`, `value` | `AEGP_InsertKeyframe` when no key is at `time` (exact match), then `AEGP_SetKeyframeValue` |
| `deleteKey` | `layerId`, `property`, `dimension`?, `time` | `AEGP_DeleteKeyframe`; the key must exist (or be added earlier in the request) |
| `setInterpolation` | `layerId`, `property`, `dimension`?, `time`, `in`, `out`, `inEase`?, `outEase`?, `continuous`?, `autoBezier`?, `inTangent`?, `outTangent`?, `spatialContinuous`?, `spatialAutoBezier`? | `AEGP_SetKeyframeInterpolation`, temporal ease, flags; on spatial streams (not separated) spatial auto-Bezier off, then `AEGP_SetKeyframeSpatialTangents` (tangents relative to the key, one number per dimension, given together; read back with `AEGP_GetNewKeyframeSpatialTangents`) |
| `createLayer` | `tempId` (negative, once per request), `kind` (`camera` or `null`), `name`, `twoNode`? (cameras; default true), `separatePosition`? (default false; not with a two-node camera), `inPoint`? and `duration`? (given together, exact comp times; default: the whole comp) | `AEGP_CreateCameraInComp` at the comp's centre, made two-node or one-node (`AEGP_LayerFlag_LOOK_AT_POI`), or `AEGP_CreateNullInComp`, made 3D; then, with `separatePosition`, `AEGP_SetDimensionsSeparated` on Position; with `inPoint` and `duration`, `AEGP_SetLayerInPointAndDuration` (read back; not tested in After Effects yet; an older Bridge leaves the layer untrimmed, which the verifying read reports). Later ops name the layer by `tempId` (`layerId`, `parentId`); they are checked once it exists, inside the same undo group, and have no `expect`. Not with `setOrder` |
| `createLayer`, `kind` `extrusion` | `tempId`, `name`, `aboveLayer`?, `shape`: `groups` (1–2 of `name`, `color` `[r, g, b]`, `paths`: flat `[x, y, …]` lists; at most 400 paths and 12,000 points), `depth`, `bevel`, `spin`, `strokeWidth`?, `ownRotationY`? | A 3D shape layer made by a fixed script through `AEGP_ExecuteScript`, right above `aboveLayer`; sets the comp's renderer to Advanced 3D or fails ([image-to-3d.md](image-to-3d.md)). Read back: the 3D switch and the extrusion depth. Not tested in After Effects yet. Needs `extrusion` in `server.edits` |
| `setKeys` | `layerId`, `property`, `dimension`?, `start`, `step` (exact times), `values` (at most 20,000) | a layer of this request only: one linear key every `step`, added in one batch. Needs `setKeys` in `server.edits` |
| `setWiggle` | `layerId`, `property`, `frequency`, `amplitude` | a layer of this request only: the expression `wiggle(frequency, amplitude)`. Needs `setWiggle` in `server.edits` |
| `deleteLayer` | `layerId` (a layer the comp had before the request), `expect`? (`name`: its own name) | `AEGP_DeleteLayer`. Refused when another layer is still parented to it (after the request's earlier `setParent` ops) or it is locked. Read back: the layer is gone |
| `setParent` | `layerId`, `parentId` (0 = none) | `AEGP_SetLayerParent`: the layer keeps its values (measured: it moves with the new parent) |
| `setName` | `layerId`, `name` | `AEGP_SetLayerName` (UTF-16). 1–1023 UTF-16 units, not blank, no control characters; invalid UTF-8 is refused |
| `setSwitch` | `layerId`, `switch` (`video` or `locked`), `value` | `AEGP_SetLayerFlag` with `AEGP_LayerFlag_VIDEO_ACTIVE` or `AEGP_LayerFlag_LOCKED` |
| `setOrder` | `order`: every layer id of the comp, top to bottom | `AEGP_ReorderLayer` (0-based index), only for unlocked layers; at most one per request |

`property` is one of:

| `property` | Layers | Values |
| --- | --- | --- |
| `position`, `anchorPoint` (Point of Interest of cameras and lights), `scale`, `orientation`, `rotationX`, `rotationY`, `rotationZ` | as AE allows (below) | coordinates ±1e6, scale ±1e5 %, angles ±1e6° |
| `opacity` | not cameras or lights | 0–100 % |
| `zoom`, `focusDistance` | cameras | 1–1e6 px |
| `aperture` | cameras | 0–1e5 px |
| `blurLevel` | cameras | 0–1e4 % |
| `depthOfField` | cameras | 0 or 1 |
| `intensity` | lights | −1e5–1e5 % |
| `color` | lights | `[r, g, b, a]`, each 0–1 |
| `coneAngle` | lights (spot) | 0–180° |
| `coneFeather` | lights (spot) | 0–100 % |
| `shadowDarkness` | lights | 0–100 % |
| `shadowDiffusion` | lights | 0–1e5 px |
| `castsShadows` | lights | 0 or 1 |

The Bridge checks the layer type itself (a camera property on a solid is
`rejected`) and AE's own `AEGP_IsStreamLegal` (a cone angle on a point
light). Changing the light type, the camera type (one-node, two-node) and
light falloff are not supported: no op writes them.

`dimension` (0–2) addresses one separated Position dimension and is required
when Position is separated. `time` is `[value, scale]` in comp time, within
the comp. Values: a number for 1D streams, else an array; speed ±1e7,
influence 0.1–100 %.

Each op may carry `expect`: `{"value"?, "keys"?, "parentId"?, "name"?,
"order"?}`, what SpatialAe read (for key ops, the value of the key at `time`;
for `setSwitch`, the switch as a boolean `value`). If AE holds something
else, the whole request fails with `conflict`.

**Locked layers.** A locked layer takes no write in AE. The Bridge simulates
the lock through the request: a layer may take other ops only after a
`setSwitch locked false` earlier in the same request, and nothing after a
`setSwitch locked true`. SpatialAe builds its requests in this order:
unlocks (with a temporary unlock of a layer AE has locked that has other
edits) → `setParent` → `setName` → `setOrder` → values and keys → `video`
switches → locks (and the relock of temporarily unlocked layers). A
`setOrder` must list every layer once and keep the locked layers in their
relative order; the Bridge moves only unlocked layers, top down.

The Bridge works in three phases on AE's main thread:

1. **Validate everything, write nothing.** The comp exists; no modal dialog
   is open (`host_busy` otherwise); every layer exists (`not_found`), is not
   locked (as simulated above), has the stream (`AEGP_IsStreamLegal`), and the stream is not driven
   by an enabled expression; 2D layers only take Position, Anchor Point, Scale
   and Z Rotation; cameras and lights have no Scale, and their Point of
   Interest only when they aim at it; keys are inside the comp and the
   stream can vary over time; interpolations are valid for the stream
   (`AEGP_GetValidInterpolations`); ease counts match its temporal
   dimensions; parents form no cycle; every `expect` holds. Any failure:
   `rejected`, `conflict` or `invalid_params`, and **nothing is written**.
2. **Write**, inside one `AEGP_StartUndoGroup(label)` … `EndUndoGroup`: one
   step in AE's history. If an AE call fails part way, the Bridge stops and
   answers `host_error` naming how many changes were made; Edit > Undo in AE
   reverts them.
3. **Read back** each op and compare (orientation modulo 360°, relative
   tolerance 1e-6).

Result: `{"applied", "created", "results", "verified", "undoLabel", "writeMs"}`
(`created`: `[{"tempId", "layerId"}]`, the ids After Effects gave new layers). One
result per op: `{"ok", "value"? | "keyExists"? | "keyframe"? | "parentId"?,
"final"}` (`final`: the last op on that target, the one whose read-back
counts).

The answer is not proof on its own: the application reads the comp again and
compares it with the request and with everything it did not change
(`AeEditSession::verify` in `core/Sync/AeEdits`).

## Handshake and identity

1. The client opens the pipe and checks the **server process**: the pipe
   server's executable must be `AfterFX.exe`.
2. The client sends `hello` with:
   - `protocol: "spatialae-ae"`;
   - `minVersion` and `maxVersion`;
   - `client: {name: "SpatialAe", version, pid}`.
3. The server checks, rejecting with an error and closing:
   - the protocol name;
   - the version range: it picks the highest common version;
   - that `client.pid` is the pid connected to the pipe;
   - that this process's executable is `SpatialAe.exe`;
   - that `client.name` is `"SpatialAe"`.
4. The server answers with:
   - `protocol` and `protocolVersion`;
   - `server: {name: "SpatialAe AEGP Bridge", version, pid, edits}`; `edits`
     lists the ops and layer kinds added after the first version (`setKeys`,
     `setWiggle`, `extrusion`). SpatialAe does without one that is not listed,
     or refuses the commit with a message;
   - `host: {application, version, aegpApiVersion}`;
   - `timing`.
5. The client checks that `server.pid` is the pipe server's pid and that
   `server.name` is right.

These checks keep SpatialAe from talking to something else that took the pipe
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
  pipe or for SpatialAe.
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

- **SpatialAe starts:** the link searches every 250 ms to 2 s until After Effects
  appears. Requests made while it is not connected fail at once with
  `disconnected`. They are never held across reconnects.
- **After Effects quits:**
  - The death hook makes the Bridge send `goodbye` and close.
  - SpatialAe shows "not connected" with the reason and reconnects when After
    Effects is back.
  - Pending requests fail with `disconnected`.
- **After Effects or SpatialAe dies:**
  - The other side sees a broken pipe and closes.
  - If the process is hung instead, the heartbeat silence timeouts close the
    connection.
- **SpatialAe quits:** sends `goodbye`, then closes. The Bridge waits for the next
  client.
- **Shutdown:**
  - Neither side blocks shutdown for long.
  - The server waits at most 1 s for the client to read its last messages
    before `DisconnectNamedPipe`.
  - The death hook waits at most 2 s for the I/O thread.

## CEP fallback transport

The SpatialAe CEP panel (`integration/cep`, [sync.md](sync.md)) speaks this
protocol with the same roles: SpatialAe is the client (sends `hello`, heartbeats
and requests), the panel is the server. Only the pipe's direction differs,
because a panel cannot create a pipe SpatialAe could trust:

- **SpatialAe creates** `\\.\pipe\spatialae-cep-v1-<user>` (Windows user name:
  ASCII letters lowercased, digits, `.`, `_`, `-` kept, anything else `_`),
  with `FILE_FLAG_FIRST_PIPE_INSTANCE`, `PIPE_REJECT_REMOTE_CLIENTS` and a
  current-user DACL, and waits for one connection at a time. A second SpatialAe
  cannot create it and reports that.
- **The panel connects** with Node's `net.connect` from CEP's Node runtime,
  and reconnects every 250 ms to 2 s while SpatialAe is not running.
- **SpatialAe checks the panel's process** before reading anything: the
  connecting process (`GetNamedPipeClientProcessId`) must be
  `CEPHtmlEngine.exe`, have `AfterFX.exe` among its ancestors (up to 4
  levels), and run in SpatialAe's Windows session. The `hello` answer must name
  the server `"SpatialAe CEP Panel"` and give that process's pid.
- **The panel checks** the protocol, version range and client name. It cannot
  check the pipe server's process (Node has no API for it); the pipe's DACL
  and first-instance flag are what it relies on.
- The panel answers `ping` and `test.echo` itself. Application methods run in
  ExtendScript through CEP's `evalScript`, one at a time; if After Effects
  does not run the script within 4 s the panel answers `host_busy` (the script
  may still run later: reads only, its answer is dropped).
- The panel lists `ae.getProjectInfo`, `ae.readComp`, `ae.compState` and
  `ae.getActiveCamera`. It does not answer `ae.applyEdits`
  (`unknown_method`).
- Its reads carry `"adapter": "cep"` in the comp record and keyframes with
  `time` only (no exact `t`); see [sync.md](sync.md) for what else is absent.

Tested by `tst_cepprotocol` (the panel's protocol module in Node against
SpatialAe's listening client) and, with After Effects, `SpatialAe.exe
--ae-cep-test` (the same comp read through both adapters and compared).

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
| `SpatialAe.exe --ae-link-test [--ae-link-soak S]` | the real application against a running After Effects with the Bridge installed (exit code 0 = all checks passed) |
| `SpatialAe.exe --ae-write-test` | commits test edits to the comp built by `tests/fixtures/ae-comps/build-write-test.jsx` (and no other) and verifies each by reading back |
| `tst_aeedits` | the edit model: refusals, keyframe rules, the request it builds, keep-position parenting, verification, rebasing |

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

- One crash happened before any SpatialAe client had connected. The Bridge had
  made no project call; its idle hook had nothing to do.
- Both recorded crashes followed, by about 3 s, a UI-automation tool reading
  AE's accessibility tree (used during testing to open a dialog).
- About 15 minutes of traffic without UI automation caused no crash.

But it is not proven: AE writes no local dump, and AE was not tested over the
same period without the Bridge installed.
