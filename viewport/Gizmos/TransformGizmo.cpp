#include "Gizmos/TransformGizmo.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spatialae::viewport {

using math::Vec3;

namespace {

constexpr double kRadToDeg = 180.0 / std::numbers::pi;
constexpr int kRingSegments = 72;
// An axis shorter than this fraction of its full length on screen points
// (nearly) at the viewer: it is hidden, since dragging it is unstable.
constexpr double kMinAxisFraction = 0.18;
// A plane handle or ring seen at less than this |cos| is edge-on.
constexpr double kEdgeOn = 0.2;
constexpr double kTangentDegreesPerPixel = 0.5;
constexpr double kUniformScalePixels = 120.0;

GizmoPart axisPart(int i)
{
    return i == 0 ? GizmoPart::AxisX : i == 1 ? GizmoPart::AxisY : GizmoPart::AxisZ;
}

int axisOf(GizmoPart p)
{
    switch (p) {
    case GizmoPart::AxisX: return 0;
    case GizmoPart::AxisY: return 1;
    case GizmoPart::AxisZ: return 2;
    default: return -1;
    }
}

// The two axes spanning a plane part, and the axis it is named after (its normal).
bool planeAxes(GizmoPart p, int *a, int *b, int *n)
{
    switch (p) {
    case GizmoPart::PlaneXY: *a = 0; *b = 1; *n = 2; return true;
    case GizmoPart::PlaneYZ: *a = 1; *b = 2; *n = 0; return true;
    case GizmoPart::PlaneZX: *a = 2; *b = 0; *n = 1; return true;
    default: return false;
    }
}

// Direction from a point towards the viewer.
Vec3 towardViewer(const ViewProjection &view, const Vec3 &at)
{
    if (view.orthographic())
        return -view.forward();
    const Vec3 d = view.pose().position - at;
    return d.length() > 0.0 ? d.normalized() : -view.forward();
}

double snapTo(double v, double step)
{
    return step > 0.0 ? std::round(v / step) * step : v;
}

void addPoint(GizmoStroke &s, const ScreenPoint &p)
{
    s.points.push_back(p.x);
    s.points.push_back(p.y);
}

GizmoStroke screenSquare(GizmoPart part, int axis, double cx, double cy, double half)
{
    GizmoStroke s;
    s.part = part;
    s.axis = axis;
    s.filled = true;
    s.points = {cx - half, cy - half, cx + half, cy - half, cx + half, cy + half, cx - half, cy + half};
    return s;
}

double pointSegmentDistance(double px, double py, double ax, double ay, double bx, double by)
{
    const double dx = bx - ax;
    const double dy = by - ay;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0.0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

bool insidePolygon(const std::vector<double> &pts, double x, double y)
{
    bool in = false;
    const size_t n = pts.size() / 2;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const double xi = pts[2 * i], yi = pts[2 * i + 1];
        const double xj = pts[2 * j], yj = pts[2 * j + 1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi)
            in = !in;
    }
    return in;
}

} // namespace

GizmoFrame worldGizmoFrame(const Vec3 &origin)
{
    GizmoFrame f;
    f.origin = origin;
    return f;
}

std::optional<double> closestLineParameter(const Ray &ray, const Vec3 &origin, const Vec3 &dir)
{
    const Vec3 d1 = ray.direction.normalized();
    const Vec3 d2 = dir.normalized();
    const Vec3 w = ray.origin - origin;
    const double b = d1.dot(d2);
    const double denom = 1.0 - b * b;
    if (denom < 1e-6)
        return std::nullopt;
    return (d2.dot(w) - b * d1.dot(w)) / denom;
}

std::optional<Vec3> rayPlane(const Ray &ray, const Vec3 &point, const Vec3 &normal)
{
    const Vec3 d = ray.direction.normalized();
    const double denom = normal.dot(d);
    if (std::abs(denom) < 1e-9)
        return std::nullopt;
    const double t = normal.dot(point - ray.origin) / denom;
    if (t < 0.0)
        return std::nullopt;
    return ray.origin + d * t;
}

double signedAngleDegrees(const Vec3 &from, const Vec3 &to, const Vec3 &axis)
{
    const Vec3 n = axis.normalized();
    const Vec3 f = from - n * from.dot(n);
    const Vec3 t = to - n * to.dot(n);
    if (f.length() == 0.0 || t.length() == 0.0)
        return 0.0;
    return std::atan2(n.dot(f.cross(t)), f.dot(t)) * kRadToDeg;
}

std::vector<GizmoStroke> gizmoStrokes(GizmoTool tool, const GizmoFrame &frame, const ViewProjection &view,
                                      const GizmoSizes &sizes)
{
    std::vector<GizmoStroke> out;
    const auto o = view.project(frame.origin);
    if (!o)
        return out;
    const double upp = view.unitsPerPixel(frame.origin);
    const Vec3 toward = towardViewer(view, frame.origin);

    // Screen end of an axis, empty when it points at the viewer.
    const auto axisEnd = [&](int i, double lengthPx) -> std::optional<ScreenPoint> {
        const auto e = view.project(frame.origin + frame.axes[i] * (lengthPx * upp));
        if (!e || std::hypot(e->x - o->x, e->y - o->y) < kMinAxisFraction * lengthPx)
            return std::nullopt;
        return e;
    };

    if (tool == GizmoTool::Move || tool == GizmoTool::Scale) {
        const auto &enabled = tool == GizmoTool::Move ? frame.moveAxes : frame.scaleAxes;
        if (tool == GizmoTool::Move) {
            // Plane handles first, so axes draw over them.
            for (const GizmoPart part : {GizmoPart::PlaneXY, GizmoPart::PlaneYZ, GizmoPart::PlaneZX}) {
                int a = 0, b = 0, n = 0;
                planeAxes(part, &a, &b, &n);
                if (!enabled[a] || !enabled[b])
                    continue;
                if (std::abs(frame.axes[a].cross(frame.axes[b]).normalized().dot(toward)) < kEdgeOn)
                    continue;
                GizmoStroke s;
                s.part = part;
                s.axis = n;
                s.filled = true;
                const double near = sizes.planeNear * upp;
                const double far = sizes.planeFar * upp;
                bool ok = true;
                for (const auto &[u, v] : {std::pair{near, near}, {far, near}, {far, far}, {near, far}}) {
                    const auto p = view.project(frame.origin + frame.axes[a] * u + frame.axes[b] * v);
                    if (!p) {
                        ok = false;
                        break;
                    }
                    addPoint(s, *p);
                }
                if (ok)
                    out.push_back(std::move(s));
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (!enabled[i])
                continue;
            const auto e = axisEnd(i, sizes.axisLength);
            if (!e)
                continue;
            GizmoStroke line;
            line.part = axisPart(i);
            line.axis = i;
            addPoint(line, *o);
            addPoint(line, *e);
            out.push_back(std::move(line));
            const double len = std::hypot(e->x - o->x, e->y - o->y);
            const double dx = (e->x - o->x) / len;
            const double dy = (e->y - o->y) / len;
            if (tool == GizmoTool::Move) {
                GizmoStroke head;
                head.part = axisPart(i);
                head.axis = i;
                head.filled = true;
                head.points = {e->x + dx * sizes.arrowLength, e->y + dy * sizes.arrowLength,
                               e->x - dy * sizes.arrowWidth,  e->y + dx * sizes.arrowWidth,
                               e->x + dy * sizes.arrowWidth,  e->y - dx * sizes.arrowWidth};
                out.push_back(std::move(head));
            } else {
                out.push_back(screenSquare(axisPart(i), i, e->x, e->y, sizes.scaleBoxHalf));
            }
        }
        const bool anyEnabled = enabled[0] || enabled[1] || enabled[2];
        if (anyEnabled)
            out.push_back(screenSquare(GizmoPart::Center, -1, o->x, o->y, sizes.centerHalf));
        return out;
    }

    // Rotate: a ring about each axis; its far half is drawn faint and not hit.
    for (int i = 0; i < 3; ++i) {
        if (!frame.rotateAxes[i])
            continue;
        const Vec3 u = frame.axes[(i + 1) % 3];
        const Vec3 v = frame.axes[(i + 2) % 3];
        const double r = sizes.ringRadius * upp;
        GizmoStroke run;
        bool runBehind = false;
        const auto flush = [&]() {
            if (run.points.size() >= 4)
                out.push_back(run);
            run.points.clear();
        };
        for (int k = 0; k <= kRingSegments; ++k) {
            const double a = 2.0 * std::numbers::pi * k / kRingSegments;
            const Vec3 offset = u * (std::cos(a) * r) + v * (std::sin(a) * r);
            const auto p = view.project(frame.origin + offset);
            if (!p) {
                flush();
                continue;
            }
            const bool behind = offset.dot(toward) < -1e-9 * r;
            if (!run.points.empty() && behind != runBehind) {
                // Keep the runs joined: the switch point ends one and starts the next.
                const double lx = run.points[run.points.size() - 2];
                const double ly = run.points.back();
                flush();
                run.points = {lx, ly};
            }
            run.part = axisPart(i);
            run.axis = i;
            run.behind = behind;
            runBehind = behind;
            addPoint(run, *p);
        }
        flush();
    }
    return out;
}

GizmoPart gizmoHit(const std::vector<GizmoStroke> &strokes, double x, double y, const GizmoSizes &sizes)
{
    GizmoPart best = GizmoPart::None;
    double bestDistance = sizes.hitTolerance;
    for (const GizmoStroke &s : strokes) {
        if (s.behind || s.points.size() < 4)
            continue;
        double d = std::numeric_limits<double>::infinity();
        if (s.filled && insidePolygon(s.points, x, y))
            d = 0.0;
        const size_t n = s.points.size() / 2;
        const size_t segments = s.filled ? n : n - 1;
        for (size_t k = 0; k < segments && d > 0.0; ++k) {
            const size_t j = (k + 1) % n;
            d = std::min(d, pointSegmentDistance(x, y, s.points[2 * k], s.points[2 * k + 1], s.points[2 * j],
                                                 s.points[2 * j + 1]));
        }
        // Ties (the centre square over the axis lines' start) go to the
        // later, smaller handle.
        if (d <= bestDistance) {
            bestDistance = d;
            best = s.part;
        }
    }
    return best;
}

std::optional<GizmoDrag> beginGizmoDrag(GizmoTool tool, GizmoPart part, const GizmoFrame &frame,
                                        const ViewProjection &view, double x, double y, const GizmoSizes &sizes)
{
    if (part == GizmoPart::None)
        return std::nullopt;
    GizmoDrag drag;
    drag.tool = tool;
    drag.part = part;
    drag.frame = frame;
    drag.startX = x;
    drag.startY = y;
    const Ray ray = view.ray(x, y);
    const int axis = axisOf(part);

    switch (tool) {
    case GizmoTool::Move: {
        if (axis >= 0) {
            const auto t = closestLineParameter(ray, frame.origin, frame.axes[axis]);
            if (!t)
                return std::nullopt;
            drag.startParameter = *t;
            return drag;
        }
        int a = 0, b = 0, n = 0;
        const Vec3 normal = planeAxes(part, &a, &b, &n) ? frame.axes[a].cross(frame.axes[b]) : view.forward();
        const auto hit = rayPlane(ray, frame.origin, normal);
        if (!hit)
            return std::nullopt;
        drag.startHit = *hit;
        return drag;
    }
    case GizmoTool::Rotate: {
        if (axis < 0)
            return std::nullopt;
        const Vec3 n = frame.axes[axis];
        if (std::abs(n.dot(towardViewer(view, frame.origin))) >= kEdgeOn) {
            if (const auto hit = rayPlane(ray, frame.origin, n)) {
                drag.startHit = *hit;
                return drag;
            }
        }
        // Edge-on ring: rotate by dragging along its tangent at the point
        // nearest the pointer.
        const double upp = view.unitsPerPixel(frame.origin);
        const Vec3 u = frame.axes[(axis + 1) % 3];
        const Vec3 v = frame.axes[(axis + 2) % 3];
        double bestD = std::numeric_limits<double>::infinity();
        Vec3 best;
        for (int k = 0; k < kRingSegments; ++k) {
            const double a = 2.0 * std::numbers::pi * k / kRingSegments;
            const Vec3 p = frame.origin + (u * std::cos(a) + v * std::sin(a)) * (sizes.ringRadius * upp);
            if (const auto s = view.project(p)) {
                const double d = std::hypot(s->x - x, s->y - y);
                if (d < bestD) {
                    bestD = d;
                    best = p;
                }
            }
        }
        const Vec3 tangent = n.cross(best - frame.origin).normalized();
        const auto p0 = view.project(best);
        const auto p1 = view.project(best + tangent * (10.0 * upp));
        if (!p0 || !p1)
            return std::nullopt;
        const double len = std::hypot(p1->x - p0->x, p1->y - p0->y);
        if (len < 1e-6)
            return std::nullopt;
        drag.tangentRotation = true;
        drag.tangentX = (p1->x - p0->x) / len;
        drag.tangentY = (p1->y - p0->y) / len;
        return drag;
    }
    case GizmoTool::Scale: {
        if (part == GizmoPart::Center)
            return drag;
        if (axis < 0)
            return std::nullopt;
        const auto o = view.project(frame.origin);
        const double upp = view.unitsPerPixel(frame.origin);
        const auto e = view.project(frame.origin + frame.axes[axis] * (sizes.axisLength * upp));
        if (!o || !e)
            return std::nullopt;
        const double len = std::hypot(e->x - o->x, e->y - o->y);
        if (len < 1.0)
            return std::nullopt;
        drag.axisScreenX = (e->x - o->x) / len;
        drag.axisScreenY = (e->y - o->y) / len;
        drag.axisScreenLength = len;
        return drag;
    }
    }
    return std::nullopt;
}

GizmoDelta gizmoDragDelta(const GizmoDrag &drag, const ViewProjection &view, double x, double y,
                          const GizmoSnap &snap)
{
    GizmoDelta delta;
    const GizmoFrame &f = drag.frame;
    const Ray ray = view.ray(x, y);
    const int axis = axisOf(drag.part);

    switch (drag.tool) {
    case GizmoTool::Move: {
        if (axis >= 0) {
            const auto t = closestLineParameter(ray, f.origin, f.axes[axis]);
            if (!t)
                return delta;
            double d = *t - drag.startParameter;
            if (snap.enabled)
                d = snapTo(d, snap.distance);
            delta.translation = f.axes[axis] * d;
            return delta;
        }
        int a = 0, b = 0, n = 0;
        const bool plane = planeAxes(drag.part, &a, &b, &n);
        const Vec3 normal = plane ? f.axes[a].cross(f.axes[b]) : view.forward();
        const auto hit = rayPlane(ray, f.origin, normal);
        if (!hit)
            return delta;
        const Vec3 d = *hit - drag.startHit;
        if (!snap.enabled) {
            delta.translation = d;
            return delta;
        }
        // Snap along the gizmo's axes (the plane's two, or all three).
        Vec3 snapped;
        for (int i = 0; i < 3; ++i) {
            if (plane && i == n)
                continue;
            snapped += f.axes[i] * snapTo(d.dot(f.axes[i]), snap.distance);
        }
        delta.translation = snapped;
        return delta;
    }
    case GizmoTool::Rotate: {
        if (axis < 0)
            return delta;
        delta.rotationAxis = f.axes[axis].normalized();
        double degrees = 0.0;
        if (drag.tangentRotation) {
            degrees = ((x - drag.startX) * drag.tangentX + (y - drag.startY) * drag.tangentY) * kTangentDegreesPerPixel;
        } else {
            const auto hit = rayPlane(ray, f.origin, f.axes[axis]);
            if (!hit)
                return delta;
            degrees = signedAngleDegrees(drag.startHit - f.origin, *hit - f.origin, f.axes[axis]);
        }
        if (snap.enabled)
            degrees = snapTo(degrees, snap.degrees);
        delta.degrees = degrees;
        return delta;
    }
    case GizmoTool::Scale: {
        double s = 1.0;
        if (drag.part == GizmoPart::Center)
            s = 1.0 + ((x - drag.startX) - (y - drag.startY)) / kUniformScalePixels;
        else if (axis >= 0 && drag.axisScreenLength > 0.0)
            s = 1.0 + ((x - drag.startX) * drag.axisScreenX + (y - drag.startY) * drag.axisScreenY) /
                          drag.axisScreenLength;
        if (snap.enabled)
            s = snapTo(s, snap.scale);
        s = std::max(s, 0.01);
        for (int i = 0; i < 3; ++i) {
            const bool on = drag.part == GizmoPart::Center ? f.scaleAxes[i] : i == axis;
            (i == 0 ? delta.scale.x : i == 1 ? delta.scale.y : delta.scale.z) = on ? s : 1.0;
        }
        return delta;
    }
    }
    return delta;
}

} // namespace spatialae::viewport
