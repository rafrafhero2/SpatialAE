# After Effects AEGP plug-ins. Built only when RAF3D_AE_SDK_DIR points at the
# "Examples" folder of the After Effects SDK, which is not part of this
# repository (Adobe distributes it separately, under its own license).

set(sdk "${RAF3D_AE_SDK_DIR}")
foreach(required Headers/AE_GeneralPlug.h Headers/SP/SPBasic.h Resources/PiPLTool.exe Util/entry.h)
    if(NOT EXISTS "${sdk}/${required}")
        message(FATAL_ERROR "RAF3D_AE_SDK_DIR=${sdk} is not the SDK's Examples folder (missing ${required}).")
    endif()
endforeach()

# Builds one AEGP: a .aex module with its PiPL resource.
function(raf3d_add_aegp target output_name source pipl)
    get_filename_component(pipl_name "${pipl}" NAME_WE)
    set(pipl_rc "${CMAKE_CURRENT_BINARY_DIR}/${pipl_name}.rc")
    add_custom_command(
        OUTPUT "${pipl_rc}"
        COMMAND "${CMAKE_COMMAND}"
                "-DCL=${CMAKE_CXX_COMPILER}"
                "-DPIPLTOOL=${sdk}/Resources/PiPLTool.exe"
                "-DSDK_HEADERS=${sdk}/Headers"
                "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/${pipl}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}"
                "-DOUTPUT=${pipl_rc}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CompilePiPL.cmake"
        DEPENDS "${pipl}" cmake/CompilePiPL.cmake
        COMMENT "Compiling the ${output_name} PiPL"
        VERBATIM)
    add_library(${target} MODULE "${source}" "${pipl_rc}")
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${output_name}"
        SUFFIX ".aex"
        PREFIX ""
        AUTOMOC OFF
        AUTOUIC OFF
        AUTORCC OFF
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/ae-plugins")
    target_include_directories(${target} PRIVATE
        "${sdk}/Headers" "${sdk}/Headers/SP" "${sdk}/Util")
    target_compile_definitions(${target} PRIVATE MSWindows WIN32 _WINDOWS)
    # SDK headers are third-party: no RAF warning policy here.
    target_compile_options(${target} PRIVATE /W3)
endfunction()

enable_language(RC)

# Lists which suite versions the running After Effects provides.
raf3d_add_aegp(raf3d_aegp_suite_probe RAF3D_SuiteProbe src/SuiteProbe.cpp resources/SuiteProbe_PiPL.r)
# Integration proof of concept: menu, hooks, read/write tests (docs/ae-integration-capabilities.md).
raf3d_add_aegp(raf3d_aegp_integration_poc RAF3D_IntegrationPoc src/IntegrationPoc.cpp resources/IntegrationPoc_PiPL.r)

# The After Effects side of the RAF 3D link (docs/ipc-protocol.md).
raf3d_add_aegp(raf3d_aegp_bridge RAF3D_Bridge src/Bridge.cpp resources/Bridge_PiPL.r)
target_sources(raf3d_aegp_bridge PRIVATE
    src/BridgeCommon.cpp src/BridgeCommon.h src/CompReader.cpp src/CompReader.h
    src/EditWriter.cpp src/EditWriter.h src/Streams.cpp src/Streams.h
    src/LayerSnapshot.cpp src/LayerSnapshot.h src/PngWriter.cpp src/PngWriter.h)
target_include_directories(raf3d_aegp_bridge PRIVATE "${PROJECT_BINARY_DIR}/generated")
target_link_libraries(raf3d_aegp_bridge PRIVATE raf3d::pipe version)
