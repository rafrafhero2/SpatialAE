#pragma once

#include "Math/AeCoordinates.h"
#include "Math/Mat4.h"
#include "Math/Vec3.h"

namespace spatialae::camera {

// After Effects camera optics in SpatialAe space. See docs/coordinate-systems.md.
//
// A camera's SpatialAe world matrix (from math::aeTransformToSpatial or
// math::aeWorldMatrixToSpatial with AeObjectSpace::CameraOrLight) uses the Qt
// Quick 3D convention directly: the camera looks down its local -Z with +Y up.
//
// Zoom is AE's Camera Options > Zoom: the distance, in square pixels, at
// which one square pixel of depth-plane equals one square pixel of image.
// Measured projection (AE 26.3, 1e-7 px in 1.0, 0.9091 and 1.3333 PAR comps):
//
//     comp_x = W/2 + zoom * x / depth / PAR
//     comp_y = H/2 - zoom * y / depth
//
// with (x, y, -depth) the point in camera-local SpatialAe coordinates.

using math::CompFrame;
using math::Mat4;
using math::Vec3;

// Field of view across the comp height: 2 * atan(H / (2 * zoom)).
// This is the value for Qt Quick 3D's PerspectiveCamera.fieldOfView
// (default fieldOfViewOrientation = Vertical).
double zoomToVerticalFovDegrees(double zoom, const CompFrame &comp);
// Field of view across the comp width in square pixels: 2 * atan(W * PAR / (2 * zoom)).
double zoomToHorizontalFovDegrees(double zoom, const CompFrame &comp);
double verticalFovDegreesToZoom(double fovDegrees, const CompFrame &comp);
double horizontalFovDegreesToZoom(double fovDegrees, const CompFrame &comp);

// Width / height of the comp as displayed: W * PAR / H. The viewport must use
// this aspect to match AE's camera view.
double displayAspect(const CompFrame &comp);

struct CompProjection
{
    double x = 0.0;     // comp pixels
    double y = 0.0;     // comp pixels
    double depth = 0.0; // distance in front of the camera along its view axis
    // False when the point is on or behind the camera plane (depth <= 0); x
    // and y are then not meaningful.
    bool inFront = false;
};

// Projects a SpatialAe world point to AE comp pixels through a camera. Returns
// inFront = false also for a singular camera matrix.
CompProjection projectToComp(const Mat4 &cameraWorld, double zoom, const CompFrame &comp, const Vec3 &worldPoint);

struct Ray
{
    Vec3 origin;
    Vec3 direction; // unit length
};

// The SpatialAe world ray through a comp pixel (inverse of projectToComp).
// Returns a zero direction for a singular camera matrix or invalid input.
Ray compPixelRay(const Mat4 &cameraWorld, double zoom, const CompFrame &comp, double compX, double compY);

// OpenGL-style projection matrix (clip z in [-1, 1]) for camera-local SpatialAe
// coordinates, consistent with projectToComp: NDC (-1, -1) is the comp's
// bottom-left corner, (1, 1) its top-right. Requires 0 < nearPlane < farPlane.
// Returns identity for invalid input.
Mat4 perspectiveProjection(double zoom, const CompFrame &comp, double nearPlane, double farPlane);

} // namespace spatialae::camera
