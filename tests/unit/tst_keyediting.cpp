// Keyframe timing edits (animation/KeyEditing): Easy Ease, presets, copying
// an ease, and the Graph Editor's curves and handles. Curves are checked by
// sampling the keys with the AE-matched sampler (Animation/Sampling.h).

#include "Animation/KeyEditing.h"
#include "Animation/Sampling.h"

#include <QtTest/QtTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::anim;

namespace {

Keyframe key(double t, double v)
{
    Keyframe k;
    k.time = t;
    k.value = Value::scalar(v);
    k.inInterpolation = k.outInterpolation = Interpolation::Linear;
    return k;
}

Keyframe key3(double t, double x, double y, double z)
{
    Keyframe k;
    k.time = t;
    k.value = Value::vec3({x, y, z});
    k.inInterpolation = k.outInterpolation = Interpolation::Linear;
    return k;
}

double at(const QList<Keyframe> &keys, double t)
{
    return sampleKeyframes(keys, ChannelKind::Generic, 1, t).v[0];
}

double slope(const QList<Keyframe> &keys, double t)
{
    const double h = 1e-5;
    return (at(keys, t + h) - at(keys, t - h)) / (2 * h);
}

} // namespace

class TstKeyEditing : public QObject
{
    Q_OBJECT

private slots:
    void easyEaseFlattensTheCurveAtTheKey()
    {
        QList<Keyframe> keys{key(0, 0), key(1, 100), key(2, 0)};
        easyEase(keys[1], ChannelKind::Generic, 1, KeySide::Both);
        QCOMPARE(keys[1].inInterpolation, Interpolation::Bezier);
        QCOMPARE(keys[1].outInterpolation, Interpolation::Bezier);
        QCOMPARE(keys[1].inEase.size(), 1);
        QCOMPARE(keys[1].inEase[0].influence, kEasyEaseInfluence);
        QCOMPARE(keys[1].outEase[0].speed, 0.0);
        QVERIFY(std::abs(slope(keys, 1.0 - 1e-3)) < 1.0);
        QVERIFY(std::abs(slope(keys, 1.0 + 1e-3)) < 1.0);
        // Ease In changes the incoming side only.
        QList<Keyframe> in{key(0, 0), key(1, 100), key(2, 0)};
        easyEase(in[1], ChannelKind::Generic, 1, KeySide::In);
        QCOMPARE(in[1].inInterpolation, Interpolation::Bezier);
        QCOMPARE(in[1].outInterpolation, Interpolation::Linear);
        QVERIFY(std::abs(slope(in, 1.5) + 100.0) < 1e-6); // the out side stays linear
        // Ease Out on the first key.
        QList<Keyframe> out{key(0, 0), key(1, 100)};
        easyEase(out[0], ChannelKind::Generic, 1, KeySide::Out);
        QVERIFY(std::abs(slope(out, 1e-3)) < 2.0);
        // Spatial keys get one ease entry.
        Keyframe s = key3(0, 0, 0, 0);
        easyEase(s, ChannelKind::Spatial, 3, KeySide::Both);
        QCOMPARE(s.inEase.size(), 1);
        Keyframe g = key3(0, 0, 0, 0);
        easyEase(g, ChannelKind::Generic, 3, KeySide::Both);
        QCOMPARE(g.outEase.size(), 3);
    }

    void linearAndHold()
    {
        QList<Keyframe> keys{key(0, 0), key(1, 100), key(2, 0)};
        easyEase(keys[1], ChannelKind::Generic, 1, KeySide::Both);
        makeLinear(keys[1], KeySide::Both);
        QVERIFY(std::abs(at(keys, 0.5) - 50.0) < 1e-9);
        makeHold(keys[0], KeySide::Out);
        QCOMPARE(at(keys, 0.99), 0.0);
        QCOMPARE(at(keys, 1.0), 100.0);
    }

    void presets()
    {
        QVERIFY(easePreset(u"snappyPop"));
        QVERIFY(easePreset(u"smoothSettle"));
        QVERIFY(easePreset(u"overshoot"));
        QVERIFY(!easePreset(u"nope"));
        // Strong overshoot passes the value before landing on it.
        QList<Keyframe> keys{key(0, 0), key(1, 100)};
        QVERIFY(applyEaseShape(keys, 1, ChannelKind::Generic, 1, easePreset(u"overshoot")->shape, KeySide::Both)
                    .isEmpty());
        double peak = 0;
        for (double t = 0.5; t < 1.0; t += 0.01)
            peak = std::max(peak, at(keys, t));
        QVERIFY2(peak > 101.0, qPrintable(QString::number(peak)));
        QCOMPARE(at(keys, 1.0), 100.0);
        // Not on a path: its speed cannot be negative.
        QList<Keyframe> path{key3(0, 0, 0, 0), key3(1, 100, 0, 0)};
        QVERIFY(!applyEaseShape(path, 1, ChannelKind::Spatial, 3, easePreset(u"overshoot")->shape, KeySide::Both)
                     .isEmpty());
        QCOMPARE(path[1].inInterpolation, Interpolation::Linear); // unchanged
        // Snappy pop leaves fast: past half way in the first fifth.
        QList<Keyframe> pop{key(0, 0), key(1, 100)};
        applyEaseShape(pop, 0, ChannelKind::Generic, 1, easePreset(u"snappyPop")->shape, KeySide::Out);
        applyEaseShape(pop, 1, ChannelKind::Generic, 1, easePreset(u"snappyPop")->shape, KeySide::In);
        QVERIFY(at(pop, 0.2) > 30.0);
        QVERIFY(std::abs(slope(pop, 1.0 - 1e-3)) < 5.0);
    }

    void copyAnEaseToAnotherKey()
    {
        QList<Keyframe> a{key(0, 0), key(1, 100), key(3, 100)};
        applyEaseShape(a, 1, ChannelKind::Generic, 1,
                       EaseShape{Interpolation::Bezier, Interpolation::Bezier, 70, 0.5, 20, 0}, KeySide::Both);
        const EaseShape copied = easeShapeOf(a, 1, ChannelKind::Generic);
        QCOMPARE(copied.inInfluence, 70.0);
        QVERIFY(std::abs(copied.inSpeed - 0.5) < 1e-12);
        // Pasted on a key whose segment is twice as fast: twice the speed.
        QList<Keyframe> b{key(0, 0), key(1, 200), key(2, 0)};
        applyEaseShape(b, 1, ChannelKind::Generic, 1, copied, KeySide::Both);
        QCOMPARE(b[1].inEase[0].influence, 70.0);
        QVERIFY(std::abs(b[1].inEase[0].speed - 100.0) < 1e-9);
        QCOMPARE(easeShapeOf(b, 1, ChannelKind::Generic).inInfluence, 70.0);
    }

    void valueGraphHandles()
    {
        QList<Keyframe> keys{key(0, 0), key(2, 100)};
        easyEase(keys[1], ChannelKind::Generic, 1, KeySide::In);
        GraphHandle h = graphHandle(keys, 1, KeySide::In, ChannelKind::Generic, 1, 0, GraphMode::Value);
        QVERIFY(h.valid);
        QVERIFY(std::abs(h.point.t - (2.0 - 2.0 / 3.0)) < 1e-9);
        QCOMPARE(h.point.v, 100.0);
        // Dragged to half way back and 25 below: 50 % influence, speed 25.
        h = dragGraphHandle(keys, 1, KeySide::In, ChannelKind::Generic, 1, 0, GraphMode::Value, {1.0, 75.0},
                            HandleLock::None, false);
        QVERIFY(std::abs(h.influence - 50.0) < 1e-9);
        QVERIFY(std::abs(h.speed - 25.0) < 1e-9);
        QVERIFY(std::abs((at(keys, 2.0) - at(keys, 2.0 - 1e-6)) / 1e-6 - 25.0) < 0.1); // arriving
        // Shift: only the influence moves (horizontal lock).
        h = dragGraphHandle(keys, 1, KeySide::In, ChannelKind::Generic, 1, 0, GraphMode::Value, {1.6, -400.0},
                            HandleLock::Influence, false);
        QVERIFY(std::abs(h.influence - 20.0) < 1e-9);
        QVERIFY(std::abs(h.speed - 25.0) < 1e-9);
        // Influence stays within 0.1-100 %.
        h = dragGraphHandle(keys, 1, KeySide::In, ChannelKind::Generic, 1, 0, GraphMode::Value, {-5.0, 0.0},
                            HandleLock::Influence, false);
        QCOMPARE(h.influence, 100.0);
        // The first key's in side has no segment: no handle.
        QVERIFY(!graphHandle(keys, 0, KeySide::In, ChannelKind::Generic, 1, 0, GraphMode::Value).valid);
        // A smooth drag gives the other side the same speed.
        QList<Keyframe> three{key(0, 0), key(1, 50), key(2, 100)};
        dragGraphHandle(three, 1, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Value, {1.3, 50 + 0.3 * 80},
                        HandleLock::None, true);
        QCOMPARE(three[1].inInterpolation, Interpolation::Bezier);
        QVERIFY(std::abs(three[1].inEase[0].speed - three[1].outEase[0].speed) < 1e-9);
        QVERIFY(three[1].temporalContinuous);
    }

    void speedGraph()
    {
        QList<Keyframe> keys{key(0, 0), key(2, 100)};
        // Linear: the average speed throughout.
        const QList<GraphPoint> flat = graphCurve(keys, ChannelKind::Generic, 1, 0, GraphMode::Speed, 0, 2, 20);
        QCOMPARE(flat.size(), 21);
        QVERIFY(std::abs(flat[10].v - 50.0) < 1e-3);
        QCOMPARE(graphKeyPoint(keys, 0, ChannelKind::Generic, 1, 0, GraphMode::Speed).v, 50.0);
        easyEase(keys[0], ChannelKind::Generic, 1, KeySide::Out);
        QCOMPARE(graphKeyPoint(keys, 0, ChannelKind::Generic, 1, 0, GraphMode::Speed).v, 0.0);
        // Speed handles set the speed directly.
        GraphHandle h = dragGraphHandle(keys, 0, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Speed,
                                        {0.5, 30.0}, HandleLock::None, false);
        QVERIFY(std::abs(h.speed - 30.0) < 1e-9);
        QVERIFY(std::abs(h.influence - 25.0) < 1e-9);
        QVERIFY(std::abs((at(keys, 1e-6) - at(keys, 0.0)) / 1e-6 - 30.0) < 0.1); // leaving
        // A path's speed is along it, never negative, and edited in the Speed graph only.
        QList<Keyframe> path{key3(0, 0, 0, 0), key3(1, 300, 400, 0)};
        QVERIFY(!graphHandle(path, 0, KeySide::Out, ChannelKind::Spatial, 3, 0, GraphMode::Value).valid);
        QCOMPARE(graphKeyPoint(path, 0, ChannelKind::Spatial, 3, 0, GraphMode::Speed).v, 500.0);
        h = dragGraphHandle(path, 0, KeySide::Out, ChannelKind::Spatial, 3, 0, GraphMode::Speed, {0.3, -50.0},
                            HandleLock::None, false);
        QVERIFY(h.valid);
        QCOMPARE(h.speed, 0.0);
        const QList<GraphPoint> along = graphCurve(path, ChannelKind::Spatial, 3, 0, GraphMode::Speed, 0, 1, 10);
        QVERIFY(along[0].v < along[5].v);
    }

    void handlesSnapToZeroSpeed()
    {
        // Speed graph: within `snap` of the zero line the speed is exactly 0;
        // outside it, the drag is followed as it is.
        QList<Keyframe> keys{key(0, 0), key(2, 100)};
        GraphHandle h = dragGraphHandle(keys, 0, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Speed,
                                        {0.5, 2.5}, HandleLock::None, false, 3.0);
        QVERIFY(h.snapped);
        QCOMPARE(h.speed, 0.0);
        QCOMPARE(keys[0].outEase[0].speed, 0.0);
        QVERIFY(std::abs(h.influence - 25.0) < 1e-9); // the influence still follows
        h = dragGraphHandle(keys, 0, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Speed, {0.5, -2.0},
                            HandleLock::None, false, 3.0);
        QVERIFY(h.snapped);
        QCOMPARE(h.speed, 0.0);
        h = dragGraphHandle(keys, 0, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Speed, {0.5, 3.5},
                            HandleLock::None, false, 3.0);
        QVERIFY(!h.snapped);
        QVERIFY(std::abs(h.speed - 3.5) < 1e-9);
        // No snap distance: no snapping.
        h = dragGraphHandle(keys, 0, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Speed, {0.5, 0.5},
                            HandleLock::None, false);
        QVERIFY(!h.snapped);
        QVERIFY(std::abs(h.speed - 0.5) < 1e-9);
        // Horizontal lock (influence only) never changes the speed.
        h = dragGraphHandle(keys, 0, KeySide::Out, ChannelKind::Generic, 1, 0, GraphMode::Speed, {0.8, 0.0},
                            HandleLock::Influence, false, 3.0);
        QVERIFY(!h.snapped);
        QVERIFY(std::abs(h.speed - 0.5) < 1e-9);
        // Value graph: a handle near the key's value is flat (zero speed).
        QList<Keyframe> v{key(0, 0), key(2, 100)};
        h = dragGraphHandle(v, 1, KeySide::In, ChannelKind::Generic, 1, 0, GraphMode::Value, {1.0, 98.0},
                            HandleLock::None, false, 3.0);
        QVERIFY(h.snapped);
        QCOMPARE(v[1].inEase[0].speed, 0.0);
    }
};

QTEST_GUILESS_MAIN(TstKeyEditing)
#include "tst_keyediting.moc"
