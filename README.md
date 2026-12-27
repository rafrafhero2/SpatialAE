# SpatialAe

A native 3D editor for Adobe After Effects workflows, built with C++20, Qt 6
(Qt Quick / QML / Qt Quick 3D) and CMake. Windows only for now.

It shows the composition open in After Effects as a 3D scene, lets you move
layers, animate and build camera rigs there, and writes your changes back
when you press Commit, as one After Effects undo step.

## Install

1. Download `SpatialAe-Setup-v….exe` from the
   [latest release](https://github.com/rafrafhero2/SpatialAE/releases/latest).
2. Close After Effects and run it. The setup is not signed, so Windows
   SmartScreen may say "Windows protected your PC": *More info → Run anyway*.
3. Open After Effects, then *Window → Extensions → SpatialAe → Launch SpatialAe*
   (or start SpatialAe from the Start menu).

Needs Windows 10 (1809) or 11, 64-bit, and After Effects 2024 (24.4) or newer.
Tested with After Effects 2026 (26.3) only. SpatialAe finds new versions itself
and installs them when you press *Update Now* ([docs/updates.md](docs/updates.md)).
Uninstall it in Windows' *Settings → Apps*.

> **Status:** version 1.2.0.
>
> - **Works, checked in After Effects 26.3 (2026):** the connection, reading the
>   active comp (layers, cameras, lights), live sync, and committing
>   transforms, keyframes, parenting, names, switches, layer order, camera
>   and light values.
> - **Built and tested by the automated suites, not yet verified in After
>   Effects:** committing camera rigs, their motion layers and motion paths,
>   offset nulls, Timeline and Graph Editor keyframe edits, focus keys,
>   the Textured view's layer snapshots and light matching, camera shake and
>   rig presets ([docs/rig-presets.md](docs/rig-presets.md)), and images made
>   3D ([docs/image-to-3d.md](docs/image-to-3d.md)).
> - **Known gaps:** auto-orient along a path or towards the camera is not
>   reproduced, expressions are not evaluated (the value read is kept), and
>   After Effects' rendered depth of field is not shown.
>
> The full list, with evidence:
> [docs/ae-integration-capabilities.md](docs/ae-integration-capabilities.md).

## Building: requirements

| Tool | Version | Notes |
| --- | --- | --- |
| Windows | 10 / 11 x64 | |
| Visual Studio 2022 or Build Tools 2022 | 17.x | Workload *Desktop development with C++* (MSVC, Windows SDK, CMake, Ninja) |
| Qt | 6.8 or newer, `msvc2022_64` | Modules: Qt Quick, Qt Quick Controls, Qt Quick 3D, Qt Shader Tools. Developed against 6.10.3. |
| After Effects SDK | 27.0 | Only for the After Effects plug-in: set `SPATIALAE_AE_SDK_DIR` to the SDK's `Examples` folder before configuring. Without it, only the app and its tests are built. See [docs/ae-sdk.md](docs/ae-sdk.md) |
| After Effects | 2026 (26.3) | The version tested |
| Node.js | any recent | Optional: runs the CEP panel's tests |

## Build

From PowerShell in the repository root:

```powershell
./scripts/build.ps1 -Config All -Test
```

The script loads the MSVC x64 environment (via `vswhere`), finds Qt (from
`-QtDir`, the `SPATIALAE_QT_ROOT` environment variable, or the newest
`C:\Qt\6.*\msvc2022_64`), configures with the `windows-msvc` preset, builds,
and with `-Test` runs CTest.

Output:

```text
build/windows-msvc/bin/Debug/SpatialAe.exe
build/windows-msvc/bin/Release/SpatialAe.exe
build/windows-msvc/bin/<config>/ae-plugins/SpatialAe_Bridge.aex   (with the After Effects SDK)
```

The Qt runtime is deployed next to the executable after every build
(`windeployqt`), so `SpatialAe.exe` runs directly from the build folder.

### Manual CMake

In an *x64 Native Tools Command Prompt for VS 2022*:

```bat
set SPATIALAE_QT_ROOT=C:\Qt\6.10.3\msvc2022_64
cmake --preset windows-msvc
cmake --build --preset debug
ctest --preset debug
```

Visual Studio and VS Code (CMake Tools) can open the folder directly and use
`CMakePresets.json`. Put machine-specific settings in an untracked
`CMakeUserPresets.json`.

### Making the installer

```powershell
./scripts/package.ps1
```

Builds Release, collects the app, Qt, the C++ runtime, the plug-in and the
panel, checks that nothing is missing, writes
`dist/SpatialAe-Setup-v<version>.exe`, and tries that setup out in a test
folder. See [docs/installer.md](docs/installer.md).

### Installing a development build in After Effects

Close After Effects first. Each script asks for administrator rights for the
copy only, and removes a copy installed under the app's earlier name.

```powershell
./scripts/install-ae-plugin.ps1   # the plug-in (Release build): needed
./scripts/install-cep-panel.ps1   # the panel with the Launch button: optional
```

Then start After Effects and SpatialAe, in either order. By hand, and removing it:
[plugins/after-effects/README.md](plugins/after-effects/README.md).

## Running

```text
SpatialAe.exe [<file.spae>...] [--verbose] [--log-stderr] [--log-dir <dir>] [--smoke-test [--smoke-screenshot <png>]]
          [--no-ae-link] [--check-for-updates] [--ae-link-test [--ae-link-soak <seconds>]]
          [--ae-write-test] [--ae-cep-test] [--ae-comp <file>] [--save-ae-comp <file or folder>]
          [--data-dir <dir>] [--smoke-layer <id>] [--smoke-model <file>] [--smoke-image <file>]
          [--smoke-profile]
```

| Option | Effect |
| --- | --- |
| `--verbose` | Enable `spatialae.*` debug logging |
| `--log-stderr` | Mirror the log to the console |
| `--log-dir <dir>` | Write logs somewhere other than the default |
| `--smoke-test` | Load the UI, wait for a rendered frame, exit 0 on success (used by CTest) |
| `--no-ae-link` | Do not look for After Effects |
| `--check-for-updates` | Look for a newer version at once and show the result |
| `--ae-link-test` | No UI: connect to a running After Effects, exchange test messages, log PASS/FAIL, exit 0 if all passed |
| `--ae-link-soak <seconds>` | With `--ae-link-test`: keep sending requests for that long, counting disconnects and reconnects |
| `--ae-write-test` | No UI: commit test edits to the open comp "SpatialAe Write Test" (built by `tests/fixtures/ae-comps/build-write-test.jsx`; refuses any other comp), verify each by reading back, log PASS/FAIL, exit 0 if all passed |
| `--ae-cep-test` | No UI: read the active comp through the Bridge and through the SpatialAe CEP panel (open in AE), compare, log PASS/FAIL, exit 0 if all passed |
| `--ae-comp <file>` | Show a composition saved with `--save-ae-comp` (offline, no After Effects needed) |
| `--save-ae-comp <file or folder>` | Save each composition read from After Effects as JSON (in a folder: `<comp name>.json`) |
| `--smoke-screenshot <png>` | With `--smoke-test`: save the rendered window |
| `--smoke-model <file>` | With `--smoke-test` and `--ae-comp`: show the Textured view with this model file (repeat for more) |
| `--smoke-image <file>` | With `--smoke-test` and `--ae-comp`: show this image made 3D (repeat for more) |
| `--smoke-profile` | With `--smoke-test` and `--ae-comp`: log how long selecting, scrubbing and keyframe drags take |
| `--data-dir <dir>` | Keep camera rigs (`cameras.json`, `native/`) in that folder; also in `--no-ae-link` and smoke-test runs, which otherwise keep none |
| `--smoke-layer <id>` | With `--smoke-test` and `--ae-comp`: make pending edits (never committed) to that AE layer and leave it selected |

Logs: `%LOCALAPPDATA%\SpatialAe\logs` (the 10 most recent runs are kept).

The app connects to After Effects when AE is running with `SpatialAe_Bridge.aex`
installed ([plugins/after-effects/README.md](plugins/after-effects/README.md)).
The connection indicator at the right of the toolbar shows the link; click it
for the plug-in, CEP panel, live sync and project details and a connection
test. Protocol: [docs/ipc-protocol.md](docs/ipc-protocol.md).

**The editor.** The toolbar shows where the scene comes from (project ›
comp, and the comp's format), Read / Refresh, Undo, Redo, Discard, Commit and the
connection. Around the viewport: the Scene panel (AE layer order, children
under parents, AE's switches as marks), the Inspector, the Timeline and the
status bar (messages, pending edits, live sync). Colors are After Effects'
own, measured from its dark UI ([docs/ui-colors.md](docs/ui-colors.md)).
The Timeline shows each layer's
time span and its transform keyframes as read (diamond linear, circle
Bezier, square hold; pending edits in blue) under a playhead of its own.
Drag in the ruler to scrub; Space plays and pauses (in real time, looping);
Page Up/Down step a frame (Shift: 10); Ctrl+Alt+Left/Right go to the start
and end; the Time menu also goes back to After Effects' time (marked in the
ruler; double-click the timecode). The scene shows every layer at the
playhead, sampled from its keyframes as After Effects interpolates them
(eases, spatial Bezier paths, hold keys, separated dimensions); a property
with an expression keeps its value as read, and the warning beside the
timecode says so. Edits at the playhead key keyed properties there. Moving
the playhead never changes After Effects' time. Ctrl+wheel zooms the
timeline; clicking a track selects the layer.

When it connects, SpatialAe reads the composition that is active in After Effects
and shows it: layers in the Scene panel, their AE values in the Inspector and
layers, cameras and lights in the viewport (2D layers, which AE composites
flat, are drawn in their own color on the comp plane, or hidden with the 2D
button; layer content such as text glyphs or footage is shown as its outline,
and as a still picture in the Textured view). **Read Comp** in the toolbar
(Ctrl+R) reads it again. It opens at the comp's current time;
moving the playhead shows the layers at other times.
Each layer's placement is checked against After Effects' own matrix; the
Inspector shows the result.

**Viewport.**

| Do | How |
| --- | --- |
| Select | click (Shift or Ctrl+click toggles); drag on empty space for a box (Shift or Ctrl adds); Ctrl+A all; Esc none. In the Scene panel and the Timeline Ctrl+click toggles, Shift+click selects everything from the last clicked layer to this one in the order that panel shows (Ctrl+Shift+click adds the range); both panels show the same selection. **Delete** deletes the selected keyframes, else every selected layer and camera rig in one undo step (children stay where they are, unparented). After Effects layers are deleted by the next Commit (pending, Ctrl+Z undoes); a locked layer is refused. While you type in a field, Delete edits the text |
| Navigate | Alt+drag orbit, Ctrl+Alt+drag look around, middle-drag pan, wheel or right-drag zoom; F frame selection, A frame all, Home comp view, C look through the camera, double-click frames |
| Textured view | the Cards / Textured buttons in the viewport toolbar, or Shift+Z. Textured shows a still snapshot of each layer, rendered by After Effects when you first switch and when you click Refresh Textures (needs the current Bridge; not yet tested in After Effects), and 3D models with their materials, lit by the comp's After Effects lights (the light button switches to a studio light). 2D layers are stacked by layer order, as in After Effects. File > Import 3D Model (Ctrl+I) adds a `.glb`, `.gltf`, `.obj` or `.fbx` file; it stays in SpatialAe and is not committed. See [docs/textured-view.md](docs/textured-view.md) |
| Cameras | the camera switcher (or N / Shift+N) looks through the free view, an After Effects camera or a camera rig. Navigating while looking through an AE camera leaves it: the AE camera is never moved |
| Focus | Shift+F (or the focus button) opens the Focus panel for the camera or rig looked through: click to focus (Ctrl+Shift+F), focus on the selected layer, rack focus between two subjects, keep a moving layer in focus. The focus plane, sharp range, peaking (Shift+P) and blur map are viewport aids based on an estimate, off until you turn them on; SpatialAe never shows After Effects' rendered depth of field. See [docs/focus.md](docs/focus.md). Focus keys are not yet tested in After Effects |
| Camera rigs | Camera > New Free / Orbit / Advanced Rig (or + under "Camera Rigs" in the Scene panel) makes a SpatialAe camera from the current view. Navigating steers the rig looked through (Free: look around, move, fly; Orbit: circle its target, move the target, change the distance; Advanced: swing the boom, truck and pedestal, Ctrl+Alt+drag turns the head); arrow keys and Page Up/Down fly it (Shift: 10×). Click a rig in the Scene panel (or look through it) to edit it in the Inspector: mode (Free, Orbit, Advanced or Motion Path), target (a point, or a layer: the rig is placed where the layer is; aim again to follow it), look-at, every value, the lens (zoom, angle of view, focal length) and depth of field (focus distance, aperture). Rigs are drawn in teal (Motion Path rigs in amber). A rig is one layer in the Scene panel and the Timeline, kept per comp in `%LOCALAPPDATA%\SpatialAe`. Azimuth, Elevation, Head Pan, Head Tilt and Roll show turns and degrees (`2x 45.0°`). Every rig change is undone by Ctrl+Z, in turn with AE edits. **Commit** makes After Effects layers from it (Root, control nulls and a camera; one camera for a Motion Path rig) with every key, in one AE undo step. SpatialAe hides those layers and keeps showing the rig; committing a changed rig replaces them, and deleting the rig deletes them with the next Commit. Changes you make in After Effects to these layers are lost when the rig is committed again. Not yet tested in After Effects |
| Apply a rig to an AE camera | in the Inspector ("After Effects camera": pick a camera, Apply Pose), Camera > Apply Rig to AE Camera, or the rig's Scene panel menu: the AE camera's Position, Point of Interest (two-node), X/Y/Z Rotation and Zoom are set so it sees what the rig sees at the playhead. They are pending edits (Orientation is kept; all or nothing when a property cannot be changed); Commit writes them, Ctrl+Z undoes them |
| Motion paths and animation presets | A rig's Motion Path mode makes it follow a 3D spline. An **animation preset** (Orbit, Dolly In/Out, Truck, Pedestal, Crane, Dolly Zoom, Flyover, Spiral; in the Inspector, the Scene panel's +, or Camera > New Rig from Animation Preset) gives the selected rig a motion path from where it is at the playhead (amount and duration set in the Inspector; a path never runs past the comp's end). Preview looks through the rig and plays it; nothing reaches After Effects. The path is drawn in amber: points, Bezier handles (drag them; Ctrl+drag breaks a pair) and the point of interest; the Inspector sets timing (constant speed or per-point times, ease out and in), aim (one target, a target per point, or along the path), lens, roll and each point. A keyed **Progress** places the camera along the path instead of its own timing. Its points are keyframes on the rig's Timeline layer (Motion Path): drag, ease, copy eases and delete them like any others. Commit writes the path as one two-node camera with one Position and Point of Interest key per point, with the path's tangents and eases; animation those keys cannot hold (a keyed Progress, for example) becomes one linear key per frame |
| Rig keyframes | every animatable rig value in the Inspector has a stopwatch (animate it: keys it at the playhead), the key-at-playhead diamond (add or remove a key) and previous / next key arrows. With the stopwatch on, changing the value (typing, dragging, or steering the rig in the viewport) keys it at the playhead, as in After Effects. Keys are linear until eased |
| Motion layers | the **+** beside an animatable rig value stacks another track on it, as parenting to one more null would: as many as you like, each with its own keys, Timeline row and Graph Editor curve. The value is the sum of its own track and the layers that are on. The eye turns a layer off, a double-click renames it, × deletes it. The rig stays one layer; Commit makes one null per layer (Zoom, Focus Distance and Aperture are summed on the camera). Not yet tested in After Effects |
| Timeline keys | twirl a layer or a rig open to see its animated properties, one row of keys each. Click a key to select it (Shift adds, Ctrl toggles); drag across empty lanes selects keys inside a box; drag a key to retime the selected keys by whole frames; drag a rig's bar to move it, its edges to trim it; Alt+wheel, Ctrl+wheel, a pinch or the slider zoom time; F9 Easy Ease, Shift+F9 Ease In, Ctrl+Shift+F9 Ease Out, Ctrl+Alt+H Hold; Ctrl+C / Ctrl+V copy and paste keys at the playhead; Delete deletes them. **U** (as in After Effects) twirls open the selected layers and rigs to show their keyframed properties, or every layer and rig when nothing is selected; U again closes them. After Effects keys are edited as pending edits (their other eases, tangents, flags and expressions are kept); rig keys are SpatialAe's own |
| Graph Editor | Shift+F3 or the Timeline's Graph Editor button: the Value or Speed graph of the selected keys' properties (or click property names in the Timeline; Ctrl+click adds), colour-coded per dimension and fitted to the height. Drag a selected key's handle to set its influence (sideways) and speed (up and down); Shift locks to the direction moved first; Ctrl keeps both sides' speeds equal; a handle within a few pixels of zero speed (the Speed graph's zero line, or level with its key in the Value graph) snaps to exactly zero (Alt: no snapping); a readout shows influence and speed. One-click Linear, Easy Ease, Ease In, Ease Out and Hold, the Snappy Pop, Smooth Settle and Strong Overshoot presets, and Copy / Paste Ease (Shift+C / Shift+V, also between different properties). Edits are After Effects' own temporal eases (speed and influence per side), so they commit as shown. Motion-path (spatial) eases are shaped in the Speed graph; Orientation eases are shown, not edited |
| Offset nulls | moving a camera or null at a time between two of its Position keys (viewport or Inspector) does not key it: a new 3D null, parented above it, gets eased keys at the two neighbouring keys (no offset) and at the playhead (the move), as editors do by hand for continuous motion. Doing it again on that null nests another one. Off in Preferences > Animation |
| Bookmarks | Ctrl+B saves the view; 1 to 9 go back to it; the bookmark button lists, renames, updates and deletes them. Rigs and bookmarks are kept per comp |
| Views | perspective or orthographic (O); AE's fixed views Front, Back, Left, Right, Top, Bottom (orthographic, as in AE; orbiting returns to perspective) |
| Transform | Move (V), Rotate (W), Scale (S) gizmo on the active object; World or Local axes (L); Ctrl snaps (10 px, 15°, 10 % by default; Preferences); Esc or right-click cancels a drag |
| Show | grid with AE-coloured axis lines, parent links (child to parent), camera and light names, a selected camera's whole view to its zoom distance; the axis indicator shows AE's X, Y and Z (Y points down, as in AE) |

A gizmo drag is an ordinary pending edit, like typing in the Inspector: it
changes Position (and, for two-node cameras and aimed lights, the Point of
Interest too, so they keep their aim), X/Y/Z Rotation (Orientation is kept)
or Scale of every selected layer (children of a selected parent follow it),
is one Undo step and reaches After Effects only on Commit. Rotation is
always about each layer's own anchor point; Scale is always along the
layer's own axes, as AE's Scale is. 2D layers move in X and Y, turn about Z
and scale in X and Y. Locked layers and expression-driven properties are
left unchanged and the viewport says why.

**Feedback.** Help > Send Feedback (or the speech bubble in the status bar)
sends a bug report, an idea or a question from inside SpatialAe. Name and email
are optional; the dialog shows the diagnostic info it adds, which can be left
out. See [docs/feedback.md](docs/feedback.md).

**Scene panel.** Double-click a name (or press Enter) to rename the layer; the eye
is AE's Video switch and the lock its Lock switch (on a selected row they
change the whole selection). Drag rows: drop on the upper or lower edge of
a row to move the layers above or below it in AE's layer stack, on the
middle to parent them to it, on the comp row to unparent them. Parenting
keeps the layers where they are (Preferences; Alt while dropping does the
other). Right-click for Rename, Show/Hide, Lock, Unparent and Arrange; the
same commands are in the **Layer** menu (Bring Forward Ctrl+], Send
Backward Ctrl+[, to Front / Back with Shift, as in AE). A locked layer takes
no edit except unlocking.

**Editing.** In the Inspector, type new values for Position, Anchor Point /
Point of Interest, Scale, Orientation, X/Y/Z Rotation and Opacity, the
layer's name, Video and Locked switches, a camera's Zoom, Depth of Field,
Focus Distance, Aperture and Blur Level, and a light's Intensity, Color
(#RRGGBB), Cone Angle and Feather, Casts Shadows, Shadow Darkness and
Diffusion (AE units). With several layers selected the Inspector shows what
they share: a change applies to all of them as one Undo step (or to none,
if one refuses), and values that differ show as —. As in After Effects,
numbers can also be dragged: left/right (up/down for a Y value; up
increases), Shift for 10x, Ctrl for 0.1x, kept within the property's range.
The preview follows about 30 times a second, release applies the exact
final value, a whole drag is one Undo step, and Escape during the drag puts
it back; a click without dragging types instead. Light type, camera type
and falloff cannot be changed from SpatialAe. ◇/◆ adds
or removes a keyframe at the current time; the Keyframes section sets each
key's interpolation, applies Easy Ease or deletes it; Parent picks a new
parent, keeping either the layer's values or its place. A property with
keyframes gets a keyframe at the current time, as in AE. Edits stay pending
(marked "edited", shown in the viewport as a preview) and After Effects is
not touched until **Commit** (Ctrl+Enter): then they are written as one
step in AE's Edit > Undo history, the comp is read back and compared with
what was asked and with everything SpatialAe did not change, and the Inspector
reports the result. **Undo** (Ctrl+Z) and **Redo** (Ctrl+Shift+Z)
step through SpatialAe's edits and camera rigs, and **Discard** drops every
pending edit; none of them touches After Effects' own history. Locked layers, expression-driven properties and properties a 2D
layer does not use cannot be edited. Moving around the viewport never changes
the project.

**Updates** ([docs/updates.md](docs/updates.md)). SpatialAe asks GitHub for a newer
version when it starts and with *Help → Check for Updates*.

**Preferences** (*Edit → Preferences*, Ctrl+,). General: live sync at
start, checking for updates, how parenting keeps layers, offset nulls, and resetting everything to
the defaults. Viewport: grid, parent links, names,
local axes, snapping steps. Saved in `%LOCALAPPDATA%\SpatialAe\settings.ini` as
they change (test runs save nothing).

**Keyboard shortcuts** ([docs/shortcuts.md](docs/shortcuts.md)). *Edit →
Keyboard Shortcuts* (Ctrl+Alt+') shows a keyboard coloured by what each key
does, every command with its keys, and presets: After Effects (the default,
whose keys this README names), Blender, Autodesk Maya, 3ds Max, Houdini and
your own.

**Live sync** ([docs/sync.md](docs/sync.md)). While connected, SpatialAe polls
After Effects for changes and re-reads only the layers that changed, so
renames, deletions, new layers, reparenting and value changes made in AE
appear without a refresh (the status bar's *Live sync* says how often; click
it, or *Sync → Live Sync*, to pause). With no pending edits SpatialAe follows the comp you activate in
AE. Pending edits stay on their comp: if AE changes something an edit
touches, the Inspector marks it as a conflict to resolve (*Keep Mine* /
*Take AE's*) and Commit waits; if the comp or its project goes away, the
edits are kept as stale until it comes back or you discard them. When AE
quits, the last read stays on screen with the edits; reconnecting reads
again. Pending edits are also saved for recovery: closing SpatialAe asks
whether to keep them, and the next start offers to restore them.

**CEP panel.** The setup (or `scripts/install-cep-panel.ps1`) installs a small
After Effects panel (Window > Extensions > SpatialAe). With it open, SpatialAe
shows AE's own active camera, and can read (not edit) the project even
without the Bridge (the After Effects plug-in). The connection indicator's details show its state.
Its **Launch SpatialAe** button starts the SpatialAe.exe the setup installed, else the one that ran last (noted in
`%LOCALAPPDATA%\SpatialAe\app.json`), else the one in `build/windows-msvc`.

Crash reports: `%LOCALAPPDATA%\SpatialAe\crashes`. They stay on the computer; after a
crash SpatialAe offers to report it ([docs/reliability.md](docs/reliability.md)). Speed:
[docs/performance.md](docs/performance.md).
*Help → Open Log Folder* opens the log folder from inside the app.

Standard Qt logging rules also work, for example
`set QT_LOGGING_RULES=spatialae.*.debug=true`.

## Viewport prototype

`SpatialAe_ViewportPrototype.exe` (an early development tool, built next to `SpatialAe.exe`) is the Qt Quick 3D
feasibility prototype: picking, selection outlines, transform gizmos, overlays,
navigation, hierarchy and a scripted benchmark. Findings and the recommended
viewport strategy: [docs/prototypes/viewport-prototype-report.md](docs/prototypes/viewport-prototype-report.md).

```powershell
build\windows-msvc\bin\Release\SpatialAe_ViewportPrototype.exe [--smoke-test] [--benchmark <report.md>]
```

## License

SpatialAe is free software under the [GNU GPL, version 3](LICENSE), with a
permission to combine its plug-in with After Effects ([NOTICE](NOTICE)). The
reason is Qt Quick 3D, the viewport renderer, which is GPL-3.0 or commercial:
[docs/decisions/0003-gpl-license.md](docs/decisions/0003-gpl-license.md),
[docs/licensing/licensing-report.md](docs/licensing/licensing-report.md).

Each build generates `THIRD_PARTY_NOTICES.txt` from Qt's SBOM (shown in
Help → About), and the `deployment_license_check` test enforces the rules (no
unapproved GPL-only Qt modules, no system DLLs, every license text present).

## Repository layout

```text
app/        Executable: startup, command line, crash handling, fatal errors
core/       UI-independent C++ logic (Qt Core only): SceneData, math, animation, serialization
ui/         QML module SpatialAe.UI: view models (C++), the QML shell and the
            shared dark controls (qml/Controls)
viewport/   Viewport logic without UI: navigation, selection, gizmos, camera controls
installer/  SpatialAe-Setup: installs, updates and uninstalls (Windows API only)
integration/ After Effects link: protocol (std C++), named-pipe transport, Qt-side AeLink,
            router and change watcher, and the CEP panel (cep/)
tests/      Qt Test unit and integration tests, panel tests (Node), the application
            smoke test, the benchmark and After Effects measurements (fixtures/)
plugins/    After Effects AEGP plug-ins (built when SPATIALAE_AE_SDK_DIR is set)
prototypes/ Technical prototypes (viewport feasibility; built when SPATIALAE_BUILD_PROTOTYPES=ON)
cmake/      Shared CMake modules and templates
scripts/    Build, packaging, install, license-check and icon scripts
third_party/ License texts for THIRD_PARTY_NOTICES.txt
docs/       Architecture, code style and decision records
```

See [docs/architecture.md](docs/architecture.md),
[docs/scene-data.md](docs/scene-data.md),
[docs/coordinate-systems.md](docs/coordinate-systems.md),
[docs/animation.md](docs/animation.md),
[docs/ae-sdk.md](docs/ae-sdk.md),
[docs/ae-integration-capabilities.md](docs/ae-integration-capabilities.md),
[docs/ipc-protocol.md](docs/ipc-protocol.md),
[docs/sync.md](docs/sync.md),
[docs/textured-view.md](docs/textured-view.md),
[docs/focus.md](docs/focus.md),
[docs/shortcuts.md](docs/shortcuts.md),
[docs/installer.md](docs/installer.md),
[docs/updates.md](docs/updates.md),
[docs/reliability.md](docs/reliability.md) and
[docs/code-style.md](docs/code-style.md).
