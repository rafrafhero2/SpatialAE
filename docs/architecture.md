# Architecture

This document describes what exists today. Planned subsystems are listed in
`CLAUDE.md` and are added here only once they are implemented.

## Layers

```text
┌─────────────────────────────────────────────┐
│ app/   SpatialAe.exe                            │  process lifetime, wiring
│   Application ── owns ──► ErrorReporter     │
│               ── owns ──► ae::AeLink        │
│               ── owns ──► AppViewModel      │
│               ── owns ──► QQmlApplicationEngine
└──────────────┬──────────────────────────────┘
               │ setInitialProperties({ appModel })
┌──────────────▼──────────────────────────────┐
│ ui/    QML module SpatialAe.UI (static)         │  presentation only
│   ViewModels/  C++ QObjects exposed to QML  │
│   qml/         Main.qml, Panels, Components,│
│                Theme (design tokens)        │
└──────────────┬──────────────────────────────┘
               │ uses
┌──────────────▼──────────────────────────────┐
│ core/  spatialae_core (Qt Core only)            │  logic, no UI dependency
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

- C++ types are registered declaratively (`QML_ELEMENT`) in the `SpatialAe.UI`
  module, which is built as a static library with `qt_add_qml_module` and
  imported in `main.cpp` with `Q_IMPORT_QML_PLUGIN(SpatialAe_UIPlugin)`.
- View models are **created and owned by C++** and are `QML_UNCREATABLE`.
- The root `Main.qml` declares `required property AppViewModel appModel`; the
  application provides it through `QQmlApplicationEngine::setInitialProperties`.
  Child panels receive it through their own `required property`. There are no
  context properties and no global singletons holding state.
- QML-side styling values come from the `Theme` singleton only.
- Buttons, drop-downs, fields, menus, dialogs and the like are the `Styled*`
  components in `ui/qml/Controls`, never the stock Qt types (`tst_branding`
  checks). `ToolbarButton` is for toolbars, `NumberField` for numbers. Tool
  tips are Qt's, in the window's palette.
- Preferences are two more C++ objects handed to `Main.qml` the same way:
  `AppSettings` (typed settings, clamped, saved to an INI file as they
  change) and `ShortcutRegistry` (which keys run which command, in which
  panel; docs/shortcuts.md). The application applies the settings C++ owns
  (live sync, parent links, snapping steps, local axes).
- Shortcuts are listened for in one place, `CommandKeys` in `Main.qml`, which
  triggers the `CommandAction` with the command's id. The `Keymap` singleton
  links the two within the window and knows the panel clicked last; it holds
  no scene state.

`AppViewModel` currently exposes: application name, version, build
configuration, Qt version, log file path, status message, error count, and
the After Effects link state (`hostConnected`, `hostState`, `hostStatusText`,
`hostName`, `hostDetail`, `hostTestRunning`, `cepState`, `cepDetail`), taken
from the two `AeLink`s. It offers
`reportUiError()`, `openLogFolder()`, `raiseTestError()` and
`testHostConnection()`.

## After Effects link (`integration/`)

SpatialAe.exe talks to the `SpatialAe_Bridge.aex` AEGP inside After Effects over a
Windows named pipe. Three libraries, each depending only on the one before:

- `spatialae_protocol`: JSON, messages, framing and the session state machines.
  Standard C++ only, unit-tested with simulated time.
- `spatialae_pipe`: the named-pipe client and server (Win32). The Bridge uses the
  server; the client runs on its own I/O thread.
- `spatialae_ae_link`: `ae::AeLink`, a `QObject` that delivers responses and state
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

`KeyEditing` edits keys the way After Effects does, on `anim::Keyframe`
lists: Easy Ease (in, out, both; 33⅓ % influence, speed 0), Linear, Hold,
ease shapes as multiples of a segment's average speed (the Snappy Pop,
Smooth Settle and Strong Overshoot presets; negative speeds are refused on
spatial and orientation channels), copying an ease between keys, and the
Graph Editor's value and speed curves with their Bezier handles. A handle
drag changes only a side's influence and speed (`dragGraphHandle`), so the
result is AE's own temporal ease representation and commits unchanged.

## Coordinate and camera math (`core/Math`, `core/Camera`)

The only place that converts between After Effects and SpatialAe space:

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
| Camera rig | `camera::CameraRig` in `ui::CameraRigs` | navigating while looking through it, the Inspector, its keys (Timeline, Graph Editor) | by Commit (below), or Apply |
| AE camera | a `SceneData` camera object (the AE layer) | pending edits (Inspector, gizmo) and Commit | on Commit only |

`ViewportController.camera` says what the view looks through: `free`,
`ae:<layer id>` or `rig:<id>`. Looking through an AE camera copies its
pose into the navigation camera and follows it when the scene changes;
navigating then leaves it for the free view, so the AE camera never moves.
Looking through a rig makes navigation steer the rig in its own way
(`camera::orbitRig`, `panRig`, `dollyRig`, `turnHead`, `flyRig`).

Rigs (Free, Orbit, Advanced and Path; see `core/Camera/CameraRig.h` for the
conventions) and view bookmarks are not part of `SceneData`: they are SpatialAe
3D's own, saved per comp (project path and comp id) in
`%LOCALAPPDATA%\SpatialAe\cameras.json` (`camera::CameraSetup`, versioned
JSON, read leniently). Test runs (`--smoke-test`, `--no-ae-link`) save
none. A rig aimed at a layer is aimed at where that layer was
(`RigTarget::placed`): the layers a commit makes cannot follow it, so the
preview does not either. Aiming again moves the point.

**Motion paths are a rig mode.** A Path rig carries a `camera::CameraPath`
(points, tangents, timing, aim): the camera follows the spline. Animation
presets (`CameraRigs::applyRigPreset`) turn the selected rig into a Path rig
from its pose at the playhead (or rebuild a Path rig's path from its start);
`camera::fitPathSpan` keeps a new path inside the comp. Camera setup JSON
version 2 keeps a rig's path inside the rig; version 1's separate "paths"
are read as Path rigs.

**Rig animation** (`core/Camera/RigAnimation`). A rig's values can be keyed:
`CameraRig::animation` is an ordinary `anim::AnimationContainer` (one
channel per `camera::rigParams()` value: position, pan, tilt, target point,
azimuth, elevation, distance, truck, pedestal, head pan and tilt, roll,
zoom, focus distance, aperture, path progress), sampled with After Effects'
rules (`rigAtTime`), serialized with `SceneSerializer`'s animation format.
`rigWithEdit` keys a changed keyed value at the playhead, so the Inspector
and the viewport key a rig the way After Effects keys a property.
`rigPoseAt` gives the pose at any time (a Path rig: its path, or its keyed
Progress along it). `bakeRigKeys` turns any rig animation into one linear
Position and Point of Interest key per frame (plus Zoom, Z Rotation and
depth of field keys when they change) for After Effects; it is only used
where After Effects keys cannot hold the animation exactly (below).

**Keyframe editing** (`ui::KeyframeEditor`, `SceneViewModel.keys`) is one
selection and one set of edits for both kinds of keys: AE keys (pending
`AeEditSession` edits that keep every ease, tangent and flag not changed,
undone by Edit > Undo, written on Commit) and rig keys (`CameraRigs`, SpatialAe
3D's own history). Ids: channels `L|<layer>|<property>|<dimension>` and
`R|<rig>|<param>`, keys `<channel>@<seconds>`. It serves the Timeline's
twirled-open rows, retiming, copy / paste / delete, the ease commands (F9
family) and the Graph Editor (`graph()`, handle drags as one undo step). An
edit touching both kinds of keys is one undo step (`linkUndoSteps`). A Path
rig's points are the channel `R|<rig>|path` (one Position-like key per
point): retimed, eased (`PathPoint::ease`) and deleted like any key.

**Selection** is one list of layers and rigs (`SceneViewModel.selectedItems`,
`clickItem`: replace, toggle, range, both), shared by the Scene panel and the
Timeline; Delete and U act on all of it.

**A rig is one layer in SpatialAe and becomes AE layers on Commit**
([ADR 0002](decisions/0002-native-camera-rigs.md), "Revision"). Every rig is
one `camera::CameraRig` with an in and out point. `sync::expandRigForCommit`
makes its After Effects layers in a copy of the edit session: Root and control
nulls plus a camera (`sync::rigLayerChain`, one AE property per control), or
one two-node camera for a Path rig; `newSpan` trims them. They go out with the
other pending edits as one transaction and are verified by the re-read.

- *What is hidden.* The created layers are tagged `spatialae:bakedOutput` by their
  AE layer id in SpatialAe's store (`NativeStore`, `aeTags`), not in the AE
  project. Only layers with that tag, of a rig SpatialAe knows, are left out of
  the panels and the viewport: never by name or type.
- *What is pending.* `CameraRigs` keeps each rig as last committed (`committed`
  in `cameras.json`, outside undo). A rig that differs is pending; a
  committed rig that was deleted is pending too, and the commit deletes its
  layers. A commit of a changed rig deletes the previous layers and makes new
  ones in the same transaction; what was parented to them is unparented,
  keeping its place, and named in the status line.
- *Undo in After Effects.* When a rig's camera is gone, or an older version is
  back (`spatialae:replaced`), the rig is pending again.
- *Older files.* Rigs kept as SpatialAe's own layers become single rigs when the
  comp is shown (`CameraRigs::adoptNativeRigs`), unless another layer is
  parented to them, they are parented themselves, or the result would look
  different; those stay layers.

`AeEditSession` still holds SpatialAe's own layers (3D models, and such older
rigs) as pending new layers marked native: they survive Discard and new reads
and are saved per comp in `sync::NativeStore` (`<data>/native/<uuid>.json`).

**Apply to AE camera** (`ViewportController::applyRigToAeCamera`) sets an
AE camera to a rig's view at the playhead: `sync::aeMatchCamera` solves the AE
camera's Position, Point of Interest, X/Y/Z Rotation (Orientation kept) and
Zoom so its imported world matrix equals the rig's pose, also under a parent
(approximate only under an unevenly scaled parent).
`SceneViewModel::matchAeCamera` applies them as one pending edit group, all
or nothing, so Commit writes them and Ctrl+Z undoes them.

**Undo.** Pending AE edits (`AeEditSession`) and rig changes (`CameraRigs`)
keep separate histories; each step carries a number from
`undo::nextUndoSerial()`, and Edit > Undo undoes whichever history holds
the newest step. A rig value dragged in the Inspector, or a rig steered in
the viewport, is one step while it keeps changing.

**Shake and presets** are described in [rig-presets.md](rig-presets.md), images made
3D in [image-to-3d.md](image-to-3d.md).

**Framing guides** (rule of thirds, action and title safe at 90 % and 80 %, centre
cross) are drawn by `SafeGuides.qml` over the viewport from rects of
`viewport/Overlays/SafeGuides`, only while a camera is looked through. They are
plain QML items: switching one never touches the scene, and nothing of them
reaches After Effects. Their switches are kept with the other settings.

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
| `ViewportPanel` | Qt Quick 3D view (perspective and orthographic cameras); transform and view toolbars, camera switcher, bookmarks, gizmo, box select, labels, axis indicator, preview chip | `ViewportController` (navigation, `pickAt`, `selectInRect`, `gizmo*`, `labels`, `axes`, `camera`, `cameraChoices`, `switchTo`, `newRig`, bookmarks), `DrawingGeometry`; textured view: `ViewportAssets`, `TexturedQuadGeometry`, `CachedTexture`, `ObjectPlacement`, `ModelNode` ([textured-view.md](textured-view.md)) |
| `TimelinePanel` | ruler, layer spans, keyframes, playhead (scrub, play, frame steps), rig tracks, tracks twirled open to their animated properties (select, drag to retime), the edited motion path's span and points; the Graph Editor in place of the tracks | `SceneViewModel.timeline`, `time`, `setTime`, `playing`, `timecodeAt`; `KeyframeEditor` (`rows`, `trackKeys`, `rigTracks`, `select*`, `moveSelected`); `CameraRigs` path API |
| `GraphEditor` | value or speed graph of the chosen properties, keys, Bezier handles of selected keys (drag, Shift lock, readout), box select, the one-click eases and presets, copy / paste ease | `KeyframeEditor` (`graph`, `beginHandleDrag` / `dragHandle` / `endHandleDrag` / `cancelHandleDrag`, `applyEase`, `copyEase`, `pasteEase`) |
| `FocusPanel`, `FocusAssist` | focus values, click to focus, rack and follow focus; peaking and blur map as a colouring of the finished picture (docs/focus.md) | `FocusTools` (`SceneViewModel.focus`), `AppSettings` |
| `FeedbackDialog` | Help > Send Feedback: category, name, email, message, preview of the diagnostic info (docs/feedback.md) | `Feedback` |
| `RigInspector` | the selected rig (`CameraRigs.selectedRig`) in the Inspector: mode (Free, Orbit, Advanced, Motion Path), animation preset and Preview, target, values with stopwatches and key navigation, the motion path (timing, aim, lens, points), lens and depth of field, Apply to an AE camera; angles as turns and degrees (`RotationField`) | `CameraRigs` (`rig`, `setRigValue`, `setRigMode`, `setRigAnimated`, `toggleRigKey`, `goToRigKey`, `applyRigPreset`, path API), `ViewportController` (`applyRigToAeCamera`) |
| `InspectorPanel` | properties of the selection (one layer, or what several share) or the comp, editing | `SceneViewModel.inspectorSections`; rows carry `objectIds`, edits through `setComponents`, `setColor`, `setParents`, `setLayerSwitch`, `renameObject`; dragged numbers through `beginScrub` / `scrubBy` / `endScrub` / `cancelScrub` (one undo group, preview at most every 33 ms). Sections and rows are repeated by count and read their data by index, so a new selection or edit updates the existing rows instead of re-creating them; each row loads only the editor its kind needs |
| `PreferencesDialog` | General and Viewport tabs | `AppSettings` |
| `ShortcutsDialog`, `ShortcutKeyboard` | Edit > Keyboard Shortcuts: presets, the drawn keyboard, commands and their keys (docs/shortcuts.md) | `ShortcutEditor` on `ShortcutRegistry` |
| `StatusBar` | messages, problems, pending edits, live sync | both view models |

Math the overlays need is done in C++ and unit-tested: the view presets
(`viewport::presetRotation`) and the axis indicator
(`viewport::aeAxesOnScreen`) use the central AE ↔ SpatialAe axis change.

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
  `%LOCALAPPDATA%\SpatialAe\logs\spatialae-<timestamp>.log`, to an attached debugger
  (`OutputDebugString`) and optionally to stderr.
- Categories: `spatialae.app`, `spatialae.core`, `spatialae.ui`, `spatialae.qml`, `spatialae.error`.
- Debug messages are off unless `--verbose` is passed or `QT_LOGGING_RULES`
  enables them.
- Warnings and worse are flushed immediately; source file and line are
  appended to them.
- The 10 most recent log files are kept; one session keeps 16 MB at most, and
  repeated messages are counted instead of written.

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
- `CrashHandler` writes a report and a minidump of any crash to
  `%LOCALAPPDATA%\SpatialAe\crashes`; the next start offers to report it
  (`CrashNotice`, `core/Diagnostics/CrashReports`). See
  [reliability.md](reliability.md).

## Build configurations

- Generator: Ninja Multi-Config, configurations `Debug` and `Release`.
- Release builds keep a separate PDB (`/Zi /DEBUG /OPT:REF /OPT:ICF`) so crash
  dumps can be symbolised.
- `SPATIALAE_BUILD_CONFIG` is compiled in and shown in the About dialog.
- CMake options: `SPATIALAE_BUILD_TESTS` (ON), `SPATIALAE_WARNINGS_AS_ERRORS` (OFF),
  `SPATIALAE_DEPLOY_ON_BUILD` (ON).

## Tests

- `tst_errorreporter`, `tst_logging`: Qt Test unit tests for `core`.
- `tst_stability`, `tst_crashhandler`: large scenes, lost connections, shutdown,
  long sessions and crashes (see [reliability.md](reliability.md)). Speed is measured
  by `spatialae_bench`, by hand (see [performance.md](performance.md)).
- `tst_transformmath`, `tst_scenedata`, `tst_sceneserializer`: transform math,
  the SceneData model and its serialization (see [scene-data.md](scene-data.md)).
- `tst_aecoordinates`, `tst_cameramath`: Euler angles, AE ↔ SpatialAe conversion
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
  world matrix unchanged (rigs are SpatialAe's own layers); a rig aimed at a
  layer is placed where the layer is and aimed again on request; rigs (in
  the native store) and bookmarks are kept per comp.
  `nativeRigsMigrateRedoAndOpen`: rigs of an older `cameras.json` become
  native layers once (backup kept, no undo step, Path rigs left), redo, the
  stopwatch keying a layer, a rig's layer opening its rig, and reload. `rigAppliedToAeCameraAndUndoOrder`: Apply
  makes both AE cameras see the rig's view, and Edit > Undo walks back rig
  changes and AE edits in the order they were made.
- `tst_controlnullmath`: proofs for automatic control nulls
  ([ADR 0002](decisions/0002-native-camera-rigs.md), D5): a null with Anchor
  Point = Position is the identity at any pixel aspect and under any parent;
  with Easy Ease control keys the world position and orientation equal the
  request at each edit and the base elsewhere, and velocity and angular
  velocity are continuous; linear keys are caught as a jump; a turn under a
  non-uniformly scaled parent is reported as not exact.
- `tst_rigaelayers`: a rig as After Effects layers (ADR 0002, D4): the layer
  chain of every mode equals the rig's pose at PAR 1.0, 0.9091 and 1.3333
  (also AE's exact-vertical look-at), every control map matches the chain,
  mapped keys sample the same, and native layers in an edit session import
  to the rig's camera, stay out of plan / count / describe, survive Discard
  and new reads of the same comp, undo and redo, and refuse AE layers as
  children.
- `tst_rigcommit`: rigs through the real pipe against a stand-in Bridge:
  commit, trimming, replacing, undo in "After Effects", deleting, conversion
  of older rigs, the mixed selection, U, and a path's keys.
- `tst_nativerigs`: native rigs on layers (ADR 0002): every mode read back
  equal at three pixel aspects, keyed rigs sampling like the rig each frame,
  steering writing values or keys with undo / redo, mode changes keeping the
  pose, keys and Root transform (refused under a parent), names and target
  tags, the layer JSON round trip, native layers out of the recovery file,
  merged undo steps, and the native store (same-comp attach, backup
  fallback).
- `tst_preferences`: the settings (ranges, saving).
- `tst_shortcuts`: the built-in presets (no clashes, each application's own
  keys), modifiers and key presses to keys, panel keys, conflicts, undo,
  preset files (saved, renamed, deleted, damaged) and earlier versions' keys.
- `tst_shortcutsui`, `tst_shortcutsapp`: real key events, in a small window
  with the dialog and in the app's own `Main.qml` with a comp loaded.
- `app_smoke_test`: runs `SpatialAe.exe --smoke-test`, which loads the real QML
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
