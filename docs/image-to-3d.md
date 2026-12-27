# Image to 3D

Turns an image layer (PNG, JPG or BMP) into an extruded solid: seen at once in
the viewport, and made one 3D shape layer in After Effects by Commit. It is the
`ImageTo3D.jsx` script's pipeline in C++, without its PowerShell helper.

**Use.** Select an image layer and choose *Convert to 3D* (right-click in the
Scene panel, or the Layer menu), or drop an image file on the viewport or the
Scene panel. The *3D Extrusion* section of the Inspector has the settings.
Converting hides the image layer; that and the solid are one undo step, and
deleting the solid shows the image again.

| Setting | Range | Default |
| --- | --- | --- |
| Extrusion Depth | 5 to 150 px | 30 |
| Bevel Depth | 0 to 10 px | 2 |
| Simplify | 0.2 to 4 px | 1.2 |
| Auto-detect Stroke / Inner Lines | on / off | on |
| Extra Stroke, Stroke Width | off / 1 to 20 px | off, 4 |
| Auto-Spin | −720 to 720 °/s | 0 |

## Parts

| Part | Does |
| --- | --- |
| `core/Assets/ImageTrace` | image → closed outlines: mask, fill / line split, pixel-edge contours, `mergeCollinear`, `simplifyClosed` |
| `core/Assets/ImageExtrusion` | settings and their tag; outlines → triangles (even-odd caps, walls, bevel, stroke) |
| `core/Assets/ImageTraces` | reads and traces each file once (by path, size and time) |
| `ui/ViewModels/ImageSolids` | converting, the Inspector's values, what the viewport draws |
| `ui/Viewport/SolidGeometry` | one part of a solid for Qt Quick 3D |
| `core/Sync/AeEdits` (`aeExtrusionShape`) | the shape in the commit |
| `plugins/after-effects/src/ShapeScript` | the Bridge's script that makes the shape layer |

A solid is one of SpatialAe's own layers (a null) with its settings in a
`spatialae:image3d=` tag, so undo, saving and the commit are the ones every
other such layer has. While a slider is dragged only the solid is made again;
the scene is not rebuilt.

## Tracing

1. The image is reduced to 320 px on its longer side (never enlarged).
2. With transparency, pixels with alpha ≥ 128 count. Without, those more than
   45 away from the corner pixel's colour.
3. If more than 15 of them are darker than 115 in luminance and more than 15
   lighter, the dark ones are the lines and the light ones the fill. Each gets
   its average colour: **one fill colour for the whole image**.
4. The outlines follow the pixel edges, scaled back to the image's size;
   points on a straight line are merged, Douglas-Peucker removes those closer
   than Simplify, and shapes under 4 px² are dropped.

**Simplify is in the image's own pixels**, as in the script. An image larger
than 320 px has steps larger than a pixel, so the default leaves them in: a
disc traced from a 320 px image keeps 32 points, from a 480 px one 160 (32 at
2.0), and from a 1920 px one all 516 (268 at 4.0).

At most 400 shapes and 12,000 points; more is refused, with a hint to raise
Simplify.

## In After Effects

One 3D shape layer `<name>_3D`, right above the hidden image layer, with the
groups *Stroke / Outline* (when there are lines) and *Fill*, both even-odd,
and three sliders: *Extrusion Depth*, *Bevel Depth* and *Spin Speed (deg/sec)*.
They drive Anchor Point, Y Rotation, the extrusion and the angular bevel.
From then on the layer is changed in After Effects; SpatialAe shows it with
the depth it reads.

The C SDK has no call for a comp's renderer, so the Bridge runs a fixed script
(`AEGP_ExecuteScript`). The request fills in numbers, which are checked, and
names, which are escaped; it cannot supply script text. A layer the script
could not finish is removed again.

## Limits

- **Not yet tested in After Effects**: the script, its undo and its look were
  only checked without it.
- The comp's renderer becomes **Advanced 3D for every layer in it**. Effects of
  that renderer on other layers are After Effects' own. Where After Effects does
  not offer it, the commit is refused; Cinema 4D is never chosen.
- Needs the Bridge that came with this feature; an older one is refused with a
  message, before anything is written.
- The layer takes the image's place at the playhead; the image's keyframes and
  expressions are not copied.
- The preview's bevel and materials approximate the renderer's. A bevel wider
  than a thin part is clamped in the preview.
- An image that is moved or deleted before the commit cannot be committed.

Tests: `tst_imagetrace`, `tst_rigcommit` (through a stand-in Bridge),
`tst_shortcutsapp`, `app_smoke_test_images`.
