# ADR 0002: Camera rigs as native scene objects

- Status: **Accepted** (2026-12-21); implementation in phases (below)
- Date: 2026-12-21, revised the same day after review (control-null proof,
  parent scaling, persistence, commit validation)

## Revision (2026-12-22): one layer per rig, expanded on Commit

Requested by the user after using Phase B. It replaces D1, D2, D3 and D8 for
camera rigs; the proofs (D4 to D6) and the store (D7) stay in use.

- A rig is one object (`camera::CameraRig`), shown as one layer in the Scene
  panel and the Timeline, with every control on it, keyed there, and trimmed
  by its in and out points. It is not a chain of SpatialAe layers any more.
- Commit expands it into the null hierarchy and camera of D2
  (`sync::expandRigForCommit`) and the rig itself stays as it was. A later
  commit replaces those layers.
- Only layers SpatialAe created and tagged (`spatialae:bakedOutput`, by layer id, in
  SpatialAe's own store) are hidden. The tag is not in the AE project: a comp
  opened on another computer shows them as ordinary layers.
- Cost: a rig cannot be parented, picked in the viewport or moved with the
  gizmo; navigating while looking through it, and its Inspector, move it.
  Changes made in After Effects to the created layers are lost on the next
  commit of that rig.
- "Write Keys" is gone.

## Revision (2026-12-23): motion layers ("virtual nulls")

Requested by the user: what editors do by parenting a camera to a stack of
nulls, on one rig layer.

- Every animatable rig value takes any number of extra tracks
  (`camera::RigMotionLayer`; + beside the value). The value is its own track
  **plus** the sum of the layers that are on. A layer has a name, an on/off
  switch, a value or keys, and its own row and curve. Its keys are in the
  rig's animation container under `<value>#<layer id>`, so undo, retiming,
  easing and saving treat it like any other track (`cameras.json` version 3).
- Steering the rig, or typing a whole value, changes the value's own track.
- Commit (`sync::rigLayerChain`) gives every layer that is on its own null,
  tagged `spatialae:part=motion` and hidden like the rest of the rig. It sits where
  adding equals parenting: Position and Point above the root; Azimuth and
  Elevation above their control null; Distance, Truck and Pedestal above the
  head; Head Pan, Head Tilt and Tilt above the camera's tilt; Roll next to
  the camera. The null's keys are the layer's keys, eases included.
  `tst_nativerigs` compares camera and rig at every frame, for each mode and
  three pixel aspects.
- Free and Advanced rigs with Roll layers get one more null ("Tilt"), because
  the camera's own X and Z Rotation cannot have a null between them.
- Not carried by nulls, summed on the camera: Zoom, Focus Distance and
  Aperture, and Point and Roll of a Free rig that looks at its target. Linear
  tracks keep their keys; two or more eased tracks become one key per frame,
  and Commit says so. A keyed Progress is baked, as before.
- The preview keeps a sum inside the value's range (Distance at least 1 px);
  the nulls in After Effects do not.
- Not tested in After Effects.

## Context

User testing of the rig / motion path / keyframe work showed that camera rigs
do not behave like objects of the scene: they cannot be picked, moved with the
gizmo, rotated or parented; a motion path is a separate mode that switches the
rig's own controls off; and the way to After Effects is a per-rig **Write
Keys** that bakes most rig animation into one key per frame. The Graph Editor
is slow while dragging, and the Timeline has no box selection.

This record is the audit (Phase A), the root causes, the architecture, the
proofs and validation rules it rests on, and the migration plan.

## Audit: how it works today

### Scene state is derived from After Effects, not owned by SpatialAe

`SceneViewModel` keeps the last AE read (`sync::AeCompSnapshot`) and the
pending edits (`sync::AeEditSession`). Every edit and every playhead change
rebuilds the whole `scene::SceneData` from them:
`aeSnapshotAtTime` → `importAeComp` (all layers, matrix checks) → tree reset
when needed → `rebuildDrawing` → `rebuildTimeline` → `sceneChanged` →
`rebuildInspector`. `SceneData` is a *view* of "AE snapshot + pending edits".
The one SpatialAe-made thing it can show is a **pending new layer**
(`AeEditSession::createLayer`: a camera or null with a negative id, added to
the snapshot before import, taking the same edits as real layers) — but those
are cleared by the next read and committed with every other pending edit.

### So rigs were built as a parallel system

| Concern | AE layers | Camera rigs |
| --- | --- | --- |
| Store | `AeCompSnapshot` + `AeEditSession` → `SceneData` | `camera::CameraSetup` in `ui::CameraRigs`, `%LOCALAPPDATA%\SpatialAe\cameras.json`, keyed `<project path>#<comp id>` |
| Pose | AE transform values, parent | derived from mode parameters; **no transform, no parent, no rotation** |
| Selection, Scene panel, Inspector | shared | separate (`selectedRig`, "Camera Rigs" list, `RigInspector`) |
| Viewport | picking, box select, gizmo | none: steered only by looking through it |
| Keys | `anim::Keyframe` | `anim::Keyframe` (same type and sampler), separate edit path |
| Undo | `AeEditSession` | whole-`CameraSetup` copies; interleaved by serial; **no redo anywhere** |
| To AE | Commit | Apply (one frame) or Write Keys (path keys, else baked) |
| AE mapping | `SyncInfo.hostLayerId` | **none**: each Write Keys to "New camera" adds a camera |

### Motion path is a mode, not a feature

`RigMode::Path` replaces Free / Orbit / Advanced. Switching to it without a
path silently builds a Dolly In preset; applying any preset forces Path mode.

### Graph Editor and Timeline: where the time goes (from code; to be measured)

One handle-drag mouse move: an edit (AE: full comp re-import, drawing,
timeline, Inspector rebuilds; rig: `CameraSetup` copy + deep compare) →
`KeyframeEditor::changed` → `keys.graph()` resamples every curve into a
`QVariantMap` for JavaScript → full `Canvas` repaint → the Timeline's
`rebuildRows()` (`rows()` / `trackKeys()` for every track, `JSON.stringify`).
Handles are not selectable; the Timeline has no box selection.

### Persistence today

The store key `<project path>#<comp id>` fails in three real cases: **Save As
/ rename** (path changes: the rigs vanish), **unsaved projects** (all share
`(unsaved project)#<id>`, and comp ids restart in every project: rigs can
attach to the wrong comp), and **duplicated comps** (new id: no rigs).

## Root causes

1. **SceneData is not authoritative**: rebuilt from AE state on every change,
   so native objects cannot live in it.
2. **Rigs have no transform**: their pose is a function of mode parameters.
3. **The motion path is an exclusive mode.**
4. **Rig controls do not map onto AE properties**, so committing needs baking,
   and nothing records what was generated.
5. **Every key edit is a full refresh**, through QVariant and JavaScript.
6. **Two undo histories, no redo.**
7. **Comp identity is a file path and an id that is only unique per project.**

## Decisions

### D1. Native objects are virtual After Effects layers

A native object (rig part, control null) is stored exactly as an AE layer
would be: an `AeLayer` record with AE property values and AE keyframes
(`AeKeyframe`: times, values, interpolation, temporal eases, spatial
tangents, flags) in AE units and AE spaces, with a parent id.

- They live in a persistent `sync::NativeLayers` store per comp (not in the
  edit session, so a new read does not clear them and the toolbar Commit does
  not send them). Ids are negative and never reused; they are kept apart from
  the edit session's temporary new-layer ids.
- Every rebuild adds them to the snapshot before import, the way pending new
  layers are added today. From there **everything is shared**: AE sampling
  rules, `aeTransformToSpatial`, matrix composition, `SceneData` objects,
  selection, picking, box select, gizmo, Scene panel, Inspector rows,
  Timeline keys, `KeyframeEditor`, undo.
- Edits use the same operations as AE layers (value, key, delete key,
  interpolation, parent, name, switches), applied by the same code to the
  native store.
- **Why AE values and not SpatialAe values:** a top-level layer's SpatialAe local
  transform includes the comp-centre offset and a parented one's does not, so
  re-parenting changes SpatialAe numbers while AE numbers stay the same (proved in
  `tst_controlnullmath`, `identityAtRest`). Storing AE values makes
  re-parenting, commit and re-commit copies, not conversions.
- **Commit is a copy**: the generated AE layers receive the native layers'
  values and keys verbatim. What SpatialAe previews is what AE gets, by
  construction; validation (D4) checks the remaining assumptions.
- No AE connection needed: a "local comp" (settings only, its own identity,
  D7) holds native layers like an AE comp.

### D2. A rig is a template of native layers plus friendly controls

A rig is a `RigDescriptor` (id, name, mode, optional motion path, lens
display preferences, sync map) that owns a fixed hierarchy of native layers.
The Scene panel shows the rig as **one** object (expandable to its parts);
the Inspector shows its controls; each control **is** one property of one of
its layers, through an affine map `ae = a·control + b`:

| Control | Layer property | a | b |
| --- | --- | --- | --- |
| Rig Position X / Y / Z | Root null Position | AE comp space | — |
| Rig Rotation X / Y / Z | Root null X / Y / Z Rotation | 1 | 0 |
| Rig Scale | Root null Scale | 1 | 0 |
| Pan (Free) | Pan null Y Rotation | −1 | 0 |
| Tilt (Free) | Camera X Rotation | +1 | 0 |
| Azimuth | Azimuth null Y Rotation | −1 | 0 |
| Elevation | Elevation null X Rotation | −1 | 0 |
| Distance | Camera (Orbit) or Head (Advanced) Position Z | −1 | 0 |
| Truck | Head Position X | 1 / PAR | 0 |
| Pedestal | Head Position Y | −1 | 0 |
| Head Pan | Head null Y Rotation | −1 | 0 |
| Head Tilt | Camera X Rotation | +1 | 0 |
| Roll | Camera Z Rotation | −1 | 0 |
| Zoom, Focus Distance, Aperture, Blur Level, Depth of Field | Camera properties | 1 | 0 |

Signs come from the axis change `A = diag(1, −1, −1)`: `A·Rx(θ)·A = Rx(θ)`,
`A·Ry(θ)·A = Ry(−θ)`, `A·Rz(θ)·A = Rz(−θ)`; `1/PAR` because a null's children
are positioned in comp pixels (`coordinate-systems.md`). An affine map keeps
key times, interpolation types and influence; it multiplies speeds and
spatial tangents by `a`. So keys on a control are exactly keys on the
property, and the Graph Editor shows the control's own units.

Layers per mode (parent → child; all nulls 3D, Anchor Point 0, Video off):

| Mode | Layers |
| --- | --- |
| Free | Root → Pan → Camera (one-node) |
| Free, look-at | Camera (two-node) only; Position from Rig Position, Point of Interest from the target (D4) |
| Orbit | Root (pivot) → Azimuth → Elevation → Camera (one-node, Position (0, 0, −distance)) |
| Advanced | Root → Azimuth → Elevation → Head (Position (truck/PAR, −pedestal, −distance)) → Camera (one-node) |

Changing mode replaces the template (one undo step), keeping the camera pose
at the playhead (as `camera::withMode` does today); keys of controls the new
mode does not have are kept on the descriptor and restored if switched back.

Navigation (orbit, pan, dolly, fly while looking through a rig) and the gizmo
edit these properties through the same edit API, so they key them when the
stopwatch is on.

### D3. Motion path as an optional rig feature

- "Motion Path" can be turned on for any rig. The spline is the **Root
  null's Position**: path points are its Position keys, with spatial tangents
  — the AE-native representation of a camera move along a curve. In Free the
  camera travels along it; in Orbit / Advanced the pivot does and the boom
  comes with it.
- Spatial editing (points, tangents) stays in the viewport and the path's
  Inspector section; temporal easing stays in the Timeline / Graph Editor.
- **Path Progress** (0–100 % of the path's **arc length**, keyable) is
  offered as a control. It is not an AE property: with Progress keyed, the
  Root Position keys are generated from the fixed spline and the Progress
  keys (D4, "Progress"), and regenerated whenever either changes.
- **Animation presets** write ordinary keys on the selected rig's controls
  (Orbit → Azimuth; Dolly In → Distance; Truck → Position; Flyover → a path
  plus Progress). They never change the mode. Preview plays the SpatialAe
  timeline only.

### D4. Commit validation: what is exact, what is not

Commit copies native layer values and keys (D1). Validation proves the two
things that copying relies on, then checks the result in AE.

**V1 — control ↔ property maps** (unit test, every control of every mode):
for keys made on a control, sampling the control and mapping the value equals
mapping the keys and sampling the property, at every frame, to 1e-9.

**V2 — the rig's controls give the camera pose the layer chain gives**
(unit test, every frame of each test rig, PAR 1.0 / 0.9091 / 1.3333):
the camera world matrix from the rig maths (`camera::rigPose`, the
navigation formulas) equals the product of the native layers' SpatialAe matrices
(`aeTransformToSpatial`, plus the measured two-node look-at rule), position to
1e-6 px, orientation to 1e-6°, Zoom to 1e-9 relative. Rotation orders, with
`R_ae = Rx(o.x)·Ry(o.y)·Rz(o.z)·Rx(r.x)·Ry(r.y)·Rz(r.z)` per layer (measured):

| Mode | SpatialAe rig rotation (camera local → world) | Chain in AE axes |
| --- | --- | --- |
| Free | `Ry(pan)·Rx(tilt)·Rz(roll)` | Root `R_root` · Pan `Ry(−pan)` · Camera `Rx(tilt)·Rz(−roll)` |
| Free, look-at | look-at (horizontal X) · `Rz(roll)` | two-node rule `[x y z]` · Camera `Rz(−roll)` |
| Orbit | `Ry(az)·Rx(−el)·Rz(roll)`, position `pivot + Ry(az)·Rx(−el)·(0,0,d)` | Root · Azimuth `Ry(−az)` · Elevation `Rx(−el)` · Camera at `(0,0,−d)`, `Rz(−roll)` |
| Advanced | `Ry(az)·Rx(−el)·Ry(hp)·Rx(ht)·Rz(roll)`, position `pivot + Ry(az)·Rx(−el)·(truck, ped, d)` | … · Head at `(truck/PAR, −ped, −d)`, `Ry(−hp)` · Camera `Rx(ht)·Rz(−roll)` |

Two layers are needed where AE's per-layer order (X outermost) cannot give
`Ry·Rx`: azimuth before elevation, pan before tilt, head pan before head
tilt. The look-at case also needs: SpatialAe's look-at equals AE's measured rule,
including AE's exact-vertical convention (`x = +X` when the view is exactly
parallel to Y), tested on both sides of the singularity.

**V3 — After Effects agrees** (after Commit, from the Bridge's read-back):
every written value and key reads back equal (existing verify step; AE stores
single precision, so 1e-3 px and 1e-4°), and each generated layer's AE
`toWorld()` matrix equals SpatialAe's chain to 1e-3 px. Failures are reported per
layer and property.

**Exact (no approximation):** Free, Orbit and Advanced rigs and their Root
transform at any PAR; key times, Linear / Bezier / Hold, temporal eases
(speed × `a`, influence unchanged), spatial tangents of the Root Position;
Zoom; Depth of Field, Focus Distance, Aperture, Blur Level; parenting to any
layer whose chain is supported (`coordinate-systems.md`: nested parents,
non-uniform scale and shear for layers, non-square pixels).

**Exact under conditions, approximation or bake otherwise:**

| Case | Exact when | Otherwise |
| --- | --- | --- |
| Keyed Path Progress | Progress is monotonic within each pair of keys (no overshoot). Then Root Position keys are placed at the Progress key times and at the path points passed between them; the spline is split exactly there (de Casteljau at the arc-length parameter); each piece's temporal ease is the Progress ease split at that time (a cubic split, which AE's speed / influence form represents) scaled by the piece's length | overshoot (negative speed along a spatial path is not representable): per-frame keys, with consent |
| Free look-at at a fixed point, or at keyed target values | always (Position and Point of Interest are in the same parent space) | — |
| A target that follows a layer (look-at, or "follow position" pivot) | the layer does not move relative to the rig's parent | Point of Interest / pivot keys per frame, with consent; or, as an option, an expression (not tested) |
| Pivot **parented** to a layer | always (it inherits that layer's rotation and scale, as AE parenting does) | — |
| Path aim "along the path" | at the path's keys | between keys an approximation; per-frame keys with consent |
| Camera under a scaled parent (Root Scale ≠ 100 %, or a scaled ancestor) | after the measurement below confirms SpatialAe's rule | until then: committed as is, flagged "not verified in AE" |
| Key times not on frames | — | moved to the nearest frame, listed |
| Values beyond single precision | — | AE rounds to float (≈ 1e-4 px at 1000 px) |

Nothing is ever baked or approximated without the commit plan listing it and
the user agreeing.

**Commit transaction** (`sync::AeRigCommit`):

1. Validate the rig: every value finite and in AE's ranges; supported
   interpolation; parent chain valid and not circular; V1 / V2 hold for this
   rig at every frame of the comp; list every inexact case.
2. Plan: layers to create or update, properties and keys per layer, the
   inexact list. Shown to the user; nothing is written before they confirm.
3. Apply in one AE undo group: create layers (`AEGP_CreateNullInComp`,
   `AEGP_CreateCameraInComp`; one-node via `AEGP_SetLayerFlag`
   `LOOK_AT_POI` off — not tested), parents, values, keys, interpolation.
4. Read back and verify (V3).
5. On failure: delete the layers this commit created (`AEGP_DeleteLayer`,
   UNDOABLE in `AE_GeneralPlug.h`) in the same group and report the failed
   step. The SDK has no programmatic undo, so changes to layers that already
   existed cannot be rolled back by SpatialAe; the report says so, and AE's
   Edit > Undo undoes the whole group.
6. Record the mapping (D7).

**Re-commit** updates the same layers: only properties SpatialAe generates are
written; keys are replaced only on those properties. A generated layer
changed in AE since the last commit is a conflict, shown before writing. A
deleted one marks the rig "missing in AE"; the next commit offers to recreate
it. A rename in AE is kept (identity is the layer id).

**Removed from the normal workflow:** Write Keys and "Apply to AE camera".

### D5. Automatic control nulls — algorithm and proof

**Proved in `tests/unit/tst_controlnullmath.cpp`** with the measured layer
conventions and AE sampling (not a model of them):

1. *Identity at rest.* A null with Anchor Point = Position = `P`, no rotation,
   100 % scale has the AE matrix
   `S⁻¹·T(S·P)·I·I·T(−S·P)·S = I` for any PAR, so it is the identity in its
   parent's space. Parenting a layer to it changes none of that layer's AE
   values and not its world pose — at PAR 1.0, 0.9091 and 1.3333, top level
   and under a rotated, non-uniformly scaled, anchored parent (to 1e-7).
2. *Continuity.* Base: a layer with two eased Position and Y Rotation keys and
   a static X Rotation. Edits: a requested pose (move **and** turn about the
   rig) between the keys, after the last key, and both on the same null; at
   PAR 1.0 and 0.9091, top level and under a uniformly scaled rotated parent.
   Checked: world **position and orientation** equal the request at each
   edit (1e-6 px, 1e-7°); equal the base before the first control key, at the
   rest keys, and over the original keys when only the extension was edited;
   **velocity and angular velocity** have no jump at any control key or base
   key (finite differences, h = 1e-5 s: below 0.05 px/s and 1e-4 rad/s; a
   real jump is hundreds).
3. *The checks can fail.* Linear (not eased) control keys produce a velocity
   jump above 100 px/s at the rest key (`linearRestKeysJump`); moving the
   null's Anchor Point by 1 px fails the pose checks by exactly 1 px (1.5 px
   under the 150 % parent) — run as a mutation check while writing the test.
4. *A real limit.* Under a **non-uniformly** scaled parent, a pure move can
   be put on the null exactly, but a turn cannot: it would need shear in the
   null (`nonUniformParentScaleShears`). AE has the same limit.

**Why velocity is continuous.** World `W(t) = P·C(t)·B(t)` (parent, control,
base). `W' = P·(C'·B + C·B')`. Every control key is Easy Ease (speed 0 on both
sides), so `C' = 0` at control keys and `C` is constant (identity) outside
them; between keys `C` is a smooth Bezier. Hence `W'` is continuous wherever
the base's `B'` is. Where the base itself has a velocity jump (linear base
keys), the result has exactly that jump — no new one. This is also why the
null's keys are eased by default: a linear key there would add a jump.

**When a control null is used.** Automatic nulls on; the user changes a
rig's **Root Position or Rotation** (Inspector, gizmo, viewport) at time `t`;
that property has at least two keys; there is no key at `t`; `t` is between
two keys or outside the keyed range. Otherwise the change keys the property
as usual. Rig controls (Azimuth, Distance, Zoom, …) are always keyed
directly; a rotation offset on a null is not exact for them in general.

**Algorithm.**

1. If the rig's Root is already parented to its control null `C`, reuse it.
   Otherwise create `C` (native null, "`<Rig>` Control"), parent it where the
   Root was, and parent the Root to it. `C`'s Anchor Point = Position = the
   Root's Position at `t` (AE values, the Root's parent space). By (1) the
   Root's values and world pose do not change.
2. Rest keys on `C` (value = its rest Position, rotation 0) at the base keys
   either side of `t` — only the last base key when `t` is after the range,
   only the first when before — unless `C` has keys there already.
3. The key at `t`: `C`'s local matrix `Pinv · W_requested · B(t)⁻¹`,
   decomposed with the pivot fixed at the Anchor Point (`math::decompose`) and
   converted to AE values (`spatialTransformToAe`, Euler solution nearest the
   previous key). Refused, with the reason shown, when the decomposition is
   not exact (shear: a turn under a non-uniformly scaled parent) or its scale
   is not 100 %.
4. All `C` keys Easy Ease. Further qualifying edits key the same `C`. A new
   null only by an explicit "New Control Null".
5. Creation, re-parenting and keys are one undo step.

**Afterwards.** `C`'s keys are ordinary keys. Rest keys follow retimes of the
base key they are tied to. Deleting all of `C`'s non-rest keys removes `C` and
re-parents the Root in the same step (world pose unchanged by (1)).
Deleting a rest key is allowed and noted (continuity there is no longer
guaranteed). Turning automatic nulls off affects only new edits. The
existing AE "offset nulls" use the same core function (`sync::controlNullPlan`)
so both behave alike.

### D6. Parent scaling

There is no limitation compared with AE hierarchies:

- A rig's **Root has Scale**, like any AE null (it is one), and a rig can be
  parented to any layer, scaled or not. Below the Root, the mode layers have
  no Scale control (AE cameras have none; scaling the Azimuth or Elevation
  null would only duplicate Root Scale).
- Because a rig **is** its layer chain (D1), SpatialAe evaluates scaled parents
  with the same verified rules as any layer: positions below the scale are
  scaled (Root Scale 200 % doubles Distance, Truck and Pedestal in world
  space); non-uniform scale shears rotated children, as in AE. Zoom is a lens
  property and is not scaled.
- **One open fact**: how AE builds a *camera's* view under a scaled parent is
  not measured (`coordinate-systems.md`: "Cameras and lights under a scaled
  parent: Not tested"). SpatialAe currently projects through the full matrix.
  Before rigs claim exactness there, a reference measurement is needed (a
  comp with a camera under 50 %, 200 % and (200, 100, 100) % nulls; the
  Bridge's read of `toWorld` and a few projected points). Until then the
  commit plan flags "camera under a scaled parent: not verified in AE".
- Control nulls (D5) under a non-uniformly scaled parent take moves, not
  turns (proved limit above).

### D7. Persistence: native data stays with the right comp

**Identity.** Each comp that holds native data gets a **SpatialAe comp id** (a
random UUID). Native data is stored under that UUID, never under a path or an
AE item id alone. The UUID is kept in two places:

- in the AE project: a tag line `[SpatialAe comp <uuid> item <id>]` appended to
  the comp's **comment** (`AEGP_SetItemComment`, UNDOABLE; the only
  per-item text the AEGP API offers — there is no XMP or metadata call). The
  rest of the comment is kept byte for byte. It is written the first time a
  native object is created in that comp, after a one-time explanation, and
  is visible in AE's Project panel "Comment" column;
- in the local store (`%LOCALAPPDATA%\SpatialAe\native\<uuid>.json`, one file per
  comp, written atomically with `QSaveFile`, with the previous version kept as
  a backup), together with a fingerprint: project path and name at the last
  save, comp item id, name, size, PAR, frame rate, duration, and the AE layer
  ids the data refers to.

**Resolution when a comp is read** (UUID `U` and item id `I` from the tag):

| Case | Result |
| --- | --- |
| `U` known, `I` = stored id | the same comp (also after Save As, rename, move, reopen) |
| `U` known, `I` ≠ stored id, and another comp in the project has the tag with the stored id | **a duplicate**: ask "Copy the rigs of `<comp>` / Start empty"; either way this comp gets a new UUID |
| `U` known, `I` ≠ stored id, no other comp has it | the project was imported or rebuilt (ids renumbered): ask to attach; on yes, the stored id is updated |
| no tag, legacy (version ≤ 2) data matches path + id **and** the fingerprint | migrated, then tagged |
| no tag, nothing matches | no native data (nothing is guessed) |
| `U` unknown (data deleted or another machine) | no native data; the tag is kept |

Switching projects or comps only changes which UUID is loaded; a comp is
never given data stored under another UUID without the user choosing it.

**Nothing disappears silently.** Native data is never deleted automatically.
Data whose comp is not found is listed in "Unattached SpatialAe data" with Attach
to this comp, Export and Delete. Local comps (no AE) have their own UUID.

**Limits, stated:** the data travels with the AE project only as its UUID;
the rigs themselves are on this computer (moving them with the project is a
separate decision: an export file, or committed layers). Tagging a comp is a
change to the AE project (one undoable step, the project becomes unsaved).
Finding "another comp with the tag" needs a new Bridge query over the
project's comps. The comment write and the duplicate detection are **not
tested** in AE.

### D8. Edits, undo / redo and refresh

- One `undo::History` (command stack with **redo**) for AE edits, native
  layers and rig descriptors; one user action = one entry.
- Incremental rebuilds: edits name the layers they touch; only those are
  re-imported and re-sampled; a playhead change re-samples animated layers
  only.
- Interactive drags preview at display rate and record one entry on release.

### D9. Graph Editor and Timeline

- **Measure first**: per-stage timing (`QElapsedTimer`, logged) on a 500-key
  stress fixture; targets set from the numbers.
- A C++ `QQuickItem` graph (`GraphView`) drawing from `KeyframeEditor`
  directly, re-sampling only changed curves.
- Selection of keys **and handles**; box select of both; Shift adds, Ctrl
  toggles, Esc / empty click clears; dragging one selected handle moves all
  selected handles by the same influence / speed change; Shift axis lock;
  readout; 12 px hit targets with small drawn handles; zoom / pan on both
  axes; auto-fit.
- Timeline box select across rows; a press on a key never starts a box; a
  key drag starts after a few pixels; group moves keep relative timing;
  duplicate (Ctrl+D) besides copy / paste / delete.
- F9 / Shift+F9 / Ctrl+Shift+F9 in both panels (no conflicts in
  `ShortcutRegistry`).

## Migration plan

Each phase builds, passes all tests, is checked in the running app and updates
the docs before the next.

| Phase | Scope | Done when |
| --- | --- | --- |
| **B** First-class rigs | `NativeLayers` merged into every rebuild; native edits through the shared edit operations; rig descriptors and templates; one undo / redo history; rigs as scene objects (Scene panel, selection, picking, gizmo, rename, delete); v2 rigs migrated to templates (same pose at the playhead; layer targets become "follow position" pivots, flagged for commit); D7 identity for local comps and AE comps (tag writing behind the Bridge capability) | create / rename / move / rotate / scale / select / delete / save-and-reload a rig with no AE connection; old rigs load; V1 / V2 pass; all tests green |
| **C** Unified keyframing | rig controls keyed through the shared key API; stopwatches in the normal Inspector; rig rows in the Timeline like layers; presets as key generators; motion path as a feature (Root Position keys, Progress); Write Keys / Apply removed | every control keyable from creation; presets produce editable keys; viewport follows scrubbing |
| **D** Control nulls | `sync::controlNullPlan` for rigs and AE layers | `tst_controlnullmath` scenarios on real rigs; undo / redo; setting off |
| **E** Graph Editor and Timeline | profiling; `GraphView`; handle selection; multi-handle drags; Timeline box select; duplicate | measured drag latency within the target; selection tests |
| **F** Commit to AE | `AeRigCommit` plan / apply / verify / rollback; re-commit; Bridge: one-node cameras, comment tag, comp tag query, layer delete | V1–V2 unit tests; then **you** test in AE (V3 and the "not tested" items) |

## Implementation status

| Piece | State |
| --- | --- |
| D5 proofs (`tst_controlnullmath`) | done; passes; mutation-checked |
| D2 / D4 V1–V2: rig layer chains, control maps, `anim::affineKeys` (`core/Sync/AeRigLayers`, `tst_rigaelayers`) | done; passes; mutation-checked (azimuth sign) |
| D1 core: native layers in `AeEditSession` (kept through Discard and new reads, out of plan / verify / count / recovery file, no AE child of a native layer), redo, merged steps (`beginGroup(true)`), `dropLastStep` | done; unit-tested |
| D7 store: one file per comp (`core/Sync/NativeStore`, `<data>/native/<uuid>.json`, `.bak` fallback), fingerprint match (project path + comp id + size + PAR; a renamed comp still matches), Attach (`SceneViewModel::attachNative`) | done; unit-tested (`tst_nativerigs`, `tst_sceneviewmodel`); the AE comp comment tag is **not implemented** (needs a Bridge op), so Save As, a duplicated comp and unsaved projects across sessions need Attach; Attach has an API but no panel yet |
| Rig descriptors on native layers (`core/Sync/NativeRigs`: `spatialae:` tags, read, create, write per control with keys, mode change with a stash, remove) | done; unit-tested (`tst_nativerigs`, 25 cases at three pixel aspects) |
| Editor wiring: `CameraRigs` reads native rigs from the layers at the playhead and writes every change through to them (one undo history with AE edits; steering merged per gesture); stopwatch and key buttons key the mapped layer property; Apply / Write Keys bake through the layer chain; native rigs drawn by the scene, not as rig overlays; Timeline shows their layers instead of rig rows | done; unit-tested (`tst_sceneviewmodel`); checked in the app (create, edit, undo / redo, reload) |
| v2 migration: non-Path rigs in `cameras.json` become native layers once, after a copy `cameras.v2-backup.json`, as no undo step; postponed while AE edits are pending; Path rigs stay in `cameras.json` (Phase C) | done; unit-tested |
| UI: Edit > Redo Edit (Ctrl+Shift+Z) and a toolbar Redo; double-click on a rig's layer opens the rig; `--data-dir` keeps rigs in test runs | done; checked in the app |
| Known limits of Phase B: a layer target is placed where the layer is (aim again to follow it); a parented rig cannot change mode or be steered by position / target (its gizmo moves it); point keys convert exactly only when all axes share one ease; the "Camera Rigs" list, `RigInspector` and Write Keys are still there (Phase C / D replace them) | documented |
| Unified commit (Phase F, first part): the main Commit copies every rig layer to AE as new layers with all values, keys and parents (`AeEditSession::withNativeAsNew`, one plan and verify with the other edits); afterwards the rig lives on the AE layers, its `spatialae:` tags kept beside them (`AeEditSession::aeLayerTags`, saved per comp as `aeTags`, `sync::committedLayerTags`); edits to a committed rig are ordinary pending AE edits; Write Keys and Apply removed from the rig Inspector for layer rigs (kept for Path rigs, which are not layers yet). Bridge: `createLayer` `twoNode` / `separatePosition`, `deleteLayer` | done; unit-tested against a simulated AE (`tst_nativerigs`); Bridge built, **not tested in AE**. Not built: rollback of a partly applied commit (AE's own Undo reverts it), the plan confirmation dialog, the comment tag |
| Delete (layers, rigs, keys): `AeEditSession::deleteLayers` (pending AE deletion, undoable; native layers removed), `sync::deleteLayersWithRigs` (a rig part takes its rig; children unparented keeping their place; a rig aimed at a deleted layer keeps its point) | done; unit-tested; checked in the app |
| Shake: a setting of the rig, applied after its motion; committed on the output camera only, as baked keys or `wiggle()`, never on the rig's controls ([rig-presets.md](../rig-presets.md)) | done; unit-tested; not tested in After Effects |
| Images made 3D are native layers with a tag, as model layers are; unlike those they are committed ([image-to-3d.md](../image-to-3d.md)) | done; unit-tested; not tested in After Effects |
| Phases C, D, E and the rest of F | not started |

## Consequences

- The rig model, the native data file format and several panels change; old
  rig files are migrated, not dropped.
- `RigInspector` and the "Camera Rigs" list are replaced by the normal
  Inspector and Scene panel.
- AE output is a structured hierarchy (nulls + camera), as AE editors build
  by hand; per-frame keys remain only for the listed inexact cases, with
  consent.
- Writing a tag into the comp comment is a deliberate, visible project change.
