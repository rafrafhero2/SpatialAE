# raf3d_ui: the QML module "RAF3D.UI" plus the C++ view models it binds to.
#
# QML owns presentation only. Authoritative state lives in C++ (core) and is
# reached exclusively through the view models in ViewModels/.

qt_add_library(raf3d_ui STATIC)

set(RAF3D_QML_FILES
    qml/Main.qml
    qml/Theme/Theme.qml
    qml/Components/PanelFrame.qml
    qml/Components/ToolbarButton.qml
    qml/Components/EmptyState.qml
    qml/Components/CrashNotice.qml
    qml/Components/ErrorToast.qml
    qml/Components/NumberField.qml
    qml/Components/RotationField.qml
    qml/Components/Icon.qml
    qml/Components/StatusDot.qml
    qml/Components/Tag.qml
    qml/Components/ShortcutMenuItem.qml
    qml/Components/CommandAction.qml
    qml/Components/CommandKeys.qml
    qml/Components/Keymap.qml
    qml/Components/ShortcutKeyboard.qml
    qml/Panels/MainToolbar.qml
    qml/Panels/SceneHierarchyPanel.qml
    qml/Panels/RigInspector.qml
    qml/Panels/GraphEditor.qml
    qml/Panels/ViewportPanel.qml
    qml/Panels/FocusPanel.qml
    qml/Components/FocusAssist.qml
    qml/Panels/InspectorPanel.qml
    qml/Panels/TimelinePanel.qml
    qml/Panels/StatusBar.qml
    qml/Panels/AboutDialog.qml
    qml/Panels/SyncNotices.qml
    qml/Panels/CloseDialog.qml
    qml/Panels/ConnectionIndicator.qml
    qml/Panels/FeedbackDialog.qml
    qml/Panels/PreferencesDialog.qml
    qml/Panels/ShortcutsDialog.qml
)

# Files live in sub-folders on disk for organization, but are flattened into
# the module root in resources so every file can use every other type without
# extra imports.
foreach(qml_file IN LISTS RAF3D_QML_FILES)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()

set_source_files_properties(qml/Theme/Theme.qml qml/Components/Keymap.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

set_source_files_properties(qml/Shaders/focusassist.frag PROPERTIES QT_RESOURCE_ALIAS "focusassist.frag")

qt_add_qml_module(raf3d_ui
    URI RAF3D.UI
    VERSION 1.0
    CLASS_NAME RAF3D_UIPlugin
    # Must end in the URI path (RAF3D/UI) so qmllint/qmlls can resolve it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/RAF3D/UI"
    QML_FILES ${RAF3D_QML_FILES}
    RESOURCES qml/Shaders/focusassist.frag
    SOURCES
        ViewModels/AppSettings.cpp
        ViewModels/AppSettings.h
        ViewModels/AppViewModel.cpp
        ViewModels/AppViewModel.h
        ViewModels/ShortcutRegistry.cpp
        ViewModels/ShortcutRegistry.h
        ViewModels/ShortcutEditor.cpp
        ViewModels/ShortcutEditor.h
        Shortcuts/ShortcutCommands.cpp
        Shortcuts/ShortcutCommands.h
        Shortcuts/ShortcutBindings.cpp
        Shortcuts/ShortcutBindings.h
        Shortcuts/ShortcutPresets.cpp
        Shortcuts/ShortcutPresets.h
        ViewModels/SceneTreeModel.cpp
        ViewModels/SceneTreeModel.h
        ViewModels/SceneViewModel.cpp
        ViewModels/SceneViewModel.h
        ViewModels/CameraRigs.cpp
        ViewModels/CameraRigsPaths.cpp
        ViewModels/Feedback.cpp
        ViewModels/Feedback.h
        ViewModels/FocusTools.cpp
        ViewModels/FocusTools.h
        ViewModels/KeyframeEditor.cpp
        ViewModels/KeyframeEditor.h
        ViewModels/CameraRigs.h
        ViewModels/ViewportController.cpp
        ViewModels/ViewportController.h
        ViewModels/AssetItemModel.cpp
        ViewModels/AssetItemModel.h
        ViewModels/ViewportAssets.cpp
        ViewModels/ViewportAssets.h
        Viewport/CachedTexture.cpp
        Viewport/CachedTexture.h
        Viewport/ModelNode.cpp
        Viewport/ModelNode.h
        Viewport/ObjectPlacement.cpp
        Viewport/ObjectPlacement.h
        Viewport/TexturedQuadGeometry.cpp
        Viewport/TexturedQuadGeometry.h
        Viewport/DrawingGeometry.cpp
        Viewport/DrawingGeometry.h
)

target_include_directories(raf3d_ui
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    # Generated type registrations include view-model headers by file name.
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ViewModels" "${CMAKE_CURRENT_SOURCE_DIR}/Viewport")

# Model files are read with Qt Quick 3D's asset importer (private API, the
# one behind its RuntimeLoader): ModelNode, docs/textured-view.md.

target_link_libraries(raf3d_ui
    PUBLIC
        raf3d::core
        raf3d::ae_link
        raf3d::viewport
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::Quick3D
    PRIVATE
        raf3d::compile_options
        Qt6::Network
        Qt6::Quick3DPrivate
        Qt6::Quick3DAssetImportPrivate
        Qt6::Quick3DAssetUtilsPrivate
)
