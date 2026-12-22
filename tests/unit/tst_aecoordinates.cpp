// AE <-> SpatialAe coordinate conversion and Euler angles.
//
// The "ae*" cases compare against values measured in After Effects 26.3
// (tests/fixtures/ae-measurements, produced by the probe*.jsx scripts there).
// Every measured case converts AE's toWorld() frame into SpatialAe space and
// requires it to equal the SpatialAe world matrix composed from converted
// transform values, so the AE path and the SpatialAe path must agree exactly.

#include "Camera/CameraMath.h"
#include "Math/AeCoordinates.h"
#include "Math/Euler.h"
#include "Math/Mat4.h"
#include "Math/Transform.h"
#include "Scene/SceneTypes.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRandomGenerator>
#include <QtTest/QTest>

#include <cmath>
#include <limits>
#include <optional>
#include <vector>

using namespace spatialae::math;

namespace {

constexpr double kEps = 1e-9;
// AE values are recorded with 9 decimals on magnitudes up to a few thousand.
constexpr double kMeasuredEps = 1e-6;

QString describe(const Vec3 &v)
{
    return QStringLiteral("(%1, %2, %3)").arg(v.x, 0, 'g', 17).arg(v.y, 0, 'g', 17).arg(v.z, 0, 'g', 17);
}

QString describe(const Mat4 &m)
{
    QString s;
    for (int r = 0; r < 3; ++r) {
        s += QStringLiteral("\n  [");
        for (int c = 0; c < 4; ++c)
            s += QStringLiteral(" %1").arg(m(r, c), 0, 'g', 12);
        s += QStringLiteral(" ]");
    }
    return s;
}

#define VERIFY_VEC(actual, expected, eps)                                                          \
    QVERIFY2(fuzzyEqual((actual), (expected), (eps)),                                              \
             qPrintable(describe(actual) + QStringLiteral(" != ") + describe(expected)))

#define VERIFY_MAT(actual, expected, eps)                                                          \
    QVERIFY2(fuzzyEqual((actual), (expected), (eps)),                                              \
             qPrintable(QStringLiteral("actual:") + describe(actual) + QStringLiteral("\nexpected:") + \
                        describe(expected)))

Vec3 vecFrom(const QJsonValue &value)
{
    const QJsonArray a = value.toArray();
    return a.size() == 3 ? Vec3{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()} : Vec3{};
}

QJsonObject loadResults(const QString &fileName)
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_FIXTURES_DIR) + QLatin1Char('/') + fileName);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    return o;
}

// AE toWorld() as a matrix: columns are the images of the local unit axes
// minus the image of the origin, plus the origin.
std::optional<Mat4> measuredFrame(const QJsonObject &results, const QString &key)
{
    const QString k = key + QLatin1Char('.');
    for (const char *suffix : {"o", "x", "y", "z"}) {
        if (!results.value(k + QLatin1String(suffix)).isArray())
            return std::nullopt;
    }
    const Vec3 o = vecFrom(results.value(k + QLatin1Char('o')));
    const Vec3 cols[3] = {vecFrom(results.value(k + QLatin1Char('x'))) - o,
                          vecFrom(results.value(k + QLatin1Char('y'))) - o,
                          vecFrom(results.value(k + QLatin1Char('z'))) - o};
    Mat4 m;
    for (int c = 0; c < 3; ++c) {
        m(0, c) = cols[c].x;
        m(1, c) = cols[c].y;
        m(2, c) = cols[c].z;
    }
    m(0, 3) = o.x;
    m(1, 3) = o.y;
    m(2, 3) = o.z;
    return m;
}

struct AeObject
{
    AeTransformValues values;
    std::optional<Vec3> pointOfInterest;
};

AeTransformValues aeValues(Vec3 position, Vec3 orientation = {}, Vec3 rotation = {}, Vec3 scale = {100, 100, 100},
                     Vec3 anchor = {})
{
    AeTransformValues v;
    v.position = position;
    v.orientation = orientation;
    v.rotation = rotation;
    v.scale = scale;
    v.anchorPoint = anchor;
    return v;
}

// SpatialAe world matrix of the last object of a parent chain (root first).
Mat4 spatialWorldOfChain(const CompFrame &comp, const std::vector<AeObject> &chain)
{
    Mat4 world;
    for (size_t i = 0; i < chain.size(); ++i) {
        const AeObject &obj = chain[i];
        const Transform t = aeTransformToSpatial(comp, obj.values, i == 0 ? AeParenting::TopLevel : AeParenting::Parented,
                                             obj.pointOfInterest ? &*obj.pointOfInterest : nullptr);
        world = world * t.toMatrix();
    }
    return world;
}

const CompFrame kHd{1920, 1080, 1.0};

std::vector<AeObject> one(const AeTransformValues &v, std::optional<Vec3> poi = std::nullopt)
{
    return {AeObject{v, poi}};
}

void verifyAgainstAe(const QJsonObject &results, const QString &key, const CompFrame &comp, AeObjectSpace space,
                     const std::vector<AeObject> &chain)
{
    const std::optional<Mat4> ae = measuredFrame(results, key);
    QVERIFY2(ae.has_value(), qPrintable(QStringLiteral("missing measurement ") + key));
    const Mat4 expected = aeWorldMatrixToSpatial(comp, *ae, space);
    const Mat4 actual = spatialWorldOfChain(comp, chain);
    QVERIFY2(fuzzyEqual(actual, expected, kMeasuredEps),
             qPrintable(key + QStringLiteral("\nSpatialAe chain:") + describe(actual) + QStringLiteral("\nfrom AE:") +
                        describe(expected)));
    // And back: the SpatialAe world matrix converts to exactly AE's toWorld().
    const Mat4 back = spatialWorldMatrixToAe(comp, actual, space);
    QVERIFY2(fuzzyEqual(back, *ae, kMeasuredEps), qPrintable(key + QStringLiteral(" (SpatialAe -> AE)")));
}

double randomIn(QRandomGenerator &rng, double lo, double hi)
{
    return lo + (hi - lo) * rng.generateDouble();
}

Vec3 randomVec(QRandomGenerator &rng, double lo, double hi)
{
    return {randomIn(rng, lo, hi), randomIn(rng, lo, hi), randomIn(rng, lo, hi)};
}

const EulerOrder kAllOrders[] = {EulerOrder::XYZ, EulerOrder::XZY, EulerOrder::YXZ,
                                 EulerOrder::YZX, EulerOrder::ZXY, EulerOrder::ZYX};

Quat axisQuat(char axis, double degrees)
{
    const Vec3 a = axis == 'x' ? Vec3{1, 0, 0} : (axis == 'y' ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
    return Quat::fromAxisAngleDegrees(a, degrees);
}

double angleOf(const Vec3 &v, char axis)
{
    return axis == 'x' ? v.x : (axis == 'y' ? v.y : v.z);
}

} // namespace

Q_DECLARE_METATYPE(spatialae::math::EulerOrder)
Q_DECLARE_METATYPE(spatialae::math::CompFrame)
Q_DECLARE_METATYPE(spatialae::math::Vec3)

class TestAeCoordinates : public QObject
{
    Q_OBJECT

private:
    QJsonObject m_r1;
    QJsonObject m_r2;
    QJsonObject m_r3;
    QJsonObject m_r4;

private slots:
    void initTestCase()
    {
        m_r1 = loadResults(QStringLiteral("results1.json"));
        m_r2 = loadResults(QStringLiteral("results2.json"));
        m_r3 = loadResults(QStringLiteral("results3.json"));
        m_r4 = loadResults(QStringLiteral("results4.json"));
        QVERIFY2(!m_r1.isEmpty() && !m_r2.isEmpty() && !m_r3.isEmpty() && !m_r4.isEmpty(),
                 "AE measurement fixtures not found");
        QCOMPARE(m_r1.value(QStringLiteral("aeVersion")).toString(), QStringLiteral("26.3x87"));
        QVERIFY(m_r1.value(QStringLiteral("errors")).toArray().isEmpty());
        QVERIFY(m_r3.value(QStringLiteral("errors")).toArray().isEmpty());
        QVERIFY(m_r4.value(QStringLiteral("errors")).toArray().isEmpty());
    }

    // --- Euler angles ------------------------------------------------------

    void eulerOrderMeansMatrixFactorsLeftToRight_data()
    {
        QTest::addColumn<EulerOrder>("order");
        QTest::addColumn<QString>("axes");
        QTest::newRow("XYZ") << EulerOrder::XYZ << QStringLiteral("xyz");
        QTest::newRow("XZY") << EulerOrder::XZY << QStringLiteral("xzy");
        QTest::newRow("YXZ") << EulerOrder::YXZ << QStringLiteral("yxz");
        QTest::newRow("YZX") << EulerOrder::YZX << QStringLiteral("yzx");
        QTest::newRow("ZXY") << EulerOrder::ZXY << QStringLiteral("zxy");
        QTest::newRow("ZYX") << EulerOrder::ZYX << QStringLiteral("zyx");
    }

    void eulerOrderMeansMatrixFactorsLeftToRight()
    {
        QFETCH(EulerOrder, order);
        QFETCH(QString, axes);
        const Vec3 angles{30, -40, 50};
        Quat expected;
        for (QChar c : axes) {
            const char a = static_cast<char>(c.unicode());
            expected = expected * axisQuat(a, angleOf(angles, a));
        }
        QVERIFY(fuzzySameRotation(quatFromEulerDegrees(angles, order), expected));
        QCOMPARE(eulerOrderName(order), axes.toUpper());
    }

    void eulerRoundTrip_data()
    {
        QTest::addColumn<EulerOrder>("order");
        for (EulerOrder order : kAllOrders)
            QTest::newRow(qPrintable(eulerOrderName(order))) << order;
    }

    // Angles inside the principal range come back unchanged when the
    // original angles are the reference.
    void eulerRoundTrip()
    {
        QFETCH(EulerOrder, order);
        QRandomGenerator rng(1234);
        for (int i = 0; i < 500; ++i) {
            const Vec3 angles = randomVec(rng, -179, 179);
            const Quat q = quatFromEulerDegrees(angles, order);
            const Vec3 back = eulerDegreesFromQuat(q, order, angles);
            VERIFY_VEC(back, angles, 1e-7);
            // Without a hint the result is still the same rotation.
            QVERIFY(fuzzySameRotation(quatFromEulerDegrees(eulerDegreesFromQuat(q, order), order), q));
        }
    }

    // The two Euler solutions of one rotation; the reference picks one.
    void eulerPicksSolutionClosestToReference()
    {
        const Vec3 angles{10, 20, 30};
        const Vec3 other{190, 160, 210}; // (a + 180, 180 - b, c + 180)
        const Quat q = quatFromEulerDegrees(angles, EulerOrder::XYZ);
        QVERIFY(fuzzySameRotation(quatFromEulerDegrees(other, EulerOrder::XYZ), q));
        VERIFY_VEC(eulerDegreesFromQuat(q, EulerOrder::XYZ, {0, 0, 0}), angles, 1e-9);
        VERIFY_VEC(eulerDegreesFromQuat(q, EulerOrder::XYZ, {185, 165, 200}), other, 1e-9);
    }

    // Keyframe continuity: full turns are kept near the reference.
    void eulerKeepsRevolutionsNearReference()
    {
        const Quat q = quatFromEulerDegrees({0, 0, 370}, EulerOrder::XYZ);
        VERIFY_VEC(eulerDegreesFromQuat(q, EulerOrder::XYZ, {0, 0, 365}), Vec3(0, 0, 370), 1e-9);
        VERIFY_VEC(eulerDegreesFromQuat(q, EulerOrder::XYZ, {0, 0, 0}), Vec3(0, 0, 10), 1e-9);
        VERIFY_VEC(eulerDegreesFromQuat(q, EulerOrder::XYZ, {0, 0, -720}), Vec3(0, 0, -710), 1e-9);
    }

    void eulerGimbalLock_data()
    {
        QTest::addColumn<EulerOrder>("order");
        for (EulerOrder order : kAllOrders)
            QTest::newRow(qPrintable(eulerOrderName(order))) << order;
    }

    // Middle angle +-90: the rotation is reproduced and the first-applied
    // angle keeps the reference value.
    void eulerGimbalLock()
    {
        QFETCH(EulerOrder, order);
        const QString name = eulerOrderName(order).toLower();
        const char middle = static_cast<char>(name.at(1).unicode());
        const char inner = static_cast<char>(name.at(2).unicode());
        for (double mid : {90.0, -90.0}) {
            Vec3 angles{25, 35, 45};
            if (middle == 'x')
                angles.x = mid;
            else if (middle == 'y')
                angles.y = mid;
            else
                angles.z = mid;
            const Quat q = quatFromEulerDegrees(angles, order);
            const Vec3 back = eulerDegreesFromQuat(q, order, angles);
            QVERIFY2(fuzzySameRotation(quatFromEulerDegrees(back, order), q, 1e-9), qPrintable(describe(back)));
            QCOMPARE(angleOf(back, inner), angleOf(angles, inner));
        }
    }

    void wrapDegrees()
    {
        VERIFY_VEC(wrapDegrees360({-90, 360, 725}), Vec3(270, 0, 5), 1e-12);
        VERIFY_VEC(wrapDegrees360({-1e-18, 0, 359.5}), Vec3(0, 0, 359.5), 1e-12);
    }

    // --- Axis and point conversion -----------------------------------------

    void axisChangeIsProperRotation()
    {
        // A = diag(1, -1, -1) is the 180 degree rotation about X.
        const Quat a = Quat::fromAxisAngleDegrees({1, 0, 0}, 180);
        for (const Vec3 &v : {Vec3{1, 2, 3}, Vec3{-4, 5, 0.5}})
            VERIFY_VEC(aeAxesToSpatial(v), a.rotate(v), kEps);
        // Rotation conjugation equals A * R * A^-1.
        const Quat q = quatFromEulerDegrees({10, 20, 30}, EulerOrder::XYZ);
        QVERIFY(fuzzySameRotation(aeRotationToSpatial(q), a * q * a.conjugated()));
        // Self-inverse.
        QVERIFY(fuzzySameRotation(spatialRotationToAe(aeRotationToSpatial(q)), q));
        VERIFY_VEC(spatialAxesToAe(aeAxesToSpatial({7, 8, 9})), Vec3(7, 8, 9), 0.0);
        // Right-handed in both spaces: X cross Y = Z maps to itself.
        VERIFY_VEC(aeAxesToSpatial({1, 0, 0}).cross(aeAxesToSpatial({0, 1, 0})), aeAxesToSpatial({0, 0, 1}), 0.0);
    }

    void compPointsMapToSpatialWorld()
    {
        // Comp centre is the SpatialAe origin; AE top-left is SpatialAe top-left (+Y up).
        VERIFY_VEC(aeCompPointToSpatial(kHd, {960, 540, 0}), Vec3(0, 0, 0), 0.0);
        VERIFY_VEC(aeCompPointToSpatial(kHd, {0, 0, 0}), Vec3(-960, 540, 0), 0.0);
        VERIFY_VEC(aeCompPointToSpatial(kHd, {1920, 1080, 0}), Vec3(960, -540, 0), 0.0);
        // AE +Z is away from the viewer, SpatialAe +Z is towards the viewer.
        VERIFY_VEC(aeCompPointToSpatial(kHd, {960, 540, 100}), Vec3(0, 0, -100), 0.0);
        // Non-square pixels: SpatialAe is in square pixels, X scaled by PAR.
        const CompFrame d1{720, 480, 10.0 / 11.0};
        VERIFY_VEC(aeCompPointToSpatial(d1, {0, 0, 0}), Vec3(-360 * 10.0 / 11.0, 240, 0), 1e-12);
        VERIFY_VEC(aeOffsetToSpatial(d1, {11, 2, 3}), Vec3(10, -2, -3), 1e-12);
    }

    void pointRoundTrip_data()
    {
        QTest::addColumn<CompFrame>("comp");
        QTest::newRow("HD square") << kHd;
        QTest::newRow("D1 0.9091") << CompFrame{720, 480, 10.0 / 11.0};
        QTest::newRow("HDV 1.3333") << CompFrame{1440, 1080, 4.0 / 3.0};
        QTest::newRow("anamorphic 2") << CompFrame{1920, 1080, 2.0};
    }

    void pointRoundTrip()
    {
        QFETCH(CompFrame, comp);
        QRandomGenerator rng(99);
        const Mat4 toSpatial = aeCompToSpatialMatrix(comp);
        const Mat4 toAe = spatialToAeCompMatrix(comp);
        QVERIFY(fuzzyEqual(toSpatial * toAe, Mat4::identity(), 1e-12));
        for (int i = 0; i < 200; ++i) {
            const Vec3 p = randomVec(rng, -5000, 5000);
            VERIFY_VEC(spatialPointToAeComp(comp, aeCompPointToSpatial(comp, p)), p, 1e-9);
            VERIFY_VEC(toSpatial.mapPoint(p), aeCompPointToSpatial(comp, p), 1e-9);
            VERIFY_VEC(spatialOffsetToAe(comp, aeOffsetToSpatial(comp, p)), p, 1e-9);
        }
    }

    void worldMatrixRoundTrip()
    {
        const CompFrame d1{720, 480, 10.0 / 11.0};
        QRandomGenerator rng(7);
        for (AeObjectSpace space : {AeObjectSpace::Layer, AeObjectSpace::CameraOrLight}) {
            for (int i = 0; i < 50; ++i) {
                Transform t;
                t.position = randomVec(rng, -1000, 1000);
                t.rotation = quatFromEulerDegrees(randomVec(rng, -180, 180), EulerOrder::XYZ);
                t.scale = randomVec(rng, 0.2, 3);
                t.pivot = randomVec(rng, -50, 50);
                const Mat4 spatial = t.toMatrix();
                VERIFY_MAT(aeWorldMatrixToSpatial(d1, spatialWorldMatrixToAe(d1, spatial, space), space), spatial, 1e-9);
            }
        }
    }

    // --- Transform values ------------------------------------------------

    void identityTransformValues()
    {
        const Transform t = aeTransformToSpatial(kHd, AeTransformValues{}, AeParenting::Parented);
        QVERIFY(fuzzyEqual(t, Transform{}));
        // Top-level, AE position (0, 0, 0) is the comp's top-left corner.
        const Transform top = aeTransformToSpatial(kHd, AeTransformValues{}, AeParenting::TopLevel);
        VERIFY_VEC(top.position, Vec3(-960, 540, 0), 0.0);
        QVERIFY(fuzzySameRotation(top.rotation, Quat::identity()));
    }

    void translationScaleAndAnchor()
    {
        const Transform t =
            aeTransformToSpatial(kHd, aeValues({1060, 440, -50}, {}, {}, {200, 50, 100}, {10, 20, 30}), AeParenting::TopLevel);
        VERIFY_VEC(t.position, Vec3(100, 100, 50), 0.0);
        VERIFY_VEC(t.scale, Vec3(2, 0.5, 1), 0.0);
        VERIFY_VEC(t.pivot, Vec3(10, -20, -30), 0.0);
        // The anchor point lands on the position.
        VERIFY_VEC(t.toMatrix().mapPoint(t.pivot), t.position, kEps);
    }

    // AE rotates about its own axes: +90 about AE Z (Y down) turns +X into
    // +Y-down, which in SpatialAe is -Y.
    void rotationSignsInSpatial()
    {
        const Transform z = aeTransformToSpatial(kHd, aeValues({}, {}, {0, 0, 90}), AeParenting::Parented);
        VERIFY_VEC(z.rotation.rotate({1, 0, 0}), Vec3(0, -1, 0), kEps);
        const Transform y = aeTransformToSpatial(kHd, aeValues({}, {}, {0, 90, 0}), AeParenting::Parented);
        VERIFY_VEC(y.rotation.rotate({1, 0, 0}), Vec3(0, 0, 1), kEps);
        // A rotation about X keeps its angle: the axis change is itself about X.
        const Transform x = aeTransformToSpatial(kHd, aeValues({}, {}, {90, 0, 0}), AeParenting::Parented);
        VERIFY_VEC(x.rotation.rotate({0, 1, 0}), Vec3(0, 0, 1), kEps);
    }

    void transformValuesRoundTrip_data()
    {
        QTest::addColumn<CompFrame>("comp");
        QTest::addColumn<bool>("parented");
        QTest::addColumn<bool>("withPoi");
        for (const auto &[name, comp] : {std::pair{"HD", kHd}, std::pair{"D1", CompFrame{720, 480, 10.0 / 11.0}},
                                         std::pair{"HDV", CompFrame{1440, 1080, 4.0 / 3.0}}}) {
            for (bool parented : {false, true}) {
                for (bool poi : {false, true}) {
                    QTest::addRow("%s %s %s", name, parented ? "parented" : "top-level", poi ? "two-node" : "one-node")
                        << comp << parented << poi;
                }
            }
        }
    }

    // AE values -> SpatialAe -> AE gives back the same values when the original
    // values are the reference (keeps Orientation, solves X/Y/Z Rotation).
    void transformValuesRoundTrip()
    {
        QFETCH(CompFrame, comp);
        QFETCH(bool, parented);
        QFETCH(bool, withPoi);
        const AeParenting parenting = parented ? AeParenting::Parented : AeParenting::TopLevel;
        QRandomGenerator rng(4242);
        for (int i = 0; i < 300; ++i) {
            AeTransformValues v;
            v.position = randomVec(rng, -2000, 2000);
            v.anchorPoint = randomVec(rng, -100, 100);
            v.scale = randomVec(rng, 10, 300);
            v.orientation = randomVec(rng, 0, 359);
            v.rotation = randomVec(rng, -170, 170);
            const Vec3 poi = randomVec(rng, -2000, 2000);
            const Transform t = aeTransformToSpatial(comp, v, parenting, withPoi ? &poi : nullptr);
            const AeTransformResult back = spatialTransformToAe(comp, t, parenting, v, withPoi ? &poi : nullptr);
            QVERIFY(back.ok);
            VERIFY_VEC(back.values.position, v.position, 1e-8);
            VERIFY_VEC(back.values.anchorPoint, v.anchorPoint, 1e-9);
            VERIFY_VEC(back.values.scale, v.scale, 1e-9);
            VERIFY_VEC(back.values.orientation, v.orientation, 0.0);
            VERIFY_VEC(back.values.rotation, v.rotation, 1e-7);
        }
    }

    // Writing a different rotation keeps Orientation and changes X/Y/Z Rotation.
    void spatialRotationWritesXyzRotation()
    {
        AeTransformValues reference = aeValues({960, 540, 0}, {10, 0, 0});
        Transform t = aeTransformToSpatial(kHd, reference, AeParenting::TopLevel);
        t.rotation = aeRotationToSpatial(aeOrientationRotationQuat({10, 0, 0}, {0, 0, 45}));
        const AeTransformResult r = spatialTransformToAe(kHd, t, AeParenting::TopLevel, reference);
        QVERIFY(r.ok);
        VERIFY_VEC(r.values.orientation, Vec3(10, 0, 0), 0.0);
        VERIFY_VEC(r.values.rotation, Vec3(0, 0, 45), 1e-9);
    }

    void invalidInputIsRejected()
    {
        Transform t;
        const Vec3 poi{0, 0, 0};
        // Eye on the point of interest: no direction.
        QVERIFY(!spatialTransformToAe(kHd, t, AeParenting::Parented, {}, &poi).ok);
        QVERIFY(!spatialTransformToAe(CompFrame{0, 1080, 1}, t, AeParenting::TopLevel, {}).ok);
        t.position.x = std::numeric_limits<double>::quiet_NaN();
        QVERIFY(!spatialTransformToAe(kHd, t, AeParenting::TopLevel, {}).ok);
        QVERIFY(!(CompFrame{1920, 1080, 0}.isValid()));
        QVERIFY(kHd.isValid());
    }

    void sceneSettingsBridge()
    {
        spatialae::scene::SceneSettings s;
        s.width = 720;
        s.height = 480;
        s.pixelAspect = 10.0 / 11.0;
        const CompFrame c = s.compFrame();
        QCOMPARE(c.width, 720.0);
        QCOMPARE(c.height, 480.0);
        QCOMPARE(c.pixelAspect, 10.0 / 11.0);
    }

    // --- Measured in After Effects 26.3 -------------------------------------

    void aeSingleAxisRotations()
    {
        // Orientation and X/Y/Z Rotation agree on single axes.
        const struct
        {
            const char *key;
            Vec3 orientation;
            Vec3 rotation;
        } cases[] = {
            {"rx90", {}, {90, 0, 0}}, {"ry90", {}, {0, 90, 0}}, {"rz90", {}, {0, 0, 90}},
            {"ox90", {90, 0, 0}, {}}, {"oy90", {0, 90, 0}, {}}, {"oz90", {0, 0, 90}, {}},
        };
        for (const auto &c : cases) {
            verifyAgainstAe(m_r1, QLatin1String(c.key), kHd, AeObjectSpace::Layer,
                            one(aeValues({960, 540, 0}, c.orientation, c.rotation)));
        }
    }

    // Measured order: R = Rx Ry Rz (Orientation) * Rx Ry Rz (Rotation).
    void aeRotationOrder()
    {
        verifyAgainstAe(m_r1, QStringLiteral("rxyz"), kHd, AeObjectSpace::Layer,
                        one(aeValues({960, 540, 0}, {}, {30, 40, 50})));
        verifyAgainstAe(m_r1, QStringLiteral("ori"), kHd, AeObjectSpace::Layer,
                        one(aeValues({960, 540, 0}, {10, 20, 30})));
        verifyAgainstAe(m_r1, QStringLiteral("oriRot"), kHd, AeObjectSpace::Layer,
                        one(aeValues({960, 540, 0}, {10, 20, 30}, {30, 40, 50})));
    }

    // Anchor point, position, non-uniform scale, orientation and rotation.
    void aeCombinedTransform()
    {
        verifyAgainstAe(m_r1, QStringLiteral("full"), kHd, AeObjectSpace::Layer,
                        one(aeValues({100, 200, 300}, {15, 25, 35}, {-20, 45, 70}, {200, 50, 150}, {10, 20, 30})));
    }

    void aeNestedParenting()
    {
        const AeObject p{aeValues({960, 540, 100}, {0, 30, 0}, {0, 0, 20}, {150, 150, 150}, {5, -5, 10}), {}};
        const AeObject c{aeValues({100, 0, 0}, {}, {40, 0, 0}, {100, 200, 100}), {}};
        const AeObject g{aeValues({10, 20, -30}, {5, 10, 15}, {0, -25, 0}, {80, 80, 120}, {1, 2, 3}), {}};
        verifyAgainstAe(m_r2, QStringLiteral("parentC"), kHd, AeObjectSpace::Layer, {p, c});
        verifyAgainstAe(m_r2, QStringLiteral("parentG"), kHd, AeObjectSpace::Layer, {p, c, g});
    }

    // A rotated child under a non-uniformly scaled parent is sheared in AE;
    // the composed SpatialAe matrix keeps the shear.
    void aeNonUniformParentScaleShears()
    {
        const std::vector<AeObject> chain{{aeValues({0, 0, 0}, {}, {}, {300, 100, 100}), {}},
                                          {aeValues({0, 0, 0}, {}, {0, 0, 30}), {}}};
        verifyAgainstAe(m_r2, QStringLiteral("shear"), kHd, AeObjectSpace::Layer, chain);
        const DecomposeResult d = decompose(spatialWorldOfChain(kHd, chain));
        QVERIFY(d.ok);
        QVERIFY(!d.exact);
    }

    // Non-square pixels (0.9091): rotation, combined transform, parenting.
    void aeNonSquarePixels()
    {
        const CompFrame d1{720, 480, m_r3.value(QStringLiteral("d1.par")).toDouble()};
        QCOMPARE(d1.pixelAspect, 0.909090909);
        verifyAgainstAe(m_r3, QStringLiteral("parRz90"), d1, AeObjectSpace::Layer,
                        one(aeValues({360, 240, 0}, {}, {0, 0, 90})));
        verifyAgainstAe(m_r3, QStringLiteral("parFull"), d1, AeObjectSpace::Layer,
                        one(aeValues({100, 200, 300}, {15, 25, 35}, {-20, 45, 70}, {200, 50, 150}, {10, 20, 30})));
        verifyAgainstAe(m_r3, QStringLiteral("parParent"), d1, AeObjectSpace::Layer,
                        {{aeValues({300, 100, 0}, {}, {0, 0, 30}, {120, 120, 120}), {}}, {aeValues({50, 0, 0}, {}, {0, 40, 0}), {}}});
    }

    void aeOneNodeCamera()
    {
        verifyAgainstAe(m_r1, QStringLiteral("cam1"), kHd, AeObjectSpace::CameraOrLight,
                        one(aeValues({500, 300, -1000}, {10, 20, 30}, {5, 15, 25})));
    }

    // Two-node: R = lookAt(point of interest) * Orientation * Rotation.
    void aeTwoNodeCamera()
    {
        verifyAgainstAe(m_r1, QStringLiteral("cam2"), kHd, AeObjectSpace::CameraOrLight,
                        one(aeValues({500, 300, -1000}), Vec3{960, 540, 0}));
        verifyAgainstAe(m_r1, QStringLiteral("cam3"), kHd, AeObjectSpace::CameraOrLight,
                        one(aeValues({500, 300, -1000}, {10, 20, 30}, {5, 15, 25}), Vec3{960, 540, 0}));
    }

    // Point of interest is in the parent's space.
    void aeParentedTwoNodeCamera()
    {
        verifyAgainstAe(m_r3, QStringLiteral("cam5"), kHd, AeObjectSpace::CameraOrLight,
                        {{aeValues({100, 50, -200}, {}, {0, 30, 0}), {}}, {aeValues({400, 200, -800}), Vec3{800, 500, 100}}});
    }

    // Looking exactly along Y uses local X = +X; slightly off uses the
    // general rule; looking back along -Z flips X.
    void aeLookAtSingularities()
    {
        verifyAgainstAe(m_r1, QStringLiteral("cam4"), kHd, AeObjectSpace::CameraOrLight,
                        one(aeValues({960, -1000, 0}), Vec3{960, 540, 0}));
        const struct
        {
            const char *key;
            Vec3 eye;
        } cases[] = {
            {"camDown", {960, -1000, 0}},     {"camUp", {960, 2000, 0}},
            // AE keeps property values in single precision: 960.001 is stored
            // as 960.0009765625 (visible in the measured frame).
            {"camNearDown", {double(960.001f), -1000, 0}}, {"camNearDownZ", {960, -1000, double(0.001f)}},
            {"camBack", {960, 540, 1000}},
        };
        for (const auto &c : cases) {
            verifyAgainstAe(m_r3, QLatin1String(c.key), kHd, AeObjectSpace::CameraOrLight,
                            one(aeValues(c.eye), Vec3{960, 540, 0}));
        }
    }

    void aeSpotLightWithPointOfInterest()
    {
        verifyAgainstAe(m_r3, QStringLiteral("spot"), kHd, AeObjectSpace::CameraOrLight,
                        one(aeValues({200, 100, -500}, {10, 20, 30}, {5, 0, 0}), Vec3{960, 540, 0}));
    }

    // Two-node camera and parented light in a 0.9091 comp: the look-at uses
    // square pixels; camera/light local space is not PAR-scaled.
    void aeNonSquarePixelCameraAndLight()
    {
        const CompFrame d1{720, 480, m_r4.value(QStringLiteral("d1.par")).toDouble()};
        verifyAgainstAe(m_r4, QStringLiteral("parCam"), d1, AeObjectSpace::CameraOrLight,
                        one(aeValues({100, 50, -800}, {10, 20, 30}, {5, 0, 0}), Vec3{500, 300, 100}));
        verifyAgainstAe(m_r4, QStringLiteral("parSpot"), d1, AeObjectSpace::CameraOrLight,
                        {{aeValues({50, 20, -100}, {}, {0, 0, 25}, {110, 110, 110}), {}},
                         {aeValues({200, 100, -500}, {}, {0, 15, 0}), Vec3{300, 200, 50}}});
    }

    void aeProjection_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("key");
        QTest::addColumn<CompFrame>("comp");
        QTest::addColumn<double>("zoom");
        QTest::addColumn<Vec3>("camPosition");
        QTest::addColumn<Vec3>("camOrientation");
        QTest::addColumn<Vec3>("camRotation");
        QTest::addColumn<bool>("twoNode");
        QTest::addColumn<Vec3>("poi");
        const Vec3 o{5, -10, 0};
        const Vec3 r{3, 8, 12};
        const QJsonObject r1 = loadResults(QStringLiteral("results1.json"));
        const QJsonObject r4 = loadResults(QStringLiteral("results4.json"));
        QTest::newRow("square 1920x1080")
            << QStringLiteral("results1.json") << QStringLiteral("projSquare") << kHd << 2000.0
            << Vec3{700, 400, -1500} << o << r << false << Vec3{};
        QTest::newRow("D1 720x480 PAR 0.9091")
            << QStringLiteral("results1.json") << QStringLiteral("projD1")
            << CompFrame{720, 480, r1.value(QStringLiteral("projD1.par")).toDouble()} << 1000.0
            << Vec3{300, 200, -1200} << o << r << false << Vec3{};
        QTest::newRow("HDV 1440x1080 PAR 1.3333")
            << QStringLiteral("results1.json") << QStringLiteral("projHDV")
            << CompFrame{1440, 1080, r1.value(QStringLiteral("projHDV.par")).toDouble()} << 1500.0
            << Vec3{600, 500, -1500} << o << r << false << Vec3{};
        QTest::newRow("D1 two-node")
            << QStringLiteral("results4.json") << QStringLiteral("parCam")
            << CompFrame{720, 480, r4.value(QStringLiteral("d1.par")).toDouble()} << 900.0
            << Vec3{100, 50, -800} << Vec3{10, 20, 30} << Vec3{5, 0, 0} << true << Vec3{500, 300, 100};
    }

    // toComp() of five points through the comp camera, to 1e-5 px.
    void aeProjection()
    {
        QFETCH(QString, file);
        QFETCH(QString, key);
        QFETCH(CompFrame, comp);
        QFETCH(double, zoom);
        QFETCH(Vec3, camPosition);
        QFETCH(Vec3, camOrientation);
        QFETCH(Vec3, camRotation);
        QFETCH(bool, twoNode);
        QFETCH(Vec3, poi);
        const QJsonObject results = loadResults(file);
        const Transform cam = aeTransformToSpatial(comp, aeValues(camPosition, camOrientation, camRotation),
                                               AeParenting::TopLevel, twoNode ? &poi : nullptr);
        const Vec3 points[] = {{0, 0, 0}, {100, -50, 200}, {-300, 120, 500}, {comp.width, comp.height, 0},
                               {37, 11, -400}};
        for (int i = 0; i < 5; ++i) {
            const Vec3 measured = vecFrom(results.value(key + QStringLiteral(".pt") + QString::number(i)));
            const spatialae::camera::CompProjection p =
                spatialae::camera::projectToComp(cam.toMatrix(), zoom, comp, aeCompPointToSpatial(comp, points[i]));
            QVERIFY(p.inFront);
            QVERIFY2(std::abs(p.x - measured.x) < 1e-5 && std::abs(p.y - measured.y) < 1e-5,
                     qPrintable(QStringLiteral("pt%1: (%2, %3) != AE (%4, %5)")
                                    .arg(i)
                                    .arg(p.x, 0, 'g', 12)
                                    .arg(p.y, 0, 'g', 12)
                                    .arg(measured.x, 0, 'g', 12)
                                    .arg(measured.y, 0, 'g', 12)));
        }
    }
};

QTEST_GUILESS_MAIN(TestAeCoordinates)
#include "tst_aecoordinates.moc"
