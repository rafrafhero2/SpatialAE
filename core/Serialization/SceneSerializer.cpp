#include "Serialization/SceneSerializer.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonValue>
#include <QtCore/QPair>

#include <algorithm>
#include <cmath>

namespace spatialae::scene {

using anim::AnimationContainer;
using anim::Channel;
using anim::Keyframe;
using anim::TemporalEase;
using math::Quat;
using math::Transform;
using math::Vec3;

namespace {

const QString kFormatName = QStringLiteral("spatialae.scene");
// Largest integer a JSON number (IEEE double) holds exactly.
constexpr double kMaxExactInteger = 9007199254740992.0; // 2^53

// --- Writing -----------------------------------------------------------------

QJsonArray toArray(const Vec3 &v)
{
    return {v.x, v.y, v.z};
}

QJsonArray toArray(const Quat &q)
{
    return {q.w, q.x, q.y, q.z};
}

QJsonObject writeTransform(const Transform &t)
{
    return {{QStringLiteral("position"), toArray(t.position)},
            {QStringLiteral("rotation"), toArray(t.rotation)},
            {QStringLiteral("scale"), toArray(t.scale)},
            {QStringLiteral("pivot"), toArray(t.pivot)}};
}

QJsonArray writeEase(const QList<TemporalEase> &ease)
{
    QJsonArray out;
    for (const TemporalEase &e : ease)
        out.append(QJsonObject{{QStringLiteral("speed"), e.speed},
                               {QStringLiteral("influence"), e.influence}});
    return out;
}

QJsonArray writeValue(const anim::Value &value)
{
    QJsonArray out;
    for (int d = 0; d < value.dimensions; ++d)
        out.append(value.v[static_cast<size_t>(d)]);
    return out;
}

QJsonArray writeKeyframes(const QList<Keyframe> &keys)
{
    QJsonArray out;
    for (const Keyframe &k : keys) {
        out.append(QJsonObject{
            {QStringLiteral("time"), k.time},
            {QStringLiteral("value"), writeValue(k.value)},
            {QStringLiteral("in"), anim::interpolationName(k.inInterpolation)},
            {QStringLiteral("out"), anim::interpolationName(k.outInterpolation)},
            {QStringLiteral("inEase"), writeEase(k.inEase)},
            {QStringLiteral("outEase"), writeEase(k.outEase)},
            {QStringLiteral("temporalContinuous"), k.temporalContinuous},
            {QStringLiteral("temporalAutoBezier"), k.temporalAutoBezier},
            {QStringLiteral("inTangent"), toArray(k.inTangent)},
            {QStringLiteral("outTangent"), toArray(k.outTangent)},
            {QStringLiteral("spatialContinuous"), k.spatialContinuous},
            {QStringLiteral("spatialAutoBezier"), k.spatialAutoBezier},
            {QStringLiteral("roving"), k.roving},
        });
    }
    return out;
}

QJsonArray writeAnimation(const AnimationContainer &animation)
{
    QJsonArray out;
    for (const Channel &c : animation.channels()) {
        QJsonArray hostSamples;
        for (const anim::ExpressionSample &e : c.expression.hostSamples) {
            hostSamples.append(QJsonObject{{QStringLiteral("time"), e.time},
                                           {QStringLiteral("value"), writeValue(e.value)}});
        }
        QJsonObject channel{
            {QStringLiteral("property"), c.property},
            {QStringLiteral("dimensions"), c.dimensions},
            {QStringLiteral("kind"), anim::channelKindName(c.kind)},
            {QStringLiteral("separated"), c.separated},
            {QStringLiteral("expression"),
             QJsonObject{{QStringLiteral("text"), c.expression.text},
                         {QStringLiteral("enabled"), c.expression.enabled},
                         {QStringLiteral("error"), c.expression.error},
                         {QStringLiteral("hostSamples"), hostSamples}}},
        };
        if (c.staticValue)
            channel.insert(QStringLiteral("value"), writeValue(*c.staticValue));
        if (c.separated) {
            QJsonArray tracks;
            for (const QList<Keyframe> &track : c.separatedKeyframes)
                tracks.append(writeKeyframes(track));
            channel.insert(QStringLiteral("separatedKeyframes"), tracks);
        } else {
            channel.insert(QStringLiteral("keyframes"), writeKeyframes(c.keyframes));
        }
        out.append(channel);
    }
    return out;
}

QJsonObject writeData(const ObjectData &data)
{
    if (const auto *layer = std::get_if<LayerData>(&data)) {
        QJsonObject o{{QStringLiteral("left"), layer->left},
                      {QStringLiteral("top"), layer->top},
                      {QStringLiteral("width"), layer->width},
                      {QStringLiteral("height"), layer->height}};
        if (layer->extrusionDepth != 0.0)
            o.insert(QStringLiteral("extrusionDepth"), layer->extrusionDepth);
        if (!layer->texture.isEmpty()) {
            const LayerTexture &t = layer->texture;
            o.insert(QStringLiteral("texture"),
                     QJsonObject{{QStringLiteral("file"), t.file},
                                 {QStringLiteral("rect"), QJsonArray{t.left, t.top, t.right, t.bottom}},
                                 {QStringLiteral("pixelWidth"), t.pixelWidth},
                                 {QStringLiteral("pixelHeight"), t.pixelHeight},
                                 {QStringLiteral("takenAt"), t.takenAt}});
        }
        return o;
    }
    if (const auto *model = std::get_if<ModelData>(&data)) {
        QJsonObject o{{QStringLiteral("mesh"), model->mesh}};
        if (!model->assetPath.isEmpty())
            o.insert(QStringLiteral("assetPath"), model->assetPath);
        if (!(model->box == assets::ModelBox{})) {
            o.insert(QStringLiteral("boxMin"), toArray(model->box.min));
            o.insert(QStringLiteral("boxMax"), toArray(model->box.max));
        }
        return o;
    }
    if (const auto *camera = std::get_if<CameraData>(&data)) {
        const DepthOfField &dof = camera->depthOfField;
        return {{QStringLiteral("twoNode"), camera->twoNode},
                {QStringLiteral("pointOfInterest"), toArray(camera->pointOfInterest)},
                {QStringLiteral("zoom"), camera->zoom},
                {QStringLiteral("depthOfField"),
                 QJsonObject{{QStringLiteral("enabled"), dof.enabled},
                             {QStringLiteral("focusDistance"), dof.focusDistance},
                             {QStringLiteral("aperture"), dof.aperture},
                             {QStringLiteral("blurLevel"), dof.blurLevel}}}};
    }
    if (const auto *light = std::get_if<LightData>(&data)) {
        return {{QStringLiteral("lightType"), lightTypeName(light->type)},
                {QStringLiteral("color"), toArray(light->color)},
                {QStringLiteral("intensity"), light->intensity},
                {QStringLiteral("coneAngle"), light->coneAngle},
                {QStringLiteral("coneFeather"), light->coneFeather},
                {QStringLiteral("castsShadows"), light->castsShadows},
                {QStringLiteral("shadowDarkness"), light->shadowDarkness},
                {QStringLiteral("shadowDiffusion"), light->shadowDiffusion},
                {QStringLiteral("falloff"), static_cast<int>(light->falloff)},
                {QStringLiteral("falloffStart"), light->falloffStart},
                {QStringLiteral("falloffDistance"), light->falloffDistance},
                {QStringLiteral("environmentImage"), light->environmentImage},
                {QStringLiteral("pointOfInterest"), toArray(light->pointOfInterest)}};
    }
    return {};
}

QJsonObject writeSync(const SyncInfo &sync)
{
    return {{QStringLiteral("status"), syncStatusName(sync.status)},
            {QStringLiteral("hostLayerId"), static_cast<double>(sync.hostLayerId)},
            // Opaque 64-bit values may exceed 2^53: stored as decimal strings.
            {QStringLiteral("hostRevision"), QString::number(sync.hostRevision)},
            {QStringLiteral("syncedRevision"), QString::number(sync.syncedRevision)},
            {QStringLiteral("preservedHostData"), sync.preservedHostData}};
}

// --- Reading -----------------------------------------------------------------

// Strict reader: wrong JSON types and out-of-range values are errors; absent
// optional fields take their defaults. Keeps the first error with its path.
class Reader
{
public:
    QString error;

    [[nodiscard]] bool failed() const { return !error.isEmpty(); }

    void fail(const QString &path, const QString &message)
    {
        if (error.isEmpty())
            error = path + QStringLiteral(": ") + message;
    }

    QJsonValue field(const QJsonObject &o, const QString &k, const QString &path, bool required)
    {
        const QJsonValue v = o.value(k);
        if (v.isUndefined() && required)
            fail(join(path, k), QStringLiteral("missing required field"));
        return v;
    }

    double number(const QJsonObject &o, const QString &k, const QString &path, double fallback,
                  bool required = false)
    {
        const QJsonValue v = field(o, k, path, required);
        if (v.isUndefined())
            return fallback;
        if (!v.isDouble() || !std::isfinite(v.toDouble())) {
            fail(join(path, k), QStringLiteral("expected a finite number"));
            return fallback;
        }
        return v.toDouble();
    }

    // Non-negative integer that a JSON number holds exactly.
    quint64 integer(const QJsonObject &o, const QString &k, const QString &path, quint64 fallback,
                    bool required = false)
    {
        const QJsonValue v = field(o, k, path, required);
        if (v.isUndefined())
            return fallback;
        const double d = v.toDouble(-1.0);
        if (!v.isDouble() || d < 0.0 || d > kMaxExactInteger || std::floor(d) != d) {
            fail(join(path, k), QStringLiteral("expected a non-negative integer"));
            return fallback;
        }
        return static_cast<quint64>(d);
    }

    // 64-bit unsigned integer written as a decimal string.
    quint64 bigInteger(const QJsonObject &o, const QString &k, const QString &path)
    {
        const QJsonValue v = field(o, k, path, false);
        if (v.isUndefined())
            return 0;
        bool ok = false;
        const quint64 r = v.toString().toULongLong(&ok);
        if (!v.isString() || !ok)
            fail(join(path, k), QStringLiteral("expected an unsigned integer string"));
        return r;
    }

    bool boolean(const QJsonObject &o, const QString &k, const QString &path, bool fallback)
    {
        const QJsonValue v = field(o, k, path, false);
        if (v.isUndefined())
            return fallback;
        if (!v.isBool()) {
            fail(join(path, k), QStringLiteral("expected true or false"));
            return fallback;
        }
        return v.toBool();
    }

    QString string(const QJsonObject &o, const QString &k, const QString &path,
                   const QString &fallback = {}, bool required = false)
    {
        const QJsonValue v = field(o, k, path, required);
        if (v.isUndefined())
            return fallback;
        if (!v.isString()) {
            fail(join(path, k), QStringLiteral("expected a string"));
            return fallback;
        }
        return v.toString();
    }

    QJsonObject object(const QJsonObject &o, const QString &k, const QString &path,
                       bool required = false)
    {
        const QJsonValue v = field(o, k, path, required);
        if (v.isUndefined())
            return {};
        if (!v.isObject())
            fail(join(path, k), QStringLiteral("expected an object"));
        return v.toObject();
    }

    QJsonArray array(const QJsonObject &o, const QString &k, const QString &path,
                     bool required = false)
    {
        const QJsonValue v = field(o, k, path, required);
        if (v.isUndefined())
            return {};
        if (!v.isArray())
            fail(join(path, k), QStringLiteral("expected an array"));
        return v.toArray();
    }

    QList<double> numbers(const QJsonArray &a, const QString &path, qsizetype minCount,
                          qsizetype maxCount)
    {
        QList<double> out;
        if (a.size() < minCount || a.size() > maxCount) {
            fail(path, QStringLiteral("expected %1 to %2 numbers").arg(minCount).arg(maxCount));
            return out;
        }
        for (const QJsonValue &v : a) {
            if (!v.isDouble() || !std::isfinite(v.toDouble())) {
                fail(path, QStringLiteral("expected finite numbers"));
                return {};
            }
            out.append(v.toDouble());
        }
        return out;
    }

    Vec3 vec3(const QJsonObject &o, const QString &k, const QString &path, const Vec3 &fallback)
    {
        if (!o.contains(k))
            return fallback;
        const QList<double> n = numbers(array(o, k, path), join(path, k), 3, 3);
        return n.size() == 3 ? Vec3{n[0], n[1], n[2]} : fallback;
    }

    Quat quat(const QJsonObject &o, const QString &k, const QString &path)
    {
        if (!o.contains(k))
            return {};
        const QList<double> n = numbers(array(o, k, path), join(path, k), 4, 4);
        if (n.size() != 4)
            return {};
        const Quat q{n[0], n[1], n[2], n[3]};
        if (!(q.length() > 1e-12)) {
            fail(join(path, k), QStringLiteral("rotation quaternion has zero length"));
            return {};
        }
        // Keep already-unit values bit-exact so save/load/save is stable.
        return std::abs(q.length() - 1.0) > 1e-12 ? q.normalized() : q;
    }

    static QString join(const QString &path, const QString &k)
    {
        return path.isEmpty() ? k : path + QLatin1Char('.') + k;
    }
    static QString index(const QString &path, qsizetype i)
    {
        return QStringLiteral("%1[%2]").arg(path).arg(i);
    }
};

Transform readTransform(Reader &r, const QJsonObject &o, const QString &path)
{
    Transform t;
    t.position = r.vec3(o, QStringLiteral("position"), path, {});
    t.rotation = r.quat(o, QStringLiteral("rotation"), path);
    t.scale = r.vec3(o, QStringLiteral("scale"), path, {1.0, 1.0, 1.0});
    t.pivot = r.vec3(o, QStringLiteral("pivot"), path, {});
    return t;
}

QList<TemporalEase> readEase(Reader &r, const QJsonArray &a, const QString &path)
{
    QList<TemporalEase> out;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const QString p = Reader::index(path, i);
        if (!a.at(i).isObject()) {
            r.fail(p, QStringLiteral("expected an object"));
            return out;
        }
        const QJsonObject e = a.at(i).toObject();
        out.append({r.number(e, QStringLiteral("speed"), p, 0.0),
                    r.number(e, QStringLiteral("influence"), p, 16.666667)});
    }
    return out;
}

anim::Interpolation readInterpolation(Reader &r, const QJsonObject &o, const QString &k,
                                      const QString &path)
{
    anim::Interpolation result = anim::Interpolation::Linear;
    const QString name = r.string(o, k, path, QStringLiteral("linear"));
    if (!anim::interpolationFromName(name, &result))
        r.fail(Reader::join(path, k), QStringLiteral("unknown interpolation '%1'").arg(name));
    return result;
}

anim::Value readValue(Reader &r, const QJsonObject &o, const QString &k, const QString &path, bool required)
{
    anim::Value value;
    const QList<double> n = r.numbers(r.array(o, k, path, required), Reader::join(path, k), 1, anim::kMaxDimensions);
    if (n.isEmpty())
        return value;
    value.dimensions = static_cast<int>(n.size());
    for (qsizetype d = 0; d < n.size(); ++d)
        value.v[static_cast<size_t>(d)] = n.at(d);
    return value;
}

QList<Keyframe> readKeyframes(Reader &r, const QJsonArray &a, const QString &path)
{
    QList<Keyframe> out;
    for (qsizetype i = 0; i < a.size() && !r.failed(); ++i) {
        const QString p = Reader::index(path, i);
        if (!a.at(i).isObject()) {
            r.fail(p, QStringLiteral("expected an object"));
            break;
        }
        const QJsonObject o = a.at(i).toObject();
        Keyframe k;
        k.time = r.number(o, QStringLiteral("time"), p, 0.0, true);
        k.value = readValue(r, o, QStringLiteral("value"), p, true);
        k.inInterpolation = readInterpolation(r, o, QStringLiteral("in"), p);
        k.outInterpolation = readInterpolation(r, o, QStringLiteral("out"), p);
        k.inEase = readEase(r, r.array(o, QStringLiteral("inEase"), p), Reader::join(p, QStringLiteral("inEase")));
        k.outEase = readEase(r, r.array(o, QStringLiteral("outEase"), p), Reader::join(p, QStringLiteral("outEase")));
        k.temporalContinuous = r.boolean(o, QStringLiteral("temporalContinuous"), p, false);
        k.temporalAutoBezier = r.boolean(o, QStringLiteral("temporalAutoBezier"), p, false);
        k.inTangent = r.vec3(o, QStringLiteral("inTangent"), p, {});
        k.outTangent = r.vec3(o, QStringLiteral("outTangent"), p, {});
        k.spatialContinuous = r.boolean(o, QStringLiteral("spatialContinuous"), p, false);
        k.spatialAutoBezier = r.boolean(o, QStringLiteral("spatialAutoBezier"), p, false);
        k.roving = r.boolean(o, QStringLiteral("roving"), p, false);
        out.append(k);
    }
    return out;
}

AnimationContainer readAnimation(Reader &r, const QJsonArray &a, const QString &path)
{
    AnimationContainer container;
    for (qsizetype i = 0; i < a.size() && !r.failed(); ++i) {
        const QString p = Reader::index(path, i);
        if (!a.at(i).isObject()) {
            r.fail(p, QStringLiteral("expected an object"));
            break;
        }
        const QJsonObject o = a.at(i).toObject();
        Channel c;
        c.property = r.string(o, QStringLiteral("property"), p, {}, true);
        c.dimensions = static_cast<int>(r.integer(o, QStringLiteral("dimensions"), p, 1, true));
        if (o.contains(QStringLiteral("kind"))) {
            const QString kind = r.string(o, QStringLiteral("kind"), p);
            if (!r.failed() && !anim::channelKindFromName(kind, &c.kind))
                r.fail(Reader::join(p, QStringLiteral("kind")), QStringLiteral("unknown channel kind '%1'").arg(kind));
        } else {
            // Format version 1 stored only a spatial flag.
            c.kind = r.boolean(o, QStringLiteral("spatial"), p, false) ? anim::ChannelKind::Spatial
                                                                       : anim::ChannelKind::Generic;
        }
        if (o.contains(QStringLiteral("value")))
            c.staticValue = readValue(r, o, QStringLiteral("value"), p, true);
        c.separated = r.boolean(o, QStringLiteral("separated"), p, false);
        const QJsonObject expr = r.object(o, QStringLiteral("expression"), p);
        const QString exprPath = Reader::join(p, QStringLiteral("expression"));
        c.expression.text = r.string(expr, QStringLiteral("text"), exprPath);
        c.expression.enabled = r.boolean(expr, QStringLiteral("enabled"), exprPath, false);
        c.expression.error = r.string(expr, QStringLiteral("error"), exprPath);
        const QJsonArray samples = r.array(expr, QStringLiteral("hostSamples"), exprPath);
        const QString samplesPath = Reader::join(exprPath, QStringLiteral("hostSamples"));
        for (qsizetype si = 0; si < samples.size() && !r.failed(); ++si) {
            const QString sp = Reader::index(samplesPath, si);
            if (!samples.at(si).isObject()) {
                r.fail(sp, QStringLiteral("expected an object"));
                break;
            }
            const QJsonObject so = samples.at(si).toObject();
            anim::ExpressionSample sample;
            sample.time = r.number(so, QStringLiteral("time"), sp, 0.0, true);
            sample.value = readValue(r, so, QStringLiteral("value"), sp, true);
            c.expression.hostSamples.append(sample);
        }
        if (c.separated) {
            const QJsonArray tracks = r.array(o, QStringLiteral("separatedKeyframes"), p, true);
            const QString tracksPath = Reader::join(p, QStringLiteral("separatedKeyframes"));
            for (qsizetype t = 0; t < tracks.size() && !r.failed(); ++t) {
                if (!tracks.at(t).isArray())
                    r.fail(Reader::index(tracksPath, t), QStringLiteral("expected an array"));
                c.separatedKeyframes.append(
                    readKeyframes(r, tracks.at(t).toArray(), Reader::index(tracksPath, t)));
            }
        } else {
            c.keyframes = readKeyframes(r, r.array(o, QStringLiteral("keyframes"), p),
                                        Reader::join(p, QStringLiteral("keyframes")));
        }
        if (r.failed())
            break;
        QString channelError;
        if (!container.setChannel(c, &channelError))
            r.fail(p, channelError);
        else if (container.channels().size() != i + 1)
            r.fail(p, QStringLiteral("duplicate channel '%1'").arg(c.property));
    }
    return container;
}

ObjectData readData(Reader &r, ObjectType type, const QJsonObject &o, const QString &path)
{
    switch (type) {
    case ObjectType::Null:
        return std::monostate{};
    case ObjectType::Layer: {
        LayerData d;
        d.left = r.number(o, QStringLiteral("left"), path, d.left);
        d.top = r.number(o, QStringLiteral("top"), path, d.top);
        d.width = r.number(o, QStringLiteral("width"), path, d.width);
        d.height = r.number(o, QStringLiteral("height"), path, d.height);
        d.extrusionDepth = r.number(o, QStringLiteral("extrusionDepth"), path, 0.0);
        if (o.contains(QStringLiteral("texture"))) {
            const QString tp = Reader::join(path, QStringLiteral("texture"));
            const QJsonValue tv = o.value(QStringLiteral("texture"));
            if (!tv.isObject()) {
                r.fail(tp, QStringLiteral("must be an object"));
            } else {
                const QJsonObject t = tv.toObject();
                d.texture.file = r.string(t, QStringLiteral("file"), tp, QString());
                const QJsonArray rect = t.value(QStringLiteral("rect")).toArray();
                if (rect.size() != 4 || d.texture.file.isEmpty()) {
                    r.fail(tp, QStringLiteral("needs a file and a rect of 4 numbers"));
                } else {
                    d.texture.left = rect[0].toDouble();
                    d.texture.top = rect[1].toDouble();
                    d.texture.right = rect[2].toDouble();
                    d.texture.bottom = rect[3].toDouble();
                    if (!(d.texture.right > d.texture.left && d.texture.bottom > d.texture.top))
                        r.fail(tp, QStringLiteral("rect is empty"));
                }
                d.texture.pixelWidth = static_cast<int>(r.number(t, QStringLiteral("pixelWidth"), tp, 0));
                d.texture.pixelHeight = static_cast<int>(r.number(t, QStringLiteral("pixelHeight"), tp, 0));
                d.texture.takenAt = r.string(t, QStringLiteral("takenAt"), tp, QString());
            }
        }
        return d;
    }
    case ObjectType::Model: {
        ModelData d;
        d.mesh = r.string(o, QStringLiteral("mesh"), path, d.mesh);
        d.assetPath = r.string(o, QStringLiteral("assetPath"), path, QString());
        d.box.min = r.vec3(o, QStringLiteral("boxMin"), path, d.box.min);
        d.box.max = r.vec3(o, QStringLiteral("boxMax"), path, d.box.max);
        return d;
    }
    case ObjectType::Camera: {
        CameraData d;
        d.twoNode = r.boolean(o, QStringLiteral("twoNode"), path, d.twoNode);
        d.pointOfInterest = r.vec3(o, QStringLiteral("pointOfInterest"), path, d.pointOfInterest);
        d.zoom = r.number(o, QStringLiteral("zoom"), path, d.zoom);
        const QString dofPath = Reader::join(path, QStringLiteral("depthOfField"));
        const QJsonObject dof = r.object(o, QStringLiteral("depthOfField"), path);
        d.depthOfField.enabled = r.boolean(dof, QStringLiteral("enabled"), dofPath, false);
        d.depthOfField.focusDistance = r.number(dof, QStringLiteral("focusDistance"), dofPath,
                                                d.depthOfField.focusDistance);
        d.depthOfField.aperture =
            r.number(dof, QStringLiteral("aperture"), dofPath, d.depthOfField.aperture);
        d.depthOfField.blurLevel =
            r.number(dof, QStringLiteral("blurLevel"), dofPath, d.depthOfField.blurLevel);
        return d;
    }
    case ObjectType::Light: {
        LightData d;
        const QString typeName = r.string(o, QStringLiteral("lightType"), path, lightTypeName(d.type));
        if (!lightTypeFromName(typeName, &d.type))
            r.fail(Reader::join(path, QStringLiteral("lightType")),
                   QStringLiteral("unknown light type '%1'").arg(typeName));
        d.color = r.vec3(o, QStringLiteral("color"), path, d.color);
        d.intensity = r.number(o, QStringLiteral("intensity"), path, d.intensity);
        d.coneAngle = r.number(o, QStringLiteral("coneAngle"), path, d.coneAngle);
        d.coneFeather = r.number(o, QStringLiteral("coneFeather"), path, d.coneFeather);
        d.castsShadows = r.boolean(o, QStringLiteral("castsShadows"), path, d.castsShadows);
        // Absent in older files: the defaults.
        d.shadowDarkness = r.number(o, QStringLiteral("shadowDarkness"), path, d.shadowDarkness);
        d.shadowDiffusion = r.number(o, QStringLiteral("shadowDiffusion"), path, d.shadowDiffusion);
        d.falloff = static_cast<LightFalloff>(
            std::clamp(static_cast<int>(r.integer(o, QStringLiteral("falloff"), path, 0)), 0, 2));
        d.falloffStart = r.number(o, QStringLiteral("falloffStart"), path, d.falloffStart);
        d.falloffDistance = r.number(o, QStringLiteral("falloffDistance"), path, d.falloffDistance);
        d.environmentImage = r.string(o, QStringLiteral("environmentImage"), path, QString());
        d.pointOfInterest = r.vec3(o, QStringLiteral("pointOfInterest"), path, d.pointOfInterest);
        return d;
    }
    }
    return std::monostate{};
}

SyncInfo readSync(Reader &r, const QJsonObject &o, const QString &path)
{
    SyncInfo s;
    const QString status = r.string(o, QStringLiteral("status"), path, syncStatusName(s.status));
    if (!syncStatusFromName(status, &s.status))
        r.fail(Reader::join(path, QStringLiteral("status")),
               QStringLiteral("unknown sync status '%1'").arg(status));
    s.hostLayerId = static_cast<qint64>(r.integer(o, QStringLiteral("hostLayerId"), path, 0));
    s.hostRevision = r.bigInteger(o, QStringLiteral("hostRevision"), path);
    s.syncedRevision = r.bigInteger(o, QStringLiteral("syncedRevision"), path);
    s.preservedHostData = r.object(o, QStringLiteral("preservedHostData"), path);
    return s;
}

SceneSettings readSettings(Reader &r, const QJsonObject &o, const QString &path)
{
    SceneSettings s;
    s.name = r.string(o, QStringLiteral("name"), path);
    constexpr quint64 kMaxSize = 1'000'000;
    const quint64 width = r.integer(o, QStringLiteral("width"), path, 1920);
    const quint64 height = r.integer(o, QStringLiteral("height"), path, 1080);
    if (width > kMaxSize || height > kMaxSize)
        r.fail(path, QStringLiteral("composition size out of range"));
    s.width = static_cast<int>(std::min(width, kMaxSize));
    s.height = static_cast<int>(std::min(height, kMaxSize));
    s.pixelAspect = r.number(o, QStringLiteral("pixelAspect"), path, 1.0);
    s.frameRate = r.number(o, QStringLiteral("frameRate"), path, 30.0);
    s.duration = r.number(o, QStringLiteral("duration"), path, 10.0);
    s.hostCompId = static_cast<qint64>(r.integer(o, QStringLiteral("hostCompId"), path, 0));
    return s;
}

} // namespace

// --- SceneSerializer ---------------------------------------------------------

QJsonObject SceneSerializer::toJson(const SceneData &scene)
{
    const SceneSettings &s = scene.settings();
    QJsonObject settings{{QStringLiteral("name"), s.name},
                         {QStringLiteral("width"), s.width},
                         {QStringLiteral("height"), s.height},
                         {QStringLiteral("pixelAspect"), s.pixelAspect},
                         {QStringLiteral("frameRate"), s.frameRate},
                         {QStringLiteral("duration"), s.duration},
                         {QStringLiteral("hostCompId"), static_cast<double>(s.hostCompId)}};

    // Depth-first, so parents precede children and sibling order is the
    // order of appearance.
    QJsonArray objects;
    for (ObjectId id : scene.depthFirstOrder()) {
        const SceneObject &o = *scene.object(id);
        QJsonObject json{
            {QStringLiteral("id"), static_cast<double>(o.id.value)},
            {QStringLiteral("parent"), static_cast<double>(o.parent.value)},
            {QStringLiteral("type"), objectTypeName(o.type)},
            {QStringLiteral("name"), o.name},
            {QStringLiteral("visible"), o.visible},
            {QStringLiteral("locked"), o.locked},
            {QStringLiteral("is3D"), o.is3D},
            {QStringLiteral("revision"), QString::number(o.revision)},
            {QStringLiteral("transform"), writeTransform(o.transform)},
            {QStringLiteral("sync"), writeSync(o.sync)},
        };
        const QJsonObject data = writeData(o.data);
        if (!data.isEmpty())
            json.insert(QStringLiteral("data"), data);
        if (!o.animation.isEmpty())
            json.insert(QStringLiteral("animation"), writeAnimation(o.animation));
        objects.append(json);
    }

    QJsonArray selection;
    for (ObjectId id : scene.selection())
        selection.append(static_cast<double>(id.value));

    return {{QStringLiteral("format"), kFormatName},
            {QStringLiteral("version"), kFormatVersion},
            {QStringLiteral("nextId"), static_cast<double>(scene.nextIdValue())},
            {QStringLiteral("settings"), settings},
            {QStringLiteral("objects"), objects},
            {QStringLiteral("selection"), selection}};
}

QByteArray SceneSerializer::toBytes(const SceneData &scene)
{
    return QJsonDocument(toJson(scene)).toJson(QJsonDocument::Indented);
}

bool SceneSerializer::fromJson(const QJsonObject &json, SceneData *target, QString *error)
{
    Reader r;
    const QString root;
    auto finish = [&](bool ok) {
        if (!ok) {
            if (error)
                *error = r.error;
            qCWarning(lcCore).noquote() << "Scene load failed:" << r.error;
        }
        return ok;
    };

    if (r.string(json, QStringLiteral("format"), root, {}, true) != kFormatName && !r.failed())
        r.fail(QStringLiteral("format"), QStringLiteral("not a SpatialAe scene"));
    const quint64 version = r.integer(json, QStringLiteral("version"), root, 0, true);
    if (!r.failed() && (version < 1 || version > static_cast<quint64>(kFormatVersion))) {
        r.fail(QStringLiteral("version"),
               QStringLiteral("unsupported version %1 (this build reads up to %2)")
                   .arg(version)
                   .arg(kFormatVersion));
    }
    if (r.failed())
        return finish(false);

    SceneData scene;
    scene.m_nextId = r.integer(json, QStringLiteral("nextId"), root, 0, true);
    scene.m_settings = readSettings(r, r.object(json, QStringLiteral("settings"), root),
                                    QStringLiteral("settings"));

    // Pass 1: create every object. Pass 2: link parents in array order, so
    // sibling order is the order of appearance and forward references work.
    const QJsonArray objects = r.array(json, QStringLiteral("objects"), root, true);
    QList<QPair<ObjectId, ObjectId>> links; // child, parent
    for (qsizetype i = 0; i < objects.size() && !r.failed(); ++i) {
        const QString p = Reader::index(QStringLiteral("objects"), i);
        if (!objects.at(i).isObject()) {
            r.fail(p, QStringLiteral("expected an object"));
            break;
        }
        const QJsonObject o = objects.at(i).toObject();
        SceneObject obj;
        obj.id = ObjectId(r.integer(o, QStringLiteral("id"), p, 0, true));
        const ObjectId parent(r.integer(o, QStringLiteral("parent"), p, 0));
        const QString typeName = r.string(o, QStringLiteral("type"), p, {}, true);
        if (!r.failed() && !objectTypeFromName(typeName, &obj.type))
            r.fail(Reader::join(p, QStringLiteral("type")),
                   QStringLiteral("unknown object type '%1'").arg(typeName));
        obj.name = r.string(o, QStringLiteral("name"), p);
        obj.visible = r.boolean(o, QStringLiteral("visible"), p, true);
        obj.locked = r.boolean(o, QStringLiteral("locked"), p, false);
        obj.is3D = r.boolean(o, QStringLiteral("is3D"), p, true);
        obj.revision = o.contains(QStringLiteral("revision"))
                           ? r.bigInteger(o, QStringLiteral("revision"), p)
                           : 1;
        obj.transform = readTransform(r, r.object(o, QStringLiteral("transform"), p),
                                      Reader::join(p, QStringLiteral("transform")));
        obj.data = readData(r, obj.type, r.object(o, QStringLiteral("data"), p),
                            Reader::join(p, QStringLiteral("data")));
        obj.animation = readAnimation(r, r.array(o, QStringLiteral("animation"), p),
                                      Reader::join(p, QStringLiteral("animation")));
        obj.sync = readSync(r, r.object(o, QStringLiteral("sync"), p),
                            Reader::join(p, QStringLiteral("sync")));
        if (r.failed())
            break;

        if (!obj.id.isValid()) {
            r.fail(Reader::join(p, QStringLiteral("id")), QStringLiteral("id must be at least 1"));
        } else if (obj.id.value >= scene.m_nextId) {
            r.fail(Reader::join(p, QStringLiteral("id")),
                   QStringLiteral("id %1 is not below nextId %2").arg(obj.id.value).arg(scene.m_nextId));
        } else if (scene.contains(obj.id)) {
            r.fail(Reader::join(p, QStringLiteral("id")),
                   QStringLiteral("duplicate id %1").arg(obj.id.value));
        } else if (const QStringList dataErrors = validateObjectData(obj.data); !dataErrors.isEmpty()) {
            r.fail(Reader::join(p, QStringLiteral("data")), dataErrors.join(QStringLiteral("; ")));
        } else if (!obj.transform.isValid()) {
            r.fail(Reader::join(p, QStringLiteral("transform")), QStringLiteral("invalid transform"));
        } else {
            links.append({obj.id, parent});
            scene.m_objects.emplace(obj.id, std::move(obj));
        }
    }
    for (qsizetype i = 0; i < links.size() && !r.failed(); ++i) {
        const auto &[child, parent] = links.at(i);
        if (parent.isValid() && !scene.contains(parent)) {
            r.fail(Reader::join(Reader::index(QStringLiteral("objects"), i), QStringLiteral("parent")),
                   QStringLiteral("object %1 references missing parent %2")
                       .arg(child.value)
                       .arg(parent.value));
            break;
        }
        SceneObject &obj = scene.m_objects.at(child);
        obj.parent = parent;
        (parent.isValid() ? scene.m_objects.at(parent).children : scene.m_roots).append(child);
    }

    const QJsonArray selection = r.array(json, QStringLiteral("selection"), root);
    for (qsizetype i = 0; i < selection.size() && !r.failed(); ++i) {
        const double v = selection.at(i).toDouble(-1.0);
        const ObjectId id(v >= 1.0 && v <= kMaxExactInteger && std::floor(v) == v
                              ? static_cast<quint64>(v)
                              : 0);
        if (!scene.contains(id) || scene.m_selection.contains(id))
            r.fail(Reader::index(QStringLiteral("selection"), i),
                   QStringLiteral("unknown or repeated object id"));
        else
            scene.m_selection.append(id);
    }
    if (r.failed())
        return finish(false);

    // Catches what the per-field checks cannot: cycles, settings, sync rules.
    const QStringList integrity = scene.validateIntegrity();
    if (!integrity.isEmpty()) {
        r.fail(QStringLiteral("objects"), integrity.join(QStringLiteral("; ")));
        return finish(false);
    }

    scene.m_revision = target->m_revision + 1;
    scene.m_changes = ChangeSet{};
    scene.m_changes.reset = true;
    *target = std::move(scene);
    return finish(true);
}

bool SceneSerializer::fromBytes(const QByteArray &bytes, SceneData *target, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        const QString message =
            doc.isNull() ? QStringLiteral("invalid JSON at offset %1: %2")
                               .arg(parseError.offset)
                               .arg(parseError.errorString())
                         : QStringLiteral("top level must be a JSON object");
        if (error)
            *error = message;
        qCWarning(lcCore).noquote() << "Scene load failed:" << message;
        return false;
    }
    return fromJson(doc.object(), target, error);
}

QJsonArray SceneSerializer::animationToJson(const anim::AnimationContainer &animation)
{
    return writeAnimation(animation);
}

std::optional<anim::AnimationContainer> SceneSerializer::animationFromJson(const QJsonArray &json, QString *error)
{
    Reader r;
    AnimationContainer a = readAnimation(r, json, QStringLiteral("animation"));
    if (!r.failed()) {
        if (const QStringList problems = a.validate(); !problems.isEmpty())
            r.fail(QStringLiteral("animation"), problems.join(QStringLiteral("; ")));
    }
    if (r.failed()) {
        if (error)
            *error = r.error;
        return std::nullopt;
    }
    return a;
}

} // namespace spatialae::scene
