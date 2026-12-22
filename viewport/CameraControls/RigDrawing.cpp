#include "CameraControls/RigDrawing.h"

#include <algorithm>

namespace spatialae::viewport {

using math::Vec3;

void drawCameraRig(VertexList &lines, const camera::RigPose &pose, const math::CompFrame &frame, bool targetFound,
                   double frustumFraction, const Rgba &color, const Rgba &targetColor)
{
    if (!pose.position.isFinite() || !pose.rotation.isFinite() || !frame.isValid())
        return;
    const auto at = [&](const Vec3 &local) { return pose.position + pose.rotation.rotate(local); };
    const auto segment = [&](const Vec3 &a, const Vec3 &b, const Rgba &c) {
        lines.add(a, c);
        lines.add(b, c);
    };

    // The frustum: the comp rectangle at the zoom distance, at a fraction of it.
    const double depth = pose.zoom * frustumFraction;
    const double hw = frame.squareWidth() * 0.5 * frustumFraction;
    const double hh = frame.height * 0.5 * frustumFraction;
    const Vec3 c[4] = {{-hw, -hh, -depth}, {hw, -hh, -depth}, {hw, hh, -depth}, {-hw, hh, -depth}};
    for (int i = 0; i < 4; ++i) {
        segment(at({}), at(c[i]), color);
        segment(at(c[i]), at(c[(i + 1) % 4]), color);
    }
    // Up marker, filled-looking: a triangle with a middle line.
    segment(at({-hw * 0.4, hh * 1.1, -depth}), at({0, hh * 1.5, -depth}), color);
    segment(at({0, hh * 1.5, -depth}), at({hw * 0.4, hh * 1.1, -depth}), color);
    segment(at({hw * 0.4, hh * 1.1, -depth}), at({-hw * 0.4, hh * 1.1, -depth}), color);
    segment(at({0, hh * 1.1, -depth}), at({0, hh * 1.5, -depth}), color);
    // A box at the camera.
    const double b = std::max(4.0, hh * 0.25);
    const Vec3 v[8] = {{-b, -b, -b}, {b, -b, -b}, {b, b, -b}, {-b, b, -b}, {-b, -b, b}, {b, -b, b}, {b, b, b}, {-b, b, b}};
    for (int i = 0; i < 4; ++i) {
        segment(at(v[i]), at(v[(i + 1) % 4]), color);
        segment(at(v[i + 4]), at(v[(i + 1) % 4 + 4]), color);
        segment(at(v[i]), at(v[i + 4]), color);
    }

    // The target: a cross, and a line from the camera.
    if (!pose.target.isFinite())
        return;
    const Rgba tc = targetFound ? targetColor : kRigMissingTargetColor;
    const double s = std::max(6.0, b * 1.5);
    segment(pose.target - Vec3{s, 0, 0}, pose.target + Vec3{s, 0, 0}, tc);
    segment(pose.target - Vec3{0, s, 0}, pose.target + Vec3{0, s, 0}, tc);
    segment(pose.target - Vec3{0, 0, s}, pose.target + Vec3{0, 0, s}, tc);
    const Vec3 from = pose.position;
    const Vec3 to = pose.target;
    if (pose.aimed) {
        // Aimed at: dashed, 24 dashes.
        constexpr int kDashes = 24;
        for (int i = 0; i < kDashes; ++i) {
            const double t0 = static_cast<double>(i) / kDashes;
            const double t1 = (i + 0.5) / kDashes;
            segment(from + (to - from) * t0, from + (to - from) * t1, tc);
        }
    } else {
        segment(from, to, tc);
    }
}

} // namespace spatialae::viewport
