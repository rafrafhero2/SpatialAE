#include "Math/Mat4.h"
#include "Math/Quat.h"
#include "Math/Transform.h"

#include <QtTest/QTest>

#include <limits>

Q_DECLARE_METATYPE(spatialae::math::Transform)

using namespace spatialae::math;

namespace {

constexpr double kEps = 1e-9;

QString describe(const Vec3 &v)
{
    return QStringLiteral("(%1, %2, %3)").arg(v.x, 0, 'g', 17).arg(v.y, 0, 'g', 17).arg(v.z, 0, 'g', 17);
}

#define VERIFY_VEC(actual, expected)                                                               \
    QVERIFY2(fuzzyEqual((actual), (expected), kEps),                                               \
             qPrintable(describe(actual) + QStringLiteral(" != ") + describe(expected)))

} // namespace

class TestTransformMath : public QObject
{
    Q_OBJECT

private slots:
    void identity()
    {
        const Transform t;
        QVERIFY(fuzzyEqual(t.toMatrix(), Mat4::identity()));
        VERIFY_VEC(t.toMatrix().mapPoint({1, 2, 3}), Vec3(1, 2, 3));
        const DecomposeResult d = decompose(Mat4::identity());
        QVERIFY(d.ok && d.exact);
        QVERIFY(fuzzyEqual(d.transform, Transform{}));
    }

    void translation()
    {
        Transform t;
        t.position = {10, -20, 30};
        VERIFY_VEC(t.toMatrix().mapPoint({1, 1, 1}), Vec3(11, -19, 31));
        // Directions ignore translation.
        VERIFY_VEC(t.toMatrix().mapDirection({1, 1, 1}), Vec3(1, 1, 1));
    }

    // Right-hand rule: +90 degrees about +Z turns +X into +Y; about +Y turns
    // +Z into +X; about +X turns +Y into +Z.
    void rotationFollowsRightHandRule()
    {
        VERIFY_VEC(Quat::fromAxisAngleDegrees({0, 0, 1}, 90).rotate({1, 0, 0}), Vec3(0, 1, 0));
        VERIFY_VEC(Quat::fromAxisAngleDegrees({0, 1, 0}, 90).rotate({0, 0, 1}), Vec3(1, 0, 0));
        VERIFY_VEC(Quat::fromAxisAngleDegrees({1, 0, 0}, 90).rotate({0, 1, 0}), Vec3(0, 0, 1));
        const Mat4 m = Mat4::rotation(Quat::fromAxisAngleDegrees({0, 0, 1}, 90));
        VERIFY_VEC(m.mapPoint({1, 0, 0}), Vec3(0, 1, 0));
    }

    // q1 * q2 applies q2 first, matching matrix products.
    void quaternionCompositionOrder()
    {
        const Quat a = Quat::fromAxisAngleDegrees({0, 0, 1}, 90);
        const Quat b = Quat::fromAxisAngleDegrees({1, 0, 0}, 90);
        const Vec3 v{0, 1, 0};
        VERIFY_VEC((a * b).rotate(v), a.rotate(b.rotate(v)));
        QVERIFY(fuzzyEqual(Mat4::rotation(a * b), Mat4::rotation(a) * Mat4::rotation(b)));
    }

    void scale()
    {
        Transform t;
        t.scale = {2, 3, 4};
        VERIFY_VEC(t.toMatrix().mapPoint({1, 1, 1}), Vec3(2, 3, 4));
    }

    // matrix = T(position) * R * S * T(-pivot): the pivot lands on position,
    // and rotation/scale happen about the pivot.
    void combinedWithPivot()
    {
        Transform t;
        t.position = {100, 50, 0};
        t.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 90);
        t.scale = {2, 2, 2};
        t.pivot = {10, 0, 0};
        const Mat4 m = t.toMatrix();
        VERIFY_VEC(m.mapPoint(t.pivot), t.position);
        // A point 1 unit along +X from the pivot: scaled to 2, rotated onto +Y.
        VERIFY_VEC(m.mapPoint({11, 0, 0}), Vec3(100, 52, 0));
        const Mat4 explicitOrder = Mat4::translation(t.position) * Mat4::rotation(t.rotation) *
                                   Mat4::scaling(t.scale) * Mat4::translation(-t.pivot);
        QVERIFY(fuzzyEqual(m, explicitOrder));
    }

    void decomposeRoundTrip_data()
    {
        QTest::addColumn<Transform>("transform");
        auto make = [](Vec3 p, Vec3 axis, double deg, Vec3 s, Vec3 pivot) {
            Transform t;
            t.position = p;
            t.rotation = Quat::fromAxisAngleDegrees(axis, deg);
            t.scale = s;
            t.pivot = pivot;
            return t;
        };
        QTest::newRow("translate") << make({5, 6, 7}, {0, 0, 1}, 0, {1, 1, 1}, {});
        QTest::newRow("rotate-x") << make({}, {1, 0, 0}, 33, {1, 1, 1}, {});
        QTest::newRow("rotate-oblique") << make({1, 2, 3}, {1, 2, 3}, 123, {1, 1, 1}, {});
        QTest::newRow("rotate-180") << make({}, {0, 1, 0}, 180, {1, 1, 1}, {});
        QTest::newRow("non-uniform") << make({-4, 0, 9}, {0, 1, 1}, 71, {2, 0.5, 3}, {});
        QTest::newRow("pivot") << make({960, 540, 0}, {1, 1, 0}, -45, {1.5, 1.5, 1.5},
                                       {50, 25, 0});
        QTest::newRow("mirror-x") << make({1, 1, 1}, {0, 0, 1}, 30, {-2, 1, 1}, {});
    }

    void decomposeRoundTrip()
    {
        QFETCH(Transform, transform);
        const DecomposeResult d = decompose(transform.toMatrix(), transform.pivot);
        QVERIFY(d.ok);
        QVERIFY(d.exact);
        // The decomposition may pick a different but equivalent representation
        // (e.g. mirror on another axis); compare the resulting matrices.
        QVERIFY(fuzzyEqual(d.transform.toMatrix(), transform.toMatrix(), 1e-9));
        if (transform.scale.x > 0) {
            QVERIFY(fuzzyEqual(d.transform, transform, 1e-9));
        }
    }

    void inverseAffine()
    {
        Transform t;
        t.position = {3, -2, 8};
        t.rotation = Quat::fromAxisAngleDegrees({1, 2, 0}, 40);
        t.scale = {2, 4, 0.5};
        t.pivot = {1, 1, 1};
        const Mat4 m = t.toMatrix();
        Mat4 inv;
        QVERIFY(m.invertAffine(inv));
        QVERIFY(fuzzyEqual(m * inv, Mat4::identity(), 1e-12));
        QVERIFY(fuzzyEqual(inv * m, Mat4::identity(), 1e-12));
    }

    void singularMatrices()
    {
        Mat4 inv;
        QVERIFY(!Mat4::scaling({1, 0, 1}).invertAffine(inv));
        QVERIFY(!decompose(Mat4::scaling({1, 0, 1})).ok);
        Mat4 projective;
        projective(3, 2) = -1.0;
        QVERIFY(!decompose(projective).ok);
    }

    // Nested parenting: world = parentWorld * local, applied child-first.
    void nestedParenting()
    {
        Transform parent;
        parent.position = {100, 0, 0};
        parent.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 90);
        Transform child;
        child.position = {10, 0, 0};
        Transform grandchild;
        grandchild.position = {0, 5, 0};
        grandchild.scale = {2, 2, 2};

        const Mat4 world = parent.toMatrix() * child.toMatrix() * grandchild.toMatrix();
        // child origin: parent rotates +X onto +Y -> (100, 10, 0).
        VERIFY_VEC((parent.toMatrix() * child.toMatrix()).mapPoint({}), Vec3(100, 10, 0));
        // grandchild origin: local +Y rotated onto -X -> (95, 10, 0).
        VERIFY_VEC(world.mapPoint({}), Vec3(95, 10, 0));
        // grandchild +X unit (scaled 2) is rotated onto +Y.
        VERIFY_VEC(world.mapPoint({1, 0, 0}), Vec3(95, 12, 0));
    }

    // A rotated child under a non-uniformly scaled parent has a sheared world
    // matrix: decomposition must say it is not exact rather than hide it.
    void shearIsReportedNotHidden()
    {
        Transform parent;
        parent.scale = {2, 1, 1};
        Transform child;
        child.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 45);
        const Mat4 world = parent.toMatrix() * child.toMatrix();
        const DecomposeResult d = decompose(world);
        QVERIFY(d.ok);
        QVERIFY(!d.exact);
        // Same parent scale with an unrotated child is exact.
        QVERIFY(decompose(parent.toMatrix() * Transform{}.toMatrix()).exact);
    }

    void validity()
    {
        Transform t;
        QVERIFY(t.isValid());
        t.position.x = std::numeric_limits<double>::quiet_NaN();
        QVERIFY(!t.isValid());
        t = Transform{};
        t.rotation = {0, 0, 0, 0};
        QVERIFY(!t.isValid());
        t = Transform{};
        t.scale.z = std::numeric_limits<double>::infinity();
        QVERIFY(!t.isValid());
    }
};

QTEST_APPLESS_MAIN(TestTransformMath)
#include "tst_transformmath.moc"
