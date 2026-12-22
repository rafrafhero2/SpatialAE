#include "Camera/Focus.h"

#include "Animation/KeyEditing.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spatialae::camera {

using anim::Interpolation;
using anim::Keyframe;
using math::Vec3;

double farBlur(const FocusLens &lens)
{
    const double b = lens.aperture * lens.blurLevel / 100.0 * lens.zoom / lens.focusDistance;
    return std::isfinite(b) && lens.focusDistance > 0.0 ? std::max(0.0, b) : 0.0;
}

double estimatedBlur(const FocusLens &lens, double depth)
{
    const double far = farBlur(lens);
    if (far <= 0.0)
        return 0.0;
    if (!(depth > 0.0))
        return std::numeric_limits<double>::infinity();
    return far * std::abs(depth - lens.focusDistance) / depth;
}

SharpRange sharpRange(const FocusLens &lens, double limit)
{
    // far * (s - d) / d = limit in front, far * (d - s) / d = limit behind.
    const double far = farBlur(lens);
    const double s = lens.focusDistance;
    if (far <= 0.0)
        return {0.0, 0.0, true};
    SharpRange r;
    r.nearDepth = s * far / (far + limit);
    r.farInfinite = far <= limit;
    r.farDepth = r.farInfinite ? 0.0 : s * far / (far - limit);
    return r;
}

double depthOf(const RigPose &camera, const Vec3 &point)
{
    return (point - camera.position).dot(camera.rotation.rotate(Vec3{0, 0, -1}));
}

std::array<Vec3, 4> frameAtDepth(const RigPose &camera, const math::CompFrame &frame, double depth)
{
    const double k = camera.zoom > 0.0 ? depth / camera.zoom : 0.0;
    const double hw = frame.squareWidth() * 0.5 * k;
    const double hh = frame.height * 0.5 * k;
    const auto at = [&](double x, double y) {
        return camera.position + camera.rotation.rotate(Vec3{x, y, -depth});
    };
    return {at(-hw, hh), at(hw, hh), at(hw, -hh), at(-hw, -hh)};
}

namespace {

// The key at `time`, added (linear) when there is none. Returns its index.
qsizetype keyAt(QList<Keyframe> &keys, double time, double value, double sameTime)
{
    for (qsizetype i = 0; i < keys.size(); ++i) {
        if (std::abs(keys[i].time - time) < sameTime) {
            keys[i].value = anim::Value::scalar(value);
            return i;
        }
    }
    Keyframe k;
    k.time = time;
    k.value = anim::Value::scalar(value);
    const auto pos = std::lower_bound(keys.begin(), keys.end(), time,
                                      [](const Keyframe &a, double t) { return a.time < t; });
    const qsizetype i = pos - keys.begin();
    keys.insert(i, k);
    return i;
}

// Clears the space between two times, or says why not.
QString clearBetween(QList<Keyframe> &keys, double start, double end, bool replace, double sameTime)
{
    const auto between = [&](const Keyframe &k) { return k.time > start + sameTime && k.time < end - sameTime; };
    const auto count = std::count_if(keys.cbegin(), keys.cend(), between);
    if (count > 0 && !replace)
        return QStringLiteral("Focus Distance already has %1 key%2 in that time. Tick \u201cReplace keys in "
                              "between\u201d to replace them.")
            .arg(count)
            .arg(count == 1 ? "" : "s");
    keys.removeIf(between);
    return {};
}

} // namespace

QString rackFocus(QList<Keyframe> &keys, double start, double from, double end, double to, const QString &ease,
                  bool replace, double sameTime)
{
    if (!std::isfinite(start) || !std::isfinite(end) || !(end > start + sameTime))
        return QStringLiteral("a rack focus needs at least one frame");
    if (!std::isfinite(from) || !std::isfinite(to) || !(from > 0.0) || !(to > 0.0))
        return QStringLiteral("focus distances must be above 0 px");
    if (ease != QLatin1String("easyEase") && ease != QLatin1String("linear") && ease != QLatin1String("hold"))
        return QStringLiteral("unknown ease \"%1\"").arg(ease);
    if (const QString why = clearBetween(keys, start, end, replace, sameTime); !why.isEmpty())
        return why;
    const qsizetype a = keyAt(keys, start, from, sameTime);
    const qsizetype b = keyAt(keys, end, to, sameTime);
    if (ease == QLatin1String("easyEase")) {
        anim::easyEase(keys[a], anim::ChannelKind::Generic, 1, anim::KeySide::Out);
        anim::easyEase(keys[b], anim::ChannelKind::Generic, 1, anim::KeySide::In);
    } else if (ease == QLatin1String("linear")) {
        anim::makeLinear(keys[a], anim::KeySide::Out);
        anim::makeLinear(keys[b], anim::KeySide::In);
    } else {
        anim::makeHold(keys[a], anim::KeySide::Out);
    }
    return {};
}

QString followFocus(QList<Keyframe> &keys, const QList<Keyframe> &follow, bool replace, double sameTime)
{
    if (follow.size() < 2)
        return QStringLiteral("following focus needs at least one frame");
    const double start = follow.front().time;
    const double end = follow.back().time;
    if (const QString why = clearBetween(keys, start, end, replace, sameTime); !why.isEmpty())
        return why;
    for (const Keyframe &k : follow) {
        const qsizetype i = keyAt(keys, k.time, k.value.v[0], sameTime);
        if (k.time > start + sameTime)
            anim::makeLinear(keys[i], anim::KeySide::In);
        if (k.time < end - sameTime)
            anim::makeLinear(keys[i], anim::KeySide::Out);
    }
    return {};
}

QList<Keyframe> thinLinearKeys(const QList<Keyframe> &keys, double tolerance)
{
    if (keys.size() < 3)
        return keys;
    // Ramer-Douglas-Peucker with the error measured in the value.
    QList<bool> keep(keys.size(), false);
    keep.front() = keep.back() = true;
    QList<std::pair<qsizetype, qsizetype>> spans{{0, keys.size() - 1}};
    while (!spans.isEmpty()) {
        const auto [a, b] = spans.takeLast();
        double worst = tolerance;
        qsizetype at = -1;
        for (qsizetype i = a + 1; i < b; ++i) {
            const double t = (keys[i].time - keys[a].time) / (keys[b].time - keys[a].time);
            const double v = keys[a].value.v[0] + (keys[b].value.v[0] - keys[a].value.v[0]) * t;
            if (const double e = std::abs(keys[i].value.v[0] - v); e > worst) {
                worst = e;
                at = i;
            }
        }
        if (at >= 0) {
            keep[at] = true;
            spans << std::pair{a, at} << std::pair{at, b};
        }
    }
    QList<Keyframe> out;
    for (qsizetype i = 0; i < keys.size(); ++i)
        if (keep[i])
            out << keys[i];
    return out;
}

} // namespace spatialae::camera
