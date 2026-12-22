#include "Animation/Time.h"

#include <QtCore/QList>

#include <cmath>
#include <limits>
#include <numeric>

namespace spatialae::anim {

namespace {

constexpr double kFrameTolerance = 1e-6;

// Frames dropped per minute in drop-frame timecode.
int dropFramesPerMinute(const FrameRate &rate)
{
    return rate.timecodeBase() / 15; // 30 -> 2, 60 -> 4
}

} // namespace

FrameRate FrameRate::fromFramesPerSecond(double fps)
{
    if (!std::isfinite(fps) || !(fps > 0.0) || fps > 1e6)
        return {0, 1};
    qint64 num = static_cast<qint64>(std::llround(fps * 1000.0));
    qint64 den = 1000;
    const qint64 g = std::gcd(num, den);
    return {num / g, den / g};
}

double FrameRate::framesPerSecond() const
{
    return isValid() ? static_cast<double>(numerator) / static_cast<double>(denominator) : 0.0;
}

double FrameRate::frameDuration() const
{
    return isValid() ? static_cast<double>(denominator) / static_cast<double>(numerator) : 0.0;
}

int FrameRate::timecodeBase() const
{
    return isValid() ? static_cast<int>(std::llround(framesPerSecond())) : 0;
}

bool FrameRate::supportsDropFrame() const
{
    // 29.97 / 59.94 as decimals (AE) or as 30000/1001, 60000/1001.
    return *this == FrameRate{2997, 100} || *this == FrameRate{2997, 50} || *this == FrameRate{30000, 1001} ||
           *this == FrameRate{60000, 1001};
}

double framesToSeconds(double frames, const FrameRate &rate)
{
    if (!rate.isValid())
        return std::numeric_limits<double>::quiet_NaN();
    return frames * static_cast<double>(rate.denominator) / static_cast<double>(rate.numerator);
}

double secondsToFrames(double seconds, const FrameRate &rate)
{
    if (!rate.isValid())
        return std::numeric_limits<double>::quiet_NaN();
    return seconds * static_cast<double>(rate.numerator) / static_cast<double>(rate.denominator);
}

qint64 frameAtTime(double seconds, const FrameRate &rate)
{
    const double frames = secondsToFrames(seconds, rate);
    if (!std::isfinite(frames))
        return 0;
    return static_cast<qint64>(std::floor(frames + kFrameTolerance));
}

double snapToFrame(double seconds, const FrameRate &rate)
{
    return framesToSeconds(std::round(secondsToFrames(seconds, rate)), rate);
}

double RationalTime::seconds() const
{
    return isValid() ? static_cast<double>(value) / static_cast<double>(scale)
                     : std::numeric_limits<double>::quiet_NaN();
}

RationalTime RationalTime::fromSeconds(double seconds, qint64 scale)
{
    if (scale <= 0 || !std::isfinite(seconds))
        return {0, 0};
    return {static_cast<qint64>(std::llround(seconds * static_cast<double>(scale))), scale};
}

RationalTime RationalTime::forFrame(qint64 frame, const FrameRate &rate)
{
    if (!rate.isValid())
        return {0, 0};
    return {frame * rate.denominator, rate.numerator};
}

QString formatTimecode(qint64 frame, const FrameRate &rate, bool dropFrame)
{
    if (!rate.isValid() || (dropFrame && !rate.supportsDropFrame()))
        return {};
    const bool negative = frame < 0;
    qint64 f = negative ? -frame : frame;
    const qint64 base = rate.timecodeBase();
    if (dropFrame) {
        const qint64 drop = dropFramesPerMinute(rate);
        const qint64 perMinute = base * 60 - drop;
        const qint64 perTenMinutes = perMinute * 10 + drop;
        const qint64 tens = f / perTenMinutes;
        const qint64 rest = f % perTenMinutes;
        f += drop * 9 * tens;
        if (rest > drop)
            f += drop * ((rest - drop) / perMinute);
    }
    const qint64 ff = f % base;
    const qint64 totalSeconds = f / base;
    const qint64 ss = totalSeconds % 60;
    const qint64 mm = (totalSeconds / 60) % 60;
    const qint64 hh = totalSeconds / 3600;
    const int frameDigits = base > 100 ? 3 : 2;
    return QStringLiteral("%1%2:%3:%4%5%6")
        .arg(negative ? QStringLiteral("-") : QString())
        .arg(hh, 2, 10, QLatin1Char('0'))
        .arg(mm, 2, 10, QLatin1Char('0'))
        .arg(ss, 2, 10, QLatin1Char('0'))
        .arg(dropFrame ? QLatin1Char(';') : QLatin1Char(':'))
        .arg(ff, frameDigits, 10, QLatin1Char('0'));
}

std::optional<qint64> parseTimecode(QStringView text, const FrameRate &rate, bool dropFrame)
{
    if (!rate.isValid() || (dropFrame && !rate.supportsDropFrame()))
        return std::nullopt;
    QStringView t = text.trimmed();
    bool negative = false;
    if (t.startsWith(QLatin1Char('-'))) {
        negative = true;
        t = t.mid(1);
    }
    // HH:MM:SS(:|;)FF
    const qsizetype last = std::max(t.lastIndexOf(QLatin1Char(':')), t.lastIndexOf(QLatin1Char(';')));
    if (last < 0)
        return std::nullopt;
    const QList<QStringView> hms = t.left(last).split(QLatin1Char(':'));
    if (hms.size() != 3)
        return std::nullopt;
    qint64 fields[4] = {};
    for (int i = 0; i < 4; ++i) {
        const QStringView part = i < 3 ? hms.at(i) : t.mid(last + 1);
        if (part.isEmpty())
            return std::nullopt;
        for (QChar c : part) {
            if (!c.isDigit())
                return std::nullopt;
        }
        bool ok = false;
        fields[i] = part.toLongLong(&ok);
        if (!ok)
            return std::nullopt;
    }
    const qint64 base = rate.timecodeBase();
    const qint64 hh = fields[0], mm = fields[1], ss = fields[2], ff = fields[3];
    if (mm >= 60 || ss >= 60 || ff >= base)
        return std::nullopt;
    qint64 frame = ((hh * 60 + mm) * 60 + ss) * base + ff;
    if (dropFrame) {
        const qint64 drop = dropFramesPerMinute(rate);
        if (ss == 0 && ff < drop && mm % 10 != 0)
            return std::nullopt; // label skipped by drop-frame
        const qint64 totalMinutes = hh * 60 + mm;
        frame -= drop * (totalMinutes - totalMinutes / 10);
    }
    return negative ? -frame : frame;
}

} // namespace spatialae::anim
