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

# Preferences: shortcut registry and application settings (temporary INI files).
raf3d_add_unit_test(tst_preferences unit/tst_preferences.cpp)
target_link_libraries(tst_preferences PRIVATE raf3d_ui)
target_include_directories(tst_preferences PRIVATE "${PROJECT_SOURCE_DIR}/ui/ViewModels")

# Viewport logic (drawing data, picking, navigation camera) without a GPU.
raf3d_add_unit_test(tst_camerarig unit/tst_camerarig.cpp)
raf3d_add_unit_test(tst_camerapath unit/tst_camerapath.cpp)
raf3d_add_unit_test(tst_riganimation unit/tst_riganimation.cpp)
raf3d_add_unit_test(tst_keyediting unit/tst_keyediting.cpp)
raf3d_add_unit_test(tst_viewport unit/tst_viewport.cpp)
target_link_libraries(tst_viewport PRIVATE raf3d::viewport)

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

# Viewport prototype: pure gizmo/camera math and an end-to-end smoke run.
if(RAF3D_BUILD_PROTOTYPES)
    raf3d_add_unit_test(tst_gizmomath unit/tst_gizmomath.cpp)
    target_link_libraries(tst_gizmomath PRIVATE raf3d_viewport_math)

    # Builds the demo scene, picks, drags the gizmo, reparents and toggles
    # orthographic; exits non-zero on any failed check or QML warning.
    add_test(NAME viewport_prototype_smoke_test
        COMMAND raf3d_viewport_prototype --smoke-test --log-stderr)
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
