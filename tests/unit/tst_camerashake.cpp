// Handheld / shake (camera::CameraShake): the same motion for the same
// numbers, smooth, never larger than asked, on top of the rig without
// touching it, and kept with it.
#include "Camera/CameraRig.h"
#include "Camera/CameraSetup.h"
#include "Camera/CameraShake.h"
#include "Camera/RigAnimation.h"

#include <QtTest/QtTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::math;
using camera::CameraRig;
using camera::CameraShake;

namespace {

const CompFrame kComp{1920.0, 1080.0, 1.0};

CameraShake on(int seed = 5)
{
    return {true, 2.0, 25.0, 1.25, seed, camera::ShakeCommit::Bake};
}

double angleBetween(const Quat &a, const Quat &b)
{
    const double d = std::abs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z);
    return 2.0 * std::acos(std::min(1.0, d)) * 180.0 / 3.14159265358979323846;
}

} // namespace

class TestCameraShake : public QObject
{
    Q_OBJECT
private slots:
    void sameNumbersSameMotion();
    void staysWithinItsSize();
    void isSmoothAndAsFastAsAsked();
    void offIsExactlyTheRig();
    void movesTheCameraInItsOwnSpace();
    void rigKeysAreNotTouched();
    void keptWithTheRig();
    void clampsBadValues();
};

void TestCameraShake::sameNumbersSameMotion()
{
    // Fixed values: the noise must not change between versions, or a rig
    // committed again would move differently.
    for (int i = 0; i < 200; ++i) {
        const double t = i * 0.037;
        const camera::ShakeOffset a = camera::shakeAt(on(), t), b = camera::shakeAt(on(), t);
        QCOMPARE(a.position, b.position);
        QCOMPARE(a.rotation, b.rotation);
    }
    // Any order of times gives the same (nothing is carried from frame to frame).
    const Vec3 late = camera::shakeAt(on(), 9.5).position;
    camera::shakeAt(on(), 1.0);
    QCOMPARE(camera::shakeAt(on(), 9.5).position, late);
    // Other seeds and other axes move differently.
    double seeds = 0.0, axes = 0.0;
    for (int i = 0; i < 100; ++i) {
        const double x = i * 0.31;
        seeds += std::abs(camera::shakeNoise(1, 0, x) - camera::shakeNoise(2, 0, x));
        axes += std::abs(camera::shakeNoise(1, 0, x) - camera::shakeNoise(1, 1, x));
    }
    QVERIFY(seeds > 10.0);
    QVERIFY(axes > 10.0);
}

void TestCameraShake::staysWithinItsSize()
{
    double low = 0.0, high = 0.0, sum = 0.0;
    const int n = 40000;
    for (int i = 0; i < n; ++i) {
        const double v = camera::shakeNoise(i % 7, i % 6, i * 0.0173);
        QVERIFY(v >= -1.0 && v <= 1.0);
        low = std::min(low, v);
        high = std::max(high, v);
        sum += v;
    }
    QVERIFY2(low < -0.6 && high > 0.6, "the shake hardly uses the amplitude asked for");
    QVERIFY(std::abs(sum / n) < 0.1); // around the rig, not to one side
    for (int i = 0; i < 1000; ++i) {
        const camera::ShakeOffset o = camera::shakeAt(on(), i * 0.041);
        for (const double v : {o.position.x, o.position.y, o.position.z})
            QVERIFY(std::abs(v) <= 25.0);
        for (const double v : {o.rotation.x, o.rotation.y, o.rotation.z})
            QVERIFY(std::abs(v) <= 1.25);
    }
    CameraShake still = on();
    still.amplitude = 0.0;
    QCOMPARE(camera::shakeAt(still, 1.3).position, Vec3());
    QVERIFY(camera::shakeAt(still, 1.3).rotation != Vec3());
}

void TestCameraShake::isSmoothAndAsFastAsAsked()
{
    // No jumps: a small step in time is a small step in value, also across
    // lattice points, and the slope has no kink.
    const double h = 1e-4;
    double kink = 0.0;
    for (double x = -3.0; x < 12.0; x += 0.0137) {
        const double a = camera::shakeNoise(3, 2, x - h), b = camera::shakeNoise(3, 2, x), c = camera::shakeNoise(3, 2, x + h);
        QVERIFY(std::abs(c - b) < 20.0 * h);
        kink = std::max(kink, std::abs((c - b) - (b - a)) / h);
    }
    QVERIFY(kink < 0.05);
    // Twice the frequency is the same motion in half the time.
    CameraShake slow = on(), fast = on();
    fast.frequency = 2.0 * slow.frequency;
    for (const double t : {0.0, 0.7, 3.3}) {
        const Vec3 d = camera::shakeAt(fast, t).position - camera::shakeAt(slow, 2.0 * t).position;
        QVERIFY(d.length() < 1e-9);
    }
}

void TestCameraShake::offIsExactlyTheRig()
{
    CameraRig rig;
    rig.mode = camera::RigMode::Orbit;
    rig.shake = on();
    camera::PathContext ctx;
    ctx.frame = kComp;
    ctx.frameDuration = 0.04;
    const camera::RigPose base = camera::rigPoseAt(rig, {}, 1.7, ctx);
    QVERIFY(camera::rigShownPoseAt(rig, {}, 1.7, ctx).position != base.position);
    rig.shake.enabled = false;
    const camera::RigPose shown = camera::rigShownPoseAt(rig, {}, 1.7, ctx);
    QCOMPARE(shown.position, base.position); // the same numbers, not nearly
    QCOMPARE(shown.rotation, base.rotation);
    QCOMPARE(shown.zoom, base.zoom);
}

void TestCameraShake::movesTheCameraInItsOwnSpace()
{
    // After Effects' axes: x right, y down, z away from the viewer, and the
    // offset turns with the camera.
    camera::RigPose pose;
    pose.position = {10.0, 20.0, 30.0};
    pose.rotation = Quat::fromAxisAngleDegrees({0.0, 1.0, 0.0}, 90.0);
    const CameraShake s = on();
    const camera::ShakeOffset o = camera::shakeAt(s, 0.9);
    const camera::RigPose shown = camera::shakenPose(pose, s, 0.9, kComp);
    const Vec3 local = pose.rotation.conjugated().rotate(shown.position - pose.position);
    QVERIFY((local - Vec3{o.position.x, -o.position.y, -o.position.z}).length() < 1e-9);
    // No more than the three turns together.
    const double turn = angleBetween(shown.rotation, pose.rotation);
    QVERIFY(turn > 0.0 && turn <= 1.25 * std::sqrt(3.0) + 1e-6);
    // Non-square pixels: x is in comp pixels.
    const camera::RigPose wide = camera::shakenPose(pose, s, 0.9, {720.0, 480.0, 0.9091});
    const Vec3 wideLocal = pose.rotation.conjugated().rotate(wide.position - pose.position);
    QVERIFY(std::abs(wideLocal.x - o.position.x * 0.9091) < 1e-9);
}

void TestCameraShake::rigKeysAreNotTouched()
{
    CameraRig rig;
    rig.mode = camera::RigMode::Orbit;
    anim::Keyframe a, b;
    b.time = 2.0;
    a.value = anim::Value::scalar(0.0);
    b.value = anim::Value::scalar(720.0);
    QCOMPARE(camera::setRigKeys(rig, u"azimuth", {a, b}), QString());
    const CameraRig before = rig;
    rig.shake = on();
    camera::PathContext ctx;
    ctx.frame = kComp;
    ctx.frameDuration = 0.04;
    for (int i = 0; i < 50; ++i)
        camera::rigShownPoseAt(rig, {}, i * 0.04, ctx);
    QCOMPARE(rig.animation, before.animation);
    rig.shake = {};
    QCOMPARE(rig, before);
}

void TestCameraShake::keptWithTheRig()
{
    camera::CameraSetup setup;
    CameraRig plain, shaken;
    plain.id = QStringLiteral("a");
    shaken.id = QStringLiteral("b");
    plain.name = shaken.name = QStringLiteral("Rig");
    shaken.shake = {true, 3.5, 42.0, 2.0, 77, camera::ShakeCommit::Wiggle};
    setup.rigs = {plain, shaken};
    const QJsonObject json = camera::cameraSetupToJson(setup);
    const camera::CameraSetupParse read = camera::cameraSetupFromJson(json);
    QVERIFY2(read.problems.isEmpty(), qPrintable(read.problems.join(u' ')));
    QCOMPARE(read.setup, setup);
}

void TestCameraShake::clampsBadValues()
{
    CameraShake s{true, qQNaN(), qInf(), -4.0, -9, camera::ShakeCommit::Bake};
    camera::clampShake(s);
    const CameraShake d;
    QCOMPARE(s.frequency, d.frequency);
    QCOMPARE(s.amplitude, d.amplitude);
    QCOMPARE(s.rotation, 0.0);
    QCOMPARE(s.seed, 0);
    QVERIFY(camera::shakeAt({true, qQNaN(), qQNaN(), qQNaN(), 0, camera::ShakeCommit::Bake}, qQNaN()).position.isFinite());
}

QTEST_APPLESS_MAIN(TestCameraShake)
#include "tst_camerashake.moc"
