# Textured view

The viewport has two shading modes (toolbar, View > Textured View, Shift+Z;
kept as a preference):

- **Cards** (default): wireframes and flat cards. No snapshot is requested,
  decoded or drawn, no model file is loaded, and no light or environment is
  active. The only work the feature adds to a scene rebuild is one lookup per
  layer.
- **Textured**: 3D layers show a snapshot rendered by After Effects; model
  files show with their own PBR materials under a neutral studio light (key,
  fill and a grey environment to reflect).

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

**Which layers.** 3D footage, solid, text, shape and precomp layers. Not
nulls, cameras, lights, adjustment and guide layers. **2D layers stay cards**:
After Effects stacks them by layer order, not depth, so an opaque full-frame
2D background would hide every 3D layer behind the comp plane.

**Failures.** A layer that cannot be rendered keeps its card and the viewport
says how many failed and why. A reply that names a file outside the Bridge's
snapshot folder is refused and the file is not touched. Cancel stops after
the layer being rendered. View > Clear Texture Cache deletes the images of
all comps.

**Extruded layers** (Advanced 3D) are drawn as a flat plane, with a badge in
the Scene panel and the depth in the Inspector. The property is only read.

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
- The importer is allowed in development builds only; shipping it waits for
  the Qt license decision ([licensing report](licensing/licensing-report.md),
  D2 and D7).

## Tests

- `tst_texturedview`: PNG writer, cache (restart, replacement, paths outside
  it), model layers and Commit, planes, serialization, and the refresh run
  against a fake Bridge over a named pipe.
- `app_smoke_test_textured`: every format in the real renderer, plus a broken
  file. `--smoke-model <file>` with `--smoke-screenshot <png>` makes a picture.
- Fixtures: `tests/fixtures/models/make_models.py` writes them.
