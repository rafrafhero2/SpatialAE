# SpatialAe-Setup: the installer, updater and uninstaller (docs/installer.md).
#
# Windows only, no Qt, C++ runtime linked in: it runs on a clean computer.
# scripts/package.ps1 puts the files to install into it (spatialae_setup_pack).

set(SPATIALAE_ICON "${PROJECT_SOURCE_DIR}/app/Resources/spatialae.ico")
set(SPATIALAE_LOGO "${PROJECT_SOURCE_DIR}/ui/qml/Images/logo.png")
set(SPATIALAE_SETUP_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/Resources/setup.manifest")
configure_file(Resources/setup.rc.in "${CMAKE_CURRENT_BINARY_DIR}/setup.rc" @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/setup.rc" PROPERTIES
    OBJECT_DEPENDS "${SPATIALAE_ICON};${SPATIALAE_LOGO};${SPATIALAE_SETUP_MANIFEST}")

add_library(spatialae_setup_core STATIC
    Archive.cpp Archive.h
    Install.cpp Install.h
    Release.cpp Release.h
    # The protocol's JSON reader, compiled again for this C++ runtime.
    "${PROJECT_SOURCE_DIR}/integration/protocol/Json.cpp")
target_include_directories(spatialae_setup_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/generated" "${PROJECT_SOURCE_DIR}/integration/protocol")
target_link_libraries(spatialae_setup_core
    PRIVATE spatialae::compile_options
    PUBLIC cabinet bcrypt winhttp ole32 shell32 advapi32 user32 uuid)

add_executable(spatialae_setup WIN32 main.cpp Motion.h Window.cpp Window.h "${CMAKE_CURRENT_BINARY_DIR}/setup.rc")
target_link_libraries(spatialae_setup PRIVATE spatialae::compile_options spatialae_setup_core
    d2d1 dwrite dxguid windowscodecs dwmapi gdi32)
# DLLs only from Windows' own folder; the manifest is in setup.rc.
target_link_options(spatialae_setup PRIVATE /DEPENDENTLOADFLAG:0x800 /MANIFEST:NO)

add_executable(spatialae_setup_pack Pack.cpp)
target_link_libraries(spatialae_setup_pack PRIVATE spatialae::compile_options spatialae_setup_core)

set_target_properties(spatialae_setup PROPERTIES OUTPUT_NAME "SpatialAe-Setup-empty")
set_target_properties(spatialae_setup_core spatialae_setup spatialae_setup_pack PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
    FOLDER "installer")
