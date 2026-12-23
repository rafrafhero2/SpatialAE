# SceneData

`SceneData` (`core/Scene/`) is the authoritative scene inside SpatialAe. It is plain
C++ on Qt Core only: no QML, no renderer, no After Effects. The viewport, the
UI and the AE integration read it and change it through its API; none of them
own scene state.

Status: implemented and unit-tested (Milestone 2, first step). Not yet wired
into the application or the viewport; the viewport prototype still uses its own
`ProtoSceneModel`.

## Modules

| Path | Contents |
|---|---|
| `core/Math/` | `Vec3`, `Quat`, `Mat4`, `Transform` + `decompose()` (double precision) |
| `core/Scene/` | `ObjectId`, `SceneObject`, `SceneTypes` (per-type data, sync info, settings), `ChangeSet`, `SceneData` |
| `core/Animation/` | `Keyframe`, `Channel`, `Expression`, `AnimationContainer` (data only) |
| `core/Serialization/` | `SceneSerializer` (JSON) |

Own math types are used because Qt's `QVector3D`/`QMatrix4x4`/`QQuaternion` live
in Qt Gui (which `core` must not link) and are single precision.

## Guarantees

- **Stable ids.** `ObjectId` is a 64-bit value from a counter that is saved with
  the scene. Ids are never reused, also not after deletion, `clear()` or reload,
  so a stale id fails every lookup instead of hitting another object. Names are
  display data and may repeat.
- **Valid hierarchy at all times.** The scene is a forest: parents exist, child
  lists and parent links agree, no cycles. `setParent` refuses an object as its
  own parent or under any of its descendants (`CircularParenting`).
- **All-or-nothing edits.** Every mutating call validates ids, indices and
  values first. On failure it returns a `SceneError` and changes nothing (no
  revision bump, no change-set entry).
- **No silent approximation.** Keeping a world transform while reparenting can
  require shear (rotated child under a non-uniformly scaled parent), which
  position/rotation/scale cannot express. `ParentMode::KeepWorldTransform`
  then fails with `NotRepresentable`; the caller can explain it and retry with
  `KeepWorldTransformApproximate`, which reports `exact = false`.
  `RemoveMode::KeepChildren` never approximates.
- **Incremental change tracking.** Each change bumps `SceneData::revision()` and
  the object's `revision`, and is recorded in a `ChangeSet` (added, removed,
  changed with field flags, selection, settings, reset). `takeChanges()` hands
  it to consumers so the viewport and sync can avoid full rebuilds.
- `validateIntegrity()` checks every invariant; tests and the loader use it.

## Objects

| Field | Meaning |
|---|---|
| `id`, `type` | stable identity; `Null`, `Layer`, `Model`, `Camera`, `Light` |
| `name` | display name, not identity |
| `parent`, `children` | hierarchy; child order is meaningful (AE layer order) |
| `transform` | local transform relative to the parent |
| `visible`, `locked` | stored state. Lock is for editing tools; SceneData does not block writes (host sync must update locked AE layers) |
| `is3D` | false for an AE 2D layer: composited flat, not placed in the 3D scene (its Z values are ignored). Cameras, lights and models are always 3D (`setIs3D` refuses them) |
| `data` | per-type data, must match `type` (`LayerData`, `ModelData`, `CameraData`, `LightData`) |
| `animation` | `AnimationContainer` |
| `sync` | `SyncInfo` |
| `revision` | bumped on every edit except sync bookkeeping |

Selection is scene-level, ordered, last entry = primary.

`LayerData` is the rectangle a planar layer's content occupies, in its own
pixels (AE layer space, +Y down): `left`, `top`, `width`, `height`. Footage,
solids and precomps start at (0, 0) with the source size; text and shape layers
use their content bounds, which can start anywhere.

Camera and light data use After Effects semantics (camera Zoom in pixels,
two-node point of interest, light intensity in percent, cone angle, feather,
falloff, shadows, and the file of an environment light's source layer). Field-of-view conversion and projection are in the camera math
module (`core/Camera`, see [coordinate-systems.md](coordinate-systems.md)).

## Transform conventions

- **Units:** square pixels. The SpatialAe world origin is the comp centre with +Y up
  and +Z towards the viewer; the AE ↔ SpatialAe conversion is in
  [coordinate-systems.md](coordinate-systems.md).
- **Handedness:** right-handed. Rotations follow the right-hand rule: +90° about
  +Z turns +X into +Y.
- **Vectors and matrices:** column vectors, `p' = M · p`, translation in the last
  column, column-major storage (`m[col * 4 + row]`), double precision.
- **Multiplication order:** right to left. `world = parentWorld · local`;
  `(A · B) · p = A · (B · p)`.
- **Local transform:** `M = T(position) · R(rotation) · S(scale) · T(−pivot)`.
  The pivot (AE anchor point) is the object-space point that `position` places;
  rotation and scale happen about it. This is the order After Effects composes
  a layer.
- **Rotation:** unit quaternion `(w, x, y, z)`, Hamilton convention; `a · b`
  applies `b` first. No Euler order is stored; AE's Orientation + X/Y/Z Rotation
  split is handled by the conversion layer (`Math/AeCoordinates.h`,
  `Math/Euler.h`) and preserved through animation channels.
- **Mirroring:** a negative determinant decomposes to a negative X scale.

## Animation containers

Each object's `animation` holds channels keyed by property path
(`transform.position`, `transform.orientation`, `camera.zoom`, …). Unknown
paths are allowed and preserved. A channel stores:

- its kind: `generic`, `spatial` or `orientation`;
- a static value;
- AE-level keyframes, nothing flattened: in/out interpolation, temporal ease
  per dimension, spatial tangents, flags;
- separated dimension tracks;
- expression state.

Sampling, time conversion and the measured AE interpolation rules are in
[animation.md](animation.md). SpatialAe does not evaluate expressions.

## Synchronization metadata

`SyncInfo` holds the AE layer id (`AEGP_LayerIDVal`), sync status (`unlinked`,
`linked`, `conflict`, `missingInHost`), an opaque host revision,
`syncedRevision` (the object revision at the last sync; an object with
`revision != syncedRevision` has unsynced local edits) and
`preservedHostData`, a JSON object for AE properties SpatialAe does not model, so
they are never discarded. Setting `SyncInfo` does not count as a local edit.
The rules for using these fields belong to the sync layer (Milestones 3–4).

## File format (`spatialae.scene`, version 3)

```json
{
  "format": "spatialae.scene",
  "version": 3,
  "nextId": 8,
  "settings": { "name": "", "width": 1920, "height": 1080, "pixelAspect": 1,
                "frameRate": 30, "duration": 10, "hostCompId": 0 },
  "objects": [
    { "id": 1, "parent": 0, "type": "camera", "name": "Camera 1",
      "visible": true, "locked": false, "is3D": true, "revision": "3",
      "transform": { "position": [0,0,0], "rotation": [1,0,0,0],
                     "scale": [1,1,1], "pivot": [0,0,0] },
      "data": { "twoNode": true, "zoom": 2666.7, "pointOfInterest": [0,0,0],
                "depthOfField": { "enabled": false, "focusDistance": 2666.7,
                                  "aperture": 25.3, "blurLevel": 100 } },
      "animation": [ { "property": "transform.position", "dimensions": 3,
                       "kind": "spatial", "separated": false, "value": [0,0,0],
                       "expression": { "text": "", "enabled": false, "error": "",
                                       "hostSamples": [ { "time": 0, "value": [0,0,0] } ] },
                       "keyframes": [ { "time": 0, "value": [0,0,0], "in": "linear",
                                        "out": "bezier", "inEase": [], "outEase": [] } ] } ],
      "sync": { "status": "unlinked", "hostLayerId": 0, "hostRevision": "0",
                "syncedRevision": "0", "preservedHostData": {} } }
  ],
  "selection": [1]
}
```

- Objects are written depth first; sibling order is the order in the array.
  The loader links in two passes, so children may also appear before parents.
- `parent: 0` means top level.
- Ids must be integers in `1 … nextId − 1` (JSON numbers are exact to 2^53).
- 64-bit opaque values (`revision`, `hostRevision`, `syncedRevision`) are
  decimal strings.
- Absent optional fields take defaults; a present field of the wrong type is
  an error. Unknown fields are ignored.
- Doubles round-trip exactly; save → load → save is byte-identical.

Loading is all-or-nothing: the document is read into a separate scene,
validated field by field and then with `validateIntegrity()`. On any error the
target scene is untouched and the error names the JSON path
(e.g. `objects[3].data: camera zoom must be positive`). Files with a newer
`version` are rejected.

Version history:

- **1:** the first format.
- **2:** channel `kind` replaces the `spatial` flag, and channels gain an
  optional static `value` plus expression `error` and `hostSamples`.
- **3:** objects gain `is3D`; layer data gains `left` and `top`; light type
  `environment` (AE's image-based light).

Older files still load: `spatial: true` becomes kind `spatial`; absent `is3D`
is true and absent `left` / `top` are 0, which is what version 1 and 2 meant.

## Tests

- `tst_transformmath`: identity, translation, right-hand rotation, quaternion
  order, scale, pivot order, decompose round trips (incl. non-uniform scale,
  pivot, mirroring, 180°), affine inverse, singular matrices, nested parenting,
  shear detection, validity.
- `tst_scenedata`: create (ids, per-type data, indices, invalid input), delete
  (subtree, keep-children with world preserved and order, shear refusal, ids not
  reused, selection cleanup), parent/unparent (keep world, keep local, shear
  consent, zero-scale parent), world matrices, `setWorldMatrix`, reorder
  (siblings, top level, bad index, via `setParent`), circular parenting, invalid
  references on every API, invalid values, visibility/lock, selection modes,
  change sets, sync revision, animation validation, and a 4,000-step randomized
  run checking all invariants.
- `tst_sceneserializer`: full round trip of every field, deterministic output,
  id stability after reload, empty scene, out-of-order objects, version 1 files,
  and 25 malformed documents that must fail with a specific message without
  touching the target.

## Not done yet

- Using the AE ↔ SpatialAe conversion and camera math
  ([coordinate-systems.md](coordinate-systems.md)) from sync code.
- Undo/redo (will be built as commands on top of this API).
- Wiring into the application, view models and viewport.
