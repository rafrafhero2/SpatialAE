#include "Assets/TextureCache.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

#include <algorithm>
#include <cmath>
#include <vector>

namespace spatialae::assets {

namespace {

constexpr int kVersion = 1;
constexpr double kMaxCoordinate = 1.0e6;

QString cleanAbsolute(const QString &path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool validKey(const QString &key)
{
    if (key.isEmpty() || key.size() > 64)
        return false;
    for (const QChar c : key) {
        if (!(c.isLetterOrNumber() || c == QLatin1Char('-')) || c.unicode() > 127)
            return false;
    }
    return true;
}

QJsonObject toJson(const scene::LayerTexture &t, const QDir &dir)
{
    return {{QStringLiteral("file"), dir.relativeFilePath(t.file)},
            {QStringLiteral("rect"), QJsonArray{t.left, t.top, t.right, t.bottom}},
            {QStringLiteral("pixelWidth"), t.pixelWidth},
            {QStringLiteral("pixelHeight"), t.pixelHeight},
            {QStringLiteral("takenAt"), t.takenAt}};
}

} // namespace

QString TextureCache::compKey(const QString &projectPath, qint64 compId)
{
    const QByteArray h = QCryptographicHash::hash(QDir::cleanPath(projectPath).toLower().toUtf8(),
                                                  QCryptographicHash::Sha1)
                             .toHex()
                             .left(12);
    return QStringLiteral("%1-c%2").arg(QString::fromLatin1(h)).arg(compId);
}

bool TextureCache::isInside(const QString &path) const
{
    if (m_dir.isEmpty() || path.isEmpty())
        return false;
    const QString p = cleanAbsolute(path);
    return p.startsWith(m_dir + QLatin1Char('/'), Qt::CaseInsensitive);
}

bool TextureCache::open(const QString &dir, QString *why)
{
    m_comps.clear();
    m_dir.clear();
    ++m_revision;
    if (dir.isEmpty() || !QDir().mkpath(dir)) {
        if (why)
            *why = QStringLiteral("the texture cache folder %1 cannot be created").arg(dir);
        return false;
    }
    m_dir = cleanAbsolute(dir);
    QFile f(QDir(m_dir).filePath(QStringLiteral("index.json")));
    if (!f.exists())
        return true;
    if (!f.open(QIODevice::ReadOnly)) {
        if (why)
            *why = QStringLiteral("index.json cannot be read; the cache starts empty");
        return true;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.read(16 * 1024 * 1024));
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt() != kVersion) {
        if (why)
            *why = QStringLiteral("index.json is not a version %1 texture index; the cache starts empty").arg(kVersion);
        return true;
    }
    int dropped = 0;
    const QDir base(m_dir);
    const QJsonObject comps = root.value(QStringLiteral("comps")).toObject();
    for (auto c = comps.begin(); c != comps.end(); ++c) {
        if (!validKey(c.key())) {
            ++dropped;
            continue;
        }
        const QJsonObject layers = c.value().toObject();
        for (auto l = layers.begin(); l != layers.end(); ++l) {
            bool ok = false;
            const qint64 id = l.key().toLongLong(&ok);
            const QJsonObject o = l.value().toObject();
            scene::LayerTexture t;
            t.file = cleanAbsolute(base.filePath(o.value(QStringLiteral("file")).toString()));
            const QJsonArray r = o.value(QStringLiteral("rect")).toArray();
            if (r.size() == 4) {
                t.left = r[0].toDouble();
                t.top = r[1].toDouble();
                t.right = r[2].toDouble();
                t.bottom = r[3].toDouble();
            }
            t.pixelWidth = o.value(QStringLiteral("pixelWidth")).toInt();
            t.pixelHeight = o.value(QStringLiteral("pixelHeight")).toInt();
            t.takenAt = o.value(QStringLiteral("takenAt")).toString();
            const bool sane = ok && id > 0 && r.size() == 4 && std::isfinite(t.left) && std::isfinite(t.top) &&
                              std::isfinite(t.right) && std::isfinite(t.bottom) && t.right > t.left &&
                              t.bottom > t.top && std::abs(t.left) < kMaxCoordinate &&
                              std::abs(t.right) < kMaxCoordinate && std::abs(t.top) < kMaxCoordinate &&
                              std::abs(t.bottom) < kMaxCoordinate && t.pixelWidth > 0 && t.pixelHeight > 0 &&
                              isInside(t.file) && QFileInfo(t.file).isFile();
            if (!sane) {
                ++dropped;
                continue;
            }
            m_comps[c.key()].insert(id, t);
        }
    }
    if (dropped > 0 && why)
        *why = QStringLiteral("%1 texture cache entr%2 dropped (missing or invalid)")
                   .arg(dropped)
                   .arg(dropped == 1 ? QStringLiteral("y was") : QStringLiteral("ies were"));
    return true;
}

std::optional<scene::LayerTexture> TextureCache::entry(const QString &compKey, qint64 layerId) const
{
    const auto c = m_comps.constFind(compKey);
    if (c == m_comps.constEnd())
        return std::nullopt;
    const auto l = c->constFind(layerId);
    if (l == c->constEnd())
        return std::nullopt;
    return *l;
}

bool TextureCache::hasComp(const QString &compKey) const
{
    return entryCount(compKey) > 0;
}

int TextureCache::entryCount(const QString &compKey) const
{
    const auto c = m_comps.constFind(compKey);
    return c == m_comps.constEnd() ? 0 : static_cast<int>(c->size());
}

QString TextureCache::newFilePath(const QString &compKey, qint64 layerId)
{
    if (m_dir.isEmpty() || !validKey(compKey) || layerId <= 0)
        return {};
    const QDir dir(QDir(m_dir).filePath(compKey));
    if (!QDir().mkpath(dir.path()))
        return {};
    return cleanAbsolute(dir.filePath(QStringLiteral("l%1-%2-%3.png")
                                          .arg(layerId)
                                          .arg(QDateTime::currentMSecsSinceEpoch())
                                          .arg(++m_counter)));
}

bool TextureCache::put(const QString &compKey, qint64 layerId, const scene::LayerTexture &texture)
{
    if (!validKey(compKey) || layerId <= 0 || !isInside(texture.file) || !(texture.right > texture.left) ||
        !(texture.bottom > texture.top))
        return false;
    scene::LayerTexture t = texture;
    t.file = cleanAbsolute(t.file);
    auto &comp = m_comps[compKey];
    const auto old = comp.constFind(layerId);
    if (old != comp.constEnd() && old->file.compare(t.file, Qt::CaseInsensitive) != 0)
        QFile::remove(old->file);
    comp.insert(layerId, t);
    ++m_revision;
    return true;
}

void TextureCache::remove(const QString &compKey, qint64 layerId)
{
    auto c = m_comps.find(compKey);
    if (c == m_comps.end())
        return;
    const auto l = c->constFind(layerId);
    if (l == c->constEnd())
        return;
    QFile::remove(l->file);
    c->remove(layerId);
    if (c->isEmpty())
        m_comps.erase(c);
    ++m_revision;
}

void TextureCache::clearComp(const QString &compKey)
{
    if (!validKey(compKey) || m_dir.isEmpty())
        return;
    m_comps.remove(compKey);
    QDir(QDir(m_dir).filePath(compKey)).removeRecursively();
    ++m_revision;
}

void TextureCache::clearAll()
{
    if (m_dir.isEmpty())
        return;
    const QStringList keys = QDir(m_dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &k : keys) {
        if (validKey(k))
            QDir(QDir(m_dir).filePath(k)).removeRecursively();
    }
    m_comps.clear();
    ++m_revision;
}

int TextureCache::trim(qint64 maxBytes, const QString &keepComp)
{
    struct Comp
    {
        QString key;
        QDateTime newest;
        qint64 bytes = 0;
    };
    if (m_dir.isEmpty())
        return 0;
    std::vector<Comp> comps;
    qint64 total = 0;
    const QStringList keys = QDir(m_dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &k : keys) {
        if (!validKey(k))
            continue;
        Comp c{k, {}, 0};
        const QFileInfoList files = QDir(QDir(m_dir).filePath(k)).entryInfoList(QDir::Files);
        for (const QFileInfo &f : files) {
            c.bytes += f.size();
            if (!c.newest.isValid() || f.lastModified() > c.newest)
                c.newest = f.lastModified();
        }
        total += c.bytes;
        if (k != keepComp)
            comps.push_back(std::move(c));
    }
    std::sort(comps.begin(), comps.end(), [](const Comp &a, const Comp &b) { return a.newest < b.newest; });
    int deleted = 0;
    for (const Comp &c : comps) {
        if (total <= maxBytes)
            break;
        clearComp(c.key);
        total -= c.bytes;
        ++deleted;
    }
    return deleted;
}

bool TextureCache::save(QString *why) const
{
    if (m_dir.isEmpty())
        return false;
    const QDir base(m_dir);
    QJsonObject comps;
    for (auto c = m_comps.constBegin(); c != m_comps.constEnd(); ++c) {
        QJsonObject layers;
        for (auto l = c->constBegin(); l != c->constEnd(); ++l)
            layers.insert(QString::number(l.key()), toJson(*l, base));
        comps.insert(c.key(), layers);
    }
    const QJsonObject root{{QStringLiteral("version"), kVersion}, {QStringLiteral("comps"), comps}};
    QSaveFile f(base.filePath(QStringLiteral("index.json")));
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0 ||
        !f.commit()) {
        if (why)
            *why = QStringLiteral("the texture index could not be written: %1").arg(f.errorString());
        return false;
    }
    return true;
}

} // namespace spatialae::assets
