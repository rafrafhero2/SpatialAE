# spatialae_ui: the QML module "SpatialAe.UI" plus the C++ view models it binds to.
#
# QML owns presentation only. Authoritative state lives in C++ (core) and is
# reached exclusively through the view models in ViewModels/.

qt_add_library(spatialae_ui STATIC)

set(SPATIALAE_QML_FILES
    qml/Main.qml
    qml/Theme/Theme.qml
    qml/Components/PanelFrame.qml
    qml/Controls/FieldBackground.qml
    qml/Controls/MenuBackground.qml
    qml/Controls/StyledBusyIndicator.qml
    qml/Controls/StyledButton.qml
    qml/Controls/StyledButtonBox.qml
    qml/Controls/StyledCheckBox.qml
    qml/Controls/StyledComboBox.qml
    qml/Controls/StyledDialog.qml
    qml/Controls/StyledMenu.qml
    qml/Controls/StyledMenuBar.qml
    qml/Controls/StyledMenuItem.qml
    qml/Controls/StyledMenuSeparator.qml
    qml/Controls/StyledScrollBar.qml
    qml/Controls/StyledScrollView.qml
    qml/Controls/StyledSlider.qml
    qml/Controls/StyledSwitch.qml
    qml/Controls/StyledTabButton.qml
    qml/Controls/StyledTextArea.qml
    qml/Controls/StyledTextField.qml
    qml/Components/ToolbarButton.qml
    qml/Components/EmptyState.qml
    qml/Components/CrashNotice.qml
    qml/Components/UpdateNotice.qml
    qml/Components/ErrorToast.qml
    qml/Components/NumberField.qml
    qml/Components/RotationField.qml
    qml/Components/Icon.qml
    qml/Components/StatusDot.qml
    qml/Components/Tag.qml
    qml/Components/CommandAction.qml
    qml/Components/CommandKeys.qml
    qml/Components/Keymap.qml
    qml/Components/ShortcutKeyboard.qml
    qml/Panels/MainToolbar.qml
    qml/Panels/SceneHierarchyPanel.qml
    qml/Panels/RigInspector.qml
    qml/Panels/RigPresetsDialog.qml
    qml/Panels/SaveRigPresetDialog.qml
    qml/Panels/SolidInspector.qml
    qml/Panels/GraphEditor.qml
    qml/Panels/ViewportPanel.qml
    qml/Panels/FocusPanel.qml
    qml/Components/FlatCardMaterial.qml
    qml/Components/FocusAssist.qml
    qml/Components/SafeGuides.qml
    qml/Components/FileDrop.qml
    qml/Panels/InspectorPanel.qml
    qml/Panels/TimelinePanel.qml
    qml/Panels/StatusBar.qml
    qml/Panels/AboutDialog.qml
    qml/Panels/SyncNotices.qml
    qml/Panels/CloseDialog.qml
    qml/Panels/ConnectionIndicator.qml
    qml/Panels/FeedbackDialog.qml
    qml/Panels/UpdateDialog.qml
    qml/Panels/PreferencesDialog.qml
    qml/Panels/ShortcutsDialog.qml
)

# Files live in sub-folders on disk for organization, but are flattened into
# the module root in resources so every file can use every other type without
# extra imports.
foreach(qml_file IN LISTS SPATIALAE_QML_FILES)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()

set_source_files_properties(qml/Theme/Theme.qml qml/Components/Keymap.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

set_source_files_properties(qml/Shaders/focusassist.frag PROPERTIES QT_RESOURCE_ALIAS "focusassist.frag")
set_source_files_properties(qml/Shaders/flatcard.vert PROPERTIES QT_RESOURCE_ALIAS "flatcard.vert")
set_source_files_properties(qml/Shaders/flatcard.frag PROPERTIES QT_RESOURCE_ALIAS "flatcard.frag")
set_source_files_properties(qml/Images/logo.png PROPERTIES QT_RESOURCE_ALIAS "logo.png")

qt_add_qml_module(spatialae_ui
    URI SpatialAe.UI
    VERSION 1.0
    CLASS_NAME SpatialAe_UIPlugin
    # Must end in the URI path (SpatialAe/UI) so qmllint/qmlls can resolve it.
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/SpatialAe/UI"
    QML_FILES ${SPATIALAE_QML_FILES}
    RESOURCES qml/Shaders/focusassist.frag qml/Shaders/flatcard.vert qml/Shaders/flatcard.frag qml/Images/logo.png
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
        ViewModels/Updater.cpp
        ViewModels/Updater.h
        ViewModels/FocusTools.cpp
        ViewModels/ImageSolids.cpp
        ViewModels/ImageSolids.h
        ViewModels/RigPresets.cpp
        ViewModels/RigPresets.h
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
        Viewport/SceneLights.cpp
        Viewport/SceneLights.h
        Viewport/ObjectPlacement.cpp
        Viewport/ObjectPlacement.h
        Viewport/SolidGeometry.cpp
        Viewport/SolidGeometry.h
        Viewport/TexturedQuadGeometry.cpp
        Viewport/TexturedQuadGeometry.h
        Viewport/DrawingGeometry.cpp
        Viewport/DrawingGeometry.h
)

target_include_directories(spatialae_ui
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    # Generated type registrations include view-model headers by file name.
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ViewModels" "${CMAKE_CURRENT_SOURCE_DIR}/Viewport")

# Model files are read with Qt Quick 3D's asset importer (private API, the
# one behind its RuntimeLoader): ModelNode, docs/textured-view.md.

target_link_libraries(spatialae_ui
    PUBLIC
        spatialae::core
        spatialae::ae_link
        spatialae::viewport
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::Quick3D
    PRIVATE
        spatialae::compile_options
        Qt6::Network
        Qt6::Quick3DPrivate
        Qt6::Quick3DAssetImportPrivate
        Qt6::Quick3DAssetUtilsPrivate
)
