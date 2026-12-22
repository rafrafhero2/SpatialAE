#include "CameraControls/FocusDrawing.h"

#include <algorithm>

namespace spatialae::viewport {

using math::Vec3;

void drawFocus(VertexList &lines, VertexList &fills, const camera::RigPose &camera, const math::CompFrame &frame,
               const camera::FocusLens &lens, bool depthOfField)
{
    if (!camera.position.isFinite() || !camera.rotation.isFinite() || !frame.isValid() || !(lens.focusDistance > 0.0)
        || !(camera.zoom > 0.0))
        return;
    const auto segment = [&](const Vec3 &a, const Vec3 &b, const Rgba &c) {
        lines.add(a, c);
        lines.add(b, c);
    };
    const auto outline = [&](const std::array<Vec3, 4> &q, const Rgba &c) {
        for (std::size_t i = 0; i < 4; ++i)
            segment(q[i], q[(i + 1) % 4], c);
    };
    const Rgba color = depthOfField ? kFocusColor : kFocusOffColor;
    const auto plane = camera::frameAtDepth(camera, frame, lens.focusDistance);
    outline(plane, color);
    const Vec3 centre = (plane[0] + plane[2]) * 0.5;
    const Vec3 right = (plane[1] - plane[0]) * 0.02;
    const Vec3 up = (plane[0] - plane[3]) * 0.02 * (frame.squareWidth() / frame.height);
    segment(centre - right, centre + right, color);
    segment(centre - up, centre + up, color);
    segment(camera.position, centre, kFocusRangeColor);
    for (const std::size_t i : {0u, 1u, 2u, 0u, 2u, 3u})
        fills.add(plane[i], color);
    if (!depthOfField)
        return;

    const camera::SharpRange range = camera::sharpRange(lens);
    const auto nearFrame = camera::frameAtDepth(camera, frame, range.nearDepth);
    // Sharp to infinity: the edges run on without an end.
    const auto farFrame =
        camera::frameAtDepth(camera, frame, range.farInfinite ? lens.focusDistance * 1.5 : range.farDepth);
    if (range.nearDepth > 0.0)
        outline(nearFrame, kFocusRangeColor);
    if (!range.farInfinite)
        outline(farFrame, kFocusRangeColor);
    for (std::size_t i = 0; i < 4; ++i)
        segment(nearFrame[i], farFrame[i], kFocusRangeColor);
}

} // namespace spatialae::viewport
