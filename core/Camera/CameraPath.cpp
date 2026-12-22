#include "Camera/CameraPath.h"

#include "Animation/Sampling.h"

#include <QtCore/QJsonArray>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spatialae::camera {

using anim::Keyframe;
using anim::TemporalEase;
using math::Vec3;

namespace {

constexpr double kDefaultInfluence = 16.666667; // AE's default
constexpr double kCruiseInfluence = 33.333333;  // interior keys
constexpr Vec3 kUp{0.0, -1.0, 0.0};             // AE comp space: +Y is down

double clampEase(double percent)
{
    return std::clamp(std::isfinite(percent) ? percent : 0.0, 0.0, 90.0);
}

// Position keys with values and resolved tangents (no times or eases yet).
QList<Keyframe> spatialKeys(const QList<Vec3> &points, const QList<std::pair<Vec3, Vec3>> &tangents,
                            const QList<bool> &smooth)
{
    QList<Keyframe> keys;
    keys.reserve(points.size());
    for (qsizetype i = 0; i < points.size(); ++i) {
        Keyframe k;
        k.value = anim::Value::vec3(points[i]);
        k.inTangent = tangents[i].first;
        k.outTangent = tangents[i].second;
        k.inInterpolation = k.outInterpolation = anim::Interpolation::Bezier;
        k.spatialContinuous = smooth.value(i, true);
        keys.append(std::move(k));
    }
    return keys;
}

QList<double> segmentLengths(const QList<Keyframe> &keys)
{
    QList<double> lengths;
    for (qsizetype i = 0; i + 1 < keys.size(); ++i)
        lengths.append(anim::spatialPathLength(keys[i], keys[i + 1]));
    return lengths;
}

// Auto tangents through `points` (zero at the ends).
std::pair<Vec3, Vec3> autoTangents(const QList<Vec3> &points, qsizetype i)
{
    if (i <= 0 || i + 1 >= points.size())
        return {};
    const Vec3 dir = (points[i + 1] - points[i - 1]).normalized();
    const double before = (points[i] - points[i - 1]).length();
    const double after = (points[i + 1] - points[i]).length();
    return {dir * (-before / 3.0), dir * (after / 3.0)};
}

// Ends: speed 0 when eased, else the adjacent segment's speed; `influence`
// on the used side, AE's 0 on the unused one.
void setEndEases(QList<Keyframe> &keys, double firstSpeed, double lastSpeed, const CameraPath &path)
{
    if (keys.isEmpty())
        return;
    const double out = clampEase(path.easeOut), in = clampEase(path.easeIn);
    keys.front().inEase = {TemporalEase{0.0, 0.0}};
    keys.front().outEase = {TemporalEase{out > 0.0 ? 0.0 : firstSpeed, out > 0.0 ? out : kDefaultInfluence}};
    keys.back().inEase = {TemporalEase{in > 0.0 ? 0.0 : lastSpeed, in > 0.0 ? in : kDefaultInfluence}};
    keys.back().outEase = {TemporalEase{0.0, 0.0}};
    if (keys.size() == 1)
        keys.front().inEase = keys.front().outEase = {TemporalEase{0.0, kDefaultInfluence}};
}

// The speed through interior key `i` from the change over each segment
// (`delta`: arc length, or value change) and the keys' times.
// Manual timing: a smooth speed (finite difference). Constant speed: the
// segments' cruise speed; an eased end segment cruises at
// delta / (T (1 - influence)) (see pathPointTimes()).
double interiorSpeed(const QList<Keyframe> &keys, const QList<double> &delta, qsizetype i, const CameraPath &path)
{
    const auto dt = [&](qsizetype j) { return keys[j + 1].time - keys[j].time; };
    if (path.timing == PathTiming::Manual) {
        const double t = dt(i - 1) + dt(i);
        return t > 0.0 ? (delta[i - 1] + delta[i]) / t : 0.0;
    }
    const qsizetype last = delta.size() - 1;
    const auto cruise = [&](qsizetype j) {
        double t = dt(j);
        if (j == 0)
            t *= 1.0 - clampEase(path.easeOut) / 100.0;
        if (j == last)
            t *= 1.0 - clampEase(path.easeIn) / 100.0;
        return t > 0.0 ? delta[j] / t : 0.0;
    };
    return (cruise(i - 1) + cruise(i)) / 2.0;
}

// Eases of a spatial channel from its keys' times.
void easeSpatial(QList<Keyframe> &keys, const CameraPath &path)
{
    const QList<double> len = segmentLengths(keys);
    const auto segSpeed = [&](qsizetype j) {
        const double dt = keys[j + 1].time - keys[j].time;
        return dt > 0.0 ? len[j] / dt : 0.0;
    };
    for (qsizetype i = 1; i + 1 < keys.size(); ++i) {
        const double s = interiorSpeed(keys, len, i, path);
        keys[i].inEase = keys[i].outEase = {TemporalEase{s, kCruiseInfluence}};
        keys[i].temporalContinuous = true;
    }
    if (keys.size() >= 2)
        setEndEases(keys, segSpeed(0), segSpeed(keys.size() - 2), path);
    else
        setEndEases(keys, 0.0, 0.0, path);
}

QList<Keyframe> genericKeys(const QList<double> &times, const QList<double> &values, const CameraPath &path)
{
    QList<Keyframe> keys;
    for (qsizetype i = 0; i < times.size(); ++i) {
        Keyframe k;
        k.time = times[i];
        k.value = anim::Value::scalar(values[i]);
        k.inInterpolation = k.outInterpolation = anim::Interpolation::Bezier;
        keys.append(std::move(k));
    }
    const auto slope = [&](qsizetype a, qsizetype b) {
        const double dt = times[b] - times[a];
        return dt > 0.0 ? (values[b] - values[a]) / dt : 0.0;
    };
    QList<double> delta;
    for (qsizetype i = 0; i + 1 < values.size(); ++i)
        delta.append(values[i + 1] - values[i]);
    for (qsizetype i = 1; i + 1 < keys.size(); ++i) {
        keys[i].inEase = keys[i].outEase = {TemporalEase{interiorSpeed(keys, delta, i, path), kCruiseInfluence}};
        keys[i].temporalContinuous = true;
    }
    if (keys.size() >= 2)
        setEndEases(keys, slope(0, 1), slope(keys.size() - 2, keys.size() - 1), path);
    else
        setEndEases(keys, 0.0, 0.0, path);
    return keys;
}

double snap(double t, double frame)
{
    return frame > 0.0 ? std::round(t / frame) * frame : t;
}

QList<Vec3> positionsOf(const CameraPath &path)
{
    QList<Vec3> p;
    for (const PathPoint &pt : path.points)
        p.append(pt.position);
    return p;
}

QList<Keyframe> positionKeysOf(const CameraPath &path)
{
    QList<std::pair<Vec3, Vec3>> tangents;
    QList<bool> smooth;
    for (int i = 0; i < path.points.size(); ++i) {
        tangents.append(resolvedTangents(path, i));
        // AE's "continuous" spatial flag only where the handles are in line.
        const auto [in, out] = tangents.back();
        const bool inLine = in.length() < 1e-9 || out.length() < 1e-9
                            || in.normalized().dot(out.normalized()) < -1.0 + 1e-6;
        smooth.append(path.points[i].tangents == PathTangents::Auto
                      || (path.points[i].tangents == PathTangents::Manual && inLine));
    }
    return spatialKeys(positionsOf(path), tangents, smooth);
}

Vec3 cubic(const Vec3 &p0, const Vec3 &p1, const Vec3 &p2, const Vec3 &p3, double u)
{
    const double v = 1.0 - u;
    return p0 * (v * v * v) + p1 * (3.0 * v * v * u) + p2 * (3.0 * v * u * u) + p3 * (u * u * u);
}

QJsonArray vec(const Vec3 &v)
{
    return {v.x, v.y, v.z};
}

std::optional<Vec3> readVec(const QJsonValue &value, const Vec3 &fallback)
{
    if (value.isUndefined())
        return fallback;
    const QJsonArray a = value.toArray();
    if (a.size() != 3)
        return std::nullopt;
    const Vec3 v{a[0].toDouble(qQNaN()), a[1].toDouble(qQNaN()), a[2].toDouble(qQNaN())};
    return v.isFinite() ? std::optional<Vec3>(v) : std::nullopt;
}

double readNumber(const QJsonObject &o, const char *key, double fallback)
{
    const double v = o.value(QLatin1String(key)).toDouble(fallback);
    return std::isfinite(v) ? v : fallback;
}

} // namespace

double CameraPath::end() const
{
    if (timing == PathTiming::Manual && !points.isEmpty())
        return start + points.back().time;
    return start + duration;
}

std::pair<Vec3, Vec3> resolvedTangents(const CameraPath &path, int index)
{
    if (index < 0 || index >= path.points.size())
        return {};
    const PathPoint &p = path.points[index];
    std::pair<Vec3, Vec3> t;
    switch (p.tangents) {
    case PathTangents::Manual:
        t = {p.inTangent, p.outTangent};
        break;
    case PathTangents::Corner:
        t = {};
        break;
    case PathTangents::Auto:
        t = autoTangents(positionsOf(path), index);
        break;
    }
    // The first key's in and the last key's out are not part of the path.
    if (index == 0)
        t.first = {};
    if (index == path.points.size() - 1)
        t.second = {};
    return t;
}

QList<double> pathPointTimes(const CameraPath &path, double frameDuration)
{
    const qsizetype n = path.points.size();
    QList<double> times;
    if (n == 0)
        return times;
    const double minStep = frameDuration > 0.0 ? frameDuration : 1e-3;
    const double start = snap(path.start, frameDuration);
    QList<double> rel; // seconds after the start
    if (path.timing == PathTiming::Manual || n == 1) {
        for (const PathPoint &p : path.points)
            rel.append(std::isfinite(p.time) ? p.time : 0.0);
        if (n > 0)
            rel[0] = 0.0;
    } else {
        // Constant speed v between the eased ends. An eased end segment of
        // length L whose far key moves at v and whose near key, at speed 0,
        // has influence a lasts L / (v (1 - a)): its speed then rises
        // smoothly from 0 to v and never exceeds v.
        const QList<double> len = segmentLengths(positionKeysOf(path));
        QList<double> w = len;
        if (n > 2) {
            w.front() /= 1.0 - clampEase(path.easeOut) / 100.0;
            w.back() /= 1.0 - clampEase(path.easeIn) / 100.0;
        }
        double total = 0.0;
        for (const double x : w)
            total += x;
        const double duration = std::max(path.duration, minStep * static_cast<double>(n - 1));
        rel.append(0.0);
        double t = 0.0;
        for (qsizetype j = 0; j < w.size(); ++j) {
            t += total > 1e-9 ? duration * w[j] / total : duration / static_cast<double>(w.size());
            rel.append(t);
        }
    }
    for (qsizetype i = 0; i < n; ++i) {
        double t = snap(start + rel[i], frameDuration);
        if (i > 0 && t < times.back() + minStep - 1e-9)
            t = times.back() + minStep;
        times.append(t);
    }
    return times;
}

namespace {

// The points' own eases, over the path's: the same shape on every channel.
void applyPointEases(QList<Keyframe> &keys, const CameraPath &path, anim::ChannelKind kind, int dimensions)
{
    for (qsizetype i = 0; i < keys.size() && i < path.points.size(); ++i)
        if (path.points[i].ease)
            anim::applyEaseShape(keys, static_cast<int>(i), kind, dimensions, *path.points[i].ease,
                                 anim::KeySide::Both);
}

} // namespace

PathKeys pathKeys(const CameraPath &path, double frameDuration, double defaultZoom)
{
    PathKeys out;
    const qsizetype n = path.points.size();
    out.zoomValue = path.zoom > 0.0 ? path.zoom : defaultZoom;
    if (n == 0)
        return out;
    const QList<double> times = pathPointTimes(path, frameDuration);

    out.position = positionKeysOf(path);
    for (qsizetype i = 0; i < n; ++i)
        out.position[i].time = times[i];
    easeSpatial(out.position, path);

    // Point of interest.
    QList<Vec3> targets;
    for (qsizetype i = 0; i < n; ++i) {
        const PathPoint &p = path.points[i];
        switch (path.aim) {
        case PathAim::Target:
            targets.append(path.target);
            break;
        case PathAim::PerPoint:
            targets.append(p.target);
            break;
        case PathAim::AlongPath: {
            const Keyframe &k = out.position[i];
            Vec3 dir = k.outTangent - k.inTangent;
            if (dir.length() < 1e-9) {
                const Vec3 prev = i > 0 ? path.points[i - 1].position : p.position;
                const Vec3 next = i + 1 < n ? path.points[i + 1].position : p.position;
                dir = next - prev;
            }
            if (dir.length() < 1e-9)
                dir = path.target - p.position;
            targets.append(p.position + dir.normalized() * std::max(1.0, path.lookAhead));
            break;
        }
        }
    }
    QList<std::pair<Vec3, Vec3>> targetTangents;
    for (qsizetype i = 0; i < n; ++i)
        targetTangents.append(autoTangents(targets, i));
    out.pointOfInterest = spatialKeys(targets, targetTangents, {});
    for (qsizetype i = 0; i < n; ++i)
        out.pointOfInterest[i].time = times[i];
    easeSpatial(out.pointOfInterest, path);

    if (path.animateZoom) {
        QList<double> zooms;
        for (const PathPoint &p : path.points)
            zooms.append(p.zoom > 0.0 ? p.zoom : out.zoomValue);
        out.zoom = genericKeys(times, zooms, path);
    }
    if (path.animateRoll) {
        QList<double> rolls;
        for (const PathPoint &p : path.points)
            rolls.append(p.roll);
        out.roll = genericKeys(times, rolls, path);
    }
    applyPointEases(out.position, path, anim::ChannelKind::Spatial, 3);
    applyPointEases(out.pointOfInterest, path, anim::ChannelKind::Spatial, 3);
    applyPointEases(out.zoom, path, anim::ChannelKind::Generic, 1);
    applyPointEases(out.roll, path, anim::ChannelKind::Generic, 1);
    return out;
}

PathPose samplePath(const PathKeys &keys, double time)
{
    PathPose pose;
    const auto v3 = [](const anim::Value &v) { return Vec3{v.v[0], v.v[1], v.v[2]}; };
    pose.position = v3(anim::sampleKeyframes(keys.position, anim::ChannelKind::Spatial, 3, time));
    pose.pointOfInterest = v3(anim::sampleKeyframes(keys.pointOfInterest, anim::ChannelKind::Spatial, 3, time));
    pose.zoom = keys.zoom.isEmpty() ? keys.zoomValue
                                    : anim::sampleKeyframes(keys.zoom, anim::ChannelKind::Generic, 1, time).v[0];
    pose.roll = keys.roll.isEmpty() ? 0.0 : anim::sampleKeyframes(keys.roll, anim::ChannelKind::Generic, 1, time).v[0];
    return pose;
}

QList<Vec3> pathPolyline(const PathKeys &keys, int samplesPerSegment)
{
    QList<Vec3> out;
    const auto v3 = [](const anim::Value &v) { return Vec3{v.v[0], v.v[1], v.v[2]}; };
    if (keys.position.isEmpty())
        return out;
    out.append(v3(keys.position.front().value));
    const int steps = std::max(1, samplesPerSegment);
    for (qsizetype i = 0; i + 1 < keys.position.size(); ++i) {
        const Vec3 a = v3(keys.position[i].value), b = v3(keys.position[i + 1].value);
        const Vec3 c1 = a + keys.position[i].outTangent, c2 = b + keys.position[i + 1].inTangent;
        for (int s = 1; s <= steps; ++s)
            out.append(cubic(a, c1, c2, b, static_cast<double>(s) / steps));
    }
    return out;
}

// --- Presets -----------------------------------------------------------------

QString pathPresetId(PathPreset preset)
{
    switch (preset) {
    case PathPreset::Orbit: return QStringLiteral("orbit");
    case PathPreset::DollyIn: return QStringLiteral("dollyIn");
    case PathPreset::DollyOut: return QStringLiteral("dollyOut");
    case PathPreset::Truck: return QStringLiteral("truck");
    case PathPreset::Pedestal: return QStringLiteral("pedestal");
    case PathPreset::Crane: return QStringLiteral("crane");
    case PathPreset::DollyZoom: return QStringLiteral("dollyZoom");
    case PathPreset::Flyover: return QStringLiteral("flyover");
    case PathPreset::Spiral: return QStringLiteral("spiral");
    }
    return {};
}

QString pathPresetName(PathPreset preset)
{
    switch (preset) {
    case PathPreset::Orbit: return QStringLiteral("Orbit");
    case PathPreset::DollyIn: return QStringLiteral("Dolly In");
    case PathPreset::DollyOut: return QStringLiteral("Dolly Out");
    case PathPreset::Truck: return QStringLiteral("Truck");
    case PathPreset::Pedestal: return QStringLiteral("Pedestal");
    case PathPreset::Crane: return QStringLiteral("Crane Up");
    case PathPreset::DollyZoom: return QStringLiteral("Dolly Zoom");
    case PathPreset::Flyover: return QStringLiteral("Flyover");
    case PathPreset::Spiral: return QStringLiteral("Spiral");
    }
    return {};
}

std::optional<PathPreset> pathPresetFromId(const QString &id)
{
    for (const PathPreset p : kPathPresets)
        if (pathPresetId(p) == id)
            return p;
    return std::nullopt;
}

double pathPresetDefaultAmount(PathPreset preset, const PresetStart &from)
{
    const double d = std::max(1.0, (from.camera - from.target).length());
    switch (preset) {
    case PathPreset::Orbit: return 90.0;
    case PathPreset::Pedestal: return std::round(d * 0.3);
    case PathPreset::Flyover: return std::round(d * 0.4);
    default: return std::round(d * 0.5);
    }
}

void fitPathSpan(double compDuration, double &start, double &duration)
{
    if (!(compDuration > 0.0) || !std::isfinite(start) || !std::isfinite(duration))
        return;
    start = std::clamp(start, 0.0, compDuration);
    duration = std::min(duration, compDuration);
    if (start + duration <= compDuration + 1e-9)
        return;
    if (compDuration - start >= 1.0)
        duration = compDuration - start;
    else
        start = std::max(0.0, compDuration - duration);
}

CameraPath makePresetPath(PathPreset preset, const PresetStart &from, double amount)
{
    CameraPath path;
    path.preset = pathPresetId(preset);
    path.name = pathPresetName(preset);
    path.start = from.start;
    path.duration = from.duration > 0.0 ? from.duration : 5.0;
    path.zoom = from.zoom;
    path.target = from.target;
    path.aim = PathAim::Target;
    if (!std::isfinite(amount))
        amount = pathPresetDefaultAmount(preset, from);

    Vec3 offset = from.camera - from.target;
    if (offset.length() < 1.0)
        offset = {0.0, 0.0, -std::max(1.0, from.zoom)};
    const double d = offset.length();
    const Vec3 forward = (offset * -1.0).normalized();
    Vec3 right = forward.cross(kUp).normalized();
    if (right.length() < 0.5)
        right = {1.0, 0.0, 0.0};
    Vec3 flatForward{forward.x, 0.0, forward.z};
    flatForward = flatForward.length() > 1e-9 ? flatForward.normalized() : Vec3{0.0, 0.0, 1.0};

    const auto point = [&](const Vec3 &p) {
        PathPoint pt;
        pt.position = p;
        pt.target = from.target;
        pt.zoom = from.zoom;
        return pt;
    };
    // Rotates the offset about the vertical through the target: positive
    // angles move the camera to its right.
    const auto rotated = [&](const Vec3 &o, double radians) {
        const double c = std::cos(radians), s = std::sin(radians);
        return Vec3{o.x * c - o.z * s, o.y, o.x * s + o.z * c};
    };
    const auto circle = [&](double degrees, double rise) {
        const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(degrees) / 45.0 - 1e-9)));
        const double step = degrees / steps * std::numbers::pi / 180.0;
        const double handle = 4.0 / 3.0 * std::tan(step / 4.0); // of the radius, signed
        for (int k = 0; k <= steps; ++k) {
            const Vec3 o = rotated(offset, step * k);
            PathPoint pt = point(from.target + o + kUp * (rise * k / steps));
            const Vec3 along = Vec3{-o.z, 0.0, o.x} * handle + kUp * (rise / steps / 3.0);
            pt.tangents = PathTangents::Manual;
            pt.inTangent = along * -1.0;
            pt.outTangent = along;
            path.points.append(pt);
        }
    };

    switch (preset) {
    case PathPreset::Orbit:
        circle(amount, 0.0);
        break;
    case PathPreset::Spiral:
        circle(360.0, amount);
        break;
    case PathPreset::DollyIn:
    case PathPreset::DollyOut: {
        const double move = preset == PathPreset::DollyIn ? std::min(amount, 0.95 * d) : amount;
        const double sign = preset == PathPreset::DollyIn ? 1.0 : -1.0;
        path.points = {point(from.camera), point(from.camera + forward * (sign * move))};
        break;
    }
    case PathPreset::DollyZoom: {
        const double move = std::clamp(amount, -4.0 * d, 0.9 * d);
        path.points = {point(from.camera), point(from.camera + forward * move)};
        path.points[1].zoom = from.zoom * (d - move) / d; // the target keeps its size
        path.animateZoom = true;
        break;
    }
    case PathPreset::Truck:
    case PathPreset::Pedestal: {
        const Vec3 move = (preset == PathPreset::Truck ? right : kUp) * amount;
        path.aim = PathAim::PerPoint;
        PathPoint a = point(from.camera), b = point(from.camera + move);
        b.target = from.target + move;
        path.points = {a, b};
        break;
    }
    case PathPreset::Crane:
        path.points = {point(from.camera), point(from.camera + kUp * (amount * 0.6) + flatForward * (amount * 0.2)),
                       point(from.camera + kUp * amount + flatForward * (amount * 0.3))};
        break;
    case PathPreset::Flyover: {
        const Vec3 flat{offset.x, 0.0, offset.z};
        const double top = std::min(from.camera.y, from.target.y) - std::abs(amount);
        path.points = {point(from.camera), point({from.target.x, top, from.target.z}),
                       point({from.target.x - flat.x, from.camera.y, from.target.z - flat.z})};
        path.aim = PathAim::AlongPath;
        path.lookAhead = std::max(100.0, d * 0.5);
        break;
    }
    }
    // Keep the times the path uses, so switching to manual timing keeps them.
    const QList<double> times = pathPointTimes(path, 0.0);
    for (qsizetype i = 0; i < path.points.size(); ++i)
        path.points[i].time = times[i] - path.start;
    return path;
}

// --- Names and JSON ------------------------------------------------------------

QString pathAimName(PathAim aim)
{
    switch (aim) {
    case PathAim::Target: return QStringLiteral("target");
    case PathAim::PerPoint: return QStringLiteral("perPoint");
    case PathAim::AlongPath: return QStringLiteral("alongPath");
    }
    return {};
}

QString pathTimingName(PathTiming timing)
{
    return timing == PathTiming::Manual ? QStringLiteral("manual") : QStringLiteral("constantSpeed");
}

QString pathTangentsName(PathTangents tangents)
{
    switch (tangents) {
    case PathTangents::Auto: return QStringLiteral("auto");
    case PathTangents::Manual: return QStringLiteral("manual");
    case PathTangents::Corner: return QStringLiteral("corner");
    }
    return {};
}

QJsonObject cameraPathToJson(const CameraPath &path)
{
    QJsonArray points;
    for (const PathPoint &p : path.points) {
        QJsonObject point{
            {QStringLiteral("position"), vec(p.position)},
            {QStringLiteral("inTangent"), vec(p.inTangent)},
            {QStringLiteral("outTangent"), vec(p.outTangent)},
            {QStringLiteral("tangents"), pathTangentsName(p.tangents)},
            {QStringLiteral("time"), p.time},
            {QStringLiteral("target"), vec(p.target)},
            {QStringLiteral("zoom"), p.zoom},
            {QStringLiteral("roll"), p.roll},
        };
        if (p.ease)
            point.insert(QStringLiteral("ease"),
                         QJsonObject{{QStringLiteral("in"), anim::interpolationName(p.ease->in)},
                                     {QStringLiteral("out"), anim::interpolationName(p.ease->out)},
                                     {QStringLiteral("inInfluence"), p.ease->inInfluence},
                                     {QStringLiteral("inSpeed"), p.ease->inSpeed},
                                     {QStringLiteral("outInfluence"), p.ease->outInfluence},
                                     {QStringLiteral("outSpeed"), p.ease->outSpeed}});
        points.append(point);
    }
    return QJsonObject{
        {QStringLiteral("id"), path.id},
        {QStringLiteral("name"), path.name},
        {QStringLiteral("preset"), path.preset},
        {QStringLiteral("points"), points},
        {QStringLiteral("start"), path.start},
        {QStringLiteral("duration"), path.duration},
        {QStringLiteral("timing"), pathTimingName(path.timing)},
        {QStringLiteral("easeOut"), path.easeOut},
        {QStringLiteral("easeIn"), path.easeIn},
        {QStringLiteral("aim"), pathAimName(path.aim)},
        {QStringLiteral("target"), vec(path.target)},
        {QStringLiteral("lookAhead"), path.lookAhead},
        {QStringLiteral("zoom"), path.zoom},
        {QStringLiteral("animateZoom"), path.animateZoom},
        {QStringLiteral("animateRoll"), path.animateRoll},
    };
}

std::optional<CameraPath> cameraPathFromJson(const QJsonObject &o, QString *problem)
{
    const auto fail = [&](const QString &why) {
        if (problem)
            *problem = why;
        return std::nullopt;
    };
    CameraPath path;
    path.id = o.value(QStringLiteral("id")).toString();
    if (path.id.isEmpty())
        return fail(QStringLiteral("it has no id"));
    path.name = o.value(QStringLiteral("name")).toString();
    path.preset = o.value(QStringLiteral("preset")).toString();
    path.start = readNumber(o, "start", 0.0);
    path.duration = std::max(0.0, readNumber(o, "duration", 5.0));
    path.timing = o.value(QStringLiteral("timing")).toString() == QLatin1String("manual") ? PathTiming::Manual
                                                                                         : PathTiming::ConstantSpeed;
    path.easeOut = clampEase(readNumber(o, "easeOut", 33.333));
    path.easeIn = clampEase(readNumber(o, "easeIn", 33.333));
    const QString aim = o.value(QStringLiteral("aim")).toString();
    path.aim = aim == QLatin1String("perPoint")    ? PathAim::PerPoint
               : aim == QLatin1String("alongPath") ? PathAim::AlongPath
                                                   : PathAim::Target;
    const auto target = readVec(o.value(QStringLiteral("target")), {});
    if (!target)
        return fail(QStringLiteral("its target is not a point"));
    path.target = *target;
    path.lookAhead = std::max(1.0, readNumber(o, "lookAhead", 1000.0));
    path.zoom = std::max(0.0, readNumber(o, "zoom", 0.0));
    path.animateZoom = o.value(QStringLiteral("animateZoom")).toBool();
    path.animateRoll = o.value(QStringLiteral("animateRoll")).toBool();
    const QJsonArray points = o.value(QStringLiteral("points")).toArray();
    for (qsizetype i = 0; i < points.size(); ++i) {
        const QJsonObject p = points[i].toObject();
        PathPoint pt;
        const auto pos = readVec(p.value(QStringLiteral("position")), Vec3{qQNaN(), 0, 0});
        const auto in = readVec(p.value(QStringLiteral("inTangent")), {});
        const auto out = readVec(p.value(QStringLiteral("outTangent")), {});
        const auto tgt = readVec(p.value(QStringLiteral("target")), path.target);
        if (!pos || !pos->isFinite() || !in || !out || !tgt)
            return fail(QStringLiteral("point %1 is not usable").arg(i + 1));
        pt.position = *pos;
        pt.inTangent = *in;
        pt.outTangent = *out;
        pt.target = *tgt;
        const QString mode = p.value(QStringLiteral("tangents")).toString();
        pt.tangents = mode == QLatin1String("manual")   ? PathTangents::Manual
                      : mode == QLatin1String("corner") ? PathTangents::Corner
                                                        : PathTangents::Auto;
        pt.time = std::max(0.0, readNumber(p, "time", 0.0));
        pt.zoom = std::max(0.0, readNumber(p, "zoom", 0.0));
        pt.roll = readNumber(p, "roll", 0.0);
        if (p.contains(QStringLiteral("ease"))) {
            const QJsonObject e = p.value(QStringLiteral("ease")).toObject();
            anim::EaseShape shape;
            if (anim::interpolationFromName(e.value(QStringLiteral("in")).toString(), &shape.in)
                && anim::interpolationFromName(e.value(QStringLiteral("out")).toString(), &shape.out)) {
                shape.inInfluence = std::clamp(readNumber(e, "inInfluence", anim::kEasyEaseInfluence), 0.1, 100.0);
                shape.outInfluence = std::clamp(readNumber(e, "outInfluence", anim::kEasyEaseInfluence), 0.1, 100.0);
                shape.inSpeed = std::max(0.0, readNumber(e, "inSpeed", 0.0));
                shape.outSpeed = std::max(0.0, readNumber(e, "outSpeed", 0.0));
                pt.ease = shape;
            }
        }
        path.points.append(pt);
    }
    return path;
}

} // namespace spatialae::camera
