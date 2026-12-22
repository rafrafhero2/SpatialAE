#pragma once

// How the viewport camera maps world points to screen pixels and back.
//
// One place for the projection, so picking, box selection, gizmos and
// overlays agree with each other. The Qt Quick 3D camera is set up from the
// same values (ViewportController), so this also matches what is drawn:
// perspective with a vertical field of view, or orthographic with a fixed
// view height in world units.
//
// Screen pixels: x right, y down, (0, 0) at the viewport's top-left.

#include "Math/Vec3.h"
#include "Navigation/OrbitView.h"

#include <optional>

namespace spatialae::viewport {

struct Ray
{
    math::Vec3 origin;
    math::Vec3 direction; // need not be normalized
};

struct ScreenPoint
{
    double x = 0.0;
    double y = 0.0;
    double depth = 0.0; // distance in front of the camera, along its view direction
};

class ViewProjection
{
public:
    ViewProjection() = default;
    // `orthoHeight`: world units across the viewport height (orthographic only).
    ViewProjection(const ViewPose &pose, bool orthographic, double orthoHeight, double widthPx, double heightPx);

    [[nodiscard]] bool isValid() const { return m_width > 0.0 && m_height > 0.0; }
    [[nodiscard]] bool orthographic() const { return m_orthographic; }
    [[nodiscard]] double width() const { return m_width; }
    [[nodiscard]] double height() const { return m_height; }
    [[nodiscard]] const ViewPose &pose() const { return m_pose; }
    [[nodiscard]] math::Vec3 forward() const;

    // The world ray through a pixel: from the eye (perspective) or from the
    // view plane (orthographic), along the view direction. Normalized.
    [[nodiscard]] Ray ray(double x, double y) const;
    // Empty when the point is behind the camera (perspective).
    [[nodiscard]] std::optional<ScreenPoint> project(const math::Vec3 &world) const;
    // World units one pixel covers at `world`'s depth.
    [[nodiscard]] double unitsPerPixel(const math::Vec3 &world) const;

private:
    ViewPose m_pose;
    bool m_orthographic = false;
    double m_orthoHeight = 1.0;
    double m_width = 0.0;
    double m_height = 0.0;
    double m_tanHalf = 0.0; // tan(vertical fov / 2)
};

} // namespace spatialae::viewport
