# After Effects measurements

Reference values for `tst_aecoordinates`, `tst_animsampling` and
`tst_animtime`, measured in **After Effects 26.3
(26.3x87)** on Windows. Each `probeN.jsx` does the following:

1. Opens a new, unsaved project.
2. Builds comps with nulls, cameras and lights at known transform values.
3. Reads `toWorld()` and `toComp()` back through expressions on Point 3D effect controls.
4. Writes `resultsN.json` next to the script.
5. Closes the project without saving.

For each object `key`, `key.o`, `key.x`, `key.y` and `key.z` are `toWorld()` of
the local origin and of the three unit points. The test turns them into a
matrix.

The product name in these files was updated when the app was renamed
(2026-12-23); the measured values were not touched.

## Running

In After Effects: **File > Scripts > Run Script File…**, then pick a probe.

- The script refuses to run when the open project has unsaved changes, because
  it replaces that project.
- File writing needs **Preferences > Scripting & Expressions > Allow Scripts to
  Write Files and Access Network**.
- The command-line `AfterFX.exe -r` did not run scripts on this install.

## Files

| Script | Results | Contents |
| --- | --- | --- |
| `probe1.jsx` | `results1.json` | single-axis rotations, rotation order, combined transform, one-/two-node cameras, projection in 1.0/0.9091/1.3333 comps |
| `probe2.jsx` | `results2.json` | parent chains and shear (every property set) |
| `probe3.jsx` | `results3.json` | parented two-node camera, look-at singularities, spot light, non-square-pixel layers |
| `probe4.jsx` | `results4.json` | two-node camera and parented spot light in a 0.9091 comp, with projection |
| `probe5.jsx` | `results5.json` | keyframe data and `valueAtTime()` samples: temporal ease, hold, spatial paths, orientation, separated dimensions, expression state, 29.97/23.976 frame timing |

`aegp-poc-ae26.3-session1.txt` and `aegp-poc-ae26.3-session2.txt` are logs of
the `SpatialAe_IntegrationPoc` AEGP in AE 26.3. Session 1 used the first build: its
two ease FAILs came from the test passing influence as a percent (AEGP uses
0–1), and the values printed beside the write checks are stale. Session 2 is
the corrected build (28 PASS). See
[docs/ae-integration-capabilities.md](../../../docs/ae-integration-capabilities.md).

`ipc-live-ae26.3.txt` holds SpatialAe's `--ae-link-test` output and the
`SpatialAe_Bridge.aex` log from the live runs of the SpatialAe ↔ After Effects link
in AE 26.3. See
[docs/ipc-protocol.md](../../../docs/ipc-protocol.md), "Live results".

`write-live-ae26.3.txt` holds SpatialAe's `--ae-write-test` output (43 PASS)
against the comp built by `tests/fixtures/ae-comps/build-write-test.jsx` in
AE 26.3, including the MEASURED lines: what AE does where SpatialAe has no rule of
its own (default interpolation of inserted keys, the value left after deleting
every key, Orientation wrapping). See
[docs/ae-integration-capabilities.md](../../../docs/ae-integration-capabilities.md).

`aegp-suite-probe-ae26.3.txt` is the log of the `SpatialAe_SuiteProbe` AEGP
(`plugins/after-effects`) in AE 26.3. It lists which SDK 27.0 suite versions AE
provides; see [docs/ae-sdk.md](../../../docs/ae-sdk.md).

probe5 differs from the others: it records keys and samples instead of
`toWorld()`, and it leaves After Effects running.

Some recorded values are **not** used:

- `results1.json`: `parentC`, `parentG`, `shear` and `cam5`. That script
  assigned parents before setting every property, so AE's parenting
  compensation changed values it did not set. probe2 and probe3 repeat these
  cases with every property set.
- `results1.json`: `defaultCamPos1920`, whose meaning is unclear.
- `results5.json`: the `timecode` entries. `timeToCurrentFormat` follows
  project display settings and gave inconsistent drop-frame labels; timecode
  tests use the SMPTE definition instead.
- `results2.json`: everything after its error. Its camera cases stop because
  cameras have no settable Anchor Point; probe3 fixes this.

Re-measure with a new After Effects version before changing any rule in
[docs/coordinate-systems.md](../../../docs/coordinate-systems.md).
