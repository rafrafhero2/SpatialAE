#include "Sync/NativeRigs.h"

#include "Animation/KeyEditing.h"
#include "Animation/Sampling.h"
#include "Camera/RigAnimation.h"
#include "Sync/AePathCommit.h"
#include "Sync/AeTimeSampling.h"

#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>

#include <algorithm>
#include <cmath>

namespace spatialae::sync {

using anim::Keyframe;
using camera::CameraRig;
using camera::RigMode;
using math::Vec3;

namespace {

constexpr auto kRig = "spatialae:rig=";
constexpr auto kPart = "spatialae:part=";
constexpr auto kMode = "spatialae:mode=";
constexpr auto kLookAt = "spatialae:lookAt";
constexpr auto kFlyStep = "spatialae:flyStep=";
constexpr auto kTarget = "spatialae:target=";
constexpr auto kStash = "spatialae:stash=";
constexpr auto kMotionLayer = "spatialae:motionLayer=";

QString tagValue(const AeLayer &l, const char *prefix)
{
    for (const QString &f : l.flags)
        if (f.startsWith(QLatin1String(prefix)))
            return f.mid(static_cast<qsizetype>(qstrlen(prefix)));
    return {};
}

std::optional<RigPart> partFromName(const QString &name)
{
    for (const RigPart p : {RigPart::Root, RigPart::Pan, RigPart::Azimuth, RigPart::Elevation, RigPart::Head,
                            RigPart::Tilt, RigPart::Mount, RigPart::Camera})
        if (rigPartName(p) == name)
            return p;
    return std::nullopt;
}

// The parts of each mode's chain, parent first (rigLayerChain).
QList<RigPart> chainParts(RigMode mode, bool lookAt)
{
    switch (mode) {
    case RigMode::Free:
        return lookAt ? QList<RigPart>{RigPart::Camera} : QList<RigPart>{RigPart::Root, RigPart::Pan, RigPart::Camera};
    case RigMode::Orbit:
        return {RigPart::Root, RigPart::Azimuth, RigPart::Elevation, RigPart::Camera};
    case RigMode::Advanced:
        return {RigPart::Root, RigPart::Azimuth, RigPart::Elevation, RigPart::Head, RigPart::Camera};
    case RigMode::Path:
        break;
    }
    return {};
}

// Where the rig's point controls live.
struct PointMap
{
    QString control; // "position", "targetPoint"
    RigPart part;
    AeEditProperty property;
};

QList<PointMap> pointMaps(RigMode mode, bool lookAt)
{
    if (mode == RigMode::Free)
        return lookAt ? QList<PointMap>{{QStringLiteral("position"), RigPart::Camera, AeEditProperty::Position},
                                        {QStringLiteral("targetPoint"), RigPart::Camera, AeEditProperty::AnchorPoint}}
                      : QList<PointMap>{{QStringLiteral("position"), RigPart::Root, AeEditProperty::Position}};
    if (mode == RigMode::Orbit || mode == RigMode::Advanced)
        return {{QStringLiteral("targetPoint"), RigPart::Root, AeEditProperty::Position}};
    return {};
}

const AeLayer *layerById(const AeCompSnapshot &snap, qint64 id)
{
    for (const AeLayer &l : snap.layers)
        if (l.id == id)
            return &l;
    return nullptr;
}

double componentOf(const AeProperty &p, int dimension)
{
    if (dimension < 0)
        return p.scalar();
    if (p.separated && dimension < p.dimensions.size() && !p.dimensions[dimension].value.isEmpty())
        return p.dimensions[dimension].value.first();
    return dimension < p.value.size() ? p.value[dimension] : 0.0;
}

QList<AeKeyframe> keysOf(const AeProperty &p, int dimension)
{
    if (p.separated)
        return dimension >= 0 && dimension < p.dimensions.size() ? p.dimensions[dimension].keyframes
                                                                 : QList<AeKeyframe>{};
    return p.keyframes;
}

anim::Value vec3Value(const Vec3 &v)
{
    return anim::Value::vec3(v);
}

bool near(double a, double b)
{
    return std::abs(a - b) <= 1e-9 * std::max({1.0, std::abs(a), std::abs(b)});
}

bool nearVec(const Vec3 &a, const Vec3 &b)
{
    return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

QString aeInterpolationName(anim::Interpolation i)
{
    switch (i) {
    case anim::Interpolation::Bezier: return QStringLiteral("bezier");
    case anim::Interpolation::Hold: return QStringLiteral("hold");
    case anim::Interpolation::Linear: break;
    }
    return QStringLiteral("linear");
}

QList<AeEase> aeEases(const QList<anim::TemporalEase> &eases)
{
    QList<AeEase> out;
    for (const anim::TemporalEase &e : eases)
        out.append({e.speed, std::clamp(e.influence, 0.1, 100.0)});
    return out;
}

std::optional<AeTime> frameTimeOf(double seconds, const std::optional<AeTime> &fd)
{
    if (!fd || fd->value <= 0 || fd->scale <= 0 || !std::isfinite(seconds))
        return std::nullopt;
    const qint64 frames = std::llround(seconds / fd->seconds());
    return AeTime{frames * fd->value, fd->scale};
}

// Replaces the keys of `target` with `keys` (AE units already). No keys:
// the property is left unkeyed at `staticValue`.
QString replaceKeys(AeEditSession &s, const AeTarget &target, const QList<Keyframe> &keys, bool spatial,
                    const QList<double> &staticValue, const NativeRigWrite &w)
{
    for (const AeKeyframe &k : s.keyframes(target))
        if (const QString why = s.deleteKey(target, k.t); !why.isEmpty())
            return why;
    if (keys.isEmpty())
        return s.setValue(target, staticValue);
    std::optional<AeTime> last;
    for (const Keyframe &k : keys) {
        const std::optional<AeTime> t = frameTimeOf(k.time, w.frameDuration);
        if (!t)
            return QStringLiteral("keyframes need the comp's exact frame duration (read it with the current Bridge)");
        if (last && !(*last < *t)) {
            if (w.notes)
                *w.notes << QStringLiteral("two keys in one frame were merged");
            continue;
        }
        last = t;
        QList<double> v;
        for (int d = 0; d < k.value.dimensions; ++d)
            v << k.value.v[d];
        if (const QString why = s.setKey(target, *t, v); !why.isEmpty())
            return why;
        AeKeyInterpolation i;
        i.in = aeInterpolationName(k.inInterpolation);
        i.out = aeInterpolationName(k.outInterpolation);
        i.inEase = aeEases(k.inEase);
        i.outEase = aeEases(k.outEase);
        i.temporalContinuous = k.temporalContinuous;
        i.temporalAutoBezier = k.temporalAutoBezier;
        if (spatial) {
            i.inTangent = {k.inTangent.x, k.inTangent.y, k.inTangent.z};
            i.outTangent = {k.outTangent.x, k.outTangent.y, k.outTangent.z};
            i.spatialContinuous = k.spatialContinuous;
        }
        if (const QString why = s.setInterpolation(target, *t, i); !why.isEmpty())
            return why;
    }
    return {};
}

// Rig point keys (per-axis, SpatialAe space) as AE spatial keys (comp space,
// straight paths between keys). Exact when the axes share one ease.
QList<Keyframe> pointKeysToAe(const QList<Keyframe> &keys, const math::CompFrame &comp, bool *approximate)
{
    QList<Keyframe> out;
    for (const Keyframe &k : keys) {
        Keyframe a = k;
        a.value = vec3Value(math::spatialPointToAeComp(comp, {k.value.v[0], k.value.v[1], k.value.v[2]}));
        a.inTangent = a.outTangent = {};
        a.spatialContinuous = false;
        a.spatialAutoBezier = false;
        const auto one = [&](const QList<anim::TemporalEase> &eases) -> QList<anim::TemporalEase> {
            if (eases.isEmpty())
                return {};
            anim::TemporalEase e = eases.first();
            bool same = true;
            for (const anim::TemporalEase &x : eases)
                same = same && near(x.influence, e.influence) && near(x.speed, 0.0) == near(e.speed, 0.0);
            // Speed along the path: AE's units are comp pixels per second.
            double speed2 = 0.0;
            const Vec3 a3 = math::spatialOffsetToAe(comp, {eases.value(0).speed, eases.value(1).speed,
                                                        eases.value(2).speed});
            speed2 = a3.x * a3.x + a3.y * a3.y + a3.z * a3.z;
            if (!same || !near(eases.first().speed, 0.0))
                *approximate = true;
            e.speed = std::sqrt(speed2);
            return {e};
        };
        const bool easedIn = k.inInterpolation == anim::Interpolation::Bezier;
        const bool easedOut = k.outInterpolation == anim::Interpolation::Bezier;
        a.inEase = easedIn ? one(k.inEase) : QList<anim::TemporalEase>{};
        a.outEase = easedOut ? one(k.outEase) : QList<anim::TemporalEase>{};
        out.append(a);
    }
    return out;
}

// AE spatial keys as rig point keys: values and timing; the path's curve
// and the single ease are not per-axis (used for key times and diamonds).
QList<Keyframe> pointKeysFromAe(const QList<AeKeyframe> &keys, const math::CompFrame &comp)
{
    QList<Keyframe> out = aeKeysToAnim(keys, anim::ChannelKind::Spatial);
    for (Keyframe &k : out) {
        k.value = vec3Value(math::aeCompPointToSpatial(comp, {k.value.v[0], k.value.v[1], k.value.v[2]}));
        const auto three = [](const QList<anim::TemporalEase> &e) {
            return e.isEmpty() ? e : QList<anim::TemporalEase>{e.first(), e.first(), e.first()};
        };
        k.inEase = three(k.inEase);
        k.outEase = three(k.outEase);
        k.inTangent = k.outTangent = {};
    }
    return out;
}

QJsonArray keysJson(const QList<Keyframe> &keys)
{
    QJsonArray a;
    for (const Keyframe &k : keys) {
        QJsonArray v;
        for (int d = 0; d < k.value.dimensions; ++d)
            v.push_back(k.value.v[d]);
        const auto eases = [](const QList<anim::TemporalEase> &e) {
            QJsonArray out;
            for (const anim::TemporalEase &x : e)
                out.push_back(QJsonArray{x.speed, x.influence});
            return out;
        };
        a.push_back(QJsonObject{{QStringLiteral("t"), k.time},
                                {QStringLiteral("v"), v},
                                {QStringLiteral("in"), aeInterpolationName(k.inInterpolation)},
                                {QStringLiteral("out"), aeInterpolationName(k.outInterpolation)},
                                {QStringLiteral("ie"), eases(k.inEase)},
                                {QStringLiteral("oe"), eases(k.outEase)}});
    }
    return a;
}

QList<Keyframe> keysFromJson(const QJsonArray &a)
{
    QList<Keyframe> out;
    for (const QJsonValue &x : a) {
        const QJsonObject o = x.toObject();
        Keyframe k;
        k.time = o.value(QStringLiteral("t")).toDouble();
        const QJsonArray v = o.value(QStringLiteral("v")).toArray();
        k.value.dimensions = static_cast<int>(std::clamp<qsizetype>(v.size(), 1, 3));
        for (int d = 0; d < k.value.dimensions; ++d)
            k.value.v[d] = v[d].toDouble();
        anim::interpolationFromName(o.value(QStringLiteral("in")).toString(), &k.inInterpolation);
        anim::interpolationFromName(o.value(QStringLiteral("out")).toString(), &k.outInterpolation);
        const auto eases = [](const QJsonArray &e) {
            QList<anim::TemporalEase> out;
            for (const QJsonValue &y : e)
                out.append({y.toArray().at(0).toDouble(), y.toArray().at(1).toDouble()});
            return out;
        };
        k.inEase = eases(o.value(QStringLiteral("ie")).toArray());
        k.outEase = eases(o.value(QStringLiteral("oe")).toArray());
        if (std::isfinite(k.time))
            out.append(k);
    }
    return out;
}

QStringList cameraTags(const QString &rigId, const CameraRig &rig, const QJsonObject &stash)
{
    QStringList t{QLatin1String(kRig) + rigId, QLatin1String(kPart) + rigPartName(RigPart::Camera),
                  QLatin1String(kMode) + camera::rigModeName(rig.mode),
                  QLatin1String(kFlyStep) + QString::number(rig.flyStep, 'g', 17)};
    if (rig.mode == RigMode::Free && rig.lookAt)
        t << QLatin1String(kLookAt);
    if (rig.target.layerId > 0)
        t << QLatin1String(kTarget) + QString::number(rig.target.layerId);
    if (!stash.isEmpty())
        t << QLatin1String(kStash) + QString::fromUtf8(QJsonDocument(stash).toJson(QJsonDocument::Compact));
    return t;
}

using ControlTarget = NativeControl;

// The rig's own control maps: the camera's tilt may be on a null of its own.
QList<RigControlMap> controlMaps(const NativeRig &info, const math::CompFrame &comp)
{
    QList<RigControlMap> maps = rigControlMaps(info.mode, info.lookAt, comp);
    if (info.layer(RigPart::Tilt) != 0)
        for (RigControlMap &m : maps)
            if (m.part == RigPart::Camera && m.property == AeEditProperty::RotationX)
                m.part = RigPart::Tilt;
    if (info.layer(RigPart::Mount) != 0) // it has what the camera would have
        for (RigControlMap &m : maps)
            if (m.part == RigPart::Camera
                && (m.property == AeEditProperty::Position || m.property == AeEditProperty::RotationX
                    || m.property == AeEditProperty::RotationZ))
                m.part = RigPart::Mount;
    return maps;
}

QList<ControlTarget> controlTargets(const NativeRig &info, const math::CompFrame &comp)
{
    QList<ControlTarget> out;
    for (const RigControlMap &m : controlMaps(info, comp)) {
        const qint64 id = info.layer(m.part);
        if (id == 0)
            continue;
        // Position components are separated dimensions (rigLayerChain).
        out.append({m.control, AeTarget{id, m.property, m.dimension}, m.a, m.b, false});
    }
    for (const PointMap &p : pointMaps(info.mode, info.lookAt))
        if (const qint64 id = info.layer(p.part))
            out.append({p.control, AeTarget{id, p.property, -1}, 1.0, 0.0, true});
    return out;
}

// --- Values summed on the camera -------------------------------------------------
// One track of a sum: its keys, or its static value.
struct SumTrack
{
    QList<Keyframe> keys;
    anim::Value fixed;
    double sign = 1.0;
};

SumTrack sumTrack(const CameraRig &rig, const QString &track, double sign = 1.0)
{
    return {camera::rigKeys(rig, track), camera::rigParamValue(rig, track), sign};
}

QList<SumTrack> layerTracks(const CameraRig &rig, const char *param, double sign = 1.0)
{
    QList<SumTrack> out;
    for (const camera::RigMotionLayer &m : rig.motionLayers)
        if (m.enabled && m.param == QLatin1String(param))
            out << sumTrack(rig, camera::rigTrackId(m.param, m.id), sign);
    return out;
}

// Keys of the sum of `tracks`; none when no track is keyed. One keyed track
// keeps its keys and eases; straight ones keep a key at each key time. The
// sum of eased tracks is not an eased track: one key per frame (`perFrame`).
QList<Keyframe> sumKeys(const QList<SumTrack> &tracks, int dimensions, double frame, bool *perFrame)
{
    QList<const SumTrack *> keyed;
    bool straight = true;
    for (const SumTrack &t : tracks) {
        if (t.keys.isEmpty())
            continue;
        keyed << &t;
        for (const Keyframe &k : t.keys)
            straight = straight && k.inInterpolation == anim::Interpolation::Linear
                       && k.outInterpolation == anim::Interpolation::Linear;
    }
    if (keyed.isEmpty())
        return {};
    if (keyed.size() == 1) {
        QList<Keyframe> out = anim::affineKeys(keyed.first()->keys, keyed.first()->sign, 0.0);
        for (Keyframe &k : out)
            for (const SumTrack &t : tracks)
                if (t.keys.isEmpty())
                    for (int d = 0; d < dimensions; ++d)
                        k.value.v[d] += t.sign * t.fixed.v[d];
        return out;
    }
    QList<double> times;
    if (straight) {
        for (const SumTrack *t : keyed)
            for (const Keyframe &k : t->keys)
                times << k.time;
        std::sort(times.begin(), times.end());
        times.erase(std::unique(times.begin(), times.end(), [](double a, double b) { return b - a < 1e-6; }),
                    times.end());
    } else {
        double first = keyed.first()->keys.first().time, last = first;
        for (const SumTrack *t : keyed) {
            first = std::min(first, t->keys.first().time);
            last = std::max(last, t->keys.last().time);
        }
        if (!(frame > 0.0))
            return {};
        *perFrame = true;
        const auto f0 = static_cast<qint64>(std::floor(first / frame + 1e-6));
        const auto f1 = static_cast<qint64>(std::ceil(last / frame - 1e-6));
        for (qint64 f = f0; f <= f1; ++f)
            times << static_cast<double>(f) * frame;
    }
    QList<Keyframe> out;
    for (const double time : std::as_const(times)) {
        Keyframe k;
        k.time = time;
        k.value.dimensions = dimensions;
        for (const SumTrack &t : tracks) {
            const anim::Value v = t.keys.isEmpty()
                                      ? t.fixed
                                      : anim::sampleKeyframes(t.keys, anim::ChannelKind::Generic, dimensions, time);
            for (int d = 0; d < dimensions; ++d)
                k.value.v[d] += t.sign * v.v[d];
        }
        out << k;
    }
    return out;
}

// `rig` with the keys the camera layer gets for the values whose motion
// layers no null can carry (isRigMotionOnCamera), and for the point of
// interest of a look-at rig, which takes back what its position nulls add.
CameraRig withCameraSums(const CameraRig &rig, const NativeRigWrite &w, QString *why)
{
    CameraRig out = rig;
    const double frame = w.frameDuration ? w.frameDuration->seconds() : 0.0;
    for (const char *param : {"zoom", "focusDistance", "aperture", "roll", "targetPoint"}) {
        if (!isRigMotionOnCamera(rig.mode, rig.lookAt, QString::fromLatin1(param)))
            continue;
        const QString id = QLatin1String(param);
        QList<SumTrack> tracks = layerTracks(rig, param);
        if (id == QLatin1String("targetPoint"))
            tracks << layerTracks(rig, "position", -1.0);
        if (tracks.isEmpty())
            continue;
        tracks.prepend(sumTrack(rig, id));
        const bool anyKeys = std::any_of(tracks.cbegin(), tracks.cend(), [](const SumTrack &t) { return !t.keys.isEmpty(); });
        if (!anyKeys)
            continue; // the static values are in the chain (rigLayerChain)
        bool perFrame = false;
        const QList<Keyframe> keys = sumKeys(tracks, camera::rigParam(id)->dimensions, frame, &perFrame);
        if (keys.isEmpty()) {
            *why = QStringLiteral("stacked %1 layers need the comp's exact frame duration (read it with the current "
                                  "Bridge)")
                       .arg(camera::rigParam(id)->label);
            return out;
        }
        if (const QString e = camera::setRigKeys(out, id, keys); !e.isEmpty()) {
            *why = e;
            return out;
        }
        if (perFrame && w.notes)
            *w.notes << QStringLiteral("the stacked eases of %1 on \"%2\" became one key per frame on the camera: "
                                       "a null cannot carry that value")
                            .arg(id == QLatin1String("targetPoint") ? QStringLiteral("the Point of Interest")
                                                                    : camera::rigParam(id)->label,
                                 rig.name);
    }
    return out;
}

// A value of the camera itself with what its unkeyed motion layers add.
double withStaticLayers(const CameraRig &rig, const char *param, double value)
{
    for (const camera::RigMotionLayer &m : rig.motionLayers)
        if (m.enabled && m.param == QLatin1String(param))
            value += m.value.v[0];
    return value;
}

// Depth of field of a Path rig's camera, which has no nulls: the values, or
// the keys of the values and their motion layers.
QString writePathLens(AeEditSession &s, qint64 camId, const CameraRig &rig, const NativeRigWrite &w)
{
    if (!rig.depthOfField)
        return {};
    QString why = s.setValue({camId, AeEditProperty::DepthOfField, -1}, {1.0});
    if (!why.isEmpty())
        return why;
    const CameraRig summed = withCameraSums(rig, w, &why);
    const std::tuple<const char *, AeEditProperty, double> values[] = {
        {"focusDistance", AeEditProperty::FocusDistance, rig.focusDistance},
        {"aperture", AeEditProperty::Aperture, rig.aperture}};
    for (const auto &[param, property, value] : values) {
        if (!why.isEmpty())
            return why;
        const AeTarget target{camId, property, -1};
        const QList<Keyframe> keys = camera::rigKeys(summed, QString::fromLatin1(param));
        why = keys.isEmpty() ? s.setValue(target, {withStaticLayers(rig, param, value)})
                             : replaceKeys(s, target, keys, false, {}, w);
    }
    return why;
}

// The motion layers' keys, each on its own null, easing kept per axis.
QString writeMotionKeys(AeEditSession &s, const CameraRig &rig, const QHash<QString, qint64> &nullOf,
                        const math::CompFrame &comp, const NativeRigWrite &w)
{
    for (auto it = nullOf.cbegin(); it != nullOf.cend(); ++it) {
        const QList<Keyframe> keys = camera::rigKeys(rig, it.key());
        const camera::RigMotionLayer *m = camera::rigMotionLayer(rig, it.key());
        if (keys.isEmpty() || !m)
            continue;
        const QList<RigControlMap> maps = rigMotionMaps(m->param, comp);
        for (int d = 0; d < maps.size(); ++d) {
            QList<Keyframe> own = keys;
            if (maps.size() > 1) {
                for (Keyframe &k : own) {
                    k.value = anim::Value::scalar(k.value.v[d]);
                    const auto axis = [&](QList<anim::TemporalEase> &e) {
                        if (!e.isEmpty())
                            e = {e.value(d, e.last())};
                    };
                    axis(k.inEase);
                    axis(k.outEase);
                }
            }
            const AeTarget target{it.value(), maps[d].property, maps[d].dimension};
            if (const QString why = replaceKeys(s, target, anim::affineKeys(own, maps[d].a, 0.0), false, {}, w);
                !why.isEmpty())
                return why;
        }
    }
    return {};
}

} // namespace

qint64 NativeRig::layer(RigPart part) const
{
    for (const auto &[p, layerId] : layers)
        if (p == part)
            return layerId;
    return 0;
}

QList<qint64> NativeRig::layerIds() const
{
    QList<qint64> out;
    for (const auto &l : layers)
        out << l.second;
    return out;
}

QString nativeRigOf(const AeLayer &layer)
{
    // A native layer, or an After Effects layer of a committed rig (its tags
    // are SpatialAe's, kept beside it: AeEditSession::setNativeTags).
    return tagValue(layer, kRig);
}

bool isBakedOutputLayer(const AeLayer &layer)
{
    return layer.flags.contains(QLatin1String(kBakedOutputTag));
}

QList<NativeRig> nativeRigs(const AeCompSnapshot &snapshot)
{
    QList<NativeRig> out;
    // Native layers are listed newest first (AE puts new layers on top):
    // walk from the bottom so rigs come in creation order.
    QHash<QString, QHash<RigPart, qint64>> parts;
    QList<const AeLayer *> cameras;
    for (qsizetype i = snapshot.layers.size() - 1; i >= 0; --i) {
        const AeLayer &l = snapshot.layers[i];
        const QString rig = nativeRigOf(l);
        const std::optional<RigPart> part = partFromName(tagValue(l, kPart));
        if (rig.isEmpty() || !part)
            continue;
        parts[rig].insert(*part, l.id);
        if (*part == RigPart::Camera && l.isCamera())
            cameras.append(&l);
    }
    for (const AeLayer *cam : cameras) {
        NativeRig r;
        r.id = tagValue(*cam, kRig);
        if (!camera::rigModeFromName(tagValue(*cam, kMode), &r.mode) || r.mode == RigMode::Path)
            continue;
        r.lookAt = cam->flags.contains(QLatin1String(kLookAt));
        if (r.mode != RigMode::Free)
            r.lookAt = false;
        bool ok = false;
        const double fly = tagValue(*cam, kFlyStep).toDouble(&ok);
        if (ok && std::isfinite(fly) && fly > 0.0)
            r.flyStep = fly;
        r.targetLayer = tagValue(*cam, kTarget).toLongLong();
        const QString stash = tagValue(*cam, kStash);
        if (!stash.isEmpty())
            r.stash = QJsonDocument::fromJson(stash.toUtf8()).object();
        const QHash<RigPart, qint64> have = parts.value(r.id);
        bool complete = true;
        qint64 parent = 0;
        // The nulls of the rig's motion layers may stand between its parts.
        const auto parentPart = [&](const AeLayer &l) {
            qint64 id = l.parentId;
            for (qsizetype steps = 0; id != 0 && steps < snapshot.layers.size(); ++steps) {
                const AeLayer *p = layerById(snapshot, id);
                if (!p || nativeRigOf(*p) != r.id || tagValue(*p, kPart) != rigPartName(RigPart::Motion))
                    break;
                id = p->parentId;
            }
            return id;
        };
        QList<RigPart> wanted = chainParts(r.mode, r.lookAt);
        if (have.contains(RigPart::Tilt))
            wanted.insert(wanted.size() - 1, RigPart::Tilt);
        if (have.contains(RigPart::Mount))
            wanted.insert(wanted.size() - 1, RigPart::Mount);
        for (const RigPart p : std::as_const(wanted)) {
            const qint64 id = have.value(p);
            const AeLayer *l = id ? layerById(snapshot, id) : nullptr;
            // The chain must still be a chain: each part under the one before.
            if (!l || (parent != 0 && parentPart(*l) != parent)) {
                complete = false;
                break;
            }
            if (r.layers.isEmpty())
                r.parentLayer = parentPart(*l);
            r.layers.append({p, id});
            parent = id;
        }
        if (complete)
            out.append(r);
    }
    return out;
}

std::optional<CameraRig> readNativeRig(const AeCompSnapshot &sampled, const AeCompSnapshot &keyed, const NativeRig &info,
                                       const math::CompFrame &comp)
{
    const AeLayer *cam = layerById(sampled, info.cameraLayer());
    if (!cam || !comp.isValid())
        return std::nullopt;
    CameraRig r;
    r.id = info.id;
    r.name = cam->displayName();
    r.mode = info.mode;
    r.lookAt = info.lookAt;
    r.flyStep = info.flyStep;
    r.target.layerId = info.targetLayer;
    r.zoom = cam->zoom.scalar(r.zoom);
    r.depthOfField = cam->depthOfField.scalar() > 0.5;
    r.focusDistance = cam->focusDistance.scalar(r.focusDistance);
    r.aperture = cam->aperture.scalar(r.aperture);
    const auto keyedLayer = [&](qint64 id) { return layerById(keyed, id); };

    for (const RigControlMap &m : controlMaps(info, comp)) {
        const AeLayer *l = layerById(sampled, info.layer(m.part));
        if (!l)
            return std::nullopt;
        const double ae = componentOf(aeLayerProperty(*l, m.property), m.dimension);
        anim::Value v = anim::Value::scalar((ae - m.b) / m.a);
        camera::setRigParamValue(r, m.control, v);
        if (const AeLayer *k = keyedLayer(l->id)) {
            const QList<AeKeyframe> keys = keysOf(aeLayerProperty(*k, m.property), m.dimension);
            if (!keys.isEmpty())
                camera::setRigKeys(r, m.control,
                                   anim::affineKeys(aeKeysToAnim(keys, anim::ChannelKind::Generic), 1.0 / m.a,
                                                    -m.b / m.a));
        }
    }
    for (const PointMap &p : pointMaps(info.mode, info.lookAt)) {
        const AeLayer *l = layerById(sampled, info.layer(p.part));
        if (!l)
            return std::nullopt;
        const Vec3 point = math::aeCompPointToSpatial(comp, aeLayerProperty(*l, p.property).vec3());
        camera::setRigParamValue(r, p.control, vec3Value(point));
        if (const AeLayer *k = keyedLayer(l->id)) {
            const QList<AeKeyframe> keys = aeLayerProperty(*k, p.property).keyframes;
            if (!keys.isEmpty())
                camera::setRigKeys(r, p.control, pointKeysFromAe(keys, comp));
        }
    }
    // Keys waiting for another mode.
    for (auto it = info.stash.constBegin(); it != info.stash.constEnd(); ++it)
        if (!camera::isRigParamAnimated(r, it.key()))
            camera::setRigKeys(r, it.key(), keysFromJson(it.value().toArray()));
    return r;
}

namespace {

QString writeControl(AeEditSession &s, const ControlTarget &c, const CameraRig &before, const CameraRig &after,
                     const math::CompFrame &comp, const NativeRigWrite &w)
{
    const QList<Keyframe> keysBefore = camera::rigKeys(before, c.control);
    const QList<Keyframe> keysAfter = camera::rigKeys(after, c.control);
    const anim::Value vb = camera::rigParamValue(before, c.control);
    const anim::Value va = camera::rigParamValue(after, c.control);
    const bool valueChanged = c.point ? !nearVec({vb.v[0], vb.v[1], vb.v[2]}, {va.v[0], va.v[1], va.v[2]})
                                      : !near(vb.v[0], va.v[0]);
    const bool keysChanged = keysBefore != keysAfter;
    if (!valueChanged && !keysChanged)
        return {};
    QList<double> ae;
    if (c.point) {
        const Vec3 p = math::spatialPointToAeComp(comp, {va.v[0], va.v[1], va.v[2]});
        ae = {p.x, p.y, p.z};
    } else {
        ae = {c.a * va.v[0] + c.b};
    }
    if (keysChanged) {
        if (c.point) {
            bool approximate = false;
            const QList<Keyframe> keys = pointKeysToAe(keysAfter, comp, &approximate);
            if (approximate && w.notes)
                *w.notes << QStringLiteral("the %1 keys of \"%2\" became After Effects spatial keys approximately "
                                           "(their axes had different eases)")
                                .arg(c.control, after.name);
            return replaceKeys(s, c.target, keys, true, ae, w);
        }
        return replaceKeys(s, c.target, anim::affineKeys(keysAfter, c.a, c.b), false, ae, w);
    }
    // A value: on a keyed property it is a key at the playhead.
    if (!s.keyframes(c.target).isEmpty()) {
        if (!w.now)
            return QStringLiteral("keyframes need the comp's exact time: read it with the current Bridge");
        return s.setKey(c.target, *w.now, ae);
    }
    return s.setValue(c.target, ae);
}

QString createLayers(AeEditSession &s, const CameraRig &rig, const Vec3 &targetWorld, const math::CompFrame &comp,
                     const NativeRigWrite &w, const QJsonObject &stash, const RigRootTransform &root = {},
                     qint64 rootParent = 0)
{
    if (rig.mode == RigMode::Path)
        return QStringLiteral("a Path rig is not made of layers yet");
    if (!w.nextId)
        return QStringLiteral("no native ids to give out");
    CameraRig placed = rig;
    if (placed.mode != RigMode::Free || placed.lookAt)
        placed.target.point = targetWorld;
    const RigChain chain = rigLayerChain(placed, targetWorld, comp, root);
    if (!chain.ok)
        return QStringLiteral("the rig cannot be made of layers");
    QList<qint64> ids;
    for (qsizetype i = 0; i < chain.layers.size(); ++i)
        ids << (*w.nextId)--;
    QString why = createRigLayers(s, chain, ids, rig.name.trimmed().isEmpty() ? QStringLiteral("Rig") : rig.name);
    if (!why.isEmpty())
        return why;
    // Under the parent the rig had, where it is now.
    if (rootParent != 0)
        why = s.setParent(ids.first(), rootParent, AeParentMode::KeepPosition);
    // Tags: the rig and its parts; the camera holds the settings.
    QHash<QString, qint64> nullOf; // motion track -> its null
    for (qsizetype i = 0; i < chain.layers.size() && why.isEmpty(); ++i) {
        const RigPart part = chain.layers[i].part;
        if (part == RigPart::Camera) {
            why = s.setNativeTags(ids[i], cameraTags(rig.id, placed, stash));
            continue;
        }
        QStringList tags{QLatin1String(kRig) + rig.id, QLatin1String(kPart) + rigPartName(part)};
        if (part == RigPart::Motion) {
            const QString &track = chain.layers[i].motionTrack;
            tags << QLatin1String(kMotionLayer) + track;
            nullOf.insert(track, ids[i]);
        }
        why = s.setNativeTags(ids[i], tags);
    }
    const qint64 camId = ids.last();
    // Lens values the chain does not set, with their layers' static values.
    if (why.isEmpty() && rig.depthOfField)
        why = s.setValue({camId, AeEditProperty::DepthOfField, -1}, {1.0});
    if (why.isEmpty())
        why = s.setValue({camId, AeEditProperty::FocusDistance, -1}, {withStaticLayers(rig, "focusDistance", rig.focusDistance)});
    if (why.isEmpty())
        why = s.setValue({camId, AeEditProperty::Aperture, -1}, {withStaticLayers(rig, "aperture", rig.aperture)});
    if (!why.isEmpty())
        return why;
    // Keys: the layers' on their nulls, the rig's own as changes from an
    // unkeyed rig.
    if (why = writeMotionKeys(s, rig, nullOf, comp, w); !why.isEmpty())
        return why;
    const CameraRig summed = withCameraSums(rig, w, &why);
    if (!why.isEmpty())
        return why;
    const AeCompSnapshot snap = s.preview();
    const QList<NativeRig> made = nativeRigs(snap);
    const auto it = std::find_if(made.cbegin(), made.cend(), [&](const NativeRig &r) { return r.id == rig.id; });
    if (it == made.cend())
        return QStringLiteral("the rig's layers did not form a rig");
    std::optional<CameraRig> unkeyed = readNativeRig(snap, snap, *it, comp);
    if (!unkeyed)
        return QStringLiteral("the rig's layers could not be read back");
    unkeyed->animation.clear();
    CameraRig keyed = *unkeyed;
    keyed.animation = summed.animation;
    QJsonObject waiting = stash;
    for (const anim::Channel &c : summed.animation.channels()) {
        bool used = camera::isMotionTrack(c.property);
        for (const ControlTarget &t : controlTargets(*it, comp))
            used = used || t.control == c.property;
        if (!used && !c.keyframes.isEmpty())
            waiting.insert(c.property, keysJson(c.keyframes));
    }
    for (const ControlTarget &t : controlTargets(*it, comp)) {
        waiting.remove(t.control);
        if (camera::rigKeys(keyed, t.control).isEmpty())
            continue;
        if (const QString e = writeControl(s, t, *unkeyed, keyed, comp, w); !e.isEmpty())
            return e;
    }
    if (waiting != stash)
        return s.setNativeTags(camId, cameraTags(rig.id, placed, waiting));
    return {};
}

} // namespace

QString createNativeRig(AeEditSession &session, const CameraRig &rig, const Vec3 &targetWorld,
                        const math::CompFrame &comp, const NativeRigWrite &write)
{
    const quint64 before = session.lastUndoSerial();
    const bool ownGroup = !session.inGroup();
    if (ownGroup)
        session.beginGroup();
    const QString why = createLayers(session, rig, targetWorld, comp, write, {});
    if (ownGroup) {
        session.endGroup();
        if (!why.isEmpty() && session.lastUndoSerial() != before)
            session.undo();
    }
    return why;
}

namespace {

// A trimmed rig: the layers made for it start and end where its bar does.
QString trimNewLayers(AeEditSession &s, const CameraRig &rig, const QList<qint64> &ids, const NativeRigWrite &w)
{
    const double compDuration = s.base().comp.duration;
    const auto [in, out] = camera::rigSpan(rig, compDuration);
    const double frame = w.frameDuration ? w.frameDuration->seconds() : 0.0;
    const double near = frame > 0.0 ? frame * 0.5 : 1e-3;
    if (in < near && out > compDuration - near)
        return {}; // the whole comp, as After Effects makes a new layer
    if (!w.frameDuration || !(frame > 0.0))
        return QStringLiteral("a trimmed rig needs the comp's exact frame rate: read it with the current Bridge");
    const qint64 last = std::max<qint64>(1, std::llround(std::floor(compDuration / frame + 1e-6)));
    const qint64 first = std::clamp<qint64>(std::llround(in / frame), 0, last - 1);
    const qint64 end = std::clamp<qint64>(std::llround(out / frame), first + 1, last);
    const AeTime fd = *w.frameDuration;
    for (const qint64 id : ids)
        if (const QString why = s.setNewLayerSpan(id, {first * fd.value, fd.scale}, {(end - first) * fd.value, fd.scale});
            !why.isEmpty())
            return why;
    return {};
}

} // namespace

namespace {

// Where the frames of the rig's bar are, for a motion baked frame by frame.
QList<AeTime> bakeFrames(const AeEditSession &s, const CameraRig &rig, const NativeRigWrite &w, QString *why)
{
    const double fd = w.frameDuration ? w.frameDuration->seconds() : 0.0;
    if (!(fd > 0.0)) {
        *why = QStringLiteral("a baked shake needs the comp's exact frame rate: read it with the current Bridge");
        return {};
    }
    const auto [in, out] = camera::rigSpan(rig, s.base().comp.duration);
    const auto first = static_cast<qint64>(std::ceil(in / fd - 1e-6));
    const auto last = static_cast<qint64>(std::floor(out / fd + 1e-6));
    if (last <= first) {
        *why = QStringLiteral("\"%1\" is shorter than a frame").arg(rig.name);
        return {};
    }
    if (last - first > kMaxBakedFrames) {
        *why = QStringLiteral("the shake of \"%1\" would be %2 frames; %3 is the most a commit bakes. Trim the rig, or "
                              "commit the shake as a wiggle() expression")
                   .arg(rig.name)
                   .arg(last - first + 1)
                   .arg(kMaxBakedFrames);
        return {};
    }
    QList<AeTime> times;
    times.reserve(last - first + 1);
    for (qint64 f = first; f <= last; ++f)
        times << AeTime{f * w.frameDuration->value, w.frameDuration->scale};
    return times;
}

// Far below what is visible, and it keeps a long bake's request small.
double rounded(double v)
{
    return std::round(v * 1e5) / 1e5;
}

const AeEditProperty kShakeRotations[] = {AeEditProperty::RotationX, AeEditProperty::RotationY, AeEditProperty::RotationZ};

// wiggle() on the camera's Position and X/Y/Z Rotation. With a seed, each
// property gets its own: seedRandom(n, true) with one n would make After
// Effects move them all alike.
QString writeWiggle(AeEditSession &s, qint64 camId, const camera::CameraShake &shake)
{
    if (shake.amplitude > 0.0)
        if (const QString why = s.setWiggle({camId, AeEditProperty::Position, -1},
                                            {shake.frequency, shake.amplitude, shake.seed * 4});
            !why.isEmpty())
            return why;
    if (shake.rotation > 0.0)
        for (int i = 0; i < 3; ++i)
            if (const QString why = s.setWiggle({camId, kShakeRotations[i], -1},
                                                {shake.frequency, shake.rotation, shake.seed > 0 ? shake.seed * 4 + i + 1 : 0});
                !why.isEmpty())
                return why;
    return {};
}

// The shake of a camera under its Mount: keys on every frame, or wiggle().
QString writeShake(AeEditSession &s, qint64 camId, const CameraRig &rig, const NativeRigWrite &w)
{
    if (rig.shake.commit == camera::ShakeCommit::Wiggle)
        return writeWiggle(s, camId, rig.shake);
    QString why;
    const QList<AeTime> times = bakeFrames(s, rig, w, &why);
    if (!why.isEmpty())
        return why;
    QList<std::pair<AeTime, QList<double>>> position, rotation[3];
    for (const AeTime &t : times) {
        const camera::ShakeOffset o = camera::shakeAt(rig.shake, t.seconds());
        position.append({t, {rounded(o.position.x), rounded(o.position.y), rounded(o.position.z)}});
        const double r[3] = {o.rotation.x, o.rotation.y, o.rotation.z};
        for (int i = 0; i < 3; ++i)
            rotation[i].append({t, {rounded(r[i])}});
    }
    if (rig.shake.amplitude > 0.0)
        why = s.setLinearKeys({camId, AeEditProperty::Position, -1}, position);
    for (int i = 0; i < 3 && why.isEmpty() && rig.shake.rotation > 0.0; ++i)
        why = s.setLinearKeys({camId, kShakeRotations[i], -1}, rotation[i]);
    return why;
}

// A shaken rig whose camera has a Point of Interest (a path, a Free rig that
// looks at its target): a null cannot carry the shake for it, so the whole
// motion is baked onto the camera, one key per frame.
QString writeBakedCamera(AeEditSession &s, qint64 camId, const CameraRig &rig, const Vec3 &targetWorld,
                         const camera::PathContext &context, const NativeRigWrite &w)
{
    QString why;
    const QList<AeTime> times = bakeFrames(s, rig, w, &why);
    if (!why.isEmpty())
        return why;
    CameraRig placed = rig; // aimed as createLayers() aims it
    if (rig.target.layerId != 0 && !rig.target.placed)
        placed.target.point = targetWorld;
    const camera::PathKeys keys = camera::bakePoseKeys(
        [&](double t) -> std::optional<camera::BakeSample> {
            const CameraRig at = camera::rigAtTime(placed, t);
            return camera::BakeSample{camera::rigShownPoseAt(placed, at.target.point, t, context), at.focusDistance,
                                      at.aperture};
        },
        false, context, times.first().seconds(), times.last().seconds());
    if (keys.position.size() != times.size())
        return QStringLiteral("the motion of \"%1\" could not be sampled").arg(rig.name);
    const auto write = [&](AeEditProperty property, const QList<Keyframe> &track, double fixed) -> QString {
        const AeTarget target{camId, property, -1};
        if (track.isEmpty())
            return s.setValue(target, {fixed});
        QList<std::pair<AeTime, QList<double>>> out;
        out.reserve(track.size());
        for (qsizetype i = 0; i < track.size(); ++i) {
            QList<double> v;
            for (int d = 0; d < track[i].value.dimensions; ++d)
                v << rounded(track[i].value.v[d]);
            out.append({times[i], v});
        }
        return s.setLinearKeys(target, out);
    };
    why = write(AeEditProperty::Position, keys.position, 0.0);
    if (why.isEmpty())
        why = write(AeEditProperty::AnchorPoint, keys.pointOfInterest, 0.0);
    if (why.isEmpty())
        why = write(AeEditProperty::Zoom, keys.zoom, keys.zoomValue);
    if (why.isEmpty())
        why = write(AeEditProperty::RotationZ, keys.roll, keys.rollValue);
    if (why.isEmpty() && w.notes)
        *w.notes << QStringLiteral("\"%1\" was baked with its shake, one key per frame: its camera aims at a Point of "
                                   "Interest, which a shake on a null would not move")
                        .arg(rig.name);
    return why;
}

} // namespace

QString expandRigForCommit(AeEditSession &session, const CameraRig &rig, const Vec3 &targetWorld,
                           const math::CompFrame &comp, const NativeRigWrite &write,
                           const camera::PathContext &pathContext, QString *outSummary, qint64 *outPathCameraId)
{
    if (outPathCameraId)
        *outPathCameraId = 0;
    const bool wiggles = rig.shake.enabled && rig.shake.commit == camera::ShakeCommit::Wiggle;
    if ((rig.mode == RigMode::Path || (rig.mode == RigMode::Free && rig.lookAt)) && rig.shake.enabled && !wiggles) {
        QString why;
        const qint64 camId = session.createLayer(
            AeNewLayerKind::Camera, rig.name.trimmed().isEmpty() ? QStringLiteral("Camera Rig") : rig.name, &why);
        if (camId == 0)
            return why;
        why = writeBakedCamera(session, camId, rig, targetWorld, pathContext, write);
        if (why.isEmpty())
            why = writePathLens(session, camId, rig, write);
        if (why.isEmpty())
            why = trimNewLayers(session, rig, {camId}, write);
        if (!why.isEmpty())
            return why;
        if (outPathCameraId)
            *outPathCameraId = camId;
        if (outSummary)
            *outSummary = QStringLiteral("expanded rig \"%1\" (%2) to a two-node AE camera with its shake baked")
                              .arg(rig.name, camera::rigModeName(rig.mode));
        return {};
    }
    if (rig.mode != RigMode::Path) {
        const qint64 firstId = write.nextId ? *write.nextId : 0;
        QString why = createNativeRig(session, rig, targetWorld, comp, write);
        if (why.isEmpty() && rig.shake.enabled)
            why = writeShake(session, *write.nextId + 1, rig, write);
        if (why.isEmpty()) {
            QList<qint64> ids;
            for (qint64 id = firstId; id > *write.nextId; --id)
                ids << id;
            why = trimNewLayers(session, rig, ids, write);
        }
        if (why.isEmpty() && outSummary)
            *outSummary = QStringLiteral("expanded rig \"%1\" (%2) to AE null hierarchy + camera, %3 motion layer(s)")
                              .arg(rig.name, camera::rigModeName(rig.mode))
                              .arg(rig.motionLayers.size());
        return why;
    }
    camera::PathKeys keys;
    const bool progressAnimated = camera::isPathProgressKeyed(rig);
    if (progressAnimated) {
        double first = 0.0, last = 0.0;
        const camera::PathKeys baseKeys = camera::rigPathKeys(rig, pathContext);
        camera::rigKeyRange(rig, &first, &last);
        if (baseKeys.position.size() >= 2) {
            first = std::min(first, baseKeys.start());
            last = std::max(last, baseKeys.end());
        }
        keys = camera::bakeRigKeys(rig, targetWorld, pathContext, first, last);
    } else {
        keys = camera::rigPathKeys(rig, pathContext);
    }
    if (keys.position.size() < 2)
        return QStringLiteral("rig \"%1\" has fewer than two motion path keys to commit").arg(rig.name);
    QString why;
    const qint64 camId = session.createLayer(AeNewLayerKind::Camera,
                                             rig.name.trimmed().isEmpty() ? QStringLiteral("Camera Rig") : rig.name,
                                             &why);
    if (camId == 0)
        return why;
    keys.depthOfField = false; // written below, with its own keys and eases
    const AePathCommitPlan plan = planPathOnCamera(session, camId, keys, true);
    if (!plan.ok())
        return plan.error;
    for (const auto &[target, time] : plan.deletions) {
        if (const QString e = session.deleteKey(target, time); !e.isEmpty())
            return e;
    }
    for (const AePathKeyEdit &k : plan.keys) {
        if (const QString e = session.setKey(k.target, k.time, k.value); !e.isEmpty())
            return e;
        if (const QString e = session.setInterpolation(k.target, k.time, k.interpolation); !e.isEmpty())
            return e;
    }
    // A lens or roll the path does not animate: After Effects' own defaults for
    // a new camera are not the rig's.
    if (keys.zoom.isEmpty() && keys.zoomValue > 0.0)
        if (const QString e = session.setValue({camId, AeEditProperty::Zoom, -1}, {keys.zoomValue}); !e.isEmpty())
            return e;
    if (keys.roll.isEmpty() && std::abs(keys.rollValue) > 1e-9)
        if (const QString e = session.setValue({camId, AeEditProperty::RotationZ, -1}, {keys.rollValue}); !e.isEmpty())
            return e;
    if (const QString e = writePathLens(session, camId, rig, write); !e.isEmpty())
        return e;
    if (wiggles)
        if (const QString e = writeWiggle(session, camId, rig.shake); !e.isEmpty())
            return e;
    if (const QString e = trimNewLayers(session, rig, {camId}, write); !e.isEmpty())
        return e;
    if (outPathCameraId)
        *outPathCameraId = camId;
    if (outSummary)
        *outSummary = QStringLiteral("expanded rig \"%1\" (path) to two-node AE camera (%2 keys)")
                          .arg(rig.name)
                          .arg(keys.position.size());
    return {};
}

QString removeNativeRig(AeEditSession &session, const NativeRig &info)
{
    // Native layers go; After Effects layers are deleted by the next commit.
    return session.deleteLayers(info.layerIds());
}

QMap<qint64, QStringList> committedLayerTags(const QList<AeLayer> &native, const QHash<qint64, qint64> &created,
                                             const AeCompSnapshot &after, QMap<qint64, QStringList> tags,
                                             QList<AeLayer> *stillNative)
{
    for (const AeLayer &l : native) {
        const qint64 aeId = created.value(l.id, 0);
        if (aeId <= 0 || !layerById(after, aeId)) {
            // A partly applied commit: a parent AE did create is AE's now.
            AeLayer kept = l;
            if (kept.parentId < 0 && created.value(kept.parentId, 0) > 0)
                kept.parentId = created.value(kept.parentId);
            if (stillNative)
                stillNative->append(kept);
            continue;
        }
        QStringList own;
        for (const QString &f : l.flags) {
            if (!f.startsWith(QLatin1String(AeEditSession::kNativeTagPrefix)))
                continue;
            QString t = f;
            if (t.startsWith(QLatin1String(kTarget))) {
                const qint64 target = t.mid(static_cast<qsizetype>(qstrlen(kTarget))).toLongLong();
                if (target < 0 && created.value(target, 0) > 0)
                    t = QLatin1String(kTarget) + QString::number(created.value(target));
            }
            own << t;
        }
        if (!own.isEmpty())
            tags.insert(aeId, own);
    }
    for (auto it = tags.begin(); it != tags.end();)
        it = layerById(after, it.key()) ? std::next(it) : tags.erase(it);
    return tags;
}

QString deleteLayersWithRigs(AeEditSession &s, const QList<qint64> &layerIds, QList<qint64> *deleted)
{
    const AeCompSnapshot snap = s.preview();
    QSet<qint64> gone(layerIds.cbegin(), layerIds.cend());
    // A rig goes whole: every layer tagged with a rig one of these belongs to.
    QSet<QString> rigs;
    for (const AeLayer &l : snap.layers)
        if (gone.contains(l.id))
            if (const QString rig = nativeRigOf(l); !rig.isEmpty())
                rigs.insert(rig);
    for (const AeLayer &l : snap.layers)
        if (rigs.contains(nativeRigOf(l)))
            gone.insert(l.id);
    if (gone.isEmpty())
        return {};
    // Rigs that stay but aim at a deleted layer: aimed at the point instead.
    for (const NativeRig &r : nativeRigs(snap)) {
        if (rigs.contains(r.id) || r.targetLayer == 0 || !gone.contains(r.targetLayer))
            continue;
        const AeLayer *cam = layerById(snap, r.cameraLayer());
        if (!cam)
            continue;
        QStringList tags;
        for (const QString &f : cam->flags)
            if (f.startsWith(QLatin1String(AeEditSession::kNativeTagPrefix)) && !f.startsWith(QLatin1String(kTarget)))
                tags << f;
        if (const QString why = s.setNativeTags(cam->id, tags); !why.isEmpty())
            return why;
    }
    // Children keep their place, unparented (After Effects' own behaviour).
    for (const AeLayer &l : snap.layers) {
        if (gone.contains(l.id) || l.parentId == 0 || !gone.contains(l.parentId))
            continue;
        if (const QString why = s.setParent(l.id, 0, AeParentMode::KeepPosition); !why.isEmpty())
            return QStringLiteral("\"%1\" could not be unparented: %2").arg(l.displayName(), why);
    }
    const QList<qint64> ids(gone.cbegin(), gone.cend());
    if (const QString why = s.deleteLayers(ids); !why.isEmpty())
        return why;
    if (deleted)
        *deleted = ids;
    return {};
}

QString writeNativeRig(AeEditSession &s, const NativeRig &info, const CameraRig &before, const CameraRig &after,
                       const Vec3 &targetWorld, const math::CompFrame &comp, const NativeRigWrite &w)
{
    if (before == after)
        return {};
    const quint64 serial = s.lastUndoSerial();
    const bool ownGroup = !s.inGroup();
    if (ownGroup)
        s.beginGroup();
    QString why;
    const bool remake = before.mode != after.mode || (after.mode == RigMode::Free && before.lookAt != after.lookAt);
    if (remake && info.parentLayer != 0) {
        // Its target is in the parent's space, which a new chain would not keep.
        why = QStringLiteral("\"%1\" is parented to another layer: unparent it to change its mode").arg(before.name);
    } else if (remake) {
        // Keys of every control go with the rig; those the new mode lacks wait.
        // The Root's own rotation and scale stay.
        RigRootTransform root;
        qint64 rootParent = 0;
        const AeCompSnapshot now = s.preview();
        if (const AeLayer *top = layerById(now, info.topLayer())) {
            rootParent = top->parentId;
            if (info.layer(RigPart::Root) == top->id) {
                root.rotation = {top->rotationX.scalar(), top->rotationY.scalar(), top->rotationZ.scalar()};
                root.scale = top->scale.vec3({100.0, 100.0, 100.0});
            }
        }
        why = removeNativeRig(s, info);
        if (why.isEmpty())
            why = createLayers(s, after, targetWorld, comp, w, {}, root, rootParent);
    } else {
        for (const ControlTarget &c : controlTargets(info, comp)) {
            why = writeControl(s, c, before, after, comp, w);
            if (!why.isEmpty())
                break;
        }
        const qint64 cam = info.cameraLayer();
        if (why.isEmpty() && after.name != before.name && !after.name.trimmed().isEmpty()) {
            for (const auto &[part, id] : info.layers) {
                QString name = after.name.trimmed();
                if (part != RigPart::Camera) {
                    QString p = rigPartName(part);
                    p[0] = p[0].toUpper();
                    name += QLatin1Char(' ') + p;
                }
                why = s.setName(id, name);
                if (!why.isEmpty())
                    break;
            }
        }
        const auto lens = [&](AeEditProperty p, double b, double a) {
            if (why.isEmpty() && !near(a, b) && s.keyframes({cam, p, -1}).isEmpty())
                why = s.setValue({cam, p, -1}, {a});
        };
        lens(AeEditProperty::DepthOfField, before.depthOfField ? 1.0 : 0.0, after.depthOfField ? 1.0 : 0.0);
        if (why.isEmpty() && (after.target.layerId != before.target.layerId || !near(after.flyStep, before.flyStep)))
            why = s.setNativeTags(cam, cameraTags(after.id, after, info.stash));
        // A layer target: the rig's target point goes where the layer is now.
        if (why.isEmpty() && after.target.layerId != before.target.layerId && after.target.layerId > 0) {
            CameraRig placed = after;
            placed.target.point = targetWorld;
            for (const ControlTarget &c : controlTargets(info, comp))
                if (c.control == QLatin1String("targetPoint") && why.isEmpty())
                    why = writeControl(s, c, after, placed, comp, w);
        }
    }
    if (ownGroup) {
        s.endGroup();
        if (!why.isEmpty() && s.lastUndoSerial() != serial)
            s.undo();
    }
    return why;
}

QList<NativeControl> nativeRigControls(const NativeRig &info, const math::CompFrame &comp)
{
    return controlTargets(info, comp);
}

std::optional<NativeControl> nativeRigControl(const NativeRig &info, const QString &control,
                                              const math::CompFrame &comp)
{
    for (const NativeControl &c : controlTargets(info, comp))
        if (c.control == control)
            return c;
    return std::nullopt;
}

QList<double> nativeControlValue(const AeCompSnapshot &snapshot, const NativeControl &c)
{
    const AeLayer *l = layerById(snapshot, c.target.layerId);
    if (!l)
        return {};
    const AeProperty &p = aeLayerProperty(*l, c.target.property);
    if (c.target.dimension >= 0)
        return {componentOf(p, c.target.dimension)};
    return p.value;
}

} // namespace spatialae::sync
