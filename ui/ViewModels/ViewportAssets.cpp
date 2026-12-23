#include "ViewportAssets.h"

#include "AeRouter.h"
#include "Assets/ModelAssets.h"
#include "Assets/ModelScale.h"
#include "Protocol.h"
#include "SceneViewModel.h"
#include "Scene/SceneData.h"
#include "Sync/AeSync.h"
#include "../Viewport/CachedTexture.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QLoggingCategory>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtGui/QImage>
#include <QtGui/QImageReader>

#include <algorithm>
#include <cmath>

namespace spatialae::ui {

Q_LOGGING_CATEGORY(lcAssets, "spatialae.assets")

namespace {

// One layer can take a while in After Effects (a heavy precomp); AE shows
// its own progress dialog after 2 s.
constexpr int kRenderTimeoutMs = 60000;
constexpr qint64 kMaxCacheBytes = 512LL * 1024 * 1024; // snapshots of all comps on disk

// Where the Bridge writes snapshots: %TEMP%\SpatialAe\snapshots. A reply naming
// any other file is refused, so a bad reply cannot make SpatialAe read (or
// delete) an arbitrary file.
QString bridgeSnapshotDir()
{
    return QDir::cleanPath(QDir(QDir::tempPath()).filePath(QStringLiteral("SpatialAe/snapshots")));
}

bool isBridgeSnapshot(const QString &path)
{
    const QFileInfo info(path);
    return info.suffix().compare(QLatin1String("png"), Qt::CaseInsensitive) == 0 &&
           QDir::cleanPath(info.absolutePath()).compare(bridgeSnapshotDir(), Qt::CaseInsensitive) == 0;
}

QThreadPool &storePool()
{
    static QThreadPool pool;
    pool.setMaxThreadCount(1);
    return pool;
}

// Layers After Effects can render pixels for.
bool hasPixels(const sync::AeLayer &l)
{
    if (l.id <= 0 || l.guide || l.adjustment)
        return false;
    switch (l.kind) {
    case sync::AeLayerKind::Av: return !l.isNull && (!l.source || !l.source->missing);
    case sync::AeLayerKind::Text:
    case sync::AeLayerKind::Shape: return true;
    default: return false;
    }
}

} // namespace

ViewportAssets::ViewportAssets(SceneViewModel &scene, ae::AeRouter *router, QObject *parent)
    : QObject(parent), m_scene(scene), m_router(router), m_layerItems(new AssetItemModel(this)),
      m_modelItems(new AssetItemModel(this))
{
    if (m_router)
        connect(m_router, &ae::AeRouter::changed, this, &ViewportAssets::statusChanged);
}

ViewportAssets::~ViewportAssets()
{
    ++m_generation; // late worker results are dropped
}

bool ViewportAssets::canRefresh() const
{
    return m_router && m_router->canRequest(QString::fromLatin1(ipc::method::kRenderLayerFrame)) &&
           m_scene.hasScene() && m_scene.shownComp().comp.id > 0;
}

void ViewportAssets::setMaxSize(int pixels)
{
    pixels = std::clamp(pixels, 64, 2048);
    if (pixels == m_maxSize)
        return;
    m_maxSize = pixels;
    emit maxSizeChanged();
}

void ViewportAssets::setCacheDirectory(const QString &dir)
{
    cancelRefresh();
    const QString use = dir.isEmpty() ? QDir(QDir::tempPath()).filePath(QStringLiteral("SpatialAe/textures-test")) : dir;
    QString why;
    if (!m_cache.open(use, &why))
        qCWarning(lcAssets, "%s", qUtf8Printable(why));
    else if (!why.isEmpty())
        qCInfo(lcAssets, "%s", qUtf8Printable(why));
    emit texturesChanged();
}

QString ViewportAssets::compKey() const
{
    if (!m_scene.hasScene() || m_scene.shownComp().comp.id <= 0)
        return {};
    const auto project = sync::projectOf(m_scene.shownComp().comp);
    return assets::TextureCache::compKey(project ? project->path : QString(), m_scene.shownComp().comp.id);
}

std::optional<scene::LayerTexture> ViewportAssets::textureFor(qint64 layerId) const
{
    const QString key = compKey();
    return key.isEmpty() ? std::nullopt : m_cache.entry(key, layerId);
}

void ViewportAssets::setStatus(const QString &text)
{
    if (text == m_status)
        return;
    m_status = text;
    emit statusChanged();
}

void ViewportAssets::setTextured(bool on)
{
    if (on == m_textured)
        return;
    m_textured = on;
    m_failedModels.clear(); // switching the view tries failed files again
    emit texturedChanged();
    sceneShown();
}

void ViewportAssets::sceneShown()
{
    QList<AssetItemModel::Item> layers, models;
    QSet<scene::ObjectId> texturedIds, shownModels;
    if (m_textured && m_scene.hasScene()) {
        const scene::SceneData &s = m_scene.scene();
        // After Effects draws the stack from the bottom up: a 2D layer below
        // every 3D layer is behind them all, one above every 3D layer is in
        // front, wherever they are in depth.
        const QSet<scene::ObjectId> &generated = m_scene.hiddenObjects();
        QHash<scene::ObjectId, int> stack; // 1 = top
        int first3D = 0, last3D = 0, place = 0;
        for (const sync::AeLayer &l : m_scene.shownComp().layers) {
            const scene::ObjectId id = m_scene.objectForLayer(l.id);
            stack.insert(id, ++place);
            const scene::SceneObject *o = s.object(id);
            if (o && o->is3D && o->visible && !generated.contains(id) &&
                (o->type == scene::ObjectType::Layer || o->type == scene::ObjectType::Model)) {
                first3D = first3D == 0 ? place : first3D;
                last3D = place;
            }
        }
        for (const scene::ObjectId id : s.depthFirstOrder()) {
            const scene::SceneObject *o = s.object(id);
            if (!o || !o->visible)
                continue;
            if (const auto *d = std::get_if<scene::LayerData>(&o->data); d && (o->is3D || m_scene.show2DLayers()) && !d->texture.isEmpty()) {
                AssetItemModel::Item item{o->sync.hostLayerId, static_cast<qint64>(id.value), d->texture.file, {}, 0};
                if (!o->is3D) {
                    item.order = stack.value(id);
                    item.placement = item.order > last3D    ? QStringLiteral("behind")
                                     : item.order < first3D ? QStringLiteral("front")
                                                            : QStringLiteral("plane");
                }
                layers.append(item);
                texturedIds.insert(id);
            } else if (const auto *m = std::get_if<scene::ModelData>(&o->data);
                       m && !m->assetPath.isEmpty() && !m_failedModels.contains(m->assetPath)) {
                models.append({o->sync.hostLayerId, static_cast<qint64>(id.value), m->assetPath});
                shownModels.insert(id);
            }
        }
    }
    m_texturedIds = texturedIds;
    m_shownModels = shownModels;
    const bool layersChanged = m_layerItems->sync(layers);
    const bool modelsChanged = m_modelItems->sync(models);
    const bool front = std::any_of(layers.cbegin(), layers.cend(), [](const AssetItemModel::Item &i) {
        return i.placement == QLatin1String("front");
    });
    if (layersChanged || modelsChanged || front != m_pictureInFront) {
        m_pictureInFront = front;
        emit itemsChanged();
    }

    // The first switch to Textured for a comp without snapshots fetches them.
    const QString key = compKey();
    if (m_textured && !key.isEmpty() && !m_cache.hasComp(key) && !m_autoRefreshed.contains(key) && canRefresh() &&
        !refreshing()) {
        m_autoRefreshed.insert(key);
        refreshTextures();
    } else if (m_textured && !key.isEmpty() && !m_cache.hasComp(key) && !canRefresh() && !refreshing()) {
        setStatus(tr("No layer snapshots yet: connect After Effects (with the SpatialAe Bridge) and click Refresh "
                     "Textures"));
    }
}

bool ViewportAssets::wantsSnapshot(const sync::AeLayer &layer) const
{
    return hasPixels(layer) && (layer.is3D || m_scene.show2DLayers());
}

void ViewportAssets::flatLayersToggled()
{
    if (!m_textured)
        return;
    sceneShown();
    if (m_scene.show2DLayers() && canRefresh() && !refreshing() && m_cache.hasComp(compKey()))
        refreshTextures(true);
}

QString ViewportAssets::refreshTextures(bool missingOnly)
{
    if (refreshing())
        return tr("textures are being refreshed");
    if (!canRefresh()) {
        const QString why = !m_scene.hasScene() || m_scene.shownComp().comp.id <= 0
                                ? tr("read a comp from After Effects first")
                                : tr("After Effects is not connected, or its SpatialAe Bridge is older than this "
                                     "feature (install the new Bridge)");
        setStatus(tr("Textures cannot be refreshed: %1").arg(why));
        return why;
    }
    QList<qint64> queue;
    for (const sync::AeLayer &l : m_scene.shownComp().layers) {
        if (wantsSnapshot(l) && !(missingOnly && textureFor(l.id)))
            queue.append(l.id);
    }
    if (queue.isEmpty() && missingOnly)
        return {};
    if (queue.isEmpty()) {
        setStatus(tr("No layers with pixels to snapshot"));
        return tr("no layers with pixels");
    }
    ++m_generation;
    m_queue = queue;
    m_runComp = compKey();
    m_runCompId = m_scene.shownComp().comp.id;
    m_runTotal = static_cast<int>(queue.size());
    m_runDone = 0;
    m_runFailures.clear();
    qCInfo(lcAssets, "refreshing %d layer snapshots (max %d px)", m_runTotal, m_maxSize);
    next();
    return {};
}

void ViewportAssets::cancelRefresh()
{
    if (!refreshing())
        return;
    ++m_generation;
    m_queue.clear();
    m_inFlight = 0;
    setStatus(tr("Texture refresh canceled (%1 of %2 done)").arg(m_runDone).arg(m_runTotal));
    emit statusChanged();
}

void ViewportAssets::next()
{
    if (m_queue.isEmpty()) {
        finishRun();
        return;
    }
    if (!m_router || !m_router->canRequest(QString::fromLatin1(ipc::method::kRenderLayerFrame))) {
        m_runFailures << tr("After Effects disconnected");
        m_queue.clear();
        finishRun();
        return;
    }
    const qint64 layerId = m_queue.takeFirst();
    m_inFlight = layerId;
    setStatus(tr("Refreshing textures: %1 of %2").arg(m_runDone + 1).arg(m_runTotal));
    ipc::Json params(ipc::Json::Object{});
    params.set("compId", static_cast<std::int64_t>(m_runCompId));
    params.set("layerId", static_cast<std::int64_t>(layerId));
    params.set("maxSize", static_cast<std::int64_t>(m_maxSize));
    const quint64 generation = m_generation;
    m_router->request(
        QString::fromLatin1(ipc::method::kRenderLayerFrame), params, this,
        [this, generation, layerId](const ipc::Message &response, qint64) {
            if (response.isError()) {
                onRendered(generation, layerId, {},
                           QStringLiteral("%1: %2")
                               .arg(QString::fromLatin1(ipc::errorCodeName(*response.errorCode)),
                                    QString::fromStdString(response.errorMessage)));
                return;
            }
            const ipc::Json &r = response.result;
            QJsonObject o{{QStringLiteral("path"), QString::fromStdString(r["path"].asString())},
                          {QStringLiteral("width"), r["width"].asNumber()},
                          {QStringLiteral("height"), r["height"].asNumber()}};
            QJsonArray rect;
            for (const ipc::Json &v : r["rect"].isArray() ? r["rect"].asArray() : ipc::Json::Array{})
                rect.append(v.asNumber());
            o.insert(QStringLiteral("rect"), rect);
            onRendered(generation, layerId, o, {});
        },
        kRenderTimeoutMs);
}

void ViewportAssets::onRendered(quint64 generation, qint64 layerId, const QJsonObject &result, const QString &error)
{
    if (generation != m_generation)
        return;
    const auto fail = [&](const QString &why) {
        qCWarning(lcAssets, "snapshot of layer %lld failed: %s", static_cast<long long>(layerId), qUtf8Printable(why));
        m_runFailures << tr("layer %1: %2").arg(layerId).arg(why);
        ++m_runDone;
        m_inFlight = 0;
        next();
    };
    if (!error.isEmpty())
        return fail(error);
    const QString temp = result.value(QStringLiteral("path")).toString();
    const QJsonArray rect = result.value(QStringLiteral("rect")).toArray();
    if (!isBridgeSnapshot(temp))
        return fail(tr("the Bridge named a file outside its snapshot folder"));
    if (rect.size() != 4)
        return fail(tr("the Bridge sent no image rectangle"));
    scene::LayerTexture t;
    t.left = rect[0].toDouble();
    t.top = rect[1].toDouble();
    t.right = rect[2].toDouble();
    t.bottom = rect[3].toDouble();
    if (!(t.right > t.left) || !(t.bottom > t.top) || !std::isfinite(t.right) || !std::isfinite(t.bottom)) {
        QFile::remove(temp);
        return fail(tr("the Bridge sent an empty image rectangle"));
    }
    t.takenAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QString target = m_cache.newFilePath(m_runComp, layerId);
    if (target.isEmpty()) {
        QFile::remove(temp);
        return fail(tr("the texture cache folder cannot be written"));
    }
    // Decode and re-encode (compressed) off the UI thread.
    QPointer<ViewportAssets> self(this);
    const QString comp = m_runComp;
    storePool().start([self, generation, comp, layerId, temp, target, t]() mutable {
        QString why;
        QImageReader reader(temp);
        reader.setAllocationLimit(64);
        QImage image = reader.read();
        if (image.isNull()) {
            why = QStringLiteral("the snapshot could not be read: %1").arg(reader.errorString());
        } else {
            t.pixelWidth = image.width();
            t.pixelHeight = image.height();
            t.file = target;
            if (!image.save(target, "PNG"))
                why = QStringLiteral("the snapshot could not be saved to the cache");
        }
        QFile::remove(temp);
        QMetaObject::invokeMethod(
            qApp, [self, generation, comp, layerId, t, why] {
                if (self)
                    self->stored(generation, comp, layerId, t, why);
            },
            Qt::QueuedConnection);
    });
}

void ViewportAssets::stored(quint64 generation, const QString &compKey, qint64 layerId,
                            const scene::LayerTexture &texture, const QString &error)
{
    if (generation != m_generation) {
        QFile::remove(texture.file);
        return;
    }
    if (!error.isEmpty()) {
        m_runFailures << tr("layer %1: %2").arg(layerId).arg(error);
        QFile::remove(texture.file);
    } else if (!m_cache.put(compKey, layerId, texture)) {
        m_runFailures << tr("layer %1: the cache refused the snapshot").arg(layerId);
        QFile::remove(texture.file);
    } else {
        emit texturesChanged(); // shown as soon as each arrives
    }
    ++m_runDone;
    m_inFlight = 0;
    next();
}

void ViewportAssets::finishRun()
{
    m_inFlight = 0;
    if (const int gone = m_cache.trim(kMaxCacheBytes, m_runComp); gone > 0)
        qCInfo(lcAssets, "texture cache over its limit: deleted the snapshots of %d older comps", gone);
    QString why;
    if (!m_cache.save(&why))
        qCWarning(lcAssets, "%s", qUtf8Printable(why));
    const int ok = m_runDone - static_cast<int>(m_runFailures.size());
    if (m_runFailures.isEmpty())
        setStatus(tr("Textures refreshed: %1 layer%2").arg(ok).arg(ok == 1 ? QString() : QStringLiteral("s")));
    else
        setStatus(tr("Textures refreshed: %1 of %2; %3 failed (%4)")
                      .arg(ok)
                      .arg(m_runTotal)
                      .arg(m_runFailures.size())
                      .arg(m_runFailures.first()));
    for (const QString &f : std::as_const(m_runFailures))
        qCInfo(lcAssets, "snapshot problem: %s", qUtf8Printable(f));
    emit statusChanged();
}

void ViewportAssets::clearCache()
{
    cancelRefresh();
    m_cache.clearAll();
    m_cache.save();
    m_autoRefreshed.clear();
    CachedTexture::clearMemoryCache();
    setStatus(tr("Texture cache cleared"));
    emit texturesChanged();
}

void ViewportAssets::modelFinished(const QString &file, bool ok, const QString &error)
{
    emit modelReported(file, ok, error);
    if (ok) {
        m_failedModels.remove(file);
        logAeModelSize(file);
        return;
    }
    if (m_failedModels.value(file) == error && m_failedModels.contains(file))
        return;
    m_failedModels.insert(file, error);
    setStatus(tr("%1 cannot be shown (%2); its box is shown instead").arg(QFileInfo(file).fileName(), error));
    // Its box comes back. Later: this is called by the model node that the
    // update removes.
    QMetaObject::invokeMethod(this, &ViewportAssets::texturesChanged, Qt::QueuedConnection);
}

// What After Effects reports for the layers that show this file, beside the
// size SpatialAe gives it. The SDK has no call for the Object Scale in a model's
// Model Settings: a ratio other than 1 here points to it.
void ViewportAssets::logAeModelSize(const QString &file) const
{
    if (!m_scene.hasScene())
        return;
    const auto numbers = [](const QList<double> &v) {
        QStringList out;
        for (const double x : v)
            out << QString::number(x, 'f', 3);
        return out.isEmpty() ? QStringLiteral("not reported") : out.join(QStringLiteral(", "));
    };
    for (const sync::AeLayer &l : m_scene.shownComp().layers) {
        if (l.kind != sync::AeLayerKind::Model3D || !l.source || l.source->path != file)
            continue;
        const math::Vec3 box = assets::modelLocalBox(file).size();
        QString bounds = QStringLiteral("not reported");
        if (l.bounds) {
            const std::array<double, 4> &b = *l.bounds;
            bounds = numbers({b[0], b[1], b[2], b[3]});
            if (box.x > 0.0 && box.y > 0.0)
                bounds += QStringLiteral(" (AE / SpatialAe: width %1, height %2)")
                              .arg((b[2] - b[0]) / box.x, 0, 'f', 4)
                              .arg((b[3] - b[1]) / box.y, 0, 'f', 4);
        }
        qCInfo(lcAssets).noquote() << QStringLiteral("After Effects model layer %1: Scale %2 %, Anchor Point %3, source "
                                                     "%4 x %5, bounds %6; SpatialAe box %7")
                                          .arg(l.id)
                                          .arg(numbers(l.scale.value), numbers(l.anchorPoint.value))
                                          .arg(l.source->width)
                                          .arg(l.source->height)
                                          .arg(bounds, numbers({box.x, box.y, box.z}));
    }
}

QVariantMap ViewportAssets::layerInfo(qint64 objectId) const
{
    QVariantMap out;
    if (!m_scene.hasScene() || objectId <= 0)
        return out;
    const scene::SceneObject *o = m_scene.scene().object(scene::ObjectId{static_cast<quint64>(objectId)});
    if (!o)
        return out;
    if (const auto *d = std::get_if<scene::LayerData>(&o->data)) {
        out.insert(QStringLiteral("hasTexture"), !d->texture.isEmpty());
        if (!d->texture.isEmpty()) {
            out.insert(QStringLiteral("size"),
                       QStringLiteral("%1 \u00d7 %2").arg(d->texture.pixelWidth).arg(d->texture.pixelHeight));
            out.insert(QStringLiteral("takenAt"),
                       QDateTime::fromString(d->texture.takenAt, Qt::ISODate).toString(QStringLiteral("d MMM HH:mm")));
        }
        out.insert(QStringLiteral("extrusion"), d->extrusionDepth);
    } else if (const auto *m = std::get_if<scene::ModelData>(&o->data)) {
        out.insert(QStringLiteral("modelFile"), m->assetPath);
        out.insert(QStringLiteral("modelProblem"), m_failedModels.value(m->assetPath));
    }
    return out;
}

} // namespace spatialae::ui
