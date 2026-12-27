# After Effects integration: capability matrix

Host: **After Effects 26.3** (Windows x64). SDK: **After Effects Plug-in SDK 27.0.0**.
Measured with the proof-of-concept AEGP `SpatialAe_IntegrationPoc.aex`
(`plugins/after-effects/src/IntegrationPoc.cpp`) on 2026-12-19.

Status words:

- **Verified:** checked in AE 26.3 by the PoC, with a logged PASS or an
  observed result.
- **Partially supported:** works, with the limits stated.
- **Unsupported:** checked, and not available.
- **Not yet tested:** not checked in AE.

Evidence:

| Source | Contents |
| --- | --- |
| [aegp-poc-ae26.3-session1.txt](../tests/fixtures/ae-measurements/aegp-poc-ae26.3-session1.txt) | first PoC build: menu, undo, command hook, change polling, death hook |
| [aegp-poc-ae26.3-session2.txt](../tests/fixtures/ae-measurements/aegp-poc-ae26.3-session2.txt) | corrected test build: **28 PASS, 0 FAIL** |
| [aegp-suite-probe-ae26.3.txt](../tests/fixtures/ae-measurements/aegp-suite-probe-ae26.3.txt) | suite availability |
| [ae-sdk.md](ae-sdk.md) | SDK compatibility |

The PoC is a test tool, not the integration. It writes only into an untitled
project, inside its own scratch comp.

## Matrix

| Capability | Native AEGP | CEP fallback | Notes |
| --- | --- | --- | --- |
| Read composition | **Verified** | **Verified** on one comp: `--ae-cep-test` 25/25 in AE 26.3, settings and project identity equal to the native read ([sync-live-ae26.3.txt](../tests/fixtures/ae-measurements/sync-live-ae26.3.txt)) | Comp settings, layer count and AE's default camera distance (2666.67 for 1920 wide). |
| Read layers | **Verified** | **Verified** on one comp (8 layers: solids, null, parent chain, locked, expression, 2D); text, shape, camera and light layers not compared | Enumeration, object type, AE layer id, 3D and null flags, parent. Layer name needs the source-name fallback. |
| Read transforms | **Verified** | **Verified** on the same comp, equal to the native read within 1e-4 (keyframe times in seconds only, no world matrix) | All transform properties with match names and keyframe counts, plus the layer-to-world matrix. |
| Read cameras | **Verified** | Not yet tested (built; no camera type or film size): the compared comp had no camera or light | Camera type, film size, zoom, focus distance; light type, intensity, cone angle. |
| Write transforms | **Verified** | **Unsupported** by design: the panel never writes | Position, rotation X, orientation and camera zoom set and read back exactly. |
| Write keyframes | **Verified** | **Unsupported** by design | Batch add on 3D spatial, 3-dimension and 1D properties; time and value round-trip. |
| Preserve interpolation | **Verified** | **Unsupported** by design (read only) | Linear, Bezier, hold, eases and spatial tangents round-trip and survive value edits. |
| Detect project changes | **Verified** (polling) | **Partially supported**: its `ae.compState` matches the native one and its own reads in AE; live polling with the panel as the only link not tested | No change event exists. SpatialAe polls `ae.compState` (per-layer fingerprints) and re-reads only changed layers; see [sync.md](sync.md). Live in AE 26.3: rename, delete, value change, reparenting, undo, comp switch, Save As, quit and restart were each picked up in about a second with 0.1–0.2 ms of AE time ([sync-live-ae26.3.txt](../tests/fixtures/ae-measurements/sync-live-ae26.3.txt)). |
| Active camera | **Unsupported** (no AEGP API outside rendering; SpatialAe derives it) | **Partially supported**: `CompItem.activeCamera`; in a comp with no camera layer AE 26.3 returns its hidden "Default" camera (id 3, not a layer of the comp), which the panel ignores. Comps with camera layers not yet tested | When the panel is open SpatialAe shows AE's answer and logs when its own rule differs. |

Notes on each row:

- **Read composition:** the PoC read width and height, pixel aspect, frame
  rate, frame duration, duration, item id and name, the project's items and the
  active item.
- **Read layers:**
  - Everything listed in the matrix came back correctly for nulls, a camera and
    a light, including the AE layer id and in point, offset and stretch.
  - `AEGP_GetLayerName` returns an **empty name** for layers that show their
    source name (nulls created by the SDK). Read the source name too.
- **Read transforms:**
  - Covered: anchor point, position, scale, orientation, rotation X/Y/Z,
    opacity, plus camera and light properties.
  - Each gives match name, stream type, keyframe count, time-varying flag and
    value.
  - `AEGP_GetLayerToWorldXform` gives the world matrix.
- **Write transforms:**
  - Uses `AEGP_SetStreamValue`, which per the SDK works only on properties
    **without** keyframes.
  - Parenting (`AEGP_SetLayerParent`) set and read back.
- **Write keyframes:**
  - Batched with `AEGP_StartAddKeyframes` … `AEGP_EndAddKeyframes`, on
    Position, Scale and Opacity.
  - `AEGP_SetKeyframeValue` edits an existing key.
- **Preserve interpolation:**
  - Linear, Bezier and hold interpolation, temporal ease (speed and influence,
    one per dimension on Scale) and spatial tangents set, then read back
    exactly.
  - Changing one key's value left every key's interpolation, ease, flags and
    tangents unchanged.
  - Influence is a **fraction 0–1** in the C++ SDK (ExtendScript uses 0–100).
    An out-of-range value is **silently clamped to 1, with no error**, so SpatialAe
    must validate before writing.
- **Detect project changes:**
  - The idle hook (main thread, a few calls a second) polls the dirty flag,
    project name, item count and layer count. It saw a comp being added
    (items 5→8, layers 4→8).
  - It did **not** notice keyframes being undone: no counter it watches
    changed.
  - The command hook sees AE's commands, including the History undo steps. AE
    issued an undo there as command -1048580.
  - Fine-grained sync needs per-layer revision checks, comparing values or
    keyframe counts, by polling. Not built yet.

### Further areas investigated

| Area | Native AEGP | Notes |
| --- | --- | --- |
| Plugin loading and registration | **Verified** | See below. |
| SDK version compatibility | **Verified** | All 13 suites the PoC uses were acquired; see [ae-sdk.md](ae-sdk.md). |
| Project and composition access | **Verified** | See "Read composition". |
| Layer enumeration | **Verified** | See "Read layers". |
| Camera and light access | **Verified** | See "Read cameras". |
| Transform stream access | **Verified** | See "Read / Write transforms". |
| Keyframe reading and writing | **Verified** | See "Write keyframes". |
| Keyframe interpolation | **Verified** | See "Preserve interpolation". |
| Separated dimensions | **Verified** | See below. |
| Expressions | **Verified** | See below. |
| Undo grouping | **Verified** | See below. |
| Menu integration | **Verified** | See below. |
| Plugin lifecycle | **Verified** | See below. |
| Threading and callback restrictions | **Verified** (documented rules followed; no violations attempted) | See below. |
| Connection to SpatialAe (named pipe) | **Verified** | `SpatialAe_Bridge.aex`; see [ipc-protocol.md](ipc-protocol.md). |
| Main-thread requests from SpatialAe | **Verified** (read-only) | Idle-hook dispatch; see below. |
| Read the active comp into SpatialAe (`ae.readComp`) | **Partially supported** | Verified live on two comps (20 layers): cameras, lights, parent chains, shear, text, shape, 2D layers. Not reproduced: auto-orient along path, orient towards camera. The 0.9091 pixel aspect comp is not yet read live. See below. |
| Active camera | **Partially supported** | No AEGP API outside rendering; SpatialAe applies AE's rule (topmost camera that is on at the current time) and labels it "derived". Matched on the live comp. |
| Keyframes into SpatialAe animation | **Not yet tested** | Read as counts, expression state and keyframe lists (time, value, interpolation, eases, flags) for editing; not imported as SpatialAe animation. |
| Commit edits from SpatialAe (`ae.applyEdits`) | **Verified** | Position, Anchor Point, Scale, Orientation, X/Y/Z Rotation; keyframe insert, change, delete (down to none); interpolation and ease; parenting keeping values and keeping position. `SpatialAe.exe --ae-write-test`: 43 PASS in AE 26.3 ([write-live-ae26.3.txt](../tests/fixtures/ae-measurements/write-live-ae26.3.txt)); every commit verified by a full re-read, keep-position parenting leaves AE's own world matrix unchanged (max difference 5.7e-14). A commit from the editor (Inspector edit, Commit to AE) was made live on 2026-12-20: one undo step, verified by the re-read, and every layer matched AE's matrices after a restart and fresh read. Camera Point of Interest writes are unit-tested only. See below. |
| Rename layers, Video and Lock switches, reorder layers (`setName`, `setSwitch`, `setOrder`) | **Verified** | `AEGP_SetLayerName`, `AEGP_SetLayerFlag`, `AEGP_ReorderLayer` (all marked UNDOABLE in `AE_GeneralPlug.h`). `--ae-write-test` in AE 26.3 on 2026-12-20: a Unicode rename, Video off, lock and opacity in one commit and back; a move of an AE-locked layer committed as unlock, move, relock in one undo step; a reorder (top and bottom) and back; each verified by the Bridge read-back and a full re-read ([write-live-ae26.3-layers.txt](../tests/fixtures/ae-measurements/write-live-ae26.3-layers.txt), 74 of 74 PASS). Not yet done live from the editor's Scene panel (same requests). Undo in AE is not checked by the test. |
| Opacity, camera options, light options | **Verified** (spot light, one-node camera) | Opacity; Zoom, Depth of Field, Focus Distance, Aperture, Blur Level; Intensity, Color, Cone Angle, Cone Feather, Casts Shadows, Shadow Darkness, Shadow Diffusion: 12 values in one commit, read back and re-read equal (same run). Refused live: opacity 150 (`invalid_params`), Zoom on a solid (`rejected`). Point, parallel and ambient lights and two-node cameras not written live. Light type, camera type and falloff cannot be changed. |
| Refuse unsafe writes | **Verified** | Live: a stale edit is refused as `conflict`; locked layer (also its rename), enabled expression and 2D Orientation are refused as `rejected`; a request with one refused op writes nothing; invalid labels and properties are refused. The comp was re-read unchanged after each. Scale of cameras and lights is refused in SpatialAe and the Bridge (unit-tested). |
| Spatial tangents and spatial key flags (`setInterpolation` `inTangent`/`outTangent`, `spatialContinuous`, `spatialAutoBezier`) | **Not tested** | Built for camera paths (`AEGP_SetKeyframeSpatialTangents`, read back with `AEGP_GetNewKeyframeSpatialTangents`); unit-tested in SpatialAe only. The read reports tangents per key (`inTangent`/`outTangent`) with the current Bridge; reads from older Bridges have none, and SpatialAe then treats the path as straight and says so. The API itself was exercised by the integration probe (2D spatial Bezier), not by this op. |
| Create layers (`createLayer`: two-node camera, 3D null) | **Not tested** | Built for camera paths, offset nulls and committed camera rigs: `AEGP_CreateCameraInComp` / `AEGP_CreateNullInComp`, both marked UNDOABLE in `AE_GeneralPlug.h`, in the same undo group as the edits that follow. Not yet confirmed: that a created camera can be made two-node with `AEGP_SetLayerFlag(LOOK_AT_POI)`, a new null's default Anchor Point (assumed 50, 50, 0 for its 100 × 100 source; SpatialAe sets it explicitly), and the new layer's position in the stack (assumed the top). |
| Camera path keys on a camera (Position and Point of Interest per point, Zoom and Z Rotation when animated) | **Not tested** live | Unit-tested: the keys SpatialAe writes are the keys its preview samples, and the pending camera matches the path within 0.05 px. Needs a live check that AE plays the same curve. |
| Keyframe edits from the Timeline and Graph Editor (retime, delete, paste, Easy Ease and presets, Bezier handle drags) on AE keys | **Not tested** live | Sent as the same `ae.applyEdits` ops that are verified (keyframe insert, change, delete; interpolation and ease): a retime is `deleteKey` + `setKey` at the new time with the key's interpolation, eases (count as AE reported) and, for spatial keys, tangents; ease changes are `setInterpolation` on the key. Unit-tested in SpatialAe (`tst_keyediting`, `tst_sceneviewmodel`). Not yet confirmed in AE: that a retimed spatial key keeps its exact tangents and roving state, and that eases built from the Graph Editor play identically. Orientation eases are not edited. |
| Rig animation written as baked keys (one linear Position / Point of Interest key per frame, Zoom and Z Rotation when they change) | **Not tested** live | Only after the user agrees (it flattens the rig's eases into per-frame keys). Unit-tested: the baked keys give the rig's pose within 1e-6 px. A rig aiming at a layer uses that layer where it is at the playhead. |
| Focus Distance keys on an After Effects camera (rack and follow focus) | **Not tested** live | Written as ordinary keyframe edits: the value write and the key operations are each verified, the combination has not been run in AE. See docs/focus.md. |
| Focus Area Width, Near / Far Blur Level (Advanced 3D depth of field) | **Unsupported** by the SDK | SDK 27 has no layer stream for them. The Focus panel says so. |
| Rendered depth of field | **Not tested** | SpatialAe shows an estimate of the sharp range only; it has not been compared with an After Effects render. |
| Depth of field keys and linear / hold commit keys from rigs and paths | **Not tested** live | Depth of Field, Focus Distance and Aperture (static or keyed) and the interpolation of each written key (linear, hold or Bezier, as the rig's keys) use the verified camera-option and interpolation writes; the combination has not been run in AE. |
| Comp identity tag in the comp comment (`AEGP_SetItemComment`, ADR 0002 D7) | **Not tested** (not built) | SpatialAe's own rig layers are matched to a comp by project path, comp id, size and pixel aspect instead; Save As, a duplicated comp and unsaved projects across sessions need Attach. |
| Committing camera rigs (expanded into nulls and a camera; replaced or deleted by a later commit) | **Partially supported** | First commit verified live (AE 26.3.0, 2026-12-22): a keyed Advanced rig as 65 ops in one undo step, the Bridge read-back and a new read match every change, and all 6 layer matrices agree. Replacing, deleting and undoing in AE are not tested live. Built (ADR 0002, Revision): `createLayer`, `setParent`, values, keys and eases, and `deleteLayer` for the layers of the previous commit (children before parents), in one AE undo step with the other edits; the re-read verifies them. Tested end to end only against a stand-in Bridge (`tst_rigcommit`). A partly failed commit is not rolled back by SpatialAe: Edit > Undo in AE reverts it. |
| In and out points of a new layer (`createLayer` `inPoint`, `duration`) | **Not tested** | `AEGP_SetLayerInPointAndDuration` (LayerSuite, UNDOABLE in `AE_GeneralPlug.h`) in comp time, read back with `AEGP_GetLayerInPoint` / `AEGP_GetLayerDuration`. Sent only for a trimmed rig. Trimming existing AE layers is not supported. |
| One-node cameras and separated Position on new layers (`createLayer` `twoNode`, `separatePosition`) | **Not tested** | `AEGP_SetLayerFlag(LOOK_AT_POI, FALSE)` on the new camera; `AEGP_SetDimensionsSeparated` (DynamicStreamSuite4, `AE_GeneralPlug.h`) on the Position leader; both read back by the Bridge. A two-node camera with separated Position is refused. |
| Delete layers (`deleteLayer`) | **Not tested** | `AEGP_DeleteLayer` (LayerSuite9, marked UNDOABLE in `AE_GeneralPlug.h`), in the commit's undo group after every other edit; the layer's own name is the `expect`; a layer that is still a parent or is locked is refused (SpatialAe unparents children, keeping their place, before; the Delete key refuses locked layers). Verified by the re-read (the layer is gone, every other layer as it was). Unit-tested in SpatialAe only. |
| Environment light's source layer (`AEGP_GetLightSource`, Light Suite 3; `lightSource` in the panel) | **Not tested** | Read only, sent as `sourceLayerId`. Used to find the environment image of the [textured view](textured-view.md#lights). |
| Stacked rig motion layers (one tagged null each) | **Not tested** live | Same operations as other committed rig nulls. Checked at every frame by `tst_nativerigs`, and through a stand-in Bridge by `tst_rigcommit`. |
| Render a layer snapshot (`ae.renderLayerFrame`) | **Not tested** | Built for the [textured view](textured-view.md): `AEGP_NewFromLayer`, `AEGP_SetDownsampleFactor`, `AEGP_SetMatteMode` (straight) and `AEGP_RenderAndCheckoutLayerFrame`, synchronous on the main thread, one layer per request, only when the user asks. Not confirmed in AE: the image's origin for text, shapes and layers with effects, and what an extruded layer renders as. SpatialAe's side is tested against a fake Bridge. |
| Read extrusion depth (`AEGP_LayerStream_EXTRUSION_DEPTH`) and footage paths (`AEGP_GetFootagePath`) | **Not tested** | Read only, for the Inspector badge and After Effects model layers. AEGP has no call for the comp's 3D renderer. |
| Size of 3D model layers (Object Scale and Model Units in Model Settings) | **Unsupported** (no SDK call) | glTF is shown at AE's 512 px per unit, Object Scale taken as 1 ([coordinate-systems.md](coordinate-systems.md#3d-model-files)). Whether `AEGP_GetLayerMaskedBounds` reports a model's size is not tested; SpatialAe logs it beside its own. |
| Create or commit 3D model layers | **Unsupported** | Models imported into SpatialAe stay there; Commit leaves them out. |
| Many keys at once (`setKeys`: `AEGP_StartAddKeyframes`, one key per frame) | **Not tested** live | Used for baked camera shake; through a stand-in Bridge by `tst_rigcommit`. |
| Write a `wiggle()` expression (`setWiggle`: `AEGP_SetExpression`) | **Not tested** live | Position and X/Y/Z Rotation of a committed camera with shake. The Bridge builds the text from two numbers; no other expression can be written. |
| Extruded shape layer from an image (`createLayer` kind `extrusion`) | **Not tested** live | `AEGP_ExecuteScript` with a fixed script ([image-to-3d.md](image-to-3d.md)): the script text is unit-tested (`tst_imagetrace`) and the request goes through a stand-in Bridge (`tst_rigcommit`). The depth is read back through `AEGP_LayerStream_EXTRUSION_DEPTH`. |
| Set a comp's renderer to Advanced 3D | **Not tested** live; scripting only | The SDK has no call for it. `comp.renderer` is set only if `comp.renderers` offers `ADBE Advanced 3D`, and it changes the comp for all of its layers. |
| Reconnect across AE quit and restart | **Verified** | See below. |
| `host_busy` when AE's main thread is busy | **Verified** (once) | Observed live while AE was opening a project after a restart: the read was answered `host_busy` after 4 s, and the next poll read the comp ([sync-live-ae26.3.txt](../tests/fixtures/ae-measurements/sync-live-ae26.3.txt)). |

Details:

- **Plugin loading and registration.**
  - AE 26.3 loaded the `.aex` from `Support Files\Plug-ins\SpatialAe\` and called
    `EntryPointFunc` once, on the main thread, with API version 126.3.
  - Installing needs administrator rights (Program Files).
- **Separated dimensions.**
  - `AEGP_SetDimensionsSeparated` and `AEGP_AreDimensionsSeparated` work.
  - Follower 0 is `ADBE Position_0`. Keys on it interpolate (400 at 0.5 s
    between 0 and 800).
  - After separation the leader Position reports 0 keyframes, without an
    error.
- **Expressions.**
  - `AEGP_SetExpression` / `AEGP_GetExpression` and the enabled state work.
  - **AE evaluates** the expression for SpatialAe: the value at 1 s was 10 after
    the expression and 0 before it. SpatialAe can therefore ask AE for
    expression values (its "host samples") without evaluating expressions
    itself.
- **Undo grouping.**
  - Each `AEGP_StartUndoGroup` / `AEGP_EndUndoGroup` pair became **one**
    Edit > History entry with the given name, for example "Undo SpatialAe PoC:
    write keyframes". This covered 3 batched properties and 15 interpolation,
    ease and tangent calls.
  - Undoing to it removed all those keyframes and kept the earlier groups'
    edits.
- **Menu integration.**
  - "SpatialAe Integration Probe" was inserted into the Window menu, sorted
    alphabetically, and clicking it ran the command hook (run 3 in session 1).
  - Items stay disabled until AE calls the update-menu hook, which happens
    when a menu is drawn on screen.
- **Plugin lifecycle.**
  - Entry point once at launch.
  - The idle hook ran continuously: 1792 calls in session 1.
  - The death hook ran on quit.
  - AE keeps the `.aex` loaded until it exits, so the file can't be replaced or
    removed while AE runs.
- **Threading and callback restrictions.**
  - The entry point, command, update-menu, idle and death hooks all ran on
    AE's main thread (one thread id).
  - A worker thread called `AEGP_CauseIdleRoutinesToBeCalled`. Its function
    pointer was fetched on the main thread, as documented. The idle hook then
    ran on the main thread within about 1 ms (301 ms including the worker's
    300 ms sleep).
  - This is the wake path the IPC thread uses. No AE call was made off the
    main thread.
- **Connection to SpatialAe** (`SpatialAe_Bridge.aex`, 2026-12-19; logs in
  [ipc-live-ae26.3.txt](../tests/fixtures/ae-measurements/ipc-live-ae26.3.txt)).
  - The Bridge serves a named pipe from a background thread. SpatialAe's
    self-test passed in AE 26.3 in every run where AE stayed up.
  - `test.hostEcho` and `ae.getProjectInfo` ran on AE's main thread through
    the idle hook. Round trip: median under 1 ms, at most 6 ms. 1096 of 1096
    soak requests were answered in 120 s.
  - On quit, the death hook told SpatialAe ("After Effects is quitting") and
    stopped the server in about 2 ms. SpatialAe reconnected to the restarted AE
    about 1 s after the Bridge loaded.
  - A killed SpatialAe was noticed within 31 ms, and the next client was
    served.
- **Reading a comp into SpatialAe** (`ae.readComp`, Bridge 0.1.0, AE 26.3.0.87,
  2026-12-19; capture in
  [live-ae26.3-camera-null.json](../tests/fixtures/ae-comps/live-ae26.3-camera-null.json)).
  - Comp "Comp 1" (1920×1080, 59.94 fps): a two-node camera, a 3D null
    **parented to the camera**, a 2D solid. One page; AE spent 0.35 ms reading
    it and the whole request took about 1 ms.
  - All 3 layers: SpatialAe's world matrix, built from the transform values,
    equals `AEGP_GetLayerToWorldXform` (within 0.01 px). The null's name came
    back empty and its source name ("Null 1") was used.
  - The camera's zoom (1866.67 px) shows as a 54.43° angle of view, AE's value
    for that zoom.
  - With no comp active, the read fails with `not_found` and SpatialAe says so.
  - `AEGP_GetLayerSamplingQuality` returns **A_Err 1 for a camera** (no
    pixels). That Bridge build reported it as a read note; the Bridge no longer
    asks cameras and lights (not yet installed and run live).
  - "Read Test HD" from
    [build-read-test.jsx](../tests/fixtures/ae-comps/build-read-test.jsx)
    (capture
    [live-ae26.3-read-test-hd.json](../tests/fixtures/ae-comps/live-ae26.3-read-test-hd.json)),
    17 layers in one page: two-node and one-node cameras, a spot and a point
    light, a null → card → child chain, a sheared child of a non-uniformly
    scaled null, separated dimensions with keys, an expression, a text layer, a
    shape layer parented to a 2D null, a hidden and a locked layer.
    16 matrices match AE. **Flyer** (auto-orient along path) is off by
    71.3 px, as expected: SpatialAe does not reproduce auto-orient yet and says
    so.
  - **Point lights:** AE 26.3 sets "look at point of interest" on a new point
    light, but its matrix has **no rotation** (measured). SpatialAe first aimed
    it at the POI and reported a mismatch; it now aims only cameras and spot
    (and, unmeasured, parallel) lights.
  - **Text layers** report their content bounds, which start left of and
    above the layer origin (here −645, −247 to 650, 33 px); SpatialAe keeps the
    offset (`LayerData` left/top).
  - **Not yet read live:** "Read Test D1" (0.9091 pixel aspect, 29.97 fps).
    Non-square pixels are covered by unit tests on AE-measured matrices.
- **Idle hooks run during modal dialogs.** While AE showed its modal
  "Crash in progress" error dialog, the idle hook kept running and answered
  548 of 548 main-thread requests. The SDK does not document this. Other
  dialogs are not tested. Any method that writes to the project must first
  check that AE is in a safe state; see [ipc-protocol.md](ipc-protocol.md).

### Writing edits (AE 26.3, 2026-12-20)

Measured by `--ae-write-test` (MEASURED lines in the log):

- **Orientation is wrapped by AE**: [10, 380, 0] reads back as [10, 20, 0].
  X/Y/Z Rotation is not: 405 stays 405. SpatialAe compares Orientation modulo
  360°.
- **Inserted keys** (`AEGP_InsertKeyframe`) get linear in and out, speed
  from the neighbouring keys and 16.67 % influence; spatial keys are marked
  `spatialContinuous`. SpatialAe does not choose an interpolation for new keys.
- **Deleting every key** leaves the property static at the value of the last
  key deleted (X Position: 900, the value of the key at 1 s, while the value
  at the current time had been 300). SpatialAe deletes keys in time order, so
  this is the latest key's value, and its preview shows that value before
  the commit (`tst_aeedits`, `previewWithOneKeyOrNone`).
- **Hold sides keep their ease**: setting a key to hold out leaves its
  outgoing ease unchanged (first run: sent 33 %, read 16.67 %). It has no
  effect, so SpatialAe and the Bridge no longer compare the ease of a Hold side.
  The first run failed on this (41 PASS, 2 FAIL); the run after the fix
  passed 43 of 43.
- Commits took 0.3–22 ms in AE; the slowest was deleting keys.

## CEP fallback

The SpatialAe CEP panel (`integration/cep`, installed by
`scripts/install-cep-panel.ps1`) is built: a Node-side protocol module that
plays the server role over a pipe SpatialAe creates, and an ExtendScript reader
that returns the Bridge's JSON shape. It covers the gap the AEGP API leaves
(AE's active camera) and reads the project when the Bridge is not loaded;
it never writes. Design and the native/fallback split: [sync.md](sync.md).
Protocol: [ipc-protocol.md](ipc-protocol.md), "CEP fallback transport".

The panel's Launch SpatialAe button (`js/launcher.js`) starts SpatialAe.exe as a
detached process and is off while SpatialAe is connected.

Tested so far:

- `cep_launch_test`: the Launch button in Node with a stand-in page: finding
  SpatialAe.exe, the not-found message, its states, and that a detached process
  outlives the one that started it. **Not tested** inside After Effects.
- `tst_cepprotocol`: the panel's protocol module (Node) against SpatialAe's
  listening client: handshake with pid check, method list, Unicode, a read
  the parser accepts, fingerprints that agree with the sync planner, errors,
  `host_busy` after 4 s, goodbye. **Passes** (Debug and Release).
- The ExtendScript reader was run against fake After Effects objects in
  Node (every method, paging, partial reads, separated dimensions, errors).
  This checks its code paths, **not** After Effects' answers.
- **In After Effects 26.3** ([sync-live-ae26.3.txt](../tests/fixtures/ae-measurements/sync-live-ae26.3.txt)): the panel loads (unsigned,
  PlayerDebugMode=1), passes SpatialAe's peer checks (CEPHtmlEngine.exe under
  AfterFX.exe, `process.pid` equal to the pipe peer), refuses
  `ae.applyEdits`, and `SpatialAe.exe --ae-cep-test` passes 25/25 on an 8-layer
  comp: project info, every layer, settings and `ae.compState` equal to the
  native read. It reconnected by itself after AE restarted. AE's time: CEP
  read 14–26 ms vs native 0.7–1.9 ms; CEP compState 4–5 ms vs native under 1 ms.
- Fixed from that run: item count (the Bridge counts the root folder), the
  active item's type (a chained `?:` over `instanceof` gave "footage" for a
  comp in ExtendScript), and AE's hidden default camera.
- **Not yet tested:** cameras, lights, text and shape layers through the
  panel; the active camera in a comp with camera layers; live sync with the
  panel as the only link.

The ExtendScript probes (`probe1-5.jsx`, run from AE's Scripts menu) already
read comps, layers, transforms, cameras and keyframes with interpolation. They
are the basis of [coordinate-systems.md](coordinate-systems.md) and
[animation.md](animation.md). They did not test a CEP panel, writing through
CEP, or change detection.

## Limits of this verification

- **One environment.** One AE version (26.3) on one Windows machine,
  measuring scratch layers created by the PoC, plus whatever the user's AE had
  loaded.
- **Not tested:**
  - layer ids across save and reopen of more than one project (one
    project kept its comp and 8 layer ids across Save As, quit and reopen);
  - text, shape and 3D-model layers;
  - time-remapped or stretched layers;
  - layers inside precomps;
  - effects;
  - spatial Bezier written through `AEGP_SetKeyframeSpatialTangents` on 2D
    layers;
  - roving keyframes;
  - the auto-Bezier / continuous flags;
  - writing to a key that has an expression;
  - large projects (performance);
  - AE's own Undo with nested or failed groups.
- **The 28 checks** are those in `IntegrationPoc.cpp`.
- **UI checks were made by eye.** The menu click, History entries and undo
  result were confirmed from screenshots; the logs record their effects.
