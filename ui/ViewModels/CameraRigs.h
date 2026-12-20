#pragma once

#include "Camera/CameraSetup.h"
#include "Scene/SceneDrawing.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtQml/qqmlregistration.h>

namespace raf3d::ui {

class SceneViewModel;

// The camera rigs and viewport bookmarks of the comp being shown, for QML
// (core: camera::CameraRig, camera::CameraSetup).
//
// Rigs and bookmarks are RAF 3D's own: they are kept per comp in a file of
// RAF 3D's (`storagePath`, outside the AE project) and nothing here reaches
// After Effects or the scene: a rig is never an AE camera.
//
// Which camera the viewport looks through, and moving a rig with the mouse,
// is ViewportController's; this class holds the rigs, edits their values
// and draws them.
class CameraRigs final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("CameraRigs is provided by ViewportController.")

    // [{id, name, mode}] in creation order.
    Q_PROPERTY(QVariantList rigs READ rigs NOTIFY rigsChanged)
    // [{id, name, number}] (number: 1-based, as the Go To Bookmark keys).
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarksChanged)
    // What a rig can aim at: [{layerId, name}], a fixed point (layerId 0) first.
    Q_PROPERTY(QVariantList targetChoices READ targetChoices NOTIFY targetChoicesChanged)
    // Why the saved rigs or bookmarks could not all be read, or empty.
    Q_PROPERTY(QString loadProblem READ loadProblem NOTIFY rigsChanged)

public:
    explicit CameraRigs(SceneViewModel &scene, QObject *parent = nullptr);
    ~CameraRigs() override;

    [[nodiscard]] QVariantList rigs() const;
    [[nodiscard]] QVariantList bookmarks() const;
    [[nodiscard]] QVariantList targetChoices() const;
    [[nodiscard]] QString loadProblem() const { return m_loadProblem; }

    // Everything about one rig, for its panel: id, name, mode, position
    // [x, y, z], pan, tilt, roll, lookAt, targetLayerId, targetPoint [x, y,
    // z], targetName, targetMissing, azimuth, elevation, distance, truck,
    // pedestal, headPan, headTilt, zoom, flyStep, angleOfView (horizontal,
    // degrees, as AE shows it), focalLength (mm, AE's 36 mm film). Empty
    // for an unknown id.
    Q_INVOKABLE QVariantMap rig(const QString &id) const;
    // Sets one value (a name from rig(), with positionX/Y/Z and
    // targetPointX/Y/Z for the vectors; angleOfView and focalLength set the
    // zoom). Kept within range. Returns why not, or empty.
    Q_INVOKABLE QString setRigValue(const QString &id, const QString &field, const QVariant &value);
    // Another mode, seen from the same place in the same direction.
    Q_INVOKABLE QString setRigMode(const QString &id, const QString &mode);
    // Aims at a layer (its AE layer id) or, with 0, at a fixed point where
    // the target is now. The camera stays where it is.
    Q_INVOKABLE QString setRigTarget(const QString &id, qint64 layerId);
    Q_INVOKABLE QString renameRig(const QString &id, const QString &name);
    Q_INVOKABLE QString duplicateRig(const QString &id);
    Q_INVOKABLE bool deleteRig(const QString &id);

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

    // --- For ViewportController -----------------------------------------
    [[nodiscard]] const camera::CameraSetup &setup() const { return m_setup; }
    [[nodiscard]] const camera::CameraRig *find(const QString &id) const { return m_setup.rig(id); }
    // A rig as moved by the viewport (kept within range).
    void updateRig(const camera::CameraRig &rig);
    // A new rig of `mode` at a pose; returns its id.
    QString addRig(camera::RigMode mode, const math::Vec3 &position, const math::Quat &rotation,
                   double pivotDistance, double zoom);
    QString addBookmark(const camera::CameraBookmark &bookmark); // gives it an id and a name when empty
    bool replaceBookmark(const camera::CameraBookmark &bookmark); // same id
    [[nodiscard]] const camera::CameraBookmark *bookmark(const QString &id) const;
    [[nodiscard]] math::Vec3 targetPoint(const camera::CameraRig &rig) const;
    [[nodiscard]] camera::RigPose pose(const camera::CameraRig &rig) const;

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

signals:
    void rigsChanged();
    void bookmarksChanged();
    void targetChoicesChanged();
    void rigChanged(const QString &id); // a rig's values
    void drawingChanged();
    void undoChanged();

private:
    void changed(bool rigList, bool bookmarkList);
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
    QString m_storagePath;
    QString m_comp;
    QString m_loadProblem;
    QTimer m_saveTimer;
    struct UndoStep
    {
        camera::CameraSetup setup; // as it was before the step
        quint64 serial = 0;
    };
    QList<UndoStep> m_undo;
    QString m_lastMergeKey;
    QElapsedTimer m_sinceLastChange;
    bool m_dirty = false;
};

} // namespace raf3d::ui
