#include "Assets/ImageTraces.h"

#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>

#include <algorithm>

namespace spatialae::assets {

namespace {

constexpr qsizetype kMaxImages = 32, kMaxTraces = 128;

struct Cache
{
    ImageLoader loader;
    QHash<QString, std::pair<TraceImage, QString>> images; // by file identity
    QHash<QString, TracedImage> traces;                    // ... and options
};

Cache &cache()
{
    static Cache c;
    return c;
}

} // namespace

void setImageLoader(ImageLoader loader)
{
    cache() = {};
    cache().loader = std::move(loader);
}

TracedImage tracedImage(const ExtrusionSettings &s)
{
    Cache &c = cache();
    const QFileInfo info(s.image);
    if (!info.isFile())
        return {nullptr, QStringLiteral("the image file is missing: %1").arg(s.image)};
    const QString file = QStringLiteral("%1|%2|%3")
                             .arg(info.absoluteFilePath().toLower())
                             .arg(info.size())
                             .arg(info.lastModified().toMSecsSinceEpoch());
    const QString key = file + QStringLiteral("|%1|%2").arg(s.simplify, 0, 'g', 6).arg(s.detectLines ? 1 : 0);
    if (const auto it = c.traces.constFind(key); it != c.traces.cend())
        return *it;
    auto image = c.images.constFind(file);
    if (image == c.images.cend()) {
        if (!c.loader)
            return {nullptr, QStringLiteral("images cannot be read here")};
        if (c.images.size() >= kMaxImages)
            c.images.clear();
        QString why;
        TraceImage read = c.loader(s.image, &why);
        image = c.images.insert(file, {std::move(read), why});
    }
    TracedImage out;
    if (image->first.isValid())
        out.trace = std::make_shared<const ImageTrace>(traceImage(image->first, s.traceOptions()));
    else
        out.error = image->second.isEmpty() ? QStringLiteral("the image cannot be read") : image->second;
    if (c.traces.size() >= kMaxTraces) // dragging Simplify makes many
        c.traces.clear();
    c.traces.insert(key, out);
    return out;
}

ModelBox extrusionBox(const ExtrusionSettings &s, bool centred)
{
    ModelBox box;
    const TracedImage traced = tracedImage(s);
    if (traced.trace && !traced.trace->isEmpty()) {
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        for (const auto *list : {&traced.trace->fill, &traced.trace->lines})
            for (const TraceLoop &loop : *list)
                for (const TracePoint &p : loop) {
                    x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
                    y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
                }
        box.min = {x0, -y1, 0.0};
        box.max = {x1, -y0, 0.0};
    }
    box.max.z = centred ? 0.5 * s.depth : 0.0;
    box.min.z = box.max.z - s.depth;
    return box;
}

} // namespace spatialae::assets
