#include "Camera/RigPreset.h"

#include "Camera/CameraSetup.h"
#include "Camera/RigAnimation.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <algorithm>
#include <cmath>

namespace spatialae::camera {

using math::CompFrame;
using math::Vec3;

namespace {

constexpr const char *kFormat = "spatialae.rig-preset";
constexpr CompFrame kDefaultComp{1920.0, 1080.0, 1.0};

bool isLength(const RigParam &p)
{
    return p.unit == QLatin1String("px");
}

void scaleKeys(QList<anim::Keyframe> &keys, double k)
{
    for (anim::Keyframe &key : keys) {
        for (int d = 0; d < key.value.dimensions; ++d)
            key.value.v[d] *= k;
        for (QList<anim::TemporalEase> *side : {&key.inEase, &key.outEase})
            for (anim::TemporalEase &e : *side)
                e.speed *= k;
        key.inTangent = key.inTangent * k;
        key.outTangent = key.outTangent * k;
    }
}

// The first and last time anything of the rig moves at.
bool movement(const CameraRig &rig, double *first, double *last)
{
    bool any = rigKeyRange(rig, first, last);
    if (rig.mode == RigMode::Path && rig.path.points.size() >= 2 && !isPathProgressKeyed(rig)) {
        *first = any ? std::min(*first, rig.path.start) : rig.path.start;
        *last = any ? std::max(*last, rig.path.end()) : rig.path.end();
        any = true;
    }
    return any;
}

QString cleanText(const QString &text)
{
    QString out;
    for (const QChar c : text)
        out += c.isPrint() ? c : QChar(u' ');
    return out.simplified().left(kRigPresetMaxText);
}

} // namespace

void retimeRig(CameraRig &rig, double factor, double offset)
{
    if (!std::isfinite(factor) || !(factor > 0.0) || !std::isfinite(offset))
        return;
    anim::AnimationContainer next;
    for (anim::Channel c : rig.animation.channels()) {
        for (anim::Keyframe &k : c.keyframes) {
            k.time = offset + factor * k.time;
            for (QList<anim::TemporalEase> *side : {&k.inEase, &k.outEase})
                for (anim::TemporalEase &e : *side)
                    e.speed /= factor; // units per second: the same curve
        }
        next.setChannel(c);
    }
    rig.animation = std::move(next);
    rig.path.start = offset + factor * rig.path.start;
    rig.path.duration *= factor;
    for (PathPoint &p : rig.path.points)
        p.time *= factor;
    rig.inPoint = offset + factor * rig.inPoint;
    if (rig.outPoint >= 0.0)
        rig.outPoint = offset + factor * rig.outPoint;
}

void rescaleRig(CameraRig &rig, const CompFrame &from, const CompFrame &to)
{
    if (!from.isValid() || !to.isValid())
        return;
    // By width: a lens' horizontal angle of view stays what it was.
    const double k = to.squareWidth() / from.squareWidth();
    if (!std::isfinite(k) || !(k > 0.0))
        return;
    if (std::abs(k - 1.0) > 1e-12) {
        for (const RigParam &p : rigParams()) {
            if (!isLength(p))
                continue;
            anim::Value v = rigParamValue(rig, p.id);
            for (int d = 0; d < v.dimensions; ++d)
                v.v[d] *= k;
            setRigParamValue(rig, p.id, v);
        }
        for (RigMotionLayer &l : rig.motionLayers) {
            const RigParam *p = rigParam(l.param);
            if (p && isLength(*p))
                for (int d = 0; d < l.value.dimensions; ++d)
                    l.value.v[d] *= k;
        }
        anim::AnimationContainer next;
        for (anim::Channel c : rig.animation.channels()) {
            if (const RigParam *p = rigParam(c.property); p && isLength(*p))
                scaleKeys(c.keyframes, k);
            next.setChannel(c);
        }
        rig.animation = std::move(next);
        rig.shake.amplitude *= k;
        rig.flyStep *= k;
    }
    // Path points are comp pixels, from the comp's corner.
    const auto point = [&](const Vec3 &p) {
        return math::spatialPointToAeComp(to, math::aeCompPointToSpatial(from, p) * k);
    };
    const auto along = [&](const Vec3 &origin, const Vec3 &v) { return point(origin + v) - point(origin); };
    for (PathPoint &p : rig.path.points) {
        p.inTangent = along(p.position, p.inTangent);
        p.outTangent = along(p.position, p.outTangent);
        p.position = point(p.position);
        p.target = point(p.target);
        p.zoom *= k;
    }
    rig.path.target = point(rig.path.target);
    rig.path.lookAhead *= k;
    rig.path.zoom *= k;
}

RigPreset makeRigPreset(const CameraRig &source, const Vec3 &targetWorld, const CompFrame &comp, double compDuration,
                        double frameRate)
{
    RigPreset out;
    out.name = cleanText(source.name);
    out.comp = comp;
    out.frameRate = std::isfinite(frameRate) && frameRate > 0.0 ? frameRate : 0.0;
    CameraRig rig = source;
    rig.id.clear();
    if (rig.target.layerId != 0) {
        if (!rig.target.placed)
            rig.target.point = targetWorld;
        rig.target.layerId = 0;
        rig.target.placed = false;
    }
    const auto [in, end] = rigSpan(rig, compDuration);
    const bool trimmed = in > 1e-6 || (rig.outPoint >= 0.0 && end < compDuration - 1e-6);
    double first = 0.0, last = 0.0;
    const bool moves = movement(rig, &first, &last);
    const double start = trimmed ? in : moves ? first : 0.0;
    out.duration = trimmed ? end - in : moves ? last - first : 0.0;
    if (!trimmed) {
        rig.inPoint = start; // no bar of its own
        rig.outPoint = -1.0;
    } else {
        rig.outPoint = end;
    }
    retimeRig(rig, 1.0, -start);
    rig.path.id.clear();
    out.rig = rig;
    return out;
}

QByteArray rigPresetToJson(const RigPreset &preset)
{
    CameraRig rig = preset.rig;
    rig.name = cleanText(preset.name);
    QJsonObject r = cameraRigToJson(rig);
    r.remove(QStringLiteral("id"));
    QJsonObject o{{QStringLiteral("format"), QLatin1String(kFormat)},
                  {QStringLiteral("version"), kRigPresetVersion},
                  {QStringLiteral("name"), cleanText(preset.name)},
                  {QStringLiteral("duration"), preset.duration},
                  {QStringLiteral("rig"), r}};
    if (const QString author = cleanText(preset.author); !author.isEmpty())
        o.insert(QStringLiteral("author"), author);
    if (preset.comp.isValid()) {
        QJsonObject comp{{QStringLiteral("width"), preset.comp.width},
                         {QStringLiteral("height"), preset.comp.height},
                         {QStringLiteral("pixelAspect"), preset.comp.pixelAspect}};
        if (preset.frameRate > 0.0)
            comp.insert(QStringLiteral("frameRate"), preset.frameRate);
        o.insert(QStringLiteral("referenceComp"), comp);
    }
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

RigPresetParse rigPresetFromJson(const QByteArray &data)
{
    RigPresetParse out;
    const auto fail = [&](const QString &why) {
        out.preset.reset();
        out.error = why;
        return out;
    };
    if (data.size() > kRigPresetMaxBytes)
        return fail(QStringLiteral("the file is too large to be a rig preset"));
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject())
        return fail(QStringLiteral("the file is damaged or not a rig preset"));
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("format")).toString() != QLatin1String(kFormat))
        return fail(QStringLiteral("the file is not a SpatialAe rig preset"));
    const double version = o.value(QStringLiteral("version")).toDouble(0.0);
    if (!(version >= 1.0) || version != std::floor(version))
        return fail(QStringLiteral("the preset does not say its version"));
    if (version > kRigPresetVersion)
        return fail(QStringLiteral("the preset was saved by a newer SpatialAe (preset version %1); update SpatialAe to "
                                   "open it")
                        .arg(version, 0, 'f', 0));
    if (!o.value(QStringLiteral("rig")).isObject())
        return fail(QStringLiteral("the preset has no camera rig in it"));

    // The rig through the reader every saved rig goes through.
    QJsonObject r = o.value(QStringLiteral("rig")).toObject();
    r.insert(QStringLiteral("id"), QStringLiteral("preset"));
    if (r.contains(QStringLiteral("path"))) {
        QJsonObject path = r.value(QStringLiteral("path")).toObject();
        path.insert(QStringLiteral("id"), QStringLiteral("preset"));
        r.insert(QStringLiteral("path"), path);
    }
    CameraSetupParse read = cameraSetupFromJson(
        {{QStringLiteral("version"), kCameraSetupVersion}, {QStringLiteral("rigs"), QJsonArray{r}}});
    if (read.setup.rigs.size() != 1)
        return fail(read.problems.isEmpty() ? QStringLiteral("its camera rig cannot be read") : read.problems.first());
    out.problems = read.problems;

    RigPreset p;
    p.rig = read.setup.rigs.first();
    p.rig.id.clear();
    p.rig.path.id.clear();
    p.rig.target.layerId = 0;
    p.rig.target.placed = false;
    p.name = cleanText(o.value(QStringLiteral("name")).toString());
    if (p.name.isEmpty())
        p.name = cleanText(p.rig.name);
    p.author = cleanText(o.value(QStringLiteral("author")).toString());
    const QJsonObject c = o.value(QStringLiteral("referenceComp")).toObject();
    p.comp = {c.value(QStringLiteral("width")).toDouble(0.0), c.value(QStringLiteral("height")).toDouble(0.0),
              c.value(QStringLiteral("pixelAspect")).toDouble(1.0)};
    const auto sane = [](double v, double lo, double hi) { return std::isfinite(v) && v >= lo && v <= hi; };
    if (!sane(p.comp.width, 1.0, 30000.0) || !sane(p.comp.height, 1.0, 30000.0) || !sane(p.comp.pixelAspect, 0.01, 100.0)) {
        p.comp = kDefaultComp;
        out.problems << QStringLiteral("it does not say which comp size it was made for: 1920 x 1080 is assumed");
    }
    p.frameRate = c.value(QStringLiteral("frameRate")).toDouble(0.0);
    if (!sane(p.frameRate, 0.0, 1000.0))
        p.frameRate = 0.0;
    // What the rig itself says, not a number that may be stale.
    double first = 0.0, last = 0.0;
    p.duration = p.rig.outPoint >= 0.0 ? p.rig.outPoint - p.rig.inPoint
                 : movement(p.rig, &first, &last) ? std::max(0.0, last)
                                                  : 0.0;
    out.preset = p;
    return out;
}

CameraRig placeRigPreset(const RigPreset &preset, const CompFrame &comp, double compDuration, double at,
                         QStringList *notes)
{
    CameraRig rig = preset.rig;
    rescaleRig(rig, preset.comp, comp);
    double start = std::isfinite(at) ? std::max(0.0, at) : 0.0;
    double factor = 1.0;
    if (compDuration > 0.0 && std::isfinite(compDuration)) {
        const double length = preset.duration;
        start = std::min(start, compDuration);
        if (length > compDuration) {
            factor = compDuration / length;
            start = 0.0;
            if (notes)
                *notes << QStringLiteral("it is %1 s long and this comp %2 s: sped up to fit")
                              .arg(length, 0, 'f', 2)
                              .arg(compDuration, 0, 'f', 2);
        } else if (length > 0.0 && start + length > compDuration + 1e-6) {
            start = compDuration - length;
            if (notes)
                *notes << QStringLiteral("it starts at %1 s so it ends with the comp").arg(start, 0, 'f', 2);
        }
    }
    const bool bar = rig.outPoint >= 0.0;
    retimeRig(rig, factor, start);
    if (!bar) { // as it was: the whole comp
        rig.inPoint = 0.0;
        rig.outPoint = -1.0;
    }
    clampRig(rig);
    return rig;
}

} // namespace spatialae::camera
