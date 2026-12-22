# Animation

The core represents and samples animation without After Effects. These modules
link Qt Core only:

| Module | Contents |
| --- | --- |
| `core/Animation/Animation.h` | channels, keyframes, temporal ease, spatial tangents, separated dimensions, static values, expression state, validation |
| `core/Animation/Sampling.h` | `sampleChannel` / `sampleKeyframes`: the value at a time, using AE's interpolation rules |
| `core/Animation/Time.h` | frame rates, frames ↔ seconds, AE rational time, SMPTE timecode (incl. drop-frame) |

The storage format is described in [scene-data.md](scene-data.md#file-format-spatialaescene-version-2).

## Source of truth: measured in After Effects

The interpolation rules were measured in **After Effects 26.3 (26.3x87)** with
[`probe5.jsx`](../tests/fixtures/ae-measurements/probe5.jsx), which does two
things:

- records every key exactly as AE reports it: time, value, in/out
  interpolation, temporal ease, spatial tangents and flags;
- records 61 `valueAtTime()` samples per property, from before the first key
  to after the last.

`tst_animsampling` rebuilds each channel from AE's key data and compares:

| Case | Worst difference to AE |
| --- | --- |
| Linear, Bezier ease, overshoot, equal values with speed, influences > 100% in total, linear→Bezier, Bezier→linear, hold out, hold in, three keys | 5e-13 |
| Scale, one ease per dimension | 5e-13 |
| Separated X Position | 1e-9 (tested tolerance) |
| Orientation (incl. 350° → 10°) | same rotation to 1e-9, angles to 1e-6 |
| Position along Bezier and straight paths, with and without ease | 0.016 px (see below) |

Mutation checks:

- Removing the Hold-in rule fails the `holdIn` fixture.
- Sampling Position per dimension instead of along the path fails two path
  fixtures and the constant-speed test.

## Keyframes and channels

- **Time:** composition time in seconds (`double`). Layer time stretch and
  time remapping are not represented.
- **Value:** 1–4 components.
- **Interpolation:** `linear`, `bezier` or `hold`, separately for the in and
  out side of each key.
- **Temporal ease:** speed (units per second) and influence (0–100 %).
  - Generic channels have one ease per dimension.
  - Spatial and orientation channels have one.
  - AE reports influence 0 on the unused side of the first and last key.
- **Spatial tangents:** in/out offsets relative to the key value, plus the
  continuous, auto-Bezier and roving flags. The flags are stored, but AE's
  automatic tangent computation is not reimplemented: sampling uses the
  tangents AE reports.
- **Channel kind:**
  - `generic`: each dimension interpolates on its own (scale, rotation, opacity,
    separated dimensions);
  - `spatial`: values move along a path (position, anchor point, point of
    interest);
  - `orientation`: AE Orientation, which AE reports as a spatial property but
    interpolates as a rotation.
- **Separated dimensions:** one scalar track per dimension. AE match names are
  `ADBE Position_0`, `_1` and `_2`. A track without keys uses the channel's
  static value for that dimension.
- **Static value:** the property's value when it has no keyframes.

## Sampling rules (measured)

At or before the first key, the value is the first key's value. At or after the
last key, it is the last key's value. Between keys `k0` and `k1`, the following
rules apply.

### Hold

- `k0` out = hold: the value stays `k0`'s value until `k1`.
- `k1` in = hold, while `k0` out is not hold: the value jumps to **`k1`'s
  value right after `k0`**. AE already shows it at the first sample, 0.05 s
  after the key; the exact switching point inside that first 0.05 s was not
  resolved.

### Temporal Bezier

With `T = t1 − t0` and influence as a fraction, the segment is a cubic Bezier
in (time, value) through:

    (t0, v0)
    (t0 + outInfluence·T,  v0 + outSpeed·outInfluence·T)
    (t1 − inInfluence·T,   v1 − inSpeed·inInfluence·T)
    (t1, v1)

- The time coordinate is monotonic for influences in [0, 1], so the sample is
  found by solving for time, then evaluating the value.
- Influences adding up to more than 100 % are not clamped (measured).
- **Linear sides** use the segment's average speed `(v1 − v0)/T` with their
  stored influence. AE reports exactly that for linear sides, and computing
  it means mixed segments stay correct after values are edited (tested).
- Both sides linear gives plain linear interpolation.

### Spatial

- Values move along the cubic Bezier through `v0`, `v0 + outTangent`,
  `v1 + inTangent` and `v1`. Zero tangents give a straight line.
- The temporal ease applies to the **distance travelled** along the path, from
  0 to the arc length. Linear timing means constant speed along the arc.
- Arc length uses 64 Gauss-Legendre segments (8 points each), inverted by
  bisection. This is accurate to about 1e-9 px.
- AE's own arc-length approximation differs from the exact path by up to
  0.016 px, even on straight paths with linear timing. SpatialAe follows the exact
  path, and the tests allow 0.02 px.

### Orientation

- Shortest-path rotation (slerp) between the keys' XYZ Euler orientations. For
  example, 350° → 10° turns through 0°.
- Values are reported in [0, 360) like AE.
- Orientation with **Bezier** temporal ease was not measured. AE reported an
  ease speed of 1 for a 90° linear move, and what that unit means is unknown.
  Such segments use linear progress and set `Sample::unverified`.

### Expressions

SpatialAe has **no expression engine** and never claims to evaluate one.
`Expression` stores:

| Field | Meaning |
| --- | --- |
| `text` | the expression source |
| `enabled` | AE's expression switch |
| `error` | AE's `expressionError`; empty when there is none |
| `hostSamples` | values AE itself evaluated, at the times it evaluated them |

Measured: AE keeps a failing expression **enabled**, reports the error, and
shows the pre-expression value. `Expression::isActive()` means enabled,
non-empty and without an error.

When the expression is active, `sampleChannel` does one of two things:

- if AE supplied a value for exactly that time (within 1e-9 s), it returns that
  value with source `HostExpressionSample`;
- otherwise it returns the keyframed (pre-expression) value with
  `expressionNotEvaluated = true`, so callers can show that the value may
  differ from AE.

### Sample sources

`Sample::source` is one of:

| Source | Meaning |
| --- | --- |
| `Keyframes` | interpolated from keyframes |
| `Static` | the channel's static value |
| `HostExpressionSample` | a value AE evaluated for the expression |
| `NoValue` | no keys and no static value: the value is zero |

## Time

- `FrameRate` is an exact fraction. AE uses the **decimal** rate itself
  (measured): a 29.97 comp has a frame duration of exactly 1/29.97 s
  (0.03336670003337), not the broadcast 1001/30000 s. Likewise, 23.976 has
  1/23.976 s.
  - AE reports these rates as floats (29.9700012207031).
    `FrameRate::fromFramesPerSecond` rounds to 1/1000 fps, which gives
    2997/100.
  - Broadcast rates such as 30000/1001 can be built directly.
- `frameAtTime` floors with a tolerance of 1e-6 frame, so the time of frame
  `n` always maps back to `n`. This was tested over 24 hours of frames at
  every rate, and against AE's own key times on frames 1 and 300.
- `RationalTime` is value/scale seconds, like AE's `A_Time`. `forFrame` is
  exact.
- `formatTimecode` / `parseTimecode` produce SMPTE `HH:MM:SS:FF`.
  - Drop-frame (`;`) is available at 29.97 and 59.94. It skips frame labels
    00–01 (00–03 at 59.94) at the start of every minute except every tenth.
  - Parsing rejects labels that drop-frame skips.
  - The round trip was tested for every frame over more than an hour.
  - AE's own timecode display follows project settings and was not used as a
    reference.

## Not done yet

- Writing animation back to AE, and reading it through the AEGP plugin. The
  probe used ExtendScript.
- Recomputing AE's auto-Bezier and continuous tangents and eases when SpatialAe edits
  keys.
- Roving keyframe retiming.
- Layer time: start offset, time stretch, time remapping.
- Orientation with Bezier ease (unverified, see above).
- Combining sampled channels into a `Transform` for the viewport, and
  timeline UI.
- Undo/redo of animation edits.
