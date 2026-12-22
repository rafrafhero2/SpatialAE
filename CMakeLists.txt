cmake_minimum_required(VERSION 3.21)

project(RAF3D
    VERSION 0.1.0
    DESCRIPTION "Native 3D editor for Adobe After Effects workflows"
    LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Platform guard: the initial release targets Windows + MSVC only.
# ---------------------------------------------------------------------------
if(NOT WIN32)
    message(FATAL_ERROR "RAF 3D currently targets Windows only.")
endif()
if(NOT MSVC)
    message(FATAL_ERROR "RAF 3D must be built with the MSVC toolchain.")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(RAF3D_BUILD_TESTS "Build RAF 3D unit and smoke tests" ON)
option(RAF3D_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(RAF3D_BUILD_PROTOTYPES "Build technical prototypes (prototypes/)" ON)
set(RAF3D_AE_SDK_DIR "$ENV{RAF3D_AE_SDK_DIR}" CACHE PATH
    "After Effects SDK 'Examples' folder; when set, the AEGP plug-ins are built")
option(RAF3D_DEPLOY_ON_BUILD
    "Run windeployqt after building the app so it launches from the build tree" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Put every executable and DLL in one folder per configuration so the app,
# the tests and deployed Qt runtime files sit side by side.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ---------------------------------------------------------------------------
# Qt
# ---------------------------------------------------------------------------
set(RAF3D_QT_MIN_VERSION 6.8)
if(DEFINED ENV{RAF3D_QT_ROOT})
    list(APPEND CMAKE_PREFIX_PATH "$ENV{RAF3D_QT_ROOT}")
endif()
find_package(Qt6 ${RAF3D_QT_MIN_VERSION} QUIET COMPONENTS Core Gui Network Qml Quick QuickControls2 Quick3D)
if(NOT Qt6_FOUND)
    message(FATAL_ERROR
        "Qt ${RAF3D_QT_MIN_VERSION}+ (MSVC 2022 x64) was not found.\n"
        "Point CMake at it, for example:\n"
        "  set RAF3D_QT_ROOT=C:/Qt/6.10.3/msvc2022_64\n"
        "or pass -DCMAKE_PREFIX_PATH=C:/Qt/6.10.3/msvc2022_64.\n"
        "See README.md for full setup instructions.")
endif()

# Qt's asset importer (private API, tied to the exact Qt build): the textured
# view's model files, ui/Viewport/ModelNode (docs/textured-view.md). Found
# here so every target that links the static UI library sees it.
find_package(Qt6 REQUIRED COMPONENTS Quick3DPrivate Quick3DAssetImportPrivate Quick3DAssetUtilsPrivate)

qt_standard_project_setup(REQUIRES ${RAF3D_QT_MIN_VERSION})

include(CompilerOptions)
include(QtDeployment)

# Generated build information (version, build configuration).
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildInfo.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/raf3d/BuildInfo.h"
    @ONLY)

add_subdirectory(core)
add_subdirectory(integration)
add_subdirectory(viewport)
add_subdirectory(ui)
add_subdirectory(app)

if(RAF3D_BUILD_PROTOTYPES)
    add_subdirectory(prototypes/viewport)
endif()

if(RAF3D_AE_SDK_DIR)
    add_subdirectory(plugins/after-effects)
endif()

if(RAF3D_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
