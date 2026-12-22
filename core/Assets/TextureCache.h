#pragma once

// On-disk cache of layer snapshots for the textured viewport
// (docs/textured-view.md).
//
// Layout under the cache folder (normally <data>/textures):
//   index.json             which snapshot belongs to which layer
//   <compKey>/l<id>-<n>.png  the images (straight alpha, at most 2048 px)
// A comp is identified by its project path and AE item id (compKey), a
// layer by its AE layer id. Entries are replaced only when a new snapshot
// arrives; nothing here talks to After Effects or decodes images.
//
// Qt Core only. Not thread safe: use from one thread.

#include "Scene/SceneTypes.h"

#include <QtCore/QHash>
#include <QtCore/QMap>
#include <QtCore/QString>

#include <optional>

namespace spatialae::assets {

class TextureCache
{
public:
    // Reads <dir>/index.json (a missing index is an empty cache). Entries
    // whose file is missing or outside `dir`, or whose values are invalid,
    // are dropped (`why` says how many). False only when `dir` is unusable.
    bool open(const QString &dir, QString *why = nullptr);
    [[nodiscard]] QString directory() const { return m_dir; }
    [[nodiscard]] bool isOpen() const { return !m_dir.isEmpty(); }

    static QString compKey(const QString &projectPath, qint64 compId);

    [[nodiscard]] std::optional<scene::LayerTexture> entry(const QString &compKey, qint64 layerId) const;
    [[nodiscard]] bool hasComp(const QString &compKey) const;
    [[nodiscard]] int entryCount(const QString &compKey) const;
    // Changes on every put / remove / clear.
    [[nodiscard]] quint64 revision() const { return m_revision; }

    // Where to store a new snapshot of this layer (the folder is created).
    QString newFilePath(const QString &compKey, qint64 layerId);
    // Records a snapshot; the file must be inside the cache folder. The
    // layer's previous file is deleted. False (nothing changed) otherwise.
    bool put(const QString &compKey, qint64 layerId, const scene::LayerTexture &texture);
    // Forgets one layer's snapshot and deletes its file.
    void remove(const QString &compKey, qint64 layerId);
    // Deletes every snapshot of a comp, or of every comp.
    void clearComp(const QString &compKey);
    void clearAll();
    // Deletes whole comps, the longest not refreshed first, until the files
    // take at most `maxBytes`; `keepComp` always stays. Snapshots can be made
    // again from After Effects. Returns how many comps were deleted.
    int trim(qint64 maxBytes, const QString &keepComp);
    // Writes index.json atomically.
    bool save(QString *why = nullptr) const;

    // Inside the cache folder (after resolving . and ..).
    [[nodiscard]] bool isInside(const QString &path) const;

private:
    QString m_dir;
    QHash<QString, QMap<qint64, scene::LayerTexture>> m_comps;
    quint64 m_revision = 0;
    quint64 m_counter = 0;
};

} // namespace spatialae::assets
