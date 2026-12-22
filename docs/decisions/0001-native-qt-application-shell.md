# ADR 0001: Native Qt application shell

- Status: Accepted
- Date: 2026-12-19

## Context

SpatialAe replaces an earlier Electron / React / Three.js prototype with a native
Windows application (see `CLAUDE.md`, "Locked Architecture Decisions"). This
first step establishes the build, the application shell and diagnostics only.

## Decisions

1. **CMake + Ninja Multi-Config + MSVC**, driven by `CMakePresets.json`. One
   configure produces both Debug and Release. `scripts/build.ps1` sets up the
   MSVC environment so a clean checkout builds with one command.
2. **Three static layers**: `spatialae_core` (Qt Core only), `spatialae_ui` (QML
   module `SpatialAe.UI` + view models), `spatialae` executable. Keeps core logic
   testable without a UI.
3. **Static QML module with declarative registration** (`qt_add_qml_module`,
   `QML_ELEMENT`). Types are checked at build time by qmltyperegistrar and
   compiled by qmlcachegen.
4. **View models injected as required properties** rather than context
   properties or state-holding singletons. Dependencies are explicit in each
   QML file.
5. **Qt Quick Controls "Fusion" style** with a dark palette set from the
   `Theme` tokens. Fusion honours the palette fully and is allowed to be
   customised (the native Windows style is not).
6. **Own logging handler** (file + debugger + optional stderr) installed before
   `QGuiApplication` is created, so platform-plugin start-up failures are also
   recorded.
7. **Win32 fallbacks for fatal paths**: message box and minidump writing do not
   depend on QML, because they must work when QML fails.
8. **Qt version**: minimum 6.8, developed and verified with 6.10.3
   (`msvc2022_64`).

## Consequences

- The 3D viewport (Qt Quick 3D) is not yet linked. It is added in the next
  Milestone 1 step; Qt Quick 3D is already part of the required Qt install.
- The smoke test needs a GPU-capable desktop session (it waits for a real
  rendered frame).
