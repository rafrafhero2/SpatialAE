#pragma once

#include "SceneTreeModel.h"
#include "KeyframeEditor.h"
#include "ViewportController.h"
#include "ViewportAssets.h"
#include "ImageSolids.h"
#include "FocusTools.h"
#include "Scene/SceneData.h"
#include "Gizmos/TransformGizmo.h"
#include "Scene/SceneDrawing.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeEdits.h"
#include "Sync/AePathCommit.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeTransformEdits.h"
#include "Sync/NativeRigs.h"
#include "Sync/NativeStore.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QElapsedTimer>
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <span>

namespace spatialae::ae {
class AeRouter;
class AeCompReader;
class AeCompWriter;
class AeCompWatcher;
} // namespace spatialae::ae

namespace spatialae::sync {
struct AeCompState;
struct AeSyncPlan;
} // namespace spatialae::sync

namespace spatialae::ui {

// The scene the editor shows, reading it from After Effects and committing
// edits back.
//
// Owns the SceneData (the authoritative scene in SpatialAe). Reading a comp
// replaces it with a snapshot built by spatialae::sync::importAeComp. Edits made
// in SpatialAe are pending (sync::AeEditSession): the scene shows them as a
// preview and nothing reaches After Effects until commitEdits(). A commit is
// one ae.applyEdits transaction (one AE undo step), followed by a fresh read
// that is compared with what was asked and with everything else
// (AeEditSession::verify): the Bridge's answer alone is not trusted.
//
// Live sync (docs/sync.md): an AeCompWatcher polls After Effects for
// changes and re-reads only changed layers. AE is the source of truth: its
// changes replace the read; pending edits they touch become conflicts the
// user resolves (keep mine / take AE's) before committing. Pending edits pin
// the comp: while they exist SpatialAe stays on their comp, and when that comp
// or its project is gone they are kept as stale until discarded. SpatialAe
// never writes in response to a change it reads, so no sync loop can form.
// Pending edits are saved to a recovery file and offered again after a
// restart.
//
// Presents the scene to QML: the hierarchy (tree), the inspector content for
// the selection (sections of label / value rows), the viewport drawing and
// the viewport camera (view).
class SceneViewModel final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("SceneViewModel is provided by the application.")

    Q_PROPERTY(bool hasScene READ hasScene NOTIFY sceneChanged)
    Q_PROPERTY(QString compName READ compName NOTIFY sceneChanged)
    Q_PROPERTY(QString compSummary READ compSummary NOTIFY sceneChanged)
    Q_PROPERTY(int objectCount READ objectCount NOTIFY sceneChanged)
    Q_PROPERTY(int warningCount READ warningCount NOTIFY sceneChanged)
    // The After Effects project the comp was read from (empty when unknown;
    // the path is empty for a project that was never saved).
    Q_PROPERTY(QString projectName READ projectName NOTIFY sceneChanged)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY sceneChanged)
    // The comp as read, for the timeline (read only): {duration, frameRate,
    // start, time (AE's time when read), trackCount. The tracks themselves
    // stay in C++ (timeline(), for KeyframeEditor::timelineRows): handing
    // every keyframe of a big comp to QML took longer than the edit itself.
    // tracks: [{objectId, layerId, index,
    // name, kind, inPoint, outPoint, shown, locked, edited, expression,
    // keysUnlisted, keys: [{time, props: [string], interpolation, edited}]}]},
    // tracks in AE's layer order. Times in comp seconds. keysUnlisted counts
    // keys AE reported without their times (older reads, truncated lists).
    // A key is `edited` when the base read has no identical key there.
    Q_PROPERTY(QVariantMap timeline READ timelineInfo NOTIFY sceneChanged)
    // --- SpatialAe's playhead (After Effects' current time is not changed).
    // The scene, viewport and inspector show the comp at `time`, sampled
    // from its keyframes (sync::aeSnapshotAtTime); value edits of keyed
    // properties become keys there. Snapped to frames.
    Q_PROPERTY(double time READ time NOTIFY timeChanged)
    // After Effects' current time when it was read.
    Q_PROPERTY(double readTime READ readTime NOTIFY sceneChanged)
    Q_PROPERTY(double frameDuration READ frameDuration NOTIFY sceneChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    // What the scene at `time` cannot show exactly (expressions SpatialAe does
    // not evaluate, unlisted keys, paths read without tangents), or empty.
    Q_PROPERTY(QString timeNote READ timeNote NOTIFY timeChanged)
    Q_PROPERTY(bool reading READ reading NOTIFY readingChanged)
    Q_PROPERTY(bool canRead READ canRead NOTIFY canReadChanged)
    // Result of the last read: success summary or the error.
    Q_PROPERTY(QString readStatus READ readStatus NOTIFY readStatusChanged)
    Q_PROPERTY(bool readFailed READ readFailed NOTIFY readStatusChanged)
    Q_PROPERTY(SceneTreeModel *tree READ tree CONSTANT)
    Q_PROPERTY(ViewportController *view READ view CONSTANT)
    // Keyframe selection and timing edits (Timeline, Graph Editor).
    Q_PROPERTY(KeyframeEditor *keys READ keys CONSTANT)
    // Textured view: shading mode, layer snapshots, model files.
    Q_PROPERTY(ViewportAssets *assets READ assets CONSTANT)
    // Images made into extruded 3D objects.
    Q_PROPERTY(ImageSolids *solids READ solids CONSTANT)
    // Focus plane, click-to-focus, rack focus, viewport focus aids.
    Q_PROPERTY(FocusTools *focus READ focus CONSTANT)
    Q_PROPERTY(qint64 selectedId READ selectedId NOTIFY selectionChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    // Scene object ids of the selection, the active one last.
    Q_PROPERTY(QVariantList selectedIds READ selectedObjectIds NOTIFY selectionChanged)
    // Selected layers and rigs ("obj:<id>", "rig:<id>"), the active one last.
    Q_PROPERTY(QStringList selectedItems READ selectedItems NOTIFY selectedItemsChanged)
    // The Inspector shows the selected rig rather than the layers.
    Q_PROPERTY(bool showsRig READ showsRig NOTIFY selectedItemsChanged)
    // The selection's layer switches after pending edits: true when every
    // selected layer has the switch on (menus show them checked).
    Q_PROPERTY(bool selectionVisible READ selectionVisible NOTIFY inspectorChanged)
    Q_PROPERTY(bool selectionLocked READ selectionLocked NOTIFY inspectorChanged)
    // Draw a line from each child to its parent in the viewport.
    Q_PROPERTY(bool parentLinks READ parentLinks WRITE setParentLinks NOTIFY parentLinksChanged)
    Q_PROPERTY(QString inspectorTitle READ inspectorTitle NOTIFY inspectorChanged)
    Q_PROPERTY(QString inspectorSubtitle READ inspectorSubtitle NOTIFY inspectorChanged)
    // [{title, rows: [{label, value, badges: [string], tone}]}]; tone is
    // "", "muted", "good" or "warning".
    Q_PROPERTY(QVariantList inspectorSections READ inspectorSections NOTIFY inspectorChanged)
    // Pending edits.
    Q_PROPERTY(int editCount READ editCount NOTIFY editsChanged)
    // Edit > Undo: the last pending AE edit or camera rig change, whichever
    // was made last.
    Q_PROPERTY(bool canUndoEdit READ canUndoEdit NOTIFY undoChanged)
    Q_PROPERTY(bool canRedoEdit READ canRedoEdit NOTIFY undoChanged)
    // SpatialAe's own layers (camera rigs): where they are kept, and problems.
    Q_PROPERTY(QString nativeProblem READ nativeProblem NOTIFY nativeChanged)
    Q_PROPERTY(QVariantList unattachedNative READ unattachedNative NOTIFY nativeChanged)
    Q_PROPERTY(bool canCommit READ canCommit NOTIFY editsChanged)
    Q_PROPERTY(bool committing READ committing NOTIFY editsChanged)
    Q_PROPERTY(QStringList editSummary READ editSummary NOTIFY editsChanged)
    // What Commit sends: the pending edits plus each camera rig layer not in
    // After Effects yet (docs/decisions/0002, D1: Commit copies rigs to AE).
    Q_PROPERTY(int commitCount READ commitCount NOTIFY editsChanged)
    // The last commit (or dropped edits): lines and whether all is well.
    Q_PROPERTY(QStringList commitReport READ commitReport NOTIFY editsChanged)
    Q_PROPERTY(bool commitReportOk READ commitReportOk NOTIFY editsChanged)
    // Conflicts: [{index, label, message, parent}].
    Q_PROPERTY(QVariantList conflicts READ conflicts NOTIFY editsChanged)
    Q_PROPERTY(int conflictCount READ conflictCount NOTIFY editsChanged)
    // Live sync.
    Q_PROPERTY(bool liveSync READ liveSync WRITE setLiveSync NOTIFY syncChanged)
    Q_PROPERTY(QString syncStatus READ syncStatus NOTIFY syncChanged)
    // Non-empty: the comp the pending edits belong to cannot be reached.
    Q_PROPERTY(QString staleReason READ staleReason NOTIFY syncChanged)
    // Edits saved by an earlier SpatialAe session: what they are, and whether
    // they can be restored now (the right comp is shown, no edits pending).
    Q_PROPERTY(QString recoveryOffer READ recoveryOffer NOTIFY syncChanged)
    Q_PROPERTY(bool canRestoreRecovery READ canRestoreRecovery NOTIFY syncChanged)
    // Why pending edits would not survive a crash, or could not be restored.
    Q_PROPERTY(QString recoveryProblem READ recoveryProblem NOTIFY syncChanged)

public:
    using StatusSink = std::function<void(const QString &)>;

    // `router` may be null (no After Effects connection in this process).
    explicit SceneViewModel(ae::AeRouter *router, StatusSink status = {}, QObject *parent = nullptr);
    ~SceneViewModel() override;

    [[nodiscard]] bool hasScene() const { return m_hasScene; }
    [[nodiscard]] QString compName() const;
    [[nodiscard]] QString compSummary() const;
    [[nodiscard]] int objectCount() const
    {
        return static_cast<int>(std::max<qsizetype>(0, m_scene.objectCount() - m_hiddenObjects.size()));
    }
    [[nodiscard]] const QSet<scene::ObjectId> &hiddenObjects() const { return m_hiddenObjects; }
    [[nodiscard]] int warningCount() const;
    [[nodiscard]] bool reading() const;
    [[nodiscard]] bool canRead() const;
    [[nodiscard]] QString readStatus() const { return m_readStatus; }
    [[nodiscard]] bool readFailed() const { return m_readFailed; }
    [[nodiscard]] SceneTreeModel *tree() const { return m_tree.get(); }
    [[nodiscard]] ViewportController *view() const { return m_view.get(); }
    [[nodiscard]] KeyframeEditor *keys() const { return m_keys.get(); }
    [[nodiscard]] ViewportAssets *assets() const { return m_assets.get(); }
    [[nodiscard]] ImageSolids *solids() const { return m_solids.get(); }
    // For ImageSolids: the layer an object shows (at the playhead), changes to
    // SpatialAe's own layers as one undo step (`nextId`: the id the next new
    // one takes), and selecting layers by id.
    [[nodiscard]] const sync::AeLayer *layerOfObject(qint64 objectId) const;
    QString editOwnLayers(const std::function<QString(sync::AeEditSession &, qint64 &nextId)> &edit,
                          const QString &mergeKey = {});
    void selectLayers(const QList<qint64> &layerIds);
    [[nodiscard]] FocusTools *focus() const { return m_focus.get(); }
    // A layer's Opacity at the playhead, 0-1 (1 for objects without one).
    [[nodiscard]] Q_INVOKABLE double layerOpacity(qint64 objectId) const;
    // Adds a SpatialAe layer that shows a local model file (.glb, .gltf, .obj,
    // .fbx) at the comp centre, as one undo step. It stays in SpatialAe: the
    // commit does not send it to After Effects. Returns why not, or "".
    Q_INVOKABLE QString importModel(const QUrl &file);
    // Reads the comp again and, in the textured view, refreshes its
    // snapshots once the read is done (the toolbar Refresh).
    Q_INVOKABLE void refreshAll();
    // <data>/textures for the snapshot cache ("" in test runs: a temp folder).
    void setTextureCache(const QString &directory);

    // Sets AE camera layer `layerId` so it sees what `pose` sees
    // (sync::aeMatchCamera), as pending edits that are one undo step. All or
    // nothing: when one value cannot be set, none is. Returns why not, or
    // empty. `changed` says whether any value changed; `approximate` whether
    // the rotation is only the closest one (unevenly scaled parent).
    QString matchAeCamera(qint64 layerId, const sync::AeCameraPose &pose, bool *changed = nullptr,
                          bool *approximate = nullptr);
    // Writes a camera path's keys to AE two-node camera `layerId`, or to a
    // new two-node camera named `newCameraName` when `layerId` is 0, as
    // pending edits that are one undo step (sync::planPathOnCamera). AE's
    // keys in the path's range are replaced only with `replaceInRange`.
    // Returns why not, or empty; `cameraId` gets the camera's layer id
    // (negative for a new camera until the commit), `notes` what else the
    // user should know.
    // Offset nulls (AppSettings::offsetNulls): see applyLayerChanges().
    void setOffsetNulls(bool on) { m_offsetNulls = on; }
    [[nodiscard]] bool offsetNulls() const { return m_offsetNulls; }
    QString applyCameraPath(qint64 layerId, const QString &newCameraName, const camera::PathKeys &keys,
                            bool replaceInRange, qint64 *cameraId = nullptr, QStringList *notes = nullptr);
    [[nodiscard]] qint64 selectedId() const;
    [[nodiscard]] QString projectName() const;
    [[nodiscard]] QString projectPath() const;
    [[nodiscard]] QVariantMap timeline() const { return m_timeline; }
    [[nodiscard]] QVariantMap timelineInfo() const;
    // AE-style timecode (H:MM:SS:FF) of comp seconds at the comp's frame rate.
    Q_INVOKABLE QString timecodeAt(double seconds) const;

    [[nodiscard]] double time() const { return m_sampleTime; }
    [[nodiscard]] double readTime() const;
    [[nodiscard]] double frameDuration() const;
    [[nodiscard]] bool playing() const { return m_playing; }
    void setPlaying(bool on);
    [[nodiscard]] QString timeNote() const { return m_timeNote; }
    // Moves the playhead to the frame nearest `seconds` (within the comp).
    // Refused (nothing happens) while a value or the gizmo is dragged.
    Q_INVOKABLE void setTime(double seconds);
    Q_INVOKABLE void stepFrames(int frames);
    // Back to the time After Effects was read at.
    Q_INVOKABLE void goToReadTime();
    [[nodiscard]] QString inspectorTitle() const { return m_inspectorTitle; }
    [[nodiscard]] QString inspectorSubtitle() const { return m_inspectorSubtitle; }
    [[nodiscard]] QVariantList inspectorSections() const { return m_inspectorSections; }
    [[nodiscard]] int editCount() const { return m_edits.editCount(); }
    [[nodiscard]] bool canUndoEdit() const;
    [[nodiscard]] bool canRedoEdit() const;
    [[nodiscard]] QString nativeProblem() const { return m_nativeProblem; }
    [[nodiscard]] QVariantList unattachedNative() const;
    [[nodiscard]] bool canCommit() const;
    [[nodiscard]] bool committing() const { return m_commitPhase != CommitPhase::None; }
    [[nodiscard]] QStringList editSummary() const;
    [[nodiscard]] int commitCount() const;
    [[nodiscard]] QStringList commitReport() const { return m_commitReport; }
    [[nodiscard]] bool commitReportOk() const { return m_commitReportOk; }
    [[nodiscard]] QVariantList conflicts() const;
    [[nodiscard]] int conflictCount() const { return m_edits.conflictCount(); }
    [[nodiscard]] bool liveSync() const { return m_liveSync; }
    void setLiveSync(bool on);
    [[nodiscard]] QString syncStatus() const;
    [[nodiscard]] QString staleReason() const { return m_stale; }
    [[nodiscard]] QString recoveryOffer() const;
    [[nodiscard]] bool canRestoreRecovery() const;
    [[nodiscard]] QString recoveryProblem() const { return m_recoveryProblem; }

    // Reads the comp that is active in After Effects.
    Q_INVOKABLE void readActiveComp();
    // Selects one object (0 clears the selection).
    Q_INVOKABLE void select(qint64 id);
    // How a click changes the selection.
    enum SelectMode { Replace = 0, Toggle = 1, Add = 2, Range = 3 };
    Q_ENUM(SelectMode)
    // Range: every object from the active one to `id` in hierarchy order.
    Q_INVOKABLE void selectObject(qint64 id, int mode);
    // Shift+click in a list (Scene panel, Timeline): every object from the
    // anchor (the last object clicked without Shift) to `id`, in `order`
    // (the object ids as that list shows them, top to bottom). Replaces the
    // selection, or adds to it (`add`, Ctrl+Shift). `id` becomes the active
    // object; the anchor stays. Without an anchor in `order`: `id` alone.
    Q_INVOKABLE void selectRange(qint64 id, const QVariantList &order, bool add);
    Q_INVOKABLE void selectAll();
    // One selection of layers and camera rigs, shared by the Scene panel and
    // the Timeline. Items are named "obj:<object id>" and "rig:<rig id>".
    // A click on `item`: "replace", "toggle" (Ctrl), "range" (Shift: every
    // item from the anchor, the last one clicked without Shift, to `item` in
    // `order`, the items as the list shows them) or "rangeAdd" (Ctrl+Shift).
    // The clicked item becomes the active one; keyframes are deselected.
    Q_INVOKABLE void clickItem(const QString &item, const QString &mode, const QStringList &order);
    [[nodiscard]] QStringList selectedItems() const;
    // Layers, rigs and keyframes.
    Q_INVOKABLE void clearSelection();
    [[nodiscard]] bool showsRig() const;
    [[nodiscard]] bool anySelection() const;
    // For CameraRigs: a rig was selected on its own.
    void rigSelected();
    // Selects what the view ray hits (origin and a second point on the ray,
    // world space); clears the selection when nothing is hit.
    Q_INVOKABLE void pick(const QVector3D &rayOrigin, const QVector3D &rayPoint);

    // --- Edits (pending until commitEdits). Each returns an empty string on
    // success, else why it was refused. `property` is an AE property name
    // ("position", "rotationX", ...); `dimension` is -1, or 0-2 for one
    // separated Position dimension. Object ids are the scene's.
    // Sets one component of the value at the comp's current time (a keyframe
    // there when the property is animated).
    Q_INVOKABLE QString setComponent(qint64 objectId, const QString &property, int dimension, int component,
                                     double value);
    // Adds a keyframe at the current time with the current value, or removes
    // the one there.
    Q_INVOKABLE QString toggleKeyAtCurrentTime(qint64 objectId, const QString &property, int dimension);
    Q_INVOKABLE QString deleteKey(qint64 objectId, const QString &property, int dimension, int keyIndex);
    // in / out: "linear", "bezier" or "hold"; AE's eases are kept.
    Q_INVOKABLE QString setKeyInterpolation(qint64 objectId, const QString &property, int dimension, int keyIndex,
                                            const QString &in, const QString &out);
    // AE's Easy Ease: Bezier, speed 0, 33.33 % influence on both sides.
    Q_INVOKABLE QString easyEase(qint64 objectId, const QString &property, int dimension, int keyIndex);
    // [{id, name}]: "None" (id 0), then every layer that can be the parent.
    Q_INVOKABLE QVariantList parentChoices(qint64 objectId) const;
    // The same for several layers: none of them and none of their descendants.
    Q_INVOKABLE QVariantList parentChoicesFor(const QVariantList &objectIds) const;
    Q_INVOKABLE QString setParent(qint64 objectId, qint64 parentObjectId, bool keepPosition);

    // --- Several objects at once (QML arrays of object ids). The whole call
    // is one undo step; if any object refuses, nothing changes and the
    // reason names that object.
    Q_INVOKABLE QString setComponents(const QVariantList &objectIds, const QString &property, int dimension,
                                      int component, double value);
    // A color property (light color) from "#rrggbb"; AE's alpha is kept.
    Q_INVOKABLE QString setColor(const QVariantList &objectIds, const QString &property, const QString &hex);
    Q_INVOKABLE QString setParents(const QVariantList &objectIds, qint64 parentObjectId, bool keepPosition);
    // "video" or "locked".
    Q_INVOKABLE QString setLayerSwitch(const QVariantList &objectIds, const QString &which, bool on);
    Q_INVOKABLE QString renameObject(qint64 objectId, const QString &name);
    // The layers' position in After Effects' layer stack (0 = top), in their
    // current relative order.
    Q_INVOKABLE QString moveObjectsTo(const QVariantList &objectIds, int aeIndex);
    // The selection, as AE's Layer > Arrange: "forward", "backward", "front", "back".
    Q_INVOKABLE QString arrangeSelection(const QString &how);
    // A drop in the Scene panel: "above" / "below" a row moves the layers
    // next to that layer in AE's stack (their parents stay); "onto" a row
    // parents them to it; "root" removes their parent.
    Q_INVOKABLE QString dropObjects(const QVariantList &objectIds, qint64 targetObjectId, const QString &where,
                                    bool keepPosition);
    // --- Scrubbing (dragging a number in the Inspector, as in AE). One
    // value (`component` of `property`, or one separated dimension) of
    // every layer in `objectIds` changes by the same amount; the whole drag
    // is one undo step. beginScrub returns why it cannot start. scrubBy
    // replaces the previous step (the delta is from the start); the preview
    // follows at most every kScrubPreviewMs. endScrub applies the exact
    // final delta at once; cancelScrub restores the start. Values are kept
    // within the property's range. Nothing reaches After Effects until Commit.
    Q_INVOKABLE QString beginScrub(const QVariantList &objectIds, const QString &property, int dimension,
                                   int component);
    Q_INVOKABLE void scrubBy(double delta);
    Q_INVOKABLE QString endScrub(double delta);
    Q_INVOKABLE void cancelScrub();
    [[nodiscard]] bool scrubbing() const { return m_scrub.active; }
    static constexpr int kScrubPreviewMs = 33;

    [[nodiscard]] QVariantList selectedObjectIds() const;
    [[nodiscard]] bool selectionVisible() const;
    [[nodiscard]] bool selectionLocked() const;
    Q_INVOKABLE void undoEdit();
    Q_INVOKABLE void redoEdit();
    // Gives stored SpatialAe layers of another comp to this one (the
    // "Unattached SpatialAe data" list); this comp must have none.
    Q_INVOKABLE QString attachNative(const QString &uuid);
    // The camera rig an object's layer belongs to (empty: none).
    Q_INVOKABLE QString rigOfObject(qint64 objectId) const;
    // The Delete key on selected layers: one undo step
    // (sync::deleteLayersWithRigs). After Effects layers are deleted by the
    // next Commit; SpatialAe's own (rig) layers at once. Returns why not, or "".
    Q_INVOKABLE QString deleteSelected();
    Q_INVOKABLE void discardEdits();
    // Sends the pending edits to After Effects as one undo step.
    Q_INVOKABLE void commitEdits();
    Q_INVOKABLE void clearCommitReport() { setCommitReport({}, true); }
    // Conflicts (index into `conflicts`). keepMine returns why it cannot.
    Q_INVOKABLE QString keepMine(int index);
    Q_INVOKABLE void takeAe(int index);
    Q_INVOKABLE QString resolveAllConflicts(bool keepMine);
    // Recovery of edits from an earlier session.
    Q_INVOKABLE QString restoreRecovery();
    Q_INVOKABLE void discardRecovery();
    // Before the window closes: keep the pending edits for the next session
    // (written now) or discard them.
    Q_INVOKABLE void prepareToClose(bool keepEdits);

    // Where pending edits are saved for recovery; empty (the default)
    // disables recovery (tests, the smoke test). Reads an earlier file.
    void setRecoveryFile(const QString &path);
    // Where SpatialAe's own layers are kept (one file per comp); empty: kept
    // only while the comp is open (tests, the smoke test).
    void setNativeStore(const QString &directory);
    // Changes SpatialAe's own layers (docs/decisions/0002) as one undo step:
    // `edit` gets the edit session and the next native id to give out.
    // Changes with the same mergeKey less than a second apart (a steering
    // gesture) join one step. Refreshes the scene and saves.
    QString editNative(const std::function<QString(sync::AeEditSession &, sync::NativeRigWrite &)> &edit,
                       const QString &mergeKey = {});
    // The preview before and after sampling at the playhead.
    [[nodiscard]] const sync::AeCompSnapshot &unsampledSnapshot() const { return m_unsampled; }
    [[nodiscard]] const sync::AeCompSnapshot &sampledSnapshot() const { return m_snapshot; }
    [[nodiscard]] const sync::AeEditSession &editSession() const { return m_edits; }
    [[nodiscard]] scene::ObjectId objectForLayer(qint64 layerId) const { return m_objectForLayer.value(layerId); }
    // Writes SpatialAe's own layers now (before the comp changes, on close).
    void flushNative();
    // Makes the native layers as they are now the start of their history
    // (a one-time move of older rigs is not an undo step).
    void settleNative();
    // Takes SpatialAe layers out (they became single rigs) and sets the tags of
    // After Effects layers; not an undo step.
    void replaceNativeLayers(const QSet<qint64> &removed, const QMap<qint64, QStringList> &aeTags);
    // One user action that changed a rig and After Effects edits: Undo takes
    // both back together (the steps' serials).
    void linkUndoSteps(quint64 rigSerial, quint64 editSerial);
    // A line in the status bar.
    void showStatus(const QString &text) const
    {
        if (m_status)
            m_status(text);
    }

    // Replaces the scene with an AE comp (ae.readComp data). Public for the
    // application's self-tests; QML uses readActiveComp().
    bool loadAeComp(const QJsonObject &data);
    // Receives every comp read from AE as it arrived (to save fixtures).
    void setRawCompSink(std::function<void(const QJsonObject &)> sink) { m_rawSink = std::move(sink); }

    [[nodiscard]] const scene::SceneData &scene() const { return m_scene; }
    // The comp as shown: the last read with pending edits, at the playhead.
    [[nodiscard]] const sync::AeCompSnapshot &shownComp() const { return m_snapshot; }
    [[nodiscard]] const sync::AeEditSession &edits() const { return m_edits; }
    [[nodiscard]] const viewport::SceneDrawing &drawing() const { return m_drawing; }
    [[nodiscard]] const viewport::VertexList &compFrame() const { return m_compFrame; }
    [[nodiscard]] const viewport::VertexList &grid() const { return m_grid; }
    [[nodiscard]] double defaultCameraDistance() const;
    // World-space bounds of the selection's drawing (or of everything).
    bool selectionBounds(math::Vec3 *min, math::Vec3 *max) const;
    // The selected camera, else the active camera; invalid when none.
    [[nodiscard]] scene::ObjectId cameraToLookThrough() const;
    // Applies a pick or box selection made in the viewport.
    void selectObjects(const QList<scene::ObjectId> &ids, SelectMode mode);
    [[nodiscard]] int selectionCount() const { return static_cast<int>(m_scene.selection().size()); }
    [[nodiscard]] bool parentLinks() const { return m_parentLinks; }
    void setParentLinks(bool on);
    // 2D layers drawn in the viewport (the panels always list them).
    [[nodiscard]] bool show2DLayers() const { return m_show2DLayers; }
    void setShow2DLayers(bool on);
    // Objects whose layer is not between its in and out points at the playhead.
    [[nodiscard]] QSet<scene::ObjectId> objectsOutsideTheirSpan() const;
    [[nodiscard]] bool isOutsideItsSpan(scene::ObjectId id) const;
    [[nodiscard]] viewport::DrawOptions drawOptions() const;

    // --- Viewport transforms (gizmo drags) --------------------------------------
    // The gizmo's frame for the active object: its anchor point and AE axes
    // (World: AE's; Local: the object's), and which axes each tool may use.
    // Empty when nothing is selected; `why` says why the gizmo is not shown.
    [[nodiscard]] std::optional<viewport::GizmoFrame> gizmoFrame(bool local, QString *why = nullptr) const;
    // A drag: begin, any number of updates (each replaces the previous one:
    // the change is relative to the start), then end or cancel. Every
    // selected object is changed (children of selected parents follow their
    // parent instead); the whole drag is one undo step. Returns why objects
    // were left unchanged, or empty.
    QString beginTransform();
    QString updateTransform(viewport::GizmoTool tool, const viewport::GizmoDelta &delta);
    void endTransform();
    void cancelTransform();
    [[nodiscard]] bool transforming() const { return m_transforming; }

signals:
    // The user switched a camera's Depth of Field on (not undo or a sync).
    void depthOfFieldSwitchedOn(qint64 layerId);
    void sceneChanged();
    void readingChanged();
    void canReadChanged();
    void readStatusChanged();
    void selectionChanged();
    void selectedItemsChanged();
    void parentLinksChanged();
    void show2DLayersChanged();
    void inspectorChanged();
    void drawingChanged();
    void editsChanged();
    void undoChanged();
    void nativeChanged();
    void timeChanged();
    void playingChanged();
    void syncChanged();

private:
    friend class KeyframeEditor; // edits keys through the edit session
    enum class CommitPhase { None, Writing, Verifying };

    void onLinkState();
    void onSyncState(const sync::AeCompState &state, const sync::AeSyncPlan &plan);
    void onSyncUpdated(const QJsonObject &data, const QString &reason);
    void onSyncFullRead(qint64 compId, const QString &reason);
    void startRead(qint64 compId);
    void updateWatcher();
    void setStale(const QString &reason);
    void saveRecovery();
    void requestActiveCamera();
    [[nodiscard]] QString editBlocked() const;
    void onWriteFinished(const QJsonObject &result);
    void onWriteFailed(const QString &code, const QString &message);
    void finishVerification(const sync::AeCompSnapshot &after);
    void setCommitPhase(CommitPhase phase);
    void reportRebase(const sync::AeRebaseResult &result);
    // Rebuilds the scene from the edit session's preview.
    bool showPreview(bool keepView, const QList<qint64> &reselectLayers);
    [[nodiscard]] QList<qint64> selectedLayerIds() const;
    void selectionUpdated(const QList<scene::ObjectId> &before);
    QString edited(const QString &error);
    void setCommitReport(QStringList lines, bool ok);
    [[nodiscard]] qint64 layerIdOf(qint64 objectId) const;
    [[nodiscard]] std::optional<sync::AeTarget> targetOf(qint64 objectId, const QString &property,
                                                         int dimension) const;
    [[nodiscard]] QVariantList transformRows(const sync::AeLayer &l, qint64 objectId) const;
    // Editable rows of one property ("values", "toggle" or "color"; one per
    // separated dimension).
    [[nodiscard]] QVariantList propertyRows(const sync::AeLayer &l, qint64 objectId, sync::AeEditProperty prop) const;
    // What such a row shows, before it is formatted for QML.
    struct PropertyState
    {
        int dimension = -1;
        QList<double> values;
        int keys = 0; // listed ones
        bool keyHere = false;
        QString why, whyNoKeys; // not editable; no keyframe edits
        bool edited = false, conflict = false;
    };
    [[nodiscard]] QList<PropertyState> propertyStates(const sync::AeLayer &l, sync::AeEditProperty prop) const;
    // The rows of `props` that every one of `layers` has, with the first
    // layer's text; numbers that differ are NaN and `mixed` is set.
    [[nodiscard]] QVariantList mergedPropertyRows(const QList<const sync::AeLayer *> &layers,
                                                  const QList<const scene::SceneObject *> &objects,
                                                  std::span<const sync::AeEditProperty> props) const;
    // Every editable property row of a layer (transform, opacity, camera, light).
    [[nodiscard]] QVariantList editableRows(const sync::AeLayer &l, qint64 objectId) const;
    [[nodiscard]] QVariantMap switchRow(const sync::AeLayer &l, qint64 objectId, sync::AeLayerSwitch which) const;
    [[nodiscard]] QVariantMap parentRow(const sync::AeLayer &l, const scene::SceneObject &o) const;
    void rebuildMultiInspector();
    // The AE layers of scene objects (unknown ids are skipped).
    [[nodiscard]] QList<qint64> layersOf(const QVariantList &objectIds) const;
    // Runs `edit` for each layer as one undo step; on the first refusal undoes
    // the others and returns the reason, prefixed with the layer's name when
    // there are several.
    QString forLayers(const QList<qint64> &layers, const std::function<QString(qint64)> &edit);
    [[nodiscard]] QVariantList keyframeRows(const sync::AeLayer &l, qint64 objectId) const;
    void onReadFinished(const QJsonObject &data);
    void onReadFailed(const QString &code, const QString &message);
    void setReadStatus(const QString &text, bool failed);
    void rebuildDrawing();
    void rebuildInspector();
    void recomputeHiddenObjects();
    void reconcileCommittedRigs();
    [[nodiscard]] QList<qint64> aeLayersForRig(const QString &rigId) const;
    [[nodiscard]] const sync::AeLayer *layerFor(scene::ObjectId id) const;

    QPointer<ae::AeRouter> m_router;
    std::unique_ptr<ae::AeCompReader> m_reader;
    std::unique_ptr<ae::AeCompWriter> m_writer;
    std::unique_ptr<ae::AeCompWatcher> m_watcher;
    bool m_liveSync = true;
    QString m_stale;
    QString m_lastSyncChange; // what AE changed last, for the status
    QString m_recoveryPath;
    QString m_recoveryProblem;
    bool m_recoverySaveFailed = false;
    QJsonObject m_recovery; // offered edits from an earlier session
    QTimer *m_recoveryTimer = nullptr;
    qint64 m_aeActiveCameraLayer = -1; // from the CEP panel; -1: not known
    sync::AeEditSession m_edits;
    CommitPhase m_commitPhase = CommitPhase::None;
    bool m_commitUncertain = false; // the transaction may or may not have run
    QString m_commitLabel;
    // The session as committed (rig layers as new layers): verify() checks
    // against it, and its new ids map the rig layers to AE's.
    std::optional<sync::AeEditSession> m_commitView;
    QList<camera::CameraRig> m_commitRigs; // the rigs expanded in this commit, as they were sent
    QStringList m_commitDeletedRigs; // deleted rigs whose After Effects layers this commit deletes
    int m_commitChanges = 0; // what it was announced as
    QList<sync::AeLayer> m_commitExpandedNative; // native layers created when expanding rigs in this commit
    QMap<qint64, QStringList> m_commitExtraTags; // temp cam id -> spatialae:rig tags for expanded Path rigs
    QJsonObject m_commitResult; // the Bridge's answer
    QStringList m_commitReport;
    bool m_commitReportOk = true;
    StatusSink m_status;
    std::function<void(const QJsonObject &)> m_rawSink;
    quint64 m_autoReadEpoch = 0; // the AeRouter read epoch that was auto-read
    quint64 m_baseEpoch = 0;     // the AeRouter read epoch the base was read in
    bool m_activeCameraFromAe = false;

    scene::SceneData m_scene;
    bool m_hasScene = false;
    bool m_parentLinks = true;
    bool m_show2DLayers = true;
    // A gizmo drag: the scene and values it started from, and the layers it changes.
    bool m_transforming = false;
    // An Inspector scrub in progress.
    struct Scrub
    {
        bool active = false;
        QList<std::pair<sync::AeTarget, QList<double>>> targets; // each layer's target and start value
        int component = 0;
        double pending = 0.0; // the latest delta asked for
        double applied = 0.0; // the delta the edits hold
        QString problem;
    };
    Scrub m_scrub;
    QTimer m_scrubTimer;
    QString applyScrub(double delta);
    scene::SceneData m_dragScene;
    sync::AeCompSnapshot m_dragSnapshot;
    QList<QPair<scene::ObjectId, qint64>> m_dragTargets; // object in m_dragScene, layer id
    QString m_dragSkipped;
    sync::AeCompSnapshot m_snapshot; // the preview: last read + pending edits
    QHash<scene::ObjectId, int> m_layerIndex; // object -> m_snapshot.layers index
    QHash<scene::ObjectId, sync::AeMatrixCheck> m_matrixChecks;
    QList<sync::AeImportIssue> m_issues;
    scene::ObjectId m_activeCamera;
    scene::ObjectId m_selectAnchor; // where a Shift+click range starts
    QString m_itemAnchor; // the same for clickItem()
    bool m_rigActive = false; // the active item is a rig
    void applyItems(const QStringList &items);
    QList<QPair<quint64, quint64>> m_undoLinks; // rig step, edit step
    double m_sampleTime = 0.0;
    // Playhead.
    sync::AeCompSnapshot m_unsampled;  // m_edits.preview() before sampling at the playhead
    std::optional<qint64> m_frame;     // the playhead's frame; empty: AE's read time
    QString m_timeNote;
    bool m_timeOnly = false;           // showPreview() for a new playhead time
    QHash<qint64, scene::ObjectId> m_objectForLayer; // of the last import
    QSet<scene::ObjectId> m_hiddenObjects; // generated AE camera/null layers hidden behind unified rigs
    QSet<scene::ObjectId> m_treeWarned, m_treeEdited, m_treeHidden;
    bool m_playing = false;
    bool m_offsetNulls = true;
    // Applies a viewport edit of `layer` (as shown at the playhead). With
    // offset nulls on, a move of a camera or null at a time between two of
    // its Position keys (none at that time) goes to a new 3D null parented
    // above it instead; `offsetNull` says whether one was made.
    QString applyLayerChanges(const sync::AeLayer &layer, const QList<sync::AeValueChange> &changes,
                              bool *offsetNull = nullptr);
    QTimer m_playTimer;
    QElapsedTimer m_playClock;
    qint64 m_playStartFrame = 0;
    [[nodiscard]] qint64 frameCount() const;
    [[nodiscard]] std::optional<sync::AeTime> frameTime(qint64 frame) const;
    [[nodiscard]] sync::AeCompSnapshot sampledAtPlayhead(const sync::AeCompSnapshot &snapshot);
    void showFrame(std::optional<qint64> frame);
    QVariantMap m_timeline;
    void rebuildTimeline();

    // SpatialAe's own layers, kept per comp (docs/decisions/0002, D7).
    sync::NativeStore m_nativeStore;
    QString m_nativeUuid;      // the open comp's data; empty: none yet
    qint64 m_nativeNextId = sync::kAeNativeIdMax;
    QByteArray m_nativeSaved;  // what was last written
    QTimer m_nativeSaveTimer;
    QString m_nativeProblem;
    bool m_nativeUnreadable = false; // the stored file could not be read: never overwritten
    bool m_nativeSaveFailed = false;
    QString m_nativeMergeKey;
    QByteArray m_nativeMergeStart; // the layers before the step being merged into
    quint64 m_nativeMergeSerial = 0;
    QElapsedTimer m_nativeMergeClock;
    void loadNative();
    [[nodiscard]] QByteArray nativeBytes(sync::NativeCompData *data) const;

    std::unique_ptr<SceneTreeModel> m_tree;
    std::unique_ptr<ViewportController> m_view;
    std::unique_ptr<KeyframeEditor> m_keys;
    std::unique_ptr<ViewportAssets> m_assets;
    std::unique_ptr<ImageSolids> m_solids;
    std::unique_ptr<FocusTools> m_focus;
    bool m_refreshTexturesAfterRead = false;
    // Puts the cached snapshots on the scene's layers (LayerData::texture).
    void stampTextures();
    viewport::SceneDrawing m_drawing;
    viewport::VertexList m_compFrame;
    viewport::VertexList m_grid;

    QString m_readStatus;
    bool m_readFailed = false;
    QString m_inspectorTitle;
    QString m_inspectorSubtitle;
    QVariantList m_inspectorSections;
};

} // namespace spatialae::ui
