# Reliability

What happens when something goes wrong, and how it is tested.

## Crashes

`app/Application/CrashHandler` records unhandled exceptions, stack overflows,
`std::terminate`, `abort`, pure virtual calls, invalid C runtime parameters and
fatal Qt messages. For each it writes to `%LOCALAPPDATA%\SpatialAe\crashes`:

- `spatialae-crash-<time>.txt`: version, time, reason, place (module and offset), log file
- `spatialae-crash-<time>.dmp`: a small minidump (stacks and modules, plus the memory they
  point to; it can contain names from the open project)

and one line in the log. The 10 newest crashes are kept. Open a dump in Visual Studio
together with the PDB of the same build.

The crash path does not use the heap, Qt or the log: any of them may be what broke, or
be locked by the thread that crashed. Everything is prepared at start, and a thread
that already exists does the writing.

**Nothing is sent by itself.** At the next start a notice offers to report the crash.
"Report" opens the Feedback dialog, whose bug report then says how the last session
ended and has the last lines of its log, all visible before sending
([feedback.md](feedback.md)). The dump stays on the computer.

Runs with `--log-dir` (all automated runs) keep their crashes in `<dir>\crashes`.

Not recorded: a process ended by Task Manager or a power cut, a hang, and errors
caught at the top level, which show a message box and are only logged.

## Logs

`%LOCALAPPDATA%\SpatialAe\logs`, one per session, the 10 newest kept. A log that reaches
8 MB becomes `<name>-earlier.log` and starts again, so a session keeps 16 MB at most.
A message repeated without a break is written three times, then counted.

## Failed operations

| What fails | What happens |
|---|---|
| After Effects closes or crashes | pending edits stay; SpatialAe reconnects by itself |
| the connection drops during a commit | SpatialAe says the edits may or may not have been applied, reads the comp again and compares |
| After Effects hangs | the interface keeps working, requests time out, closing SpatialAe does not wait |
| SpatialAe crashes | pending edits, saved half a second after each change, are offered at the next start |
| the recovery file, camera rigs or SpatialAe's own layers cannot be saved | the Inspector says so; recovery and rigs are tried again every 5 s |
| a stored recovery or rig file is damaged | it is kept as `<file>.damaged-<time>` (the newest three), never overwritten, and the Inspector says so |

## Limits on what is kept

Undo: 200 steps each for edits and rigs. Reported problems: 200. Decoded snapshots in
memory: about 96 MB. Snapshots on disk: 512 MB, the comps not refreshed for longest go
first, the shown one never.

## Tests

- `tst_stability`: SpatialAe against a stand-in for the After Effects plug-in, over a real
  named pipe: 600 layers with parents 20 deep, edits while syncing, repeated
  disconnections, After Effects closing before and after applying a commit, crashing
  (a separate process that is killed) or hanging, and a session that checks memory and
  handles. Longer: set `SPATIALAE_SOAK_SECONDS` (default 8). A 60 s run made 7,924 rounds;
  memory went from 21.8 to 22.4 MB and the handle count did not change.
- `tst_crashhandler`: a copy of the test program dies in nine ways, one of them while
  another thread is writing to the log, and leaves a readable report each time.
- `tst_logging`, `tst_sceneviewmodel`, `tst_texturedview`: size limits, damaged files,
  saves that fail and recover.

**Not covered:** After Effects itself. The stand-in shows that SpatialAe handles these
situations, not that After Effects behaves the same way. Sessions of many hours have
not been run.

## Data of the app's earlier name

The app was renamed to SpatialAe on 2026-12-23. The first start under the new
name copies settings, camera rigs, bookmarks, pending edits and shortcut
presets from the earlier folders in `%LOCALAPPDATA%` and `%APPDATA%`
(`core/Serialization/LegacyData`) and updates the format names and layer tags
in them. It never replaces data the new version has saved, and it leaves the
earlier folders alone, so they can be deleted by hand. Nothing in an After
Effects project carries the app's name. The plug-in and panel under the
earlier name do not connect to this version: `scripts/install-ae-plugin.ps1`
and `scripts/install-cep-panel.ps1` replace them.
