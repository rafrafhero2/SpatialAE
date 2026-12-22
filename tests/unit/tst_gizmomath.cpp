#include "GizmoMath.h"

#include <QtTest/QTest>

#include <cmath>

using namespace spatialae::proto::gizmo;

namespace {

bool fuzzyVec(const QVector3D &a, const QVector3D &b, float eps = 1e-4f)
{
    return (a - b).length() <= eps;
}

// Rotation equality up to quaternion sign (q and -q are the same rotation).
bool sameRotation(const QQuaternion &a, const QQuaternion &b, float eps = 1e-4f)
{
    return std::abs(std::abs(QQuaternion::dotProduct(a.normalized(), b.normalized())) - 1.0f) <= eps;
}

} // namespace

class TestGizmoMath : public QObject
{
    Q_OBJECT

private slots:
    void closestAxis_perpendicularRay()
    {
        // Ray straight down -Z at x = 37 crosses the X axis at t = 37.
        const Ray ray{{37, 0, 100}, {0, 0, -1}};
        const auto t = closestAxisParameter(ray, {0, 0, 0}, {1, 0, 0});
        QVERIFY(t.has_value());
        QCOMPARE_LE(std::abs(*t - 37.0f), 1e-4f);
    }

    void closestAxis_skewRay()
    {
        // Skew lines: ray along +Y at (5, -10, 3); closest point on X axis is x = 5.
        const Ray ray{{5, -10, 3}, {0, 1, 0}};
        const auto t = closestAxisParameter(ray, {0, 0, 0}, {1, 0, 0});
        QVERIFY(t.has_value());
        QCOMPARE_LE(std::abs(*t - 5.0f), 1e-4f);
    }

    void closestAxis_offsetOrigin()
    {
        const Ray ray{{12, 0, 50}, {0, 0, -1}};
        const auto t = closestAxisParameter(ray, {10, 0, 0}, {1, 0, 0});
        QVERIFY(t.has_value());
        QCOMPARE_LE(std::abs(*t - 2.0f), 1e-4f);
    }

    void closestAxis_parallelIsRejected()
    {
        const Ray ray{{0, 1, 0}, {1, 0, 0}};
        QVERIFY(!closestAxisParameter(ray, {0, 0, 0}, {1, 0, 0}).has_value());
    }

    void rayPlane_hit()
    {
        const Ray ray{{3, 10, -4}, QVector3D(0, -1, 0)};
        const auto p = rayPlaneIntersection(ray, {0, 2, 0}, {0, 1, 0});
        QVERIFY(p.has_value());
        QVERIFY(fuzzyVec(*p, {3, 2, -4}));
    }

    void rayPlane_obliqueHit()
    {
        const Ray ray{{0, 10, 0}, QVector3D(1, -1, 0).normalized()};
        const auto p = rayPlaneIntersection(ray, {0, 0, 0}, {0, 1, 0});
        QVERIFY(p.has_value());
        QVERIFY(fuzzyVec(*p, {10, 0, 0}));
    }

    void rayPlane_parallelAndBehind()
    {
        QVERIFY(!rayPlaneIntersection({{0, 1, 0}, {1, 0, 0}}, {0, 0, 0}, {0, 1, 0}).has_value());
        // Plane is behind the ray origin.
        QVERIFY(!rayPlaneIntersection({{0, 1, 0}, {0, 1, 0}}, {0, 0, 0}, {0, 1, 0}).has_value());
    }

    void signedAngle()
    {
        QCOMPARE_LE(std::abs(signedAngleAroundAxis({1, 0, 0}, {0, 1, 0}, {0, 0, 1}) - 90.0f), 1e-3f);
        QCOMPARE_LE(std::abs(signedAngleAroundAxis({1, 0, 0}, {0, 1, 0}, {0, 0, -1}) + 90.0f), 1e-3f);
        // Components along the axis are ignored.
        QCOMPARE_LE(std::abs(signedAngleAroundAxis({1, 0, 5}, {0, 2, -3}, {0, 0, 1}) - 90.0f), 1e-3f);
        QCOMPARE_LE(std::abs(signedAngleAroundAxis({1, 0, 0}, {-1, 0.0001f, 0}, {0, 0, 1}) - 180.0f), 0.01f);
    }

    void rotateLocal_noParent()
    {
        const QQuaternion start = QQuaternion::fromEulerAngles(10, 20, 30);
        const QQuaternion result = rotateLocalAroundWorldAxis(start, QQuaternion(), {0, 1, 0}, 45);
        QVERIFY(sameRotation(result, QQuaternion::fromAxisAndAngle({0, 1, 0}, 45) * start));
    }

    void rotateLocal_withParent_matchesWorldRotation()
    {
        // The world rotation after the edit must equal Q * (parent * local).
        const QQuaternion parent = QQuaternion::fromEulerAngles(0, 0, 25);
        const QQuaternion local = QQuaternion::fromEulerAngles(15, -40, 5);
        const QVector3D axis(1, 0, 0);
        const float angle = 33.0f;
        const QQuaternion newLocal = rotateLocalAroundWorldAxis(local, parent, axis, angle);
        const QQuaternion expectedWorld = QQuaternion::fromAxisAndAngle(axis, angle) * parent * local;
        QVERIFY(sameRotation(parent * newLocal, expectedWorld));
    }

    void rotateLocal_zeroAngleIsIdentity()
    {
        const QQuaternion parent = QQuaternion::fromEulerAngles(30, 60, 90);
        const QQuaternion local = QQuaternion::fromEulerAngles(-5, 7, 11);
        QVERIFY(sameRotation(rotateLocalAroundWorldAxis(local, parent, {0, 0, 1}, 0), local));
    }

    void unitsPerPixel()
    {
        // 90 deg FOV at depth 500 shows 1000 units over 1000 px -> 1 unit/px.
        QCOMPARE_LE(std::abs(worldUnitsPerPixel(false, 500, 90, 1000, 0) - 1.0f), 1e-4f);
        QCOMPARE_LE(std::abs(worldUnitsPerPixel(true, 123, 45, 800, 4.0f) - 0.25f), 1e-6f);
    }

    void orthoMagnificationKeepsFraming()
    {
        // At the target distance, one pixel must cover the same world size in both projections.
        const float distance = 1500, fov = 45, height = 940;
        const float mag = matchingOrthoMagnification(distance, fov, height);
        QCOMPARE_LE(std::abs(worldUnitsPerPixel(true, distance, fov, height, mag)
                             - worldUnitsPerPixel(false, distance, fov, height, 0)),
                    1e-4f);
    }

    void screenAngle_counterClockwiseIsPositive()
    {
        // y is down: moving from right of center to above it is CCW on screen.
        QCOMPARE_LE(std::abs(screenAngle({100, 100}, {150, 100}, {100, 50}) - 90.0f), 1e-3f);
        QCOMPARE_LE(std::abs(screenAngle({100, 100}, {150, 100}, {100, 150}) + 90.0f), 1e-3f);
        QCOMPARE_LE(std::abs(screenAngle({0, 0}, {10, 0}, {10, 0})), 1e-3f);
    }
};

QTEST_GUILESS_MAIN(TestGizmoMath)
#include "tst_gizmomath.moc"
