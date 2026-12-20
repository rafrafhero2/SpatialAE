#pragma once

#include "Sync/AeCompSnapshot.h"

#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <compare>
#include <optional>

namespace raf3d::sync {

// Pending changes to one After Effects composition, made in RAF 3D and
// committed to AE as one ae.applyEdits transaction (docs/ipc-protocol.md).
//
// Edits are kept in AE terms (AE units, the AE property the user changed),
// not as RAF transforms: AE splits rotation over Orientation and X/Y/Z
// Rotation, and only the property the user touched may change. The RAF 3D
// scene is a preview: preview() applies the edits to the last read and
// AeSceneImport turns that into the scene, through the same centralized
// conversion as a read.
//
// Rules (the Bridge enforces them again before writing):
// - Locked layers, properties driven by an enabled expression, Orientation
//   and X/Y Rotation of 2D layers, and values out of range are refused.
// - A property with keyframes is never given a static value: a value change
//   becomes a keyframe at the comp's current time, as in AE.
// - Separated Position is edited per dimension.
// - The commit carries what RAF 3D read ("expect"); if AE changed since,
//   the Bridge writes nothing (conflict) and AE's change wins.
// - After a commit, verify() compares a fresh read with what was asked and
//   with everything RAF 3D did not touch.

// The properties RAF 3D writes.
enum class AeEditProperty {
    Position,
    AnchorPoint, // the Point of Interest on cameras and lights
    Scale,
    Orientation,
    RotationX,
    RotationY,
    RotationZ, // "Rotation" on 2D layers
};

inline constexpr AeEditProperty kAeEditProperties[] = {
    AeEditProperty::Position,    AeEditProperty::AnchorPoint, AeEditProperty::Scale,    AeEditProperty::Orientation,
    AeEditProperty::RotationX,   AeEditProperty::RotationY,   AeEditProperty::RotationZ,
};

QString aeEditPropertyName(AeEditProperty p); // protocol name: "position", "rotationX", ...
std::optional<AeEditProperty> aeEditPropertyFromName(QStringView name);
// The name AE shows: "Position", "Point of Interest", "X Rotation", ...
QString aeEditPropertyLabel(AeEditProperty p, const AeLayer &layer, int dimension = -1);
const AeProperty &aeLayerProperty(const AeLayer &layer, AeEditProperty p);
AeProperty &aeLayerProperty(AeLayer &layer, AeEditProperty p);
// Number of values the property takes (3 or 1); 1 for one separated dimension.
int aeEditValueCount(AeEditProperty p, int dimension);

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
    // RAF 3D also writes the values that keep the layer where it is, as
    // AE's parent pick whip does. Refused when they cannot be exact.
    KeepPosition,
};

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
struct AeConflict
{
    bool parent = false; // a parent edit (layerId) rather than a property edit (target)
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
    bool undoCleared = false; // RAF 3D's undo history named something AE changed
    [[nodiscard]] bool empty() const { return dropped.isEmpty() && conflicts.isEmpty() && alreadyInAe.isEmpty(); }
};

struct AeVerification
{
    bool ok = false;
    int checked = 0;
    QStringList notApplied; // a requested change is not what AE holds
    QStringList unexpected; // something RAF 3D did not change differs
};

class AeEditSession
{
public:
    // A new read. Clears pending edits and their undo history.
    void setBase(AeCompSnapshot snapshot);
    [[nodiscard]] bool hasBase() const { return m_hasBase; }
    [[nodiscard]] const AeCompSnapshot &base() const { return m_base; }

    // --- Edits. Each returns an empty string on success, else why it is
    // refused; a refused edit changes nothing.
    // A value at the comp's current time: static properties get the value,
    // keyed ones a keyframe at the current time.
    QString setValue(const AeTarget &target, const QList<double> &value);
    QString setKey(const AeTarget &target, AeTime time, const QList<double> &value);
    QString deleteKey(const AeTarget &target, AeTime time);
    QString setInterpolation(const AeTarget &target, AeTime time, const AeKeyInterpolation &interpolation);
    QString setParent(qint64 layerId, qint64 parentId, AeParentMode mode);

    // Why the target cannot be edited at all, or empty.
    [[nodiscard]] QString whyNotEditable(const AeTarget &target) const;
    [[nodiscard]] QString whyNotEditableLayer(qint64 layerId) const;
    // Why keyframes cannot be added or changed (no exact frame timing, a
    // truncated keyframe list), or empty.
    [[nodiscard]] QString whyNoKeyEdits(const AeTarget &target) const;

    bool undo();
    [[nodiscard]] bool canUndo() const { return !m_undo.isEmpty(); }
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
    [[nodiscard]] AeCommitPlan plan(const QString &label) const;
    // Compares a read made after the commit with the request and with
    // everything RAF 3D did not change.
    [[nodiscard]] AeVerification verify(const AeCompSnapshot &after) const;
    // A new read of the same comp while edits are pending. Edits on layers
    // AE deleted are dropped (stale). An edit whose target AE changed (its
    // static value, keyframes, expression, lock, or the layer's parent)
    // becomes a conflict, unless AE now holds what the edit asks for (then
    // it is done and dropped). A change of AE's current time alone changes
    // no edit. Unrelated AE changes just become the new base. The undo
    // history survives unless it names something AE changed.
    AeRebaseResult rebase(const AeCompSnapshot &newBase);

    // --- Conflicts.
    [[nodiscard]] bool hasConflicts() const { return !m_conflicts.isEmpty() || !m_parentConflicts.isEmpty(); }
    [[nodiscard]] int conflictCount() const
    {
        return static_cast<int>(m_conflicts.size() + m_parentConflicts.size());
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

    // --- Recovery (RAF 3D closing or crashing with edits pending): the base
    // read, the edits and their conflicts as JSON, and back. importEdits
    // replays each edit through the same checks as a new edit on that base;
    // the caller then rebases onto a fresh read, which finds what AE changed
    // meanwhile. Returns the edits that could not be restored.
    [[nodiscard]] QJsonObject exportEdits() const;
    QStringList importEdits(const QJsonObject &json, QString *error = nullptr);

    // Limits RAF 3D writes (the Bridge uses the same).
    static constexpr double kMaxCoordinate = 1.0e6;
    static constexpr double kMaxScale = 1.0e5;
    static constexpr double kMaxAngle = 1.0e6;
    static constexpr double kMaxSpeed = 1.0e7;

private:
    struct State
    {
        QMap<AeTarget, QList<double>> values;
        QMap<AeTarget, QMap<AeTime, AeKeyEdit>> keys;
        QMap<qint64, qint64> parents;
        QMap<qint64, AeParentMode> parentModes;
    };

    [[nodiscard]] const AeLayer *layer(qint64 id) const;
    [[nodiscard]] QString checkValue(const AeTarget &target, const QList<double> &value) const;
    [[nodiscard]] QList<AeKeyframe> baseKeyframes(const AeTarget &target) const;
    [[nodiscard]] QList<double> baseValue(const AeTarget &target) const;
    [[nodiscard]] bool keyedAfterEdits(const AeTarget &target) const;
    [[nodiscard]] qint64 parentAfterEdits(qint64 layerId) const;
    [[nodiscard]] QString targetLabel(const AeTarget &target) const;
    [[nodiscard]] QString timeLabel(AeTime t) const;
    void commit(State next);
    // Drops conflicts whose edits no longer exist.
    void pruneConflicts();
    [[nodiscard]] QString layerLabel(qint64 layerId) const;
    // Removes the edits of one target (all dimensions when dimension < 0 is
    // not given: exact target only).
    static void removeTarget(State &state, const AeTarget &target);

    AeCompSnapshot m_base;
    bool m_hasBase = false;
    State m_state;
    QList<State> m_undo;
    QMap<AeTarget, QString> m_conflicts;     // property edit -> what AE changed
    QMap<qint64, QString> m_parentConflicts; // layer -> what AE changed
};

} // namespace raf3d::sync
