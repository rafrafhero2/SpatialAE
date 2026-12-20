# Architecture

This document describes what exists today. Planned subsystems are listed in
`CLAUDE.md` and are added here only once they are implemented.

## Layers

```text
┌─────────────────────────────────────────────┐
│ app/   RAF3D.exe                            │  process lifetime, wiring
│   Application ── owns ──► ErrorReporter     │
│               ── owns ──► ae::AeLink        │
│               ── owns ──► AppViewModel      │
│               ── owns ──► QQmlApplicationEngine
└──────────────┬──────────────────────────────┘
               │ setInitialProperties({ appModel })
┌──────────────▼──────────────────────────────┐
│ ui/    QML module RAF3D.UI (static)         │  presentation only
│   ViewModels/  C++ QObjects exposed to QML  │
│   qml/         Main.qml, Panels, Components,│
│                Theme (design tokens)        │
└──────────────┬──────────────────────────────┘
               │ uses
┌──────────────▼──────────────────────────────┐
│ core/  raf3d_core (Qt Core only)            │  logic, no UI dependency
│   Diagnostics/   Logging, ErrorReporter     │
│   Math/          Vec3, Quat, Mat4, Transform│
│                  Euler, AeCoordinates       │
│   Camera/        CameraMath (zoom, project) │
│                  CameraRig, CameraSetup     │
│   Scene/         SceneData (authoritative)  │
│   Animation/     keyframes, sampling, time  │
│   Serialization/ SceneSerializer (JSON)     │
└─────────────────────────────────────────────┘
```

Dependency rules:

- `core` links **only** `Qt6::Core`. It must not include Qt Gui, Qml or Quick
  headers, so it can be unit-tested without a UI and reused by future
  integration code.
- `ui` depends on `core`. QML files never hold authoritative state; they bind to
  view-model properties and call `Q_INVOKABLE` methods.
- `app` depends on both and is the only place that knows about process
  startup, Win32 crash handling and the QML engine.

## C++ ↔ QML contract

- C++ types are registered declaratively (`QML_ELEMENT`) in the `RAF3D.UI`
  module, which is built as a static library with `qt_add_qml_module` and
  imported in `main.cpp` with `Q_IMPORT_QML_PLUGIN(RAF3D_UIPlugin)`.
- View models are **created and owned by C++** and are `QML_UNCREATABLE`.
- The root `Main.qml` declares `required property AppViewModel appModel`; the
  application provides it through `QQmlApplicationEngine::setInitialProperties`.
  Child panels receive it through their own `required property`. There are no
  context properties and no global singletons holding state.
- QML-side styling values come from the `Theme` singleton only.
- Preferences are two more C++ objects handed to `Main.qml` the same way:
  `AppSettings` (typed settings, clamped, saved to an INI file as they
  change) and `ShortcutRegistry` (every shortcut's action id, default and
  the user's choice). Every menu `Action` binds its shortcut to
  `shortcuts.keys[id]`, so changes apply at once; the application applies
  the settings C++ owns (live sync, parent links, snapping steps, local axes).

`AppViewModel` currently exposes: application name, version, build
configuration, Qt version, log file path, status message, error count, and
the After Effects link state (`hostConnected`, `hostState`, `hostStatusText`,
`hostName`, `hostDetail`, `hostTestRunning`, `cepState`, `cepDetail`), taken
from the two `AeLink`s. It offers
`reportUiError()`, `openLogFolder()`, `raiseTestError()` and
`testHostConnection()`.

## After Effects link (`integration/`)

RAF3D.exe talks to the `RAF3D_Bridge.aex` AEGP inside After Effects over a
Windows named pipe. Three libraries, each depending only on the one before:

- `raf3d_protocol`: JSON, messages, framing and the session state machines.
  Standard C++ only, unit-tested with simulated time.
- `raf3d_pipe`: the named-pipe client and server (Win32). The Bridge uses the
  server; the client runs on its own I/O thread.
- `raf3d_ae_link`: `ae::AeLink`, a `QObject` that delivers responses and state
  changes on the thread that owns it. `Application` owns it and gives it to
  `AppViewModel`.

`core/` does not depend on any of them. Nothing in the scene is synchronized
yet; version 1 of the protocol only connects, tests the link and reads
project information. Details: [ipc-protocol.md](ipc-protocol.md).

## Scene model (`core/Scene`)

`SceneData` is the authoritative scene: stable never-reused ids, a validated
object hierarchy (no cycles), local transforms with derived world matrices,
cameras, lights, layers and models, visibility/lock/selection, animation
containers, synchronization metadata, JSON serialization and incremental
change sets. It is tested without any UI but **not yet used by the app or the
viewport**. Details, conventions and file format: [scene-data.md](scene-data.md).

## Animation (`core/Animation`)

AE-level keyframes (nothing flattened), sampling that follows After Effects'
interpolation rules as measured in AE 26.3, frame-rate and timecode
conversion, and expression state. Expressions are stored, not evaluated.
Details: [animation.md](animation.md).

## Coordinate and camera math (`core/Math`, `core/Camera`)

The only place that converts between After Effects and RAF 3D space:

- comp origin and axes;
- pixel aspect ratio;
- Orientation/Rotation order;
- auto-orient look-at;
- zoom ↔ field of view;
- projection to comp pixels.

Every AE rule was measured in After Effects 26.3, and the measurements are test
fixtures. See [coordinate-systems.md](coordinate-systems.md).

## Cameras: navigation, rigs and After Effects cameras

Three cameras are kept apart (CLAUDE.md §11):

| Camera | Where | Changed by | Reaches After Effects |
| --- | --- | --- | --- |
| Navigation camera | `viewport::OrbitView` in `ViewportController` | orbit, pan, zoom, frame, presets, bookmarks | never |
| Camera rig | `camera::CameraRig` in `ui::CameraRigs` | navigating while looking through it, the rig panel | only by Apply to AE camera (below) |
| AE camera | a `SceneData` camera object (the AE layer) | pending edits (Inspector, gizmo) and Commit | on Commit only |

`ViewportController.camera` says what the view looks through: `free`,
`ae:<layer id>` or `rig:<id>`. Looking through an AE camera copies its
pose into the navigation camera and follows it when the scene changes;
navigating then leaves it for the free view, so the AE camera never moves.
Looking through a rig makes navigation steer the rig in its own way
(`camera::orbitRig`, `panRig`, `dollyRig`, `turnHead`, `flyRig`).

Rigs (Free, Orbit, Advanced; see `core/Camera/CameraRig.h` for the
conventions) and view bookmarks are not part of `SceneData`: they are RAF
3D's own, saved per comp (project path and comp id) in
`%LOCALAPPDATA%\RAF3D\cameras.json` (`camera::CameraSetup`, versioned
JSON, read leniently). Test runs (`--smoke-test`, `--no-ae-link`) save
none. A rig can aim at a layer by its AE layer id, so it follows the layer
through renames, reorders and time changes.

**Apply to AE camera** (`ViewportController::applyRigToAeCamera`) is the
one way a rig reaches After Effects: `sync::aeMatchCamera` solves the AE
camera's Position, Point of Interest, X/Y/Z Rotation (Orientation kept) and
Zoom so its imported world matrix equals the rig's pose, also under a parent
(approximate only under an unevenly scaled parent).
`SceneViewModel::matchAeCamera` applies them as one pending edit group, all
or nothing, so Commit writes them and Ctrl+Z undoes them.

**Undo.** Pending AE edits (`AeEditSession`) and rig changes (`CameraRigs`)
keep separate histories; each step carries a number from
`undo::nextUndoSerial()`, and Edit > Undo undoes whichever history holds
the newest step. A rig value dragged in the panel, or a rig steered in the
viewport, is one step while it keeps changing.

## QML module layout

QML files are organised in folders on disk (`Panels/`, `Components/`,
`Theme/`) but flattened into the module root through `QT_RESOURCE_ALIAS`, so
every file can use every other module type without extra imports.

## Editor interface (`ui/qml`)

`Main.qml` is the shell: menu bar, `MainToolbar`, a `SplitView` of
`SceneHierarchyPanel` | (`ViewportPanel` over `TimelinePanel`) |
`InspectorPanel`, and `StatusBar`. Each panel is a `PanelFrame` and takes the
view models as required properties; none holds scene state.

| Piece | Shows | Data from |
| --- | --- | --- |
| `MainToolbar` | project › comp, format, Read, Undo, Discard, Commit | `SceneViewModel` (`projectName`, `compName`, `compSummary`, edit state) |
| `ConnectionIndicator` | link state pill; popup with plug-in, CEP panel, live sync, project, test | `AppViewModel`, `SceneViewModel.syncStatus` |
| `SceneHierarchyPanel` | layers as a tree, kind icons, eye and lock toggles, inline rename, drag to reorder or parent, context menu, edits, warnings | `SceneTreeModel`; edits through `SceneViewModel` (`renameObject`, `setLayerSwitch`, `dropObjects`, `arrangeSelection`, `setParents`) |
| `ViewportPanel` | Qt Quick 3D view (perspective and orthographic cameras); transform and view toolbars, camera switcher, bookmarks, gizmo, box select, labels, axis indicator, preview chip | `ViewportController` (navigation, `pickAt`, `selectInRect`, `gizmo*`, `labels`, `axes`, `camera`, `cameraChoices`, `switchTo`, `newRig`, bookmarks), `DrawingGeometry` |
| `CameraRigPanel` | the rig looked through: mode, target, look-at, boom / camera parameters, lens (zoom, angle of view, focal length) | `CameraRigs` (`rig`, `setRigValue`, `setRigMode`, `setRigTarget`, `renameRig`, `duplicateRig`, `deleteRig`) |
| `TimelinePanel` | ruler, layer spans, keyframes, read-time playhead | `SceneViewModel.timeline`, `timecodeAt` |
| `InspectorPanel` | properties of the selection (one layer, or what several share) or the comp, editing | `SceneViewModel.inspectorSections`; rows carry `objectIds`, edits through `setComponents`, `setColor`, `setParents`, `setLayerSwitch`, `renameObject`; dragged numbers through `beginScrub` / `scrubBy` / `endScrub` / `cancelScrub` (one undo group, preview at most every 33 ms). Sections and rows are repeated by count and read their data by index, so a new selection or edit updates the existing rows instead of re-creating them; each row loads only the editor its kind needs |
| `PreferencesDialog` | General, Viewport and Shortcuts tabs (key capture, conflicts, reset) | `AppSettings`, `ShortcutRegistry` |
| `StatusBar` | messages, problems, pending edits, live sync | both view models |

Math the overlays need is done in C++ and unit-tested: the view presets
(`viewport::presetRotation`) and the axis indicator
(`viewport::aeAxesOnScreen`) use the central AE ↔ RAF axis change.

Viewport interaction that must be exact is C++ (`viewport/`), and QML only
draws and forwards pointer positions:

- `Navigation/ViewProjection`: world ↔ pixel for perspective and
  orthographic views. Picking (`pickObjectAt`, pixel tolerance), box
  selection (`objectsInRect`) and the gizmo all use it; the Qt Quick 3D
  cameras get the same values, and the smoke test checks that both put
  points on the same pixels (measured: 0.0015 px).
- `Gizmos/TransformGizmo`: move, rotate and scale handles as screen
  polylines (constant size, always on top), hit testing, and drags that
  give a world translation, a rotation about a world axis or scale factors
  along the object's AE axes.
- `CameraControls/RigDrawing`: how a camera rig is drawn (its own colour,
  frustum, up marker, target cross and the line to it).
- `core/Sync/AeTransformEdits`: turns that change into After Effects values
  for each layer (Position, Point of Interest, X/Y/Z Rotation, Scale) with
  the central conversions; `SceneViewModel` applies them as pending edits in
  an `AeEditSession` group, so a drag is one undo step and a cancelled drag
  leaves nothing behind. The
timeline lists keys from the read and marks keys that differ from the base
read as pending; keys AE counted but did not list (older reads) are shown as
a count, never placed at guessed times.

Shared components: `Icon` (line icons drawn as SVG paths with Qt Quick
Shapes; no image files), `ToolbarButton` (icon and/or label, `primary` for
the main action), `StatusDot`, `Tag`, `EmptyState`, `NumberField`,
`ErrorToast`. Colors, spacing, sizes, fonts, layer-kind colors and icons,
and animation timings come from `Theme`.

## Diagnostics

### Logging (`core/Diagnostics/Logging`)

- A process-wide Qt message handler writes every message to
  `%LOCALAPPDATA%\RAF3D\logs\raf3d-<timestamp>.log`, to an attached debugger
  (`OutputDebugString`) and optionally to stderr.
- Categories: `raf3d.app`, `raf3d.core`, `raf3d.ui`, `raf3d.qml`, `raf3d.error`.
- Debug messages are off unless `--verbose` is passed or `QT_LOGGING_RULES`
  enables them.
- Warnings and worse are flushed immediately; source file and line are
  appended to them.
- The 10 most recent log files are kept.

### Error reporting (`core/Diagnostics/ErrorReporter`)

- `ErrorReporter::report(severity, source, message, details)` is thread safe,
  logs the report, keeps a bounded history (200) and emits `reported`.
- `AppViewModel` listens with a queued connection and raises `errorRaised` for
  warnings and worse; `Main.qml` shows them in an `ErrorToast` and the status
  bar shows a problem count.
- QML engine warnings are routed into the reporter (source `QML`).

### Fatal errors and crashes (`app/Application`)

- If the QML root object cannot be created, a native Win32 message box is
  shown (no dependency on QML) and the process exits with code 1.
- `SetUnhandledExceptionFilter` and `std::set_terminate` write a minidump to
  `%LOCALAPPDATA%\RAF3D\crashes` and log the event.

## Build configurations

- Generator: Ninja Multi-Config, configurations `Debug` and `Release`.
- Release builds keep a separate PDB (`/Zi /DEBUG /OPT:REF /OPT:ICF`) so crash
  dumps can be symbolised.
- `RAF3D_BUILD_CONFIG` is compiled in and shown in the About dialog.
- CMake options: `RAF3D_BUILD_TESTS` (ON), `RAF3D_WARNINGS_AS_ERRORS` (OFF),
  `RAF3D_DEPLOY_ON_BUILD` (ON).

## Tests

- `tst_errorreporter`, `tst_logging`: Qt Test unit tests for `core`.
- `tst_transformmath`, `tst_scenedata`, `tst_sceneserializer`: transform math,
  the SceneData model and its serialization (see [scene-data.md](scene-data.md)).
- `tst_aecoordinates`, `tst_cameramath`: Euler angles, AE ↔ RAF conversion
  checked against After Effects measurements in `tests/fixtures/ae-measurements`,
  and camera optics (see [coordinate-systems.md](coordinate-systems.md)).
- `tst_viewport`: drawing data, picking (both projections), box selection,
  navigation, orthographic framing, view presets, the axis indicator, and
  the gizmo's hit testing and drags (move along an axis and in a plane,
  rotate by the ring or edge-on, scale, snapping).
- `tst_aetransformedits` (`match*`): a camera pose applied to the two-node
  and one-node AE cameras, top-level, under a scaled parent, aimed off axis,
  and under a squashed parent (approximate), checked by re-importing.
- `tst_aetransformedits`: gizmo changes to AE values, checked by writing them
  into a comp read from After Effects, importing it again and comparing
  world positions and axes (top-level, nested and squashed parents,
  separated dimensions, two-node and one-node cameras, 2D layers), and edit
  groups as one undo step.
- `tst_sceneviewmodel`: the interface's view-model data (timeline tracks and
  keys, pending edits on keys, project information, timecodes) from a comp
  read in After Effects, and the Scene panel / Inspector edits: rename,
  switches and locking, several layers as one all-or-nothing step, the
  multi-selection inspector, reorder and arrange, drops that parent or
  unparent, camera and light options.
- `tst_camerarig`: camera rig conventions (pan, tilt, roll), the pose of
  each mode, placing a rig at a view and changing its mode without moving
  the view, targets that follow a layer, navigation per mode, ranges, and
  saving (round trip, lenient reading).
- `tst_sceneviewmodel` (`cameraRigsNeverTouchTheScene`): through the
  viewport controller, AE cameras and every rig mode are looked through,
  steered, switched and bookmarked with no pending edit and every layer's
  world matrix unchanged; a rig aimed at a layer follows it; rigs and
  bookmarks are kept per comp. `rigAppliedToAeCameraAndUndoOrder`: Apply
  makes both AE cameras see the rig's view, and Edit > Undo walks back rig
  changes and AE edits in the order they were made.
- `tst_preferences`: the shortcut registry (unique valid defaults, changes,
  conflicts and replacing, reserved keys, key presses to sequences, saving
  and ignoring a hand-edited file) and the settings (ranges, saving).
- `app_smoke_test`: runs `RAF3D.exe --smoke-test`, which loads the real QML
  shell, waits for the first rendered frame, and fails on any QML warning or
  reported problem. With `--ae-comp` it also drags the gizmo through the
  controller (one pending edit, undone in one step) and compares Qt Quick
  3D's projection with the controller's in both projections (under 1 px).
- `tst_gizmomath`: unit tests for the viewport prototype's gizmo/camera math.
- `viewport_prototype_smoke_test`: runs the viewport prototype's end-to-end
  checks (picking, gizmo drag, reparenting, orthographic, navigation isolation).

## Viewport direction

The viewport prototype (`prototypes/viewport/`) confirmed Qt Quick 3D for the
editor viewport. The rules that carry forward (details and measurements in
[prototypes/viewport-prototype-report.md](prototypes/viewport-prototype-report.md)):

- SceneData stays authoritative in C++; render nodes are QML delegates created
  and driven by a C++ bridge (Qt 6.10 keeps Node/Model C++ classes private).
- Scene sync is incremental, keyed by stable ID; nodes are reused, not rebuilt
  (bulk node removal is superlinear in Qt Quick 3D 6.10).
- Gizmos render in a transparent overlay View3D; overlays refresh on demand.
- Dense helpers use instancing; discrete Models are budgeted (~1,000 for
  interactive scenes on the reference machine).
