#include "Camera/RigAnimation.h"

#include "Animation/Sampling.h"

#include <algorithm>
#include <cmath>

namespace raf3d::camera {

using anim::Keyframe;
using anim::Value;
using math::Vec3;

namespace {

constexpr double kSameTime = 1e-6;

RigParam param(const char *id, const char *label, int dims, const char *unit)
{
    return {QLatin1String(id), QLatin1String(label), dims, QString::fromUtf8(unit)};
}

double *scalarOf(CameraRig &rig, QStringView id)
{
    if (id == u"pan") return &rig.pan;
    if (id == u"tilt") return &rig.tilt;
    if (id == u"roll") return &rig.roll;
    if (id == u"azimuth") return &rig.azimuth;
    if (id == u"elevation") return &rig.elevation;
    if (id == u"distance") return &rig.distance;
    if (id == u"truck") return &rig.truck;
    if (id == u"pedestal") return &rig.pedestal;
    if (id == u"headPan") return &rig.headPan;
    if (id == u"headTilt") return &rig.headTilt;
    if (id == u"zoom") return &rig.zoom;
    if (id == u"focusDistance") return &rig.focusDistance;
    if (id == u"aperture") return &rig.aperture;
    if (id == u"progress") return &rig.progress;
    return nullptr;
}

Vec3 *vectorOf(CameraRig &rig, QStringView id)
{
    if (id == u"position") return &rig.position;
    if (id == u"targetPoint") return &rig.target.point;
    return nullptr;
}

} // namespace

const QList<RigParam> &rigParams()
{
    static const QList<RigParam> params{
        param("position", "Position", 3, "px"),
        param("pan", "Pan", 1, "\u00b0"),
        param("tilt", "Tilt", 1, "\u00b0"),
        param("targetPoint", "Target", 3, "px"),
        param("azimuth", "Azimuth", 1, "\u00b0"),
        param("elevation", "Elevation", 1, "\u00b0"),
        param("distance", "Distance", 1, "px"),
        param("truck", "Truck", 1, "px"),
        param("pedestal", "Pedestal", 1, "px"),
        param("headPan", "Head Pan", 1, "\u00b0"),
        param("headTilt", "Head Tilt", 1, "\u00b0"),
        param("roll", "Roll", 1, "\u00b0"),
        param("zoom", "Zoom", 1, "px"),
        param("focusDistance", "Focus Distance", 1, "px"),
        param("aperture", "Aperture", 1, "px"),
        param("progress", "Path Progress", 1, "%"),
    };
    return params;
}

const RigParam *rigParam(QStringView id)
{
    for (const RigParam &p : rigParams())
        if (p.id == id)
            return &p;
    return nullptr;
}

bool rigParamUsed(const CameraRig &rig, QStringView id)
{
    const bool aims = rig.mode == RigMode::Orbit || rig.mode == RigMode::Advanced
                      || (rig.mode == RigMode::Free && rig.lookAt);
    if (id == u"position")
        return rig.mode == RigMode::Free;
    if (id == u"pan" || id == u"tilt")
        return rig.mode == RigMode::Free && !rig.lookAt;
    if (id == u"targetPoint")
        return aims && rig.mode != RigMode::Path;
    if (id == u"azimuth" || id == u"elevation" || id == u"distance")
        return rig.mode == RigMode::Orbit || rig.mode == RigMode::Advanced;
    if (id == u"truck" || id == u"pedestal" || id == u"headPan" || id == u"headTilt")
        return rig.mode == RigMode::Advanced;
    if (id == u"roll" || id == u"zoom")
        return rig.mode != RigMode::Path; // a path has its own roll and zoom
    if (id == u"focusDistance" || id == u"aperture")
        return rig.depthOfField;
    if (id == u"progress")
        return rig.mode == RigMode::Path;
    return false;
}

Value rigParamValue(const CameraRig &rig, QStringView id)
{
    auto &r = const_cast<CameraRig &>(rig);
    if (const double *s = scalarOf(r, id))
        return Value::scalar(*s);
    if (const Vec3 *v = vectorOf(r, id))
        return Value::vec3(*v);
    return {};
}

bool setRigParamValue(CameraRig &rig, QStringView id, const Value &value)
{
    if (double *s = scalarOf(rig, id)) {
        if (value.dimensions < 1 || !std::isfinite(value.v[0]))
            return false;
        *s = value.v[0];
        return true;
    }
    if (Vec3 *v = vectorOf(rig, id)) {
        if (value.dimensions < 3)
            return false;
        const Vec3 p{value.v[0], value.v[1], value.v[2]};
        if (!p.isFinite())
            return false;
        *v = p;
        return true;
    }
    return false;
}

bool isRigParamAnimated(const CameraRig &rig, QStringView id)
{
    const anim::Channel *c = rig.animation.channel(id);
    return c && !c->keyframes.isEmpty();
}

QList<Keyframe> rigKeys(const CameraRig &rig, QStringView id)
{
    const anim::Channel *c = rig.animation.channel(id);
    return c ? c->keyframes : QList<Keyframe>{};
}

QString setRigKeys(CameraRig &rig, QStringView id, QList<Keyframe> keys)
{
    const RigParam *p = rigParam(id);
    if (!p)
        return QStringLiteral("unknown rig value \"%1\"").arg(id.toString());
    if (keys.isEmpty()) {
        rig.animation.removeChannel(id);
        return {};
    }
    std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
    anim::Channel c;
    c.property = p->id;
    c.dimensions = p->dimensions;
    c.kind = anim::ChannelKind::Generic;
    c.keyframes = std::move(keys);
    QString error;
    if (!rig.animation.setChannel(c, &error))
        return error;
    return {};
}

void setRigKey(CameraRig &rig, QStringView id, double time, const Value &value)
{
    const RigParam *p = rigParam(id);
    if (!p || !std::isfinite(time))
        return;
    QList<Keyframe> keys = rigKeys(rig, id);
    Value v = value;
    v.dimensions = p->dimensions;
    for (Keyframe &k : keys) {
        if (std::abs(k.time - time) < kSameTime) {
            k.value = v;
            setRigKeys(rig, id, keys);
            return;
        }
    }
    Keyframe k;
    k.time = time;
    k.value = v;
    keys.append(k);
    setRigKeys(rig, id, keys);
}

bool removeRigKey(CameraRig &rig, QStringView id, double time)
{
    QList<Keyframe> keys = rigKeys(rig, id);
    const qsizetype before = keys.size();
    keys.removeIf([&](const Keyframe &k) { return std::abs(k.time - time) < kSameTime; });
    if (keys.size() == before)
        return false;
    setRigKeys(rig, id, keys);
    return true;
}

CameraRig rigAtTime(const CameraRig &rig, double seconds)
{
    CameraRig out = rig;
    for (const anim::Channel &c : rig.animation.channels()) {
        if (c.keyframes.isEmpty())
            continue;
        setRigParamValue(out, c.property,
                         anim::sampleKeyframes(c.keyframes, c.kind, c.dimensions, seconds));
    }
    clampRig(out);
    return out;
}

namespace {

bool isAngle(QStringView id)
{
    return id == u"pan" || id == u"tilt" || id == u"roll" || id == u"azimuth" || id == u"elevation"
           || id == u"headPan" || id == u"headTilt";
}

double turn(double from, double to)
{
    double d = std::fmod(to - from, 360.0);
    if (d > 180.0)
        d -= 360.0;
    else if (d <= -180.0)
        d += 360.0;
    return d;
}

} // namespace

CameraRig rigWithEdit(const CameraRig &stored, const CameraRig &edited, double seconds)
{
    CameraRig out = edited;
    out.animation = stored.animation;
    // The values as keyed (not wrapped) and as shown.
    CameraRig raw = stored;
    for (const anim::Channel &c : stored.animation.channels())
        if (!c.keyframes.isEmpty())
            setRigParamValue(raw, c.property, anim::sampleKeyframes(c.keyframes, c.kind, c.dimensions, seconds));
    const CameraRig shown = rigAtTime(stored, seconds);
    for (const RigParam &p : rigParams()) {
        if (!isRigParamAnimated(stored, p.id)) {
            continue; // `out` already holds the edited value
        }
        const Value was = rigParamValue(shown, p.id);
        const Value now = rigParamValue(edited, p.id);
        bool same = true;
        for (int d = 0; d < p.dimensions; ++d)
            same = same && std::abs(was.v[d] - now.v[d]) < 1e-9;
        // Keyed values keep their keys; the static value stays as stored.
        setRigParamValue(out, p.id, rigParamValue(stored, p.id));
        if (same)
            continue;
        Value key = now;
        if (p.dimensions == 1 && isAngle(p.id))
            key = Value::scalar(rigParamValue(raw, p.id).v[0] + turn(was.v[0], now.v[0]));
        setRigKey(out, p.id, seconds, key);
    }
    return out;
}

bool rigKeyRange(const CameraRig &rig, double *first, double *last)
{
    bool any = false;
    for (const anim::Channel &c : rig.animation.channels()) {
        if (c.keyframes.isEmpty())
            continue;
        const double a = c.keyframes.front().time, b = c.keyframes.back().time;
        if (!any) {
            *first = a;
            *last = b;
        } else {
            *first = std::min(*first, a);
            *last = std::max(*last, b);
        }
        any = true;
    }
    return any;
}

PathKeys rigPathKeys(const CameraRig &rig, const PathContext &context)
{
    return pathKeys(rig.path, context.frameDuration, context.defaultZoom);
}

double rigPathTime(const CameraRig &rig, const PathKeys &keys, double seconds)
{
    if (!isRigParamAnimated(rig, u"progress"))
        return seconds;
    const double progress = std::clamp(rigAtTime(rig, seconds).progress, 0.0, 100.0) / 100.0;
    return keys.start() + progress * (keys.end() - keys.start());
}

RigPose pathPoseToRaf(const PathPose &p, const math::CompFrame &frame)
{
    math::AeTransformValues values;
    values.position = p.position;
    values.rotation = {0.0, 0.0, p.roll};
    const Vec3 poi = p.pointOfInterest;
    const math::Transform t = math::aeTransformToRaf(frame, values, math::AeParenting::TopLevel, &poi);
    RigPose pose;
    pose.position = t.position;
    pose.rotation = t.rotation;
    pose.zoom = p.zoom;
    pose.target = math::aeCompPointToRaf(frame, poi);
    pose.aimed = true;
    return pose;
}

PathKeys bakeRigKeys(const CameraRig &rig, const Vec3 &targetWorld, const PathContext &context, double first,
                     double last)
{
    return bakePoseKeys(
        [&](double t) -> std::optional<BakeSample> {
            const CameraRig at = rigAtTime(rig, t);
            return BakeSample{rigPoseAt(rig, targetWorld, t, context), at.focusDistance, at.aperture};
        },
        rig.depthOfField, context, first, last);
}

PathKeys bakePoseKeys(const std::function<std::optional<BakeSample>(double)> &sample, bool depthOfField,
                      const PathContext &context, double first, double last)
{
    PathKeys out;
    const double fd = context.frameDuration;
    if (!(fd > 0.0) || !std::isfinite(first) || !std::isfinite(last) || !context.frame.isValid())
        return out;
    const qint64 f0 = static_cast<qint64>(std::ceil(first / fd - 1e-6));
    const qint64 f1 = static_cast<qint64>(std::floor(last / fd + 1e-6));
    if (f1 <= f0 || f1 - f0 > 100000)
        return out;
    const auto key = [](double t, const Value &v) {
        Keyframe k;
        k.time = t;
        k.value = v;
        k.inInterpolation = k.outInterpolation = anim::Interpolation::Linear;
        return k;
    };
    QList<Keyframe> zoom, roll, focus, aperture;
    bool zoomChanges = false, rollChanges = false, focusChanges = false, apertureChanges = false;
    for (qint64 f = f0; f <= f1; ++f) {
        const double t = static_cast<double>(f) * fd;
        const std::optional<BakeSample> at = sample(t);
        if (!at)
            return {}; // a frame that cannot be sampled: no partial bake
        const RigPose &pose = at->pose;
        // Point of interest on the view axis, as far as the rig's target.
        double reach = (pose.target - pose.position).length();
        if (!(reach >= kRigMinDistance))
            reach = std::max(pose.zoom, kRigMinDistance);
        const Vec3 poi = pose.position + pose.rotation.rotate({0.0, 0.0, -1.0}) * reach;
        // What is left of the rotation after aiming at the point: Z Rotation.
        const double r = -anglesFromRotation(pose.rotation).roll;
        out.position.append(key(t, Value::vec3(math::rafPointToAeComp(context.frame, pose.position))));
        out.pointOfInterest.append(key(t, Value::vec3(math::rafPointToAeComp(context.frame, poi))));
        zoom.append(key(t, Value::scalar(pose.zoom)));
        roll.append(key(t, Value::scalar(r)));
        focus.append(key(t, Value::scalar(at->focusDistance)));
        aperture.append(key(t, Value::scalar(at->aperture)));
        if (zoom.size() > 1) {
            zoomChanges = zoomChanges || std::abs(zoom.back().value.v[0] - zoom.front().value.v[0]) > 1e-6;
            rollChanges = rollChanges || std::abs(roll.back().value.v[0] - roll.front().value.v[0]) > 1e-6;
            focusChanges = focusChanges || std::abs(focus.back().value.v[0] - focus.front().value.v[0]) > 1e-6;
            apertureChanges =
                apertureChanges || std::abs(aperture.back().value.v[0] - aperture.front().value.v[0]) > 1e-6;
        }
    }
    // Unwrap Z Rotation so it turns the short way from frame to frame.
    for (qsizetype i = 1; i < roll.size(); ++i) {
        double &v = roll[i].value.v[0];
        const double prev = roll[i - 1].value.v[0];
        while (v - prev > 180.0)
            v -= 360.0;
        while (v - prev < -180.0)
            v += 360.0;
    }
    out.zoomValue = zoom.front().value.v[0];
    out.rollValue = roll.front().value.v[0];
    if (zoomChanges)
        out.zoom = zoom;
    if (rollChanges)
        out.roll = roll;
    out.depthOfField = depthOfField;
    out.focusValue = focus.front().value.v[0];
    out.apertureValue = aperture.front().value.v[0];
    if (depthOfField && focusChanges)
        out.focusDistance = focus;
    if (depthOfField && apertureChanges)
        out.aperture = aperture;
    return out;
}

RigPose rigPoseAt(const CameraRig &rig, const Vec3 &targetWorld, double seconds, const PathContext &context)
{
    if (rig.mode == RigMode::Path && rig.path.points.size() >= 2) {
        const PathKeys keys = rigPathKeys(rig, context);
        return pathPoseToRaf(samplePath(keys, rigPathTime(rig, keys, seconds)), context.frame);
    }
    return rigPose(rigAtTime(rig, seconds), targetWorld);
}

} // namespace raf3d::camera
