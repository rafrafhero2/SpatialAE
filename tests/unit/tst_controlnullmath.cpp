// Proof checks for automatic control nulls (docs/decisions/0002, D5), using
// the measured After Effects layer conventions (Math/AeCoordinates) and AE
// keyframe sampling (Animation/Sampling), not a model of them.
//
// The claims checked:
//  1. A null whose Anchor Point equals its Position, with no rotation and
//     100 % scale, is an identity transform in AE and in SpatialAe, at any pixel
//     aspect, under any parent (also rotated and non-uniformly scaled).
//     Parenting a layer to it changes no AE value of that layer and no world
//     pose; the SpatialAe *local* transform of a top-level layer does change
//     (the comp-centre offset), which is why native objects keep AE values.
//  2. With Easy Ease keys (speed 0) on the control null, rest keys at the
//     base's neighbouring keys and a solved key at the edit time:
//     - the world pose equals the base outside the edit and at the rest keys;
//     - it equals the requested pose (position and orientation) at the edit;
//     - world position and orientation are C1 (velocity and angular velocity
//       continuous) at every control key, wherever the base is C1;
//     - a test variant with linear rest keys fails the velocity check, so the
//       check can detect a jump.
//  3. Under a non-uniformly scaled parent a rotation offset cannot be put on
//     the control null exactly (it would shear): decompose reports it.
#include "Animation/Sampling.h"
#include "Math/AeCoordinates.h"
#include "Math/Mat4.h"
#include "Math/Transform.h"

#include <QtTest/QtTest>

#include <cmath>
#include <numbers>

using namespace spatialae;
using namespace spatialae::math;

namespace {

anim::Keyframe key(double t, const anim::Value &v, double inSpeed, double outSpeed, bool bezier = true,
                   double influence = 33.333333)
{
    anim::Keyframe k;
    k.time = t;
    k.value = v;
    const auto interp = bezier ? anim::Interpolation::Bezier : anim::Interpolation::Linear;
    k.inInterpolation = interp;
    k.outInterpolation = interp;
    if (bezier) {
        k.inEase = {anim::TemporalEase{inSpeed, influence}};
        k.outEase = {anim::TemporalEase{outSpeed, influence}};
    }
    return k;
}

anim::Keyframe easy(double t, const anim::Value &v) { return key(t, v, 0.0, 0.0); }

// One AE layer's animated transform: Position (spatial), X/Y/Z Rotation
// (one-dimensional each). Anchor Point and Scale are static.
struct AnimatedLayer
{
    Vec3 anchor;
    Vec3 scale{100.0, 100.0, 100.0};
    QList<anim::Keyframe> position;              // empty: staticPosition
    std::array<QList<anim::Keyframe>, 3> rotation; // empty: staticRotation
    Vec3 staticPosition;
    Vec3 staticRotation;

    AeTransformValues at(double t) const
    {
        AeTransformValues v;
        v.anchorPoint = anchor;
        v.scale = scale;
        if (position.isEmpty()) {
            v.position = staticPosition;
        } else {
            const anim::Value p = anim::sampleKeyframes(position, anim::ChannelKind::Spatial, 3, t);
            v.position = {p.v[0], p.v[1], p.v[2]};
        }
        double r[3];
        const double s[3] = {staticRotation.x, staticRotation.y, staticRotation.z};
        for (int i = 0; i < 3; ++i)
            r[i] = rotation[i].isEmpty()
                       ? s[i]
                       : anim::sampleKeyframes(rotation[i], anim::ChannelKind::Generic, 1, t).v[0];
        v.rotation = {r[0], r[1], r[2]};
        return v;
    }
};

Mat4 layerMatrix(const CompFrame &comp, const AeTransformValues &v, AeParenting parenting)
{
    return aeTransformToSpatial(comp, v, parenting).toMatrix();
}

// Rotation part of a rigid (or uniformly scaled) matrix.
Quat rotationOf(const Mat4 &m)
{
    const Vec3 c0 = m.column3(0), c1 = m.column3(1), c2 = m.column3(2);
    return Quat::fromRotationColumns(c0 / c0.length(), c1 / c1.length(), c2 / c2.length());
}

// Angle between two orientations, degrees.
double angleBetween(const Quat &a, const Quat &b)
{
    const Quat d = a.conjugated() * b;
    const double w = std::min(1.0, std::abs(d.w));
    return 2.0 * std::acos(w) * 180.0 / std::numbers::pi;
}

// Rotation vector (axis * radians) of a small relative rotation.
Vec3 rotationVector(const Quat &from, const Quat &to)
{
    Quat d = to * from.conjugated();
    if (d.w < 0.0)
        d = {-d.w, -d.x, -d.y, -d.z};
    const Vec3 axis{d.x, d.y, d.z};
    const double s = axis.length();
    if (s < 1e-15)
        return {};
    return axis * (2.0 * std::atan2(s, d.w) / s);
}

struct Motion
{
    Vec3 velocityJump; // px/s
    Vec3 angularJump;  // rad/s
};

// Left and right finite-difference velocities at `t`; their difference.
template<typename WorldAt>
Motion jumpAt(const WorldAt &world, double t, double h = 1e-5)
{
    const Mat4 a = world(t - h), b = world(t), c = world(t + h);
    const Vec3 vl = (b.translationPart() - a.translationPart()) / h;
    const Vec3 vr = (c.translationPart() - b.translationPart()) / h;
    const Vec3 wl = rotationVector(rotationOf(a), rotationOf(b)) / h;
    const Vec3 wr = rotationVector(rotationOf(b), rotationOf(c)) / h;
    return {vr - vl, wr - wl};
}

// The control null's AE values that make `parentWorld * C * rigLocal`
// equal `desiredWorld`, with C's Anchor Point fixed at `anchor`.
struct Solved
{
    AeTransformValues values;
    bool exact = false;
};

Solved solveControl(const CompFrame &comp, const Mat4 &parentWorld, AeParenting parenting,
                    const Mat4 &desiredWorld, const Mat4 &rigLocal, const Vec3 &anchor)
{
    Mat4 parentInv, rigInv;
    if (!parentWorld.invertAffine(parentInv) || !rigLocal.invertAffine(rigInv))
        return {};
    const Mat4 cLocal = parentInv * desiredWorld * rigInv;
    AeTransformValues reference;
    reference.anchorPoint = anchor;
    const Vec3 pivot = aeTransformToSpatial(comp, reference, parenting).pivot;
    const DecomposeResult d = decompose(cLocal, pivot);
    if (!d.ok)
        return {};
    const AeTransformResult ae = spatialTransformToAe(comp, d.transform, parenting, reference);
    return {ae.values, d.exact && ae.ok};
}

} // namespace

class TestControlNullMath : public QObject
{
    Q_OBJECT

private slots:
    void identityAtRest_data();
    void identityAtRest();
    void continuity_data();
    void continuity();
    void linearRestKeysJump();
    void nonUniformParentScaleShears();
};

void TestControlNullMath::identityAtRest_data()
{
    QTest::addColumn<double>("par");
    QTest::addColumn<bool>("withParent");
    QTest::newRow("square, top level") << 1.0 << false;
    QTest::newRow("square, under a parent") << 1.0 << true;
    QTest::newRow("0.9091, top level") << 0.909090909 << false;
    QTest::newRow("0.9091, under a parent") << 0.909090909 << true;
    QTest::newRow("1.3333, under a parent") << 1.333333333 << true;
}

void TestControlNullMath::identityAtRest()
{
    QFETCH(double, par);
    QFETCH(bool, withParent);
    const CompFrame comp{1920.0, 1080.0, par};

    // A grandparent with rotation, non-uniform scale and an anchor point.
    AeTransformValues q;
    q.anchorPoint = {12.0, -7.0, 5.0};
    q.position = {400.0, 300.0, -200.0};
    q.scale = {120.0, 80.0, 150.0};
    q.rotation = {10.0, 20.0, 30.0};
    const Mat4 parentWorld = withParent ? layerMatrix(comp, q, AeParenting::TopLevel) : Mat4::identity();
    const AeParenting under = withParent ? AeParenting::Parented : AeParenting::TopLevel;

    // The rig's root layer (any layer: anchor, rotation, orientation).
    AeTransformValues r;
    r.anchorPoint = {50.0, 50.0, 0.0};
    r.position = {100.0, -40.0, 300.0};
    r.orientation = {0.0, 15.0, 0.0};
    r.rotation = {5.0, -15.0, 40.0};

    const Mat4 before = parentWorld * layerMatrix(comp, r, under);

    // The control null at rest: Anchor Point = Position = the rig's position.
    AeTransformValues c;
    c.anchorPoint = r.position;
    c.position = r.position;
    const Mat4 cLocal = layerMatrix(comp, c, under);
    // Identity in its parent's space (a top-level layer's SpatialAe matrix maps
    // AE layer space, whose origin is the comp's corner, to SpatialAe world).
    const Mat4 expectedRest = withParent ? Mat4::identity()
                                         : layerMatrix(comp, AeTransformValues{}, AeParenting::TopLevel);
    QVERIFY(fuzzyEqual(cLocal, expectedRest, 1e-9));

    // The rig, parented to it with the same AE values: same world pose.
    const Mat4 after = parentWorld * cLocal * layerMatrix(comp, r, AeParenting::Parented);
    QVERIFY2(fuzzyEqual(before, after, 1e-7), "parenting to a rest control null moved the rig");

    if (!withParent) {
        // The SpatialAe local transform of the rig is not the same top level and
        // parented, although its AE values are: SpatialAe values must not be the
        // stored form of native objects.
        QVERIFY(!fuzzyEqual(aeTransformToSpatial(comp, r, AeParenting::TopLevel).toMatrix(),
                            aeTransformToSpatial(comp, r, AeParenting::Parented).toMatrix(), 1e-6));
    }
}

void TestControlNullMath::continuity_data()
{
    QTest::addColumn<double>("par");
    QTest::addColumn<bool>("withParent");
    QTest::addColumn<bool>("between"); // edit between the base keys, else after the last
    QTest::addColumn<bool>("both");    // then also the other edit, on the same null
    for (const double par : {1.0, 0.909090909}) {
        for (const bool parent : {false, true}) {
            const QByteArray tag = QByteArray("par ") + QByteArray::number(par, 'g', 4)
                                   + (parent ? ", uniformly scaled rotated parent" : ", top level");
            QTest::newRow((tag + ", between").constData()) << par << parent << true << false;
            QTest::newRow((tag + ", after the end").constData()) << par << parent << false << false;
            QTest::newRow((tag + ", between then after").constData()) << par << parent << true << true;
        }
    }
}

void TestControlNullMath::continuity()
{
    QFETCH(double, par);
    QFETCH(bool, withParent);
    QFETCH(bool, between);
    QFETCH(bool, both);
    const CompFrame comp{1920.0, 1080.0, par};

    AeTransformValues q;
    q.position = {900.0, 500.0, 100.0};
    q.scale = {150.0, 150.0, 150.0}; // uniform: rotation offsets stay exact
    q.rotation = {0.0, 25.0, -10.0};
    q.anchorPoint = {3.0, 4.0, 5.0};
    const Mat4 parentWorld = withParent ? layerMatrix(comp, q, AeParenting::TopLevel) : Mat4::identity();
    const AeParenting under = withParent ? AeParenting::Parented : AeParenting::TopLevel;

    // The base animation: two keys, eased (AE Easy Ease), as a user makes.
    const double t0 = 1.0, t1 = 3.0;
    AnimatedLayer base;
    base.position = {easy(t0, anim::Value::vec3({200.0, 300.0, -500.0})),
                     easy(t1, anim::Value::vec3({900.0, 200.0, -100.0}))};
    base.rotation[1] = {easy(t0, anim::Value::scalar(0.0)), easy(t1, anim::Value::scalar(60.0))};
    base.staticRotation = {10.0, 0.0, 0.0};

    const auto baseWorld = [&](double t) { return parentWorld * layerMatrix(comp, base.at(t), under); };
    const auto rigLocal = [&](double t) { return layerMatrix(comp, base.at(t), AeParenting::Parented); };

    // A requested world pose at time t: the base pose moved and turned about
    // the rig's own origin.
    const auto requested = [&](double t, const Vec3 &move, const Quat &turn) {
        const Mat4 w = baseWorld(t);
        const Vec3 p = w.translationPart();
        return Mat4::translation(p + move) * Mat4::rotation(turn) * Mat4::translation(-p) * w;
    };

    // The control null: created at the first edit, anchored at the rig's
    // position (parent space) at that time.
    const double tm = 2.0, tAfter = 4.5;
    const double tFirst = between ? tm : tAfter;
    const Vec3 anchor = base.at(tFirst).position;

    struct Edit
    {
        double t;
        Mat4 desired;
    };
    QList<Edit> edits;
    edits.append({tFirst, requested(tFirst, {120.0, -80.0, 250.0},
                                     Quat::fromAxisAngleDegrees({0.3, 1.0, 0.2}, 18.0).normalized())});
    if (both) {
        edits.append({tAfter, requested(tAfter, {-60.0, 40.0, 400.0},
                                        Quat::fromAxisAngleDegrees({1.0, 0.0, 0.4}, -12.0).normalized())});
    }

    // Control keys: rest at the base keys around each edit, the solved value
    // at each edit; every key Easy Ease (speed 0).
    AnimatedLayer control;
    control.anchor = anchor;
    QMap<double, AeTransformValues> keys;
    AeTransformValues rest;
    rest.anchorPoint = anchor;
    rest.position = anchor;
    for (const Edit &e : edits) {
        if (e.t > t0 && e.t < t1) {
            keys.insert(t0, rest);
            keys.insert(t1, rest);
        } else if (e.t > t1) {
            keys.insert(t1, rest);
        }
        const Solved s = solveControl(comp, parentWorld, under, e.desired, rigLocal(e.t), anchor);
        QVERIFY2(s.exact, "the control value at the edit could not be solved exactly");
        QVERIFY(std::abs(s.values.scale.x - 100.0) < 1e-6 && std::abs(s.values.scale.y - 100.0) < 1e-6
                && std::abs(s.values.scale.z - 100.0) < 1e-6);
        QVERIFY((s.values.anchorPoint - anchor).length() < 1e-6);
        keys.insert(e.t, s.values);
    }
    for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
        control.position.append(easy(it.key(), anim::Value::vec3(it.value().position)));
        const Vec3 r = it.value().rotation;
        control.rotation[0].append(easy(it.key(), anim::Value::scalar(r.x)));
        control.rotation[1].append(easy(it.key(), anim::Value::scalar(r.y)));
        control.rotation[2].append(easy(it.key(), anim::Value::scalar(r.z)));
    }

    const auto world = [&](double t) {
        return parentWorld * layerMatrix(comp, control.at(t), under) * rigLocal(t);
    };
    const auto samePose = [](const Mat4 &a, const Mat4 &b, double posTol, double angTol) {
        return (a.translationPart() - b.translationPart()).length() < posTol
               && angleBetween(rotationOf(a), rotationOf(b)) < angTol;
    };

    // Exact at each edit, position and orientation.
    for (const Edit &e : edits) {
        const Mat4 w = world(e.t);
        QVERIFY2(samePose(w, e.desired, 1e-6, 1e-7),
                 qPrintable(QStringLiteral("pose at %1 s: off by %2 px, %3 deg")
                                .arg(e.t)
                                .arg((w.translationPart() - e.desired.translationPart()).length())
                                .arg(angleBetween(rotationOf(w), rotationOf(e.desired)))));
    }
    // The base is untouched before the first control key, at rest keys and
    // between the original keys when only an after-the-end edit was made.
    QList<double> baseTimes{0.0, 0.5};
    for (auto it = keys.cbegin(); it != keys.cend(); ++it)
        if (it.value() == rest)
            baseTimes.append(it.key());
    if (!between)
        baseTimes << 1.5 << 2.0 << 2.5;
    for (const double t : baseTimes)
        QVERIFY2(samePose(world(t), baseWorld(t), 1e-6, 1e-7), qPrintable(QStringLiteral("base changed at %1 s").arg(t)));

    // C1 at every control key and at the base keys: velocity and angular
    // velocity have no jump. A finite-difference jump of a smooth motion is
    // about acceleration * h (here < 0.05 px/s); a real jump is hundreds.
    QList<double> checkTimes = keys.keys();
    checkTimes << t0 << t1;
    for (const double t : checkTimes) {
        const Motion m = jumpAt(world, t);
        const Motion b = jumpAt(baseWorld, t); // the base's own (C1 too: eased keys)
        QVERIFY2(m.velocityJump.length() < 0.05 + b.velocityJump.length(),
                 qPrintable(QStringLiteral("velocity jumps by %1 px/s at %2 s").arg(m.velocityJump.length()).arg(t)));
        QVERIFY2(m.angularJump.length() < 1e-4 + b.angularJump.length(),
                 qPrintable(QStringLiteral("angular velocity jumps by %1 rad/s at %2 s").arg(m.angularJump.length()).arg(t)));
    }
}

void TestControlNullMath::linearRestKeysJump()
{
    // The same "between" edit with linear control keys: the velocity check
    // must fail at the rest keys, which shows the check can see a jump.
    const CompFrame comp{1920.0, 1080.0, 1.0};
    AnimatedLayer base;
    base.position = {easy(1.0, anim::Value::vec3({200.0, 300.0, -500.0})),
                     easy(3.0, anim::Value::vec3({900.0, 200.0, -100.0}))};
    AnimatedLayer control;
    const Vec3 anchor = base.at(2.0).position;
    control.anchor = anchor;
    control.position = {key(1.0, anim::Value::vec3(anchor), 0, 0, false),
                        key(2.0, anim::Value::vec3(anchor + Vec3{150.0, 0.0, 0.0}), 0, 0, false),
                        key(3.0, anim::Value::vec3(anchor), 0, 0, false)};
    const auto world = [&](double t) {
        return layerMatrix(comp, control.at(t), AeParenting::TopLevel)
               * layerMatrix(comp, base.at(t), AeParenting::Parented);
    };
    QVERIFY(jumpAt(world, 1.0).velocityJump.length() > 100.0);
}

void TestControlNullMath::nonUniformParentScaleShears()
{
    const CompFrame comp{1920.0, 1080.0, 1.0};
    AeTransformValues q;
    q.position = {900.0, 500.0, 0.0};
    q.scale = {200.0, 100.0, 100.0};
    const Mat4 parentWorld = layerMatrix(comp, q, AeParenting::TopLevel);
    AeTransformValues r;
    r.position = {10.0, 20.0, 30.0};
    const Mat4 rigLocal = layerMatrix(comp, r, AeParenting::Parented);
    const Mat4 w = parentWorld * rigLocal;
    const Vec3 p = w.translationPart();

    // A pure move is exact.
    const Solved moved = solveControl(comp, parentWorld, AeParenting::Parented,
                                      Mat4::translation(Vec3{50.0, 0.0, 0.0}) * w, rigLocal, r.position);
    QVERIFY(moved.exact);
    // A turn in world space would need shear in the null: not exact.
    const Mat4 turned = Mat4::translation(p) * Mat4::rotation(Quat::fromAxisAngleDegrees({0, 0, 1}, 30.0))
                        * Mat4::translation(-p) * w;
    const Solved t = solveControl(comp, parentWorld, AeParenting::Parented, turned, rigLocal, r.position);
    QVERIFY(!t.exact);
}

QTEST_APPLESS_MAIN(TestControlNullMath)
#include "tst_controlnullmath.moc"
