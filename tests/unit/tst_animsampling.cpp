// Keyframe sampling.
//
// The "ae*" cases rebuild channels from the key data After Effects 26.3
// reported (tests/fixtures/ae-measurements/results5.json, from probe5.jsx)
// and compare SpatialAe's samples with AE's valueAtTime() at 61 times each,
// including before the first and after the last key.

#include "Animation/Animation.h"
#include "Animation/Sampling.h"
#include "Math/Euler.h"
#include "Math/Quat.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::anim;

namespace {

QJsonObject loadResults()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_FIXTURES_DIR) + QStringLiteral("/results5.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

Value valueFrom(const QJsonValue &json)
{
    Value v;
    if (json.isDouble()) {
        v.v[0] = json.toDouble();
        return v;
    }
    const QJsonArray a = json.toArray();
    v.dimensions = static_cast<int>(a.size());
    for (qsizetype i = 0; i < a.size() && i < kMaxDimensions; ++i)
        v.v[static_cast<size_t>(i)] = a.at(i).toDouble();
    return v;
}

math::Vec3 vecFrom(const QJsonValue &json)
{
    const QJsonArray a = json.toArray();
    return a.size() == 3 ? math::Vec3{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()} : math::Vec3{};
}

Interpolation interpolationFrom(const QJsonValue &json)
{
    Interpolation i = Interpolation::Linear;
    interpolationFromName(json.toString(), &i);
    return i;
}

QList<TemporalEase> easeFrom(const QJsonValue &json)
{
    QList<TemporalEase> out;
    for (const QJsonValue &e : json.toArray())
        out.append({e[QStringLiteral("speed")].toDouble(), e[QStringLiteral("influence")].toDouble()});
    return out;
}

// A keyframe list exactly as AE reported it.
QList<Keyframe> keysFrom(const QJsonObject &property)
{
    QList<Keyframe> keys;
    for (const QJsonValue &kv : property[QStringLiteral("keys")].toArray()) {
        const QJsonObject k = kv.toObject();
        Keyframe key;
        key.time = k[QStringLiteral("time")].toDouble();
        key.value = valueFrom(k[QStringLiteral("value")]);
        key.inInterpolation = interpolationFrom(k[QStringLiteral("in")]);
        key.outInterpolation = interpolationFrom(k[QStringLiteral("out")]);
        key.inEase = easeFrom(k[QStringLiteral("inEase")]);
        key.outEase = easeFrom(k[QStringLiteral("outEase")]);
        key.temporalContinuous = k[QStringLiteral("temporalContinuous")].toBool();
        key.temporalAutoBezier = k[QStringLiteral("temporalAutoBezier")].toBool();
        if (k.contains(QStringLiteral("inTangent"))) {
            key.inTangent = vecFrom(k[QStringLiteral("inTangent")]);
            key.outTangent = vecFrom(k[QStringLiteral("outTangent")]);
            key.spatialContinuous = k[QStringLiteral("spatialContinuous")].toBool();
            key.spatialAutoBezier = k[QStringLiteral("spatialAutoBezier")].toBool();
            key.roving = k[QStringLiteral("roving")].toBool();
        }
        keys.append(key);
    }
    return keys;
}

Channel channelFrom(const QJsonObject &property, ChannelKind kind)
{
    Channel c;
    c.property = property[QStringLiteral("matchName")].toString();
    c.dimensions = property[QStringLiteral("dimensions")].toInt();
    c.kind = kind;
    c.keyframes = keysFrom(property);
    return c;
}

QString describe(const Value &v)
{
    QStringList parts;
    for (int d = 0; d < v.dimensions; ++d)
        parts << QString::number(v.v[static_cast<size_t>(d)], 'g', 12);
    return QStringLiteral("(") + parts.join(QStringLiteral(", ")) + QStringLiteral(")");
}

double maxDifference(const Value &a, const Value &b)
{
    if (a.dimensions != b.dimensions)
        return INFINITY;
    double m = 0.0;
    for (int d = 0; d < a.dimensions; ++d)
        m = std::max(m, std::abs(a.v[static_cast<size_t>(d)] - b.v[static_cast<size_t>(d)]));
    return m;
}

Keyframe key(double time, double value, Interpolation in = Interpolation::Linear,
             Interpolation out = Interpolation::Linear)
{
    Keyframe k;
    k.time = time;
    k.value = Value::scalar(value);
    k.inInterpolation = in;
    k.outInterpolation = out;
    return k;
}

} // namespace

Q_DECLARE_METATYPE(spatialae::anim::ChannelKind)

class TestAnimSampling : public QObject
{
    Q_OBJECT

private:
    QJsonObject m_ae;

    void compareWithAe(const QString &name, ChannelKind kind, double tolerance)
    {
        const QJsonObject property = m_ae[name].toObject();
        QVERIFY2(!property.isEmpty(), qPrintable(QStringLiteral("missing fixture ") + name));
        const Channel channel = channelFrom(property, kind);
        const QStringList errors = validateChannel(channel);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QStringLiteral("; "))));
        const QJsonArray samples = property[QStringLiteral("samples")].toArray();
        QVERIFY(samples.size() > 40);
        double worst = 0.0;
        for (const QJsonValue &sv : samples) {
            const double t = sv[QStringLiteral("t")].toDouble();
            const Value expected = valueFrom(sv[QStringLiteral("v")]);
            const Sample s = sampleChannel(channel, t);
            QCOMPARE(s.source, SampleSource::Keyframes);
            QVERIFY(!s.unverified);
            const double diff = maxDifference(s.value, expected);
            worst = std::max(worst, diff);
            QVERIFY2(diff <= tolerance, qPrintable(QStringLiteral("%1 at t=%2: SpatialAe %3, AE %4")
                                                       .arg(name)
                                                       .arg(t)
                                                       .arg(describe(s.value), describe(expected))));
        }
        qInfo("%s: worst difference to AE %.3g", qPrintable(name), worst);
    }

private slots:
    void initTestCase()
    {
        m_ae = loadResults();
        QVERIFY2(!m_ae.isEmpty(), "AE fixture results5.json not found");
        QCOMPARE(m_ae[QStringLiteral("aeVersion")].toString(), QStringLiteral("26.3x87"));
        QVERIFY(m_ae[QStringLiteral("errors")].toArray().isEmpty());
    }

    // --- Measured in After Effects 26.3 --------------------------------------

    void aeTemporalInterpolation_data()
    {
        QTest::addColumn<QString>("name");
        for (const char *n : {"linear", "easy", "overshoot", "flatSpeed", "bigInfluence", "linearToBezier",
                              "bezierToLinear", "holdOut", "holdIn", "threeKeys"})
            QTest::newRow(n) << QString::fromLatin1(n);
    }

    // Scalar channels: linear, Bezier ease, overshoot, equal values with
    // speed, influences summing past 100%, mixed linear/Bezier sides, hold
    // out and hold in, three keys.
    void aeTemporalInterpolation()
    {
        QFETCH(QString, name);
        compareWithAe(name, ChannelKind::Generic, 1e-9);
    }

    // Scale: one ease per dimension, influence 0 on unused sides.
    void aePerDimensionEase()
    {
        compareWithAe(QStringLiteral("scale"), ChannelKind::Generic, 1e-9);
    }

    void aeSpatialPath_data()
    {
        QTest::addColumn<QString>("name");
        for (const char *n : {"pathEase", "pathLinear", "pathCurveLinear", "pathAuto"})
            QTest::newRow(n) << QString::fromLatin1(n);
    }

    // Position: Bezier path with temporal ease on the distance travelled.
    // AE's own arc-length approximation differs from the exact path by up to
    // 0.016 px (even on straight paths), hence the tolerance.
    void aeSpatialPath()
    {
        QFETCH(QString, name);
        compareWithAe(name, ChannelKind::Spatial, 0.02);
    }

    void aeOrientation_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("orientation") << QStringLiteral("orientation");
        QTest::newRow("wrap 350 -> 10") << QStringLiteral("orientationWrap");
    }

    // Orientation: shortest-path rotation, reported in [0, 360).
    void aeOrientation()
    {
        QFETCH(QString, name);
        const QJsonObject property = m_ae[name].toObject();
        const Channel channel = channelFrom(property, ChannelKind::Orientation);
        QVERIFY(validateChannel(channel).isEmpty());
        for (const QJsonValue &sv : property[QStringLiteral("samples")].toArray()) {
            const double t = sv[QStringLiteral("t")].toDouble();
            const Value ae = valueFrom(sv[QStringLiteral("v")]);
            const Value spatial = sampleChannel(channel, t).value;
            const math::Quat qa = math::quatFromEulerDegrees({ae.v[0], ae.v[1], ae.v[2]}, math::EulerOrder::XYZ);
            const math::Quat qr = math::quatFromEulerDegrees({spatial.v[0], spatial.v[1], spatial.v[2]}, math::EulerOrder::XYZ);
            QVERIFY2(math::fuzzySameRotation(qa, qr, 1e-9),
                     qPrintable(QStringLiteral("t=%1: SpatialAe %2, AE %3").arg(t).arg(describe(spatial), describe(ae))));
            QVERIFY2(maxDifference(spatial, ae) < 1e-6,
                     qPrintable(QStringLiteral("angles t=%1: SpatialAe %2, AE %3").arg(t).arg(describe(spatial), describe(ae))));
        }
    }

    // Separate Dimensions: X Position is its own scalar track (AE match name
    // "ADBE Position_0"); Y has no keys and keeps its static value.
    void aeSeparatedDimensions()
    {
        const QJsonObject x = m_ae[QStringLiteral("separatedX")].toObject();
        QCOMPARE(x[QStringLiteral("matchName")].toString(), QStringLiteral("ADBE Position_0"));
        const QJsonObject y = m_ae[QStringLiteral("separatedY")].toObject();
        QCOMPARE(y[QStringLiteral("numKeys")].toInt(), 0);

        Channel c;
        c.property = QString(property::kPosition);
        c.dimensions = 3;
        c.separated = true;
        c.separatedKeyframes = {keysFrom(x), {}, {}};
        c.staticValue = Value{{0, y[QStringLiteral("value")].toDouble(), 0, 0}, 3};
        QVERIFY(validateChannel(c).isEmpty());
        for (const QJsonValue &sv : x[QStringLiteral("samples")].toArray()) {
            const double t = sv[QStringLiteral("t")].toDouble();
            const Sample s = sampleChannel(c, t);
            QCOMPARE(s.source, SampleSource::Keyframes);
            QVERIFY(std::abs(s.value.v[0] - valueFrom(sv[QStringLiteral("v")]).v[0]) < 1e-9);
            QCOMPARE(s.value.v[1], 250.0);
        }
    }

    // AE applies an expression only when it has no error; SpatialAe uses AE's own
    // values for the times AE evaluated and flags every other time.
    void aeExpressionState()
    {
        const QJsonObject good = m_ae[QStringLiteral("exprGood")].toObject();
        Channel c;
        c.property = QString(property::kRotationZ);
        c.staticValue = Value::scalar(good[QStringLiteral("preExpressionAt1")].toDouble());
        c.expression.text = good[QStringLiteral("text")].toString();
        c.expression.enabled = good[QStringLiteral("enabled")].toBool();
        c.expression.error = good[QStringLiteral("error")].toString();
        c.expression.hostSamples = {{1.0, Value::scalar(good[QStringLiteral("valueAt1")].toDouble())}};
        QVERIFY(validateChannel(c).isEmpty());
        QVERIFY(c.expression.isActive());

        Sample atHost = sampleChannel(c, 1.0);
        QCOMPARE(atHost.source, SampleSource::HostExpressionSample);
        QCOMPARE(atHost.value.v[0], 15.0);
        QVERIFY(!atHost.expressionNotEvaluated);
        const Sample elsewhere = sampleChannel(c, 0.5);
        QCOMPARE(elsewhere.source, SampleSource::Static);
        QCOMPARE(elsewhere.value.v[0], 5.0);
        QVERIFY(elsewhere.expressionNotEvaluated);

        // A failing expression: AE keeps it enabled, reports the error and
        // shows the pre-expression value (measured: 0).
        const QJsonObject bad = m_ae[QStringLiteral("exprBad")].toObject();
        QVERIFY(bad[QStringLiteral("enabled")].toBool());
        QVERIFY(!bad[QStringLiteral("error")].toString().isEmpty());
        Channel b;
        b.property = QString(property::kRotationZ);
        b.staticValue = Value::scalar(0);
        b.expression.text = bad[QStringLiteral("text")].toString();
        b.expression.enabled = true;
        b.expression.error = bad[QStringLiteral("error")].toString();
        QVERIFY(!b.expression.isActive());
        const Sample s = sampleChannel(b, 1.0);
        QCOMPARE(s.value.v[0], bad[QStringLiteral("valueAt1")].toDouble());
        QVERIFY(!s.expressionNotEvaluated);
    }

    // --- Behaviour independent of AE fixtures ----------------------------------

    void staticAndMissingValues()
    {
        Channel c;
        c.property = QStringLiteral("x");
        c.dimensions = 2;
        Sample s = sampleChannel(c, 3.0);
        QCOMPARE(s.source, SampleSource::NoValue);
        QCOMPARE(s.value.dimensions, 2);
        c.staticValue = Value{{4, 5, 0, 0}, 2};
        s = sampleChannel(c, 3.0);
        QCOMPARE(s.source, SampleSource::Static);
        QCOMPARE(s.value, *c.staticValue);

        Channel sep;
        sep.property = QStringLiteral("y");
        sep.dimensions = 2;
        sep.separated = true;
        sep.separatedKeyframes = {{}, {}};
        QCOMPARE(sampleChannel(sep, 0).source, SampleSource::NoValue);
        sep.staticValue = Value{{1, 2, 0, 0}, 2};
        QCOMPARE(sampleChannel(sep, 0).source, SampleSource::Static);
    }

    void keyTimesAndEnds()
    {
        const QList<Keyframe> keys{key(1, 10), key(2, 20), key(4, 0)};
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, -100).v[0], 10.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 1).v[0], 10.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 2).v[0], 20.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 3).v[0], 10.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 4).v[0], 0.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 1e9).v[0], 0.0);
        QCOMPARE(sampleKeyframes({}, ChannelKind::Generic, 3, 0).dimensions, 3);
    }

    void holdKeys()
    {
        const QList<Keyframe> keys{key(0, 1, Interpolation::Linear, Interpolation::Hold), key(1, 2), key(2, 3)};
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 0.999).v[0], 1.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 1.0).v[0], 2.0);
        QCOMPARE(sampleKeyframes(keys, ChannelKind::Generic, 1, 1.5).v[0], 2.5);
    }

    // Linear sides use the segment's average speed even when the stored ease
    // is stale, so editing values keeps AE's behaviour.
    void linearSideFollowsValueChanges()
    {
        const QJsonObject property = m_ae[QStringLiteral("linearToBezier")].toObject();
        Channel doubled = channelFrom(property, ChannelKind::Generic);
        for (Keyframe &k : doubled.keyframes)
            k.value.v[0] *= 2.0; // stored linear speed (50) is now stale
        for (const QJsonValue &sv : property[QStringLiteral("samples")].toArray()) {
            const double t = sv[QStringLiteral("t")].toDouble();
            QVERIFY(std::abs(sampleChannel(doubled, t).value.v[0] - 2.0 * sv[QStringLiteral("v")][0].toDouble()) <
                    1e-9);
        }
    }

    // Empty ease lists use AE's defaults (speed 0, influence 1/6 on Bezier sides).
    void defaultEase()
    {
        QList<Keyframe> keys{key(0, 0, Interpolation::Bezier, Interpolation::Bezier),
                             key(1, 1, Interpolation::Bezier, Interpolation::Bezier)};
        const double mid = sampleKeyframes(keys, ChannelKind::Generic, 1, 0.5).v[0];
        QVERIFY(std::abs(mid - 0.5) < 1e-12); // symmetric ease
        keys[0].outEase = {{0.0, 100.0 / 6.0}};
        keys[1].inEase = {{0.0, 100.0 / 6.0}};
        QVERIFY(std::abs(sampleKeyframes(keys, ChannelKind::Generic, 1, 0.3).v[0] -
                         sampleKeyframes(QList<Keyframe>{key(0, 0, Interpolation::Bezier, Interpolation::Bezier),
                                                         key(1, 1, Interpolation::Bezier, Interpolation::Bezier)},
                                         ChannelKind::Generic, 1, 0.3)
                             .v[0]) < 1e-12);
    }

    void spatialPathLength()
    {
        Keyframe a;
        a.value = Value::vec3({0, 0, 0});
        Keyframe b;
        b.time = 1;
        b.value = Value::vec3({300, 400, 0});
        QVERIFY(std::abs(anim::spatialPathLength(a, b) - 500.0) < 1e-9);
        // Curved: compare with a fine polyline.
        a.outTangent = {0, 300, 0};
        b.inTangent = {0, 300, 100};
        double polyline = 0.0;
        math::Vec3 prev{0, 0, 0};
        const int n = 200000;
        for (int i = 1; i <= n; ++i) {
            const double u = static_cast<double>(i) / n;
            const double v = 1 - u;
            const math::Vec3 p = math::Vec3{0, 0, 0} * (v * v * v) + math::Vec3{0, 300, 0} * (3 * v * v * u) +
                                 math::Vec3{300, 700, 100} * (3 * v * u * u) + math::Vec3{300, 400, 0} * (u * u * u);
            polyline += (p - prev).length();
            prev = p;
        }
        QVERIFY(std::abs(anim::spatialPathLength(a, b) - polyline) < 1e-6);
    }

    // Spatial motion with linear timing moves at constant speed along the arc.
    void spatialConstantSpeed()
    {
        Keyframe a;
        a.value = Value::vec3({0, 0, 0});
        a.outTangent = {0, 300, 0};
        Keyframe b;
        b.time = 2;
        b.value = Value::vec3({300, 0, 0});
        b.inTangent = {0, 300, 0};
        const QList<Keyframe> keys{a, b};
        const double length = anim::spatialPathLength(a, b);
        double travelled = 0.0;
        Value prev = sampleKeyframes(keys, ChannelKind::Spatial, 3, 0);
        const int steps = 2000;
        for (int i = 1; i <= steps; ++i) {
            const Value v = sampleKeyframes(keys, ChannelKind::Spatial, 3, 2.0 * i / steps);
            const double step = std::hypot(v.v[0] - prev.v[0], v.v[1] - prev.v[1], v.v[2] - prev.v[2]);
            QVERIFY(std::abs(step - length / steps) < 1e-3);
            travelled += step;
            prev = v;
        }
        QVERIFY(std::abs(travelled - length) < 1e-3);
    }

    // AE's Orientation ease units were not measured: the sample says so.
    void orientationBezierIsFlaggedUnverified()
    {
        Channel c;
        c.property = QString(property::kOrientation);
        c.dimensions = 3;
        c.kind = ChannelKind::Orientation;
        Keyframe a;
        a.value = Value::vec3({0, 0, 0});
        a.outInterpolation = Interpolation::Bezier;
        Keyframe b;
        b.time = 1;
        b.value = Value::vec3({0, 90, 0});
        c.keyframes = {a, b};
        QVERIFY(sampleChannel(c, 0.5).unverified);
        c.keyframes[0].outInterpolation = Interpolation::Linear;
        QVERIFY(!sampleChannel(c, 0.5).unverified);
    }

    void validation_data()
    {
        QTest::addColumn<ChannelKind>("kind");
        QTest::addColumn<int>("dimensions");
        QTest::addColumn<bool>("separated");
        QTest::addColumn<bool>("tangent");
        QTest::addColumn<QString>("error");
        QTest::newRow("orientation 2D") << ChannelKind::Orientation << 2 << false << false
                                        << QStringLiteral("orientation channels have 3 dimensions");
        QTest::newRow("spatial 1D") << ChannelKind::Spatial << 1 << false << false
                                    << QStringLiteral("spatial channels have 2 or 3 dimensions");
        QTest::newRow("separated spatial") << ChannelKind::Spatial << 3 << true << false
                                           << QStringLiteral("separated dimensions are generic");
        QTest::newRow("tangent on generic") << ChannelKind::Generic << 1 << false << true
                                            << QStringLiteral("spatial tangents on a non-spatial property");
    }

    void validation()
    {
        QFETCH(ChannelKind, kind);
        QFETCH(int, dimensions);
        QFETCH(bool, separated);
        QFETCH(bool, tangent);
        QFETCH(QString, error);
        Channel c;
        c.property = QStringLiteral("p");
        c.kind = kind;
        c.dimensions = dimensions;
        c.separated = separated;
        Keyframe k;
        k.value.dimensions = separated ? 1 : dimensions;
        if (tangent)
            k.outTangent = {1, 0, 0};
        if (separated) {
            for (int d = 0; d < dimensions; ++d)
                c.separatedKeyframes.append(QList<Keyframe>{k});
        } else {
            c.keyframes = {k};
        }
        const QString errors = validateChannel(c).join(QStringLiteral("; "));
        QVERIFY2(errors.contains(error), qPrintable(errors));
    }

    void influenceZeroIsValid()
    {
        Channel c;
        c.property = QStringLiteral("p");
        Keyframe k = key(0, 0, Interpolation::Bezier, Interpolation::Bezier);
        k.inEase = {{0.0, 0.0}};
        c.keyframes = {k};
        QVERIFY(validateChannel(c).isEmpty());
        c.keyframes[0].inEase = {{0.0, 100.5}};
        QVERIFY(!validateChannel(c).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestAnimSampling)
#include "tst_animsampling.moc"
