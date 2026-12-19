# RAF 3D

A native 3D editor for Adobe After Effects workflows, built with C++20, Qt 6
(Qt Quick / QML / Qt Quick 3D) and CMake. Windows only for now.

> **Status:** Milestone 1 groundwork. The application shell, logging, error
> reporting and build system exist. There is **no** 3D viewport, scene model or
> After Effects integration yet; the panels in the window are labelled empty
> states.

## Requirements

| Tool | Version | Notes |
| --- | --- | --- |
| Windows | 10 / 11 x64 | |
| Visual Studio 2022 or Build Tools 2022 | 17.x | Workload *Desktop development with C++* (MSVC, Windows SDK, CMake, Ninja) |
| Qt | 6.8 or newer, `msvc2022_64` | Modules: Qt Quick, Qt Quick Controls, Qt Quick 3D, Qt Shader Tools. Developed against 6.10.3. |

## Build

From PowerShell in the repository root:

```powershell
./scripts/build.ps1 -Config All -Test
```

The script loads the MSVC x64 environment (via `vswhere`), finds Qt (from
`-QtDir`, the `RAF3D_QT_ROOT` environment variable, or the newest
`C:\Qt\6.*\msvc2022_64`), configures with the `windows-msvc` preset, builds,
and with `-Test` runs CTest.

Output:

```text
build/windows-msvc/bin/Debug/RAF3D.exe
build/windows-msvc/bin/Release/RAF3D.exe
```

The Qt runtime is deployed next to the executable after every build
(`windeployqt`), so `RAF3D.exe` runs directly from the build folder.

### Manual CMake

In an *x64 Native Tools Command Prompt for VS 2022*:

```bat
set RAF3D_QT_ROOT=C:\Qt\6.10.3\msvc2022_64
cmake --preset windows-msvc
cmake --build --preset debug
ctest --preset debug
```

Visual Studio and VS Code (CMake Tools) can open the folder directly and use
`CMakePresets.json`. Put machine-specific settings in an untracked
`CMakeUserPresets.json`.

### Packaging a release folder

```powershell
cmake --install build/windows-msvc --config Release --prefix dist/RAF3D
```

## Running

```text
RAF3D.exe [--verbose] [--log-stderr] [--log-dir <dir>] [--smoke-test [--smoke-screenshot <png>]]
          [--no-ae-link] [--ae-link-test [--ae-link-soak <seconds>]]
          [--ae-comp <file>] [--save-ae-comp <file or folder>]
```

| Option | Effect |
| --- | --- |
| `--verbose` | Enable `raf3d.*` debug logging |
| `--log-stderr` | Mirror the log to the console |
| `--log-dir <dir>` | Write logs somewhere other than the default |
| `--smoke-test` | Load the UI, wait for a rendered frame, exit 0 on success (used by CTest) |
| `--no-ae-link` | Do not look for After Effects |
| `--ae-link-test` | No UI: connect to a running After Effects, exchange test messages, log PASS/FAIL, exit 0 if all passed |
| `--ae-link-soak <seconds>` | With `--ae-link-test`: keep sending requests for that long, counting disconnects and reconnects |
| `--ae-comp <file>` | Show a composition saved with `--save-ae-comp` (offline, no After Effects needed) |
| `--save-ae-comp <file or folder>` | Save each composition read from After Effects as JSON (in a folder: `<comp name>.json`) |
| `--smoke-screenshot <png>` | With `--smoke-test`: save the rendered window |

Logs: `%LOCALAPPDATA%\RAF3D\logs` (the 10 most recent runs are kept).

The app connects to After Effects when AE is running with `RAF3D_Bridge.aex`
installed ([plugins/after-effects/README.md](plugins/after-effects/README.md)).
The status bar shows the connection; hover it for details, click it to run a
quick test. Protocol: [docs/ipc-protocol.md](docs/ipc-protocol.md).

When it connects, RAF 3D reads the composition that is active in After Effects
and shows it: layers in the Scene panel, their AE values in the Inspector and
layers, cameras and lights in the viewport (2D layers, which AE composites
flat, are drawn in their own color on the comp plane; layer content such as
text glyphs or footage is shown as its outline, not rendered). **Read Comp** in the toolbar
(Ctrl+R) reads it again. This is a read-only snapshot at the comp's current
time: nothing is written to After Effects, keyframes are not imported yet, and
moving around the viewport never changes the project. Each layer's placement is
checked against After Effects' own matrix; the Inspector shows the result.
Crash dumps: `%LOCALAPPDATA%\RAF3D\crashes`.
*Help → Open Log Folder* opens the log folder from inside the app.

Standard Qt logging rules also work, for example
`set QT_LOGGING_RULES=raf3d.*.debug=true`.

## Viewport prototype

`RAF3D_ViewportPrototype.exe` (built next to `RAF3D.exe`) is the Qt Quick 3D
feasibility prototype: picking, selection outlines, transform gizmos, overlays,
navigation, hierarchy and a scripted benchmark. Findings and the recommended
viewport strategy: [docs/prototypes/viewport-prototype-report.md](docs/prototypes/viewport-prototype-report.md).

```powershell
build\windows-msvc\bin\Release\RAF3D_ViewportPrototype.exe [--smoke-test] [--benchmark <report.md>]
```

## Licensing

Qt modules are not all LGPL: Qt Quick 3D (the viewport renderer) is available
only under GPL-3.0 or a commercial Qt license. Closed-source distribution
therefore needs a decision before release. See
[docs/licensing/licensing-report.md](docs/licensing/licensing-report.md).

Each build prunes the deployed Qt runtime, generates `THIRD_PARTY_NOTICES.txt`
from Qt's SBOM (shown in Help → About), and the `deployment_license_check`
test enforces the rules (no unapproved GPL-only Qt modules, no system DLLs,
every license text present).

## Repository layout

```text
app/        Executable: startup, command line, crash handling, fatal errors
core/       UI-independent C++ logic (Qt Core only): SceneData, math, animation, serialization
ui/         QML module RAF3D.UI: view models (C++) and the QML shell
integration/ After Effects link: protocol (std C++), named-pipe transport, Qt-side AeLink
tests/      Qt Test unit tests and the application smoke test
plugins/    After Effects AEGP plug-ins (built when RAF3D_AE_SDK_DIR is set)
prototypes/ Technical prototypes (viewport feasibility; built when RAF3D_BUILD_PROTOTYPES=ON)
cmake/      Shared CMake modules and templates
scripts/    Developer scripts
docs/       Architecture, code style and decision records
```

See [docs/architecture.md](docs/architecture.md),
[docs/scene-data.md](docs/scene-data.md),
[docs/coordinate-systems.md](docs/coordinate-systems.md),
[docs/animation.md](docs/animation.md),
[docs/ae-sdk.md](docs/ae-sdk.md),
[docs/ae-integration-capabilities.md](docs/ae-integration-capabilities.md),
[docs/ipc-protocol.md](docs/ipc-protocol.md) and
[docs/code-style.md](docs/code-style.md).
