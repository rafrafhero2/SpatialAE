#include "Overlays/SafeGuides.h"

#include <cmath>
#include <numbers>

namespace spatialae::viewport {

ScreenRect compFrameInView(const math::CompFrame &comp, double zoom, double verticalFovDegrees, double viewportWidth,
                           double viewportHeight)
{
    if (!comp.isValid() || !std::isfinite(zoom) || !(zoom > 0.0) || !(verticalFovDegrees > 0.0)
        || !(verticalFovDegrees < 180.0) || !(viewportWidth > 0.0) || !(viewportHeight > 0.0))
        return {};
    // Both are pinhole views from one point: the comp's plane at the zoom
    // distance is the frame, and the viewport's height spans its field of view.
    const double pixelsPerUnit =
        viewportHeight * 0.5 / (zoom * std::tan(verticalFovDegrees * 0.5 * std::numbers::pi / 180.0));
    ScreenRect r;
    r.width = comp.squareWidth() * pixelsPerUnit;
    r.height = comp.height * pixelsPerUnit;
    r.x = (viewportWidth - r.width) * 0.5;
    r.y = (viewportHeight - r.height) * 0.5;
    return r;
}

ScreenRect safeArea(const ScreenRect &frame, double share)
{
    if (!frame.isValid() || !(share > 0.0))
        return {};
    const double w = frame.width * share, h = frame.height * share;
    return {frame.x + (frame.width - w) * 0.5, frame.y + (frame.height - h) * 0.5, w, h};
}

std::array<double, 4> thirdsLines(const ScreenRect &frame)
{
    return {frame.x + frame.width / 3.0, frame.x + frame.width * 2.0 / 3.0, frame.y + frame.height / 3.0,
            frame.y + frame.height * 2.0 / 3.0};
}

} // namespace spatialae::viewport
