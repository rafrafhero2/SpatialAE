# Interface colors

SpatialAe uses After Effects' own interface colors, so it reads as part of the
same toolset. They live in one place, `ui/qml/Theme/Theme.qml`; components
never hard-code colors.

## How they were obtained

Measured, not guessed: on 2026-12-20 a screenshot of After Effects 26.3
(Windows 11, 1920 × 1080, 100 % scaling, the default workspace, a project
with a comp and one layer selected) was read pixel by pixel. Backgrounds
are the most common color of a region; text and blue are the brightest or
most saturated pixel of a glyph. Nothing was clicked or run in After
Effects.

After Effects has an *Appearance > Brightness* preference. These values are
from the darkest setting, which that installation used. Other settings
give lighter grays; the blues do not change.

## Values

| Token | Value | Read from in After Effects |
| --- | --- | --- |
| `windowBackground` | `#000000` | the gaps between panels |
| `panelBackground`, `panelHeader`, `toolbarBackground` | `#1D1D1D` | every panel body, the panel tab rows, the Tools bar |
| `surfaceSunken`, `divider` | `#0E0E0E` | the Project panel's search field; lines inside panels |
| `surfaceRaised`, `border` | `#303030` | a timeline layer row |
| `selection`, `surfacePressed` | `#4B4B4B` | the selected layer's row |
| `viewportBackground` | `#161616` | the darkest part of the timeline's track area (`#161616` to `#191919`) |
| `textPrimary` | `#D0D0D0` | the active panel tab's title and its underline |
| `textSecondary` | `#B0B0B0` | layer names, column headers, menus, inactive tabs |
| `accent` | `#2D8CEB` | the "Update Available" banner (Adobe's blue) |
| `accentHover`, `valueText`, `playhead`, `selectionMark` | `#4096F3` | the current-time indicator, the time display, editable numbers (Position values, Properties panel) |
| `accentPressed` | `#066CE7` | the active tool's button |

Derived (the state was not on screen; mixed from measured values):
`surfaceHover` `#3C3C3C` (between a row and a selected row),
`selectionHover` `#555555`, `accentMuted` `#244F7A` (the accent at 45 % over
the panel gray), `textDisabled` `#6B6B6B`.

Not from After Effects: status colors (success, warning, error), the colors
of layer kinds, and the axis colors, which follow AE's convention (X red,
Y green, Z blue) without having been measured. The focus aids' pink, blue and
orange (`focusPlane`, `focusPeaking`, `blurInFront`, `blurBehind`) are SpatialAe's
own too: After Effects shows no such aids, and they should not look like its.

## As in After Effects

- Editable numbers are blue (`valueText`); a pending edit shows white on a
  dark blue field.
- The active tool's button is filled blue.
- The current-time indicator and time display are blue.
- A selected row is a lighter gray, not blue.

## Font

After Effects draws its interface in Adobe Clean, a typeface licensed for
Adobe's applications. SpatialAe neither bundles nor loads it and uses Segoe UI
(Windows' interface font).
