#include "Assets/ModelScale.h"

#include "Assets/ModelAssets.h"
#include "Math/Mat4.h"
#include "Math/Quat.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMutex>
#include <QtCore/QtEndian>

#include <algorithm>
#include <cmath>
#include <limits>

namespace spatialae::assets {

using math::Mat4;
using math::Vec3;

namespace {

constexpr qint64 kMaxJsonBytes = 256ll * 1024 * 1024;
constexpr int kMaxNodeDepth = 256; // glTF nodes are a tree; a broken file may loop
constexpr int kMaxNodeVisits = 1'000'000;

QByteArray gltfJson(const QString &path, QString *why)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *why = f.errorString();
        return {};
    }
    if (QFileInfo(path).suffix().compare(QLatin1String("glb"), Qt::CaseInsensitive) != 0) {
        if (f.size() > kMaxJsonBytes) {
            *why = QStringLiteral("the file is too large");
            return {};
        }
        return f.readAll();
    }
    // GLB: a 12-byte header, then chunks; the first one is the JSON.
    const QByteArray head = f.read(20);
    if (head.size() != 20 || !head.startsWith("glTF") || head.mid(16, 4) != "JSON") {
        *why = QStringLiteral("not a binary glTF 2.0 file");
        return {};
    }
    const qint64 length = qFromLittleEndian<quint32>(head.constData() + 12);
    if (length <= 0 || length > kMaxJsonBytes || length > f.size() - 20) {
        *why = QStringLiteral("the file is cut off");
        return {};
    }
    return f.read(length);
}

double numberAt(const QJsonArray &a, int i, double fallback)
{
    return i < a.size() && a[i].isDouble() ? a[i].toDouble() : fallback;
}

Mat4 nodeMatrix(const QJsonObject &node)
{
    if (const QJsonArray m = node.value(QStringLiteral("matrix")).toArray(); m.size() == 16) {
        Mat4 out;
        for (int i = 0; i < 16; ++i)
            out(i % 4, i / 4) = m[i].toDouble(); // column-major, like Mat4
        return out;
    }
    const QJsonArray t = node.value(QStringLiteral("translation")).toArray();
    const QJsonArray r = node.value(QStringLiteral("rotation")).toArray(); // x, y, z, w
    const QJsonArray s = node.value(QStringLiteral("scale")).toArray();
    return Mat4::translation({numberAt(t, 0, 0), numberAt(t, 1, 0), numberAt(t, 2, 0)})
           * Mat4::rotation({numberAt(r, 3, 1), numberAt(r, 0, 0), numberAt(r, 1, 0), numberAt(r, 2, 0)})
           * Mat4::scaling({numberAt(s, 0, 1), numberAt(s, 1, 1), numberAt(s, 2, 1)});
}

// Accessor min / max are stored as the component type: normalized integers
// (KHR_mesh_quantization) stand for -1..1 or 0..1.
double normalizer(const QJsonObject &accessor)
{
    if (!accessor.value(QStringLiteral("normalized")).toBool())
        return 1.0;
    switch (accessor.value(QStringLiteral("componentType")).toInt()) {
    case 5120: return 127.0;
    case 5121: return 255.0;
    case 5122: return 32767.0;
    case 5123: return 65535.0;
    default: return 1.0;
    }
}

struct BoundsReader
{
    QJsonArray nodes, meshes, accessors;
    Vec3 lo{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec3 hi{-lo.x, -lo.y, -lo.z};
    bool any = false;
    int visits = 0;

    void add(const Mat4 &m, const QJsonObject &accessor)
    {
        const QJsonArray a = accessor.value(QStringLiteral("min")).toArray();
        const QJsonArray b = accessor.value(QStringLiteral("max")).toArray();
        if (a.size() != 3 || b.size() != 3)
            return;
        const double n = normalizer(accessor);
        for (int corner = 0; corner < 8; ++corner) {
            double c[3];
            for (int i = 0; i < 3; ++i)
                c[i] = ((corner >> i) & 1 ? b[i] : a[i]).toDouble() / n;
            double p[3];
            for (int row = 0; row < 3; ++row)
                p[row] = m(row, 0) * c[0] + m(row, 1) * c[1] + m(row, 2) * c[2] + m(row, 3);
            lo = {std::min(lo.x, p[0]), std::min(lo.y, p[1]), std::min(lo.z, p[2])};
            hi = {std::max(hi.x, p[0]), std::max(hi.y, p[1]), std::max(hi.z, p[2])};
            any = true;
        }
    }

    void visit(int index, const Mat4 &parent, int depth)
    {
        if (index < 0 || index >= nodes.size() || depth > kMaxNodeDepth || ++visits > kMaxNodeVisits)
            return;
        const QJsonObject node = nodes[index].toObject();
        const Mat4 world = parent * nodeMatrix(node);
        if (const int mesh = node.value(QStringLiteral("mesh")).toInt(-1); mesh >= 0 && mesh < meshes.size()) {
            for (const QJsonValue &p : meshes[mesh].toObject().value(QStringLiteral("primitives")).toArray()) {
                const int position = p.toObject().value(QStringLiteral("attributes")).toObject()
                                         .value(QStringLiteral("POSITION")).toInt(-1);
                if (position >= 0 && position < accessors.size())
                    add(world, accessors[position].toObject());
            }
        }
        for (const QJsonValue &c : node.value(QStringLiteral("children")).toArray())
            visit(c.toInt(-1), world, depth + 1);
    }
};

} // namespace

bool ModelBox::isValid() const
{
    return min.isFinite() && max.isFinite() && max.x >= min.x && max.y >= min.y && max.z >= min.z;
}

ModelBox ModelFit::apply(const ModelBox &file) const
{
    return {file.min * scale + offset, file.max * scale + offset};
}

bool isGltfFile(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("glb") || suffix == QLatin1String("gltf");
}

ModelFit modelFit(const QString &path, const ModelBox &fileBounds)
{
    if (isGltfFile(path))
        return {kAePixelsPerGltfUnit, {}};
    const Vec3 size = fileBounds.size();
    const double extent = std::max({size.x, size.y, size.z});
    if (!fileBounds.isValid() || !(extent > 0.0))
        return {};
    const double scale = kUnmeasuredModelSize / extent;
    return {scale, (fileBounds.min + fileBounds.max) * (-0.5 * scale)};
}

std::optional<ModelBox> readGltfBounds(const QString &path, QString *error)
{
    QString why;
    const auto fail = [&](const QString &text) -> std::optional<ModelBox> {
        if (error)
            *error = text;
        return std::nullopt;
    };
    if (!isGltfFile(path))
        return fail(QStringLiteral("not a glTF file"));
    const QByteArray json = gltfJson(path, &why);
    if (json.isEmpty())
        return fail(why.isEmpty() ? QStringLiteral("the file is empty") : why);
    QJsonParseError parse;
    const QJsonObject doc = QJsonDocument::fromJson(json, &parse).object();
    if (doc.isEmpty())
        return fail(parse.errorString());
    BoundsReader r;
    r.nodes = doc.value(QStringLiteral("nodes")).toArray();
    r.meshes = doc.value(QStringLiteral("meshes")).toArray();
    r.accessors = doc.value(QStringLiteral("accessors")).toArray();
    const QJsonArray scenes = doc.value(QStringLiteral("scenes")).toArray();
    const int scene = doc.value(QStringLiteral("scene")).toInt(0);
    if (scene >= 0 && scene < scenes.size()) {
        for (const QJsonValue &n : scenes[scene].toObject().value(QStringLiteral("nodes")).toArray())
            r.visit(n.toInt(-1), Mat4::identity(), 0);
    }
    const ModelBox box{r.lo, r.hi};
    if (!r.any || !box.isValid())
        return fail(QStringLiteral("the file has no mesh bounds"));
    return box;
}

ModelBox modelLocalBox(const QString &path)
{
    if (!isGltfFile(path))
        return {};
    // The comp is imported again on every scrubbed frame: read a file once.
    static QMutex mutex;
    static QHash<QString, ModelBox> known; // by modelCacheKey (path, size, time)
    const QString key = modelCacheKey(path);
    if (key.isEmpty())
        return {};
    const QMutexLocker lock(&mutex);
    if (const auto it = known.constFind(key); it != known.constEnd())
        return *it;
    ModelBox box;
    if (const std::optional<ModelBox> file = readGltfBounds(path))
        box = modelFit(path, *file).apply(*file);
    known.insert(key, box);
    return box;
}

} // namespace spatialae::assets
