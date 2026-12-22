# Qt runtime deployment shared by SpatialAe executables.
#
#   spatialae_deploy_qt_runtime(<target> QML_DIR <dir>)
#
# After each build: windeployqt -> prune files SpatialAe must not ship ->
# regenerate THIRD_PARTY_NOTICES.txt and license-inventory.json from Qt's SBOM.
# See docs/licensing/licensing-report.md.

set(SPATIALAE_LICENSE_TEXT_DIR "${PROJECT_SOURCE_DIR}/third_party/license-texts")
set(SPATIALAE_GPL_ALLOWLIST "${PROJECT_SOURCE_DIR}/docs/licensing/gpl-only-allowlist.txt")
set(SPATIALAE_QT_SBOM_DIR "${QT6_INSTALL_PREFIX}/sbom")

find_program(SPATIALAE_POWERSHELL NAMES powershell pwsh)

# Every deploying executable writes into the same bin/<Config> folder, so two
# windeployqt runs must never overlap (they fail with "Destination file
# exists"). The POST_BUILD step runs as part of linking, so a link job pool of
# size 1 serializes them. Ninja generators only; other generators build these
# targets one at a time anyway.
set_property(GLOBAL APPEND PROPERTY JOB_POOLS spatialae_deploy=1)

# What to deploy: the same for the build folder and for an installation.
# (The C++ runtime is added by scripts/package.ps1.)
set(SPATIALAE_WINDEPLOYQT_OPTIONS
    --no-translations
    --no-system-d3d-compiler
    --no-system-dxc-compiler
    --no-compiler-runtime
    --no-opengl-sw
    --skip-plugin-types qmltooling,generic,networkinformation
    --verbose 0)

# Commands that prune a deployment folder and regenerate its notices.
# <out_var> receives a list suitable for add_custom_command(... COMMAND ...).
function(_spatialae_post_deploy_commands out_var deploy_dir)
    set(cmds
        COMMAND "${CMAKE_COMMAND}" "-DDEPLOY_DIR=${deploy_dir}"
                -P "${PROJECT_SOURCE_DIR}/cmake/PruneQtDeployment.cmake")
    if(SPATIALAE_POWERSHELL AND EXISTS "${SPATIALAE_QT_SBOM_DIR}")
        list(APPEND cmds
            COMMAND "${SPATIALAE_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
                    -File "${PROJECT_SOURCE_DIR}/scripts/generate-third-party-notices.ps1"
                    -DeployDir "${deploy_dir}"
                    -QtSbomDir "${SPATIALAE_QT_SBOM_DIR}"
                    -LicenseTextDir "${SPATIALAE_LICENSE_TEXT_DIR}")
    endif()
    set(${out_var} ${cmds} PARENT_SCOPE)
endfunction()

if(NOT EXISTS "${SPATIALAE_QT_SBOM_DIR}")
    message(WARNING "Qt SBOM not found at ${SPATIALAE_QT_SBOM_DIR}; THIRD_PARTY_NOTICES.txt "
                    "will not be generated and the licensing check will fail.")
endif()

function(spatialae_deploy_qt_runtime target)
    cmake_parse_arguments(ARG "" "QML_DIR" "" ${ARGN})
    if(NOT SPATIALAE_DEPLOY_ON_BUILD)
        return()
    endif()
    if(NOT TARGET Qt6::windeployqt)
        message(WARNING "windeployqt not found; ${target} will need Qt's bin folder on PATH.")
        return()
    endif()
    set_property(TARGET ${target} PROPERTY JOB_POOL_LINK spatialae_deploy)
    _spatialae_post_deploy_commands(post_cmds "$<TARGET_FILE_DIR:${target}>")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND Qt6::windeployqt
            --qmldir "${ARG_QML_DIR}" ${SPATIALAE_WINDEPLOYQT_OPTIONS}
            "$<TARGET_FILE:${target}>"
        ${post_cmds}
        COMMENT "Deploying Qt runtime for ${target} (prune + third-party notices)"
        VERBATIM)
endfunction()

# Install-time equivalent: Qt beside the installed program, pruned, with notices.
function(spatialae_install_qt_runtime target)
    cmake_parse_arguments(ARG "" "QML_DIR" "" ${ARGN})
    string(JOIN "\" \"" options ${SPATIALAE_WINDEPLOYQT_OPTIONS})
    set(code "execute_process(COMMAND \"$<TARGET_FILE:Qt6::windeployqt>\" --qmldir \"${ARG_QML_DIR}\" \"${options}\" \"\${CMAKE_INSTALL_PREFIX}/$<TARGET_FILE_NAME:${target}>\" COMMAND_ERROR_IS_FATAL ANY)\n")
    string(APPEND code "execute_process(COMMAND \"${CMAKE_COMMAND}\" \"-DDEPLOY_DIR=\${CMAKE_INSTALL_PREFIX}\" -P \"${PROJECT_SOURCE_DIR}/cmake/PruneQtDeployment.cmake\" COMMAND_ERROR_IS_FATAL ANY)\n")
    if(SPATIALAE_POWERSHELL)
        string(APPEND code "execute_process(COMMAND \"${SPATIALAE_POWERSHELL}\" -NoProfile -ExecutionPolicy Bypass -File \"${PROJECT_SOURCE_DIR}/scripts/generate-third-party-notices.ps1\" -DeployDir \"\${CMAKE_INSTALL_PREFIX}\" -QtSbomDir \"${SPATIALAE_QT_SBOM_DIR}\" -LicenseTextDir \"${SPATIALAE_LICENSE_TEXT_DIR}\" COMMAND_ERROR_IS_FATAL ANY)\n")
    endif()
    install(CODE "${code}")
endfunction()
