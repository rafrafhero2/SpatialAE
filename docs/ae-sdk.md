# After Effects SDK: compatibility with AE 26.3

Target host: **After Effects 26.3** (AfterFX.exe file version 26.3, Windows x64).
SDK: **After Effects Plug-in SDK 27.0.0 for Windows**. It is not part of this
repository: Adobe distributes it separately under its own license. Point
CMake at it with `SPATIALAE_AE_SDK_DIR` (the SDK's `Examples` folder).

Sources:
- the SDK headers in `Examples/Headers`;
- the Windows sample projects in `Examples/AEGP`;
- the SDK guide at https://ae-plugins.docsforadobe.dev/ (the PDF in the SDK
  only points there).

Status words used below: **verified** (checked in AE 26.3), **static** (read
from the SDK, not yet checked in AE), **not yet tested**.

The runtime results come from the suite probe, run in AE 26.3 on 2026-12-19.
The raw log is
[aegp-suite-probe-ae26.3.txt](../tests/fixtures/ae-measurements/aegp-suite-probe-ae26.3.txt).

## Can SDK 27.0 build an AEGP for AE 26.3?

**Verified: yes.**

- A plug-in built with SDK 27.0.0 headers and MSVC 2022 loaded in AE 26.3.
- Its entry point was called once at launch, with `major_version` 126 and
  `minor_version` 3.
- It acquired every suite version SpatialAe needs.

- **Compatibility depends on suites, not on one global version.**
  - An AEGP's PiPL declares only kind `AEGP`, a name, a category, a version and
    the entry point.
  - Unlike an effect, it carries no SDK or API version for AE to check at load
    time.
  - Compatibility is decided per suite, when the plug-in calls `AcquireSuite`
    for a name and version.
  - The guide says suites are never changed once shipped, and that plug-ins
    should ask for a version and fall back to an earlier one.
- **The headers keep every older suite version.** Old versions live in
  `AE_GeneralPlugOld.h`. So a plug-in built with 27.0 headers can ask for any
  version AE 26.3 has.
- **Every suite SpatialAe needs was frozen in AE 24.4 or earlier** and is
  available in AE 26.3 (verified, table below).
- **Toolchain matches.** The samples use Visual Studio 2022 (toolset v143),
  x64, the dynamic CRT, and the defines `MSWindows;WIN32;_WINDOWS`. SpatialAe
  already builds with MSVC 2022.

## Suites SpatialAe needs

All available in AE 26.3 (verified by acquiring each).

| Purpose | Suite | Version to request | Header note |
| --- | --- | --- | --- |
| Plug-in registration, hooks, menus | AEGP Register Suite | 5 (value 6) | frozen AE 10.0 |
| Menu commands | AEGP Command Suite | 1 | frozen AE 5.0 |
| Messages, undo groups, plug-in paths | AEGP Utility Suite | 6 (value 13) | frozen AE 12.0 |
| Project | AEGP Proj Suite | 6 (value 9) | frozen AE 10.5 |
| Items (active item, comps) | AEGP Item Suite | 9 (value 14) | frozen AE 14.1 |
| Composition settings | AEGP Comp Suite | 12 (value 26) | frozen AE 24.0 |
| Layers, layer type, parenting, transforms to world | AEGP Layer Suite | 9 (value 15) | frozen AE 23.0 |
| Property streams, values | AEGP Stream Suite | 6 (value 11) | frozen AE 22.5 |
| Stream groups, match names, separated dimensions | AEGP Dynamic Stream Suite | 4 (value 5) | frozen AE 9.0 |
| Keyframes, interpolation, ease | AEGP Keyframe Suite | 5 (value 5) | frozen 22.5 |
| Camera type, film size | AEGP Camera Suite | 2 | frozen AE 5.5 |
| Light type | AEGP Light Suite | 3 | frozen AE 24.4 |
| Matrices | AEGP Math Suite | 1 | frozen AE 15.0 |
| Persistent preferences | AEGP Persistent Data Suite | 4 | frozen AE 12.0 |

## Version-specific restrictions

The headers and the online changelog disagree on recent suites. AE 26.3
settles it:

| Suite | Header | Online "what's new" | In AE 26.3 | Needed by SpatialAe |
| --- | --- | --- | --- | --- |
| Comp Suite 13 (value 27), adds parametric mesh layers | "frozen in AE 26.3" | listed under 26.5 | **available** | no: use 12 |
| Stream Suite 7 (value 12), adds layer-parameter render stage | no note | listed under 26.5 | **missing** | no: use 6 |
| Guide Suite 1 / 2 | "frozen in AE 26.0" / "26.2" | listed under 26.5 | available | no |
| Item View Suite 2 | "frozen in AE 26.0" | listed under 26.5 | available | no |

The headers' "frozen in" notes matched AE 26.3. The online changelog's version
labels did not.

AE 26.3 provides 143 of the 146 suite versions in the SDK headers. Three are
missing (error `'S!Fd'`, `kSPSuiteNotFoundError`):

- Stream Suite 7, which is newer than 26.3;
- Canvas Suite 1 and 2, from AE 5.0 / 5.5.

So, despite the guide, very old suite versions can be removed.

Rules that follow from this:

- **Do not use Stream Suite 7** while AE 26.3 is supported.

- SpatialAe requests only the versions in the table above and treats a missing
  suite as an error it reports, never a crash.
- **27.0-only features do not apply.**
  - `PF_OutFlag2_STRINGS_ARE_UTF8` is for effects and only in AE Beta.
  - The `AE_Effect_Search_Keywords` and `AE_Effect_Description` PiPL entries
    are Premiere Pro Beta only.
- `AEGP_GetLayerObjectType` in 26.x can return `AEGP_ObjectType_3D_MODEL`
  (since 25.2) or `AEGP_ObjectType_3D_PARAMETRIC_MESH`. Layer enumeration must
  accept unknown types and preserve them.

## Host rules from the SDK guide (static)

- **Threading.**
  - AEGPs support no threading: every call runs on AE's main thread, in a
    callback or the idle hook.
  - The one exception is `AEGP_CauseIdleRoutinesToBeCalled`, which is safe
    from other threads. It is asynchronous, but its function pointer must be
    fetched on the main thread.
  - So the IPC thread must only queue work and wake the idle hook, and AE
    calls happen there.
- **Lifecycle.**
  - The entry point runs once at launch.
  - AEGPs are never unloaded during a session, and load order is not defined.
  - The death hook is called when AE quits. The version and about hooks are
    "currently not called".
- **Undo.**
  - `AEGP_StartUndoGroup(name)` / `AEGP_EndUndoGroup()` group actions under
    one Edit-menu entry.
  - They are UI-thread only.
- **Menus.**
  - `AEGP_GetUniqueCommand`, `AEGP_InsertMenuCommand` (sorted insertion
    recommended), and one command hook for all commands.
  - An update-menu hook is required, or the items stay disabled.
  - AE may send command 0.
- **Keyframes.**
  - Batch with `AEGP_StartAddKeyframes` → `AEGP_AddKeyframes` →
    `AEGP_SetAddKeyframe` → `AEGP_EndAddKeyframes`, because each
    `AEGP_InsertKeyframe` puts the whole stream on the undo stack.
  - Interpolation is NONE / LINEAR / BEZIER / HOLD, with temporal ease per
    dimension.
  - Keyframe calls do not work on the leader of separated Position. Use the
    dimension streams, `ADBE Position_0/_1/_2`, as measured with ExtendScript
    in [animation.md](animation.md).
  - `AEGP_SetStreamValue` is only legal on streams without keyframes.
- **Installation.** AE 26.3's registry `PluginInstallPath` is
  `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\`.
  AE scans it up to 10 levels deep. Plug-ins use the `.aex` extension.

## Runtime check

The proof-of-concept AEGP and the integration capability matrix are in
[ae-integration-capabilities.md](ae-integration-capabilities.md).


`plugins/after-effects` builds `SpatialAe_SuiteProbe.aex`.

- **What it does.** At launch it tries to acquire each of the 146 suite
  versions declared in the SDK headers, releases them at once, and writes the
  results to `%TEMP%\SpatialAe\aegp-suite-probe.txt`. It registers no hooks or
  menus and changes no project.
- **Build check (verified):**
  - compiles with no warnings;
  - x64 DLL that exports `EntryPointFunc`;
  - carries the AEGP PiPL;
  - needs only the MSVC runtime.
- **Run in AE 26.3 (verified):**
  - AE loaded the probe from `Plug-ins\SpatialAe\` and called its entry point
    within about 16 s of launch.
  - The results are above.
  - Removing the probe needs AE closed: AEGPs stay loaded for the whole
    session.
  - The probe has been removed from AE's folder again.
- **Installing needs administrator rights**, because the folder is under
  Program Files.

## Build notes

- PiPLTool.exe fails when its arguments contain spaces, as in "SpatialAe".
  `plugins/after-effects/cmake/CompilePiPL.cmake` runs it from the build folder
  with relative file names.
- The probe opts out of Qt's AUTOMOC, which the top-level project enables for
  every target.
