#pragma once

#include "Assets/ImageExtrusion.h"
#include "Sync/AeCompSnapshot.h"

#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <compare>
#include <optional>

namespace spatialae::sync {

// Pending changes to one After Effects composition, made in SpatialAe and
// committed to AE as one ae.applyEdits transaction (docs/ipc-protocol.md).
//
// Edits are kept in AE terms (AE units, the AE property the user changed),
// not as SpatialAe transforms: AE splits rotation over Orientation and X/Y/Z
// Rotation, and only the property the user touched may change. The SpatialAe
// scene is a preview: preview() applies the edits to the last read and
// AeSceneImport turns that into the scene, through the same centralized
// conversion as a read.
//
// Besides property values and keyframes, a session holds layer settings:
// the name, the video (eye) and lock switches, parents and the order of the
// layer stack. Each is pending like a value: the preview shows it, AE is
// not touched until the commit.
//
// Rules (the Bridge enforces them again before writing):
// - Layers that are locked (as read, or by a pending lock) take no edit but
//   unlocking. A pending unlock makes the layer editable; the commit
//   unlocks first and locks last.
// - Properties driven by an enabled expression, Orientation and X/Y
//   Rotation of 2D layers, and values out of range are refused.
// - A property with keyframes is never given a static value: a value change
//   becomes a keyframe at the comp's current time, as in AE.
// - Separated Position is edited per dimension.
// - The commit carries what SpatialAe read ("expect"); if AE changed since,
//   the Bridge writes nothing (conflict) and AE's change wins.
// - After a commit, verify() compares a fresh read with what was asked and
//   with everything SpatialAe did not touch.

// The properties SpatialAe writes.
enum class AeEditProperty {
    Position,
    AnchorPoint, // the Point of Interest on cameras and lights
    Scale,
    Orientation,
    RotationX,
    RotationY,
    RotationZ, // "Rotation" on 2D layers
    Opacity,   // not on cameras and lights
    // Camera options.
    Zoom,
    DepthOfField, // 0 off, 1 on
    FocusDistance,
    Aperture,
    BlurLevel,
    // Light options.
    Intensity,
    Color, // red, green, blue, alpha, 0-1 (AE's alpha is kept as read)
    ConeAngle,
    ConeFeather,
    CastsShadows, // 0 off, 1 on
    ShadowDarkness,
    ShadowDiffusion,
};

inline constexpr AeEditProperty kAeEditProperties[] = {
    AeEditProperty::Position,      AeEditProperty::AnchorPoint,    AeEditProperty::Scale,
    AeEditProperty::Orientation,   AeEditProperty::RotationX,      AeEditProperty::RotationY,
    AeEditProperty::RotationZ,     AeEditProperty::Opacity,        AeEditProperty::Zoom,
    AeEditProperty::DepthOfField,  AeEditProperty::FocusDistance,  AeEditProperty::Aperture,
    AeEditProperty::BlurLevel,     AeEditProperty::Intensity,      AeEditProperty::Color,
    AeEditProperty::ConeAngle,     AeEditProperty::ConeFeather,    AeEditProperty::CastsShadows,
    AeEditProperty::ShadowDarkness, AeEditProperty::ShadowDiffusion,
};
// The transform group, in AE's order (Opacity is listed with it in AE but
// is not part of the placement).
inline constexpr AeEditProperty kAeTransformProperties[] = {
    AeEditProperty::Position,  AeEditProperty::AnchorPoint, AeEditProperty::Scale,    AeEditProperty::Orientation,
    AeEditProperty::RotationX, AeEditProperty::RotationY,   AeEditProperty::RotationZ,
};
inline constexpr AeEditProperty kAeCameraProperties[] = {
    AeEditProperty::Zoom, AeEditProperty::DepthOfField, AeEditProperty::FocusDistance, AeEditProperty::Aperture,
    AeEditProperty::BlurLevel,
};
inline constexpr AeEditProperty kAeLightProperties[] = {
    AeEditProperty::Intensity,   AeEditProperty::Color,          AeEditProperty::ConeAngle,
    AeEditProperty::ConeFeather, AeEditProperty::CastsShadows,   AeEditProperty::ShadowDarkness,
    AeEditProperty::ShadowDiffusion,
};

QString aeEditPropertyName(AeEditProperty p); // protocol name: "position", "rotationX", ...
std::optional<AeEditProperty> aeEditPropertyFromName(QStringView name);
// The name AE shows: "Position", "Point of Interest", "X Rotation", ...
QString aeEditPropertyLabel(AeEditProperty p, const AeLayer &layer, int dimension = -1);
const AeProperty &aeLayerProperty(const AeLayer &layer, AeEditProperty p);
AeProperty &aeLayerProperty(AeLayer &layer, AeEditProperty p);
// Number of values the property takes (4, 3 or 1); 1 for one separated dimension.
int aeEditValueCount(AeEditProperty p, int dimension);
// Accepted range of each value (the Bridge checks the same). Far beyond real
// scenes for coordinates and angles; AE's own limits for percentages,
// colors and switches. AE may clamp further: verify() reports it.
struct AeValueRange
{
    double min = 0.0;
    double max = 0.0;
    bool integer = false; // switches: 0 or 1
};
AeValueRange aeEditValueRange(AeEditProperty p);
// A layer-wide flag SpatialAe edits.
enum class AeLayerSwitch { Video, Locked };

struct AeTarget
{
    qint64 layerId = 0;
    AeEditProperty property = AeEditProperty::Position;
    int dimension = -1; // separated Position: 0 = X, 1 = Y, 2 = Z; -1 = the whole property

    auto operator<=>(const AeTarget &) const = default;
};

struct AeKeyInterpolation
{
    QString in = QStringLiteral("linear"); // "linear", "bezier", "hold"
    QString out = QStringLiteral("linear");
    // One per temporal dimension, influence 0.1-100 %. Empty: leave AE's.
    QList<AeEase> inEase, outEase;
    // Spatial properties (Position, Point of Interest / Anchor Point, not
    // separated): the path's tangents, relative to the key, one number per
    // dimension. Empty: leave AE's. Setting them turns AE's spatial
    // auto-Bezier off, so AE keeps them.
    QList<double> inTangent, outTangent;
    // Key flags (AEGP_KeyframeFlag_*). Unset: leave AE's.
    std::optional<bool> temporalContinuous, temporalAutoBezier, spatialContinuous;
    bool operator==(const AeKeyInterpolation &) const = default;
};

struct AeKeyEdit
{
    bool remove = false;
    std::optional<QList<double>> value; // set an existing key or create one
    std::optional<AeKeyInterpolation> interpolation;
};

enum class AeParentMode {
    // AEGP_SetLayerParent: the layer keeps its Position/Rotation/Scale values,
    // so it moves with its new parent (measured in AE 26.3).
    KeepValues,
    // SpatialAe also writes the values that keep the layer where it is, as
    // AE's parent pick whip does. Refused when they cannot be exact.
    KeepPosition,
};

// After Effects' wiggle() on a property of a new layer, from numbers only: the
// Bridge writes the expression (docs/ipc-protocol.md, setWiggle).
struct AeWiggle
{
    double frequency = 1.0; // per second
    double amplitude = 0.0; // the property's unit
    int seed = 0;           // 0: none; else seedRandom(seed, true) before it
    bool operator==(const AeWiggle &) const = default;
};
// The expression the Bridge writes for it.
QString aeWiggleExpression(const AeWiggle &wiggle);

// What the connected Bridge accepts besides the ops every Bridge has.
struct AePlanOptions
{
    bool bulkKeys = false; // setKeys: many linear keys of a new layer in one op
    // The shapes of new layers that are images made 3D (aeExtrusionShape), by
    // layer id. One without is not created.
    QHash<qint64, QJsonObject> extrusions;
};

// What the Bridge builds an image's shape layer from (docs/ipc-protocol.md,
// createLayer kind "extrusion"): the groups with their colour and paths, and
// the settings its sliders start at.
QJsonObject aeExtrusionShape(const assets::ImageTrace &trace, const assets::ExtrusionSettings &settings);

// The most ops one ae.applyEdits request may have (the Bridge refuses more).
inline constexpr int kAeMaxOps = 2000;

// A layer the commit creates.
enum class AeNewLayerKind { Camera, Null };

struct AeCommitPlan
{
    QJsonObject params; // ae.applyEdits params
    int opCount = 0;
};

// A pending edit whose target After Effects changed after the edit was
// made (docs/sync.md, "Conflicts"). The edit stays pending, the preview
// shows it, and nothing can be committed until the user chooses: keep the
// edit (it is checked again against what AE holds now) or take AE's change
// (the edit is dropped).
// A layer setting a session edits (conflicts name it).
enum class AeLayerSetting { None, Parent, Name, Video, Locked, Order };

struct AeConflict
{
    bool parent = false; // a parent edit (layerId) rather than a property edit (target)
    AeLayerSetting setting = AeLayerSetting::None; // a layer setting; None: a property edit (target)
    AeTarget target;
    qint64 layerId = 0;
    QString label;   // "\"W Child\" Position"
    QString message; // what After Effects changed
};

// What a new read did to pending edits.
struct AeRebaseResult
{
    QStringList dropped;     // stale: the layer, or a parent it named, is gone
    QStringList conflicts;   // new conflicts (AeEditSession::conflicts() lists all)
    QStringList alreadyInAe; // AE now holds exactly what the edit asked for: dropped as done
    bool undoCleared = false; // SpatialAe's undo history named something AE changed
    [[nodiscard]] bool empty() const { return dropped.isEmpty() && conflicts.isEmpty() && alreadyInAe.isEmpty(); }
};

struct AeVerification
{
    bool ok = false;
    int checked = 0;
    QStringList notApplied; // a requested change is not what AE holds
    QStringList unexpected; // something SpatialAe did not change differs
    int unlisted = 0; // keys past what a read lists: only the Bridge's own read-back saw them
};

class AeEditSession
{
public:
    // A new read. Clears pending edits and their undo history.
    void setBase(AeCompSnapshot snapshot);
    [[nodiscard]] bool hasBase() const { return m_hasBase; }
    [[nodiscard]] const AeCompSnapshot &base() const { return m_base; }
    // A layer as read, or a new layer of this session; null when unknown.
    [[nodiscard]] const AeLayer *layer(qint64 id) const;

    // --- Edits. Each returns an empty string on success, else why it is
    // refused; a refused edit changes nothing.
    // A value at the comp's current time: static properties get the value,
    // keyed ones a keyframe at the current time.
    QString setValue(const AeTarget &target, const QList<double> &value);
    // The time setValue() keys keyed properties at: SpatialAe's playhead.
    // Unset: the comp's current time as read. Not part of the edits (no
    // undo step); a new read keeps it.
    void setEditTime(std::optional<AeTime> time) { m_editTime = time; }
    [[nodiscard]] std::optional<AeTime> editTime() const
    {
        return m_editTime ? m_editTime : m_base.comp.currentTimeExact;
    }
    QString setKey(const AeTarget &target, AeTime time, const QList<double> &value);
    QString deleteKey(const AeTarget &target, AeTime time);
    QString setInterpolation(const AeTarget &target, AeTime time, const AeKeyInterpolation &interpolation);
    // Straight keys on a property of a new layer that has none, as one edit
    // (a baked motion: thousands of keys): comp times ascending.
    QString setLinearKeys(const AeTarget &target, const QList<std::pair<AeTime, QList<double>>> &keys);
    // wiggle() on a property of a new layer, on top of its value and keys.
    // The preview does not evaluate it.
    QString setWiggle(const AeTarget &target, const AeWiggle &wiggle);
    [[nodiscard]] std::optional<AeWiggle> wiggle(const AeTarget &target) const;
    [[nodiscard]] bool hasWiggles() const { return !m_state.wiggles.isEmpty(); }
    QString setParent(qint64 layerId, qint64 parentId, AeParentMode mode);
    // The layer's name. An empty name is refused (AE then shows the source
    // name, which SpatialAe cannot set back reliably).
    QString setName(qint64 layerId, const QString &name);
    // The span of a layer still to be created (a trimmed camera rig): exact
    // comp times on frames, inside the comp.
    QString setNewLayerSpan(qint64 layerId, const AeTime &inPoint, const AeTime &duration);
    // The video (eye) switch, or the lock. Unlocking is the one edit a locked
    // layer takes.
    QString setSwitch(qint64 layerId, AeLayerSwitch which, bool on);
    // The whole layer stack, top to bottom (every layer id once). The order
    // AE has clears the edit.
    QString setOrder(const QList<qint64> &topToBottom);
    // Moves layers (in their current relative order) to `index` (0 = top)
    // of the stack as it is after the other edits.
    QString moveLayers(const QList<qint64> &layerIds, int index);

    // --- New layers: a two-node camera or a 3D null the commit creates, at
    // the top of the stack. Until the commit it has a temporary negative id
    // and takes edits like any other layer (its values start at After
    // Effects' defaults for a new layer); undo removes it. The commit creates
    // it and applies its edits in the same undo step. Returns its id, or 0
    // and why it is refused.
    qint64 createLayer(AeNewLayerKind kind, const QString &name, QString *why = nullptr);
    [[nodiscard]] static bool isNewLayer(qint64 layerId) { return layerId < 0; }
    // New layers the commit creates (native layers are not counted).
    [[nodiscard]] int newLayerCount() const
    {
        return static_cast<int>(m_state.created.size() - m_state.native.size());
    }

    // --- Native layers (docs/decisions/0002, D1): SpatialAe's own layers (camera
    // rig parts, control nulls), held as new layers that plan() never sends.
    // Edits, undo and redo treat them like any layer; a new read of the same
    // comp (setBase) and discard() keep them as they are; editCount(),
    // hasEdits(), describe(), plan() and verify() leave them and their edits
    // out. They carry the "native" flag. Ids are negative and chosen by the
    // caller, which never reuses one. An After Effects layer cannot be
    // parented to a native layer (After Effects does not have it).
    // Native ids are at most kNativeIdMax, apart from the commit's
    // temporary ids (-1, -2, ...).
    static constexpr qint64 kNativeIdMax = kAeNativeIdMax;
    // Nulls get Anchor Point 0 (they pivot on their Position); a camera is
    // two-node (aims at its Point of Interest) or one-node.
    // `tags` (each starting with kNativeTagPrefix) are kept in the layer's
    // flags: what the layer is to SpatialAe (a rig part, ...).
    static constexpr const char *kNativeTagPrefix = "spatialae:";
    // separatePosition: X, Y and Z Position are separate properties (each
    // keyed on its own, as AE's "Separate Dimensions").
    QString createNativeLayer(AeNewLayerKind kind, const QString &name, qint64 id, bool twoNodeCamera = true,
                              const QStringList &tags = {}, bool separatePosition = false);
    // Replaces a layer's tags, as one undo step: a native layer's, or an
    // After Effects layer's (a rig committed to AE: the tags are SpatialAe's
    // own, shown in preview() flags, never sent to AE).
    QString setNativeTags(qint64 id, const QStringList &tags);
    // The tags of After Effects layers, and setting them all (loading a
    // comp's saved data, or after a commit made rig layers AE layers). Not
    // an undo step. Kept by setBase() of the same comp and by discard().
    [[nodiscard]] QMap<qint64, QStringList> aeLayerTags() const { return m_state.tags; }
    void setAeLayerTags(const QMap<qint64, QStringList> &tags);
    // Deletes layers as one undo step: native and new layers are removed,
    // After Effects layers are deleted by the commit (deleteLayer). Their
    // edits go with them. Refused for a layer locked in After Effects, and
    // when a layer that stays is parented to one of them (unparent it first).
    QString deleteLayers(const QList<qint64> &ids);
    [[nodiscard]] bool isDeleted(qint64 layerId) const { return m_state.deleted.contains(layerId); }
    [[nodiscard]] int nativeLayerCount() const { return static_cast<int>(m_state.native.size()); }
    // Native layers the commit sends: all but SpatialAe's model layers
    // (assets::kModelTag), which stay in SpatialAe.
    [[nodiscard]] int committableNativeCount() const;
    // This session as the commit sends it: every native layer becomes a new
    // layer with all its values, keys and parent as edits (docs/decisions/
    // 0002, D1: commit is a copy). plan() and verify() of the result send and
    // check them. Model layers (assets::kModelTag) are left out; a layer
    // parented to one is sent without that parent.
    [[nodiscard]] AeEditSession withNativeAsNew() const;
    // Removes native layers and every edit on them, as one undo step. Refused
    // when a layer that stays is parented to one of them.
    QString removeNativeLayers(const QList<qint64> &ids);
    [[nodiscard]] bool isNativeLayer(qint64 layerId) const { return m_state.native.contains(layerId); }
    // The native layers with their edits applied (the form they are saved in).
    [[nodiscard]] QList<AeLayer> nativeLayers() const;
    // Replaces the native layers (loading a comp's saved ones). Not an undo
    // step; clears the undo and redo history.
    void setNativeLayers(const QList<AeLayer> &layers);

    // Settings as they will be after the commit.
    [[nodiscard]] QString nameAfterEdits(qint64 layerId) const; // the name AE will show
    [[nodiscard]] bool switchAfterEdits(qint64 layerId, AeLayerSwitch which) const;
    [[nodiscard]] QList<qint64> orderAfterEdits() const;
    [[nodiscard]] bool isSettingEdited(qint64 layerId, AeLayerSetting setting) const;
    [[nodiscard]] bool isOrderEdited() const { return !m_state.order.isEmpty(); }
    // The layers an order edit moves (the others only shift around them).
    [[nodiscard]] QSet<qint64> movedLayers() const;
    [[nodiscard]] bool isSettingConflicted(qint64 layerId, AeLayerSetting setting) const;

    // Why the target cannot be edited at all, or empty.
    [[nodiscard]] QString whyNotEditable(const AeTarget &target) const;
    [[nodiscard]] QString whyNotEditableLayer(qint64 layerId) const;
    // Why keyframes cannot be added or changed (no exact frame timing, a
    // truncated keyframe list), or empty.
    [[nodiscard]] QString whyNoKeyEdits(const AeTarget &target) const;

    bool undo();
    // Goes back to the state before the last step, as undo() but kept off
    // the redo list (a step that changed nothing in the end).
    bool dropLastStep();
    [[nodiscard]] bool canUndo() const { return !m_undo.isEmpty(); }
    // Redoes the last undone step. Any new edit clears what can be redone.
    bool redo();
    [[nodiscard]] bool canRedo() const { return !m_redo.isEmpty(); }
    // The serial the step redo() would redo had (0: none).
    [[nodiscard]] quint64 lastRedoSerial() const { return m_redoSerials.isEmpty() ? 0 : m_redoSerials.last(); }
    // The undo::nextUndoSerial() number of the step undo() would undo (0: none).
    [[nodiscard]] quint64 lastUndoSerial() const { return m_undoSerials.isEmpty() ? 0 : m_undoSerials.last(); }
    // Groups: all changes from beginGroup() to endGroup() form one undo step
    // (a viewport drag that sets values many times). groupChanged() says
    // whether the open group changed anything, so a cancelled drag can be
    // undone in one step.
    // amendLastStep: the changes join the last undo step instead (a steering
    // gesture continuing); ignored when there is none.
    void beginGroup(bool amendLastStep = false);
    void endGroup();
    [[nodiscard]] bool inGroup() const { return m_groupOpen; }
    [[nodiscard]] bool groupChanged() const { return m_groupOpen && m_groupPushed; }
    void discard();
    [[nodiscard]] bool hasEdits() const { return editCount() > 0; }
    [[nodiscard]] int editCount() const;
    [[nodiscard]] bool hasEdits(qint64 layerId) const;
    [[nodiscard]] bool isEdited(const AeTarget &target) const;
    [[nodiscard]] bool isParentEdited(qint64 layerId) const { return m_state.parents.contains(layerId); }
    [[nodiscard]] QStringList describe() const;

    // Keyframes of the target as they will be after the commit.
    [[nodiscard]] QList<AeKeyframe> keyframes(const AeTarget &target) const;
    [[nodiscard]] bool isKeyEdited(const AeTarget &target, AeTime time) const;
    // The target's keyframe count before edits.
    [[nodiscard]] int baseKeyCount(const AeTarget &target) const;

    // The comp as it will be after the commit. Values at the current time
    // are exact except for keyed properties edited at other times
    // (previewApproximate). World matrices of changed layers are dropped.
    [[nodiscard]] AeCompSnapshot preview() const;
    [[nodiscard]] bool previewApproximate(const AeTarget &target) const;

    // The ae.applyEdits request. `label` names the AE undo step.
    [[nodiscard]] AeCommitPlan plan(const QString &label, const AePlanOptions &options = {}) const;
    // Compares a read made after the commit with the request and with
    // everything SpatialAe did not change.
    // `created` maps the temporary ids of new layers to the ids After
    // Effects gave them (the ae.applyEdits result's "created").
    [[nodiscard]] AeVerification verify(const AeCompSnapshot &after,
                                        const QHash<qint64, qint64> &created = {}) const;
    // A new read of the same comp while edits are pending. Edits on layers
    // AE deleted are dropped (stale). An edit whose target AE changed (its
    // static value, keyframes, expression, lock, or the layer's parent)
    // becomes a conflict, unless AE now holds what the edit asks for (then
    // it is done and dropped). A change of AE's current time alone changes
    // no edit. Unrelated AE changes just become the new base. The undo
    // history survives unless it names something AE changed.
    AeRebaseResult rebase(const AeCompSnapshot &newBase);

    // --- Conflicts.
    [[nodiscard]] bool hasConflicts() const
    {
        return !m_conflicts.isEmpty() || !m_parentConflicts.isEmpty() || !m_settingConflicts.isEmpty();
    }
    [[nodiscard]] int conflictCount() const
    {
        return static_cast<int>(m_conflicts.size() + m_parentConflicts.size() + m_settingConflicts.size());
    }
    [[nodiscard]] QList<AeConflict> conflicts() const;
    [[nodiscard]] bool isConflicted(const AeTarget &target) const;
    [[nodiscard]] bool isParentConflicted(qint64 layerId) const { return m_parentConflicts.contains(layerId); }
    // Keep the edit: it is applied again to what AE holds now, through the
    // same checks as a new edit. Returns why it cannot be kept (the conflict
    // stays), or empty. Taking AE's change cannot fail.
    QString keepMine(const AeConflict &conflict);
    void takeAe(const AeConflict &conflict);
    // Every conflict at once; returns the edits that could not be kept.
    QStringList resolveAll(bool keepMineAll);
    // Why plan() may not be committed now (conflicts), or empty.
    [[nodiscard]] QString whyNotCommittable() const;

    // --- Recovery (SpatialAe closing or crashing with edits pending): the base
    // read, the edits and their conflicts as JSON, and back. importEdits
    // replays each edit through the same checks as a new edit on that base;
    // the caller then rebases onto a fresh read, which finds what AE changed
    // meanwhile. Returns the edits that could not be restored.
    [[nodiscard]] QJsonObject exportEdits() const;
    QStringList importEdits(const QJsonObject &json, QString *error = nullptr);

    // Limits SpatialAe writes (the Bridge uses the same).
    static constexpr double kMaxCoordinate = 1.0e6;
    static constexpr double kMaxScale = 1.0e5;
    static constexpr double kMaxAngle = 1.0e6;
    static constexpr double kMaxSpeed = 1.0e7;
    static constexpr int kMaxNameLength = 1023; // UTF-16 code units

private:
    struct State
    {
        QMap<AeTarget, QList<double>> values;
        QMap<AeTarget, QMap<AeTime, AeKeyEdit>> keys;
        QMap<AeTarget, AeWiggle> wiggles; // new layers only
        QMap<qint64, qint64> parents;
        QMap<qint64, AeParentMode> parentModes;
        QMap<qint64, QString> names;
        QMap<qint64, bool> video;
        QMap<qint64, bool> locks;
        QList<qint64> order; // empty: AE's order
        QList<AeLayer> created; // new layers, oldest first (negative ids)
        QSet<qint64> native;    // created layers that are native (kept, never committed)
        QSet<qint64> deleted;   // After Effects layers the commit deletes
        QMap<qint64, QStringList> tags; // SpatialAe tags of After Effects layers
    };
    // The state without native layers and the edits on them.
    [[nodiscard]] State withoutNative() const;
    [[nodiscard]] bool touchesNative(qint64 layerId) const { return m_state.native.contains(layerId); }
    using SettingKey = std::pair<qint64, AeLayerSetting>; // layer 0 for Order

    // New layers on top of `snap`'s stack, and back.
    void addCreatedTo(AeCompSnapshot &snap) const;
    static void stripCreated(AeCompSnapshot &snap);
    qint64 addCreated(AeNewLayerKind kind, const QString &name, qint64 id, QString *why);
    AeRebaseResult rebaseImpl(const AeCompSnapshot &newBase);
    [[nodiscard]] QString checkValue(const AeTarget &target, const QList<double> &value) const;
    [[nodiscard]] QList<AeKeyframe> baseKeyframes(const AeTarget &target) const;
    [[nodiscard]] QList<double> baseValue(const AeTarget &target) const;
    [[nodiscard]] bool keyedAfterEdits(const AeTarget &target) const;
    [[nodiscard]] qint64 parentAfterEdits(qint64 layerId) const;
    [[nodiscard]] QList<qint64> baseOrder() const;
    [[nodiscard]] static QList<qint64> orderOf(const AeCompSnapshot &snap);
    [[nodiscard]] QString targetLabel(const AeTarget &target) const;
    [[nodiscard]] QString timeLabel(AeTime t) const;
    // The state for an edit that ends in commit(); nothing may return between.
    [[nodiscard]] State stateToChange();
    void commit(State next);
    // Drops conflicts whose edits no longer exist.
    void pruneConflicts();
    [[nodiscard]] QString layerLabel(qint64 layerId) const;
    // Removes the edits of one target (all dimensions when dimension < 0 is
    // not given: exact target only).
    static void removeTarget(State &state, const AeTarget &target);

    // Layers of m_base by id: every query about a layer starts here, and an
    // inspector of many layers asks thousands of times.
    void indexBase();
    [[nodiscard]] const AeLayer *baseLayer(qint64 id) const;

    AeCompSnapshot m_base;
    QHash<qint64, qsizetype> m_baseIndex;
    bool m_hasBase = false;
    State m_state;
    QList<State> m_undo;
    QList<quint64> m_undoSerials; // one per m_undo step
    QList<State> m_redo;          // undone steps, most recent last
    QList<quint64> m_redoSerials; // their serials
    std::optional<AeTime> m_editTime;
    bool m_groupOpen = false;
    bool m_groupPushed = false;
    QMap<AeTarget, QString> m_conflicts;     // property edit -> what AE changed
    QMap<qint64, QString> m_parentConflicts; // layer -> what AE changed
    QMap<SettingKey, QString> m_settingConflicts; // name, switches, order -> what AE changed
};

} // namespace spatialae::sync
