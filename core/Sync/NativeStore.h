#pragma once

// Where SpatialAe keeps its native layers (camera rigs and their parts,
// docs/decisions/0002, D1 and D7): one file per comp, named by a random
// SpatialAe comp id (UUID), never by a project path or an AE item id alone.
//
// <dir>/<uuid>.json holds the layers (in the form parseNativeLayer reads)
// and a fingerprint of the comp they belong to. Writes are atomic
// (QSaveFile) and the previous version is kept as <uuid>.json.bak; a file
// that cannot be read falls back to its backup. Nothing is ever deleted
// automatically.
//
// Finding a comp's data (until the Bridge can tag comps, D7):
//   - a saved project: the same project file, comp item id, size and pixel
//     aspect. A renamed comp keeps its data; a duplicated comp (new item
//     id) and a project saved under another name do not attach on their
//     own: the data is listed as unattached and the user attaches it.
//   - an unsaved project: only within this SpatialAe session (comp ids restart
//     in every new project, so nothing is matched across sessions).

#include "Sync/AeCompSnapshot.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QMap>
#include <QtCore/QStringList>
#include <QtCore/QString>

#include <optional>

namespace spatialae::sync {

struct NativeCompFingerprint
{
    QString projectPath; // empty: an unsaved project
    QString projectName;
    qint64 compId = 0;
    QString compName;
    int width = 0;
    int height = 0;
    double pixelAspect = 1.0;
    double frameRate = 0.0;

    static NativeCompFingerprint of(const AeComp &comp);
    // Same comp, as far as SpatialAe can tell without a tag (see above).
    [[nodiscard]] bool matches(const NativeCompFingerprint &now) const;
    [[nodiscard]] QJsonObject toJson() const;
    static NativeCompFingerprint fromJson(const QJsonObject &json);
};

struct NativeCompData
{
    QString uuid;
    NativeCompFingerprint fingerprint;
    QList<AeLayer> layers;  // native ids, parents first
    qint64 nextId = kAeNativeIdMax; // the next id to give out (ids are never reused)
    // SpatialAe's tags of After Effects layers: rigs committed to AE (their
    // layers are AE layers now; the tags say which rig and part each is).
    QMap<qint64, QStringList> aeTags;
    QDateTime savedAt;
};

// A stored comp's data in brief (the "Unattached SpatialAe data" list).
struct NativeCompSummary
{
    QString uuid;
    NativeCompFingerprint fingerprint;
    int layerCount = 0;
    int rigCount = 0;
    QDateTime savedAt;
};

inline constexpr int kNativeStoreVersion = 1;

QJsonObject nativeCompDataToJson(const NativeCompData &data);
// Fails whole (nullopt and `error`) when any layer is invalid.
std::optional<NativeCompData> nativeCompDataFromJson(const QJsonObject &json, QString *error = nullptr);

class NativeStore
{
public:
    explicit NativeStore(QString directory = {});
    [[nodiscard]] const QString &directory() const { return m_dir; }
    [[nodiscard]] bool enabled() const { return !m_dir.isEmpty(); }

    // The data of `comp`, or an empty uuid when none is attached to it.
    [[nodiscard]] QString find(const AeComp &comp) const;
    std::optional<NativeCompData> load(const QString &uuid, QString *error = nullptr) const;
    // Writes atomically, keeping the previous file as the backup. Also
    // remembers an unsaved project's comp for this session.
    QString save(const NativeCompData &data);
    // Every stored comp, newest first.
    [[nodiscard]] QList<NativeCompSummary> list() const;
    // Gives stored data to `comp` (its fingerprint is rewritten). The comp
    // must have no layers of its own (an empty file of its own is left as
    // it is: the newer attached data wins in find()).
    QString attach(const QString &uuid, const AeComp &comp);

    static QString newUuid();

private:
    [[nodiscard]] QString pathOf(const QString &uuid) const;
    QString m_dir;
    // Unsaved projects: "<name>|<comp id>|<w>x<h>|<par>" -> uuid, this session only.
    QHash<QString, QString> m_unsaved;
};

} // namespace spatialae::sync
