# After Effects compositions

Compositions as SpatialAe receives them from the Bridge (`ae.readComp`, all pages
joined), saved with `SpatialAe.exe --save-ae-comp <file or folder>`. Open one
without After Effects: `SpatialAe.exe --ae-comp <file>`.

| File | Read from | Contents | Used by |
| --- | --- | --- | --- |
| `live-ae26.3-camera-null.json` | After Effects 26.3.0.87, Bridge 0.1.0, 2026-12-19 | 1920×1080, 59.94 fps: a two-node camera, a 3D null parented to the camera, a 2D solid. All 3 layer matrices match AE. The camera's `readErrors` entry came from that Bridge build asking a camera for its sampling quality (fixed since). | `tst_aesceneimport`, `app_smoke_test_ae_comp` |
| `live-ae26.3-read-test-hd.json` | After Effects 26.3.0.87, Bridge 0.1.0, 2026-12-19 | "Read Test HD" from `build-read-test.jsx`, read at 0 s: 17 layers. 16 matrices match AE; Flyer (auto-orient along path) differs, as expected. Same `readErrors` note on cameras and lights. | `tst_aesceneimport`, `tst_aeedits` (with keyframe lists and exact times added in the test) |

`build-read-test.jsx` builds two larger test comps in After Effects (cameras,
lights, parent chains, shear, separated dimensions, expressions, auto-orient,
2D layers, a 0.9091 pixel aspect comp). Run it with File > Scripts > Run Script
File. It adds the comps to the open project in a folder "SpatialAe Read Test",
as one undo step.

`build-write-test.jsx` builds the comp "SpatialAe Write Test" (static, keyed and
separated layers, a scaled and rotated null, a locked layer, an expression, a
2D layer) for `SpatialAe.exe --ae-write-test`, which commits edits to that comp
only and verifies each by reading it back. Every commit is one step in AE's
Edit > Undo history.
