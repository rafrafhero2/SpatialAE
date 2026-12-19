#pragma once

// Click selection in the viewport: which drawn object a view ray hits.
//
// Uses the same shapes the viewport draws (viewport/Scene/SceneDrawing.h),
// in world space, so what you click is what you see, sheared layers
// included. Layer quads are hit by area; line shapes (cameras, nulls,
// lights) within an angular tolerance of the ray.

#include "Scene/SceneData.h"
#include "Scene/SceneDrawing.h"

namespace raf3d::viewport {

struct Ray
{
    math::Vec3 origin;
    math::Vec3 direction; // need not be normalized
};

struct PickHit
{
    scene::ObjectId id;   // invalid: nothing hit
    double distance = 0.0; // along the ray, world units
};

// `lineTolerance`: how far a line may be from the ray, as a fraction of its
// distance from the ray origin (0.01 ~ 0.6 degrees).
PickHit pickObject(const scene::SceneData &scene, const Ray &ray, const DrawOptions &options = {},
                   double lineTolerance = 0.012);

// Distance along `ray` where it crosses the segment closest to it, and that
// closest distance. Exposed for tests.
struct SegmentDistance
{
    double alongRay = 0.0;
    double gap = 0.0;
};
SegmentDistance raySegmentDistance(const Ray &ray, const math::Vec3 &a, const math::Vec3 &b);

} // namespace raf3d::viewport
