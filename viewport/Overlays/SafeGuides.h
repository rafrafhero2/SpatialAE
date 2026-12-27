#pragma once

// The composition's frame as a camera view shows it, and the framing guides
// drawn inside it (rule of thirds, title/action safe, centre crosshair).
// Screen overlays only: nothing here reaches the scene or After Effects.
//
// Coordinates are viewport pixels: x right, y down, origin top left.

#include "Math/AeCoordinates.h"

#include <array>

namespace spatialae::viewport {

struct ScreenRect
{
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    [[nodiscard]] bool isValid() const { return width > 0.0 && height > 0.0; }
    [[nodiscard]] double right() const { return x + width; }
    [[nodiscard]] double bottom() const { return y + height; }
};

// Shares of the frame's width and height kept inside each guide.
inline constexpr double kTitleSafe = 0.80;
inline constexpr double kActionSafe = 0.90;

// Where a camera with this zoom shows the comp's frame in a viewport of
// `viewportWidth` x `viewportHeight` pixels whose vertical field of view is
// `verticalFovDegrees`: centred, with the comp's display aspect ratio (its
// pixel aspect included). Invalid for a comp, lens or viewport that is not.
ScreenRect compFrameInView(const math::CompFrame &comp, double zoom, double verticalFovDegrees, double viewportWidth,
                           double viewportHeight);

// The centred part of `frame` that is `share` of its width and height.
ScreenRect safeArea(const ScreenRect &frame, double share);

// The rule of thirds: x of the two vertical lines, then y of the two
// horizontal ones.
std::array<double, 4> thirdsLines(const ScreenRect &frame);

} // namespace spatialae::viewport
