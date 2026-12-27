#include "Camera/RigAnimation.h"

#include "Animation/Sampling.h"

#include <algorithm>
#include <cmath>

namespace spatialae::camera {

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

constexpr QChar kLayerMark = QLatin1Char('#');

QStringView paramOf(QStringView track)
{
    const qsizetype at = track.indexOf(kLayerMark);
    return at < 0 ? track : track.first(at);
}

RigMotionLayer *layerOf(CameraRig &rig, QStringView track)
{
    const qsizetype at = track.indexOf(kLayerMark);
    if (at < 0)
        return nullptr;
    for (RigMotionLayer &l : rig.motionLayers)
        if (l.id == track.sliced(at + 1) && l.param == track.first(at))
            return &l;
    return nullptr;
}

Value zeroOf(QStringView param)
{
    Value v;
    if (const RigParam *p = rigParam(param))
        v.dimensions = p->dimensions;
    return v;
}

Value plus(Value a, const Value &b, double sign)
{
    for (int d = 0; d < a.dimensions; ++d)
        a.v[d] += sign * b.v[d];
    return a;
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

const RigParam *rigParam(QStringView track)
{
    const QStringView id = paramOf(track);
    for (const RigParam &p : rigParams())
        if (p.id == id)
            return &p;
    return nullptr;
}

QString rigTrackId(const QString &param, const QString &layerId)
{
    return param + kLayerMark + layerId;
}

bool isMotionTrack(QStringView track)
{
    return track.contains(kLayerMark);
}

const RigMotionLayer *rigMotionLayer(const CameraRig &rig, QStringView track)
{
    return layerOf(const_cast<CameraRig &>(rig), track);
}

QList<RigMotionLayer> rigMotionLayers(const CameraRig &rig, QStringView param)
{
    QList<RigMotionLayer> out;
    for (const RigMotionLayer &l : rig.motionLayers)
        if (l.param == param)
            out << l;
    return out;
}

QString addRigMotionLayer(CameraRig &rig, QStringView param)
{
    const RigParam *p = rigParam(param);
    if (!p || p->id != param)
        return {};
    const auto free = [&](const auto &taken) {
        for (int n = 1;; ++n)
            if (!taken(n))
                return n;
    };
    const auto idOf = [](int n) { return QStringLiteral("m%1").arg(n); };
    const auto nameOf = [&](int n) { return QStringLiteral("%1 Layer %2").arg(p->label).arg(n); };
    const auto any = [&](const auto &same) {
        return std::any_of(rig.motionLayers.cbegin(), rig.motionLayers.cend(), same);
    };
    RigMotionLayer l;
    l.id = idOf(free([&](int n) { return any([&](const RigMotionLayer &x) { return x.id == idOf(n); }); }));
    l.param = p->id;
    l.name = nameOf(free([&](int n) { return any([&](const RigMotionLayer &x) { return x.name == nameOf(n); }); }));
    l.value = zeroOf(param);
    rig.motionLayers << l;
    return rigTrackId(l.param, l.id);
}

bool removeRigMotionLayer(CameraRig &rig, QStringView track)
{
    const RigMotionLayer *l = layerOf(rig, track);
    if (!l)
        return false;
    rig.motionLayers.removeAt(l - rig.motionLayers.constData());
    rig.animation.removeChannel(track);
    return true;
}

QString renameRigMotionLayer(CameraRig &rig, QStringView track, const QString &name)
{
    RigMotionLayer *l = layerOf(rig, track);
    if (!l)
        return QStringLiteral("no such motion layer");
    const QString n = name.trimmed();
    if (n.isEmpty())
        return QStringLiteral("type a name");
    if (n.size() > kRigMaxLayerName)
        return QStringLiteral("a name of at most %1 characters").arg(kRigMaxLayerName);
    l->name = n;
    return {};
}

bool setRigMotionLayerEnabled(CameraRig &rig, QStringView track, bool enabled)
{
    RigMotionLayer *l = layerOf(rig, track);
    if (!l)
        return false;
    l->enabled = enabled;
    return true;
}

bool hasRigTrack(const CameraRig &rig, QStringView track)
{
    return isMotionTrack(track) ? rigMotionLayer(rig, track) != nullptr : rigParam(track) != nullptr;
}

Value rigTrackValue(const CameraRig &rig, QStringView track, double seconds)
{
    const anim::Channel *c = rig.animation.channel(track);
    if (c && !c->keyframes.isEmpty() && hasRigTrack(rig, track))
        return anim::sampleKeyframes(c->keyframes, c->kind, c->dimensions, seconds);
    return rigParamValue(rig, track);
}

Value rigMotionOffset(const CameraRig &rig, QStringView param, double seconds)
{
    Value sum = zeroOf(param);
    for (const RigMotionLayer &l : rig.motionLayers)
        if (l.enabled && l.param == param)
            sum = plus(sum, rigTrackValue(rig, rigTrackId(l.param, l.id), seconds), 1.0);
    return sum;
}

CameraRig withoutMotionLayers(const CameraRig &rig)
{
    CameraRig out = rig;
    for (const RigMotionLayer &l : rig.motionLayers)
        out.animation.removeChannel(rigTrackId(l.param, l.id));
    out.motionLayers.clear();
    return out;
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
    if (isMotionTrack(id)) {
        const RigMotionLayer *l = layerOf(r, id);
        return l ? l->value : zeroOf(id);
    }
    if (const double *s = scalarOf(r, id))
        return Value::scalar(*s);
    if (const Vec3 *v = vectorOf(r, id))
        return Value::vec3(*v);
    return {};
}

bool setRigParamValue(CameraRig &rig, QStringView id, const Value &value)
{
    if (isMotionTrack(id)) {
        RigMotionLayer *l = layerOf(rig, id);
        const int dims = zeroOf(id).dimensions;
        if (!l || value.dimensions < dims)
            return false;
        Value v;
        v.dimensions = dims;
        for (int d = 0; d < dims; ++d) {
            if (!std::isfinite(value.v[d]))
                return false;
            v.v[d] = std::clamp(value.v[d], -kRigMaxCoordinate, kRigMaxCoordinate);
        }
        l->value = v;
        return true;
    }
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
    if (!p || !hasRigTrack(rig, id))
        return QStringLiteral("unknown rig value \"%1\"").arg(id.toString());
    if (keys.isEmpty()) {
        rig.animation.removeChannel(id);
        return {};
    }
    std::sort(keys.begin(), keys.end(), [](const Keyframe &a, const Keyframe &b) { return a.time < b.time; });
    anim::Channel c;
    c.property = id.toString();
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
    if (!p || !hasRigTrack(rig, id) || !std::isfinite(time))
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
    CameraRig out = withoutMotionLayers(rig);
    for (const anim::Channel &c : rig.animation.channels()) {
        if (c.keyframes.isEmpty() || isMotionTrack(c.property))
            continue;
        setRigParamValue(out, c.property,
                         anim::sampleKeyframes(c.keyframes, c.kind, c.dimensions, seconds));
    }
    for (const RigMotionLayer &l : rig.motionLayers) {
        if (!l.enabled)
            continue;
        const Value add = rigTrackValue(rig, rigTrackId(l.param, l.id), seconds);
        setRigParamValue(out, l.param, plus(rigParamValue(out, l.param), add, 1.0));
        out.animation.removeChannel(l.param); // the value is the sum now
    }
    clampRig(out);
    return out;
}

CameraRig rigWithTracksOf(const CameraRig &stored, const CameraRig &shown, double seconds)
{
    CameraRig out = shown;
    out.animation = stored.animation;
    out.motionLayers = stored.motionLayers;
    for (const RigMotionLayer &l : stored.motionLayers)
        if (l.enabled)
            setRigParamValue(out, l.param,
                             plus(rigParamValue(shown, l.param), rigMotionOffset(stored, l.param, seconds), -1.0));
    return out;
}

CameraRig rigWithEdit(const CameraRig &stored, const CameraRig &edited, double seconds)
{
    CameraRig out = edited;
    out.animation = stored.animation;
    out.motionLayers = stored.motionLayers;
    const CameraRig shown = rigAtTime(stored, seconds);
    for (const RigParam &p : rigParams()) {
        const bool keyed = isRigParamAnimated(stored, p.id);
        if (!keyed && rigMotionLayers(stored, p.id).isEmpty())
            continue; // `out` already holds the edited value
        const Value was = rigParamValue(shown, p.id);
        const Value now = rigParamValue(edited, p.id);
        bool same = true;
        for (int d = 0; d < p.dimensions; ++d)
            same = same && std::abs(was.v[d] - now.v[d]) < 1e-9;
        // Keyed values keep their keys; the static value stays as stored.
        setRigParamValue(out, p.id, rigParamValue(stored, p.id));
        if (same)
            continue;
        // Preserve multi-revolution angles directly (no wrapping to (-180, 180]).
        // The value's own track takes the change: its layers add theirs on top.
        const Value own = plus(now, rigMotionOffset(stored, p.id, seconds), -1.0);
        if (keyed)
            setRigKey(out, p.id, seconds, own);
        else
            setRigParamValue(out, p.id, own);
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

bool isPathProgressKeyed(const CameraRig &rig)
{
    if (isRigParamAnimated(rig, u"progress"))
        return true;
    for (const RigMotionLayer &l : rig.motionLayers)
        if (l.enabled && l.param == u"progress" && isRigParamAnimated(rig, rigTrackId(l.param, l.id)))
            return true;
    return false;
}

PathKeys rigPathKeys(const CameraRig &rig, const PathContext &context)
{
    return pathKeys(rig.path, context.frameDuration, context.defaultZoom);
}

double rigPathTime(const CameraRig &rig, const PathKeys &keys, double seconds)
{
    if (!isPathProgressKeyed(rig))
        return seconds;
    const double progress = std::clamp(rigAtTime(rig, seconds).progress, 0.0, 100.0) / 100.0;
    return keys.start() + progress * (keys.end() - keys.start());
}

RigPose pathPoseToSpatial(const PathPose &p, const math::CompFrame &frame)
{
    math::AeTransformValues values;
    values.position = p.position;
    values.rotation = {0.0, 0.0, p.roll};
    const Vec3 poi = p.pointOfInterest;
    const math::Transform t = math::aeTransformToSpatial(frame, values, math::AeParenting::TopLevel, &poi);
    RigPose pose;
    pose.position = t.position;
    pose.rotation = t.rotation;
    pose.zoom = p.zoom;
    pose.target = math::aeCompPointToSpatial(frame, poi);
    pose.aimed = true;
    return pose;
}

PathKeys bakeRigKeys(const CameraRig &rig, const Vec3 &targetWorld, const PathContext &context, double first,
                     double last)
{
    return bakePoseKeys(
        [&](double t) -> std::optional<BakeSample> {
            const CameraRig at = rigAtTime(rig, t);
            return BakeSample{rigShownPoseAt(rig, targetWorld, t, context), at.focusDistance, at.aperture};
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
        out.position.append(key(t, Value::vec3(math::spatialPointToAeComp(context.frame, pose.position))));
        out.pointOfInterest.append(key(t, Value::vec3(math::spatialPointToAeComp(context.frame, poi))));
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
        return pathPoseToSpatial(samplePath(keys, rigPathTime(rig, keys, seconds)), context.frame);
    }
    return rigPose(rigAtTime(rig, seconds), targetWorld);
}

RigPose rigShownPoseAt(const CameraRig &rig, const Vec3 &targetWorld, double seconds, const PathContext &context)
{
    return shakenPose(rigPoseAt(rig, targetWorld, seconds, context), rig.shake, seconds, context.frame);
}

} // namespace spatialae::camera
