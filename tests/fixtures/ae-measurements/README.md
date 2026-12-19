# After Effects measurements

Reference values for `tst_aecoordinates`, measured in **After Effects 26.3
(26.3x87)** on Windows. Each `probeN.jsx` does the following:

1. Opens a new, unsaved project.
2. Builds comps with nulls, cameras and lights at known transform values.
3. Reads `toWorld()` and `toComp()` back through expressions on Point 3D effect controls.
4. Writes `resultsN.json` next to the script.
5. Closes the project without saving.

For each object `key`, `key.o`, `key.x`, `key.y` and `key.z` are `toWorld()` of
the local origin and of the three unit points. The test turns them into a
matrix.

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

Some recorded values are **not** used:

- `results1.json`: `parentC`, `parentG`, `shear` and `cam5`. That script
  assigned parents before setting every property, so AE's parenting
  compensation changed values it did not set. probe2 and probe3 repeat these
  cases with every property set.
- `results1.json`: `defaultCamPos1920`, whose meaning is unclear.
- `results2.json`: everything after its error. Its camera cases stop because
  cameras have no settable Anchor Point; probe3 fixes this.

Re-measure with a new After Effects version before changing any rule in
[docs/coordinate-systems.md](../../../docs/coordinate-systems.md).
