// Viewport logic without a renderer: drawing data, picking and the
// navigation camera (viewport/).

#include "Camera/CameraMath.h"
#include "Math/AeCoordinates.h"
#include "Gizmos/TransformGizmo.h"
#include "Navigation/OrbitView.h"
#include "Navigation/ViewProjection.h"
#include "Overlays/SafeGuides.h"
#include "Scene/SceneData.h"
#include "Scene/SceneDrawing.h"
#include "Selection/ScenePicking.h"

#include <QtTest/QTest>

#include <cmath>
#include <numbers>

using namespace spatialae;
using namespace spatialae::scene;
using namespace spatialae::viewport;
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
            const Vec3 forward = math::spatialAxesToAe(viewport::presetRotation(c.preset).rotate({0, 0, -1}));
            QVERIFY(near(forward, c.aeForward, 1e-12));
        }
        // Top keeps AE +Z towards the top of the screen (screen up = AE +Z).
        const Vec3 up = math::spatialAxesToAe(viewport::presetRotation(ViewPreset::Top).rotate({0, 1, 0}));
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
        // object at the origin spans x 0..200 and y 0..-100 in SpatialAe.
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
        QCOMPARE(drawGrid(settings, 100, 2).vertexCount(), 5 * 4 + 2); // plus the Y axis line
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
        const Vec3 corner = s.worldMatrix(child)->mapPoint(math::aeOffsetToSpatial({}, {50, -50, 0}));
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

    // --- Projection -----------------------------------------------------------------

    void projectionRoundTrip()
    {
        ViewPose pose{{100, 50, 2000}, Quat::fromAxisAngleDegrees({0.2, 1, 0}, 25), 40.0};
        for (const bool ortho : {false, true}) {
            const ViewProjection view(pose, ortho, 1500.0, 1280, 720);
            for (const auto &[x, y] : {std::pair{0.0, 0.0}, {640.0, 360.0}, {1100.0, 90.0}, {33.0, 700.0}}) {
                const Ray r = view.ray(x, y);
                const auto p = view.project(r.origin + r.direction.normalized() * 1234.0);
                QVERIFY(p.has_value());
                QVERIFY2(std::abs(p->x - x) < 1e-6 && std::abs(p->y - y) < 1e-6, ortho ? "ortho" : "perspective");
            }
        }
        // The centre pixel looks straight ahead; points behind the eye do not project.
        const ViewProjection persp(pose, false, 0, 1280, 720);
        QVERIFY(near(persp.ray(640, 360).direction, persp.forward(), 1e-9));
        QVERIFY(!persp.project(pose.position - persp.forward() * 10).has_value());
    }

    void orthographicKeepsTheFramingAtThePivot()
    {
        OrbitView v;
        v.setVerticalFov(30);
        v.orbit(40, -25);
        const ViewProjection persp(v.pose(), false, 0, 1000, 600);
        v.setOrthographic(true);
        const ViewProjection ortho(v.pose(), true, v.orthoHeight(), 1000, 600);
        // A point in the view plane through the pivot lands on the same pixel.
        const Vec3 offset = v.rotation().rotate({123, -45, 0});
        const auto a = persp.project(v.pivot() + offset);
        const auto b = ortho.project(v.pivot() + offset);
        QVERIFY(a && b);
        QVERIFY(std::abs(a->x - b->x) < 1e-6 && std::abs(a->y - b->y) < 1e-6);
        QVERIFY(std::abs(persp.unitsPerPixel(v.pivot()) - ortho.unitsPerPixel(v.pivot())) < 1e-9);
        // Framing in orthographic shows the whole box.
        v.frame({-500, -100, -100}, {500, 100, 100}, 1000.0 / 600.0);
        const ViewProjection framed(v.pose(), true, v.orthoHeight(), 1000, 600);
        for (const Vec3 &corner : {Vec3{-500, -100, -100}, Vec3{500, 100, 100}}) {
            const auto p = framed.project(corner);
            QVERIFY(p && p->x >= 0 && p->x <= 1000 && p->y >= 0 && p->y <= 600);
        }
    }

    void pickingAndBoxSelectInBothProjections()
    {
        SceneData s;
        const ObjectId a = addLayer(s, {-300, 0, 0});
        const ObjectId b = addLayer(s, {300, 0, 0});
        for (const bool ortho : {false, true}) {
            OrbitView v;
            v.resetToComp(s.settings(), 2666.67, 1.6);
            v.setOrthographic(ortho);
            const ViewProjection view(v.pose(), ortho, v.orthoHeight(), 1600, 1000);
            const auto pa = view.project({-200, -50, 0}); // inside layer a (AE's Y points down: SpatialAe -Y)
            QVERIFY(pa);
            QCOMPARE(pickObjectAt(s, view, pa->x, pa->y).id, a);
            const auto pb = view.project({300, 0, 0}); // b's corner (its anchor)
            QVERIFY(pb);
            QCOMPARE(objectsInRect(s, view, pb->x - 5, pb->y - 5, pb->x + 5, pb->y + 5), QList<ObjectId>{b});
            QCOMPARE(objectsInRect(s, view, 0, 0, 1600, 1000), (QList<ObjectId>{a, b}));
            QVERIFY(objectsInRect(s, view, 0, 0, 10, 10).isEmpty());
        }
    }

    // --- Gizmo ----------------------------------------------------------------------

    void gizmoHandlesAreHitWhereTheyAreDrawn()
    {
        OrbitView v;
        v.orbit(60, 40); // a 3/4 view: every handle visible
        const ViewProjection view(v.pose(), false, 0, 1200, 800);
        const GizmoFrame frame = worldGizmoFrame({0, 0, 0});
        const auto o = view.project(frame.origin);
        const auto strokes = gizmoStrokes(GizmoTool::Move, frame, view);
        QCOMPARE(gizmoHit(strokes, o->x, o->y), GizmoPart::Center);
        const GizmoSizes sizes;
        const double upp = view.unitsPerPixel(frame.origin);
        for (int i = 0; i < 3; ++i) {
            const auto tip = view.project(frame.origin + frame.axes[i] * (sizes.axisLength * 0.8 * upp));
            QCOMPARE(gizmoHit(strokes, tip->x, tip->y), i == 0 ? GizmoPart::AxisX : i == 1 ? GizmoPart::AxisY : GizmoPart::AxisZ);
        }
        const auto plane = view.project(frame.origin + (frame.axes[0] + frame.axes[1]) * (26 * upp));
        QCOMPARE(gizmoHit(strokes, plane->x, plane->y), GizmoPart::PlaneXY);
        QCOMPARE(gizmoHit(strokes, o->x + 300, o->y + 300), GizmoPart::None);

        // An axis pointing at the viewer is hidden (Front view: AE Z).
        const ViewProjection front(OrbitView{}.pose(), false, 0, 1200, 800);
        for (const GizmoStroke &st : gizmoStrokes(GizmoTool::Move, frame, front))
            QVERIFY(st.part != GizmoPart::AxisZ && st.part != GizmoPart::PlaneYZ && st.part != GizmoPart::PlaneZX);
        // 2D layers: no Z handles at all.
        GizmoFrame flat = frame;
        flat.moveAxes = {true, true, false};
        for (const GizmoStroke &st : gizmoStrokes(GizmoTool::Move, flat, view))
            QVERIFY(st.part != GizmoPart::AxisZ && st.part != GizmoPart::PlaneYZ && st.part != GizmoPart::PlaneZX);
    }

    void moveAlongAnAxisFollowsThePointer()
    {
        OrbitView v;
        v.orbit(30, 20);
        for (const bool ortho : {false, true}) {
            v.setOrthographic(ortho);
            const ViewProjection view(v.pose(), ortho, v.orthoHeight(), 1200, 800);
            const GizmoFrame frame = worldGizmoFrame({50, 20, -30});
            const double upp = view.unitsPerPixel(frame.origin);
            const auto start = view.project(frame.origin + frame.axes[0] * (60 * upp));
            const auto drag = beginGizmoDrag(GizmoTool::Move, GizmoPart::AxisX, frame, view, start->x, start->y);
            QVERIFY(drag);
            // Put the pointer where the axis point 200 units further is drawn.
            const auto target = view.project(frame.origin + frame.axes[0] * (60 * upp + 200));
            const GizmoDelta d = gizmoDragDelta(*drag, view, target->x, target->y);
            QVERIFY2(near(d.translation, {200, 0, 0}, 1e-6), ortho ? "ortho" : "perspective");
            // Snapping rounds to 10 units.
            const auto off = view.project(frame.origin + frame.axes[0] * (60 * upp + 203.4));
            QVERIFY(near(gizmoDragDelta(*drag, view, off->x, off->y, {.enabled = true}).translation, {200, 0, 0}, 1e-6));
        }
    }

    void moveInAPlaneStaysInThePlane()
    {
        OrbitView v;
        v.orbit(-35, 30);
        const ViewProjection view(v.pose(), false, 0, 1200, 800);
        const GizmoFrame frame = worldGizmoFrame({0, 0, 0});
        const double upp = view.unitsPerPixel(frame.origin);
        const auto start = view.project((frame.axes[2] + frame.axes[0]) * (26 * upp));
        const auto drag = beginGizmoDrag(GizmoTool::Move, GizmoPart::PlaneZX, frame, view, start->x, start->y);
        QVERIFY(drag);
        const GizmoDelta d = gizmoDragDelta(*drag, view, start->x + 80, start->y - 30);
        QVERIFY(std::abs(d.translation.dot(frame.axes[1])) < 1e-9); // no AE Y
        QVERIFY(d.translation.length() > 1);
    }

    void rotateFollowsThePointerAroundTheRing()
    {
        // Front view: the Z ring faces the viewer. Dragging from its right
        // (AE +X) to its top (AE -Y) turns -90 degrees about AE Z, as AE
        // counts it (positive is clockwise on screen, since AE's Y points down).
        const ViewProjection view(OrbitView{}.pose(), false, 0, 1200, 800);
        const GizmoFrame frame = worldGizmoFrame({0, 0, 0});
        const double r = GizmoSizes{}.ringRadius * view.unitsPerPixel(frame.origin);
        const auto right = view.project({r, 0, 0});
        const auto top = view.project({0, r, 0});
        const auto strokes = gizmoStrokes(GizmoTool::Rotate, frame, view);
        QCOMPARE(gizmoHit(strokes, right->x, right->y), GizmoPart::AxisZ);
        const auto drag = beginGizmoDrag(GizmoTool::Rotate, GizmoPart::AxisZ, frame, view, right->x, right->y);
        QVERIFY(drag && !drag->tangentRotation);
        const GizmoDelta d = gizmoDragDelta(*drag, view, top->x, top->y);
        QVERIFY(near(d.rotationAxis, {0, 0, -1}, 1e-12));
        QVERIFY(std::abs(d.degrees + 90.0) < 1e-6);
        QVERIFY(std::abs(gizmoDragDelta(*drag, view, top->x + 3, top->y, {.enabled = true}).degrees + 90.0) < 1e-9);

        // The X ring is edge-on here: dragging along it still turns it.
        const auto xTop = view.project({0, r, 0});
        const auto edge = beginGizmoDrag(GizmoTool::Rotate, GizmoPart::AxisX, frame, view, xTop->x, xTop->y);
        QVERIFY(edge && edge->tangentRotation);
        QVERIFY(std::abs(gizmoDragDelta(*edge, view, xTop->x, xTop->y + 40).degrees) > 5.0);
    }

    void scaleHandlesGiveFactors()
    {
        OrbitView v;
        v.orbit(30, 20);
        const ViewProjection view(v.pose(), false, 0, 1200, 800);
        const GizmoFrame frame = worldGizmoFrame({0, 0, 0});
        const double upp = view.unitsPerPixel(frame.origin);
        const auto o = view.project(frame.origin);
        const auto end = view.project(frame.axes[1] * (GizmoSizes{}.axisLength * upp));
        const auto drag = beginGizmoDrag(GizmoTool::Scale, GizmoPart::AxisY, frame, view, end->x, end->y);
        QVERIFY(drag);
        // Dragging the handle as far again from the origin doubles AE Y only.
        const GizmoDelta d = gizmoDragDelta(*drag, view, 2 * end->x - o->x, 2 * end->y - o->y);
        QVERIFY(near(d.scale, {1, 2, 1}, 1e-6));
        const auto uniform = beginGizmoDrag(GizmoTool::Scale, GizmoPart::Center, frame, view, o->x, o->y);
        const GizmoDelta u = gizmoDragDelta(*uniform, view, o->x + 60, o->y - 60);
        QVERIFY(near(u.scale, {2, 2, 2}, 1e-9));
    }

    // The guide frame is where the comp's corners are drawn, in viewports
    // wider and narrower than the comp and with non-square pixels.
    void compFrameInViewMatchesTheProjection()
    {
        const struct {
            math::CompFrame comp;
            double zoom, w, h;
        } cases[] = {
            {{1920, 1080, 1.0}, 2666.67, 1600, 900}, {{1920, 1080, 1.0}, 900, 700, 1000},
            {{1080, 1920, 1.0}, 1500, 1600, 900},    {{720, 576, 1.0940}, 1100, 1431, 777},
            {{4096, 1716, 1.0}, 5000, 333, 902},
        };
        for (const auto &c : cases) {
            SceneSettings settings;
            settings.width = c.comp.width;
            settings.height = c.comp.height;
            settings.pixelAspect = c.comp.pixelAspect;
            const double fov = fitVerticalFovDegrees(settings, c.zoom, c.w / c.h);
            const ScreenRect r = compFrameInView(c.comp, c.zoom, fov, c.w, c.h);
            QVERIFY(r.isValid());
            // Exact display aspect, centred, and wholly in the viewport.
            QVERIFY(std::abs(r.width / r.height - c.comp.squareWidth() / c.comp.height) < 1e-9);
            QVERIFY(std::abs(r.x + r.width / 2 - c.w / 2) < 1e-9);
            QVERIFY(std::abs(r.y + r.height / 2 - c.h / 2) < 1e-9);
            QVERIFY(r.x >= 0 && r.y >= 0);
            // The comp's own corners, seen by that camera.
            ViewPose pose;
            pose.position = {0, 0, c.zoom};
            pose.rotation = Quat::identity();
            pose.verticalFovDegrees = fov;
            const ViewProjection view(pose, false, 1.0, c.w, c.h);
            const auto tl = view.project({-c.comp.squareWidth() / 2, c.comp.height / 2, 0});
            const auto br = view.project({c.comp.squareWidth() / 2, -c.comp.height / 2, 0});
            QVERIFY(tl && br);
            QVERIFY(std::abs(tl->x - r.x) < 1e-6 && std::abs(tl->y - r.y) < 1e-6);
            QVERIFY(std::abs(br->x - r.right()) < 1e-6 && std::abs(br->y - r.bottom()) < 1e-6);
        }
        QVERIFY(!compFrameInView({1920, 1080, 1}, 0, 40, 800, 600).isValid());
        QVERIFY(!compFrameInView({0, 1080, 1}, 1000, 40, 800, 600).isValid());
        QVERIFY(!compFrameInView({1920, 1080, 1}, 1000, 180, 800, 600).isValid());
        QVERIFY(!compFrameInView({1920, 1080, 1}, 1000, 40, 0, 600).isValid());
    }

    void safeAreasAndThirds()
    {
        const ScreenRect f{100, 50, 900, 600};
        const ScreenRect a = safeArea(f, kActionSafe), t = safeArea(f, kTitleSafe);
        QVERIFY(std::abs(a.x - 145) < 1e-9 && std::abs(a.y - 80) < 1e-9);
        QVERIFY(std::abs(a.width - 810) < 1e-9 && std::abs(a.height - 540) < 1e-9);
        QVERIFY(std::abs(t.x - 190) < 1e-9 && std::abs(t.y - 110) < 1e-9);
        QVERIFY(std::abs(t.width - 720) < 1e-9 && std::abs(t.height - 480) < 1e-9);
        const auto lines = thirdsLines(f);
        QCOMPARE(lines[0], 400.0);
        QCOMPARE(lines[1], 700.0);
        QCOMPARE(lines[2], 250.0);
        QCOMPARE(lines[3], 450.0);
        QVERIFY(!safeArea({}, 0.9).isValid());
    }

    void gizmoAngleHelpers()
    {
        QVERIFY(std::abs(signedAngleDegrees({1, 0, 0}, {0, 1, 0}, {0, 0, 1}) - 90.0) < 1e-12);
        QVERIFY(std::abs(signedAngleDegrees({1, 0, 0}, {0, 1, 0}, {0, 0, -1}) + 90.0) < 1e-12);
        QVERIFY(!closestLineParameter({{0, 0, 10}, {0, 0, -1}}, {}, {0, 0, 1}).has_value());
        QVERIFY(!rayPlane({{0, 0, 10}, {1, 0, 0}}, {}, {0, 0, 1}).has_value());
    }
};

QTEST_GUILESS_MAIN(TestViewport)
#include "tst_viewport.moc"
