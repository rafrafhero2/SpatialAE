# spatialae: the SpatialAe executable.
#
# Owns process startup only: logging, crash handling, the QML engine, and
# wiring C++ view models into the QML shell.

set(SPATIALAE_ICON "${CMAKE_CURRENT_SOURCE_DIR}/Resources/spatialae.ico")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources/spatialae.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/spatialae.rc"
    @ONLY)

qt_add_executable(spatialae WIN32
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
    "${CMAKE_CURRENT_BINARY_DIR}/spatialae.rc"
)

# A new icon must rebuild the exe's resources.
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/spatialae.rc" PROPERTIES OBJECT_DEPENDS "${SPATIALAE_ICON}")
# The same icon for the windows (QGuiApplication::setWindowIcon).
qt_add_resources(spatialae "spatialae_icon" PREFIX "/" BASE Resources FILES Resources/spatialae.ico)

set_target_properties(spatialae PROPERTIES
    OUTPUT_NAME "SpatialAe"
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:spatialae>"
)

target_include_directories(spatialae PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)

target_link_libraries(spatialae
    PRIVATE
        spatialae::compile_options
        spatialae::core
        spatialae::ae_link
        spatialae_ui
        spatialae_uiplugin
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
spatialae_deploy_qt_runtime(spatialae QML_DIR "${PROJECT_SOURCE_DIR}/ui/qml")

# ---------------------------------------------------------------------------
# Install: `cmake --install <build> --config Release --prefix <dir>` produces
# a self-contained folder with the Qt runtime.
# ---------------------------------------------------------------------------
install(TARGETS spatialae RUNTIME DESTINATION .)
qt_generate_deploy_qml_app_script(
    TARGET spatialae
    OUTPUT_SCRIPT spatialae_deploy_script
    NO_TRANSLATIONS
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${spatialae_deploy_script})
# Remove files SpatialAe must not ship and generate THIRD_PARTY_NOTICES.txt.
spatialae_install_post_deploy()
