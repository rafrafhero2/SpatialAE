#include "Animation/KeyEditing.h"

#include "Animation/Sampling.h"
#include "Math/Euler.h"
#include "Math/Quat.h"

#include <algorithm>
#include <cmath>

namespace spatialae::anim {

namespace {

constexpr double kMinInfluence = 0.1;

bool sideIn(KeySide s) { return s == KeySide::Both || s == KeySide::In; }
bool sideOut(KeySide s) { return s == KeySide::Both || s == KeySide::Out; }

math::Vec3 vec(const Value &v)
{
    return {v.v[0], v.v[1], v.v[2]};
}

// Ease lists sized for the channel, filling missing entries with what AE
// uses there (the segment's average speed on linear sides).
void ensureEases(QList<Keyframe> &keys, int index, ChannelKind kind, int dimensions)
{
    Keyframe &k = keys[index];
    const int n = easeCount(kind, dimensions);
    const auto fill = [&](QList<TemporalEase> &list, Interpolation interp, int segment) {
        while (list.size() > n)
            list.removeLast();
        for (int d = static_cast<int>(list.size()); d < n; ++d) {
            TemporalEase e{0.0, 100.0 / 6.0};
            if (segment >= 0 && segment + 1 < keys.size())
                e.speed = averageSpeed(keys, segment, kind, d);
            list.append(e);
        }
        if (interp == Interpolation::Linear && segment >= 0 && segment + 1 < keys.size())
            for (int d = 0; d < n; ++d)
                list[d].speed = averageSpeed(keys, segment, kind, d);
    };
    fill(k.inEase, k.inInterpolation, index - 1);
    fill(k.outEase, k.outInterpolation, index);
}

// The shortest turn between two XYZ orientations, in degrees.
double turnDegrees(const math::Vec3 &a, const math::Vec3 &b)
{
    const math::Quat qa = math::quatFromEulerDegrees(a, math::EulerOrder::XYZ);
    const math::Quat qb = math::quatFromEulerDegrees(b, math::EulerOrder::XYZ);
    const double dot = std::abs(qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z);
    return 2.0 * std::acos(std::clamp(dot, 0.0, 1.0)) * 180.0 / 3.14159265358979323846;
}

double scalarAt(const QList<Keyframe> &keys, ChannelKind kind, int dimensions, int dimension, double t)
{
    const Value v = sampleKeyframes(keys, kind, dimensions, t);
    return v.v[std::clamp(dimension, 0, kMaxDimensions - 1)];
}

double pathSpeedAt(const QList<Keyframe> &keys, ChannelKind kind, int dimensions, double t, double h)
{
    const Value a = sampleKeyframes(keys, kind, dimensions, t - h);
    const Value b = sampleKeyframes(keys, kind, dimensions, t + h);
    if (kind == ChannelKind::Orientation) {
        return turnDegrees(vec(a), vec(b)) / (2.0 * h);
    }
    return (vec(b) - vec(a)).length() / (2.0 * h);
}

// The segment's duration on the handle's side, and the key value (or 0).
double segmentDuration(const QList<Keyframe> &keys, int index, KeySide side)
{
    if (side == KeySide::Out)
        return index + 1 < keys.size() ? keys[index + 1].time - keys[index].time : 0.0;
    return index > 0 ? keys[index].time - keys[index - 1].time : 0.0;
}

} // namespace

QList<Keyframe> affineKeys(const QList<Keyframe> &keys, double a, double b)
{
    QList<Keyframe> out = keys;
    for (Keyframe &k : out) {
        for (int d = 0; d < k.value.dimensions; ++d)
            k.value.v[d] = a * k.value.v[d] + b;
        for (TemporalEase &e : k.inEase)
            e.speed *= a;
        for (TemporalEase &e : k.outEase)
            e.speed *= a;
        k.inTangent = k.inTangent * a;
        k.outTangent = k.outTangent * a;
    }
    return out;
}

int easeCount(ChannelKind kind, int dimensions)
{
    return kind == ChannelKind::Generic ? std::max(1, dimensions) : 1;
}

double averageSpeed(const QList<Keyframe> &keys, int index, ChannelKind kind, int dimension)
{
    if (index < 0 || index + 1 >= keys.size())
        return 0.0;
    const Keyframe &a = keys[index];
    const Keyframe &b = keys[index + 1];
    const double dt = b.time - a.time;
    if (!(dt > 0.0))
        return 0.0;
    switch (kind) {
    case ChannelKind::Generic: {
        const int d = std::clamp(dimension, 0, kMaxDimensions - 1);
        return (b.value.v[d] - a.value.v[d]) / dt;
    }
    case ChannelKind::Spatial:
        return spatialPathLength(a, b) / dt;
    case ChannelKind::Orientation:
        return turnDegrees(vec(a.value), vec(b.value)) / dt;
    }
    return 0.0;
}

void easyEase(Keyframe &key, ChannelKind kind, int dimensions, KeySide side)
{
    const int n = easeCount(kind, dimensions);
    const QList<TemporalEase> eased(n, TemporalEase{0.0, kEasyEaseInfluence});
    if (sideIn(side)) {
        key.inInterpolation = Interpolation::Bezier;
        key.inEase = eased;
    }
    if (sideOut(side)) {
        key.outInterpolation = Interpolation::Bezier;
        key.outEase = eased;
    }
    if (key.inEase.size() != key.outEase.size()) { // AE keeps both sides' lists
        if (key.inEase.isEmpty())
            key.inEase = QList<TemporalEase>(n, TemporalEase{});
        if (key.outEase.isEmpty())
            key.outEase = QList<TemporalEase>(n, TemporalEase{});
    }
    key.temporalAutoBezier = false;
    key.temporalContinuous = side == KeySide::Both;
}

void makeLinear(Keyframe &key, KeySide side)
{
    if (sideIn(side))
        key.inInterpolation = Interpolation::Linear;
    if (sideOut(side))
        key.outInterpolation = Interpolation::Linear;
    key.temporalAutoBezier = false;
    key.temporalContinuous = false;
}

void makeHold(Keyframe &key, KeySide side)
{
    if (sideOut(side))
        key.outInterpolation = Interpolation::Hold;
    if (sideIn(side))
        key.inInterpolation = Interpolation::Hold;
    key.temporalAutoBezier = false;
    key.temporalContinuous = false;
}

const QList<EasePreset> &easePresets()
{
    static const QList<EasePreset> presets = [] {
        QList<EasePreset> p;
        const auto add = [&](const char *id, const char *name, KeySide side, EaseShape shape) {
            p.append({QLatin1String(id), QLatin1String(name), side, shape});
        };
        EaseShape linear;
        linear.in = linear.out = Interpolation::Linear;
        add("linear", "Linear", KeySide::Both, linear);
        add("easyEase", "Easy Ease", KeySide::Both, EaseShape{});
        add("easeIn", "Ease In", KeySide::In, EaseShape{});
        add("easeOut", "Ease Out", KeySide::Out, EaseShape{});
        EaseShape hold;
        hold.out = Interpolation::Hold;
        add("hold", "Hold", KeySide::Out, hold);
        // Curated: speeds as multiples of the segment's average speed.
        // Snappy pop: leaves fast, lands softly.
        add("snappyPop", "Snappy Pop", KeySide::Both, EaseShape{Interpolation::Bezier, Interpolation::Bezier,
                                                                85.0, 0.0, 15.0, 2.5});
        // Smooth settle: starts gently and glides to a long, soft stop.
        add("smoothSettle", "Smooth Settle", KeySide::Both, EaseShape{Interpolation::Bezier, Interpolation::Bezier,
                                                                      90.0, 0.0, 40.0, 0.0});
        // Strong overshoot: arrives past the value and comes back (values,
        // not paths: refused on spatial and orientation channels).
        add("overshoot", "Strong Overshoot", KeySide::Both,
            EaseShape{Interpolation::Bezier, Interpolation::Bezier, 55.0, -1.2, 30.0, 0.0});
        return p;
    }();
    return presets;
}

const EasePreset *easePreset(QStringView id)
{
    for (const EasePreset &p : easePresets())
        if (p.id == id)
            return &p;
    return nullptr;
}

EaseShape easeShapeOf(const QList<Keyframe> &keys, int index, ChannelKind kind)
{
    EaseShape s;
    if (index < 0 || index >= keys.size())
        return s;
    const Keyframe &k = keys[index];
    s.in = k.inInterpolation;
    s.out = k.outInterpolation;
    const double inAverage = averageSpeed(keys, index - 1, kind, 0);
    const double outAverage = averageSpeed(keys, index, kind, 0);
    const auto factor = [](double speed, double average) {
        return std::abs(average) > 1e-12 ? speed / average : 0.0;
    };
    if (!k.inEase.isEmpty()) {
        s.inInfluence = k.inEase.front().influence;
        s.inSpeed = factor(k.inEase.front().speed, inAverage);
    }
    if (!k.outEase.isEmpty()) {
        s.outInfluence = k.outEase.front().influence;
        s.outSpeed = factor(k.outEase.front().speed, outAverage);
    }
    if (s.in == Interpolation::Linear)
        s.inSpeed = 1.0;
    if (s.out == Interpolation::Linear)
        s.outSpeed = 1.0;
    return s;
}

QString applyEaseShape(QList<Keyframe> &keys, int index, ChannelKind kind, int dimensions, const EaseShape &shape,
                       KeySide side)
{
    if (index < 0 || index >= keys.size())
        return QStringLiteral("no such keyframe");
    if (kind != ChannelKind::Generic
        && ((sideIn(side) && shape.in == Interpolation::Bezier && shape.inSpeed < 0.0)
            || (sideOut(side) && shape.out == Interpolation::Bezier && shape.outSpeed < 0.0)))
        return QStringLiteral("an overshoot needs a value curve: a path's speed cannot be negative");
    ensureEases(keys, index, kind, dimensions);
    Keyframe &k = keys[index];
    const int n = easeCount(kind, dimensions);
    const auto apply = [&](QList<TemporalEase> &list, Interpolation &interp, Interpolation want, double influence,
                           double speedFactor, int segment) {
        interp = want;
        if (want != Interpolation::Bezier)
            return;
        for (int d = 0; d < n; ++d)
            list[d] = {speedFactor * averageSpeed(keys, segment, kind, d),
                       std::clamp(influence, kMinInfluence, 100.0)};
    };
    if (sideIn(side))
        apply(k.inEase, k.inInterpolation, shape.in, shape.inInfluence, shape.inSpeed, index - 1);
    if (sideOut(side)) {
        apply(k.outEase, k.outInterpolation, shape.out, shape.outInfluence, shape.outSpeed, index);
        if (shape.out == Interpolation::Hold && side == KeySide::Out)
            k.outInterpolation = Interpolation::Hold;
    }
    k.temporalAutoBezier = false;
    k.temporalContinuous = false;
    return {};
}

// --- Graph ---------------------------------------------------------------------------

QList<GraphPoint> graphCurve(const QList<Keyframe> &keys, ChannelKind kind, int dimensions, int dimension,
                             GraphMode mode, double t0, double t1, int samples)
{
    QList<GraphPoint> out;
    if (keys.isEmpty() || !(t1 > t0) || samples < 2)
        return out;
    out.reserve(samples + 1);
    const double step = (t1 - t0) / samples;
    const double h = std::max(step * 0.25, 1e-5);
    for (int i = 0; i <= samples; ++i) {
        const double t = t0 + step * i;
        double v = 0.0;
        if (mode == GraphMode::Value) {
            v = scalarAt(keys, kind, dimensions, dimension, t);
        } else if (kind == ChannelKind::Generic) {
            v = (scalarAt(keys, kind, dimensions, dimension, t + h) - scalarAt(keys, kind, dimensions, dimension, t - h))
                / (2.0 * h);
        } else {
            v = pathSpeedAt(keys, kind, dimensions, t, h);
        }
        out.append({t, v});
    }
    return out;
}

GraphPoint graphKeyPoint(const QList<Keyframe> &keys, int index, ChannelKind kind, int dimensions, int dimension,
                         GraphMode mode)
{
    Q_UNUSED(dimensions);
    if (index < 0 || index >= keys.size())
        return {};
    const Keyframe &k = keys[index];
    if (mode == GraphMode::Value)
        return {k.time, k.value.v[std::clamp(dimension, 0, kMaxDimensions - 1)]};
    // Speed: the outgoing side's speed (the incoming one at the last key).
    const bool last = index + 1 >= keys.size();
    const Interpolation interp = last ? k.inInterpolation : k.outInterpolation;
    const QList<TemporalEase> &list = last ? k.inEase : k.outEase;
    const int segment = last ? index - 1 : index;
    const int d = kind == ChannelKind::Generic ? dimension : 0;
    double speed = averageSpeed(keys, segment, kind, d);
    if (interp == Interpolation::Hold)
        speed = 0.0;
    else if (interp == Interpolation::Bezier && !list.isEmpty())
        speed = list.at(std::min<qsizetype>(d, list.size() - 1)).speed;
    if (kind != ChannelKind::Generic)
        speed = std::abs(speed);
    return {k.time, speed};
}

GraphHandle graphHandle(const QList<Keyframe> &keys, int index, KeySide side, ChannelKind kind, int dimensions,
                        int dimension, GraphMode mode)
{
    Q_UNUSED(dimensions);
    GraphHandle h;
    if (index < 0 || index >= keys.size() || side == KeySide::Both)
        return h;
    const double dt = segmentDuration(keys, index, side);
    if (!(dt > 0.0))
        return h;
    // Spatial eases are speeds along the path: the Speed graph edits them.
    // Orientation eases were not measured in AE (Sampling.cpp): not edited.
    if ((mode == GraphMode::Value && kind != ChannelKind::Generic) || kind == ChannelKind::Orientation)
        return h;
    const Keyframe &k = keys[index];
    const Interpolation interp = side == KeySide::In ? k.inInterpolation : k.outInterpolation;
    if (interp == Interpolation::Hold)
        return h;
    // A hold into this key leaves no curve on its in side.
    if (side == KeySide::In && keys[index - 1].outInterpolation == Interpolation::Hold)
        return h;
    const QList<TemporalEase> &list = side == KeySide::In ? k.inEase : k.outEase;
    const int d = kind == ChannelKind::Generic ? std::clamp(dimension, 0, kMaxDimensions - 1) : 0;
    const int segment = side == KeySide::In ? index - 1 : index;
    TemporalEase e{averageSpeed(keys, segment, kind, d), 100.0 / 6.0};
    if (!list.isEmpty())
        e = list.at(std::min<qsizetype>(d, list.size() - 1));
    if (interp == Interpolation::Linear)
        e.speed = averageSpeed(keys, segment, kind, d);
    const double sign = side == KeySide::In ? -1.0 : 1.0;
    const double reach = e.influence / 100.0 * dt;
    h.valid = true;
    h.influence = e.influence;
    h.speed = e.speed;
    h.point.t = k.time + sign * reach;
    h.point.v = mode == GraphMode::Value ? k.value.v[d] + sign * e.speed * reach
                                         : (kind == ChannelKind::Generic ? e.speed : std::abs(e.speed));
    return h;
}

GraphHandle dragGraphHandle(QList<Keyframe> &keys, int index, KeySide side, ChannelKind kind, int dimensions,
                            int dimension, GraphMode mode, GraphPoint to, HandleLock lock, bool smooth,
                            double snap)
{
    const GraphHandle before = graphHandle(keys, index, side, kind, dimensions, dimension, mode);
    if (!before.valid)
        return before;
    const double dt = segmentDuration(keys, index, side);
    const double sign = side == KeySide::In ? -1.0 : 1.0;
    Keyframe &k0 = keys[index];
    const int d = kind == ChannelKind::Generic ? std::clamp(dimension, 0, kMaxDimensions - 1) : 0;

    double influence = before.influence;
    if (lock != HandleLock::Speed)
        influence = std::clamp(sign * (to.t - k0.time) / dt * 100.0, kMinInfluence, 100.0);
    double speed = before.speed;
    if (lock != HandleLock::Influence) {
        if (mode == GraphMode::Speed) {
            speed = to.v;
        } else {
            const double reach = influence / 100.0 * dt;
            speed = reach > 0.0 ? sign * (to.v - k0.value.v[d]) / reach : before.speed;
        }
        if (kind != ChannelKind::Generic)
            speed = std::max(0.0, speed);
    }
    bool snapped = false;
    if (lock != HandleLock::Influence && snap > 0.0 && std::isfinite(snap)) {
        const double offZero = mode == GraphMode::Speed ? to.v : to.v - k0.value.v[d];
        if (std::abs(offZero) <= snap) {
            speed = 0.0;
            snapped = true;
        }
    }
    if (!std::isfinite(speed) || !std::isfinite(influence))
        return before;

    ensureEases(keys, index, kind, dimensions);
    Keyframe &k = keys[index];
    QList<TemporalEase> &list = side == KeySide::In ? k.inEase : k.outEase;
    (side == KeySide::In ? k.inInterpolation : k.outInterpolation) = Interpolation::Bezier;
    list[d] = {speed, influence};
    k.temporalAutoBezier = false;
    if (smooth) {
        const bool otherHasSegment = side == KeySide::In ? index + 1 < keys.size() : index > 0;
        QList<TemporalEase> &other = side == KeySide::In ? k.outEase : k.inEase;
        Interpolation &otherInterp = side == KeySide::In ? k.outInterpolation : k.inInterpolation;
        if (otherHasSegment && otherInterp != Interpolation::Hold) {
            otherInterp = Interpolation::Bezier;
            other[d].speed = speed;
        }
        k.temporalContinuous = true;
    } else {
        k.temporalContinuous = false;
    }
    GraphHandle after = graphHandle(keys, index, side, kind, dimensions, dimension, mode);
    after.snapped = snapped;
    return after;
}

} // namespace spatialae::anim
