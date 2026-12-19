# After Effects integration: capability matrix

Host: **After Effects 26.3** (Windows x64). SDK: **After Effects Plug-in SDK 27.0.0**.
Measured with the proof-of-concept AEGP `RAF3D_IntegrationPoc.aex`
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
| Read composition | **Verified** | Not yet tested | Comp settings, layer count and AE's default camera distance (2666.67 for 1920 wide). |
| Read layers | **Verified** | Not yet tested | Enumeration, object type, AE layer id, 3D and null flags, parent. Layer name needs the source-name fallback. |
| Read transforms | **Verified** | Not yet tested | All transform properties with match names and keyframe counts, plus the layer-to-world matrix. |
| Read cameras | **Verified** | Not yet tested | Camera type, film size, zoom, focus distance; light type, intensity, cone angle. |
| Write transforms | **Verified** | Not yet tested | Position, rotation X, orientation and camera zoom set and read back exactly. |
| Write keyframes | **Verified** | Not yet tested | Batch add on 3D spatial, 3-dimension and 1D properties; time and value round-trip. |
| Preserve interpolation | **Verified** | Not yet tested | Linear, Bezier, hold, eases and spatial tangents round-trip and survive value edits. |
| Detect project changes | **Partially supported** | Not yet tested | No change event; idle polling and the command hook only catch coarse changes. |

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
    An out-of-range value is **silently clamped to 1, with no error**, so RAF 3D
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
| Connection to RAF 3D (named pipe) | **Verified** | `RAF3D_Bridge.aex`; see [ipc-protocol.md](ipc-protocol.md). |
| Main-thread requests from RAF 3D | **Verified** (read-only) | Idle-hook dispatch; see below. |
| Read the active comp into RAF 3D (`ae.readComp`) | **Partially supported** | Verified live on two comps (20 layers): cameras, lights, parent chains, shear, text, shape, 2D layers. Not reproduced: auto-orient along path, orient towards camera. The 0.9091 pixel aspect comp is not yet read live. See below. |
| Active camera | **Partially supported** | No AEGP API outside rendering; RAF 3D applies AE's rule (topmost camera that is on at the current time) and labels it "derived". Matched on the live comp. |
| Keyframes into RAF 3D animation | **Not yet tested** | Read as counts and expression state only; not imported as animation. |
| Reconnect across AE quit and restart | **Verified** | See below. |
| `host_busy` when AE's main thread is busy | **Not yet tested** live | Tested in-process only. |

Details:

- **Plugin loading and registration.**
  - AE 26.3 loaded the `.aex` from `Support Files\Plug-ins\RAF3D\` and called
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
  - **AE evaluates** the expression for RAF 3D: the value at 1 s was 10 after
    the expression and 0 before it. RAF 3D can therefore ask AE for
    expression values (its "host samples") without evaluating expressions
    itself.
- **Undo grouping.**
  - Each `AEGP_StartUndoGroup` / `AEGP_EndUndoGroup` pair became **one**
    Edit > History entry with the given name, for example "Undo RAF 3D PoC:
    write keyframes". This covered 3 batched properties and 15 interpolation,
    ease and tangent calls.
  - Undoing to it removed all those keyframes and kept the earlier groups'
    edits.
- **Menu integration.**
  - "RAF 3D Integration Probe" was inserted into the Window menu, sorted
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
- **Connection to RAF 3D** (`RAF3D_Bridge.aex`, 2026-12-19; logs in
  [ipc-live-ae26.3.txt](../tests/fixtures/ae-measurements/ipc-live-ae26.3.txt)).
  - The Bridge serves a named pipe from a background thread. RAF 3D's
    self-test passed in AE 26.3 in every run where AE stayed up.
  - `test.hostEcho` and `ae.getProjectInfo` ran on AE's main thread through
    the idle hook. Round trip: median under 1 ms, at most 6 ms. 1096 of 1096
    soak requests were answered in 120 s.
  - On quit, the death hook told RAF 3D ("After Effects is quitting") and
    stopped the server in about 2 ms. RAF 3D reconnected to the restarted AE
    about 1 s after the Bridge loaded.
  - A killed RAF 3D was noticed within 31 ms, and the next client was
    served.
- **Reading a comp into RAF 3D** (`ae.readComp`, Bridge 0.1.0, AE 26.3.0.87,
  2026-12-19; capture in
  [live-ae26.3-camera-null.json](../tests/fixtures/ae-comps/live-ae26.3-camera-null.json)).
  - Comp "Comp 1" (1920×1080, 59.94 fps): a two-node camera, a 3D null
    **parented to the camera**, a 2D solid. One page; AE spent 0.35 ms reading
    it and the whole request took about 1 ms.
  - All 3 layers: RAF 3D's world matrix, built from the transform values,
    equals `AEGP_GetLayerToWorldXform` (within 0.01 px). The null's name came
    back empty and its source name ("Null 1") was used.
  - The camera's zoom (1866.67 px) shows as a 54.43° angle of view, AE's value
    for that zoom.
  - With no comp active, the read fails with `not_found` and RAF 3D says so.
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
    71.3 px, as expected: RAF 3D does not reproduce auto-orient yet and says
    so.
  - **Point lights:** AE 26.3 sets "look at point of interest" on a new point
    light, but its matrix has **no rotation** (measured). RAF 3D first aimed
    it at the POI and reported a mismatch; it now aims only cameras and spot
    (and, unmeasured, parallel) lights.
  - **Text layers** report their content bounds, which start left of and
    above the layer origin (here −645, −247 to 650, 33 px); RAF 3D keeps the
    offset (`LayerData` left/top).
  - **Not yet read live:** "Read Test D1" (0.9091 pixel aspect, 29.97 fps).
    Non-square pixels are covered by unit tests on AE-measured matrices.
- **Idle hooks run during modal dialogs.** While AE showed its modal
  "Crash in progress" error dialog, the idle hook kept running and answered
  548 of 548 main-thread requests. The SDK does not document this. Other
  dialogs are not tested. Any method that writes to the project must first
  check that AE is in a safe state; see [ipc-protocol.md](ipc-protocol.md).

## CEP fallback

No CEP panel exists yet, so every CEP cell is **Not yet tested**.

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
  - layer ids across save and reopen;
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
