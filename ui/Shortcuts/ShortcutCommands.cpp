#include "Shortcuts/ShortcutCommands.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QHash>

namespace spatialae::shortcuts {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("Shortcuts", text);
}

} // namespace

const QList<Scope> &allScopes()
{
    static const QList<Scope> scopes{Scope::Application, Scope::Viewport, Scope::Timeline, Scope::GraphEditor,
                                     Scope::CameraRig};
    return scopes;
}

QString scopeId(Scope scope)
{
    switch (scope) {
    case Scope::Application: return QStringLiteral("application");
    case Scope::Viewport: return QStringLiteral("viewport");
    case Scope::Timeline: return QStringLiteral("timeline");
    case Scope::GraphEditor: return QStringLiteral("graphEditor");
    case Scope::CameraRig: return QStringLiteral("cameraRig");
    }
    return {};
}

QString scopeLabel(Scope scope)
{
    switch (scope) {
    case Scope::Application: return tr("Application");
    case Scope::Viewport: return tr("Viewport");
    case Scope::Timeline: return tr("Timeline");
    case Scope::GraphEditor: return tr("Graph Editor");
    case Scope::CameraRig: return tr("Camera Rig");
    }
    return {};
}

const QList<Command> &commands()
{
    constexpr Scope app = Scope::Application;
    static const QList<Command> list{
        {QStringLiteral("file.read"), app, tr("File"), tr("Read Active Comp")},
        {QStringLiteral("file.importModel"), app, tr("File"), tr("Import 3D Model")},
        {QStringLiteral("file.exit"), app, tr("File"), tr("Exit")},
        {QStringLiteral("edit.undo"), app, tr("Edit"), tr("Undo Edit")},
        {QStringLiteral("edit.redo"), app, tr("Edit"), tr("Redo Edit")},
        {QStringLiteral("edit.selectAll"), app, tr("Edit"), tr("Select All")},
        {QStringLiteral("edit.deselectAll"), app, tr("Edit"), tr("Deselect All")},
        {QStringLiteral("keys.delete"), app, tr("Edit"), tr("Delete (keyframes, layers or rig)")},
        {QStringLiteral("edit.cancel"), app, tr("Edit"), tr("Cancel / Clear Selection"), true},
        {QStringLiteral("edit.commit"), app, tr("Edit"), tr("Commit to After Effects")},
        {QStringLiteral("edit.discard"), app, tr("Edit"), tr("Discard Edits")},
        {QStringLiteral("edit.preferences"), app, tr("Edit"), tr("Preferences")},
        {QStringLiteral("edit.shortcuts"), app, tr("Edit"), tr("Keyboard Shortcuts")},
        {QStringLiteral("layer.rename"), app, tr("Layer"), tr("Rename")},
        {QStringLiteral("layer.convertTo3D"), app, tr("Layer"), tr("Convert to 3D")},
        {QStringLiteral("layer.video"), app, tr("Layer"), tr("Show / Hide (Video)")},
        {QStringLiteral("layer.lock"), app, tr("Layer"), tr("Lock / Unlock")},
        {QStringLiteral("layer.unparent"), app, tr("Layer"), tr("Unparent")},
        {QStringLiteral("layer.bringToFront"), app, tr("Layer"), tr("Bring to Front")},
        {QStringLiteral("layer.bringForward"), app, tr("Layer"), tr("Bring Forward")},
        {QStringLiteral("layer.sendBackward"), app, tr("Layer"), tr("Send Backward")},
        {QStringLiteral("layer.sendToBack"), app, tr("Layer"), tr("Send to Back")},
        {QStringLiteral("view.compView"), app, tr("View"), tr("Comp View")},
        {QStringLiteral("view.frameSelection"), app, tr("View"), tr("Frame Selection")},
        {QStringLiteral("view.frameAll"), app, tr("View"), tr("Frame All")},
        {QStringLiteral("view.lookThrough"), app, tr("View"), tr("Look Through Camera")},
        {QStringLiteral("view.orthographic"), app, tr("View"), tr("Orthographic")},
        {QStringLiteral("view.front"), app, tr("View"), tr("Front View")},
        {QStringLiteral("view.back"), app, tr("View"), tr("Back View")},
        {QStringLiteral("view.left"), app, tr("View"), tr("Left View")},
        {QStringLiteral("view.right"), app, tr("View"), tr("Right View")},
        {QStringLiteral("view.top"), app, tr("View"), tr("Top View")},
        {QStringLiteral("view.bottom"), app, tr("View"), tr("Bottom View")},
        {QStringLiteral("view.grid"), app, tr("View"), tr("Grid and Axes")},
        {QStringLiteral("view.parentLinks"), app, tr("View"), tr("Parent Links")},
        {QStringLiteral("view.names"), app, tr("View"), tr("Camera and Light Names")},
        {QStringLiteral("view.show2D"), app, tr("View"), tr("Show 2D Layers")},
        {QStringLiteral("view.guideThirds"), app, tr("View"), tr("Rule of Thirds")},
        {QStringLiteral("view.guideSafe"), app, tr("View"), tr("Title / Action Safe")},
        {QStringLiteral("view.guideCenter"), app, tr("View"), tr("Center Crosshair")},
        {QStringLiteral("view.aeLights"), app, tr("View"), tr("Use After Effects Lights")},
        {QStringLiteral("view.textured"), app, tr("View"), tr("Textured View")},
        {QStringLiteral("view.refreshTextures"), app, tr("View"), tr("Refresh Textures")},
        {QStringLiteral("view.maximize"), app, tr("View"), tr("Maximize Viewport")},
        {QStringLiteral("transform.move"), app, tr("Transform"), tr("Move")},
        {QStringLiteral("transform.rotate"), app, tr("Transform"), tr("Rotate")},
        {QStringLiteral("transform.scale"), app, tr("Transform"), tr("Scale")},
        {QStringLiteral("transform.localAxes"), app, tr("Transform"), tr("Local Axes")},
        {QStringLiteral("time.play"), app, tr("Time"), tr("Play / Pause")},
        {QStringLiteral("time.nextFrame"), app, tr("Time"), tr("Next Frame")},
        {QStringLiteral("time.previousFrame"), app, tr("Time"), tr("Previous Frame")},
        {QStringLiteral("time.forward10"), app, tr("Time"), tr("Forward 10 Frames")},
        {QStringLiteral("time.back10"), app, tr("Time"), tr("Back 10 Frames")},
        {QStringLiteral("time.start"), app, tr("Time"), tr("Go to Start")},
        {QStringLiteral("time.end"), app, tr("Time"), tr("Go to End")},
        {QStringLiteral("time.readTime"), app, tr("Time"), tr("Go to After Effects' Time")},
        {QStringLiteral("keys.easyEase"), app, tr("Keyframes"), tr("Easy Ease")},
        {QStringLiteral("keys.easeIn"), app, tr("Keyframes"), tr("Easy Ease In")},
        {QStringLiteral("keys.easeOut"), app, tr("Keyframes"), tr("Easy Ease Out")},
        {QStringLiteral("keys.linear"), app, tr("Keyframes"), tr("Linear")},
        {QStringLiteral("keys.hold"), app, tr("Keyframes"), tr("Hold Keyframe")},
        {QStringLiteral("keys.copy"), app, tr("Keyframes"), tr("Copy Keyframes")},
        {QStringLiteral("keys.paste"), app, tr("Keyframes"), tr("Paste Keyframes")},
        {QStringLiteral("keys.reveal"), app, tr("Keyframes"), tr("Reveal Animated Properties")},
        {QStringLiteral("keys.copyEase"), app, tr("Keyframes"), tr("Copy Ease")},
        {QStringLiteral("keys.pasteEase"), app, tr("Keyframes"), tr("Paste Ease")},
        {QStringLiteral("keys.graphEditor"), app, tr("Keyframes"), tr("Graph Editor")},
        {QStringLiteral("camera.savePreset"), app, tr("Camera"), tr("Save Rig Preset")},
        {QStringLiteral("camera.presets"), app, tr("Camera"), tr("Rig Presets")},
        {QStringLiteral("camera.next"), app, tr("Camera"), tr("Next Camera")},
        {QStringLiteral("camera.previous"), app, tr("Camera"), tr("Previous Camera")},
        {QStringLiteral("camera.freeView"), app, tr("Camera"), tr("Free View")},
        {QStringLiteral("camera.newFree"), app, tr("Camera"), tr("New Free Rig")},
        {QStringLiteral("camera.newOrbit"), app, tr("Camera"), tr("New Orbit Rig")},
        {QStringLiteral("camera.newAdvanced"), app, tr("Camera"), tr("New Advanced Rig")},
        {QStringLiteral("camera.aimAtSelection"), app, tr("Camera"), tr("Aim Rig at Selection")},
        {QStringLiteral("camera.rigPanel"), app, tr("Camera"), tr("Show Rig in Inspector")},
        {QStringLiteral("camera.focusPanel"), app, tr("Camera"), tr("Focus Panel")},
        {QStringLiteral("camera.clickToFocus"), app, tr("Camera"), tr("Click to Focus")},
        {QStringLiteral("camera.focusSelection"), app, tr("Camera"), tr("Focus on Selection")},
        {QStringLiteral("camera.focusPlane"), app, tr("Camera"), tr("Focus Plane")},
        {QStringLiteral("camera.focusPeaking"), app, tr("Camera"), tr("Focus Peaking")},
        {QStringLiteral("camera.addBookmark"), app, tr("Camera"), tr("Add Bookmark")},
        {QStringLiteral("camera.bookmark1"), app, tr("Camera"), tr("Bookmark 1")},
        {QStringLiteral("camera.bookmark2"), app, tr("Camera"), tr("Bookmark 2")},
        {QStringLiteral("camera.bookmark3"), app, tr("Camera"), tr("Bookmark 3")},
        {QStringLiteral("camera.bookmark4"), app, tr("Camera"), tr("Bookmark 4")},
        {QStringLiteral("camera.bookmark5"), app, tr("Camera"), tr("Bookmark 5")},
        {QStringLiteral("camera.bookmark6"), app, tr("Camera"), tr("Bookmark 6")},
        {QStringLiteral("camera.bookmark7"), app, tr("Camera"), tr("Bookmark 7")},
        {QStringLiteral("camera.bookmark8"), app, tr("Camera"), tr("Bookmark 8")},
        {QStringLiteral("camera.bookmark9"), app, tr("Camera"), tr("Bookmark 9")},
        {QStringLiteral("sync.live"), app, tr("Sync"), tr("Live Sync with After Effects")},
        {QStringLiteral("help.feedback"), app, tr("Help"), tr("Send Feedback")},
        {QStringLiteral("help.update"), app, tr("Help"), tr("Check for Updates")},
        {QStringLiteral("help.logFolder"), app, tr("Help"), tr("Open Log Folder")},
        {QStringLiteral("help.about"), app, tr("Help"), tr("About SpatialAe")},
        {QStringLiteral("viewport.zoomIn"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Zoom In")},
        {QStringLiteral("viewport.zoomOut"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Zoom Out")},
        {QStringLiteral("viewport.orbitLeft"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Orbit Left")},
        {QStringLiteral("viewport.orbitRight"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Orbit Right")},
        {QStringLiteral("viewport.orbitUp"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Orbit Up")},
        {QStringLiteral("viewport.orbitDown"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Orbit Down")},
        {QStringLiteral("viewport.panLeft"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Pan Left")},
        {QStringLiteral("viewport.panRight"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Pan Right")},
        {QStringLiteral("viewport.panUp"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Pan Up")},
        {QStringLiteral("viewport.panDown"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Pan Down")},
        {QStringLiteral("viewport.navigate"), Scope::Viewport, scopeLabel(Scope::Viewport), tr("Navigate (hold and drag)")},
        {QStringLiteral("timeline.zoomIn"), Scope::Timeline, scopeLabel(Scope::Timeline), tr("Zoom In")},
        {QStringLiteral("timeline.zoomOut"), Scope::Timeline, scopeLabel(Scope::Timeline), tr("Zoom Out")},
        {QStringLiteral("timeline.fit"), Scope::Timeline, scopeLabel(Scope::Timeline), tr("Fit Comp to Width")},
        {QStringLiteral("graph.fit"), Scope::GraphEditor, scopeLabel(Scope::GraphEditor), tr("Fit Graph to View")},
        {QStringLiteral("graph.toggleSpeed"), Scope::GraphEditor, scopeLabel(Scope::GraphEditor), tr("Value / Speed Graph")},
        {QStringLiteral("rig.flyForward"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Forward")},
        {QStringLiteral("rig.flyBack"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Back")},
        {QStringLiteral("rig.flyLeft"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Left")},
        {QStringLiteral("rig.flyRight"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Right")},
        {QStringLiteral("rig.flyUp"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Up")},
        {QStringLiteral("rig.flyDown"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Down")},
        {QStringLiteral("rig.fastForward"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Forward (10x)")},
        {QStringLiteral("rig.fastBack"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Back (10x)")},
        {QStringLiteral("rig.fastLeft"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Left (10x)")},
        {QStringLiteral("rig.fastRight"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Right (10x)")},
        {QStringLiteral("rig.fastUp"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Up (10x)")},
        {QStringLiteral("rig.fastDown"), Scope::CameraRig, scopeLabel(Scope::CameraRig), tr("Fly Down (10x)")},
    };
    return list;
}

const Command *findCommand(const QString &id)
{
    static const QHash<QString, const Command *> byId = [] {
        QHash<QString, const Command *> map;
        for (const Command &c : commands())
            map.insert(c.id, &c);
        return map;
    }();
    return byId.value(id, nullptr);
}

} // namespace spatialae::shortcuts
