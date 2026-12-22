#pragma once

// Focus of a camera: the focus plane, how sharp a depth is, and focus keys.
//
// What is exact and what is an estimate (docs/focus.md):
//   exact      where the focus plane is: Focus Distance along the view axis,
//              and the depth of a point or layer;
//   estimate   the amount of blur and the sharp range. They come from a thin
//              lens with After Effects' camera values, not from measuring an
//              After Effects render, and After Effects has settings its SDK
//              does not expose (Focus Area Width, Near / Far Blur Level).
// Nothing here is After Effects' depth of field, and the UI must say so.
//
// Depths are distances in front of the camera along its view axis, in square
// pixels, as After Effects' Focus Distance.

#include "Animation/Animation.h"
#include "Camera/CameraRig.h"
#include "Math/AeCoordinates.h"

#include <QtCore/QList>
#include <QtCore/QString>

#include <array>
#include <optional>

namespace spatialae::camera {

// After Effects' camera options that decide focus.
struct FocusLens
{
    double zoom = 2666.7;          // px
    double focusDistance = 2666.7; // px
    double aperture = 25.3;        // px
    double blurLevel = 100.0;      // percent
    bool operator==(const FocusLens &) const = default;
};

// Below this many comp pixels of estimated blur a depth counts as sharp.
inline constexpr double kSharpBlurPixels = 1.0;

// The estimated blur (diameter, comp pixels) of a point infinitely far away:
// aperture * blurLevel / 100 * zoom / focusDistance. 0 for unusable values.
double farBlur(const FocusLens &lens);
// The estimated blur at `depth`: farBlur * |depth - focusDistance| / depth.
// Infinite at or behind the camera (0 when the lens blurs nothing).
double estimatedBlur(const FocusLens &lens, double depth);

// The depths whose estimated blur is at most `limit` comp pixels.
struct SharpRange
{
    double nearDepth = 0.0;
    double farDepth = 0.0; // not meaningful when farInfinite
    bool farInfinite = false;
};
SharpRange sharpRange(const FocusLens &lens, double limit = kSharpBlurPixels);

// How far `point` (SpatialAe world) is in front of the camera along its view axis;
// negative behind it.
double depthOf(const RigPose &camera, const math::Vec3 &point);

// What the comp shows at a depth, as a rectangle in SpatialAe world space: left
// top, right top, right bottom, left bottom.
std::array<math::Vec3, 4> frameAtDepth(const RigPose &camera, const math::CompFrame &frame, double depth);

// --- Focus keys (Focus Distance, one dimension) ------------------------------

// A rack focus: `keys` with the value going from `from` at `start` to `to` at
// `end`. `ease` is "easyEase", "linear" or "hold" (a cut) and shapes only the
// move itself: keys already at the ends keep their outer sides. Keys strictly
// between the ends are removed with `replace`, else the rack is refused.
// Times closer than `sameTime` are the same key. Returns why not, or empty.
QString rackFocus(QList<anim::Keyframe> &keys, double start, double from, double end, double to, const QString &ease,
                  bool replace, double sameTime);

// Replaces the keys from `follow.front()` to `follow.back()` (linear, in time
// order) by `follow`; the same rules as rackFocus.
QString followFocus(QList<anim::Keyframe> &keys, const QList<anim::Keyframe> &follow, bool replace, double sameTime);

// Drops linear one-dimensional keys the others reproduce within `tolerance`.
QList<anim::Keyframe> thinLinearKeys(const QList<anim::Keyframe> &keys, double tolerance);

} // namespace spatialae::camera
