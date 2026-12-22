# Performance

How SpatialAe is measured, what was found, and what to keep an eye on. Numbers come
from one computer (Windows 11, 180 Hz display, Release build, December 2026) and
synthetic compositions; they are for comparing versions, not promises.

## Measuring

**Logic, without a window** (`tests/benchmark/spatialae_bench.cpp`, not part of the
test run):

    spatialae_bench --layers 200,1000 --check

It opens a generated composition (`tests/support/SyntheticComp.h`: layers with
parents up to 8 deep, 4 cameras, lights, every fourth layer animated) and times
the operations an editor repeats. `--check` fails when an operation is over the
budget written beside it in the source; `--out file` writes JSON to compare two
versions; `--write-comp file` saves the composition for the next tool.

**The whole application, frame by frame:**

    SpatialAe.exe --smoke-test --smoke-profile --log-stderr --log-dir <dir> --data-dir <dir> --ae-comp comp.json

It logs `profile:` lines: complete frame times while orbiting, panning, scrubbing
and dragging, and the time from an edit, undo, selection or sync to the finished
update. With a synthetic composition the run ends with "FAILED (gizmo false)": a
camera stands where the gizmo check looks. The profile is valid.

Always use Release, with nothing else running.

## Results

Median milliseconds, before and after the December 2026 changes.

In the application, 1000 layers:

| Operation | Before | After |
|---|---|---|
| Orbit, pan and zoom, per frame | 5.6 | 5.6 (the display's rate) |
| Scrub, per frame | 12.7 | 11.6 |
| Edit a value | 50.7 | 22.8 |
| Undo | 34.6 | 20.9 |
| Drag a value, slowest 5 % of frames | 48.0 | 28.7 |
| Select everything | 115 | 49 |
| Shift+click, half the comp | 61 | 37 |
| Sync, one layer changed in AE | 73.8 | 32.5 |

At 200 layers an edit went from 11.2 to 6.1, sync from 21.7 to 13.2 and select
everything from 25.6 to 16.8.

Logic only, 1000 layers: a sync 38.3 to 13.5, select everything 78.3 to 10.8, an
edit on every layer at once 42.6 to 11.9. Opening a composition for the first time
(38 ms) did not change.

## What was slow

1. **Looking layers up one by one.** Pending edits searched the whole list of
   layers for each edit: the time grew with the square of the layer count. They are
   indexed now (`AeEditSession::indexBase`).
2. **Copying the edit state for every value** of an edit on many layers. The state is
   moved while an edit group is open.
3. **Parsing every layer of every read.** A layer whose data is the same as last
   time is reused (`parseAeComp(json, previous)`).
4. **Building inspector rows for every selected layer** to show one merged set. Only
   what is compared is built now.
5. **Handing all timeline tracks to QML** whenever one timeline value was read.

Qt Quick 3D is not a bottleneck: the view stays at the display's rate with 1000
layers. No renderer change was made or is suggested by these numbers.

## Limits known today

- With 1000 layers scrubbing runs at about 85 frames a second, below a 180 Hz
  display's rate. Sampling and rebuilding the scene take most of it.
- A change rebuilds the shown scene as a whole. The cost grows linearly with the
  layer count; this is the next thing to change if larger scenes matter.
- Single slow frames occur (up to 0.3 s once in the last run, on the first "select
  everything"); medians hide them.
- Reading from After Effects takes its own time and was measured with a stand-in
  only, never with a large real project.
