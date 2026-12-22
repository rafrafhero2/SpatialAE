# Coordinate systems and camera math

All After Effects ↔ SpatialAe conversion lives in two places:

| Module | Contents |
| --- | --- |
| `core/Math/AeCoordinates.h` | comp frame, axis change, points, object matrices, AE transform values ↔ SpatialAe `Transform`, rotation order, auto-orient look-at |
| `core/Math/Euler.h` | Euler angles ↔ quaternion for all six orders, solution choice, gimbal lock |
| `core/Camera/CameraMath.h` | zoom ↔ field of view, projection to comp pixels, pixel rays, viewport projection matrix |

The general math conventions (column vectors, column-major storage,
right-to-left products, `world = parentWorld · local`, the local transform
`T(position) · R · S · T(−pivot)`, quaternions) are in
[scene-data.md](scene-data.md#transform-conventions). Nothing outside these
modules may convert between AE and SpatialAe space.

## Source of truth: measured in After Effects

Every AE rule below was **measured in After Effects 26.3 (build 26.3x87)**, not
taken from forum posts. Four ExtendScript probes built throwaway comps, set
transform values, and read `toWorld()` / `toComp()` back through expressions.
The scripts and their raw output are in
[`tests/fixtures/ae-measurements`](../tests/fixtures/ae-measurements/README.md).
`tst_aecoordinates` converts each measured AE frame to SpatialAe space and requires
it to equal the SpatialAe world matrix composed from the converted transform values,
to 1e-6 (frames) and 1e-5 px (projection).

Mutation checks: swapping the Orientation/Rotation order makes 9 measured test
functions fail, and ignoring pixel aspect makes 3 fail.

## The spaces

| Space | Origin | Axes | Units |
| --- | --- | --- | --- |
| AE comp space | top-left corner of the comp, z = 0 | +X right, +Y **down**, +Z **away** from the viewer | comp pixels |
| AE square space | same | same | square pixels: comp x × PAR |
| SpatialAe world | **comp centre**, z = 0 | +X right, +Y **up**, +Z **towards** the viewer | square pixels |

Both AE and SpatialAe are right-handed. The axis change is the 180° rotation about X,

    A = diag(1, −1, −1)

which is a proper rotation (det +1). Handedness, rotation angles, and the order of
matrix products survive the conversion, and A is its own inverse.

The SpatialAe origin is the comp centre, so AE's default camera ends up on the
SpatialAe +Z axis looking at the origin, and the comp plane is z = 0.

### Pixel aspect ratio (measured)

AE does its 3D math in **square pixels**. A comp point `(x, y, z)` behaves as
`(x · PAR, y, z)`. Measured in 0.9091 (D1/DV NTSC) and 1.3333 (HDV) comps, this
holds for projection, rotation (a 90° Z rotation is not distorted in square
space), and parent chains. Each layer matrix as `toWorld()` reports it is

    M_ae = S⁻¹ · T(S·position) · R · Scale · T(−S·anchor) · S      layers
    M_ae = S⁻¹ · T(S·position) · R                                  cameras, lights

with `S = diag(PAR, 1, 1)`. Layer local space is in comp pixels, like the comp;
camera and light local space is square (`AeObjectSpace` in the API).

SpatialAe works in square space, so a SpatialAe scene has no PAR distortion and the
viewport needs no special case. The comp frame is `CompFrame{width, height,
pixelAspect}`; `SceneSettings::compFrame()` provides it.

AE stores entered PAR values at its own precision. A comp created with 0.9091
reports 0.909090909, and the code uses whatever PAR the comp reports.

### Conversions

    p_spatial = A · (S · p_ae − S · c),     c = (W/2, H/2, 0)        aeCompPointToSpatial
    v_spatial = A · S · v_ae                                         aeOffsetToSpatial (parent-local points, vectors)

    M_spatial = C · M_ae · K⁻¹,    C = A · S · T(−c)                  aeWorldMatrixToSpatial
           K = A · S  (layers),  K = A  (cameras, lights)

All of them have exact inverses (`spatial…ToAe…`).

## AE transform values → SpatialAe `Transform`

`aeTransformToSpatial(comp, values, parenting, pointOfInterest)`:

| AE property | SpatialAe `Transform` |
| --- | --- |
| Position | top level: `aeCompPointToSpatial(position)`; parented: `A · S · position` |
| Anchor Point | `pivot = A · S · anchor` |
| Scale (%) | `scale = scale / 100` (unchanged by the axis change: A and Scale are both diagonal) |
| Orientation + X/Y/Z Rotation | `rotation = A · R_ae · A⁻¹`, i.e. quaternion (w, x, −y, −z) |

Parented objects use their parent's local space. Composing the SpatialAe local
transforms with `world = parentWorld · local` reproduces AE's `toWorld()` for:

- nested parents;
- non-uniform parent scale (which shears rotated children, as AE does);
- anchor points;
- non-square pixels.

### Rotation order (measured)

    R_ae = Rx(o.x) · Ry(o.y) · Rz(o.z) · Rx(r.x) · Ry(r.y) · Rz(r.z)

- Orientation and X/Y/Z Rotation both use the XYZ factor order, and Orientation
  is the outer factor.
- With column vectors, Z Rotation is applied to the layer first.
- The other orders were measured and rejected: `Rz·Ry·Rx` is off by 0.67, and
  Rotation outside Orientation is off by 0.14.

### Euler angles (`Euler.h`)

- `EulerOrder::XYZ` means `R = Rx · Ry · Rz` (factors left to right). All six
  orders are implemented and tested.
- `eulerDegreesFromQuat(q, order, reference)` returns the solution closest to
  `reference`:
  - each rotation has two solutions, `(a, b, c)` and `(a+180, 180−b, c+180)`;
  - whole turns of 360° are also kept near the reference.
  - This keeps keyframes continuous (370° stays 370° next to 365°).
- At gimbal lock (middle angle ±90°) the first-applied angle keeps its
  reference value and the outer angle absorbs the rest.

### Writing back: SpatialAe → AE values

`spatialTransformToAe(comp, transform, parenting, reference, pointOfInterest)`
inverts the mapping. AE splits rotation over two properties, and any split is valid.
The function:

- keeps `reference.orientation` unchanged;
- solves X/Y/Z Rotation as the Euler solution closest to `reference.rotation`.

So existing Orientation values are preserved and animation stays continuous.
It fails (`ok = false`) for invalid input, or when the eye is on the point of
interest.

## Auto-orient (two-node cameras, lights with a point of interest)

Measured rule, in AE square space:

    z = normalize(S·poi − S·position)     local +Z looks at the target
    x = normalize(+Y × z)                 local X stays horizontal
    y = z × x
    R_ae = [x y z] · R(Orientation) · R(X/Y/Z Rotation)

- The point of interest is in the **parent's** space for parented cameras and
  lights (measured).
- The look-at is computed in **square** pixels (measured in a 0.9091 comp;
  a look-at in comp pixels misses AE's projection by 122 px).
- When the view direction is **exactly** parallel to Y (straight up or down),
  AE uses `x = +X`. At only 1e-3 px from vertical it already uses the general
  rule. SpatialAe treats a cross-product length ≤ 1e-12 as exactly vertical.
- Looking back along −Z gives `x = −X` from the general rule (measured).
- Eye exactly on the point of interest was **not measured**: `aeLookAtQuat`
  returns identity, and `spatialTransformToAe` refuses.

AE keeps property values in **single precision**: a position of 960.001 is
stored as 960.0009765625 (visible in the measured near-vertical camera). The
conversion works in double; AE rounds to float when values are written.

## Cameras

### Convention

A camera's SpatialAe world matrix uses the Qt Quick 3D camera convention directly:
the camera looks down local **−Z** with **+Y up**. This follows from the axis
change, since AE cameras look down local +Z with −Y as image-up. No extra
rotation is needed between `SceneData` and a Qt `PerspectiveCamera`.

The viewport navigation camera, a SpatialAe camera rig, and the AE camera are
different things (CLAUDE.md §11; [architecture.md](architecture.md)). These
functions only describe the optics of a given camera matrix.

### Camera rigs

SpatialAe camera rigs (`core/Camera/CameraRig`) use the same convention: a rig's
rotation is `Ry(pan) · Rx(tilt) · Rz(roll)` applied to camera-local vectors,
in SpatialAe world space, angles in degrees. Pan 0 looks down −Z (AE's default
camera direction) and positive pan turns left seen from above; positive tilt
looks up; positive roll leans the camera's up vector left. An Orbit rig's
elevation is the opposite of its tilt (positive is above the target, looking
down). A rig's lens is an AE zoom in pixels; its angle of view and focal
length use the formulas below and AE's 36 mm film width
(focal length = zoom · 36 / (W · PAR)). Rigs are never converted to AE
values except by Apply to AE camera (`sync::aeMatchCamera`), which solves
Position, Point of Interest and X/Y/Z Rotation with `spatialTransformToAe`,
keeping Orientation.

### Zoom and field of view

AE Zoom is the distance, in square pixels, from the camera to the plane that is
shown at 100% size.

    vertical FOV   = 2 · atan(H / (2 · zoom))          → PerspectiveCamera.fieldOfView (Vertical)
    horizontal FOV = 2 · atan(W · PAR / (2 · zoom))
    display aspect = W · PAR / H                       → the viewport's aspect ratio

AE's default camera in a 1920-wide comp has zoom 2666.67, which gives a 39.6°
horizontal FOV. Only that one comp size was measured.

### Projection (measured)

For a point at camera-local SpatialAe coordinates `(x, y, −depth)`:

    comp_x = W/2 + zoom · x / depth / PAR
    comp_y = H/2 − zoom · y / depth

This matched AE's `toComp()` to 1e-7 px for one-node cameras in 1.0, 0.9091 and
1.3333 comps, and for a two-node camera with Orientation and Rotation in a
0.9091 comp. `projectToComp` reports `inFront = false` for points on or behind
the camera plane. `compPixelRay` is its inverse.

`perspectiveProjection(zoom, comp, near, far)` is the matching OpenGL-style
matrix:

- NDC (−1, −1) is the comp's bottom-left corner and (1, 1) its top-right;
- clip z runs from −1 at the near plane to +1 at the far plane;
- tested against `projectToComp`.

## Verification status

| Capability | Status |
| --- | --- |
| Axis change, comp origin, units | Verified (AE 26.3) |
| Orientation and X/Y/Z Rotation order | Verified |
| Anchor point, position, non-uniform scale | Verified |
| Nested parenting, shear under non-uniform parent scale | Verified |
| Non-square pixels: layers, parents, cameras, lights, projection | Verified (0.9091, 1.3333) |
| One-node camera frame | Verified |
| Two-node camera: look-at, plus Orientation/Rotation, parented, singular directions | Verified |
| Spot light with point of interest, parented | Verified |
| Zoom → projection | Verified |
| Footage layers whose **source** has a non-square PAR | Not tested |
| Layers parented **to** a camera or light | Not tested |
| Cameras and lights under a scaled parent | Not tested (`projectToComp` uses the full inverse; AE's behaviour is unknown) |
| Eye on the point of interest | Not tested |
| Auto-orient along path, auto-orient towards camera | Not tested, not implemented |
| 2D layers, collapsed transformations, expressions | Not tested, not implemented |
| Default zoom for other comp sizes | Not tested |
| Focus distance as depth along the view axis; depth-of-field blur size | Implemented as an estimate (docs/focus.md), not measured in AE |

## Not done yet

- Not wired into SceneData sync, the viewport, or the AEGP plugin. These
  functions are the conversion layer that the sync code will call.
- AE camera-matching checks against reference projects in the real UI
  (CLAUDE.md §11), beyond the scripted measurements.

## 3D model files

`core/Assets/ModelScale` is the only place that turns model file units into
pixels. For glTF:

    p_layer (AE)  = 512 · objectScale · diag(1, -1, -1) · p_file
    p_object (SpatialAe) = 512 · p_file          (objectScale taken as 1)
    p_world       = layer matrix · p_object

`p_file` includes the file's node transforms. The file's origin, not the
centre of its box, is at the layer's Position. The layer's Scale property
multiplies this and does not show it: a model at 100 % is 512 px per unit.

**Evidence.** After Effects saves a model's bounds and Model Settings with the
project (not a documented format: used here to measure, never read by SpatialAe).
In two saved projects, against bounds computed from the glTF files:

| Model | glTF size (units) | After Effects' bounds (px) | Object Scale | px per unit |
| --- | --- | --- | --- | --- |
| TV | 1.7294 x 1.8998 x 1.0817 | 885.449 x 972.708 x 553.822 | 1 | 512.0, all axes |
| Room | 9.9584 x 3.8539 x 9.9584 | 5098.7 x 1973.2 x 5098.7 | 1 | 512.0, all axes |
| Table | 1.9456 x 0.8057 x 0.7883 | 1024 x 424.0 x 414.9, before its root node's 0.97281 | 1 | 512.0, all axes |
| Laptop | rotated parts: boxes not comparable exactly | about 503 to 507 per unit | 1/32 | consistent |

The laptop also shows where the origin goes and that Object Scale multiplies:
standing on the table in that project, its base is 7 px from the table top
with the file origin at Position, 512 px per unit and 1/32; centred on its
box it would be about 150 px inside the table.

**Not known:** reading Object Scale through the SDK (no call in the headers;
whether `AEGP_GetLayerMaskedBounds` reflects it is not tested: SpatialAe logs the
ratio), the meaning of Model Units, OBJ and FBX, and comps with non-square
pixels.
