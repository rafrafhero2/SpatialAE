# Viewport prototype — technical report

Status: prototype complete (December 2026). Qt 6.10.3, Qt Quick 3D, MSVC 14.44, Direct3D 11.
Code: [`prototypes/viewport/`](../../prototypes/viewport). Raw benchmark: [`viewport-benchmark.md`](viewport-benchmark.md).

## Question and answer

**Can Qt Quick 3D meet SpatialAe's editor-viewport requirements?**

**Yes, with a known set of custom C++ pieces and workarounds.** Every capability in the brief was built
and exercised on Qt Quick 3D's public API. Nothing found here justifies replacing the renderer.
Two limitations matter for later design (sections 5 and 6):

1. Per-object CPU cost. Every distinct `Model` costs about 4.5 µs of CPU render time per frame, with
   one draw call each. 1,000 objects run at 170 fps. 5,000 objects drop to 40 fps, CPU-bound, with
   only 3.4 ms of GPU time.
2. Removing many nodes at once is superlinear inside Qt Quick 3D. It takes about 65 ms for 1,000
   nodes, 0.9 s for 2,500 and 6.7–7.1 s for 5,000. This was reproduced with stock `qml.exe` on
   D3D11, D3D12 and Vulkan.

Realistic After Effects compositions have tens to a few hundred 3D layers, well inside the
comfortable range. Both limitations shape the architecture: incremental scene diffs, node reuse, and
instancing for dense helpers. Neither blocks the product.

## 1. What was built

A separate executable, `SpatialAe_ViewportPrototype`. It does not touch the product app. It mirrors the
intended architecture: **C++ owns the scene, QML renders it.**

| Piece | Kind | Role |
|---|---|---|
| `ProtoSceneModel` | C++ (QObject) | Authoritative objects: stable int IDs, kind, parent, local TRS (rotation stored as a quaternion), selection, cycle-checked parenting, batched signals |
| `SceneBridge` | C++ | Creates one QML delegate node per object, mirrors parent/transform/selection changes, computes world-space queries, keeps world transform on reparent |
| `GizmoMath` | C++ (pure, unit-tested) | Ray/axis/plane math, rotation about a world axis under a parent, pixels↔world units, ortho framing match, screen angle |
| `LineGeometry`, `EditorGridGeometry` | C++ `QQuick3DGeometry` | Line primitives: grid, axes, parent links, camera frustum, null cross |
| `GridInstancing` | C++ `QQuick3DInstancing` | Instancing comparison (10k / 50k cubes) |
| `PerfProbe` | C++ | Frame-interval capture (`frameSwapped`), working set, DXGI adapter info, stats |
| `EditorViewport.qml` | QML | View3D, orbit rig, picking, gizmo dragging, navigation, overlays, input |
| `TransformGizmo.qml`, `GizmoHandle.qml` | QML | Move/rotate/scale handles with pick proxies |
| `ProtoObject.qml` | QML | Render delegate: mesh, selection outline, camera frustum, null cross |
| `outline.vert/.frag` | Shaders | Screen-space inverted-hull selection outline |
| `BenchmarkRunner.qml`, `SmokeTestRunner.qml` | QML | Scripted benchmark and automated end-to-end checks |

Run it with: `SpatialAe_ViewportPrototype.exe [--smoke-test] [--benchmark <file.md>] [--vsync-off] [--backend d3d11|d3d12|vulkan|opengl]`

## 2. What works (verified)

"Verified" means checked by the automated smoke test (`viewport_prototype_smoke_test`, 14 checks), by
unit tests (`tst_gizmomath`, 15 functions), or by hand in the running app (Release, Windows 11, RTX 5070 Ti).

| Requirement | Result | How verified |
|---|---|---|
| Scene rendering | Primitives with PrincipledMaterial, two directional lights, MSAA 4× | Visual |
| Perspective camera | Orbit rig (pivot node + yaw/pitch + distance) | Visual, smoke |
| Orthographic camera | Toggle keeps framing via `matchingOrthoMagnification`; picking works in ortho | Visual, smoke, unit |
| Grid and axes | Custom line-geometry grid (minor/major) + X/Z axis lines; works in ortho | Visual |
| View axis indicator | Mini View3D following the camera rotation; clickable axis tips | Visual |
| Basic geometry | Cube, sphere, cylinder, cone, null (cross), camera (body + frustum) | Visual |
| Object picking | `View3D.pick()` → delegate's `objectId`; 0.003 ms (10 objects) to 0.86 ms (5,000) | Smoke, benchmark, visual |
| Multi-selection | Click, Shift add, Ctrl toggle, box select (`mapFrom3DScene` of object centers), Ctrl+A | Code + visual (click) |
| Selection highlight | Inverted-hull outline with constant pixel width (orange = primary) + emissive tint | Visual (sphere) |
| Transform gizmo | Move (axes, planes, screen), rotate (3 rings), scale (axes, uniform); constant screen size; global/local space; Ctrl snapping; Esc cancels the drag | Smoke (X drag moves only X), visual (move drag, rotate rings) |
| Gizmo always on top | Second transparent View3D with a camera copying the main camera's scene pose | Visual |
| Custom overlays | 2D labels, box-select rectangle, drag readout, HUD, parent link lines, camera frustum | Visual |
| Navigation | MMB orbit, Shift+MMB pan, Ctrl+MMB / wheel dolly, Alt+LMB/MMB/RMB, RMB+WASDQE fly, F focus, Home frame all, 1/3/7 (+Ctrl) views, 5 ortho | Smoke (orbit/pan/dolly functions), visual (views, ortho) |
| Navigation never edits the scene | Viewport camera is separate state; transform revision unchanged after orbit/pan/dolly | Smoke |
| Viewport cam vs scene camera | "Look through camera" moves only the viewport; "copy view to camera" is an explicit model write | Code |
| Parent–child | Children follow parents; reparent and unparent keep world position; cycles rejected; shear detected and reported | Smoke |
| Representative performance | See section 4 | Benchmark |

Not verified interactively, because the test harness cannot produce middle-button or right-button
drags:
- Mouse-driven orbit, pan and fly. The functions they call are covered by the smoke test.
- The `InfiniteGrid` toggle.
- Outline appearance on cubes, cylinders and cones. Only the sphere outline was inspected.

In one 3/4 view, the move gizmo's X arrow was not visible in a screenshot. It rendered correctly in
the front and top views, and in the top view it was dragged successfully. The likely cause is
foreshortening or 2D labels drawn over it, but this was not confirmed. Re-check it when the real gizmo
is built.

## 3. What requires custom C++

| Need | Why Qt Quick 3D alone is not enough | Prototype solution |
|---|---|---|
| Authoritative scene + hierarchy | Must not live in QML (CLAUDE.md §5); needs stable IDs, validation | `ProtoSceneModel` (precursor of SceneData) |
| Scene → render-node sync | Node/Model C++ classes are **private** in Qt 6.10; only `QQuick3DObject`, `QQuick3DGeometry`, `QQuick3DInstancing`, `QQuick3DTextureData` and `QQuick3DRenderExtension` are public | Bridge instantiates a QML `Component` per object (`beginCreate`/`completeCreate`) and drives it through `setProperty`/`setParentItem` |
| Line rendering (grid, links, frusta, nulls) | No built-in line primitive apart from helpers | `QQuick3DGeometry` with `PrimitiveType::Lines` |
| Gizmo math | Not provided | `GizmoMath` (pure, unit-tested) |
| Reparent keeping world transform | Not provided; must decompose parent⁻¹ · world into TRS | `SceneBridge::reparentKeepWorld`, with shear detection |
| Instanced helpers | Needs a data provider | `QQuick3DInstancing` subclass |
| Diagnostics | GPU name and VRAM are not in public Qt API (`qrhi.h` is private in 6.10) | DXGI enumeration, `psapi` working set |

## 4. Performance observations

Release build, vsync off, 1600×940, D3D11, RTX 5070 Ti, 16-core CPU. Stress scenes are groups of
1 null + 9 child primitives. "Orbit" means 240 frames rotating the camera.

| Objects | Build (model + nodes) | Orbit avg / p95 | fps | CPU render / prepare | GPU | Draw calls | Pick avg | Working set |
|---|---|---|---|---|---|---|---|---|
| 10 (demo) | 1.1 ms | 5.6 / 6.2 ms | 178 | 2.2 / 1.3 ms | 0.05 ms | 18 | 0.003 ms | 121 MB |
| 100 | 7 ms | 5.6 / 6.0 ms | 179 | 2.4 / 1.4 ms | 0.07 ms | 115 | 0.02 ms | 142 MB |
| 1,000 | 65 ms | 5.9 / 6.4 ms | 170 | 4.7 / 3.2 ms | 0.23 ms | 1,105 | 0.17 ms | 302 MB |
| 2,500 | 165 ms | 11.9 / 12.2 ms | 84 | 10.8 / 7.1 ms | 1.1 ms | 2,755 | 0.42 ms | 560 MB |
| 5,000 | 363 ms | 24.8 / 25.0 ms | 40 | 23.4 / 15.8 ms | 3.4 ms | 5,505 | 0.86 ms | 989 MB |
| 10,000 instanced | 0.1 ms | 5.6 / 6.2 ms | 178 | 2.2 / 1.2 ms | 0.50 ms | 5 | 1.3 ms | 716 MB* |
| 50,000 instanced | 0.1 ms | 5.6 / 6.0 ms | 178 | 2.2 / 1.2 ms | 0.47 ms | 5 | 6.5 ms | 726 MB* |

\* Measured in the same process after the 5,000-object scene, so it includes memory not yet returned.

Findings:

- **CPU-bound and linear in object count.** About 4.5 µs of CPU render time per distinct Model per
  frame, plus one draw call each. The GPU is nearly idle (3.4 ms at 5,000 objects). Qt Quick 3D does
  not batch separate Models automatically.
- **Frame floor of about 5.6 ms (~178 fps)** even for 10 objects, while CPU render takes 2.2 ms and
  GPU 0.05 ms. This is frame pacing in the threaded render loop and present path, not scene cost.
  Not investigated further; irrelevant with vsync on.
- **Instancing removes the per-object cost**: 50,000 cubes render as fast as 10 objects. Picking
  instanced geometry scans on the CPU (6.5 ms for 50k), which is acceptable for helpers but not for
  per-frame hover.
- **Interactive editing is cheap.** A model write plus bridge update costs about 0.2 ms per frame,
  even with 5,000 objects (moving a parent with 9 children). Drag frame times equal orbit frame times.
- **Selection.** Selecting 100 objects takes about 1.8 ms; the next frame takes 10–40 ms because
  outline material instances are created the first time.
- **Memory.** About 175 KB working set per delegate object, measured as (989 − 121) MB / 5,000. This
  is QML object overhead: each delegate holds a Model, a material, two Loader3Ds and bindings.
  Leaner delegates are a cheap optimisation if needed.
- **First frame** after building a scene is linear: 229 ms for 2,500 and 500 ms for 5,000, starting
  from empty. The first frame of the application is about 120 ms (pipeline and shader setup).
- **GPU timestamps** (`renderStats.lastCompletedGpuTime`) are 0 unless `QSG_RHI_PROFILE=1` is set.
  The benchmark sets it.

### Mass node removal stall (Qt Quick 3D, superlinear)

Removing N nodes in one go stalls the second frame after removal:

| Removed nodes | Prototype (bridge `delete`) | Stock `qml.exe` + `Repeater3D` repro |
|---|---|---|
| 1,000 | 66–69 ms | 63 ms |
| 2,500 | 0.91–0.92 s | 0.88 s |
| 5,000 | 7.05–7.16 s | 6.67 s (D3D12 6.56 s, Vulkan 6.74 s, shared material 6.69 s) |

What was tried, and the outcome:

| Attempt | Outcome |
|---|---|
| Detach before delete, plain `delete` | Same cost |
| `deleteLater` | Moves the stall into a later frame (6.6 s) |
| Explicit JS `gc()` | 9 ms; stall unchanged |
| Deleting 200 nodes every 16 ms | Total grew to 8.2 s; worst frame 1.7 s |
| Flat vs nested hierarchy | No difference |
| One shared material | No difference |
| Hiding 5,000 nodes (`visible = false`) | Did not stall; only deletion does |

Not isolated, observed once: in the first benchmark run, removing 2,500 nodes and creating 5,000 in
the same frame produced a 24 s frame. That suggests the cost compounds with the scene size at the
time of removal.

Conclusion: avoid bulk destruction. Reuse nodes keyed by stable ID, hide instead of delete, and apply
incremental diffs. Repro: `prototypes/viewport/repro/teardown_repro.qml` (section 8).

## 5. API limitations found

| Limitation | Evidence | Impact | Workaround used |
|---|---|---|---|
| Node/Model C++ API is private | Qt 6.10 public headers | Cannot subclass or create Models from C++ without private API | QML delegate components driven from C++ |
| No per-material "no depth test" / render-on-top | Only `SceneEnvironment.depthTestEnabled` (global); materials have `depthDrawMode` only | Gizmos would be hidden by geometry | Second transparent View3D layered on top (works, costs one extra view render) |
| `pick()` ignores ancestor `visible: false` | Smoke test picked a hidden scale handle (`scale-x`) | Hidden UI can steal clicks | Bind `pickable` to the same condition as visibility |
| Name clash: `QtQuick3D.Helpers.GridGeometry` | QML resolved Helpers' type ("non-existent property majorEvery") | Module types can be shadowed by import order | Prefix project types (`EditorGridGeometry`) |
| Enum name is `Material.FrontFaceCulling` | Warning "Unable to assign [undefined]" | — | Use the exact names |
| Mass node removal is superlinear | Section 4 | Full-scene rebuilds of large comps stall | Diff updates, node reuse |
| One draw call per Model, CPU-bound | Benchmark | >2,500 discrete objects drops below 60 fps on a fast CPU | Instancing for dense helpers; LOD/culling of helper overlays |
| Instanced picking is a CPU scan | 6.5 ms at 50k | Hover-picking large instanced sets per frame is too slow | Pick on click only, or own spatial index |
| `qrhi.h` private in 6.10 | Header location | No public GPU or adapter query | DXGI directly |
| GPU timings off by default | `lastCompletedGpuTime` = 0 | Misleading GPU stats | `QSG_RHI_PROFILE=1` for profiling builds |
| Teardown order: QML may destroy nodes before C++ owners | Crash on exit (0xC0000005) before fix | Dangling pointers | `QPointer` for every QML-owned node |

## 6. Workarounds (summary)

1. **Overlay View3D for gizmos.** Copy `scenePosition`, `sceneRotation`, FOV and magnification from
   the main camera. Scale the gizmo by world-units-per-pixel to keep a constant screen size.
2. **Inverted-hull outline.** Front-face culled, unshaded, extruded in clip space by N pixels
   (`viewportSize` uniform). Uses the vertex direction for centred convex primitives (no cracks at
   hard edges) and the normal for smooth meshes. Arbitrary imported meshes would need smooth
   normals, a stencil/mask `QQuick3DRenderExtension`, or an ID-buffer post-process. Not tested.
3. **Pick proxies.** Invisible (opacity 0) but pickable fat cylinders and tori make thin handles
   easy to grab. Hidden handles get `pickable: false`.
4. **On-demand overlay refresh.** Labels and links are recomputed only on camera, transform or
   selection change (`Qt.callLater`), not every frame.
5. **Batched model signals.** Building 5,000 objects emits one count/structure change.

## 7. Risks for future features

| Future feature | Risk | Notes / mitigation |
|---|---|---|
| AE comp sync (Milestones 3–4) | Medium | Full rebuild on every refresh would hit the removal stall on large comps. Design SceneData sync as **diffs keyed by stable layer ID** from the start. |
| Large scenes / particles / point clouds | Medium | >2,500 discrete Models is CPU-bound. Use instancing or custom geometry for anything dense. |
| Selection outline on imported meshes | Medium | Inverted hull needs smooth normals. Plan a `QQuick3DRenderExtension` or post-process outline spike when mesh import lands. |
| Spline editing (Milestone 7) | Low–medium | Lines are 1 px `Lines` primitives. Thick or anti-aliased curves need triangle-strip geometry (custom `QQuick3DGeometry`). Not tested. |
| Camera matching to AE (Milestone 6) | Low (renderer side) | Qt cameras expose FOV, near/far and ortho magnification. AE zoom → FOV, PAR and two-node POI belong in tested core math, not in the viewport. |
| Gizmo precision at extreme distances | Low | Uses the closest-point-to-axis method with a parallel-ray guard. Far clip is 200,000 and near clip is adaptive. Check depth precision with real AE comp scales. |
| Use of private Qt API | Avoided | Everything here uses public API. Keep it that way to survive Qt upgrades. |
| Qt upgrade (6.11+) | Low | aqtinstall could not list 6.11+ on this machine. Retest the removal stall on newer Qt before investing in workarounds. |

## 8. Recommended implementation strategy

1. **SceneData in `core/`** (Milestone 2). Promote `ProtoSceneModel`'s ideas into Qt-free C++ with
   stable IDs, validated parenting, quaternion rotation, and change sets (`added`, `removed`,
   `changed` with field masks). Keep the AE ↔ Qt coordinate conversions (180° about X) and Euler
   order handling there, with tests.
2. **Viewport adapter in `viewport/Scene/`.** A `SceneBridge` successor that consumes change sets
   incrementally:
   - one QML delegate per object, tracked with `QPointer`;
   - **reuse** nodes when an ID reappears;
   - **pool** instead of deleting during sync;
   - never rebuild everything on refresh.
3. **Navigation as its own component** (`viewport/Navigation/`). The camera rig state stays outside
   SceneData. Port the orbit, pan, dolly, fly and focus logic. Keep "look through camera" read-only;
   writing to a scene camera is always an explicit, undoable command.
4. **Gizmos in an overlay View3D** (`viewport/Gizmos/`). Keep `GizmoMath` as the tested core. Drags
   produce preview transforms, and on release produce a single undoable command (undo stack,
   Milestone 2).
5. **Selection and picking** (`viewport/Selection/`). `View3D.pick` for clicks; projected bounds,
   not just centres, for box select; inverted-hull outline for primitives; schedule the
   RenderExtension outline spike before mesh import.
6. **Overlays** (`viewport/Overlays/`). Line geometry for grid, links, frusta and paths; 2D Qt Quick
   for labels; refresh on demand only.
7. **Performance budget.** Target ≤ 1,000 discrete Models for interactive scenes (≈170 fps here).
   Use instancing for anything bulk. Keep `--benchmark` as a regression tool and add it to CI later
   (not in CTest; it needs a GPU).

Repro for the Qt teardown stall ([`prototypes/viewport/repro/teardown_repro.qml`](../../prototypes/viewport/repro/teardown_repro.qml), run with `qml.exe teardown_repro.qml -- 5000 0`, nested variant `-- 5000 1`; set `QT_FORCE_STDERR_LOGGING=1` to see the result):
`Repeater3D` with N plain `Model { source: "#Cube" }`. Set the model count to 0 and time the
following frames.

## 9. How to reproduce

```powershell
scripts\build.ps1 -Config Release -Test
build\windows-msvc\bin\Release\SpatialAe_ViewportPrototype.exe --smoke-test --log-stderr
build\windows-msvc\bin\Release\SpatialAe_ViewportPrototype.exe --benchmark docs\prototypes\viewport-benchmark.md
```

Diagnostic switches (prototype only):
- `SPATIALAE_BENCH_SCENARIOS` takes a JSON scenario list, for example
  `[{"name":"x","count":3000,"settleFrames":90,"gc":true}]`.
- `SPATIALAE_BRIDGE_DELETE` selects the teardown strategy: `detach-delete` (default), `delete`, `later`,
  `detach-later` or `chunk`.
