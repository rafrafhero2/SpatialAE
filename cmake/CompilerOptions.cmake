# Shared compiler settings for every SpatialAe target.
#
# Link `spatialae::compile_options` (PRIVATE) into each first-party target instead
# of setting flags globally, so third-party code is not affected.

add_library(spatialae_compile_options INTERFACE)
add_library(spatialae::compile_options ALIAS spatialae_compile_options)

target_compile_options(spatialae_compile_options INTERFACE
    /W4              # High warning level
    /permissive-     # Standards conformance
    /utf-8           # Source and execution character sets are UTF-8
    /Zc:__cplusplus  # Report the real __cplusplus value
    /Zc:preprocessor # Conforming preprocessor
    /MP              # Parallel compilation inside a target
    /external:anglebrackets # Treat <...> includes (Qt, Windows SDK) as external
    /external:W0     # ...and do not report warnings from them
    /wd4702          # "unreachable code": back-end warning raised inside Qt templates
)

# Log lines and the PDB reference name files from the repository's root, not by
# where it lies on the computer that built it.
# (Forward slashes: a backslash at the end would join it to the next option.)
target_compile_options(spatialae_compile_options INTERFACE "/d1trimfile:${PROJECT_SOURCE_DIR}/")
target_link_options(spatialae_compile_options INTERFACE /PDBALTPATH:%_PDB%)

if(SPATIALAE_WARNINGS_AS_ERRORS)
    target_compile_options(spatialae_compile_options INTERFACE /WX)
endif()

target_compile_definitions(spatialae_compile_options INTERFACE
    UNICODE
    _UNICODE
    NOMINMAX
    # std::mutex from this toolset crashes with an older msvcp140.dll. The
    # plug-in uses the one After Effects has loaded, whatever its version.
    _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR
    WIN32_LEAN_AND_MEAN
    # Avoid implicit, lossy QString conversions.
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
    QT_NO_URL_CAST_FROM_STRING
    QT_NO_NARROWING_CONVERSIONS_IN_CONNECT
    # Keep file/line in log messages in Release too (used for warnings and errors).
    QT_MESSAGELOGCONTEXT
    QT_DISABLE_DEPRECATED_UP_TO=0x060800
    SPATIALAE_BUILD_CONFIG="$<CONFIG>"
)

# Release builds keep debug symbols in a separate PDB so crash reports from
# users can still be symbolized.
target_compile_options(spatialae_compile_options INTERFACE
    $<$<CONFIG:Release>:/Zi>)
target_link_options(spatialae_compile_options INTERFACE
    $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
