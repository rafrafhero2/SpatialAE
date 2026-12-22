# Synchronization with After Effects

After Effects is the source of truth for the project. SpatialAe keeps a read of
one composition (the **base**), shows it with the user's pending edits on
top (the **preview**), and sends edits only when the user commits. This
document describes how the base is kept current, how pending edits survive
changes on either side, and which adapter does what.

Code: `core/Sync/AeSync` (planning, merging, diffs), `core/Sync/AeEdits`
(pending edits, rebase, conflicts, recovery format),
`integration/native/AeCompWatcher` (polling), `integration/native/AeRouter`
(adapter choice), `ui/ViewModels/SceneViewModel` (policy and UI state).

## Adapters

Both adapters speak the same protocol ([ipc-protocol.md](ipc-protocol.md))
with the same method names and data shapes. Each lists its methods in its
`hello` answer; `AeRouter` sends a request to the native Bridge when it is
connected and lists the method, else to the CEP panel when it does, else
fails it with `disconnected`.

| | Native AEGP Bridge (primary) | CEP panel (fallback) |
| --- | --- | --- |
| Process and pipe | inside AfterFX.exe; it creates `\\.\pipe\spatialae-ae-v1-s<session>` | in CEPHtmlEngine.exe (Node, mixed context); SpatialAe creates `\\.\pipe\spatialae-cep-v1-<user>` and the panel connects |
| `ae.getProjectInfo`, `ae.readComp`, `ae.compState` | yes | yes (ExtendScript) |
| `ae.applyEdits` | yes | **no**: the panel never writes |
| `ae.getActiveCamera` | no AEGP API outside rendering | yes: `CompItem.activeCamera` |
| Exact keyframe times (`A_Time`) | yes | no: seconds only |
| AE's layer-to-world matrix (`toWorld`) | yes | no |
| Default camera distance, film size, camera type | yes | no |
| Layer flag bits, bounds, transfer mode, sampling quality | yes | no |
| Main-thread time per call | measured `readMs` | measured `readMs` (ExtendScript) |

Rules that keep the two from diverging:

- **One data model.** The panel's ExtendScript (`integration/cep/jsx/spatialae.jsx`)
  only reads values and returns them in the Bridge's JSON shape. All
  interpretation (parsing, coordinate conversion, change planning, edits)
  stays in the C++ core.
- **Reads through the panel are marked** `"adapter": "cep"` in the comp
  record. SpatialAe refuses edits on such a read: it lacks exact keyframe times
  and AE's matrices, and the panel cannot commit anyway.
- **Change detection follows reads.** Fingerprints (below) are comparable only
  within one adapter, so `AeRouter` sends `ae.compState` to the adapter that
  answers `ae.readComp`, or nowhere.
- **The active camera** is the one thing SpatialAe asks the panel for while the
  Bridge is connected. When the panel answers, SpatialAe shows AE's camera
  ("from AE (CEP)") instead of its derived rule ("derived"), and logs when
  the two differ.

## Detecting changes in After Effects

After Effects has no change notification an AEGP can subscribe to for layer
or property edits ([ae-integration-capabilities.md](ae-integration-capabilities.md)).
SpatialAe polls instead, cheaply:

1. `ae.compState` returns the project identity, the active comp id, the comp's
   fingerprint and one fingerprint per layer, in stack order.
   - A fingerprint is FNV-1a 64 over the record's JSON (keys sorted), as
     16 hex digits. Layer fingerprints leave out `index`, so a layer that only
     moved in the stack is not a changed layer.
   - Every read record carries the same `fp`, so the base knows its own.
2. `sync::planSync` compares that with the base and decides:
   - **None**: nothing changed;
   - **ReadLayers**: read only the changed and new layers
     (`ae.readComp {"layerIds": [...]}`, at most 100); deleted and moved layers
     need no read;
   - **ReadAll**: more than 100 changes, or a base without fingerprints;
   - **CompGone**, **ProjectChanged**, **NoProject**.
3. `sync::mergeLayerRead` puts the changed layers into the base's records and
   checks the result against the state: same comp, same count, ids in the
   state's order, every unread layer's fingerprint unchanged. Anything that
   does not fit (the user kept editing between the two calls) falls back to a
   full read.
4. The merged comp goes through the same validating parser as a full read,
   then through the same rebase as any read (below).

**Load on After Effects.** Each answer reports `readMs`, the time AE's main
thread spent. The poll interval is 20 × that, at least 250 ms and at most
5 s, so answering takes at most about 5 % of AE's main thread. `host_busy`
or a timeout doubles the interval. A full read is never repeated on a timer.

**What changed** is computed from the two snapshots (`sync::diffSnapshots`)
and shown in the status bar and the log: comp settings, current time, added,
deleted, renamed, reparented, changed and reordered layers. A change of AE's
current time alone is logged at debug level only.

## Preventing synchronization loops

- SpatialAe writes only when the user clicks Commit. Nothing it reads causes a
  write.
- The watcher is paused while SpatialAe reads or commits, and every answer is
  tagged with a generation number: an answer about an older base is dropped.
- After a commit, the verification read becomes the new base, with the
  fingerprints of AE's state after the commit, so the commit itself is never
  seen as an external change.
- Viewport navigation never touches an After Effects camera.

## Conflicts

A pending edit records the **authored** state of its target in the base it
was made on: the static value, or the keyframe list, the expression, the lock
and the parent. When a new read arrives (poll, refresh, reconnection), the
session is **rebased** onto it (`AeEditSession::rebase`):

| AE changed... | Result |
| --- | --- |
| nothing the edit touches | the edit stays; the preview shows it over AE's new state |
| the target, and AE now holds exactly what the edit asks | the edit is dropped as "already in AE" (also covers a commit that ran but whose answer was lost) |
| the target in another way | **conflict**: the edit stays pending and visible, the row is marked, and Commit is blocked |
| deleted the layer, or the layer named as a new parent | the edit is dropped as stale, and the report says so |
| only the comp's current time | nothing: authored state is compared, not sampled values |

Layer settings (Scene panel and Inspector edits) follow the same table, with
these choices:

| Setting | AE changed it | Result |
| --- | --- | --- |
| Name | to the name the edit asks | dropped as already in AE |
| Name | to another name | conflict |
| Video, Locked switch | at all | the edit is dropped: AE's switch wins, it is already what the user sees in AE |
| Layer order | AE's order now matches the edit | dropped as already in AE |
| Layer order | layers moved in another way | conflict |
| Layer order | layers were added or deleted | conflict that **Keep Mine** cannot keep (the order no longer lists every layer); take AE's and arrange again |

A layer that is locked after the pending edits (in AE or by an edit) takes no
other edit until it is unlocked; the commit unlocks and relocks it around
the other changes in the same undo step ([ipc-protocol.md](ipc-protocol.md)).

The user resolves each conflict in the Inspector:

- **Keep Mine**: the edit is replayed through the normal checks on the new
  base (it may be refused, e.g. the layer is now locked) and will replace
  AE's change on commit.
- **Take AE's**: the edit is dropped. Taking AE's side of a keep-position
  parent change also drops that layer's Position, Scale, Orientation and
  Rotation edits, which only made sense with the new parent.
- **Keep All Mine / Take All AE's** for several at once.

The Bridge checks again at commit time: each operation carries what SpatialAe
expects AE to hold, and AE answers `conflict` without writing anything if
the user changed it in the moment between the last poll and the commit.

## The comp the edits belong to

With no pending edits, SpatialAe follows After Effects: when the user activates
another comp, it reads that one.

Pending edits pin their comp. While they exist SpatialAe stays on it, and when
it cannot be reached the edits are kept as **stale**: a notice explains why,
Commit is blocked and new edits are refused, and the user can discard them.
The notice clears by itself when the comp is back.

| Situation | What SpatialAe does |
| --- | --- |
| the user activates another comp | stays on the edits' comp (and tells the user if they ask to read the other) |
| the comp is deleted | stale; undoing the deletion in AE brings it back, then a read rebases the edits |
| another project is opened | stale (comp ids are unique only within a project: the project's path, or name when unsaved, must match; a save under a new name in the same connection is not another project) |
| no project is open | stale |

## After Effects closes or restarts

- The link reports the disconnection; the scene stays as last read, labelled
  "After Effects disconnected", with the pending edits kept.
- A commit in flight when the connection drops is reported as possibly
  applied; the next read decides (edits already in AE are dropped).
- On reconnection SpatialAe reads again: the same comp in the same project is
  rebased (conflicts as above); another project makes the edits stale.
- Layer and item ids survived Save As, quitting AE and reopening the project
  in one live test (AE 26.3, one comp, 8 layers): SpatialAe reconnected,
  rebased the pending edit with no conflict and dropped nothing. One project
  is not proof for every case.
- While quitting, AE closes the project first, so SpatialAe may briefly report
  the edits stale ("another project open") before the disconnection; the
  reconnection read clears it.
- A project saved under a new name or path while connected (Save, Save As)
  is the same project: within one connection, the same comp id and name
  with a new project name or path is taken as a save, and the edits stay.
  Unsaved projects cannot be recognized after a restart, since every new
  project has the same name.

## SpatialAe closes or restarts

- Pending edits are written to `%LOCALAPPDATA%\SpatialAe\recovery\pending-edits.json`
  half a second after each change (and removed when none remain). The file
  holds the base it was made on and the edits with their conflicts
  (`AeEditSession::exportEdits`, format `spatialae-ae-edits` version 1).
- Closing the window with pending edits asks: keep them for next time,
  discard them, or cancel.
- On the next start SpatialAe offers the saved edits once the same comp of the
  same project is read: **Restore** replays them through the normal checks
  (`importEdits`) and then rebases them onto the fresh read, so what AE
  changed meanwhile becomes conflicts; **Discard** deletes the file. Until
  one is chosen, new edits are refused, so the two cannot mix.
- A crash loses at most the last half second of edits.

## Limits

- Polling, not events: a change shows up after one poll interval (250 ms to
  a few seconds, depending on comp size).
- A layer changed and changed back between two polls is not seen; nothing
  is lost, since SpatialAe's base then matches AE.
- Change detection covers what the read covers (comp settings, layer
  properties SpatialAe reads). Effects, masks and text content are counted or
  ignored, so changing them is not detected.
- Fingerprints of the Bridge and of the panel differ for the same layer; a
  switch between adapters triggers one full read.
- The panel's identity check is weaker than the Bridge's (Node cannot ask
  which process serves a pipe); SpatialAe still checks the panel's process,
  ancestry, session and pid ([ipc-protocol.md](ipc-protocol.md)).
