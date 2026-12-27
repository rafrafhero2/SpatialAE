# Camera rig presets and shake

## Presets (`.spae`)

*Save Rig Preset* (right-click a rig, the Camera menu, or the Inspector) writes
one rig as JSON; *Camera Rig Presets* or dropping the file on the viewport,
the Scene panel or the Timeline adds it as a new rig, starting at the playhead
or at the comp's start. The library is `rig-presets` in SpatialAe's data folder.

```json
{
  "format": "spatialae.rig-preset",
  "version": 1,
  "name": "Slow orbit",
  "author": "optional",
  "duration": 4.0,
  "referenceComp": { "width": 1920, "height": 1080, "pixelAspect": 1, "frameRate": 25 },
  "rig": { }
}
```

`rig` is the rig as `cameras.json` keeps it: type, values, keyframes with
their eases, turns beyond 360°, motion layers, path and shake. Times count
from the preset's start. In a comp of another size, positions and zoom are
scaled so the framing stays the same; a target layer becomes a fixed point.
In a comp with other pixels aspect the same path is followed and starts and
ends on time, but its pace in between differs slightly: After Effects paces a
path by its length in comp pixels.

A double-clicked `.spae` opens in SpatialAe (the setup registers the file type)
and is added at the playhead. When SpatialAe runs already, that one gets the file
(`app/Application/OpenFiles`), as After Effects talks to one SpatialAe only;
without a comp the preset waits until one is open.

A newer version, another format or a damaged file is refused with a message;
missing or out-of-range fields take their defaults. Code:
`core/Camera/RigPreset`, `ui/ViewModels/RigPresets`. Tests: `tst_rigpreset`,
`tst_rigcommit`.

## Handheld / Shake

Motion on top of a rig (`core/Camera/CameraShake`): three octaves of smooth
noise per axis, from Frequency, Amplitude (px), Rotation (°) and Seed. It
depends only on these and the time, and is never written into the rig's keys:
switched off, the rig moves exactly as before.

| Commit as | After Effects gets |
| --- | --- |
| Bake Keyframes | one key per frame on the camera, exactly what SpatialAe shows |
| AE wiggle() Expression | `wiggle(freq, amp)` on Position and X, Y, Z Rotation: the same size and speed, but After Effects' own noise, so not the same motion |

SpatialAe keeps the clean rig either way. Neither has been tested in After
Effects yet.
