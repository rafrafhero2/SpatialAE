#pragma once

#include "Camera/Focus.h"
#include "Scene/SceneData.h"
#include "Scene/SceneDrawing.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QVariantMap>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>

namespace spatialae::ui {

class SceneViewModel;

// The focus tools: focus plane, click-to-focus, rack focus, following focus,
// and the numbers for the viewport's focus aids (docs/focus.md).
//
// The camera being focused is the one looked through, else the selected rig
// or camera, else the comp's active camera (or the rig it was made from).
//
// Focus values are edited like any other: an After Effects camera's as
// pending edits (nothing reaches After Effects before Commit), a rig's on the
// rig. A keyed Focus Distance is keyed at the playhead. Depth of Field is
// never switched on by itself.
//
// The plane, the sharp range, peaking and the blur map are viewport aids. The
// blur in them is an estimate (camera::estimatedBlur); SpatialAe never shows
// After Effects' rendered depth of field and says so where they are shown.
class FocusTools final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("FocusTools is provided by SceneViewModel.")

    // {available, why (when not), kind ("ae"|"rig"), name, lookedThrough,
    // depthOfField, focusDistance, aperture, blurLevel, blurLevelEditable,
    // keyed, sharpNear, sharpFar, sharpToInfinity, farBlur} at the playhead.
    Q_PROPERTY(QVariantMap state READ state NOTIFY changed)
    // What the next click in the viewport sets: "" (selects as usual),
    // "focus" (stays on), "from" or "to" (an end of the rack; one click).
    Q_PROPERTY(QString pickMode READ pickMode WRITE setPickMode NOTIFY pickModeChanged)
    // The ends of the next rack: {set, label, distance (now)}.
    Q_PROPERTY(QVariantMap rackFrom READ rackFrom NOTIFY changed)
    Q_PROPERTY(QVariantMap rackTo READ rackTo NOTIFY changed)
    // The viewport aids of the camera being focused: the focus plane and
    // sharp range, peaking, and the blur map. Every camera and rig has its
    // own, all off until the user switches them on; they are not saved.
    // Switching Depth of Field on switches that camera's plane on, and click
    // to focus shows the plane while it is active.
    Q_PROPERTY(bool planeShown READ planeShown WRITE setPlaneShown NOTIFY aidsChanged)
    Q_PROPERTY(bool peakingShown READ peakingShown WRITE setPeakingShown NOTIFY aidsChanged)
    Q_PROPERTY(bool blurMapShown READ blurMapShown WRITE setBlurMapShown NOTIFY aidsChanged)
    // What the last action did, or why it was refused (`problem`).
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool problem READ problem NOTIFY messageChanged)
    // For the peaking / blur map shader: {valid, axis, offset (depth from the
    // focus camera = offset + axis . view position), focusDistance, farBlur,
    // sharpBlur, halfHeight, aspect, orthographic, clipNear, clipFar}.
    Q_PROPERTY(QVariantMap effect READ effect NOTIFY effectChanged)
    // The plane's label: {visible, text, x, y}.
    Q_PROPERTY(QVariantMap label READ label NOTIFY effectChanged)

public:
    explicit FocusTools(SceneViewModel &scene, QObject *parent = nullptr);

    [[nodiscard]] QVariantMap state() const { return m_state; }
    [[nodiscard]] QString pickMode() const { return m_pickMode; }
    void setPickMode(const QString &mode);
    [[nodiscard]] QVariantMap rackFrom() const { return m_rackFrom; }
    [[nodiscard]] QVariantMap rackTo() const { return m_rackTo; }
    [[nodiscard]] bool planeShown() const { return m_shown.plane; }
    void setPlaneShown(bool on) { setAid(&Aids::plane, on); }
    [[nodiscard]] bool peakingShown() const { return m_shown.peaking; }
    void setPeakingShown(bool on) { setAid(&Aids::peaking, on); }
    [[nodiscard]] bool blurMapShown() const { return m_shown.blurMap; }
    void setBlurMapShown(bool on) { setAid(&Aids::blurMap, on); }
    [[nodiscard]] QString message() const { return m_message; }
    [[nodiscard]] bool problem() const { return m_problem; }
    [[nodiscard]] QVariantMap effect() const { return m_effect; }
    [[nodiscard]] QVariantMap label() const { return m_label; }

    // The click of the current pick mode at a viewport pixel. Layers are hit
    // on their plane, models on their surface when the viewport found one
    // (`meshHit`: `meshPoint` in world space, on object `meshObject`), else
    // on their box. False when nothing there can be focused (see message).
    Q_INVOKABLE bool pickAt(double x, double y, bool meshHit, const QVector3D &meshPoint, double meshObject);
    // The active selected object's anchor point.
    Q_INVOKABLE QString focusOnSelection();
    Q_INVOKABLE QString setRackEndToSelection(const QString &end); // "from" or "to"
    Q_INVOKABLE void clearRackEnd(const QString &end);
    // "focusDistance", "aperture", "blurLevel" (After Effects cameras) or
    // "depthOfField" (0 / 1).
    Q_INVOKABLE QString setValue(const QString &name, const QVariant &value);
    // Dragging a number: one undo step.
    Q_INVOKABLE QString beginDrag(const QString &name);
    Q_INVOKABLE void dragBy(double delta);
    Q_INVOKABLE void endDrag(double delta);
    Q_INVOKABLE void cancelDrag();
    // Focus Distance keys from the playhead over `duration` seconds, from
    // rackFrom (unset: the focus there now) to rackTo, each measured at its
    // own time (camera and layers may move). One undo step.
    Q_INVOKABLE QString createRack(double duration, const QString &ease, bool replace);
    // Keeps the selected object's anchor point in focus from the playhead
    // over `duration` seconds: measured on every frame, written as the fewest
    // linear keys that stay within kFollowTolerance. One undo step.
    Q_INVOKABLE QString followSelection(double duration, bool replace);
    static constexpr double kFollowTolerance = 0.05; // px of focus distance

    [[nodiscard]] const viewport::VertexList &lines() const { return m_lines; }
    [[nodiscard]] const viewport::VertexList &fills() const { return m_fills; }

signals:
    void changed();
    void pickModeChanged();
    void aidsChanged();
    void messageChanged();
    void effectChanged();
    void drawingChanged();

private:
    struct Aids
    {
        bool plane = false, peaking = false, blurMap = false;
        bool operator==(const Aids &) const = default;
    };
    struct Target // the camera being focused
    {
        QString rigId;          // a rig, or
        scene::ObjectId object; // an After Effects camera
        qint64 layerId = 0;
        QString name;
        bool lookedThrough = false;
        bool depthOfField = false;
        camera::RigPose pose;
        camera::FocusLens lens;
    };
    struct Subject // what should be sharp
    {
        qint64 layerId = 0;
        math::Vec3 local; // in the layer's object space
        QString name;
    };

    [[nodiscard]] std::optional<Target> findTarget() const;
    void setAid(bool Aids::*aid, bool on);
    // "<comp>/rig:<id>" or "<comp>/ae:<layer id>".
    [[nodiscard]] QString aidsKey(const QString &camera) const;
    [[nodiscard]] QString targetKey() const;
    [[nodiscard]] bool planeVisible() const { return m_shown.plane || m_pickMode == QLatin1String("focus"); }
    [[nodiscard]] std::optional<Subject> selectedSubject(QString *why) const;
    // The subject's depth from the target camera at comp time `seconds`;
    // `asRead`: an expression SpatialAe does not evaluate is involved.
    [[nodiscard]] std::optional<double> depthAt(const Target &camera, const Subject &subject, double seconds,
                                                bool *asRead = nullptr) const;
    [[nodiscard]] std::optional<double> depthNow(const Subject &subject) const;
    QString focusOn(const Subject &subject);
    QString setRackEnd(const QString &end, const Subject &subject);
    QString writeKeys(const std::function<QString(QList<anim::Keyframe> &, double sameTime)> &edit,
                      const QString &what);
    void refresh();
    void refreshView();
    QString tell(const QString &text, bool problem);
    [[nodiscard]] QString noDepthOfFieldNote() const;

    SceneViewModel &m_scene;
    std::optional<Target> m_target;
    std::optional<Subject> m_from, m_to;
    QVariantMap m_state, m_rackFrom, m_rackTo, m_effect, m_label;
    QString m_viewCamera; // ViewportController::camera() last seen
    QString m_pickMode;
    QHash<QString, Aids> m_aids; // by targetKey()
    Aids m_shown;                // of the current target
    QString m_message;
    bool m_problem = false;
    QString m_dragName; // a rig value being dragged
    double m_dragStart = 0.0;
    viewport::VertexList m_lines, m_fills;
};

} // namespace spatialae::ui
