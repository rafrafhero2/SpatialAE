#pragma once

// The textured view's state and assets (docs/textured-view.md): the shading
// mode, layer snapshots from After Effects and model files.
//
// - Cards (default): the wireframe and flat cards the viewport always drew;
//   nothing here is loaded, requested or shown.
// - Textured: layers with a cached snapshot show it on their plane, models
//   show their file with PBR materials under a neutral studio light.
//
// Snapshots come only when the user asks: Refresh Textures, the toolbar
// Refresh while in Textured mode, or the first switch to Textured mode for a
// comp that has none yet. Never on scrubbing, playback or navigation. One
// layer is rendered at a time (ae.renderLayerFrame), so After Effects gets
// its main thread back between layers; the PNG is re-encoded into the cache
// on a worker thread.

#include "AssetItemModel.h"
#include "Assets/TextureCache.h"
#include "Scene/ObjectId.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>
#include <QtQml/qqmlregistration.h>

#include <optional>

namespace spatialae::ae {
class AeRouter;
}
namespace spatialae::scene {
class SceneData;
}
namespace spatialae::sync {
struct AeLayer;
}

namespace spatialae::ui {

class SceneViewModel;

class ViewportAssets : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("owned by SceneViewModel")
    Q_PROPERTY(bool textured READ textured WRITE setTextured NOTIFY texturedChanged)
    // The snapshot planes and the models shown (roles objectId, file).
    // Empty in Cards mode.
    Q_PROPERTY(AssetItemModel *layerItems READ layerItems CONSTANT)
    Q_PROPERTY(AssetItemModel *modelItems READ modelItems CONSTANT)
    // A 2D snapshot is composited in front of the 3D layers.
    Q_PROPERTY(bool pictureInFront READ pictureInFront NOTIFY itemsChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY statusChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    // After Effects can render snapshots now (the Bridge lists ae.renderLayerFrame).
    Q_PROPERTY(bool canRefresh READ canRefresh NOTIFY statusChanged)
    Q_PROPERTY(int maxSize READ maxSize WRITE setMaxSize NOTIFY maxSizeChanged)

public:
    explicit ViewportAssets(SceneViewModel &scene, ae::AeRouter *router, QObject *parent = nullptr);
    ~ViewportAssets() override;

    [[nodiscard]] bool textured() const { return m_textured; }
    void setTextured(bool on);
    [[nodiscard]] AssetItemModel *layerItems() const { return m_layerItems; }
    [[nodiscard]] AssetItemModel *modelItems() const { return m_modelItems; }
    [[nodiscard]] bool pictureInFront() const { return m_pictureInFront; }
    [[nodiscard]] bool refreshing() const { return !m_queue.isEmpty() || m_inFlight != 0; }
    [[nodiscard]] QString status() const { return m_status; }
    [[nodiscard]] bool canRefresh() const;
    [[nodiscard]] int maxSize() const { return m_maxSize; }
    void setMaxSize(int pixels);

    // <dir>/textures; empty: a temporary folder (test runs).
    void setCacheDirectory(const QString &dir);
    [[nodiscard]] const assets::TextureCache &cache() const { return m_cache; }

    // Asks After Effects for a snapshot of every layer with pixels in the
    // shown comp (2D layers only while they are shown). `missingOnly`: those
    // without one. Returns why it cannot start (empty when started).
    Q_INVOKABLE QString refreshTextures(bool missingOnly = false);
    Q_INVOKABLE void cancelRefresh();
    // Deletes every cached snapshot (all comps) and the decoded images.
    Q_INVOKABLE void clearCache();
    // A loaded model reports back: failed files fall back to their box.
    Q_INVOKABLE void modelFinished(const QString &file, bool ok, const QString &error);
    // Texture facts for the Inspector: {has, size, takenAt, extrusion}.
    Q_INVOKABLE QVariantMap layerInfo(qint64 objectId) const;

    // --- For SceneViewModel ------------------------------------------------
    // The snapshot cached for an After Effects layer of the shown comp.
    [[nodiscard]] std::optional<scene::LayerTexture> textureFor(qint64 layerId) const;
    // After the scene was rebuilt: recompute what is shown (cheap; emits
    // only when the sets change). First switch: starts a refresh.
    void sceneShown();
    // 2D layers were shown or hidden: in Textured mode, showing them fetches
    // the snapshots they lack.
    void flatLayersToggled();
    // Objects drawn without their flat card / box (SceneDrawing options).
    [[nodiscard]] const QSet<scene::ObjectId> &texturedObjects() const { return m_texturedIds; }
    [[nodiscard]] const QSet<scene::ObjectId> &shownModels() const { return m_shownModels; }
    // The shown comp's cache key ("" without a comp).
    [[nodiscard]] QString compKey() const;

signals:
    void texturedChanged();
    void itemsChanged();
    void statusChanged();
    void maxSizeChanged();
    // A model file was loaded (ok) or failed (its box is shown).
    void modelReported(const QString &file, bool ok, const QString &error);
    // The cached snapshots changed: the scene must stamp them again.
    void texturesChanged();

private:
    void setStatus(const QString &text);
    void next();
    void onRendered(quint64 generation, qint64 layerId, const QJsonObject &result, const QString &error);
    void stored(quint64 generation, const QString &compKey, qint64 layerId, const scene::LayerTexture &texture,
                const QString &error);
    void finishRun();

    [[nodiscard]] bool wantsSnapshot(const sync::AeLayer &layer) const;
    void logAeModelSize(const QString &file) const;

    SceneViewModel &m_scene;
    QPointer<ae::AeRouter> m_router;
    assets::TextureCache m_cache;
    bool m_textured = false;
    bool m_pictureInFront = false;
    int m_maxSize = 1024;
    AssetItemModel *m_layerItems; // children of this
    AssetItemModel *m_modelItems;
    QSet<scene::ObjectId> m_texturedIds;
    QSet<scene::ObjectId> m_shownModels;
    QHash<QString, QString> m_failedModels; // file -> why
    QSet<QString> m_autoRefreshed;          // comps refreshed on their first switch
    QString m_status;

    // The refresh run.
    QList<qint64> m_queue;
    qint64 m_inFlight = 0;
    QString m_runComp;
    qint64 m_runCompId = 0;
    quint64 m_generation = 0;
    int m_runTotal = 0;
    int m_runDone = 0;
    QStringList m_runFailures;
};

} // namespace spatialae::ui
