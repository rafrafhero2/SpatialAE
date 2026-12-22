#include "Navigation/OrbitView.h"

#include "Camera/CameraMath.h"
#include "Math/AeCoordinates.h"
#include "Math/Mat4.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spatialae::viewport {

using math::Quat;
using math::Vec3;

namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;
constexpr double kRadToDeg = 180.0 / std::numbers::pi;
// Room around the comp frame so its edge stays visible.
constexpr double kFitMargin = 1.05;

} // namespace

double fitVerticalFovDegrees(const scene::SceneSettings &settings, double zoom, double viewportAspect)
{
    const math::CompFrame frame = settings.compFrame();
    if (!(zoom > 0.0) || !(viewportAspect > 0.0) || !frame.isValid())
        return 30.0;
    const double halfH = std::tan(camera::zoomToVerticalFovDegrees(zoom, frame) * 0.5 * kDegToRad) * kFitMargin;
    const double halfW = std::tan(camera::zoomToHorizontalFovDegrees(zoom, frame) * 0.5 * kDegToRad) * kFitMargin;
    // The comp's width decides when the viewport is narrower than the comp.
    const double half = std::max(halfH, halfW / viewportAspect);
    return std::clamp(2.0 * std::atan(half) * kRadToDeg, 1.0, 170.0);
}

void OrbitView::resetToComp(const scene::SceneSettings &settings, double zoom, double viewportAspect)
{
    m_pivot = {};
    m_rotation = Quat::identity();
    m_distance = std::clamp(zoom > 0.0 ? zoom : 2666.67, kMinDistance, kMaxDistance);
    m_verticalFov = fitVerticalFovDegrees(settings, m_distance, viewportAspect);
}

void OrbitView::orbit(double dxPixels, double dyPixels)
{
    const Quat yaw = Quat::fromAxisAngleDegrees({0, 1, 0}, -dxPixels * kOrbitDegreesPerPixel);
    const Quat pitch = Quat::fromAxisAngleDegrees({1, 0, 0}, -dyPixels * kOrbitDegreesPerPixel);
    m_rotation = (yaw * m_rotation * pitch).normalized();
}

void OrbitView::pan(double dxPixels, double dyPixels, double viewportHeightPixels)
{
    if (!(viewportHeightPixels > 0.0))
        return;
    // World units per pixel at the pivot's depth.
    const double unitsPerPixel =
        2.0 * m_distance * std::tan(m_verticalFov * 0.5 * kDegToRad) / viewportHeightPixels;
    const Vec3 right = m_rotation.rotate({1, 0, 0});
    const Vec3 up = m_rotation.rotate({0, 1, 0});
    m_pivot = m_pivot - right * (dxPixels * unitsPerPixel) + up * (dyPixels * unitsPerPixel);
}

void OrbitView::dolly(double steps)
{
    m_distance = std::clamp(m_distance * std::pow(0.85, steps), kMinDistance, kMaxDistance);
}

void OrbitView::frame(const Vec3 &min, const Vec3 &max, double viewportAspect)
{
    const Vec3 centre = (min + max) * 0.5;
    const double radius = std::max(1.0, (max - min).length() * 0.5);
    const double halfV = m_verticalFov * 0.5 * kDegToRad;
    const double aspect = std::max(viewportAspect, 1e-3);
    const double halfH = std::atan(std::tan(halfV) * aspect);
    // Orthographic: the view must be 2 * radius across in both directions.
    const double fit = m_orthographic ? radius * std::max(1.0, 1.0 / aspect) / std::tan(halfV)
                                      : radius / std::sin(std::min(halfV, halfH));
    m_pivot = centre;
    m_distance = std::clamp(fit * kFitMargin, kMinDistance, kMaxDistance);
}

void OrbitView::setPose(const ViewPose &pose, double pivotDistance)
{
    m_rotation = pose.rotation.normalized();
    m_distance = std::clamp(pivotDistance, kMinDistance, kMaxDistance);
    m_pivot = pose.position + m_rotation.rotate({0, 0, -1}) * m_distance;
    m_verticalFov = pose.verticalFovDegrees;
}

void OrbitView::setRotation(const Quat &rotation)
{
    m_rotation = rotation.normalized();
}

Quat presetRotation(ViewPreset preset)
{
    // The view looks down its local -Z, which is AE +Z for the identity
    // (AE's Front view; docs/coordinate-systems.md).
    switch (preset) {
    case ViewPreset::Front:
        return Quat::identity();
    case ViewPreset::Back:
        return Quat::fromAxisAngleDegrees({0, 1, 0}, 180.0);
    case ViewPreset::Left: // from AE -X, looking along AE +X
        return Quat::fromAxisAngleDegrees({0, 1, 0}, -90.0);
    case ViewPreset::Right:
        return Quat::fromAxisAngleDegrees({0, 1, 0}, 90.0);
    case ViewPreset::Top: // from above (AE -Y), AE +Z towards the top of the screen
        return Quat::fromAxisAngleDegrees({1, 0, 0}, -90.0);
    case ViewPreset::Bottom:
        return Quat::fromAxisAngleDegrees({1, 0, 0}, 90.0);
    }
    return Quat::identity();
}

std::array<ScreenAxis, 3> aeAxesOnScreen(const Quat &viewRotation)
{
    const Quat toView = viewRotation.normalized().conjugated();
    const std::array<Vec3, 3> ae{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
    const char labels[3] = {'X', 'Y', 'Z'};
    std::array<ScreenAxis, 3> out;
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 v = toView.rotate(math::aeAxesToSpatial(ae[i])); // view space: +Y up, +Z to the viewer
        out[i] = {labels[i], v.x, -v.y, v.z};
    }
    return out;
}

void OrbitView::setVerticalFov(double degrees)
{
    m_verticalFov = std::clamp(degrees, 1.0, 170.0);
}

double OrbitView::orthoHeight() const
{
    return 2.0 * m_distance * std::tan(m_verticalFov * 0.5 * kDegToRad);
}

ViewPose OrbitView::pose() const
{
    const double back = m_orthographic ? kOrthoBackoff : m_distance;
    return {m_pivot + m_rotation.rotate({0, 0, 1}) * back, m_rotation, m_verticalFov};
}

std::optional<ViewPose> cameraViewPose(const scene::SceneData &scene, scene::ObjectId camera, double viewportAspect)
{
    const scene::SceneObject *o = scene.object(camera);
    const auto *data = o ? std::get_if<scene::CameraData>(&o->data) : nullptr;
    const auto world = scene.worldMatrix(camera);
    if (!data || !world || !world->isFinite())
        return std::nullopt;
    // Orthonormal frame from the matrix: view direction (-Z) first, then up.
    const Vec3 back = world->column3(2).normalized();
    Vec3 up = world->column3(1);
    up = (up - back * up.dot(back)).normalized();
    const Vec3 right = up.cross(back);
    if (back == Vec3{} || up == Vec3{} || !right.isFinite())
        return std::nullopt;
    ViewPose pose;
    pose.position = world->translationPart();
    pose.rotation = Quat::fromRotationColumns(right, up, back);
    pose.verticalFovDegrees = fitVerticalFovDegrees(scene.settings(), data->zoom, viewportAspect);
    return pose;
}

} // namespace spatialae::viewport
