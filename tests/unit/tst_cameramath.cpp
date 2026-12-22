// Camera optics: zoom <-> field of view, projection to comp pixels, pixel
// rays and the viewport projection matrix. AE-measured projection fixtures
// are in tst_aecoordinates (aeProjection).

#include "Camera/CameraMath.h"
#include "Math/AeCoordinates.h"
#include "Math/Euler.h"
#include "Math/Transform.h"

#include <QtCore/QRandomGenerator>
#include <QtTest/QTest>

#include <array>
#include <cmath>
#include <numbers>

using namespace spatialae::camera;
using namespace spatialae::math;

namespace {

constexpr double kEps = 1e-9;
constexpr double kDeg = 180.0 / std::numbers::pi;

const CompFrame kHd{1920, 1080, 1.0};
const CompFrame kD1{720, 480, 10.0 / 11.0};

// AE's default camera: at the comp centre, `zoom` in front of the comp
// plane, no rotation. Layers at z = 0 then appear at 100% size.
Mat4 defaultCamera(const CompFrame &comp, double zoom)
{
    AeTransformValues v;
    v.position = {comp.width * 0.5, comp.height * 0.5, -zoom};
    return aeTransformToSpatial(comp, v, AeParenting::TopLevel).toMatrix();
}

std::array<double, 4> multiply(const Mat4 &m, const Vec3 &p)
{
    std::array<double, 4> out{};
    const double in[4] = {p.x, p.y, p.z, 1.0};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c)
            out[static_cast<size_t>(r)] += m(r, c) * in[c];
    }
    return out;
}

} // namespace

class TestCameraMath : public QObject
{
    Q_OBJECT

private slots:
    void zoomToFieldOfView()
    {
        const double zoom = 2666.6666666; // AE default zoom for 1920 wide (measured)
        QVERIFY(std::abs(zoomToHorizontalFovDegrees(zoom, kHd) - 2 * std::atan(1920 / (2 * zoom)) * kDeg) < kEps);
        QVERIFY(std::abs(zoomToVerticalFovDegrees(zoom, kHd) - 2 * std::atan(1080 / (2 * zoom)) * kDeg) < kEps);
        // AE shows 39.6 degrees for its default 1920x1080 camera.
        QVERIFY(std::abs(zoomToHorizontalFovDegrees(zoom, kHd) - 39.5978) < 1e-4);
        // Pixel aspect widens or narrows only the horizontal view.
        QVERIFY(std::abs(zoomToHorizontalFovDegrees(1000, kD1) - 2 * std::atan(720 * 10.0 / 11.0 / 2000) * kDeg) <
                kEps);
        QVERIFY(std::abs(zoomToVerticalFovDegrees(1000, kD1) - 2 * std::atan(480.0 / 2000) * kDeg) < kEps);
        QCOMPARE(displayAspect(kHd), 1920.0 / 1080.0);
        QVERIFY(std::abs(displayAspect(kD1) - 720 * 10.0 / 11.0 / 480) < kEps);
    }

    void fieldOfViewRoundTrip()
    {
        for (const CompFrame &comp : {kHd, kD1, CompFrame{1440, 1080, 4.0 / 3.0}}) {
            for (double zoom : {50.0, 800.0, 2666.67, 10000.0}) {
                QVERIFY(std::abs(verticalFovDegreesToZoom(zoomToVerticalFovDegrees(zoom, comp), comp) - zoom) <
                        1e-9 * zoom);
                QVERIFY(std::abs(horizontalFovDegreesToZoom(zoomToHorizontalFovDegrees(zoom, comp), comp) -
                                 zoom) < 1e-9 * zoom);
            }
        }
    }

    // The SpatialAe camera matrix uses Qt Quick 3D's convention: looks down local
    // -Z with +Y up. AE's default camera looks into the comp (SpatialAe -Z).
    void cameraConventionMatchesQt()
    {
        const Mat4 cam = defaultCamera(kHd, 2666.67);
        QVERIFY(fuzzyEqual(cam.translationPart(), Vec3(0, 0, 2666.67), kEps));
        QVERIFY(fuzzyEqual(cam.mapDirection({0, 0, -1}), Vec3(0, 0, -1), kEps));
        QVERIFY(fuzzyEqual(cam.mapDirection({0, 1, 0}), Vec3(0, 1, 0), kEps));
    }

    // With the default camera, points on the comp plane land on their own
    // comp pixel (AE's 100%-size property), in any pixel aspect.
    void defaultCameraShowsCompPlaneAtFullSize()
    {
        for (const CompFrame &comp : {kHd, kD1, CompFrame{1440, 1080, 4.0 / 3.0}}) {
            const double zoom = 1234.5;
            const Mat4 cam = defaultCamera(comp, zoom);
            for (const Vec3 &p : {Vec3{0, 0, 0}, Vec3{comp.width, comp.height, 0}, Vec3{17, 300, 0},
                                  Vec3{comp.width * 0.5, comp.height * 0.5, 0}}) {
                const CompProjection proj = projectToComp(cam, zoom, comp, aeCompPointToSpatial(comp, p));
                QVERIFY(proj.inFront);
                QVERIFY(std::abs(proj.x - p.x) < 1e-9 && std::abs(proj.y - p.y) < 1e-9);
                QVERIFY(std::abs(proj.depth - zoom) < 1e-9);
            }
        }
    }

    void pointsBehindCameraAreRejected()
    {
        const Mat4 cam = defaultCamera(kHd, 1000);
        QVERIFY(!projectToComp(cam, 1000, kHd, {0, 0, 2000}).inFront);
        QVERIFY(!projectToComp(cam, 1000, kHd, {0, 0, 1000}).inFront); // on the camera plane
        QVERIFY(projectToComp(cam, 1000, kHd, {0, 0, 999}).inFront);
    }

    void invalidInputIsRejected()
    {
        Mat4 singular = Mat4::scaling({1, 0, 1});
        QVERIFY(!projectToComp(singular, 1000, kHd, {0, 0, -10}).inFront);
        QVERIFY(!projectToComp(Mat4::identity(), 0, kHd, {0, 0, -10}).inFront);
        QVERIFY(!projectToComp(Mat4::identity(), 1000, CompFrame{0, 0, 1}, {0, 0, -10}).inFront);
        QCOMPARE(compPixelRay(singular, 1000, kHd, 10, 10).direction, Vec3{});
        QVERIFY(fuzzyEqual(perspectiveProjection(1000, kHd, 10, 5), Mat4::identity()));
        QVERIFY(fuzzyEqual(perspectiveProjection(1000, kHd, 0, 5), Mat4::identity()));
    }

    // compPixelRay is the inverse of projectToComp for arbitrary cameras.
    void pixelRayRoundTrip()
    {
        QRandomGenerator rng(2026);
        for (const CompFrame &comp : {kHd, kD1}) {
            for (int i = 0; i < 100; ++i) {
                Transform t;
                t.position = {rng.bounded(2000.0) - 1000, rng.bounded(2000.0) - 1000, rng.bounded(2000.0) - 1000};
                t.rotation = quatFromEulerDegrees(
                    {rng.bounded(360.0) - 180, rng.bounded(360.0) - 180, rng.bounded(360.0) - 180}, EulerOrder::XYZ);
                const Mat4 cam = t.toMatrix();
                const double zoom = 200 + rng.bounded(3000.0);
                const double px = rng.bounded(comp.width);
                const double py = rng.bounded(comp.height);
                const Ray ray = compPixelRay(cam, zoom, comp, px, py);
                QVERIFY(std::abs(ray.direction.length() - 1.0) < 1e-12);
                const double distance = 10 + rng.bounded(5000.0);
                const CompProjection p = projectToComp(cam, zoom, comp, ray.origin + ray.direction * distance);
                QVERIFY(p.inFront);
                QVERIFY2(std::abs(p.x - px) < 1e-7 && std::abs(p.y - py) < 1e-7,
                         qPrintable(QStringLiteral("(%1, %2) vs (%3, %4)").arg(p.x).arg(p.y).arg(px).arg(py)));
            }
        }
    }

    // NDC from the projection matrix maps onto the same comp pixels.
    void projectionMatrixMatchesProjectToComp()
    {
        QRandomGenerator rng(11);
        for (const CompFrame &comp : {kHd, kD1, CompFrame{1440, 1080, 4.0 / 3.0}}) {
            const double zoom = 1500;
            const double nearPlane = 10;
            const double farPlane = 100000;
            const Mat4 proj = perspectiveProjection(zoom, comp, nearPlane, farPlane);
            for (int i = 0; i < 100; ++i) {
                const Vec3 local{rng.bounded(4000.0) - 2000, rng.bounded(4000.0) - 2000, -(20 + rng.bounded(9000.0))};
                const std::array<double, 4> clip = multiply(proj, local);
                const double ndcX = clip[0] / clip[3];
                const double ndcY = clip[1] / clip[3];
                const CompProjection p = projectToComp(Mat4::identity(), zoom, comp, local);
                QVERIFY(std::abs(comp.width * 0.5 * (1 + ndcX) - p.x) < 1e-8);
                QVERIFY(std::abs(comp.height * 0.5 * (1 - ndcY) - p.y) < 1e-8);
            }
            // Near and far planes map to NDC z = -1 and +1.
            const std::array<double, 4> n = multiply(proj, {0, 0, -nearPlane});
            const std::array<double, 4> f = multiply(proj, {0, 0, -farPlane});
            QVERIFY(std::abs(n[2] / n[3] + 1) < 1e-12);
            QVERIFY(std::abs(f[2] / f[3] - 1) < 1e-9);
        }
    }
};

QTEST_GUILESS_MAIN(TestCameraMath)
#include "tst_cameramath.moc"
