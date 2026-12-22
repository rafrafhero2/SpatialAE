# Removes files windeployqt copies that SpatialAe does not use or must not ship.
# Script mode:  cmake -DDEPLOY_DIR=<dir> -P PruneQtDeployment.cmake
#
# Why each entry is removed is documented in docs/licensing/licensing-report.md
# (sections 4.1 and 5.4). Keep this list in sync with the QML imports the
# applications actually use (QtQuick, QtQuick.Controls [Fusion/Basic],
# QtQuick.Layouts, QtQuick3D, QtQuick3D.Helpers). The smoke tests fail if
# something still needed is removed.

if(NOT DEPLOY_DIR OR NOT IS_DIRECTORY "${DEPLOY_DIR}")
    message(FATAL_ERROR "PruneQtDeployment: DEPLOY_DIR '${DEPLOY_DIR}' is not a directory")
endif()

set(_prune_paths
    # Windows system ICU, imported by Qt6Core but part of Windows 10 1703+:
    # an operating-system file, not ours to redistribute.
    icuuc.dll
    # DirectX Shader Compiler: only for runtime DXC compilation (D3D12 SM 6.x);
    # not shipped until decision D4 (also excluded via --no-system-dxc-compiler).
    dxcompiler.dll
    dxil.dll
    # QML debugging/profiling plugins and touch/network-information plugins.
    qmltooling
    generic
    networkinformation
    # Unused Qt Quick Controls styles (SpatialAe uses Fusion, falling back to Basic).
    qml/QtQuick/Controls/FluentWinUI3
    qml/QtQuick/Controls/Imagine
    qml/QtQuick/Controls/Material
    qml/QtQuick/Controls/Universal
    qml/QtQuick/Controls/Windows
    qml/QtQuick/NativeStyle
    # Unused Qt Quick / QML imports. QtQuick/Timeline is GPL-only (unused as QML).
    # QtQuick/Dialogs (LGPL) is kept: File > Import 3D Model uses FileDialog.
    qml/QtQuick/LocalStorage
    qml/QtQuick/Particles
    qml/QtQuick/Timeline
    qml/QtQuick/VectorImage
    qml/QtQuick/tooling
    qml/QtQml/XmlListModel
    # Unused Qt Quick 3D imports (GPL-only; only QtQuick3D and Helpers are used).
    # Qt6Quick3DAssetUtils/AssetImport and the assimp importer plugin are
    # kept: the textured view loads model files with them (C++, not QML).
    qml/QtQuick3D/AssetUtils
    qml/QtQuick3D/Effects
    qml/QtQuick3D/MaterialEditor
    qml/QtQuick3D/ParticleEffects
    qml/QtQuick3D/Particles3D
    qml/QtQuick3D/Xr
    qml/QtQuick3D/lightmapviewer
)

# Libraries that only back the imports removed above.
set(_prune_library_globs
    # HTTPS (Help > Send Feedback) uses Windows' own TLS: qschannelbackend.
    tls/qopensslbackend*.dll
    tls/qcertonlybackend*.dll
    Qt6QuickControls2FluentWinUI3StyleImpl*.dll
    Qt6QuickControls2Imagine*.dll
    Qt6QuickControls2Material*.dll
    Qt6QuickControls2Universal*.dll
    Qt6QuickControls2WindowsStyleImpl*.dll
    Qt6QmlLocalStorage*.dll
    Qt6QmlXmlListModel*.dll
    Qt6QuickParticles*.dll
    # Qt6QuickTimeline itself stays: Qt6Quick3DAssetUtils (model import) links
    # to it, and SpatialAe.exe does not start without it.
    Qt6QuickTimelineBlendTrees*.dll
    Qt6QuickVectorImage*.dll
    Qt6Quick3DEffects*.dll
    Qt6Quick3DParticle*.dll
    Qt6Quick3DXr*.dll
)

set(_removed 0)
foreach(_rel IN LISTS _prune_paths)
    set(_path "${DEPLOY_DIR}/${_rel}")
    if(EXISTS "${_path}")
        file(REMOVE_RECURSE "${_path}")
        math(EXPR _removed "${_removed} + 1")
    endif()
endforeach()
foreach(_glob IN LISTS _prune_library_globs)
    file(GLOB _matches LIST_DIRECTORIES false "${DEPLOY_DIR}/${_glob}")
    foreach(_m IN LISTS _matches)
        file(REMOVE "${_m}")
        math(EXPR _removed "${_removed} + 1")
    endforeach()
endforeach()
message(STATUS "PruneQtDeployment: removed ${_removed} item(s) from ${DEPLOY_DIR}")
