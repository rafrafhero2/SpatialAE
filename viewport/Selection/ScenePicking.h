#pragma once

// Click selection in the viewport: which drawn object a view ray hits.
//
// Uses the same shapes the viewport draws (viewport/Scene/SceneDrawing.h),
// in world space, so what you click is what you see, sheared layers
// included. Layer quads are hit by area; line shapes (cameras, nulls,
// lights) within an angular tolerance of the ray.

#include "Scene/SceneData.h"
#include "Navigation/ViewProjection.h"
#include "Scene/SceneDrawing.h"

namespace spatialae::viewport {

struct PickHit
{
    scene::ObjectId id;   // invalid: nothing hit
    double distance = 0.0; // along the ray, world units
};

// `lineTolerance`: how far a line may be from the ray, as a fraction of its
// distance from the ray origin (0.01 ~ 0.6 degrees).
PickHit pickObject(const scene::SceneData &scene, const Ray &ray, const DrawOptions &options = {},
                   double lineTolerance = 0.012);

// The same, for a pixel of the view: lines count as hit within
// `tolerancePixels` on screen, in perspective and orthographic views alike.
PickHit pickObjectAt(const scene::SceneData &scene, const ViewProjection &view, double x, double y,
                     const DrawOptions &options = {}, double tolerancePixels = 6.0);

// Box selection: the drawn objects whose lines, outline or anchor point
// touch the screen rectangle (any corner order), in depth-first order.
QList<scene::ObjectId> objectsInRect(const scene::SceneData &scene, const ViewProjection &view, double x0, double y0,
                                     double x1, double y1, const DrawOptions &options = {});

// Distance along `ray` where it crosses the segment closest to it, and that
// closest distance. Exposed for tests.
struct SegmentDistance
{
    double alongRay = 0.0;
    double gap = 0.0;
};
SegmentDistance raySegmentDistance(const Ray &ray, const math::Vec3 &a, const math::Vec3 &b);

} // namespace spatialae::viewport
