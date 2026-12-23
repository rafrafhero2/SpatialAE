#pragma once

#include "Animation/Animation.h"
#include "Animation/KeyEditing.h"
#include "Sync/AeEdits.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>

namespace spatialae::ui {

class SceneViewModel;
class CameraRigs;

// Keyframe selection and timing edits for the Timeline and the Graph Editor
// (core: anim::KeyEditing), on two kinds of keys alike:
// - After Effects keys: edited as pending AeEditSession edits (nothing
//   reaches AE before Commit; Edit > Undo undoes them), keeping AE's own
//   ease entries, tangents and flags of keys that are not changed;
// - camera rig keys: SpatialAe's own (CameraRigs, local undo).
// An edit that touches both kinds is two undo steps (one per history).
//
// Channels: "L|<layerId>|<property>|<dimension>" (AE property name as the
// protocol's, dimension -1 or a separated dimension) and
// "R|<rigId>|<param>" (camera::rigParams). Tracks: "L|<layerId>" and
// "R|<rigId>". Keys: "<channel>@<seconds>".
class KeyframeEditor final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("KeyframeEditor is provided by SceneViewModel.")

    // Bumped whenever keys or rigs change: views re-read. The selection has
    // its own signal: the Timeline need not read every key again for it.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QStringList selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY selectionChanged)
    // The Timeline's rows, top to bottom: {type: "layer"|"rig"|"prop", track,
    // data (a timeline track, a rigTracks() entry, or a property with its
    // keys), open, keys (rigs: merged by time)}. Changes only when what it
    // holds does.
    Q_PROPERTY(QVariantList timelineRows READ timelineRows NOTIFY timelineRowsChanged)
    // The tracks twirled open (UI state, not saved).
    Q_PROPERTY(QStringList expandedTracks READ expandedTracks WRITE setExpandedTracks NOTIFY expandedTracksChanged)
    // Selected keys: {<track or channel>: {<time in ms>: true}}.
    Q_PROPERTY(QVariantMap selectedTimes READ selectedTimes NOTIFY selectionChanged)
    // The channels the Graph Editor shows; empty: those of the selected keys.
    Q_PROPERTY(QStringList graphChannels READ graphChannels WRITE setGraphChannels NOTIFY selectionChanged)
    Q_PROPERTY(bool canPasteKeys READ canPasteKeys NOTIFY changed)
    Q_PROPERTY(bool canPasteEase READ canPasteEase NOTIFY changed)
    // [{id, name, side}]: the one-click eases, then the curated presets.
    Q_PROPERTY(QVariantList easePresets READ easePresets CONSTANT)
    // Why the last edit was refused, or what it did ("" when fine).
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    KeyframeEditor(SceneViewModel &scene, CameraRigs &rigs, QObject *parent = nullptr);

    [[nodiscard]] int revision() const { return m_revision; }
    [[nodiscard]] QStringList selection() const { return m_selection; }
    [[nodiscard]] QVariantList timelineRows() const { return m_timelineRows; }
    [[nodiscard]] QStringList expandedTracks() const { return m_expandedTracks; }
    void setExpandedTracks(const QStringList &tracks);
    [[nodiscard]] QVariantMap selectedTimes() const { return m_selectedTimes; }
    [[nodiscard]] int selectionCount() const { return static_cast<int>(m_selection.size()); }
    [[nodiscard]] QStringList graphChannels() const { return m_graphChannels; }
    void setGraphChannels(const QStringList &channels);
    [[nodiscard]] bool canPasteKeys() const { return !m_keyClipboard.isEmpty(); }
    [[nodiscard]] bool canPasteEase() const { return m_easeClipboard.has_value(); }
    [[nodiscard]] static QVariantList easePresets();
    [[nodiscard]] QString message() const { return m_message; }

    // The animated properties of a track, in panel order: [{channel, label,
    // unit, keys: [{id, time, interpolation ("linear"|"bezier"|"hold"|
    // "mixed"), selected, edited}], editable, why}].
    Q_INVOKABLE QVariantList rows(const QString &track) const;
    // A track's keys merged by time: [{time, selected, interpolation}].
    Q_INVOKABLE QVariantList trackKeys(const QString &track) const;
    // U: which tracks to twirl ({tracks, open}) to show keyframed
    // properties: those of the selected layers and rigs, or every one when
    // nothing is selected. `open` is false when they are all in `expanded`
    // already. No tracks: nothing to show.
    Q_INVOKABLE QVariantMap animatedTracksToggle(const QStringList &expanded) const;
    // Rig tracks for the Timeline: [{track, rigId, name, mode, keyCount}].
    Q_INVOKABLE QVariantList rigTracks() const;

    // mode: "replace", "add" or "toggle".
    Q_INVOKABLE void select(const QStringList &keyIds, const QString &mode);
    // Every key of a track or channel within half a frame of `time`.
    Q_INVOKABLE void selectAt(const QString &trackOrChannel, double time, const QString &mode);
    // Every key of the tracks or channels between two times.
    Q_INVOKABLE void selectBetween(const QStringList &tracksOrChannels, double from, double to, const QString &mode);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(const QString &keyId) const { return m_selection.contains(keyId); }

    // Retimes the selected keys by whole frames (rounded). Refused when a
    // key would land on another key or outside the comp.
    Q_INVOKABLE QString moveSelected(double seconds);
    Q_INVOKABLE QString deleteSelected();
    Q_INVOKABLE QString copySelected();
    // At the playhead, on the same properties: of the focused track (the
    // last one clicked) when the keys came from one track of the same kind.
    Q_INVOKABLE QString paste();
    // An easePresets() id: "easyEase" (F9), "easeIn" (Shift+F9), "easeOut"
    // (Ctrl+Shift+F9), "linear", "hold", "snappyPop", ...
    Q_INVOKABLE QString applyEase(const QString &preset);
    // The first selected key's ease, and onto the selected keys.
    Q_INVOKABLE QString copyEase();
    Q_INVOKABLE QString pasteEase();

    // Replaces one channel's keys as one undo step: `edit` changes the list
    // it is given (After Effects keys: times are put on the comp's exact
    // frames). Keys that keep their time keep everything `edit` leaves alone.
    // Returns why not, or empty; then nothing changed.
    QString replaceKeys(const QString &channelId, const std::function<QString(QList<anim::Keyframe> &)> &edit,
                        const QString &what);

    // --- Graph Editor ---------------------------------------------------
    // mode: "value" or "speed". {curves: [{channel, dimension, label, color
    // ("x"|"y"|"z"|"w"|"a"...), unit, points: [t0, v0, t1, v1, ...], keys:
    // [{id, index, t, v, selected, in: {valid, t, v}, out: {...}}],
    // handlesNote}], tMin, tMax, vMin, vMax (to frame everything)}.
    Q_INVOKABLE QVariantMap graph(const QString &mode, double t0, double t1, int samples) const;
    // A Bezier handle drag: begin, then moves (graph coordinates; lock
    // "none", "influence" (Shift, horizontal) or "speed" (Shift, vertical);
    // smooth keeps both sides' speeds equal), then end or cancel. One undo
    // step. drag returns the live readout {ok, influence, speed, unit,
    // snapped, why}. `snap`: graph value units within which the handle snaps
    // to zero speed (anim::dragGraphHandle), 0 for none.
    Q_INVOKABLE bool beginHandleDrag(const QString &keyId);
    Q_INVOKABLE QVariantMap dragHandle(const QString &keyId, const QString &side, int dimension, const QString &mode,
                                       double t, double v, const QString &lock, bool smooth, double snap = 0.0);
    // Multi-handle drag: moves all handles in `handles` together from their
    // drag-start snapshot using the delta produced by dragging `anchorKeyId`.
    // Each entry in `handles` is {keyId, side, dimension}.
    Q_INVOKABLE bool beginMultiHandleDrag(const QVariantList &handles, const QString &anchorKeyId,
                                          const QString &anchorSide, int anchorDimension, const QString &mode);
    Q_INVOKABLE QVariantMap dragHandles(const QString &anchorKeyId, const QString &anchorSide, int anchorDimension,
                                        const QString &mode, double t, double v, const QString &lock, bool smooth,
                                        double snap = 0.0);
    Q_INVOKABLE void endHandleDrag();
    Q_INVOKABLE void cancelHandleDrag();

signals:
    void changed();
    void selectionChanged(); // selected keys, or the Graph Editor's channels
    void messageChanged();
    void timelineRowsChanged();
    void expandedTracksChanged();

private:
    struct Channel
    {
        QString id;
        bool rig = false;
        bool path = false; // the points of a Path rig ("R|<rig>|path")
        qint64 layerId = 0;
        sync::AeEditProperty property = sync::AeEditProperty::Position;
        int dimension = -1;
        QString rigId;
        QString param; // the rig's track (camera::rigTrackId)
        bool motionLayer = false; // a layer stacked on the value
        bool enabled = true;      // it adds to the value
        // Read:
        QString label;
        QString unit;
        anim::ChannelKind kind = anim::ChannelKind::Generic;
        int dimensions = 1;
        QList<anim::Keyframe> keys;
        QList<sync::AeKeyframe> ae; // the AE keys behind `keys`
        bool missingTangents = false;
        QString why; // not editable
    };
    struct Edit
    {
        QList<anim::Keyframe> keys;
        QList<int> origin;           // index in the channel's keys before, -1: new
        QList<sync::AeTime> aeTimes; // AE: each key's time (new or as it was)
    };
    struct CopiedKey
    {
        QString channel;
        double offset = 0.0; // seconds after the first copied key
        anim::Keyframe key;
        int easeCount = 1;
    };

    [[nodiscard]] std::optional<Channel> channel(const QString &id) const;
    [[nodiscard]] QList<Channel> trackChannels(const QString &track) const;
    [[nodiscard]] static QString keyId(const QString &channel, double seconds);
    // Selected keys by channel: channel id -> key indices.
    [[nodiscard]] QList<QPair<Channel, QList<int>>> selectedByChannel() const;
    // Writes one channel's new keys. AE edits go to the open group.
    QString write(const Channel &before, const Edit &after, const QString &mergeKey);
    // Runs `edit` over channels as one undo step per history.
    QString run(const QList<Channel> &channels, const std::function<QString(const Channel &, Edit &)> &edit,
                const QString &what);
    [[nodiscard]] std::optional<sync::AeTime> aeTimeAt(double seconds) const;
    [[nodiscard]] std::optional<sync::AeTime> aeShifted(const sync::AeTime &t, qint64 frames) const;
    [[nodiscard]] double frameDuration() const;
    void setMessage(const QString &message);
    void bump();
    void pruneSelection();
    // Adds keys not selected yet.
    void addSelected(const QStringList &ids);
    void selectionWasChanged();
    void refreshRows();

    struct DragHandleRef
    {
        QString channelId;
        QString keyId;
        int keyIndex = -1;
        anim::KeySide side = anim::KeySide::Out;
        int dimension = 0;
        double startInfluence = 0.0;
        double startSpeed = 0.0;
        bool valid = false;
    };
    struct DragChannelSnapshot
    {
        Channel channel;
        Edit baseEdit;
    };

    SceneViewModel &m_scene;
    CameraRigs &m_rigs;
    int m_revision = 0;
    QStringList m_selection;
    QSet<QString> m_selected; // the same, for lookups (selectionWasChanged)
    QStringList m_graphChannels;
    QVariantMap m_selectedTimes;
    QVariantList m_timelineRows;
    QStringList m_expandedTracks;
    bool m_rowsQueued = false;
    QString m_focusTrack;
    QList<CopiedKey> m_keyClipboard;
    std::optional<anim::EaseShape> m_easeClipboard;
    QString m_message;
    int m_opCount = 0;
    bool m_handleDrag = false;
    bool m_handleAe = false;
    bool m_handleRig = false;
    bool m_handleChanged = false;
    bool m_handleMulti = false;
    bool m_suppressBump = false;
    QString m_handleMerge;
    QString m_handleAnchorKeyId;
    anim::KeySide m_handleAnchorSide = anim::KeySide::Out;
    int m_handleAnchorDim = 0;
    QList<DragHandleRef> m_dragHandles;
    QHash<QString, DragChannelSnapshot> m_dragChannels;
};

} // namespace spatialae::ui
