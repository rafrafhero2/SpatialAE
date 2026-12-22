# Focus tools

Focus plane, click-to-focus, rack focus and viewport focus aids for After
Effects cameras and SpatialAe rigs. Open them with the focus button in the
viewport bar, Camera > Focus Panel, or Shift+F.

## What is real and what is an aid

| Shown | Status |
| --- | --- |
| Focus Distance, Aperture, Blur Level, Depth of Field in the panel | The camera's own values. After Effects gets them on Commit |
| Focus plane | Exact: Focus Distance is depth along the camera's view axis, and the plane is the comp frame at that depth |
| Sharp range, blur in px, peaking, blur map | **Estimate** from a lens formula. Never compared with an After Effects render |
| After Effects' rendered depth of field | **Not shown.** SpatialAe never blurs the picture |

While peaking or the blur map is on, the viewport names the colours and says
"Viewport estimate, not After Effects' render". With Depth of Field off, the
panel, the plane's label and that notice say that After Effects renders every
depth sharp. Nothing switches Depth of Field on by itself.

## The estimate

`core/Camera/Focus`, in comp pixels:

    farBlur = Aperture * BlurLevel / 100 * Zoom / FocusDistance
    blur(d) = farBlur * |d - FocusDistance| / d

`d` is depth along the view axis. "Sharp" means at most 1 px
(`camera::kSharpBlurPixels`). This is the thin-lens circle of confusion; that
After Effects' blur has this size is an assumption, not a measurement.

Settings SpatialAe cannot read, because SDK 27 has no stream for them: Focus Area
Width and Near / Far Blur Level (Advanced 3D). If a comp uses them, its render
differs from the estimate. Iris shape, rotation and highlight settings exist
in the SDK but are not read; they change how blur looks, not what is in focus.
Rigs have no Blur Level: 100 % is assumed.

## Which camera is focused

The camera or rig looked through; else the selected rig; else the selected
camera; else the comp's active camera (or the rig it was made from); else the
only rig. The panel's title names it.

## Focusing

- **Click to Focus** (Ctrl+Shift+F) stays on until Esc. A layer is hit on its
  plane. In the Textured view a 3D model is hit on its surface, otherwise on its
  bounding box.
- **On Selection** uses the selected layer's anchor point.
- A keyed Focus Distance gets a key at the playhead, like any edit.

After Effects camera edits are pending until Commit. Rig edits are the rig's.
Both undo with Ctrl+Z.

## Focus animation

- **Rack Focus** writes two Focus Distance keys, from the playhead over the
  given time. From is optional (the focus at the playhead). Each end is measured
  at its own time, so a moving camera or layer is accounted for at the ends; in
  between, the ease decides. Easy Ease, Linear or Cut (hold).
- **Follow Selection** measures the layer's anchor on every frame and writes the
  fewest linear keys within 0.05 px. The keys do not follow later changes: run it
  again after moving the camera or the layer. (After Effects' own "Link Focus
  Distance to Layer" does this with an expression; SpatialAe does not write
  expressions.)
- A range that already has keys is refused unless "Replace keys in between" is
  ticked. Subjects behind the camera and ranges past the comp's end are refused.
- Expressions are not evaluated: if one is involved, its value at the read time
  is used and the message says so.

The result can be played and scrubbed before Commit, and edited in the Timeline
and Graph Editor.

## Viewport aids

- **Focus plane and sharp range**: pink frame at the focus distance; with Depth
  of Field on, fainter frames at the near and far end of the estimated range.
- **Focus peaking** (Shift+P): colours high-contrast edges at depths in the
  range. It finds contrast in the viewport's picture, so it marks little on
  plain surfaces and also marks guide lines.
- **Blur map**: tints what is estimated to blur, blue in front of the range and
  orange behind it, stronger with more blur. Guides and the grid are tinted too.

`FocusAssist.qml` and `focusassist.frag` colour the finished picture from its
depth image. Depth is measured from the focused camera, so the aids also work in
free and orthographic views. They never reach After Effects.

Every camera and rig has its own switches, all **off** until you turn them on, so a
new rig starts with a clean view. They last until SpatialAe closes. Opening the Focus
panel switches nothing on. Two things show the plane besides its own switch:

- Switching Depth of Field on in SpatialAe turns that camera's plane on; it can be turned
  off again on its own. A camera that already has Depth of Field on, an undo or a sync
  does not. Peaking and the blur map only follow their own switches.
- Click to Focus shows the plane while it is active.

## Code

| Part | Where |
| --- | --- |
| Blur estimate, sharp range, rack and follow keys | `core/Camera/Focus` |
| Plane and range geometry | `viewport/CameraControls/FocusDrawing` |
| Camera choice, picking, edits, shader values | `ui/ViewModels/FocusTools` |
| Panel, effect | `ui/qml/Panels/FocusPanel.qml`, `ui/qml/Components/FocusAssist.qml`, `ui/qml/Shaders/focusassist.frag` |
| Tests | `tests/unit/tst_focus.cpp` |
