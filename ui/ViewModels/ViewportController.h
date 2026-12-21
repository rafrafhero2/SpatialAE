#pragma once

#include "CameraRigs.h"
#include "Gizmos/TransformGizmo.h"
#include "Navigation/OrbitView.h"
#include "Navigation/ViewProjection.h"

#include <QtCore/QObject>
#include <QtCore/QVariantList>
#include <QtGui/QQuaternion>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

#include <optional>

namespace raf3d::ui {

class SceneViewModel;

// The viewport for QML: the navigation camera (viewport::OrbitView), and the
// editor interaction that needs exact math: picking, box selection and the
// transform gizmo (viewport::ViewProjection, viewport::TransformGizmo).
//
// Navigation never changes the scene or After Effects. A gizmo drag becomes
// pending After Effects edits through SceneViewModel, like an Inspector edit.
//
// What the view looks through (`camera`):
//   "free"        the navigation camera alone;
//   "ae:<layer>"  an After Effects camera (by its AE layer id): its pose is
//                 copied into the view and follows it as the scene changes.
//                 Navigating leaves it for the free view: the AE camera is
//                 never moved by navigation;
//   "rig:<id>"    a RAF 3D camera rig (CameraRigs): navigating steers the rig
//                 in its own way (Free, Orbit, Advanced). A rig is RAF 3D's
//                 own; steering it changes nothing in the scene or in AE.
class ViewportController final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("ViewportController is provided by SceneViewModel.")

    Q_PROPERTY(QVector3D position READ position NOTIFY viewChanged)
    Q_PROPERTY(QQuaternion rotation READ rotation NOTIFY viewChanged)
    Q_PROPERTY(double fieldOfView READ fieldOfView NOTIFY viewChanged) // vertical, degrees
    Q_PROPERTY(double clipNear READ clipNear NOTIFY viewChanged)
    Q_PROPERTY(double clipFar READ clipFar NOTIFY viewChanged)
    // Orthographic projection; magnification is pixels per world unit, for
    // Qt Quick 3D's OrthographicCamera.
    Q_PROPERTY(bool orthographic READ orthographic WRITE setOrthographic NOTIFY viewChanged)
    Q_PROPERTY(double orthoMagnification READ orthoMagnification NOTIFY viewChanged)
    // Width / height of the viewport in pixels; set by QML on resize.
    Q_PROPERTY(double aspect READ aspect NOTIFY aspectChanged)
    // Name of the camera being looked through, empty for the free view.
    Q_PROPERTY(QString lookingThrough READ lookingThrough NOTIFY viewChanged)
    // "free", "ae:<layer id>", "rig:<id>" or "path:<id>" (see above).
    Q_PROPERTY(QString camera READ camera NOTIFY viewChanged)
    // The rig being looked through, or empty.
    Q_PROPERTY(QString activeRig READ activeRig NOTIFY viewChanged)
    // The camera path being looked through (at the playhead), or empty.
    Q_PROPERTY(QString activePath READ activePath NOTIFY viewChanged)
    // A path point or handle is being dragged.
    Q_PROPERTY(bool pathDragging READ pathDragging NOTIFY pathDraggingChanged)
    // The name of the AE camera or rig looked through, or empty.
    Q_PROPERTY(QString cameraName READ cameraName NOTIFY viewChanged)
    // What the view can look through, in switching order: the free view, AE
    // cameras (layer order), rigs, then camera paths: [{key, name, kind}]
    // with kind "free", "ae", "rig" or "path".
    Q_PROPERTY(QVariantList cameraChoices READ cameraChoices NOTIFY cameraChoicesChanged)
    Q_PROPERTY(CameraRigs *rigs READ rigs CONSTANT)
    // After Effects' X, Y and Z as the view shows them, for the axis
    // indicator: [{label, x, y, depth}] (x right, y down, depth > 0 towards
    // the viewer; viewport::aeAxesOnScreen).
    Q_PROPERTY(QVariantList axes READ axes NOTIFY viewChanged)
    // Names of cameras and lights (not the active object, which has the
    // gizmo) at their place on screen: [{text, x, y, kind, selected}].
    Q_PROPERTY(QVariantList labels READ labels NOTIFY gizmoChanged)

    // --- Transform gizmo ---
    // "move", "rotate" or "scale".
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY toolChanged)
    // Move and rotate along the object's own axes instead of AE's world axes.
    // Scale is always along the object's own axes (AE's Scale is local).
    Q_PROPERTY(bool localSpace READ localSpace WRITE setLocalSpace NOTIFY toolChanged)
    // The gizmo as screen polylines: [{part, axis, filled, behind, points}];
    // part is "x", "y", "z", "xy", "yz", "zx" or "center", axis 0-2 or -1.
    Q_PROPERTY(QVariantList gizmo READ gizmo NOTIFY gizmoChanged)
    // Why no gizmo is shown for the selection (a locked layer), or empty.
    Q_PROPERTY(QString gizmoUnavailable READ gizmoUnavailable NOTIFY gizmoChanged)
    Q_PROPERTY(bool gizmoDragging READ gizmoDragging NOTIFY gizmoDraggingChanged)
    Q_PROPERTY(QString gizmoDragPart READ gizmoDragPart NOTIFY gizmoDraggingChanged)
    // While dragging: the change so far ("X +120.0  Y 0.0  Z 0.0 px"), and why
    // some of it could not be applied.
    Q_PROPERTY(QString gizmoReadout READ gizmoReadout NOTIFY gizmoReadoutChanged)
    Q_PROPERTY(QString gizmoProblem READ gizmoProblem NOTIFY gizmoReadoutChanged)

public:
    explicit ViewportController(SceneViewModel &scene, QObject *parent = nullptr);

    [[nodiscard]] QVector3D position() const;
    [[nodiscard]] QQuaternion rotation() const;
    [[nodiscard]] double fieldOfView() const { return m_view.pose().verticalFovDegrees; }
    [[nodiscard]] double clipNear() const;
    [[nodiscard]] double clipFar() const;
    [[nodiscard]] bool orthographic() const { return m_view.orthographic(); }
    void setOrthographic(bool on);
    [[nodiscard]] double orthoMagnification() const;
    [[nodiscard]] double aspect() const { return m_width / m_height; }
    [[nodiscard]] QString lookingThrough() const { return m_lookingThrough; }
    [[nodiscard]] QString camera() const;
    [[nodiscard]] QString activeRig() const { return m_activeRig; }
    [[nodiscard]] QString cameraName() const;
    [[nodiscard]] QVariantList cameraChoices() const;
    [[nodiscard]] CameraRigs *rigs() const { return m_rigs; }
    [[nodiscard]] QVariantList axes() const;
    [[nodiscard]] QVariantList labels() const;
    [[nodiscard]] QString tool() const;
    void setTool(const QString &tool);
    [[nodiscard]] bool localSpace() const { return m_local; }
    void setLocalSpace(bool local);
    // Snapping steps (Ctrl while dragging): world units (AE px), degrees,
    // and percent of scale. Values not above zero keep the current step.
    void setSnapSteps(double move, double degrees, double scalePercent);
    [[nodiscard]] QVariantList gizmo() const;
    [[nodiscard]] QString gizmoUnavailable() const;
    [[nodiscard]] bool gizmoDragging() const { return m_drag.has_value(); }
    [[nodiscard]] QString gizmoDragPart() const;
    [[nodiscard]] QString gizmoReadout() const { return m_readout; }
    [[nodiscard]] QString gizmoProblem() const { return m_problem; }

    // The viewport's size in pixels; QML calls this on resize.
    Q_INVOKABLE void setViewportSize(double width, double height);

    // Mouse deltas in pixels. On a rig they steer the rig (orbit: Free looks
    // around or circles its target, Orbit and Advanced swing the boom; pan:
    // Free moves, Orbit moves its target, Advanced trucks and pedestals).
    Q_INVOKABLE void orbit(double dx, double dy);
    // Looks around from where the camera is: an Advanced rig turns its head;
    // elsewhere as orbit.
    Q_INVOKABLE void look(double dx, double dy);
    Q_INVOKABLE void pan(double dx, double dy);
    Q_INVOKABLE void dolly(double steps);
    // Keyboard flying on a rig, in steps of its fly distance along its view
    // (forward), right and up. False when no rig is looked through.
    Q_INVOKABLE bool fly(double forward, double right, double up);

    // --- Cameras -----------------------------------------------------------
    // Looks through a camera choice (`cameraChoices` key). False when there
    // is no such camera.
    Q_INVOKABLE bool switchTo(const QString &key);
    // The next (step 1) or previous (-1) camera choice, wrapping around.
    Q_INVOKABLE void nextCamera(int step);
    // Stops looking through a camera; the view stays where it is.
    Q_INVOKABLE void freeView();
    // A new rig ("free", "orbit" or "advanced") placed where the view is, and
    // looks through it. Returns its id, or empty.
    Q_INVOKABLE QString newRig(const QString &mode);
    // --- Camera paths (CameraRigs holds them) ------------------------------
    [[nodiscard]] QString activePath() const;
    // A new path from a preset (CameraRigs::pathPresets id), starting where
    // the view is and looking at its pivot, at the playhead, lasting
    // `duration` seconds; `amount` in the preset's unit (NaN: its default).
    // Looks through it and edits it. Returns its id, or empty.
    Q_INVOKABLE QString newPath(const QString &preset, double amount, double duration);
    // The preset's default amount from where the view is now.
    Q_INVOKABLE double presetDefaultAmount(const QString &preset) const;
    // The edited path's point or handle under a pixel: {index, part} with
    // part "point", "in", "out", "target" (a point's own target) or "aim"
    // (the path's target); empty when none.
    Q_INVOKABLE QVariantMap pathHandleAt(double x, double y) const;
    // Drags it in the plane facing the view. `breakHandles` lets a handle
    // move without its partner (else the partner stays opposite). One undo
    // step per drag.
    Q_INVOKABLE bool beginPathDrag(double x, double y);
    Q_INVOKABLE void dragPath(double x, double y, bool breakHandles);
    Q_INVOKABLE void endPathDrag();
    Q_INVOKABLE void cancelPathDrag();
    [[nodiscard]] bool pathDragging() const { return m_pathDrag.has_value(); }

    // Points the active rig at the selected layer (the active one). Returns
    // why not, or empty.
    Q_INVOKABLE QString aimRigAtSelection();
    // Sets After Effects camera layer `layerId` to see what rig `rigId`
    // sees now: Position, Point of Interest (two-node: the rig's target when
    // it aims at it, else on the view axis at the zoom distance), X/Y/Z
    // Rotation and Zoom, as pending edits (one undo step). Nothing reaches
    // After Effects before Commit. Returns {ok, message}.
    Q_INVOKABLE QVariantMap applyRigToAeCamera(const QString &rigId, qint64 layerId);
    // Writes camera path `pathId` to AE camera `layerId` (0: a new two-node
    // camera named `newCameraName`) as pending keyframe edits. Returns
    // {ok, message, cameraId}.
    Q_INVOKABLE QVariantMap applyPathToAeCamera(const QString &pathId, qint64 layerId, const QString &newCameraName,
                                                bool replaceInRange);
    // Writes rig `rigId`'s animation to AE camera `layerId` (0: a new
    // two-node camera) as pending keyframe edits: a Path rig's path as one
    // key per point; any other keyed rig (or a path with keyed progress)
    // only with `bake`, as one linear key per frame over its keys' range
    // (CameraRigs::bakeInfo says what that writes). Returns {ok, message,
    // cameraId, needsBake}.
    Q_INVOKABLE QVariantMap writeRigToAeCamera(const QString &rigId, qint64 layerId, const QString &newCameraName,
                                               bool replaceInRange, bool bake);
    // What writeRigToAeCamera() would do for a rig: {kind: "path"|"bake"|
    // "static", first, last, frames}.
    Q_INVOKABLE QVariantMap rigWriteInfo(const QString &rigId) const;
    // Saves the current view as a bookmark; returns its id.
    Q_INVOKABLE QString addBookmark();
    // Shows a bookmark (by id), as a free view. False when there is none.
    Q_INVOKABLE bool goToBookmark(const QString &id);
    // By number, 1 for the first.
    Q_INVOKABLE bool goToBookmarkNumber(int number);
    // Replaces a bookmark's view with the current one.
    Q_INVOKABLE bool updateBookmark(const QString &id);
    // AE's default comp view (Home).
    Q_INVOKABLE void resetToComp();
    // Turns the view around its pivot to one of AE's fixed views: "front",
    // "back", "left", "right", "top" or "bottom" (viewport::ViewPreset), in
    // orthographic projection as AE shows them; orbiting away returns to
    // perspective. False for another name.
    Q_INVOKABLE bool showPreset(const QString &name);
    // Frames the selection, or everything when nothing is selected (F).
    Q_INVOKABLE void frameSelection();
    // Frames everything (A).
    Q_INVOKABLE void frameAll();
    // Looks through the camera AE renders with at the read time (or the
    // selected camera when one is selected). False when there is none.
    Q_INVOKABLE bool lookThroughCamera();

    // Selection from the viewport. `mode` is SceneViewModel::SelectMode.
    Q_INVOKABLE void pickAt(double x, double y, int mode);
    Q_INVOKABLE void selectInRect(double x0, double y0, double x1, double y1, int mode);

    // The gizmo handle under a pixel ("" for none).
    Q_INVOKABLE QString gizmoPartAt(double x, double y) const;
    // Starts dragging the handle under the pixel; false when there is none
    // or nothing can be changed (gizmoProblem says why).
    Q_INVOKABLE bool beginGizmoDrag(double x, double y);
    // `snap`: moves, turns and scale in the snapping steps (Preferences;
    // default 10 px, 15 degrees, 10 %).
    Q_INVOKABLE void dragGizmo(double x, double y, bool snap);
    Q_INVOKABLE void endGizmoDrag();
    Q_INVOKABLE void cancelGizmoDrag();

    // Where camera rigs and bookmarks are kept (CameraRigs::setStoragePath).
    void setCameraStorage(const QString &path);
    // Called by SceneViewModel after a new scene arrived.
    void sceneReplaced(bool keepView);
    [[nodiscard]] viewport::ViewProjection projection() const;

signals:
    void viewChanged();
    void cameraChoicesChanged();
    void aspectChanged();
    void toolChanged();
    void gizmoChanged();
    void gizmoDraggingChanged();
    void gizmoReadoutChanged();
    void pathDraggingChanged();

private:
    void leaveLookThrough();
    // Shows the active rig's pose (after it changed, or the scene did).
    void applyRig();
    // Re-reads the AE camera being looked through; leaves it if it is gone.
    void followAeCamera();
    bool lookThroughObject(scene::ObjectId camera);
    void frameBox(const math::Vec3 &min, const math::Vec3 &max);
    [[nodiscard]] scene::ObjectId aeCameraForLayer(qint64 layerId) const;
    // The view's eye, in perspective (also when the view is orthographic).
    [[nodiscard]] math::Vec3 perspectiveEye() const;
    void onSceneChanged();
    void setActiveRig(const QString &id);
    void leavePresetProjection();
    void setReadout(const QString &readout, const QString &problem);
    [[nodiscard]] std::optional<viewport::GizmoFrame> currentFrame() const;

    SceneViewModel &m_scene;
    viewport::OrbitView m_view;
    double m_width = 1600.0;
    double m_height = 900.0;
    double m_fitZoom = 0.0; // the lens being fitted to the viewport (comp or camera zoom)
    QString m_lookingThrough;
    qint64 m_lookingThroughLayer = 0; // AE layer id of that camera (0: none, or not from AE)
    scene::ObjectId m_lookingThroughObject;
    QString m_activeRig;
    // The rig looked through, at the playhead, when the mouse can steer it.
    [[nodiscard]] std::optional<camera::CameraRig> steeredRig() const;
    struct PathDrag
    {
        QString id;
        int index = -1;
        QString part;
        math::Vec3 startWorld; // RAF
        camera::CameraPath startPath;
        QString mergeKey;
    };
    std::optional<PathDrag> m_pathDrag;
    int m_pathDragCount = 0;
    CameraRigs *m_rigs = nullptr;
    bool m_initialized = false;
    bool m_orthoFromPreset = false; // orthographic because a preset asked for it

    viewport::GizmoTool m_tool = viewport::GizmoTool::Move;
    viewport::GizmoSnap m_snapSteps;
    bool m_local = false;
    std::optional<viewport::GizmoDrag> m_drag;
    QString m_readout;
    QString m_problem;
};

} // namespace raf3d::ui
