#include "Camera/CameraRig.h"

#include "Math/Mat4.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spatialae::camera {

using math::Quat;
using math::Vec3;

namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;
constexpr double kRadToDeg = 180.0 / std::numbers::pi;
constexpr double kDollyFactor = 0.85; // per step, as the viewport's own dolly

double finiteOr(double v, double fallback)
{
    return std::isfinite(v) ? v : fallback;
}

double clampAngle(double a)
{
    return std::clamp(finiteOr(a, 0.0), -kRigMaxAngleDegrees, kRigMaxAngleDegrees);
}

double clampTilt(double a)
{
    return std::clamp(finiteOr(a, 0.0), -kRigMaxTiltDegrees, kRigMaxTiltDegrees);
}

Vec3 clampPoint(const Vec3 &p, const Vec3 &fallback)
{
    if (!p.isFinite())
        return fallback;
    const double c = kRigMaxCoordinate;
    return {std::clamp(p.x, -c, c), std::clamp(p.y, -c, c), std::clamp(p.z, -c, c)};
}

} // namespace

QString rigModeName(RigMode mode)
{
    switch (mode) {
    case RigMode::Free: return QStringLiteral("free");
    case RigMode::Orbit: return QStringLiteral("orbit");
    case RigMode::Advanced: return QStringLiteral("advanced");
    case RigMode::Path: return QStringLiteral("path");
    }
    return QStringLiteral("orbit");
}

bool rigModeFromName(QStringView name, RigMode *out)
{
    for (const RigMode m : {RigMode::Free, RigMode::Orbit, RigMode::Advanced, RigMode::Path}) {
        if (name == rigModeName(m)) {
            if (out)
                *out = m;
            return true;
        }
    }
    return false;
}

RotationParts splitRotation(double totalDegrees)
{
    if (!std::isfinite(totalDegrees))
        return {0, 0.0};
    double rev = std::trunc(totalDegrees / 360.0);
    double deg = totalDegrees - rev * 360.0;
    if (std::abs(deg) < 1e-9)
        deg = 0.0;
    if (std::abs(std::abs(deg) - 360.0) < 1e-9) {
        rev += deg > 0.0 ? 1.0 : -1.0;
        deg = 0.0;
    }
    if (rev == 0.0)
        rev = 0.0; // avoid -0
    return {static_cast<int>(rev), deg};
}

double combineRotation(int revolutions, double degrees)
{
    const double d = std::isfinite(degrees) ? degrees : 0.0;
    return std::clamp(static_cast<double>(revolutions) * 360.0 + d, -kRigMaxAngleDegrees, kRigMaxAngleDegrees);
}

std::pair<double, double> rigSpan(const CameraRig &rig, double compDuration)
{
    const double dur = std::isfinite(compDuration) && compDuration > 0.0 ? compDuration : 0.0;
    double inP = std::isfinite(rig.inPoint) ? std::max(0.0, rig.inPoint) : 0.0;
    double outP = (std::isfinite(rig.outPoint) && rig.outPoint >= 0.0) ? rig.outPoint : dur;
    if (dur > 0.0) {
        inP = std::min(inP, dur);
        outP = std::min(outP, dur);
    }
    if (outP < inP)
        outP = inP;
    return {inP, outP};
}

bool rigActiveAt(const CameraRig &rig, double seconds, double compDuration)
{
    if (!std::isfinite(seconds))
        return true;
    const auto [inP, outP] = rigSpan(rig, compDuration);
    return seconds >= inP - 1e-6 && seconds <= outP + 1e-6;
}

void clampRig(CameraRig &rig)
{
    const CameraRig d;
    rig.position = clampPoint(rig.position, d.position);
    rig.pan = clampAngle(rig.pan);
    rig.tilt = clampAngle(rig.tilt);
    rig.target.point = clampPoint(rig.target.point, {});
    if (rig.target.layerId < 0)
        rig.target.layerId = 0;
    rig.azimuth = clampAngle(rig.azimuth);
    rig.elevation = clampAngle(rig.elevation);
    rig.distance = std::clamp(finiteOr(rig.distance, d.distance), kRigMinDistance, kRigMaxDistance);
    rig.truck = std::clamp(finiteOr(rig.truck, 0.0), -kRigMaxCoordinate, kRigMaxCoordinate);
    rig.pedestal = std::clamp(finiteOr(rig.pedestal, 0.0), -kRigMaxCoordinate, kRigMaxCoordinate);
    rig.headPan = clampAngle(rig.headPan);
    rig.headTilt = clampAngle(rig.headTilt);
    rig.roll = clampAngle(rig.roll);
    rig.zoom = std::clamp(finiteOr(rig.zoom, d.zoom), kRigMinZoom, kRigMaxZoom);
    rig.flyStep = std::clamp(finiteOr(rig.flyStep, d.flyStep), 0.01, kRigMaxDistance);
    rig.focusDistance = std::clamp(finiteOr(rig.focusDistance, d.focusDistance), 1.0, kRigMaxDistance);
    rig.aperture = std::clamp(finiteOr(rig.aperture, d.aperture), 0.0, 1e5);
    rig.progress = std::clamp(finiteOr(rig.progress, 0.0), 0.0, 100.0);
    clampShake(rig.shake);
    rig.inPoint = std::max(0.0, finiteOr(rig.inPoint, 0.0));
    if (!std::isfinite(rig.outPoint) || rig.outPoint < 0.0)
        rig.outPoint = -1.0;
    else if (rig.outPoint < rig.inPoint)
        rig.outPoint = rig.inPoint;
}

ResolvedTarget resolveTarget(const RigTarget &target, const scene::SceneData *scene)
{
    if (target.layerId == 0)
        return {target.point, true};
    if (scene) {
        for (const scene::ObjectId id : scene->depthFirstOrder()) {
            const scene::SceneObject *o = scene->object(id);
            if (!o || o->sync.hostLayerId != target.layerId)
                continue;
            const auto world = scene->worldMatrix(id);
            if (!world || !world->isFinite())
                break;
            if (target.placed)
                return {target.point, true};
            // Where the layer's anchor point is: AE's Position of the layer.
            return {world->mapPoint(o->transform.pivot) + target.point, true};
        }
    }
    return {target.point, false};
}

Vec3 forwardFromAngles(double panDegrees, double tiltDegrees)
{
    const double p = panDegrees * kDegToRad, t = tiltDegrees * kDegToRad;
    return {-std::sin(p) * std::cos(t), std::sin(t), -std::cos(p) * std::cos(t)};
}

std::optional<std::pair<double, double>> anglesFromForward(const Vec3 &forward)
{
    const double len = forward.length();
    if (!(len > 1e-12) || !std::isfinite(len))
        return std::nullopt;
    const Vec3 n = forward / len;
    const double tilt = std::asin(std::clamp(n.y, -1.0, 1.0)) * kRadToDeg;
    // Straight up or down: the pan is undefined; 0 is as good as any.
    const double horizontal = std::hypot(n.x, n.z);
    const double pan = horizontal > 1e-12 ? std::atan2(-n.x, -n.z) * kRadToDeg : 0.0;
    return std::pair{pan, tilt};
}

Quat rotationFromAngles(double panDegrees, double tiltDegrees, double rollDegrees)
{
    return (Quat::fromAxisAngleDegrees({0, 1, 0}, panDegrees) * Quat::fromAxisAngleDegrees({1, 0, 0}, tiltDegrees) *
            Quat::fromAxisAngleDegrees({0, 0, 1}, rollDegrees))
        .normalized();
}

Angles anglesFromRotation(const Quat &rotation)
{
    const Quat q = rotation.normalized();
    const auto pt = anglesFromForward(q.rotate({0, 0, -1}));
    Angles a;
    if (!pt)
        return a;
    a.pan = pt->first;
    a.tilt = pt->second;
    // What is left after pan and tilt is a turn about the view axis.
    const Quat rest = rotationFromAngles(a.pan, a.tilt, 0.0).conjugated() * q;
    const Vec3 up = rest.rotate({0, 1, 0});
    a.roll = std::atan2(-up.x, up.y) * kRadToDeg;
    return a;
}

RigPose rigPose(const CameraRig &rig, const Vec3 &targetWorld)
{
    RigPose pose;
    pose.zoom = rig.zoom;
    pose.target = targetWorld;
    switch (rig.mode) {
    case RigMode::Path: // timeless: as Free (rigPoseAt gives the path's pose)
    case RigMode::Free: {
        double pan = rig.pan, tilt = rig.tilt;
        if (rig.lookAt) {
            if (const auto pt = anglesFromForward(targetWorld - rig.position)) {
                pan = pt->first;
                tilt = pt->second;
                pose.aimed = true;
            }
        }
        pose.position = rig.position;
        pose.rotation = rotationFromAngles(pan, tilt, rig.roll);
        break;
    }
    case RigMode::Orbit: {
        const Quat boom = rotationFromAngles(rig.azimuth, -rig.elevation, 0.0);
        pose.position = targetWorld + boom.rotate({0, 0, rig.distance});
        pose.rotation = rotationFromAngles(rig.azimuth, -rig.elevation, rig.roll);
        pose.aimed = true;
        break;
    }
    case RigMode::Advanced: {
        const Quat boom = rotationFromAngles(rig.azimuth, -rig.elevation, 0.0);
        pose.position = targetWorld + boom.rotate({rig.truck, rig.pedestal, rig.distance});
        pose.rotation = (boom * rotationFromAngles(rig.headPan, rig.headTilt, rig.roll)).normalized();
        pose.aimed = rig.truck == 0.0 && rig.pedestal == 0.0 && rig.headPan == 0.0 && rig.headTilt == 0.0;
        break;
    }
    }
    return pose;
}

void placeRig(CameraRig &rig, const Vec3 &position, const Quat &rotation, double pivotDistance, double zoom,
              const Vec3 &targetWorld)
{
    if (!position.isFinite() || !rotation.isFinite())
        return;
    const Angles a = anglesFromRotation(rotation);
    const double pivot = std::isfinite(pivotDistance) && pivotDistance > 0.0
                             ? std::clamp(pivotDistance, kRigMinDistance, kRigMaxDistance)
                             : rig.distance;
    const Vec3 forward = forwardFromAngles(a.pan, a.tilt);
    if (std::isfinite(zoom) && zoom > 0.0)
        rig.zoom = zoom;
    rig.roll = a.roll;
    switch (rig.mode) {
    case RigMode::Path:
    case RigMode::Free:
        rig.position = position;
        rig.pan = a.pan;
        rig.tilt = a.tilt;
        if (rig.lookAt && rig.target.layerId == 0)
            rig.target.point = position + forward * pivot;
        break;
    case RigMode::Orbit:
    case RigMode::Advanced:
        rig.truck = rig.pedestal = rig.headPan = rig.headTilt = 0.0;
        if (rig.target.layerId == 0) {
            rig.target.point = position + forward * pivot;
            rig.azimuth = a.pan;
            rig.elevation = -a.tilt;
            rig.distance = pivot;
        } else {
            // Aim at the layer from here.
            const Vec3 toTarget = targetWorld - position;
            const double d = toTarget.length();
            const auto pt = anglesFromForward(toTarget);
            if (pt && d >= kRigMinDistance) {
                rig.azimuth = pt->first;
                rig.elevation = -pt->second;
                rig.distance = d;
            } else { // on top of the layer: back off along the view
                rig.azimuth = a.pan;
                rig.elevation = -a.tilt;
                rig.distance = pivot;
            }
        }
        break;
    }
    clampRig(rig);
}

CameraRig withMode(const CameraRig &rig, RigMode mode, const Vec3 &targetWorld)
{
    if (rig.mode == mode)
        return rig;
    const RigPose pose = rigPose(rig, targetWorld);
    // Keep the scale of the rig: how far its target is.
    double pivot = (pose.target - pose.position).length();
    if (!(pivot >= kRigMinDistance))
        pivot = rig.distance;
    CameraRig out = rig;
    out.mode = mode;
    // A rig that was aiming at a layer keeps aiming at it as a Free rig.
    if (mode == RigMode::Free && rig.target.layerId != 0 && pose.aimed)
        out.lookAt = true;
    placeRig(out, pose.position, pose.rotation, pivot, 0.0, targetWorld);
    return out;
}

// --- Navigation -------------------------------------------------------------------------

void orbitRig(CameraRig &rig, double panDegrees, double tiltDegrees, const Vec3 &targetWorld)
{
    if (rig.mode == RigMode::Path)
        return; // a path is shaped by its points, not steered
    if (!std::isfinite(panDegrees) || !std::isfinite(tiltDegrees))
        return;
    switch (rig.mode) {
    case RigMode::Free: {
        const Vec3 offset = rig.position - targetWorld;
        const double d = offset.length();
        const auto pt = rig.lookAt && d >= kRigMinDistance ? anglesFromForward(-offset) : std::nullopt;
        if (pt) {
            // Circle the target it aims at.
            const double pan = pt->first + panDegrees;
            const double tilt = clampTilt(pt->second + tiltDegrees);
            rig.position = targetWorld - forwardFromAngles(pan, tilt) * d;
        } else {
            // Look around from where it is.
            rig.pan += panDegrees;
            rig.tilt = clampTilt(rig.tilt + tiltDegrees);
        }
        break;
    }
    case RigMode::Orbit:
    case RigMode::Advanced:
        rig.azimuth += panDegrees;
        rig.elevation = clampTilt(rig.elevation - tiltDegrees);
        break;
    }
    clampRig(rig);
}

void turnHead(CameraRig &rig, double panDegrees, double tiltDegrees, const Vec3 &targetWorld)
{
    if (rig.mode != RigMode::Advanced) {
        orbitRig(rig, panDegrees, tiltDegrees, targetWorld);
        return;
    }
    if (!std::isfinite(panDegrees) || !std::isfinite(tiltDegrees))
        return;
    rig.headPan += panDegrees;
    rig.headTilt = clampTilt(rig.headTilt + tiltDegrees);
    clampRig(rig);
}

void panRig(CameraRig &rig, double right, double up, const Vec3 &targetWorld)
{
    if (rig.mode == RigMode::Path)
        return; // a path is shaped by its points, not steered
    if (!std::isfinite(right) || !std::isfinite(up))
        return;
    const Quat r = rigPose(rig, targetWorld).rotation;
    const Vec3 delta = r.rotate({1, 0, 0}) * right + r.rotate({0, 1, 0}) * up;
    switch (rig.mode) {
    case RigMode::Free:
        rig.position += delta;
        if (rig.lookAt && rig.target.layerId == 0)
            rig.target.point += delta; // keep aiming the same way
        break;
    case RigMode::Orbit:
        rig.target.point += delta; // a point, or the offset from a layer
        break;
    case RigMode::Advanced:
        rig.truck += right;
        rig.pedestal += up;
        break;
    }
    clampRig(rig);
}

void dollyRig(CameraRig &rig, double steps, const Vec3 &targetWorld)
{
    if (rig.mode == RigMode::Path)
        return; // a path is shaped by its points, not steered
    if (!std::isfinite(steps))
        return;
    switch (rig.mode) {
    case RigMode::Free: {
        if (rig.lookAt) {
            const Vec3 offset = rig.position - targetWorld;
            const double d = offset.length();
            if (d >= kRigMinDistance) {
                const double next = std::clamp(d * std::pow(kDollyFactor, steps), kRigMinDistance, kRigMaxDistance);
                rig.position = targetWorld + offset * (next / d);
                break;
            }
        }
        rig.position += forwardFromAngles(rig.pan, rig.tilt) * (steps * rig.flyStep);
        break;
    }
    case RigMode::Orbit:
    case RigMode::Advanced:
        rig.distance *= std::pow(kDollyFactor, steps);
        break;
    }
    clampRig(rig);
}

void flyRig(CameraRig &rig, double forward, double right, double up, const Vec3 &targetWorld)
{
    if (rig.mode == RigMode::Path)
        return; // a path is shaped by its points, not steered
    if (!std::isfinite(forward) || !std::isfinite(right) || !std::isfinite(up))
        return;
    const Quat r = rigPose(rig, targetWorld).rotation;
    const double s = rig.flyStep;
    switch (rig.mode) {
    case RigMode::Free:
        rig.position += r.rotate({right * s, up * s, -forward * s});
        break;
    case RigMode::Orbit:
    case RigMode::Advanced:
        rig.target.point += r.rotate({right * s, up * s, 0.0});
        rig.distance -= forward * s;
        break;
    }
    clampRig(rig);
}

} // namespace spatialae::camera
