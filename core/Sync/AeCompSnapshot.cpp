#include "Sync/AeCompSnapshot.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonValue>
#include <QtCore/QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace raf3d::sync {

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
    // Expressions on separated dimensions count as the property's.
    const QJsonArray dims = o.value(QStringLiteral("dimensions")).toArray();
    for (const QJsonValue &d : dims) {
        const QJsonObject e = d.toObject().value(QStringLiteral("expression")).toObject();
        if (!e.isEmpty()) {
            p.hasExpression = true;
            p.expressionEnabled = p.expressionEnabled || e.value(QStringLiteral("enabled")).toBool();
            p.expressionTruncated = p.expressionTruncated || e.value(QStringLiteral("truncated")).toBool();
        }
    }
    return p;
}

AeLayer readLayer(Reader &r, const QJsonObject &o, const QString &path)
{
    AeLayer l;
    l.record = o;
    l.index = static_cast<int>(r.integer(o, QStringLiteral("index"), path, 0, true, 0, 1000000));
    l.id = r.integer(o, QStringLiteral("id"), path, 0, true, 1);
    l.name = r.string(o, QStringLiteral("name"), path);
    l.sourceName = r.string(o, QStringLiteral("sourceName"), path);
    l.objectType = r.string(o, QStringLiteral("objectType"), path, true);
    l.kind = kindFromName(l.objectType);
    l.parentId = r.integer(o, QStringLiteral("parentId"), path, 0);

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

AeParseResult parseAeComp(const QJsonObject &json)
{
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
        AeLayer layer = readLayer(r, layers[i].toObject(), lp);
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

} // namespace raf3d::sync
