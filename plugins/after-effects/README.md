# After Effects plug-ins (AEGP)

Built only when `SPATIALAE_AE_SDK_DIR` (CMake cache variable or environment
variable) points at the After Effects SDK's `Examples` folder. The SDK is not
part of this repository. Output goes to `build/windows-msvc/bin/<Config>/ae-plugins/`.

| Plug-in | Purpose |
| --- | --- |
| `SpatialAe_Bridge.aex` | **The integration.** Serves the named pipe SpatialAe connects to and answers its requests on AE's main thread ([docs/ipc-protocol.md](../../docs/ipc-protocol.md)). |
| `SpatialAe_SuiteProbe.aex` | Logs which SDK suite versions the running AE provides ([docs/ae-sdk.md](../../docs/ae-sdk.md)). |
| `SpatialAe_IntegrationPoc.aex` | Proof of concept: menu item, hooks, read/write/undo checks ([docs/ae-integration-capabilities.md](../../docs/ae-integration-capabilities.md)). Not the integration. |

## Installing the Bridge

Close After Effects and run `scripts/install-ae-plugin.ps1`. By hand:

1. Close After Effects.
2. Copy `SpatialAe_Bridge.aex` into
   `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\SpatialAe\`.
   This needs administrator rights.
3. Start AE, then SpatialAe. The status bar turns green.

To check the link from a terminal: `SpatialAe.exe --ae-link-test --log-stderr`.

Requests it answers: `ae.getProjectInfo` and `ae.readComp` (read-only), and
`ae.applyEdits`, the only request that changes the project: transform,
opacity, camera and light values, keyframes, parents, layer names, the Video
and Lock switches and the layer order, validated first and written as one
undo step ([docs/ipc-protocol.md](../../docs/ipc-protocol.md)).
To test reading, run
[tests/fixtures/ae-comps/build-read-test.jsx](../../tests/fixtures/ae-comps/build-read-test.jsx)
in AE (File > Scripts > Run Script File) and click Read Comp in SpatialAe. To
test writing, run
[build-write-test.jsx](../../tests/fixtures/ae-comps/build-write-test.jsx)
and then `SpatialAe.exe --ae-write-test --log-stderr` (it changes only the comp
that script builds).

The Bridge logs to `%TEMP%\SpatialAe\ae-bridge.log`, keeping the previous AE
session as `ae-bridge.previous.log`. It never stops AE from starting: if it
cannot start (for example, another AE already owns the pipe), it writes why
and stays idle.

To remove it, quit AE and delete the `SpatialAe` folder. AE keeps the file locked
while it runs. Do not install the PoC next to the Bridge.

## Running the PoC

1. Close After Effects. Copy the `.aex` into
   `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\SpatialAe\`.
   This needs administrator rights.
2. Start AE with a new, **untitled** project. Full runs refuse saved projects.
3. Start a run in either of two ways:
   - choose **Window > SpatialAe Integration Probe**;
   - or write `full` (or `read`) into `%TEMP%\SpatialAe\poc-run.trigger`.
4. Read `%TEMP%\SpatialAe\aegp-poc.txt`.
5. Quit AE without saving, then delete the `SpatialAe` plug-in folder. AE keeps
   the file locked while it runs.
