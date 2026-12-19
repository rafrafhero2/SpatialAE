# Qt runtime deployment shared by RAF 3D executables.
#
#   raf3d_deploy_qt_runtime(<target> QML_DIR <dir>)
#
# After each build: windeployqt -> prune files RAF 3D must not ship ->
# regenerate THIRD_PARTY_NOTICES.txt and license-inventory.json from Qt's SBOM.
# See docs/licensing/licensing-report.md.

set(RAF3D_LICENSE_TEXT_DIR "${PROJECT_SOURCE_DIR}/third_party/license-texts")
set(RAF3D_GPL_ALLOWLIST "${PROJECT_SOURCE_DIR}/docs/licensing/gpl-only-allowlist.txt")
set(RAF3D_QT_SBOM_DIR "${QT6_INSTALL_PREFIX}/sbom")

find_program(RAF3D_POWERSHELL NAMES powershell pwsh)

# Every deploying executable writes into the same bin/<Config> folder, so two
# windeployqt runs must never overlap (they fail with "Destination file
# exists"). The POST_BUILD step runs as part of linking, so a link job pool of
# size 1 serializes them. Ninja generators only; other generators build these
# targets one at a time anyway.
set_property(GLOBAL APPEND PROPERTY JOB_POOLS raf3d_deploy=1)

# Commands that prune a deployment folder and regenerate its notices.
# <out_var> receives a list suitable for add_custom_command(... COMMAND ...).
function(_raf3d_post_deploy_commands out_var deploy_dir)
    set(cmds
        COMMAND "${CMAKE_COMMAND}" "-DDEPLOY_DIR=${deploy_dir}"
                -P "${PROJECT_SOURCE_DIR}/cmake/PruneQtDeployment.cmake")
    if(RAF3D_POWERSHELL AND EXISTS "${RAF3D_QT_SBOM_DIR}")
        list(APPEND cmds
            COMMAND "${RAF3D_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass
                    -File "${PROJECT_SOURCE_DIR}/scripts/generate-third-party-notices.ps1"
                    -DeployDir "${deploy_dir}"
                    -QtSbomDir "${RAF3D_QT_SBOM_DIR}"
                    -LicenseTextDir "${RAF3D_LICENSE_TEXT_DIR}")
    endif()
    set(${out_var} ${cmds} PARENT_SCOPE)
endfunction()

if(NOT EXISTS "${RAF3D_QT_SBOM_DIR}")
    message(WARNING "Qt SBOM not found at ${RAF3D_QT_SBOM_DIR}; THIRD_PARTY_NOTICES.txt "
                    "will not be generated and the licensing check will fail.")
endif()

function(raf3d_deploy_qt_runtime target)
    cmake_parse_arguments(ARG "" "QML_DIR" "" ${ARGN})
    if(NOT RAF3D_DEPLOY_ON_BUILD)
        return()
    endif()
    if(NOT TARGET Qt6::windeployqt)
        message(WARNING "windeployqt not found; ${target} will need Qt's bin folder on PATH.")
        return()
    endif()
    set_property(TARGET ${target} PROPERTY JOB_POOL_LINK raf3d_deploy)
    _raf3d_post_deploy_commands(post_cmds "$<TARGET_FILE_DIR:${target}>")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND Qt6::windeployqt
            --qmldir "${ARG_QML_DIR}"
            --no-translations
            --no-system-d3d-compiler
            --no-system-dxc-compiler
            --no-compiler-runtime
            --no-opengl-sw
            --skip-plugin-types qmltooling,generic,tls,networkinformation
            --verbose 0
            "$<TARGET_FILE:${target}>"
        ${post_cmds}
        COMMENT "Deploying Qt runtime for ${target} (prune + third-party notices)"
        VERBATIM)
endfunction()

# Install-time equivalent: prune the install prefix and generate notices there.
function(raf3d_install_post_deploy)
    set(code "execute_process(COMMAND \"${CMAKE_COMMAND}\" \"-DDEPLOY_DIR=\${CMAKE_INSTALL_PREFIX}\" -P \"${PROJECT_SOURCE_DIR}/cmake/PruneQtDeployment.cmake\" COMMAND_ERROR_IS_FATAL ANY)\n")
    if(RAF3D_POWERSHELL)
        string(APPEND code "execute_process(COMMAND \"${RAF3D_POWERSHELL}\" -NoProfile -ExecutionPolicy Bypass -File \"${PROJECT_SOURCE_DIR}/scripts/generate-third-party-notices.ps1\" -DeployDir \"\${CMAKE_INSTALL_PREFIX}\" -QtSbomDir \"${RAF3D_QT_SBOM_DIR}\" -LicenseTextDir \"${RAF3D_LICENSE_TEXT_DIR}\" COMMAND_ERROR_IS_FATAL ANY)\n")
    endif()
    install(CODE "${code}")
endfunction()
