find_package(Qt6 REQUIRED COMPONENTS Test)

# Adds a Qt Test executable linked against raf3d_core and registers it with CTest.
function(raf3d_add_unit_test name)
    qt_add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE raf3d::core raf3d::compile_options Qt6::Test)
    set_target_properties(${name} PROPERTIES FOLDER "tests")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        # Test executables are not run through windeployqt; load Qt from its install.
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        LABELS "unit")
endfunction()

raf3d_add_unit_test(tst_errorreporter unit/tst_errorreporter.cpp)
raf3d_add_unit_test(tst_logging unit/tst_logging.cpp)
raf3d_add_unit_test(tst_transformmath unit/tst_transformmath.cpp)
raf3d_add_unit_test(tst_scenedata unit/tst_scenedata.cpp)
raf3d_add_unit_test(tst_sceneserializer unit/tst_sceneserializer.cpp)
raf3d_add_unit_test(tst_aecoordinates unit/tst_aecoordinates.cpp)
# Reference values measured in After Effects (see the README in that folder).
target_compile_definitions(tst_aecoordinates PRIVATE
    RAF3D_AE_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-measurements")
raf3d_add_unit_test(tst_cameramath unit/tst_cameramath.cpp)
raf3d_add_unit_test(tst_controlnullmath unit/tst_controlnullmath.cpp)
raf3d_add_unit_test(tst_rigaelayers unit/tst_rigaelayers.cpp)
raf3d_add_unit_test(tst_nativerigs unit/tst_nativerigs.cpp)
raf3d_add_unit_test(tst_animtime unit/tst_animtime.cpp)
raf3d_add_unit_test(tst_animsampling unit/tst_animsampling.cpp)
raf3d_add_unit_test(tst_aesceneimport unit/tst_aesceneimport.cpp)
foreach(test IN ITEMS tst_animtime tst_animsampling tst_aesceneimport)
    target_compile_definitions(${test} PRIVATE
        RAF3D_AE_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-measurements")
endforeach()
# Compositions read from After Effects through the Bridge (--save-ae-comp).
raf3d_add_unit_test(tst_aeedits unit/tst_aeedits.cpp)
raf3d_add_unit_test(tst_aesync unit/tst_aesync.cpp)
raf3d_add_unit_test(tst_aetransformedits unit/tst_aetransformedits.cpp)
raf3d_add_unit_test(tst_aetimesampling unit/tst_aetimesampling.cpp)
foreach(test IN ITEMS tst_aesceneimport tst_aeedits tst_aesync tst_aetransformedits tst_aetimesampling)
    target_compile_definitions(${test} PRIVATE
        RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")
endforeach()

# The editor UI's view-model data (timeline, project info) without QML.
raf3d_add_unit_test(tst_sceneviewmodel unit/tst_sceneviewmodel.cpp)
target_link_libraries(tst_sceneviewmodel PRIVATE raf3d_ui)
# View-model headers include each other by file name.
target_include_directories(tst_sceneviewmodel PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")
target_compile_definitions(tst_sceneviewmodel PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")

# Camera rig commits through the real pipe, against a stand-in Bridge.
raf3d_add_unit_test(tst_rigcommit integration/tst_rigcommit.cpp)
target_link_libraries(tst_rigcommit PRIVATE raf3d_ui raf3d::pipe raf3d::ae_link)
target_include_directories(tst_rigcommit PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")
target_compile_definitions(tst_rigcommit PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")

# Load, reconnection, After Effects going away, closing, long sessions.
raf3d_add_unit_test(tst_stability integration/tst_stability.cpp)
target_link_libraries(tst_stability PRIVATE raf3d_ui raf3d::pipe raf3d::ae_link psapi)
target_include_directories(tst_stability PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support" "${PROJECT_SOURCE_DIR}/ui/ViewModels")
target_compile_definitions(tst_stability PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")
set_tests_properties(tst_stability PROPERTIES TIMEOUT 180)

# Crash reports: this suite crashes copies of itself.
raf3d_add_unit_test(tst_crashhandler integration/tst_crashhandler.cpp
    "${PROJECT_SOURCE_DIR}/app/Application/CrashHandler.cpp")
target_include_directories(tst_crashhandler PRIVATE "${PROJECT_SOURCE_DIR}/app")
target_link_libraries(tst_crashhandler PRIVATE dbghelp)

# Focus: blur estimate, focus plane, focus keys and the focus tools.
raf3d_add_unit_test(tst_focus unit/tst_focus.cpp)
target_link_libraries(tst_focus PRIVATE raf3d_ui raf3d::viewport)
target_include_directories(tst_focus PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")
target_compile_definitions(tst_focus PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")

# Performance benchmark (docs/performance.md): run by hand for numbers.
qt_add_executable(raf3d_bench benchmark/raf3d_bench.cpp)
set_target_properties(raf3d_bench PROPERTIES FOLDER "tests")
target_link_libraries(raf3d_bench PRIVATE raf3d_ui raf3d::viewport raf3d::compile_options)
target_include_directories(raf3d_bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support" "${PROJECT_SOURCE_DIR}/ui/ViewModels")
target_compile_definitions(raf3d_bench PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")

# Feedback: sending to a local HTTP server, failures, diagnostics.
raf3d_add_unit_test(tst_feedback unit/tst_feedback.cpp)
target_link_libraries(tst_feedback PRIVATE raf3d_ui Qt6::Network)

# Preferences: application settings (temporary INI files).
raf3d_add_unit_test(tst_preferences unit/tst_preferences.cpp)
target_link_libraries(tst_preferences PRIVATE raf3d_ui)
target_include_directories(tst_preferences PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")

# Keyboard shortcuts: presets, files, conflicts; then real keys in a window.
raf3d_add_unit_test(tst_shortcuts unit/tst_shortcuts.cpp)
target_link_libraries(tst_shortcuts PRIVATE raf3d_ui)
target_include_directories(tst_shortcuts PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")
raf3d_add_unit_test(tst_shortcutsui integration/tst_shortcutsui.cpp)
target_link_libraries(tst_shortcutsui PRIVATE raf3d_ui raf3d_uiplugin)
target_include_directories(tst_shortcutsui PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")
raf3d_add_unit_test(tst_shortcutsapp integration/tst_shortcutsapp.cpp)
target_link_libraries(tst_shortcutsapp PRIVATE raf3d_ui raf3d_uiplugin raf3d::ae_link)
target_include_directories(tst_shortcutsapp PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")
target_compile_definitions(tst_shortcutsapp PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps")
# These have windows: the offscreen platform comes from the Qt install, as
# only the app's own plugins are deployed beside the tests.
set_property(TEST tst_shortcuts tst_shortcutsui tst_shortcutsapp APPEND PROPERTY ENVIRONMENT
    "QT_PLUGIN_PATH=${QT6_INSTALL_PREFIX}/plugins" "QML_IMPORT_PATH=${QT6_INSTALL_PREFIX}/qml" "QT_QUICK_BACKEND=software"
    "QT_QUICK_CONTROLS_STYLE=Fusion")
set_tests_properties(tst_shortcuts tst_shortcutsui tst_shortcutsapp PROPERTIES TIMEOUT 60)

# Viewport logic (drawing data, picking, navigation camera) without a GPU.
raf3d_add_unit_test(tst_camerarig unit/tst_camerarig.cpp)
raf3d_add_unit_test(tst_camerapath unit/tst_camerapath.cpp)
raf3d_add_unit_test(tst_riganimation unit/tst_riganimation.cpp)
raf3d_add_unit_test(tst_keyediting unit/tst_keyediting.cpp)
raf3d_add_unit_test(tst_viewport unit/tst_viewport.cpp)
target_link_libraries(tst_viewport PRIVATE raf3d::viewport)

# Textured view: snapshot PNGs and cache, model files, import and drawing.
raf3d_add_unit_test(tst_texturedview unit/tst_texturedview.cpp
    "${PROJECT_SOURCE_DIR}/plugins/after-effects/src/PngWriter.cpp")
target_link_libraries(tst_texturedview PRIVATE raf3d_ui raf3d::viewport raf3d::pipe raf3d::ae_link)
target_include_directories(tst_texturedview PRIVATE
    "${PROJECT_SOURCE_DIR}/ui/ViewModels" "${PROJECT_SOURCE_DIR}/plugins/after-effects/src")
target_compile_definitions(tst_texturedview PRIVATE
    RAF3D_AE_COMPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps"
    RAF3D_MODELS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/models")

# RAF 3D <-> After Effects protocol (no pipes) and the named-pipe transport
# end to end inside one process (no After Effects needed).
raf3d_add_unit_test(tst_ipcprotocol unit/tst_ipcprotocol.cpp)
target_link_libraries(tst_ipcprotocol PRIVATE raf3d::protocol)
raf3d_add_unit_test(tst_ipcpipe unit/tst_ipcpipe.cpp)
target_link_libraries(tst_ipcpipe PRIVATE raf3d::pipe raf3d::ae_link)
set_tests_properties(tst_ipcpipe PROPERTIES TIMEOUT 120)

# The CEP panel's protocol module (Node) against RAF 3D's listening client.
raf3d_add_unit_test(tst_cepprotocol integration/tst_cepprotocol.cpp)
target_link_libraries(tst_cepprotocol PRIVATE raf3d::pipe raf3d::ae_link)
target_compile_definitions(tst_cepprotocol PRIVATE
    RAF3D_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/integration"
    RAF3D_CEP_DIR="${PROJECT_SOURCE_DIR}/integration/cep")
set_tests_properties(tst_cepprotocol PROPERTIES TIMEOUT 90 LABELS "integration")

# Launches the real application, loads the QML shell, waits for a rendered
# frame and fails on any QML warning or reported problem.
add_test(NAME app_smoke_test
    COMMAND raf3d --smoke-test --log-stderr
            --log-dir "${CMAKE_CURRENT_BINARY_DIR}/smoke-logs")
set_tests_properties(app_smoke_test PROPERTIES
    TIMEOUT 60
    LABELS "smoke")

# The same with a composition read from After Effects loaded: hierarchy,
# inspector and viewport populated; every object selected, picked, framed
# and looked through.
add_test(NAME app_smoke_test_ae_comp
    COMMAND raf3d --smoke-test --log-stderr
            --log-dir "${CMAKE_CURRENT_BINARY_DIR}/smoke-logs"
            --ae-comp "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps/live-ae26.3-camera-null.json")
set_tests_properties(app_smoke_test_ae_comp PROPERTIES
    TIMEOUT 60
    LABELS "smoke")

# Pending edits in the UI (no After Effects): a parented, rotated 3D layer of
# the HD capture is moved, keyed and reparented; the Inspector shows them.
add_test(NAME app_smoke_test_ae_edits
    COMMAND raf3d --smoke-test --log-stderr
            --log-dir "${CMAKE_CURRENT_BINARY_DIR}/smoke-logs"
            --ae-comp "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps/live-ae26.3-read-test-hd.json"
            --smoke-layer 38)
set_tests_properties(app_smoke_test_ae_edits PROPERTIES
    TIMEOUT 60
    LABELS "smoke"
    PASS_REGULAR_EXPRESSION "Smoke test edits: layer 38 pending [1-9].*Smoke test PASSED")

# The textured view: every supported model format through Qt Quick 3D's
# importer in the real renderer; a broken file falls back to its box.
set(_models "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/models")
add_test(NAME app_smoke_test_textured
    COMMAND raf3d --smoke-test --log-stderr
            --log-dir "${CMAKE_CURRENT_BINARY_DIR}/smoke-logs"
            --ae-comp "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ae-comps/live-ae26.3-camera-null.json"
            --smoke-model "${_models}/textured.glb" --smoke-model "${_models}/metal.gltf"
            --smoke-model "${_models}/box.obj" --smoke-model "${_models}/box.fbx"
            --smoke-model "${_models}/broken.glb")
set_tests_properties(app_smoke_test_textured PROPERTIES
    TIMEOUT 60
    LABELS "smoke"
    PASS_REGULAR_EXPRESSION "cardsEmpty=true snapshots=0 models=4 failed=1 boxesShown=1.*Smoke test PASSED")

# The applications start from their own folder, as by a double-click: with
# Qt's bin folder on PATH a DLL missing from the deployment goes unnoticed.
if(RAF3D_DEPLOY_ON_BUILD)
    set(_clean_path "PATH=set:$ENV{SystemRoot}\\System32")
    set_tests_properties(app_smoke_test app_smoke_test_ae_comp app_smoke_test_ae_edits app_smoke_test_textured
        PROPERTIES ENVIRONMENT_MODIFICATION "${_clean_path}")
endif()

# Viewport prototype: pure gizmo/camera math and an end-to-end smoke run.
if(RAF3D_BUILD_PROTOTYPES)
    raf3d_add_unit_test(tst_gizmomath unit/tst_gizmomath.cpp)
    target_link_libraries(tst_gizmomath PRIVATE raf3d_viewport_math)

    # Builds the demo scene, picks, drags the gizmo, reparents and toggles
    # orthographic; exits non-zero on any failed check or QML warning.
    add_test(NAME viewport_prototype_smoke_test
        COMMAND raf3d_viewport_prototype --smoke-test --log-stderr)
    if(RAF3D_DEPLOY_ON_BUILD)
        set_property(TEST viewport_prototype_smoke_test PROPERTY ENVIRONMENT_MODIFICATION "${_clean_path}")
    endif()
    set_tests_properties(viewport_prototype_smoke_test PROPERTIES
        TIMEOUT 60
        LABELS "smoke;prototype")
endif()

# Licensing rules for the deployed runtime folder (docs/licensing): no
# unapproved GPL-only Qt modules, no files that must not ship, every binary
# found in Qt's SBOM, every license text present in THIRD_PARTY_NOTICES.txt.
if(RAF3D_DEPLOY_ON_BUILD AND RAF3D_POWERSHELL)
    add_test(NAME deployment_license_check
        COMMAND "${RAF3D_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
                -File "${PROJECT_SOURCE_DIR}/scripts/check-deployment-licenses.ps1"
                -DeployDir "$<TARGET_FILE_DIR:raf3d>"
                -Allowlist "${RAF3D_GPL_ALLOWLIST}")
    set_tests_properties(deployment_license_check PROPERTIES
        TIMEOUT 60
        LABELS "licensing")
endif()
