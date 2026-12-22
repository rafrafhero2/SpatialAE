#pragma once

// Keeping SpatialAe's copy of an After Effects comp in step with AE without
// re-reading everything (docs/sync.md).
//
// The Bridge (or the CEP panel) answers ae.compState with one fingerprint
// per layer and one for the comp record: a hash of everything ae.readComp
// sends for it, except the layer's stack position. SpatialAe keeps the
// fingerprints of its last read in the records themselves ("fp"), so
// comparing the two says exactly which layers changed, appeared or went
// away. Only those are read again (ae.readComp with "layerIds") and merged
// into the last read; the merge is then parsed and validated like any read.
//
// Pure functions: no I/O, no Qt objects beyond JSON and strings.

#include "Sync/AeCompSnapshot.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>

namespace spatialae::sync {

// Which AE project a read came from. Item and layer ids are unique only
// inside one project, so ids from an earlier read are reused only when the
// project is the same.
struct AeProjectIdentity
{
    QString name;
    QString path; // empty: never saved
    bool operator==(const AeProjectIdentity &) const = default;
};

// The project a comp was read from (the "project" member of its record);
// nullopt for reads from Bridges that do not send it.
std::optional<AeProjectIdentity> projectOf(const AeComp &comp);

// Saved projects compare by file path (case-insensitive, as on Windows);
// unsaved ones (no path) by name, which is weaker: AE names every new
// project "Untitled Project.aep". Unknown identities never match.
bool sameProject(const std::optional<AeProjectIdentity> &a, const std::optional<AeProjectIdentity> &b);

// An ae.compState answer.
struct AeCompState
{
    bool projectOpen = false;
    AeProjectIdentity project;
    qint64 activeCompId = 0; // 0: the active item is not a comp
    bool hasComp = false;    // false: the comp asked for does not exist
    qint64 compId = 0;
    QString compName;
    QString compFp;
    QList<qint64> layerIds; // stack order, index 0 first
    QStringList layerFps;   // same order
    double readMs = 0.0;    // AE main-thread time spent answering
};

struct AeCompStateParse
{
    std::optional<AeCompState> state;
    QString error;
};

// Validates an ae.compState result: ids unique and positive, fingerprints
// present, layer count consistent.
AeCompStateParse parseAeCompState(const QJsonObject &json);

enum class AeSyncAction {
    None,           // SpatialAe's read matches AE
    ReadLayers,     // read `layerIds` (possibly none: the comp record only) and merge
    ReadAll,        // read the whole comp again
    CompGone,       // the comp no longer exists in AE
    ProjectChanged, // AE has another project open
    NoProject,      // AE has no project open
};

struct AeSyncPlan
{
    AeSyncAction action = AeSyncAction::None;
    qint64 compId = 0;
    QList<qint64> layerIds; // ReadLayers: changed and new layers, stack order
    int removed = 0;        // layers SpatialAe has that AE no longer has
    bool reordered = false;
    bool compChanged = false; // the comp record changed (settings or current time)
    QString reason;           // for the log
};

// What to read so that `known` (SpatialAe's last read) matches `state` again.
// More than `maxLayerIds` changed layers, a read without fingerprints or
// another comp make it ReadAll.
AeSyncPlan planSync(const AeCompSnapshot &known, const AeCompState &state, int maxLayerIds = 100);

struct AeMergeResult
{
    QJsonObject data; // {"comp", "layers"}: ready for parseAeComp
    QString error;    // non-empty: the page does not fit; read the whole comp
};

// Joins an ae.readComp answer for `plan.layerIds` into `known`: unchanged
// layers keep their records (moved to their new stack position), changed and
// new ones come from `page`, removed ones are dropped. Refuses (error) when
// AE changed again in a way the page and `state` do not agree on; the caller
// then reads the whole comp.
AeMergeResult mergeLayerRead(const AeCompSnapshot &known, const AeCompState &state, const QJsonObject &page);

// What changed between two reads of the same comp, for the user and the log.
struct AeSyncDelta
{
    bool compSettingsChanged = false; // name, size, frame rate, duration, ...
    bool timeChanged = false;         // AE's current time
    QList<qint64> added;
    QList<qint64> removed;
    QList<qint64> renamed;
    QList<qint64> reparented;
    QList<qint64> changed; // anything else in the layer record (values, keys, flags, ...)
    bool reordered = false;

    [[nodiscard]] bool empty() const
    {
        return !compSettingsChanged && !timeChanged && added.isEmpty() && removed.isEmpty() && renamed.isEmpty() &&
               reparented.isEmpty() && changed.isEmpty() && !reordered;
    }
    // Layers added, removed, renamed, reparented or moved: the hierarchy changes.
    [[nodiscard]] bool structural() const
    {
        return !added.isEmpty() || !removed.isEmpty() || !renamed.isEmpty() || !reparented.isEmpty() || reordered;
    }
};

AeSyncDelta diffSnapshots(const AeCompSnapshot &before, const AeCompSnapshot &after);

// One line per kind of change, naming layers ("“Card A” renamed to “Card B”",
// "“Null 1” deleted", ...). At most `maxNames` names per line.
QStringList describeDelta(const AeSyncDelta &delta, const AeCompSnapshot &before, const AeCompSnapshot &after,
                          int maxNames = 3);

} // namespace spatialae::sync
