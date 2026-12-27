#pragma once

#include "Camera/CameraSetup.h"
#include "Camera/RigAnimation.h"
#include "Scene/SceneDrawing.h"
#include "Sync/NativeRigs.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

class SceneViewModel;

// The camera rigs and viewport bookmarks of the comp being shown, for QML
// (core: camera::CameraRig, camera::CameraSetup).
//
// Rigs and bookmarks are SpatialAe's own: they are kept per comp in a file of
// SpatialAe's (`storagePath`, outside the AE project) and nothing here reaches
// After Effects or the scene: a rig is never an AE camera.
//
// Which camera the viewport looks through, and moving a rig with the mouse,
// is ViewportController's; this class holds the rigs, edits their values
// and draws them.
//
// Rigs are seen at the playhead (SceneViewModel::time): a rig's keyed
// values (camera::RigAnimation) are sampled there, and changing a keyed
// value, in a panel or by steering, keys it there. A camera path is a rig in
// Path mode; the path functions below take the rig's id.
class CameraRigs final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("CameraRigs is provided by ViewportController.")

    // [{id, name, mode, animated, path}] in creation order (animated: any
    // value keyed; path: a Path rig, with start and end as well).
    Q_PROPERTY(QVariantList rigs READ rigs NOTIFY rigsChanged)
    // [{id, name, number}] (number: 1-based, as the Go To Bookmark keys).
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarksChanged)
    // What a rig can aim at: [{layerId, name}], a fixed point (layerId 0) first.
    Q_PROPERTY(QVariantList targetChoices READ targetChoices NOTIFY targetChoicesChanged)
    // The presets a path can start from: [{id, name, amountLabel, unit}].
    Q_PROPERTY(QVariantList pathPresets READ pathPresets CONSTANT)
    // The path drawn with its points and handles for editing, and its
    // selected point (-1: none).
    Q_PROPERTY(QString editedPath READ editedPath WRITE setEditedPath NOTIFY editedPathChanged)
    Q_PROPERTY(int editedPoint READ editedPoint WRITE setEditedPoint NOTIFY editedPathChanged)
    // The rig the Inspector shows ("" for none; UI state shared by the
    // panels). Selecting a Path rig also edits its path.
    Q_PROPERTY(QString selectedRig READ selectedRig WRITE setSelectedRig NOTIFY selectedRigChanged)
    // Every selected rig, the one in the Inspector last. Selecting with
    // Shift and Ctrl across layers and rigs is SceneViewModel::clickItem.
    Q_PROPERTY(QStringList selectedRigs READ selectedRigs NOTIFY selectedRigChanged)
    // Why the saved rigs or bookmarks could not all be read, or empty.
    Q_PROPERTY(QString loadProblem READ loadProblem NOTIFY rigsChanged)
    // Why the stored rigs were not read, or are not being saved; empty: fine.
    Q_PROPERTY(QString storageProblem READ storageProblem NOTIFY storageProblemChanged)

public:
    explicit CameraRigs(SceneViewModel &scene, QObject *parent = nullptr);
    ~CameraRigs() override;

    [[nodiscard]] QVariantList rigs() const;
    [[nodiscard]] QVariantList bookmarks() const;
    [[nodiscard]] QVariantList targetChoices() const;
    [[nodiscard]] QString loadProblem() const { return m_loadProblem; }
    [[nodiscard]] QString storageProblem() const { return m_saveProblem.isEmpty() ? m_loadProblem : m_saveProblem; }

    // Everything about one rig, for its panel: id, name, mode, position
    // [x, y, z], pan, tilt, roll, lookAt, targetLayerId, targetPoint [x, y,
    // z], targetName, targetMissing, azimuth, elevation, distance, truck,
    // pedestal, headPan, headTilt, zoom, flyStep, angleOfView (horizontal,
    // degrees, as AE shows it), focalLength (mm, AE's 36 mm film),
    // depthOfField, focusDistance, aperture, progress, all at the playhead;
    // params: [{id, label, dimensions, unit, used, animated, keyAtTime,
    // keyCount, value, layers}] (camera::rigParams, keyed state at the
    // playhead; `value`: the value's own track as a list, the fields above
    // are with its motion layers; `layers`: [{track, name, enabled, value,
    // animated, keyAtTime, keyCount}], canStack: false for old layer rigs);
    // hasPath, animated. Empty for an unknown id.
    Q_INVOKABLE QVariantMap rig(const QString &id) const;
    // Sets one value (a name from rig(), with positionX/Y/Z and
    // targetPointX/Y/Z for the vectors; angleOfView and focalLength set the
    // zoom). Kept within range; a keyed value is keyed at the playhead.
    // Returns why not, or empty.
    Q_INVOKABLE QString setRigValue(const QString &id, const QString &field, const QVariant &value);
    // The rig's handheld shake (camera::CameraShake): "enabled", "frequency",
    // "amplitude", "rotation", "seed" or "commit" ("bake", "wiggle"). Changes
    // nothing else of the rig.
    Q_INVOKABLE QString setShakeValue(const QString &id, const QString &field, const QVariant &value);
    // --- Motion layers: more tracks stacked on a value (camera::RigMotionLayer).
    // A track is a value's id ("azimuth") or a layer of it ("azimuth#m1"); the
    // key functions below take either.
    // One number of a track, alone (not the sum): keyed at the playhead when
    // the track is keyed.
    Q_INVOKABLE QString setTrackValue(const QString &id, const QString &track, int dimension, double value);
    // Adds a layer to a value; returns its track, or empty when refused.
    Q_INVOKABLE QString addMotionLayer(const QString &id, const QString &param);
    Q_INVOKABLE QString removeMotionLayer(const QString &id, const QString &track);
    Q_INVOKABLE QString renameMotionLayer(const QString &id, const QString &track, const QString &name);
    // Off: the layer adds nothing and the next commit leaves it out.
    Q_INVOKABLE QString setMotionLayerEnabled(const QString &id, const QString &track, bool enabled);
    // Trims the unified rig layer bar's in/out points (comp seconds; outPoint
    // < 0 resets to comp duration). One undo step per drag.
    Q_INVOKABLE QString setRigSpan(const QString &id, double inPoint, double outPoint, const QString &mergeKey = {});
    // Shifts a rig's bar span and keyframes (and path start for Path rigs) by
    // `deltaSeconds` (clamped inside the comp). One undo step per drag.
    Q_INVOKABLE QString shiftRig(const QString &id, double deltaSeconds, const QString &mergeKey = {});
    // --- Commit state (kept outside undo: undoing a rig change after a
    // commit makes the rig pending again, as After Effects still holds the
    // committed state).
    // The commit wrote these rigs, as they were when it was sent.
    void markCommitted(const QList<camera::CameraRig> &rigs);
    // After Effects no longer has their layers (deleted or undone there, or
    // deleted by a commit).
    void forgetCommitted(const QStringList &ids);
    // Rigs After Effects does not hold as they are now: the next commit
    // makes (or replaces) their layers.
    [[nodiscard]] QList<camera::CameraRig> pendingCommitRigs() const;
    // Committed rigs deleted here since: the next commit deletes their
    // After Effects layers.
    [[nodiscard]] QList<camera::CameraRig> pendingDeletedRigs() const;
    [[nodiscard]] bool isCommitted(const QString &id) const { return m_committed.contains(id); }
    [[nodiscard]] QStringList committedIds() const { return m_committed.keys(); }
    // Rigs older versions kept as layers become single rigs (no undo step).
    // Those that would not look the same stay layers. True when layers were
    // taken over: the scene must be shown again.
    bool adoptNativeRigs();
    // Ids of all unified rigs currently defined for this comp.
    [[nodiscard]] QSet<QString> rigIds() const;
    // Start time (seconds) for preview playback of a rig.
    Q_INVOKABLE double rigStartTime(const QString &id) const;
    // The stopwatch of a value (camera::rigParams id): on keys its value at
    // the playhead; off removes its keys, keeping the value it has at the
    // playhead.
    Q_INVOKABLE QString setRigAnimated(const QString &id, const QString &param, bool on);
    // Adds a key at the playhead with the value there, or removes the key
    // there.
    Q_INVOKABLE QString toggleRigKey(const QString &id, const QString &param);
    // Moves the playhead to the value's previous or next key (direction
    // -1/+1); false when there is none.
    Q_INVOKABLE bool goToRigKey(const QString &id, const QString &param, int direction);
    // Another mode, seen from the same place in the same direction. Path
    // keeps the rig's path, or starts a Dolly In path from where the rig is.
    Q_INVOKABLE QString setRigMode(const QString &id, const QString &mode);
    // Aims at a layer (its AE layer id) or, with 0, at a fixed point where
    // the target is now. The camera stays where it is.
    Q_INVOKABLE QString setRigTarget(const QString &id, qint64 layerId);
    Q_INVOKABLE QString renameRig(const QString &id, const QString &name);
    Q_INVOKABLE QString duplicateRig(const QString &id);
    Q_INVOKABLE bool deleteRig(const QString &id);
    // Deletes several as one undo step; how many there were.
    int deleteRigs(const QStringList &ids);

    // Applies an animation preset to a rig: it becomes a Path rig with the
    // preset's path from where it is at the playhead, starting there.
    // `amount` NaN: the preset's default. One undo step. Returns why not.
    Q_INVOKABLE QString applyRigPreset(const QString &id, const QString &preset, double amount, double duration);
    Q_INVOKABLE double rigPresetAmount(const QString &id, const QString &preset) const;

    // --- Camera paths of Path rigs (camera::CameraPath; AE comp pixels) ---
    [[nodiscard]] static QVariantList pathPresets();
    [[nodiscard]] QString editedPath() const { return m_editedPath; }
    void setEditedPath(const QString &id);
    [[nodiscard]] int editedPoint() const { return m_editedPoint; }
    [[nodiscard]] QString selectedRig() const { return m_selectedRig; }
    [[nodiscard]] QStringList selectedRigs() const { return m_selectedRigs; }
    // Selects one rig (empty: none) and deselects the layers.
    void setSelectedRig(const QString &id);
    // Selects rigs without touching the layer selection.
    void setSelectedRigs(const QStringList &ids);
    void setEditedPoint(int index);
    // Everything about one path, for its panel: id, name, preset, start,
    // duration, end, timing ("constantSpeed"|"manual"), easeIn, easeOut,
    // aim ("target"|"perPoint"|"alongPath"), target [x, y, z], lookAhead,
    // zoom (as used: the comp's default when the path has none),
    // animateZoom, animateRoll, length (px), keyCount, and points: [{position,
    // inTangent, outTangent (as used), tangents ("auto"|"manual"|"corner"),
    // time (after the start), absoluteTime, target, zoom, roll}].
    Q_INVOKABLE QVariantMap path(const QString &id) const;
    // One value of the path: name, start, duration, timing, easeIn,
    // easeOut, aim, targetX/Y/Z, lookAhead, zoom, animateZoom, animateRoll.
    Q_INVOKABLE QString setPathValue(const QString &id, const QString &field, const QVariant &value);
    // One value of point `index`: positionX/Y/Z, inX/Y/Z, outX/Y/Z,
    // tangents, time, targetX/Y/Z, zoom, roll. Setting a handle makes the
    // point's tangents manual; setting a time makes the timing manual.
    Q_INVOKABLE QString setPointValue(const QString &id, int index, const QString &field, const QVariant &value);
    // Moves a Path/preset rig's point `index` to `absoluteTime` (comp seconds),
    // switching to manual timing so keyframes move freely without fixed duration.
    Q_INVOKABLE QString movePathPoint(const QString &id, int index, double absoluteTime, const QString &mergeKey = {});
    // A new point before `index` (half way along the path there), or after
    // the last with index = the point count.
    // The Timeline's view of a path's keys: `keys` (Position keys, in time
    // order) with, for each, the point it was (`origin`). Points left out
    // are deleted; new times and eases are written.
    QString setPathKeys(const QString &id, const QList<anim::Keyframe> &before, const QList<anim::Keyframe> &keys,
                        const QList<int> &origin, const QString &mergeKey);
    Q_INVOKABLE QString insertPoint(const QString &id, int index);
    Q_INVOKABLE QString deletePoint(const QString &id, int index);
    // Replaces the path's points with a preset's (camera::makePresetPath)
    // from its first point, its target, start and duration; `amount` NaN:
    // the preset's default. The name stays. One undo step.
    Q_INVOKABLE QString applyPreset(const QString &id, const QString &preset, double amount);
    // The preset's default amount for the path, as applyPreset() starts it.
    Q_INVOKABLE double presetAmountFor(const QString &id, const QString &preset) const;

    Q_INVOKABLE QString renameBookmark(const QString &id, const QString &name);
    Q_INVOKABLE bool deleteBookmark(const QString &id);

    // Undo. Every change to the rigs or bookmarks is a step; a value dragged
    // in the rig panel, or a rig steered in the viewport, is one step while
    // it keeps changing (less than a second between changes). Edit > Undo
    // (SceneViewModel::undoEdit) undoes whichever came last: a rig change or
    // an After Effects edit. The history is the comp's and ends with it.
    [[nodiscard]] bool canUndo() const { return !m_undo.isEmpty(); }
    // The undo::nextUndoSerial() number of the step undo() would undo (0: none).
    [[nodiscard]] quint64 lastUndoSerial() const { return m_undo.isEmpty() ? 0 : m_undo.last().serial; }
    bool undo();
    [[nodiscard]] bool canRedo() const { return !m_redo.isEmpty(); }
    [[nodiscard]] quint64 lastRedoSerial() const { return m_redo.isEmpty() ? 0 : m_redo.last().serial; }
    bool redo();

    // Rigs older versions made of SpatialAe's own layers and that could not
    // become single rigs (docs/decisions/0002). Their values are read from
    // the layers at the playhead; changes are written to the layers.
    [[nodiscard]] bool isNative(const QString &id) const { return m_native.contains(id); }
    [[nodiscard]] const sync::NativeRig *nativeRig(const QString &id) const;
    // The rig a layer belongs to (empty: none).
    Q_INVOKABLE QString rigOfLayer(qint64 layerId) const;
    // Reads the native rigs again (the scene or the playhead changed).
    void refreshNative();
    // One linear key per frame of the rig's camera from `first` to `last`.
    [[nodiscard]] camera::PathKeys bakeKeys(const camera::CameraRig &rig, double first, double last) const;

    // --- For ViewportController -----------------------------------------
    [[nodiscard]] const camera::CameraSetup &setup() const { return m_setup; }
    [[nodiscard]] const camera::CameraRig *find(const QString &id) const { return m_setup.rig(id); }
    // The rig as it is at the playhead (keyed values sampled).
    [[nodiscard]] std::optional<camera::CameraRig> rigNow(const QString &id) const;
    // A rig at the playhead as moved by the viewport or a panel (kept within
    // range): keyed values that changed are keyed at the playhead
    // (camera::rigWithEdit). `mergeKey` as remember(); empty: "steer:<id>".
    void updateRig(const camera::CameraRig &rig, const QString &mergeKey = {});
    // The keys of one rig value, and replacing them (the Timeline and Graph
    // Editor). Returns why not, or empty.
    [[nodiscard]] QList<anim::Keyframe> rigKeys(const QString &id, const QString &param) const;
    QString setRigKeys(const QString &id, const QString &param, const QList<anim::Keyframe> &keys,
                       const QString &mergeKey = {});
    [[nodiscard]] camera::PathContext pathContext() const;
    // A new rig of `mode` at a pose; returns its id.
    QString addRig(camera::RigMode mode, const math::Vec3 &position, const math::Quat &rotation,
                   double pivotDistance, double zoom);
    // Adds a whole rig (a preset), with a new id and a name of its own, as one
    // undo step; returns its id.
    QString insertRig(camera::CameraRig rig);
    QString addBookmark(const camera::CameraBookmark &bookmark); // gives it an id and a name when empty
    bool replaceBookmark(const camera::CameraBookmark &bookmark); // same id
    [[nodiscard]] const camera::CameraBookmark *bookmark(const QString &id) const;
    [[nodiscard]] math::Vec3 targetPoint(const camera::CameraRig &rig) const;
    // Where the rig is at the playhead, without its shake: what steering, mode
    // changes and presets start from.
    [[nodiscard]] camera::RigPose pose(const camera::CameraRig &rig) const;
    // The same with its shake: what is seen through it and drawn.
    [[nodiscard]] camera::RigPose shownPose(const camera::CameraRig &rig) const;
    [[nodiscard]] const camera::CameraPath *findPath(const QString &id) const { return m_setup.path(id); }
    // Adds a Path rig with the path (named after it, or "Path n"); returns
    // its id.
    QString addPath(camera::CameraPath path);
    // A path as edited by the viewport; `mergeKey` as remember().
    void updatePath(const camera::CameraPath &path, const QString &mergeKey);
    // The keys a commit writes for the path (the comp's frames and default zoom).
    [[nodiscard]] camera::PathKeys keysOf(const camera::CameraPath &path) const;
    // The camera on the path at comp time `seconds`, in SpatialAe world space, as
    // After Effects shows a two-node camera with these values (the rig's
    // keyed progress, if any, is not applied: see pose()).
    [[nodiscard]] camera::RigPose pathPose(const camera::CameraPath &path, double seconds) const;
    [[nodiscard]] math::CompFrame compFrame() const;

    // Where rigs and bookmarks are kept (a JSON file); empty: not kept.
    void setStoragePath(const QString &path);
    // The comp they belong to ("" when there is none): saves the previous
    // comp's and loads this one's.
    void setComp(const QString &key);
    [[nodiscard]] const QString &comp() const { return m_comp; }
    // Writes pending changes now.
    void flush();

    // The rigs as lines (frustum, up marker, target and the line to it), in
    // world space; `hiddenRigId` (the one looked through) is left out.
    [[nodiscard]] const viewport::VertexList &drawing() const { return m_drawing; }
    void setHiddenRig(const QString &id);
    // After the scene changed: targets on layers may have moved.
    void sceneChanged();
    // After the playhead moved: rigs with keys or paths change.
    void timeChanged();

signals:
    void rigsChanged();
    void storageProblemChanged();
    // The user switched it on (not a preset, undo or a sync).
    void depthOfFieldSwitchedOn(const QString &id);
    void bookmarksChanged();
    void targetChoicesChanged();
    void rigChanged(const QString &id); // a rig's values
    void drawingChanged();
    void undoChanged();
    void pathChanged(const QString &id); // a Path rig's path
    void editedPathChanged();
    void selectedRigChanged();

private:
    void changed(bool rigList, bool bookmarkList);
    // Replaces a stored rig as one undo step (nothing when equal).
    void replaceRig(const camera::CameraRig &next, const QString &mergeKey = {});
    // Keeps the setup as it is now as an undo step, before a change. A
    // change with the same non-empty `mergeKey` soon after joins the last
    // step instead.
    void remember(const QString &mergeKey = {});
    void rebuildDrawing();
    void load();
    [[nodiscard]] QStringList rigNames() const;

    SceneViewModel &m_scene;
    camera::CameraSetup m_setup;
    viewport::VertexList m_drawing;
    QString m_hiddenRig;
    QString m_editedPath;
    QString m_selectedRig;
    QStringList m_selectedRigs;
    void pruneSelectedRigs(); // drops rigs that are gone
    // Rigs as the last commit wrote them, by id (fly step left out).
    QMap<QString, camera::CameraRig> m_committed;
    [[nodiscard]] bool isPending(const camera::CameraRig &rig) const;
    void committedChanged();
    // The selected rig's path is the edited one (none for other modes).
    void followSelectedRig();
    int m_editedPoint = -1;
    void pathEdited(const QString &id, bool list);
    void drawPaths();
    camera::CameraPath *editablePath(const QString &id, QString *why);
    // A preset's path from a camera pose (SpatialAe world), starting at `start`
    // (NaN: the playhead), kept inside the comp (camera::fitPathSpan);
    // nothing without a comp.
    [[nodiscard]] std::optional<camera::CameraPath> presetPathFrom(const camera::RigPose &pose,
                                                                   const QString &preset, double amount,
                                                                   double duration,
                                                                   double start = qQNaN()) const;
    QString m_storagePath;
    QString m_comp;
    QString m_loadProblem;
    QString m_saveProblem;
    QTimer m_saveTimer;
    struct UndoStep
    {
        camera::CameraSetup setup; // as it was before the step
        quint64 serial = 0;
    };
    QList<UndoStep> m_undo;
    QList<UndoStep> m_redo; // undone steps, the state they undid
    bool m_restoring = false;
    QString m_changeKey; // the merge key of the change being made
    QHash<QString, sync::NativeRig> m_native;
    [[nodiscard]] camera::CameraRig now(const camera::CameraRig &stored) const;
    [[nodiscard]] math::Vec3 targetWorldOf(const camera::CameraRig &rig) const;
    void writeThrough();
    QString nativeKey(const QString &id, const QString &param, int how); // 0 toggle, 1 on, -1 off
    // Rigs still made of layers that adoptNativeRigs() left alone.
    QSet<QString> m_stuck;
    // The setup without the rigs that are still layers.
    [[nodiscard]] camera::CameraSetup keptOf(const camera::CameraSetup &setup) const;
    QString m_lastMergeKey;
    QElapsedTimer m_sinceLastChange;
    bool m_dirty = false;
};

} // namespace spatialae::ui
