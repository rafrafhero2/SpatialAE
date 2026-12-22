#pragma once

// The transform gizmo: move, rotate and scale handles drawn around the
// active object, hit-tested and dragged in screen space.
//
// Everything here is plain math on a ViewProjection, so it is unit-tested
// without a renderer. The gizmo is drawn as screen-space polylines (always
// on top, constant size in pixels); a drag turns pointer positions into a
// world-space change (translation, rotation about a world axis, or scale
// factors along the object's own axes). What that change means for After
// Effects is decided elsewhere (sync/AeTransformEdits).
//
// Axes are After Effects' axes: X right, Y down, Z away from the default
// camera, drawn red, green and blue, as in AE.

#include "Math/Vec3.h"
#include "Navigation/ViewProjection.h"

#include <array>
#include <optional>
#include <vector>

namespace spatialae::viewport {

enum class GizmoTool { Move, Rotate, Scale };

enum class GizmoPart {
    None,
    AxisX,   // move along / rotate about / scale along one axis
    AxisY,
    AxisZ,
    PlaneXY, // move in a plane (Move only)
    PlaneYZ,
    PlaneZX,
    Center,  // Move: in the view plane; Scale: all axes together
};

struct GizmoFrame
{
    math::Vec3 origin; // world position of the anchor point
    // World directions of the object's AE X, Y and Z (unit length): AE's
    // world axes in World mode, the object's own in Local mode.
    std::array<math::Vec3, 3> axes{math::Vec3{1, 0, 0}, math::Vec3{0, -1, 0}, math::Vec3{0, 0, -1}};
    // Axes that may be used (2D layers: X and Y move and scale, Z rotation).
    std::array<bool, 3> moveAxes{true, true, true};
    std::array<bool, 3> rotateAxes{true, true, true};
    std::array<bool, 3> scaleAxes{true, true, true};
};

// After Effects' world axes in SpatialAe world space.
GizmoFrame worldGizmoFrame(const math::Vec3 &origin);

// One drawn piece of the gizmo, in screen pixels.
struct GizmoStroke
{
    GizmoPart part = GizmoPart::None;
    int axis = -1;          // 0..2 for X/Y/Z colors, -1 neutral
    bool filled = false;    // a closed polygon to fill (arrow heads, plane and centre handles)
    bool behind = false;    // the far half of a rotation ring: drawn faint, never hit
    std::vector<double> points; // x0, y0, x1, y1, ...
};

struct GizmoSizes
{
    double axisLength = 86.0;   // pixels
    double arrowLength = 14.0;
    double arrowWidth = 5.5;
    double planeNear = 18.0;
    double planeFar = 34.0;
    double centerHalf = 6.0;
    double ringRadius = 78.0;
    double scaleBoxHalf = 5.0;
    double hitTolerance = 7.0;
};

std::vector<GizmoStroke> gizmoStrokes(GizmoTool tool, const GizmoFrame &frame, const ViewProjection &view,
                                      const GizmoSizes &sizes = {});

// The handle under a pixel; None when nothing is close enough.
GizmoPart gizmoHit(const std::vector<GizmoStroke> &strokes, double x, double y, const GizmoSizes &sizes = {});

// --- Dragging ----------------------------------------------------------------------

struct GizmoDrag
{
    GizmoTool tool = GizmoTool::Move;
    GizmoPart part = GizmoPart::None;
    GizmoFrame frame;
    double startX = 0.0;
    double startY = 0.0;
    math::Vec3 startHit;      // where the pointer met the constraint (move, rotate)
    double startParameter = 0.0; // along the axis (axis move)
    bool tangentRotation = false; // ring seen edge-on: angle from drag along the ring's tangent
    double tangentX = 0.0;        // screen direction of a positive rotation (unit)
    double tangentY = 0.0;
    double axisScreenX = 0.0;     // scale: the axis on screen, pixels per world unit of handle length
    double axisScreenY = 0.0;
    double axisScreenLength = 0.0;
};

std::optional<GizmoDrag> beginGizmoDrag(GizmoTool tool, GizmoPart part, const GizmoFrame &frame,
                                        const ViewProjection &view, double x, double y,
                                        const GizmoSizes &sizes = {});

struct GizmoDelta
{
    math::Vec3 translation;      // world units (Move)
    math::Vec3 rotationAxis;     // world, unit length (Rotate)
    double degrees = 0.0;        // right-handed about rotationAxis
    math::Vec3 scale{1.0, 1.0, 1.0}; // factors along the object's AE X, Y, Z (Scale)
};

struct GizmoSnap
{
    bool enabled = false;
    double distance = 10.0; // world units along each gizmo axis
    double degrees = 15.0;
    double scale = 0.1;     // factor step
};

GizmoDelta gizmoDragDelta(const GizmoDrag &drag, const ViewProjection &view, double x, double y,
                          const GizmoSnap &snap = {});

// Helpers, exposed for tests.
// Parameter along the line (origin + t * dir, dir unit) closest to the ray;
// empty when they are (nearly) parallel.
std::optional<double> closestLineParameter(const Ray &ray, const math::Vec3 &origin, const math::Vec3 &dir);
std::optional<math::Vec3> rayPlane(const Ray &ray, const math::Vec3 &point, const math::Vec3 &normal);
// Signed angle in degrees from `from` to `to` about `axis` (right-handed).
double signedAngleDegrees(const math::Vec3 &from, const math::Vec3 &to, const math::Vec3 &axis);

} // namespace spatialae::viewport
