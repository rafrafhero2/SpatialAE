# raf3d: the RAF 3D executable.
#
# Owns process startup only: logging, crash handling, the QML engine, and
# wiring C++ view models into the QML shell.

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources/raf3d.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/raf3d.rc"
    @ONLY)

qt_add_executable(raf3d WIN32
    main.cpp
    Application/AeLinkSelfTest.cpp
    Application/AeLinkSelfTest.h
    Application/AeCepSelfTest.cpp
    Application/AeCepSelfTest.h
    Application/AeWriteSelfTest.cpp
    Application/AeWriteSelfTest.h
    Application/Application.cpp
    Application/Application.h
    Application/CommandLine.cpp
    Application/CommandLine.h
    Application/CrashHandler.cpp
    Application/CrashHandler.h
    Application/FatalError.cpp
    Application/FatalError.h
    "${CMAKE_CURRENT_BINARY_DIR}/raf3d.rc"
)

set_target_properties(raf3d PROPERTIES
    OUTPUT_NAME "RAF3D"
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:raf3d>"
)

target_include_directories(raf3d PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)

target_link_libraries(raf3d
    PRIVATE
        raf3d::compile_options
        raf3d::core
        raf3d::ae_link
        raf3d_ui
        raf3d_uiplugin
        Qt6::Gui
        Qt6::GuiPrivate
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        dbghelp
        shell32
        user32
)

# ---------------------------------------------------------------------------
# Deploy the Qt runtime next to the executable after each build so the app
# launches from the build tree without touching PATH.
# ---------------------------------------------------------------------------
raf3d_deploy_qt_runtime(raf3d QML_DIR "${PROJECT_SOURCE_DIR}/ui/qml")

# ---------------------------------------------------------------------------
# Install: `cmake --install <build> --config Release --prefix <dir>` produces
# a self-contained folder with the Qt runtime.
# ---------------------------------------------------------------------------
install(TARGETS raf3d RUNTIME DESTINATION .)
qt_generate_deploy_qml_app_script(
    TARGET raf3d
    OUTPUT_SCRIPT raf3d_deploy_script
    NO_TRANSLATIONS
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${raf3d_deploy_script})
# Remove files RAF 3D must not ship and generate THIRD_PARTY_NOTICES.txt.
raf3d_install_post_deploy()
