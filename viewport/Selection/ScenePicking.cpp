#include "Selection/ScenePicking.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spatialae::viewport {

using math::Mat4;
using math::Vec3;
using namespace spatialae::scene;

SegmentDistance raySegmentDistance(const Ray &ray, const Vec3 &a, const Vec3 &b)
{
    const Vec3 d = ray.direction.normalized();
    const Vec3 e = b - a;
    const Vec3 w = ray.origin - a;
    const double ee = e.dot(e);
    const double de = d.dot(e);
    const double dw = d.dot(w);
    const double ew = e.dot(w);
    const double denom = ee - de * de; // |e|^2 (1 - cos^2)
    double s = 0.0;                    // segment parameter in [0, 1]
    if (ee > 0.0 && denom > 1e-12 * ee)
        s = std::clamp((ew - de * dw) / denom, 0.0, 1.0);
    else if (ee > 0.0)
        s = std::clamp(ew / ee, 0.0, 1.0);
    const Vec3 p = a + e * s;
    const double t = std::max(0.0, (p - ray.origin).dot(d));
    const Vec3 q = ray.origin + d * t;
    return {t, (p - q).length()};
}

namespace {

// Ray against a planar quad given by its world-space corners (an affine
// image of a rectangle, so a parallelogram). Returns the distance or -1.
double rayQuad(const Ray &ray, const Vec3 q[4])
{
    const Vec3 d = ray.direction.normalized();
    const Vec3 u = q[1] - q[0];
    const Vec3 v = q[3] - q[0];
    const Vec3 n = u.cross(v);
    const double denom = n.dot(d);
    if (std::abs(denom) < 1e-12 * n.length())
        return -1.0;
    const double t = n.dot(q[0] - ray.origin) / denom;
    if (t < 0.0)
        return -1.0;
    const Vec3 p = ray.origin + d * t - q[0];
    // Solve p = a u + b v in the quad's plane.
    const double uu = u.dot(u), uv = u.dot(v), vv = v.dot(v);
    const double pu = p.dot(u), pv = p.dot(v);
    const double det = uu * vv - uv * uv;
    if (det <= 0.0)
        return -1.0;
    const double a = (pu * vv - pv * uv) / det;
    const double b = (pv * uu - pu * uv) / det;
    return (a >= 0.0 && a <= 1.0 && b >= 0.0 && b <= 1.0) ? t : -1.0;
}


template<typename ToleranceAt>
PickHit pickWith(const SceneData &scene, const Ray &ray, const DrawOptions &options, ToleranceAt toleranceAt)
{
    PickHit best;
    double bestScore = std::numeric_limits<double>::infinity();
    if (!ray.origin.isFinite() || !ray.direction.isFinite() || ray.direction.length() == 0.0)
        return best;

    for (const ObjectId id : scene.depthFirstOrder()) {
        const SceneObject *o = scene.object(id);
        if (!o)
            continue;
        const ObjectShape shape = objectShape(scene, *o, options);
        const auto world = scene.worldMatrix(id);
        if (!world || !world->isFinite())
            continue;

        // Lines win over a quad behind them at the same spot: they are
        // thin and hard to hit, so they score by distance alone, quads too,
        // and the nearest wins.
        if (shape.hasQuad) {
            Vec3 q[4];
            for (int i = 0; i < 4; ++i)
                q[i] = world->mapPoint(shape.quad[i]);
            const double t = rayQuad(ray, q);
            if (t >= 0.0 && t < bestScore) {
                bestScore = t;
                best = {id, t};
            }
        }
        const auto testSegments = [&](const std::vector<Vec3> &points, bool local) {
            for (size_t i = 0; i + 1 < points.size(); i += 2) {
                const Vec3 a = local ? world->mapPoint(points[i]) : points[i];
                const Vec3 b = local ? world->mapPoint(points[i + 1]) : points[i + 1];
                const SegmentDistance sd = raySegmentDistance(ray, a, b);
                if (sd.alongRay <= 0.0 || sd.gap > toleranceAt(sd.alongRay))
                    continue;
                if (sd.alongRay < bestScore) {
                    bestScore = sd.alongRay;
                    best = {id, sd.alongRay};
                }
            }
        };
        if (!shape.hasQuad) // a quad's outline is inside its area already
            testSegments(shape.segments, true);
        testSegments(shape.worldSegments, false);
    }
    return best;
}

// Liang-Barsky: does the segment a-b touch the rectangle?
bool segmentTouchesRect(double ax, double ay, double bx, double by, double x0, double y0, double x1, double y1)
{
    double t0 = 0.0;
    double t1 = 1.0;
    const double dx = bx - ax;
    const double dy = by - ay;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {ax - x0, x1 - ax, ay - y0, y1 - ay};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] < 0.0)
                return false;
            continue;
        }
        const double r = q[i] / p[i];
        if (p[i] < 0.0)
            t0 = std::max(t0, r);
        else
            t1 = std::min(t1, r);
        if (t0 > t1)
            return false;
    }
    return true;
}

} // namespace

PickHit pickObject(const SceneData &scene, const Ray &ray, const DrawOptions &options, double lineTolerance)
{
    return pickWith(scene, ray, options, [lineTolerance](double along) { return lineTolerance * along; });
}

PickHit pickObjectAt(const SceneData &scene, const ViewProjection &view, double x, double y,
                     const DrawOptions &options, double tolerancePixels)
{
    const Ray ray = view.ray(x, y);
    return pickWith(scene, ray, options, [&](double along) {
        return tolerancePixels * view.unitsPerPixel(ray.origin + ray.direction.normalized() * along);
    });
}

QList<ObjectId> objectsInRect(const SceneData &scene, const ViewProjection &view, double x0, double y0, double x1,
                              double y1, const DrawOptions &options)
{
    if (x0 > x1)
        std::swap(x0, x1);
    if (y0 > y1)
        std::swap(y0, y1);
    QList<ObjectId> out;
    for (const ObjectId id : scene.depthFirstOrder()) {
        const SceneObject *o = scene.object(id);
        if (!o)
            continue;
        const ObjectShape shape = objectShape(scene, *o, options);
        const auto world = scene.worldMatrix(id);
        if (!world || !world->isFinite() || (shape.segments.empty() && !shape.hasQuad))
            continue;
        bool hit = false;
        // The anchor point counts too (a null's origin, a layer's anchor).
        if (const auto a = view.project(world->mapPoint(o->transform.pivot)))
            hit = a->x >= x0 && a->x <= x1 && a->y >= y0 && a->y <= y1;
        for (size_t i = 0; !hit && i + 1 < shape.segments.size(); i += 2) {
            const auto a = view.project(world->mapPoint(shape.segments[i]));
            const auto b = view.project(world->mapPoint(shape.segments[i + 1]));
            if (a && b)
                hit = segmentTouchesRect(a->x, a->y, b->x, b->y, x0, y0, x1, y1);
        }
        if (hit)
            out.append(id);
    }
    return out;
}

} // namespace spatialae::viewport
