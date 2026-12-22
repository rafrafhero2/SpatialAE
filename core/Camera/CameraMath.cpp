#include "Camera/CameraMath.h"

#include <cmath>
#include <numbers>

namespace spatialae::camera {

namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;

bool validZoom(double zoom)
{
    return std::isfinite(zoom) && zoom > 0.0;
}

double fovFromExtent(double extent, double zoom)
{
    return 2.0 * std::atan(extent / (2.0 * zoom)) / kDegToRad;
}

double zoomFromExtent(double extent, double fovDegrees)
{
    return extent / (2.0 * std::tan(fovDegrees * kDegToRad * 0.5));
}

} // namespace

double zoomToVerticalFovDegrees(double zoom, const CompFrame &comp)
{
    return fovFromExtent(comp.height, zoom);
}

double zoomToHorizontalFovDegrees(double zoom, const CompFrame &comp)
{
    return fovFromExtent(comp.squareWidth(), zoom);
}

double verticalFovDegreesToZoom(double fovDegrees, const CompFrame &comp)
{
    return zoomFromExtent(comp.height, fovDegrees);
}

double horizontalFovDegreesToZoom(double fovDegrees, const CompFrame &comp)
{
    return zoomFromExtent(comp.squareWidth(), fovDegrees);
}

double displayAspect(const CompFrame &comp)
{
    return comp.squareWidth() / comp.height;
}

CompProjection projectToComp(const Mat4 &cameraWorld, double zoom, const CompFrame &comp, const Vec3 &worldPoint)
{
    CompProjection out;
    Mat4 view;
    if (!comp.isValid() || !validZoom(zoom) || !cameraWorld.invertAffine(view))
        return out;
    const Vec3 local = view.mapPoint(worldPoint);
    out.depth = -local.z;
    if (!(out.depth > 0.0))
        return out;
    out.x = comp.width * 0.5 + zoom * local.x / out.depth / comp.pixelAspect;
    out.y = comp.height * 0.5 - zoom * local.y / out.depth;
    out.inFront = std::isfinite(out.x) && std::isfinite(out.y);
    return out;
}

Ray compPixelRay(const Mat4 &cameraWorld, double zoom, const CompFrame &comp, double compX, double compY)
{
    Ray ray;
    ray.origin = cameraWorld.translationPart();
    Mat4 unused;
    if (!comp.isValid() || !validZoom(zoom) || !cameraWorld.invertAffine(unused) || !std::isfinite(compX) ||
        !std::isfinite(compY))
        return ray;
    // Camera-local direction at depth 1.
    const Vec3 local{(compX - comp.width * 0.5) * comp.pixelAspect / zoom, -(compY - comp.height * 0.5) / zoom,
                     -1.0};
    // The ray must pass through cameraWorld * (local * t), so map a point and
    // subtract the origin (also correct for a scaled camera matrix).
    ray.direction = (cameraWorld.mapPoint(local) - ray.origin).normalized();
    return ray;
}

Mat4 perspectiveProjection(double zoom, const CompFrame &comp, double nearPlane, double farPlane)
{
    if (!comp.isValid() || !validZoom(zoom) || !std::isfinite(nearPlane) || !std::isfinite(farPlane) ||
        !(nearPlane > 0.0) || !(farPlane > nearPlane))
        return Mat4::identity();
    Mat4 p;
    p.m.fill(0.0);
    p(0, 0) = 2.0 * zoom / comp.squareWidth();
    p(1, 1) = 2.0 * zoom / comp.height;
    p(2, 2) = (farPlane + nearPlane) / (nearPlane - farPlane);
    p(2, 3) = 2.0 * farPlane * nearPlane / (nearPlane - farPlane);
    p(3, 2) = -1.0;
    return p;
}

} // namespace spatialae::camera
