#include "Navigation/ViewProjection.h"

#include <cmath>
#include <numbers>

namespace spatialae::viewport {

using math::Vec3;

ViewProjection::ViewProjection(const ViewPose &pose, bool orthographic, double orthoHeight, double widthPx,
                               double heightPx)
    : m_pose(pose), m_orthographic(orthographic), m_orthoHeight(orthoHeight > 0.0 ? orthoHeight : 1.0),
      m_width(widthPx), m_height(heightPx),
      m_tanHalf(std::tan(pose.verticalFovDegrees * 0.5 * std::numbers::pi / 180.0))
{
    m_pose.rotation = m_pose.rotation.normalized();
}

Vec3 ViewProjection::forward() const
{
    return m_pose.rotation.rotate({0, 0, -1});
}

Ray ViewProjection::ray(double x, double y) const
{
    if (!isValid())
        return {m_pose.position, forward()};
    const double aspect = m_width / m_height;
    const double ndcX = 2.0 * x / m_width - 1.0;
    const double ndcY = 1.0 - 2.0 * y / m_height;
    if (m_orthographic) {
        const double halfH = m_orthoHeight * 0.5;
        const Vec3 offset = m_pose.rotation.rotate({ndcX * halfH * aspect, ndcY * halfH, 0.0});
        return {m_pose.position + offset, forward()};
    }
    const Vec3 dir = m_pose.rotation.rotate({ndcX * m_tanHalf * aspect, ndcY * m_tanHalf, -1.0});
    return {m_pose.position, dir.normalized()};
}

std::optional<ScreenPoint> ViewProjection::project(const Vec3 &world) const
{
    if (!isValid())
        return std::nullopt;
    const Vec3 v = m_pose.rotation.conjugated().rotate(world - m_pose.position); // view space, -Z ahead
    const double depth = -v.z;
    const double aspect = m_width / m_height;
    double ndcX = 0.0;
    double ndcY = 0.0;
    if (m_orthographic) {
        const double halfH = m_orthoHeight * 0.5;
        ndcX = v.x / (halfH * aspect);
        ndcY = v.y / halfH;
    } else {
        if (!(depth > 1e-9) || !(m_tanHalf > 0.0))
            return std::nullopt;
        ndcX = v.x / (depth * m_tanHalf * aspect);
        ndcY = v.y / (depth * m_tanHalf);
    }
    const ScreenPoint p{(ndcX + 1.0) * 0.5 * m_width, (1.0 - ndcY) * 0.5 * m_height, depth};
    if (!std::isfinite(p.x) || !std::isfinite(p.y))
        return std::nullopt;
    return p;
}

double ViewProjection::unitsPerPixel(const Vec3 &world) const
{
    if (!isValid())
        return 1.0;
    if (m_orthographic)
        return m_orthoHeight / m_height;
    const double depth = std::max(1e-6, -m_pose.rotation.conjugated().rotate(world - m_pose.position).z);
    return 2.0 * depth * m_tanHalf / m_height;
}

} // namespace spatialae::viewport
