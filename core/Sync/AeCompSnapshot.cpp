#include "Sync/AeCompSnapshot.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonValue>
#include <QtCore/QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace spatialae::sync {

math::Vec3 AeProperty::vec3(const math::Vec3 &fallback) const
{
    return {value.size() > 0 ? value[0] : fallback.x, value.size() > 1 ? value[1] : fallback.y,
            value.size() > 2 ? value[2] : fallback.z};
}

double AeProperty::scalar(double fallback) const
{
    return value.isEmpty() ? fallback : value[0];
}

QString AeLayer::displayName() const
{
    return name.isEmpty() ? sourceName : name;
}

bool AeLayer::spans(double t) const
{
    const double a = std::min(inPoint, inPoint + duration);
    const double b = std::max(inPoint, inPoint + duration);
    return t >= a && t < b;
}

namespace {

// Reads with a JSON path for error messages; keeps the first error only.
class Reader
{
public:
    [[nodiscard]] bool failed() const { return !m_error.isEmpty(); }
    [[nodiscard]] const QString &error() const { return m_error; }

    void fail(const QString &path, const QString &message)
    {
        if (m_error.isEmpty())
            m_error = path.isEmpty() ? message : path + QStringLiteral(": ") + message;
    }

    static QString join(const QString &path, const QString &key)
    {
        return path.isEmpty() ? key : path + QLatin1Char('.') + key;
    }
    static QString at(const QString &path, qsizetype i)
    {
        return path + QStringLiteral("[%1]").arg(i);
    }

    double number(const QJsonObject &o, const QString &key, const QString &path, double fallback,
                  bool required = false, double min = -std::numeric_limits<double>::max(),
                  double max = std::numeric_limits<double>::max())
    {
        const QJsonValue v = o.value(key);
        if (v.isUndefined() || v.isNull()) {
            if (required)
                fail(join(path, key), QStringLiteral("missing"));
            return fallback;
        }
        if (!v.isDouble() || !std::isfinite(v.toDouble())) {
            fail(join(path, key), QStringLiteral("must be a finite number"));
            return fallback;
        }
        const double d = v.toDouble();
        if (d < min || d > max) {
            fail(join(path, key), QStringLiteral("%1 is out of range").arg(d));
            return fallback;
        }
        return d;
    }

    qint64 integer(const QJsonObject &o, const QString &key, const QString &path, qint64 fallback,
                   bool required = false, qint64 min = 0, qint64 max = (qint64(1) << 53))
    {
        const double d = number(o, key, path, static_cast<double>(fallback), required, static_cast<double>(min),
                                static_cast<double>(max));
        if (d != std::floor(d)) {
            fail(join(path, key), QStringLiteral("must be an integer"));
            return fallback;
        }
        return static_cast<qint64>(d);
    }

    QString string(const QJsonObject &o, const QString &key, const QString &path, bool required = false)
    {
        const QJsonValue v = o.value(key);
        if (v.isUndefined()) {
            if (required)
                fail(join(path, key), QStringLiteral("missing"));
            return {};
        }
        if (!v.isString()) {
            fail(join(path, key), QStringLiteral("must be a string"));
            return {};
        }
        return v.toString();
    }

    bool boolean(const QJsonObject &o, const QString &key, const QString &path, bool fallback)
    {
        const QJsonValue v = o.value(key);
        if (v.isUndefined())
            return fallback;
        if (!v.isBool()) {
            fail(join(path, key), QStringLiteral("must be true or false"));
            return fallback;
        }
        return v.toBool();
    }

    QJsonObject object(const QJsonObject &o, const QString &key, const QString &path, bool required = false)
    {
        const QJsonValue v = o.value(key);
        if (v.isUndefined()) {
            if (required)
                fail(join(path, key), QStringLiteral("missing"));
            return {};
        }
        if (!v.isObject()) {
            fail(join(path, key), QStringLiteral("must be an object"));
            return {};
        }
        return v.toObject();
    }

    // A list of finite numbers with a length in [minLen, maxLen]; empty for
    // an absent or null value.
    QList<double> numbers(const QJsonObject &o, const QString &key, const QString &path, qsizetype minLen,
                          qsizetype maxLen)
    {
        const QJsonValue v = o.value(key);
        if (v.isUndefined() || v.isNull())
            return {};
        if (v.isDouble()) { // a 1D value
            if (!std::isfinite(v.toDouble()) || minLen > 1) {
                fail(join(path, key), QStringLiteral("must be %1 finite numbers").arg(minLen));
                return {};
            }
            return {v.toDouble()};
        }
        const QJsonArray a = v.toArray();
        if (!v.isArray() || a.size() < minLen || a.size() > maxLen) {
            fail(join(path, key), QStringLiteral("must be %1-%2 finite numbers").arg(minLen).arg(maxLen));
            return {};
        }
        QList<double> out;
        out.reserve(a.size());
        for (const QJsonValue &e : a) {
            if (!e.isDouble() || !std::isfinite(e.toDouble())) {
                fail(join(path, key), QStringLiteral("must contain finite numbers only"));
                return {};
            }
            out.push_back(e.toDouble());
        }
        return out;
    }

private:
    QString m_error;
};

AeLayerKind kindFromName(const QString &name)
{
    if (name == QLatin1String("av"))
        return AeLayerKind::Av;
    if (name == QLatin1String("camera"))
        return AeLayerKind::Camera;
    if (name == QLatin1String("light"))
        return AeLayerKind::Light;
    if (name == QLatin1String("text"))
        return AeLayerKind::Text;
    if (name == QLatin1String("shape"))
        return AeLayerKind::Shape;
    if (name == QLatin1String("3d-model"))
        return AeLayerKind::Model3D;
    if (name == QLatin1String("parametric-mesh"))
        return AeLayerKind::ParametricMesh;
    return AeLayerKind::Unknown;
}

std::optional<AeTime> readTime(Reader &r, const QJsonObject &o, const QString &key, const QString &path,
                               bool required)
{
    const QJsonValue v = o.value(key);
    if (v.isUndefined() || v.isNull()) {
        if (required)
            r.fail(Reader::join(path, key), QStringLiteral("missing"));
        return std::nullopt;
    }
    const QJsonArray a = v.toArray();
    // A_Time: a 32-bit value over a 32-bit scale > 0.
    if (!v.isArray() || a.size() != 2 || !a[0].isDouble() || !a[1].isDouble() ||
        a[0].toDouble() != std::floor(a[0].toDouble()) || a[1].toDouble() != std::floor(a[1].toDouble()) ||
        std::fabs(a[0].toDouble()) > 2147483647.0 || a[1].toDouble() < 1.0 || a[1].toDouble() > 4294967295.0) {
        r.fail(Reader::join(path, key), QStringLiteral("must be [value, scale] integers with scale > 0"));
        return std::nullopt;
    }
    return AeTime{static_cast<qint64>(a[0].toDouble()), static_cast<qint64>(a[1].toDouble())};
}

QList<AeEase> readEases(Reader &r, const QJsonObject &o, const QString &key, const QString &path)
{
    QList<AeEase> out;
    const QJsonArray a = o.value(key).toArray();
    for (qsizetype i = 0; i < a.size(); ++i) {
        const QJsonObject e = a[i].toObject();
        const QString ep = Reader::at(Reader::join(path, key), i);
        out.push_back({r.number(e, QStringLiteral("speed"), ep, 0.0, true),
                       r.number(e, QStringLiteral("influence"), ep, 0.0, true, 0.0, 100.0)});
    }
    return out;
}

// Keyframes in strictly increasing time order.
QList<AeKeyframe> readKeyframes(Reader &r, const QJsonObject &o, const QString &path)
{
    QList<AeKeyframe> keys;
    const QJsonValue v = o.value(QStringLiteral("keyframes"));
    if (v.isUndefined())
        return keys;
    if (!v.isArray()) {
        r.fail(Reader::join(path, QStringLiteral("keyframes")), QStringLiteral("must be an array"));
        return keys;
    }
    const QJsonArray a = v.toArray();
    for (qsizetype i = 0; i < a.size(); ++i) {
        const QString kp = Reader::at(Reader::join(path, QStringLiteral("keyframes")), i);
        const QJsonObject k = a[i].toObject();
        AeKeyframe key;
        if (k.contains(QStringLiteral("t")) || !k.contains(QStringLiteral("time"))) {
            key.t = readTime(r, k, QStringLiteral("t"), kp, true).value_or(AeTime{});
        } else {
            // Reads through the CEP panel: ExtendScript gives keyframe times
            // in seconds only. Kept to 10 microseconds (scale 100000: up to
            // about 6 hours) and marked inexact; such reads are never edited.
            const double seconds = r.number(k, QStringLiteral("time"), kp, 0.0, true, -21000.0, 21000.0);
            key.t = AeTime{static_cast<qint64>(std::llround(seconds * 100000.0)), 100000};
            key.exactTime = false;
        }
        key.value = r.numbers(k, QStringLiteral("value"), kp, 1, 4);
        key.in = r.string(k, QStringLiteral("in"), kp, true);
        key.out = r.string(k, QStringLiteral("out"), kp, true);
        key.inEase = readEases(r, k, QStringLiteral("inEase"), kp);
        key.outEase = readEases(r, k, QStringLiteral("outEase"), kp);
        for (const QJsonValue &f : k.value(QStringLiteral("flags")).toArray())
            key.flags.push_back(f.toString());
        if (k.contains(QStringLiteral("inTangent")) || k.contains(QStringLiteral("outTangent"))) {
            key.inTangent = r.numbers(k, QStringLiteral("inTangent"), kp, 2, 3);
            key.outTangent = r.numbers(k, QStringLiteral("outTangent"), kp, 2, 3);
        }
        if (!keys.isEmpty() && !(keys.back().t < key.t))
            r.fail(kp, QStringLiteral("keyframe times must increase"));
        keys.push_back(std::move(key));
    }
    return keys;
}

AeProperty readProperty(Reader &r, const QJsonObject &group, const QString &key, const QString &path)
{
    AeProperty p;
    // Absent: the layer has no such property. Null: AE reports it as not
    // legal for this layer (AEGP_IsStreamLegal). Both mean "not present".
    if (!group.contains(key) || group.value(key).isNull())
        return p;
    const QJsonObject o = r.object(group, key, path);
    const QString pp = Reader::join(path, key);
    p.present = true;
    p.streamType = r.string(o, QStringLiteral("streamType"), pp);
    p.value = r.numbers(o, QStringLiteral("value"), pp, 1, 4);
    p.preExpressionValue = r.numbers(o, QStringLiteral("preExpressionValue"), pp, 1, 4);
    p.keys = static_cast<int>(r.integer(o, QStringLiteral("keys"), pp, 0, false, 0, 1000000000));
    p.varying = r.boolean(o, QStringLiteral("varying"), pp, false);
    p.separated = r.boolean(o, QStringLiteral("separated"), pp, false);
    if (o.contains(QStringLiteral("expression"))) {
        const QJsonObject e = r.object(o, QStringLiteral("expression"), pp);
        const QString ep = Reader::join(pp, QStringLiteral("expression"));
        p.hasExpression = true;
        p.expression = r.string(e, QStringLiteral("text"), ep, true);
        p.expressionEnabled = r.boolean(e, QStringLiteral("enabled"), ep, false);
        p.expressionTruncated = r.boolean(e, QStringLiteral("truncated"), ep, false);
    }
    p.keyframesListed = o.contains(QStringLiteral("keyframes"));
    p.keyframes = readKeyframes(r, o, pp);
    p.keyframesTruncated = r.boolean(o, QStringLiteral("keyframesTruncated"), pp, false);
    // Expressions on separated dimensions count as the property's.
    const QJsonArray dims = o.value(QStringLiteral("dimensions")).toArray();
    for (qsizetype i = 0; i < dims.size(); ++i) {
        const QJsonObject dj = dims[i].toObject();
        const QString dp = Reader::at(Reader::join(pp, QStringLiteral("dimensions")), i);
        AeDimension d;
        d.value = r.numbers(dj, QStringLiteral("value"), dp, 1, 1);
        d.keys = static_cast<int>(r.integer(dj, QStringLiteral("keys"), dp, 0, false, 0, 1000000000));
        d.keyframes = readKeyframes(r, dj, dp);
        if (dj.contains(QStringLiteral("keyframes")))
            p.keyframesListed = true;
        const QJsonObject e = dj.value(QStringLiteral("expression")).toObject();
        if (!e.isEmpty()) {
            d.hasExpression = !e.value(QStringLiteral("text")).toString().isEmpty();
            d.expressionEnabled = e.value(QStringLiteral("enabled")).toBool();
            p.hasExpression = true;
            p.expressionEnabled = p.expressionEnabled || d.expressionEnabled;
            p.expressionTruncated = p.expressionTruncated || e.value(QStringLiteral("truncated")).toBool();
        }
        p.dimensions.push_back(std::move(d));
    }
    return p;
}

AeLayer readLayer(Reader &r, const QJsonObject &o, const QString &path, bool native = false)
{
    AeLayer l;
    l.record = o;
    l.index = static_cast<int>(r.integer(o, QStringLiteral("index"), path, 0, true, 0, 1000000));
    constexpr qint64 kMinId = -(qint64(1) << 53);
    l.id = native ? r.integer(o, QStringLiteral("id"), path, 0, true, kMinId, kAeNativeIdMax)
                  : r.integer(o, QStringLiteral("id"), path, 0, true, 1);
    l.name = r.string(o, QStringLiteral("name"), path);
    l.sourceName = r.string(o, QStringLiteral("sourceName"), path);
    l.objectType = r.string(o, QStringLiteral("objectType"), path, true);
    l.kind = kindFromName(l.objectType);
    l.parentId = native ? r.integer(o, QStringLiteral("parentId"), path, 0, false, kMinId)
                        : r.integer(o, QStringLiteral("parentId"), path, 0);

    const QJsonValue flags = o.value(QStringLiteral("flags"));
    if (!flags.isArray()) {
        r.fail(Reader::join(path, QStringLiteral("flags")), QStringLiteral("must be an array of names"));
    } else {
        for (const QJsonValue &f : flags.toArray()) {
            if (!f.isString())
                r.fail(Reader::join(path, QStringLiteral("flags")), QStringLiteral("must be an array of names"));
            l.flags << f.toString();
        }
    }
    const auto has = [&](const char *flag) { return l.flags.contains(QLatin1String(flag)); };
    l.videoActive = has("videoActive");
    l.locked = has("locked");
    l.is3D = has("is3D");
    l.isNull = has("null");
    l.adjustment = has("adjustment");
    l.guide = has("guide");
    l.lookAtPointOfInterest = has("lookAtPointOfInterest");
    l.autoOrientAlongPath = has("autoOrientAlongPath");
    l.lookAtCamera = has("lookAtCamera");

    l.inPoint = r.number(o, QStringLiteral("inPoint"), path, 0.0);
    l.duration = r.number(o, QStringLiteral("duration"), path, 0.0);
    l.startTime = r.number(o, QStringLiteral("startTime"), path, 0.0);
    l.stretch = r.number(o, QStringLiteral("stretch"), path, 1.0);

    if (o.contains(QStringLiteral("source"))) {
        const QJsonObject s = r.object(o, QStringLiteral("source"), path);
        const QString sp = Reader::join(path, QStringLiteral("source"));
        AeLayerSource src;
        src.id = r.integer(s, QStringLiteral("id"), sp, 0);
        src.name = r.string(s, QStringLiteral("name"), sp);
        src.kind = r.string(s, QStringLiteral("kind"), sp);
        src.width = static_cast<int>(r.integer(s, QStringLiteral("width"), sp, 0, false, 0, 1000000));
        src.height = static_cast<int>(r.integer(s, QStringLiteral("height"), sp, 0, false, 0, 1000000));
        src.missing = r.boolean(s, QStringLiteral("missing"), sp, false);
        const QList<double> c = r.numbers(s, QStringLiteral("color"), sp, 3, 4);
        if (!c.isEmpty())
            src.solidColor = math::Vec3(c[0], c[1], c[2]);
        src.path = r.string(s, QStringLiteral("path"), sp);
        l.source = src;
    }
    const QList<double> b = r.numbers(o, QStringLiteral("bounds"), path, 4, 4);
    if (!b.isEmpty())
        l.bounds = std::array<double, 4>{b[0], b[1], b[2], b[3]};

    const QJsonObject t = r.object(o, QStringLiteral("transform"), path);
    const QString tp = Reader::join(path, QStringLiteral("transform"));
    l.anchorPoint = readProperty(r, t, QStringLiteral("anchorPoint"), tp);
    l.position = readProperty(r, t, QStringLiteral("position"), tp);
    l.scale = readProperty(r, t, QStringLiteral("scale"), tp);
    l.orientation = readProperty(r, t, QStringLiteral("orientation"), tp);
    l.rotationX = readProperty(r, t, QStringLiteral("rotationX"), tp);
    l.rotationY = readProperty(r, t, QStringLiteral("rotationY"), tp);
    l.rotationZ = readProperty(r, t, QStringLiteral("rotationZ"), tp);
    l.opacity = readProperty(r, t, QStringLiteral("opacity"), tp);
    if (o.contains(QStringLiteral("geometry"))) {
        const QJsonObject g = r.object(o, QStringLiteral("geometry"), path);
        l.extrusionDepth = readProperty(r, g, QStringLiteral("extrusionDepth"), Reader::join(path, QStringLiteral("geometry")));
    }

    if (o.contains(QStringLiteral("camera"))) {
        const QJsonObject c = r.object(o, QStringLiteral("camera"), path);
        const QString cp = Reader::join(path, QStringLiteral("camera"));
        l.cameraType = r.string(c, QStringLiteral("cameraType"), cp);
        l.zoom = readProperty(r, c, QStringLiteral("zoom"), cp);
        l.depthOfField = readProperty(r, c, QStringLiteral("depthOfField"), cp);
        l.focusDistance = readProperty(r, c, QStringLiteral("focusDistance"), cp);
        l.aperture = readProperty(r, c, QStringLiteral("aperture"), cp);
        l.blurLevel = readProperty(r, c, QStringLiteral("blurLevel"), cp);
    }
    if (o.contains(QStringLiteral("light"))) {
        const QJsonObject c = r.object(o, QStringLiteral("light"), path);
        const QString cp = Reader::join(path, QStringLiteral("light"));
        l.lightType = r.string(c, QStringLiteral("lightType"), cp);
        l.intensity = readProperty(r, c, QStringLiteral("intensity"), cp);
        l.color = readProperty(r, c, QStringLiteral("color"), cp);
        l.coneAngle = readProperty(r, c, QStringLiteral("coneAngle"), cp);
        l.coneFeather = readProperty(r, c, QStringLiteral("coneFeather"), cp);
        l.castsShadows = readProperty(r, c, QStringLiteral("castsShadows"), cp);
        l.shadowDarkness = readProperty(r, c, QStringLiteral("shadowDarkness"), cp);
        l.shadowDiffusion = readProperty(r, c, QStringLiteral("shadowDiffusion"), cp);
        l.falloffType = readProperty(r, c, QStringLiteral("falloffType"), cp);
        l.falloffStart = readProperty(r, c, QStringLiteral("falloffStart"), cp);
        l.falloffDistance = readProperty(r, c, QStringLiteral("falloffDistance"), cp);
        l.lightSourceId = r.integer(c, QStringLiteral("sourceLayerId"), cp, 0);
    }

    const QList<double> m = r.numbers(o, QStringLiteral("toWorld"), path, 16, 16);
    if (m.size() == 16) {
        // Row-major A_Matrix4 with row vectors (p' = p * A) is, element for
        // element, column-major storage of the column-vector matrix.
        math::Mat4 world;
        for (int i = 0; i < 16; ++i)
            world.m[static_cast<size_t>(i)] = m[i];
        l.toWorld = world;
    }
    const QJsonArray errors = o.value(QStringLiteral("readErrors")).toArray();
    for (const QJsonValue &e : errors)
        l.readErrors << e.toString();
    return l;
}

} // namespace

AeParseResult parseAeComp(const QJsonObject &json, const AeCompSnapshot *previous)
{
    QHash<qint64, const AeLayer *> known;
    if (previous) {
        known.reserve(previous->layers.size());
        for (const AeLayer &l : previous->layers)
            known.insert(l.id, &l);
    }
    Reader r;
    AeCompSnapshot snap;
    const QJsonObject c = r.object(json, QStringLiteral("comp"), {}, true);
    const QString cp = QStringLiteral("comp");
    AeComp &comp = snap.comp;
    comp.record = c;
    comp.id = r.integer(c, QStringLiteral("id"), cp, 0, true, 1);
    comp.name = r.string(c, QStringLiteral("name"), cp);
    // AE comps are 4-30000 pixels on each side.
    comp.width = static_cast<int>(r.integer(c, QStringLiteral("width"), cp, 0, true, 1, 30000));
    comp.height = static_cast<int>(r.integer(c, QStringLiteral("height"), cp, 0, true, 1, 30000));
    comp.pixelAspect = r.number(c, QStringLiteral("pixelAspect"), cp, 1.0, true, 1e-3, 1e3);
    comp.frameRate = r.number(c, QStringLiteral("frameRate"), cp, 0.0, true, 1e-3, 1e4);
    comp.frameDuration = r.number(c, QStringLiteral("frameDuration"), cp, 0.0);
    comp.duration = r.number(c, QStringLiteral("duration"), cp, 0.0, true, 0.0);
    comp.currentTime = r.number(c, QStringLiteral("currentTime"), cp, 0.0, true);
    comp.displayStartTime = r.number(c, QStringLiteral("displayStartTime"), cp, 0.0);
    if (c.contains(QStringLiteral("defaultCameraDistance")))
        comp.defaultCameraDistance = r.number(c, QStringLiteral("defaultCameraDistance"), cp, 0.0, false, 1e-6);
    comp.layerCount = static_cast<int>(r.integer(c, QStringLiteral("layerCount"), cp, 0, true, 0, 1000000));
    comp.frameDurationExact = readTime(r, c, QStringLiteral("frameDurationExact"), cp, false);
    comp.currentTimeExact = readTime(r, c, QStringLiteral("currentTimeExact"), cp, false);
    if (comp.frameDurationExact && comp.frameDurationExact->value <= 0)
        r.fail(Reader::join(cp, QStringLiteral("frameDurationExact")), QStringLiteral("must be positive"));

    const QJsonValue layersValue = json.value(QStringLiteral("layers"));
    if (!layersValue.isArray())
        r.fail(QStringLiteral("layers"), QStringLiteral("must be an array"));
    const QJsonArray layers = layersValue.toArray();
    if (!r.failed() && layers.size() != comp.layerCount)
        r.fail(QStringLiteral("layers"), QStringLiteral("has %1 layers but the comp reports %2 (the comp changed "
                                                        "while it was read)")
                                             .arg(layers.size())
                                             .arg(comp.layerCount));
    QSet<qint64> ids;
    for (qsizetype i = 0; i < layers.size() && !r.failed(); ++i) {
        const QString lp = Reader::at(QStringLiteral("layers"), i);
        if (!layers[i].isObject()) {
            r.fail(lp, QStringLiteral("must be an object"));
            break;
        }
        const QJsonObject record = layers[i].toObject();
        // Records are shared, not copied, between reads: comparing one that
        // did not change is a pointer comparison.
        const AeLayer *same = known.value(static_cast<qint64>(record.value(QStringLiteral("id")).toDouble()));
        AeLayer layer = same && same->record == record ? *same : readLayer(r, record, lp);
        if (r.failed())
            break;
        if (layer.index != i)
            r.fail(Reader::join(lp, QStringLiteral("index")), QStringLiteral("expected %1").arg(i));
        if (ids.contains(layer.id))
            r.fail(Reader::join(lp, QStringLiteral("id")), QStringLiteral("layer id %1 appears twice").arg(layer.id));
        ids.insert(layer.id);
        snap.layers.push_back(std::move(layer));
    }
    for (const AeLayer &l : snap.layers) {
        if (r.failed())
            break;
        if (l.parentId != 0 && (!ids.contains(l.parentId) || l.parentId == l.id))
            r.fail(Reader::at(QStringLiteral("layers"), l.index) + QStringLiteral(".parentId"),
                   QStringLiteral("parent %1 is not a layer of this comp").arg(l.parentId));
    }

    AeParseResult result;
    if (r.failed())
        result.error = r.error();
    else
        result.snapshot = std::move(snap);
    return result;
}

namespace {

QJsonArray numbersJson(const QList<double> &v)
{
    QJsonArray a;
    for (const double d : v)
        a.push_back(d);
    return a;
}

QJsonArray easesJson(const QList<AeEase> &eases)
{
    QJsonArray a;
    for (const AeEase &e : eases)
        a.push_back(QJsonObject{{QStringLiteral("speed"), e.speed}, {QStringLiteral("influence"), e.influence}});
    return a;
}

QJsonArray keyframesJson(const QList<AeKeyframe> &keys)
{
    QJsonArray a;
    for (const AeKeyframe &k : keys) {
        QJsonObject o{{QStringLiteral("t"), QJsonArray{static_cast<double>(k.t.value), static_cast<double>(k.t.scale)}},
                      {QStringLiteral("value"), numbersJson(k.value)},
                      {QStringLiteral("in"), k.in},
                      {QStringLiteral("out"), k.out},
                      {QStringLiteral("inEase"), easesJson(k.inEase)},
                      {QStringLiteral("outEase"), easesJson(k.outEase)},
                      {QStringLiteral("flags"), QJsonArray::fromStringList(k.flags)}};
        if (!k.inTangent.isEmpty() || !k.outTangent.isEmpty()) {
            o.insert(QStringLiteral("inTangent"), numbersJson(k.inTangent));
            o.insert(QStringLiteral("outTangent"), numbersJson(k.outTangent));
        }
        a.push_back(o);
    }
    return a;
}

void putProperty(QJsonObject &group, const QString &key, const AeProperty &p)
{
    if (!p.present)
        return;
    QJsonObject o{{QStringLiteral("streamType"), p.streamType},
                  {QStringLiteral("value"), numbersJson(p.value)},
                  {QStringLiteral("keys"), p.keys},
                  {QStringLiteral("varying"), p.varying},
                  {QStringLiteral("separated"), p.separated}};
    if (!p.preExpressionValue.isEmpty())
        o.insert(QStringLiteral("preExpressionValue"), numbersJson(p.preExpressionValue));
    if (p.hasExpression)
        o.insert(QStringLiteral("expression"), QJsonObject{{QStringLiteral("text"), p.expression},
                                                           {QStringLiteral("enabled"), p.expressionEnabled},
                                                           {QStringLiteral("truncated"), p.expressionTruncated}});
    if (p.keyframesListed || !p.keyframes.isEmpty())
        o.insert(QStringLiteral("keyframes"), keyframesJson(p.keyframes));
    if (p.keyframesTruncated)
        o.insert(QStringLiteral("keyframesTruncated"), true);
    if (!p.dimensions.isEmpty()) {
        QJsonArray dims;
        for (const AeDimension &d : p.dimensions) {
            QJsonObject dj{{QStringLiteral("value"), numbersJson(d.value)}, {QStringLiteral("keys"), d.keys},
                           {QStringLiteral("keyframes"), keyframesJson(d.keyframes)}};
            dims.push_back(dj);
        }
        o.insert(QStringLiteral("dimensions"), dims);
    }
    group.insert(key, o);
}

} // namespace

QJsonObject aeLayerToJson(const AeLayer &l)
{
    QJsonObject o{{QStringLiteral("index"), l.index},
                  {QStringLiteral("id"), static_cast<double>(l.id)},
                  {QStringLiteral("name"), l.name},
                  {QStringLiteral("sourceName"), l.sourceName},
                  {QStringLiteral("objectType"), l.objectType},
                  {QStringLiteral("parentId"), static_cast<double>(l.parentId)},
                  {QStringLiteral("flags"), QJsonArray::fromStringList(l.flags)},
                  {QStringLiteral("inPoint"), l.inPoint},
                  {QStringLiteral("duration"), l.duration},
                  {QStringLiteral("startTime"), l.startTime},
                  {QStringLiteral("stretch"), l.stretch}};
    QJsonObject t;
    putProperty(t, QStringLiteral("anchorPoint"), l.anchorPoint);
    putProperty(t, QStringLiteral("position"), l.position);
    putProperty(t, QStringLiteral("scale"), l.scale);
    putProperty(t, QStringLiteral("orientation"), l.orientation);
    putProperty(t, QStringLiteral("rotationX"), l.rotationX);
    putProperty(t, QStringLiteral("rotationY"), l.rotationY);
    putProperty(t, QStringLiteral("rotationZ"), l.rotationZ);
    putProperty(t, QStringLiteral("opacity"), l.opacity);
    o.insert(QStringLiteral("transform"), t);
    if (l.kind == AeLayerKind::Camera) {
        QJsonObject c{{QStringLiteral("cameraType"), l.cameraType}};
        putProperty(c, QStringLiteral("zoom"), l.zoom);
        putProperty(c, QStringLiteral("depthOfField"), l.depthOfField);
        putProperty(c, QStringLiteral("focusDistance"), l.focusDistance);
        putProperty(c, QStringLiteral("aperture"), l.aperture);
        putProperty(c, QStringLiteral("blurLevel"), l.blurLevel);
        o.insert(QStringLiteral("camera"), c);
    }
    return o;
}

std::optional<AeLayer> parseNativeLayer(const QJsonObject &json, QString *error)
{
    Reader r;
    AeLayer l = readLayer(r, json, QStringLiteral("layer"), true);
    if (r.failed()) {
        if (error)
            *error = r.error();
        return std::nullopt;
    }
    if (!l.isNative()) {
        if (error)
            *error = QStringLiteral("layer: not a SpatialAe layer");
        return std::nullopt;
    }
    return l;
}

} // namespace spatialae::sync
