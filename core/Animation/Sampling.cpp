#include "Animation/Sampling.h"

#include "Math/Euler.h"
#include "Math/Quat.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace spatialae::anim {

namespace {

using math::Vec3;

// AE's default influence: 1/6.
constexpr double kDefaultInfluence = 100.0 / 6.0;
// Host expression samples match a sample time within this many seconds.
constexpr double kHostSampleTolerance = 1e-9;

// --- Temporal Bezier --------------------------------------------------------
//
// A segment from (t0, v0) to (t1, v1) is a cubic Bezier in (time, value)
// with control points
//     (t0 + outInfluence * T, v0 + outSpeed * outInfluence * T)
//     (t1 - inInfluence * T,  v1 - inSpeed * inInfluence * T)
// (influence as a fraction, T = t1 - t0). The curve's time coordinate is
// monotonic for influences in [0, 1], so the parameter for a time is found by
// bisection. Measured to match AE exactly (1e-9) for eased, overshooting,
// equal-value, >100% total influence and mixed linear/Bezier segments.

double cubic(double p0, double p1, double p2, double p3, double u)
{
    const double a = 1.0 - u;
    return a * a * a * p0 + 3.0 * a * a * u * p1 + 3.0 * a * u * u * p2 + u * u * u * p3;
}

double easedValue(double t0, double v0, double t1, double v1, const TemporalEase &out, const TemporalEase &in,
                  double time)
{
    const double duration = t1 - t0;
    const double outInfluence = std::clamp(out.influence / 100.0, 0.0, 1.0);
    const double inInfluence = std::clamp(in.influence / 100.0, 0.0, 1.0);
    const double x1 = t0 + outInfluence * duration;
    const double y1 = v0 + out.speed * outInfluence * duration;
    const double x2 = t1 - inInfluence * duration;
    const double y2 = v1 - in.speed * inInfluence * duration;
    double lo = 0.0;
    double hi = 1.0;
    for (int i = 0; i < 64; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (cubic(t0, x1, x2, t1, mid) < time)
            lo = mid;
        else
            hi = mid;
    }
    return cubic(v0, y1, y2, v1, 0.5 * (lo + hi));
}

// The ease AE uses for one side of a segment. Linear sides use the segment's
// average speed (AE reports exactly that for linear sides, measured), so a
// linear side stays correct after values change.
TemporalEase sideEase(const QList<TemporalEase> &list, int index, Interpolation interpolation,
                      double averageSpeed)
{
    TemporalEase e{0.0, kDefaultInfluence};
    if (!list.isEmpty())
        e = list.at(std::min<qsizetype>(index, list.size() - 1));
    if (interpolation == Interpolation::Linear)
        e.speed = averageSpeed;
    return e;
}

// One segment of a scalar from v0 (at k0) to v1 (at k1) at `time`, using
// ease entry `easeIndex`.
double segmentProgress(const Keyframe &k0, const Keyframe &k1, int easeIndex, double v0, double v1, double time)
{
    const double duration = k1.time - k0.time;
    if (k0.outInterpolation == Interpolation::Linear && k1.inInterpolation == Interpolation::Linear)
        return v0 + (v1 - v0) * (time - k0.time) / duration;
    const double average = (v1 - v0) / duration;
    const TemporalEase out = sideEase(k0.outEase, easeIndex, k0.outInterpolation, average);
    const TemporalEase in = sideEase(k1.inEase, easeIndex, k1.inInterpolation, average);
    return easedValue(k0.time, v0, k1.time, v1, out, in, time);
}

// --- Spatial path ----------------------------------------------------------

struct Path
{
    Vec3 p0, p1, p2, p3;

    Vec3 at(double u) const
    {
        const double a = 1.0 - u;
        return p0 * (a * a * a) + p1 * (3.0 * a * a * u) + p2 * (3.0 * a * u * u) + p3 * (u * u * u);
    }
    double speed(double u) const
    {
        const double a = 1.0 - u;
        const Vec3 d = (p1 - p0) * (3.0 * a * a) + (p2 - p1) * (6.0 * a * u) + (p3 - p2) * (3.0 * u * u);
        return d.length();
    }
    // Arc length from u0 to u1 by 8-point Gauss-Legendre.
    double length(double u0, double u1) const
    {
        static constexpr std::array<double, 4> x{0.1834346424956498, 0.5255324099163290, 0.7966664774136267,
                                                 0.9602898564975363};
        static constexpr std::array<double, 4> w{0.3626837833783620, 0.3137066458778873, 0.2223810344533745,
                                                 0.1012285362903763};
        const double half = 0.5 * (u1 - u0);
        const double mid = 0.5 * (u0 + u1);
        double sum = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
            sum += w[i] * (speed(mid - half * x[i]) + speed(mid + half * x[i]));
        return sum * half;
    }
};

constexpr int kPathSegments = 64;

Path pathBetween(const Keyframe &k0, const Keyframe &k1)
{
    const Vec3 v0{k0.value.v[0], k0.value.v[1], k0.value.v[2]};
    const Vec3 v1{k1.value.v[0], k1.value.v[1], k1.value.v[2]};
    return {v0, v0 + k0.outTangent, v1 + k1.inTangent, v1};
}

struct PathTable
{
    std::array<double, kPathSegments + 1> cumulative{};
    double total() const { return cumulative.back(); }
};

PathTable buildTable(const Path &path)
{
    PathTable t;
    for (int i = 0; i < kPathSegments; ++i) {
        const double u0 = static_cast<double>(i) / kPathSegments;
        const double u1 = static_cast<double>(i + 1) / kPathSegments;
        t.cumulative[static_cast<size_t>(i + 1)] = t.cumulative[static_cast<size_t>(i)] + path.length(u0, u1);
    }
    return t;
}

// Point at arc length `distance` (clamped to the path).
Vec3 pointAtDistance(const Path &path, const PathTable &table, double distance)
{
    const double total = table.total();
    if (!(total > 0.0))
        return path.p0;
    distance = std::clamp(distance, 0.0, total);
    const auto it = std::upper_bound(table.cumulative.begin() + 1, table.cumulative.end(), distance);
    const int segment = std::min(static_cast<int>(it - table.cumulative.begin()) - 1, kPathSegments - 1);
    const double u0 = static_cast<double>(segment) / kPathSegments;
    const double target = distance - table.cumulative[static_cast<size_t>(segment)];
    double lo = u0;
    double hi = static_cast<double>(segment + 1) / kPathSegments;
    for (int i = 0; i < 52; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (path.length(u0, mid) < target)
            lo = mid;
        else
            hi = mid;
    }
    return path.at(0.5 * (lo + hi));
}

// --- Segments ----------------------------------------------------------------

Value sampleGenericSegment(const Keyframe &k0, const Keyframe &k1, int dimensions, double time)
{
    Value out;
    out.dimensions = dimensions;
    for (int d = 0; d < dimensions; ++d) {
        const auto i = static_cast<size_t>(d);
        out.v[i] = segmentProgress(k0, k1, d, k0.value.v[i], k1.value.v[i], time);
    }
    return out;
}

Value sampleSpatialSegment(const Keyframe &k0, const Keyframe &k1, int dimensions, double time)
{
    const Path path = pathBetween(k0, k1);
    const PathTable table = buildTable(path);
    // Temporal ease applies to the distance travelled along the path.
    const double distance = segmentProgress(k0, k1, 0, 0.0, table.total(), time);
    const Vec3 p = pointAtDistance(path, table, distance);
    Value out;
    out.dimensions = dimensions;
    out.v = {p.x, p.y, dimensions > 2 ? p.z : 0.0, 0.0};
    return out;
}

Value sampleOrientationSegment(const Keyframe &k0, const Keyframe &k1, double time, bool *unverified)
{
    const math::Quat q0 =
        math::quatFromEulerDegrees({k0.value.v[0], k0.value.v[1], k0.value.v[2]}, math::EulerOrder::XYZ);
    math::Quat q1 =
        math::quatFromEulerDegrees({k1.value.v[0], k1.value.v[1], k1.value.v[2]}, math::EulerOrder::XYZ);
    // Shortest path (measured: 350 -> 10 degrees turns through 0).
    double dot = q0.w * q1.w + q0.x * q1.x + q0.y * q1.y + q0.z * q1.z;
    if (dot < 0.0) {
        q1 = {-q1.w, -q1.x, -q1.y, -q1.z};
        dot = -dot;
    }
    const double duration = k1.time - k0.time;
    double f = (time - k0.time) / duration;
    if (k0.outInterpolation != Interpolation::Linear || k1.inInterpolation != Interpolation::Linear) {
        // AE's Orientation ease units were not measured: progress stays
        // linear and the result is flagged.
        if (unverified)
            *unverified = true;
    }
    math::Quat q;
    if (dot > 0.9999999) {
        q = math::Quat{q0.w + (q1.w - q0.w) * f, q0.x + (q1.x - q0.x) * f, q0.y + (q1.y - q0.y) * f,
                       q0.z + (q1.z - q0.z) * f}
                .normalized();
    } else {
        const double theta = std::acos(std::clamp(dot, -1.0, 1.0));
        const double s0 = std::sin((1.0 - f) * theta) / std::sin(theta);
        const double s1 = std::sin(f * theta) / std::sin(theta);
        q = math::Quat{s0 * q0.w + s1 * q1.w, s0 * q0.x + s1 * q1.x, s0 * q0.y + s1 * q1.y, s0 * q0.z + s1 * q1.z}
                .normalized();
    }
    // AE reports Orientation in [0, 360).
    const Vec3 reference{k0.value.v[0], k0.value.v[1], k0.value.v[2]};
    const Vec3 e = math::wrapDegrees360(math::eulerDegreesFromQuat(q, math::EulerOrder::XYZ, reference));
    Value out;
    out.dimensions = 3;
    out.v = {e.x, e.y, e.z, 0.0};
    return out;
}

Value zeroValue(int dimensions)
{
    Value v;
    v.dimensions = std::clamp(dimensions, 1, kMaxDimensions);
    return v;
}

} // namespace

double spatialPathLength(const Keyframe &from, const Keyframe &to)
{
    return buildTable(pathBetween(from, to)).total();
}

Value sampleKeyframes(const QList<Keyframe> &keys, ChannelKind kind, int dimensions, double time,
                      bool *unverified)
{
    if (keys.isEmpty())
        return zeroValue(dimensions);
    if (!(time > keys.first().time))
        return keys.first().value;
    if (!(time < keys.last().time))
        return keys.last().value;
    // First key with key.time > time; the segment starts one before it.
    const auto next = std::upper_bound(keys.begin(), keys.end(), time,
                                       [](double t, const Keyframe &k) { return t < k.time; });
    const Keyframe &k1 = *next;
    const Keyframe &k0 = *(next - 1);
    if (k0.outInterpolation == Interpolation::Hold)
        return k0.value;
    // Measured: Hold only on the incoming side of the next key makes AE show
    // that key's value right after the segment starts.
    if (k1.inInterpolation == Interpolation::Hold)
        return time > k0.time ? k1.value : k0.value;
    switch (kind) {
    case ChannelKind::Spatial:
        return sampleSpatialSegment(k0, k1, dimensions, time);
    case ChannelKind::Orientation:
        return sampleOrientationSegment(k0, k1, time, unverified);
    case ChannelKind::Generic:
        break;
    }
    return sampleGenericSegment(k0, k1, dimensions, time);
}

Sample sampleChannel(const Channel &channel, double time)
{
    Sample s;
    const int dimensions = std::clamp(channel.dimensions, 1, kMaxDimensions);
    if (channel.separated) {
        s.value = zeroValue(dimensions);
        bool anyKeys = false;
        bool missing = false;
        for (int d = 0; d < dimensions; ++d) {
            const auto i = static_cast<size_t>(d);
            const QList<Keyframe> *track =
                d < channel.separatedKeyframes.size() ? &channel.separatedKeyframes.at(d) : nullptr;
            if (track && !track->isEmpty()) {
                s.value.v[i] = sampleKeyframes(*track, ChannelKind::Generic, 1, time).v[0];
                anyKeys = true;
            } else if (channel.staticValue) {
                s.value.v[i] = channel.staticValue->v[i];
            } else {
                missing = true;
            }
        }
        s.source = anyKeys ? SampleSource::Keyframes : (missing ? SampleSource::NoValue : SampleSource::Static);
    } else if (!channel.keyframes.isEmpty()) {
        s.value = sampleKeyframes(channel.keyframes, channel.kind, dimensions, time, &s.unverified);
        s.source = SampleSource::Keyframes;
    } else if (channel.staticValue) {
        s.value = *channel.staticValue;
        s.source = SampleSource::Static;
    } else {
        s.value = zeroValue(dimensions);
        s.source = SampleSource::NoValue;
    }

    if (channel.expression.isActive()) {
        const QList<ExpressionSample> &cache = channel.expression.hostSamples;
        const auto it = std::lower_bound(cache.begin(), cache.end(), time - kHostSampleTolerance,
                                         [](const ExpressionSample &e, double t) { return e.time < t; });
        if (it != cache.end() && std::abs(it->time - time) <= kHostSampleTolerance) {
            s.value = it->value;
            s.source = SampleSource::HostExpressionSample;
        } else {
            s.expressionNotEvaluated = true;
        }
    }
    return s;
}

} // namespace spatialae::anim
