// Viewport logic without a renderer: drawing data, picking and the
// navigation camera (viewport/).

#include "Camera/CameraMath.h"
#include "Math/AeCoordinates.h"
#include "Navigation/OrbitView.h"
#include "Scene/SceneData.h"
#include "Scene/SceneDrawing.h"
#include "Selection/ScenePicking.h"

#include <QtTest/QTest>

#include <cmath>
#include <numbers>

using namespace raf3d;
using namespace raf3d::scene;
using namespace raf3d::viewport;
using math::Quat;
using math::Vec3;

namespace {

ObjectId addLayer(SceneData &s, const Vec3 &position, double w = 200, double h = 100, ObjectId parent = {})
{
    const ObjectId id = s.createObject(ObjectType::Layer, QStringLiteral("L"), parent).id;
    s.setData(id, LayerData{.left = 0, .top = 0, .width = w, .height = h});
    math::Transform t;
    t.position = position;
    s.setLocalTransform(id, t);
    return id;
}

bool near(const Vec3 &a, const Vec3 &b, double eps = 1e-6)
{
    return math::fuzzyEqual(a, b, eps);
}

} // namespace

class TestViewport : public QObject
{
    Q_OBJECT

private slots:
    // --- Drawing ---------------------------------------------------------------

    void viewPresetsLookAlongAeAxes()
    {
        using viewport::ViewPreset;
        // Direction each preset looks in, in AE axes.
        const struct {
            ViewPreset preset;
            Vec3 aeForward;
        } cases[] = {
            {ViewPreset::Front, {0, 0, 1}}, {ViewPreset::Back, {0, 0, -1}}, {ViewPreset::Left, {1, 0, 0}},
            {ViewPreset::Right, {-1, 0, 0}}, {ViewPreset::Top, {0, 1, 0}},  {ViewPreset::Bottom, {0, -1, 0}},
        };
        for (const auto &c : cases) {
            const Vec3 forward = math::rafAxesToAe(viewport::presetRotation(c.preset).rotate({0, 0, -1}));
            QVERIFY(near(forward, c.aeForward, 1e-12));
        }
        // Top keeps AE +Z towards the top of the screen (screen up = AE +Z).
        const Vec3 up = math::rafAxesToAe(viewport::presetRotation(ViewPreset::Top).rotate({0, 1, 0}));
        QVERIFY(near(up, {0, 0, 1}, 1e-12));
    }

    void setRotationKeepsPivotAndDistance()
    {
        viewport::OrbitView view;
        view.setPose({{100, 50, 900}, math::Quat::identity(), 40}, 600);
        const Vec3 pivot = view.pivot();
        view.setRotation(viewport::presetRotation(viewport::ViewPreset::Top));
        QVERIFY(near(view.pivot(), pivot, 1e-9));
        QVERIFY(near(view.pose().position, pivot + Vec3{0, 600, 0}, 1e-9));
    }

    void aeAxesOnScreenMatchAeFrontView()
    {
        // Front: AE X to the right, AE Y down the screen (AE is y-down), AE Z away.
        const auto front = viewport::aeAxesOnScreen(math::Quat::identity());
        QCOMPARE(front[0].label, 'X');
        QVERIFY(std::abs(front[0].x - 1) < 1e-12 && std::abs(front[0].y) < 1e-12);
        QVERIFY(std::abs(front[1].y - 1) < 1e-12 && std::abs(front[1].x) < 1e-12);
        QVERIFY(std::abs(front[2].depth + 1) < 1e-12);
        // Top: AE Z points up the screen, AE Y away from the viewer.
        const auto top = viewport::aeAxesOnScreen(viewport::presetRotation(viewport::ViewPreset::Top));
        QVERIFY(std::abs(top[2].y + 1) < 1e-12);
        QVERIFY(std::abs(top[1].depth + 1) < 1e-12);
    }

    void layerQuadUsesAeLayerSpace()
    {
        // AE layer pixels (+Y down): the rectangle (0,0)-(200,100) with the
        // object at the origin spans x 0..200 and y 0..-100 in RAF.
        SceneData s;
        const ObjectId id = addLayer(s, {});
        const ObjectShape shape = objectShape(s, *s.object(id));
        QVERIFY(shape.hasQuad);
        QVERIFY(near(shape.quad[0], {0, -100, 0}));
        QVERIFY(near(shape.quad[2], {200, 0, 0}));
        QCOMPARE(shape.segments.size(), size_t(8));
    }

    void nonSquarePixelsWidenLayers()
    {
        SceneData s;
        SceneSettings settings;
        settings.pixelAspect = 0.9;
        s.setSettings(settings);
        const ObjectId id = addLayer(s, {});
        const ObjectShape shape = objectShape(s, *s.object(id));
        QVERIFY(near(shape.quad[2], {180, 0, 0})); // 200 comp pixels = 180 square pixels
    }

    void hiddenAreNotDrawnFlatAre()
    {
        SceneData s;
        const ObjectId hidden = addLayer(s, {});
        const ObjectId flat = addLayer(s, {});
        const ObjectId shown = addLayer(s, {});
        s.setVisible(hidden, false);
        s.setIs3D(flat, false);
        QVERIFY(!isDrawn(s, *s.object(hidden)));
        QVERIFY(isDrawn(s, *s.object(flat))); // on the comp plane, in its own color
        QVERIFY(isDrawn(s, *s.object(shown)));
        const SceneDrawing d = drawScene(s, {});
        QCOMPARE(d.fills.vertexCount(), 12); // two quads
        QCOMPARE(d.lines.vertexCount(), 16);
        // 2D and 3D layers differ in color.
        QVERIFY(d.lines.data[3] != d.lines.data[8 * VertexList::kFloatsPerVertex + 3]);
    }

    void drawingIsInWorldSpace()
    {
        SceneData s;
        const ObjectId parent = s.createObject(ObjectType::Null, QStringLiteral("P")).id;
        math::Transform pt;
        pt.position = {1000, 0, 0};
        pt.scale = {2, 1, 1};
        s.setLocalTransform(parent, pt);
        addLayer(s, {10, 0, 0}, 200, 100, parent);
        const SceneDrawing d = drawScene(s, {});
        Vec3 lo, hi;
        QVERIFY(d.fills.bounds(&lo, &hi));
        QVERIFY(near(lo, {1020, -100, 0}));
        QVERIFY(near(hi, {1420, 0, 0}));
    }

    void selectionChangesColor()
    {
        SceneData s;
        const ObjectId id = addLayer(s, {});
        DrawOptions plain;
        DrawOptions selected;
        selected.selected.insert(id);
        const SceneDrawing a = drawScene(s, plain);
        const SceneDrawing b = drawScene(s, selected);
        QCOMPARE(a.lines.vertexCount(), b.lines.vertexCount());
        QVERIFY(a.lines.data[3] != b.lines.data[3]); // red channel of the first vertex
    }

    void twoNodeCameraDrawsPointOfInterest()
    {
        SceneData s;
        const ObjectId cam = s.createObject(ObjectType::Camera, QStringLiteral("C")).id;
        CameraData data;
        data.twoNode = true;
        data.pointOfInterest = {0, 0, 0};
        s.setData(cam, data);
        math::Transform t;
        t.position = {0, 0, 2000};
        s.setLocalTransform(cam, t);
        const ObjectShape shape = objectShape(s, *s.object(cam));
        QCOMPARE(shape.worldSegments.size(), size_t(2));
        QVERIFY(near(shape.worldSegments[0], {0, 0, 2000}));
        QVERIFY(near(shape.worldSegments[1], {0, 0, 0}));
    }

    void compFrameAndGrid()
    {
        SceneSettings settings;
        settings.width = 1000;
        settings.height = 500;
        settings.pixelAspect = 2.0;
        const VertexList frame = drawCompFrame(settings);
        Vec3 lo, hi;
        QVERIFY(frame.bounds(&lo, &hi));
        QVERIFY(near(lo, {-1000, -250, 0}));
        QVERIFY(near(hi, {1000, 250, 0}));
        QCOMPARE(drawGrid(settings, 100, 2).vertexCount(), 5 * 4);
    }

    // --- Picking ---------------------------------------------------------------

    void rayHitsNearestLayer()
    {
        SceneData s;
        const ObjectId back = addLayer(s, {-100, 50, -500});
        const ObjectId front = addLayer(s, {-100, 50, 0});
        const Ray ray{{0, 0, 3000}, {0, 0, -1}};
        PickHit hit = pickObject(s, ray);
        QCOMPARE(hit.id, front);
        QVERIFY(std::abs(hit.distance - 3000) < 1e-6);
        s.setVisible(front, false); // hidden objects cannot be clicked
        hit = pickObject(s, ray);
        QCOMPARE(hit.id, back);
        QVERIFY(!pickObject(s, {{5000, 0, 3000}, {0, 0, -1}}).id.isValid());
    }

    void rayHitsShearedLayer()
    {
        // A rotated child under a non-uniformly scaled parent is sheared;
        // picking uses the drawn (sheared) quad.
        SceneData s;
        const ObjectId parent = s.createObject(ObjectType::Null, QStringLiteral("P")).id;
        math::Transform pt;
        pt.scale = {3, 1, 1};
        s.setLocalTransform(parent, pt);
        const ObjectId child = s.createObject(ObjectType::Layer, QStringLiteral("C"), parent).id;
        s.setData(child, LayerData{.left = -50, .top = -50, .width = 100, .height = 100});
        math::Transform ct;
        ct.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 45);
        s.setLocalTransform(child, ct);
        const Vec3 corner = s.worldMatrix(child)->mapPoint(math::aeOffsetToRaf({}, {50, -50, 0}));
        const Vec3 inside = corner * 0.95;
        QCOMPARE(pickObject(s, {{inside.x, inside.y, 1000}, {0, 0, -1}}).id, child);
        const Vec3 outside = corner * 1.05;
        QVERIFY(!pickObject(s, {{outside.x, outside.y, 1000}, {0, 0, -1}}).id.isValid());
    }

    void rayHitsLinesWithinTolerance()
    {
        SceneData s;
        const ObjectId null = s.createObject(ObjectType::Null, QStringLiteral("N")).id;
        // Null axes run from the origin to +50 on each axis. Aim near the X axis.
        const Ray close{{25, 2, 1000}, {0, 0, -1}};   // 2 px off at 1000: within 1.2 %
        const Ray far{{25, 40, 1000}, {0, 0, -1}};    // 40 px off: missed
        QCOMPARE(pickObject(s, close).id, null);
        QVERIFY(!pickObject(s, far).id.isValid());
    }

    void raySegmentDistance()
    {
        const SegmentDistance d = viewport::raySegmentDistance({{0, 0, 10}, {0, 0, -1}}, {-1, 3, 0}, {1, 3, 0});
        QVERIFY(std::abs(d.alongRay - 10) < 1e-9);
        QVERIFY(std::abs(d.gap - 3) < 1e-9);
        // Parallel segment: distance to its nearest point.
        const SegmentDistance p = viewport::raySegmentDistance({{0, 0, 10}, {0, 0, -1}}, {2, 0, 5}, {2, 0, -5});
        QVERIFY(std::abs(p.gap - 2) < 1e-9);
    }

    // --- Navigation ------------------------------------------------------------

    void compViewMatchesAeDefaultCamera()
    {
        SceneSettings hd; // 1920 x 1080
        OrbitView view;
        const double zoom = 2666.67;
        view.resetToComp(hd, zoom, 1920.0 / 1080.0);
        const ViewPose pose = view.pose();
        QVERIFY(near(pose.position, {0, 0, zoom}));
        QVERIFY(math::fuzzySameRotation(pose.rotation, Quat::identity()));
        // Same aspect as the comp: AE's vertical angle plus the fit margin.
        const double aeVertical = camera::zoomToVerticalFovDegrees(zoom, hd.compFrame());
        const double expected = 2 * std::atan(std::tan(aeVertical * std::numbers::pi / 360) * 1.05) * 180 / std::numbers::pi;
        QVERIFY(std::abs(pose.verticalFovDegrees - expected) < 1e-9);
        // A narrow viewport fits the comp's width instead (larger vertical angle).
        view.resetToComp(hd, zoom, 1.0);
        QVERIFY(view.pose().verticalFovDegrees > expected);
    }

    void orbitKeepsDistanceAndPivot()
    {
        OrbitView view;
        view.resetToComp(SceneSettings{}, 1000, 1.5);
        view.orbit(300, 0); // 90 degrees of yaw
        const ViewPose pose = view.pose();
        QVERIFY(std::abs((pose.position - view.pivot()).length() - 1000) < 1e-6);
        QVERIFY(near(pose.position, {-1000, 0, 0}, 1e-6));
        // Pitch never rolls the horizon: the view's X axis stays horizontal.
        view.orbit(0, 100);
        QVERIFY(std::abs(view.rotation().rotate({1, 0, 0}).y) < 1e-9);
    }

    void panMovesPivotInViewPlane()
    {
        OrbitView view;
        view.resetToComp(SceneSettings{}, 1000, 1.5);
        const double before = view.pose().verticalFovDegrees;
        view.pan(100, 0, 1000);
        const double unitsPerPixel = 2 * 1000 * std::tan(before * std::numbers::pi / 360) / 1000;
        QVERIFY(near(view.pivot(), {-100 * unitsPerPixel, 0, 0}, 1e-6));
        view.dolly(1);
        QVERIFY(std::abs(view.distance() - 850) < 1e-9);
    }

    void framingFitsTheBox()
    {
        OrbitView view;
        view.resetToComp(SceneSettings{}, 1000, 1.0);
        view.frame({-100, -100, -100}, {100, 100, 100}, 1.0);
        QVERIFY(near(view.pivot(), {}));
        const double radius = std::sqrt(3.0) * 100;
        const double half = view.pose().verticalFovDegrees * std::numbers::pi / 360;
        QVERIFY(view.distance() * std::sin(half) >= radius);
    }

    void lookThroughCamera()
    {
        SceneData s;
        const ObjectId cam = s.createObject(ObjectType::Camera, QStringLiteral("C")).id;
        CameraData data;
        data.zoom = 2666.67;
        s.setData(cam, data);
        math::Transform t;
        t.position = {100, 200, 3000};
        t.rotation = Quat::fromAxisAngleDegrees({0, 1, 0}, 20);
        s.setLocalTransform(cam, t);
        const auto pose = cameraViewPose(s, cam, 16.0 / 9.0);
        QVERIFY(pose.has_value());
        QVERIFY(near(pose->position, {100, 200, 3000}));
        QVERIFY(math::fuzzySameRotation(pose->rotation, t.rotation, 1e-9));
        QVERIFY(std::abs(pose->verticalFovDegrees - fitVerticalFovDegrees(s.settings(), 2666.67, 16.0 / 9.0)) < 1e-12);

        // A scaled parent does not distort the view: scale is removed.
        const ObjectId rig = s.createObject(ObjectType::Null, QStringLiteral("Rig")).id;
        math::Transform rt;
        rt.scale = {2, 0.5, 1};
        s.setLocalTransform(rig, rt);
        s.setParent(cam, rig, -1, ParentMode::KeepLocalTransform);
        const auto scaled = cameraViewPose(s, cam, 1.0);
        QVERIFY(scaled.has_value());
        QVERIFY(std::abs(scaled->rotation.length() - 1) < 1e-12);

        const ObjectId notCamera = s.createObject(ObjectType::Null, QStringLiteral("N")).id;
        QVERIFY(!cameraViewPose(s, notCamera, 1.0).has_value());
    }
};

QTEST_GUILESS_MAIN(TestViewport)
#include "tst_viewport.moc"
