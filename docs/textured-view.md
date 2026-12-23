# Textured view

The viewport has two shading modes (toolbar, View > Textured View, Shift+Z;
kept as a preference):

- **Cards** (default): wireframes and flat cards. No snapshot is requested,
  decoded or drawn, no model file is loaded, and no light or environment is
  active or computed. The only work the feature adds to a scene rebuild is one
  lookup per layer.
- **Textured**: layers show a snapshot rendered by After Effects; model files
  show with their own PBR materials, lit by the comp's After Effects lights,
  or by a neutral studio light (key, fill and a grey environment to reflect).

## Layer snapshots

One still image per layer, never live video.

| Step | Where |
| --- | --- |
| Ask for one layer at a time (`ae.renderLayerFrame`) | `ui/ViewModels/ViewportAssets` |
| Render at a reduced resolution, write a PNG with straight alpha to `%TEMP%\SpatialAe\snapshots` | Bridge, `LayerSnapshot`, `PngWriter` |
| Decode, re-encode compressed into the cache, delete the temporary file (worker thread) | `ViewportAssets` |
| Index `<data>/textures/index.json`, images `<data>/textures/<comp>/` | `core/Assets/TextureCache` |
| Decode for display on a worker thread; decoded images kept in memory (about 96 MiB at most) | `ui/Viewport/CachedTexture` |
| Draw on the layer's plane, corners from SceneData's world matrix (shear included) | `viewport::textureQuad`, `ui/Viewport/TexturedQuadGeometry` |

Longest side: 1024 px (`ViewportAssets.maxSize`, 64 to 2048).

**When.** Refresh Textures (viewport toolbar or View menu), the toolbar's
Refresh while in Textured mode, and the first time a comp without snapshots
is shown in Textured mode. Never on scrubbing, playback, dragging, navigation
or a live-sync read. A snapshot therefore shows the frame it was taken at;
the Inspector gives its size and time.

**Which layers.** Footage, solid, text, shape and precomp layers. Not nulls,
cameras, lights, adjustment and guide layers. 2D layers only while they are
shown (below); showing them fetches the snapshots they lack.

**Failures.** A layer that cannot be rendered keeps its card and the viewport
says how many failed and why. A reply that names a file outside the Bridge's
snapshot folder is refused and the file is not touched. Cancel stops after
the layer being rendered. View > Clear Texture Cache deletes the images of
all comps.

**Extruded layers** (Advanced 3D) are drawn as a flat plane, with a badge in
the Scene panel and the depth in the Inspector. The property is only read.

## 2D layers

**Show 2D Layers** (the 2D button in the viewport toolbar, View menu,
Preferences; on by default) shows or hides them in both modes. The Scene panel
and the Timeline always list them, with a `2D` badge.

They lie on the comp plane (z = 0), where the default camera sees them exactly
as in the comp. In Cards mode they are translucent cards. In Textured mode they
show their snapshot with its alpha and the layer's Opacity at the playhead,
between their in and out points, stacked as After Effects composites them: by
layer order, not depth.

| Place in the layer stack | Drawn |
| --- | --- |
| below every visible 3D layer | behind all 3D (`flatcard.vert`: depth at the far end) |
| above every visible 3D layer | in front of all 3D (depth at the near end); outlines are then drawn last, so a selection stays in sight |
| between 3D layers | on the comp plane at its real depth: After Effects renders the 3D layers around it as separate groups, which one 3D view cannot show |

2D layers order among themselves by the stack (`ViewportAssets::sceneShown`,
depth bias). Reordering layers changes places without loading a picture again.

## Lights

**Use After Effects Lights** (the light button in the viewport toolbar in
Textured mode, View menu, Preferences; on by default). When any light of the
comp is on (Video switch, between its in and out points), the comp's lights
light the models and the studio light is off. With none on, or with the option
off, models have the studio light. Layer snapshots are never lit: After Effects'
picture is shown as it is.

`core/Scene/SceneLighting` converts, `ui/Viewport/SceneLights` hands the result
to the light nodes and notifies only when a value changes. Positions and
directions are SceneData's, converted by `Math/AeCoordinates`: the same axes,
handedness and pixels as Qt Quick 3D, and both kinds of light shine along -Z.

| After Effects | Qt Quick 3D |
| --- | --- |
| Parallel | `DirectionalLight` |
| Point | `PointLight` |
| Spot | `SpotLight`; Cone Angle is the whole angle in both; Cone Feather makes the inner cone `angle x (1 - feather)` |
| Ambient (all of them, summed as light) | ambient colour, at most white |
| Environment (the first one) | environment map from the source layer's `.hdr`, `.png` or `.jpg` file, else a grey sky in the light's colour; Intensity is the exposure |
| Intensity 100 % | brightness 1: a white matte surface facing the light shows its base colour (measured in Qt 6.10.3) |
| Color | the same colour; over 1 (32-bit projects) becomes brightness |
| Casts Shadows, Shadow Darkness | shadow maps between models, medium quality, for the first 4 casting lights |
| Falloff | `1 / (1 + d²/k²)`: Smooth reaches half brightness at Radius + half the Falloff Distance; Inverse Square Clamped matches far away and is half at the Radius |

## 3D models

File > Import 3D Model (Ctrl+I): `.glb`, `.gltf`, `.obj`, `.fbx`. The model
is a SpatialAe layer (a native null tagged `spatialae:model=<path>`, ADR 0002): it is
selected, moved, keyed, parented, undone and kept per comp like the others.
**Commit does not send it to After Effects**; no AEGP call that creates a
model layer is used. The file is referenced, not copied.

`ui/Viewport/ModelNode` reads the file with Qt Quick 3D's asset importer, the
one behind its `RuntimeLoader`, in two steps: parsing on a background thread,
one file at a time, then creating the nodes on the UI thread. `RuntimeLoader`
does both on the UI thread. Balsam is not used: it is a separate program that
would have to be shipped and that writes QML to be executed.

**Size.** glTF files (`.glb`, `.gltf`) are drawn at After Effects' size: 512 px
per glTF unit at 100 % Scale, the file's origin at the layer's Position
([coordinate-systems.md](coordinate-systems.md#3d-model-files)). `.obj` and
`.fbx` files are fitted into a 200 px cube: their size in After Effects has
not been measured. Cards mode, picking and framing use the same box. The log
(`spatialae.models`, `spatialae.assets`) gives the file's bounds, the multiplier, the
size, and what After Effects reports for the layer. A missing or unreadable file shows that
box instead, and the reason in the viewport and the Inspector; switching the
view off and on tries it again.

## Limits

- **Lighting is a close preview, not After Effects' render.** Compared with it:
  - Not compared side by side in After Effects. Its Intensity may weigh
    differently, and the edge of a feathered cone may sit elsewhere.
  - Falloff follows the nearest curve Qt Quick 3D has: Smooth does not reach
    zero, and a Parallel light has no falloff. Radius and Falloff Distance are
    taken at the time of the read, not at the playhead.
  - Shadow Diffusion is not shown: shadows have hard edges (a wide filter
    shadowed models with themselves). Layers neither cast nor receive shadows.
  - Negative Intensity (a light that darkens) counts as 0.
  - At most 14 parallel, point and spot lights; the button says how many are
    left out.
  - A layer's Material Options (Accepts Lights, Casts Shadows) are not read:
    every model is lit and casts.
  - Environment: the picture's turn around the scene was not measured, `.exr`
    files and layers without a file get the grey sky, and the light's Color
    does not tint a picture.
- **2D layers**: blending modes, track mattes and adjustment layers are not
  applied.
- **After Effects waits while it renders a layer.** The SDK has no documented
  way to render from another thread; the synchronous call is meant for
  actions the user asked for. SpatialAe sends one layer per request, so After
  Effects responds between layers, but a heavy precomp blocks it for as long
  as that frame takes (After Effects shows its own progress after about 2 s).
- **Not tested in After Effects**: the render command, the extrusion read
  and the footage path read. The SpatialAe side is tested against a fake Bridge
  over a real pipe.
- The image rectangle is taken to start at the layer's top left. Effects that
  grow a layer beyond its bounds (glows, shadows) may be cut or offset.
- A model imported into After Effects with an Object Scale other than 1 (or
  Make Comp Size) in its Model Settings has another size there: the SDK has no
  call for that setting. SpatialAe assumes 1. An After Effects model layer shows its file only when AE
  reports the file's path and its type is supported.
- A model under a non-uniformly scaled, rotated parent is shown without the
  shear (a Qt Quick 3D node has none). Snapshot planes are exact.
- Loading is asynchronous, but creating the nodes of a very large model still
  takes time on the UI thread. Both times are logged (`spatialae.models`).
- The importer is Qt private API: SpatialAe must be built and shipped with the
  same Qt version (CMake warns about this). Model files are parsed inside
  SpatialAe's process, so open only files you trust.
- The importer is GPL-only, which SpatialAe's GPL-3.0 license allows
  ([ADR 0003](decisions/0003-gpl-license.md)).

## Tests

- `tst_texturedview`: PNG writer, cache (restart, replacement, paths outside
  it), model layers and Commit, planes, serialization, and the refresh run
  against a fake Bridge over a named pipe.
- `tst_scenelighting`: light kinds and values, falloff, position and direction
  against After Effects' own matrices, ambient and environment, limits.
- `app_smoke_test_ae_lights`: a comp with a spot and a point light in the real
  renderer.
- `app_smoke_test_textured`: every format in the real renderer, plus a broken
  file. `--smoke-model <file>` with `--smoke-screenshot <png>` makes a picture.
- Fixtures: `tests/fixtures/models/make_models.py` writes them.
