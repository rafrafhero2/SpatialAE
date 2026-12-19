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

target_link_libraries(raf3d
    PRIVATE
        raf3d::compile_options
        raf3d::core
        raf3d_ui
        raf3d_uiplugin
        Qt6::Gui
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
if(RAF3D_DEPLOY_ON_BUILD AND TARGET Qt6::windeployqt)
    add_custom_command(TARGET raf3d POST_BUILD
        COMMAND Qt6::windeployqt
            --qmldir "${PROJECT_SOURCE_DIR}/ui/qml"
            --no-translations
            --no-system-d3d-compiler
            --no-compiler-runtime
            --no-opengl-sw
            --verbose 0
            "$<TARGET_FILE:raf3d>"
        COMMENT "Deploying Qt runtime next to RAF3D.exe"
        VERBATIM)
elseif(RAF3D_DEPLOY_ON_BUILD)
    message(WARNING "windeployqt not found; RAF3D.exe will need Qt's bin folder on PATH.")
endif()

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
