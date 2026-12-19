# After Effects plug-ins (AEGP)

Built only when `RAF3D_AE_SDK_DIR` (CMake cache variable or environment
variable) points at the After Effects SDK's `Examples` folder. The SDK is not
part of this repository. Output goes to `build/windows-msvc/bin/<Config>/ae-plugins/`.

| Plug-in | Purpose |
| --- | --- |
| `RAF3D_SuiteProbe.aex` | Logs which SDK suite versions the running AE provides ([docs/ae-sdk.md](../../docs/ae-sdk.md)). |
| `RAF3D_IntegrationPoc.aex` | Proof of concept: menu item, hooks, read/write/undo checks ([docs/ae-integration-capabilities.md](../../docs/ae-integration-capabilities.md)). Not the integration. |

## Running the PoC

1. Close After Effects. Copy the `.aex` into
   `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\RAF3D\`.
   This needs administrator rights.
2. Start AE with a new, **untitled** project. Full runs refuse saved projects.
3. Start a run in either of two ways:
   - choose **Window > RAF 3D Integration Probe**;
   - or write `full` (or `read`) into `%TEMP%\RAF3D\poc-run.trigger`.
4. Read `%TEMP%\RAF3D\aegp-poc.txt`.
5. Quit AE without saving, then delete the `RAF3D` plug-in folder. AE keeps
   the file locked while it runs.
