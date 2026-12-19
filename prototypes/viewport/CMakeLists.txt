# Viewport feasibility prototype (Milestone 1).
#
# A throw-away-quality but honest test bench for Qt Quick 3D editor features.
# It is a separate executable so it never leaks into the product app.
# See docs/prototypes/viewport-prototype-report.md.

find_package(Qt6 REQUIRED COMPONENTS Quick3D)

# Pure math, no Qt Quick dependency: shared with the unit tests.
qt_add_library(raf3d_viewport_math STATIC
    src/GizmoMath.cpp
    src/GizmoMath.h
)
target_include_directories(raf3d_viewport_math PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(raf3d_viewport_math
    PUBLIC Qt6::Gui
    PRIVATE raf3d::compile_options)

qt_add_executable(raf3d_viewport_prototype WIN32
    main.cpp
)
set_target_properties(raf3d_viewport_prototype PROPERTIES OUTPUT_NAME "RAF3D_ViewportPrototype")

set(PROTO_QML_FILES
    qml/Main.qml
    qml/EditorViewport.qml
    qml/ProtoObject.qml
    qml/TransformGizmo.qml
    qml/GizmoHandle.qml
    qml/ViewAxisIndicator.qml
    qml/SidePanel.qml
    qml/BenchmarkRunner.qml
    qml/SmokeTestRunner.qml
    qml/ViewportState.qml
)
foreach(qml_file IN LISTS PROTO_QML_FILES)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(qml/ViewportState.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(shaders/outline.vert PROPERTIES QT_RESOURCE_ALIAS "outline.vert")
set_source_files_properties(shaders/outline.frag PROPERTIES QT_RESOURCE_ALIAS "outline.frag")

qt_add_qml_module(raf3d_viewport_prototype
    URI RAF3D.ViewportPrototype
    VERSION 1.0
    OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/qml/RAF3D/ViewportPrototype"
    QML_FILES ${PROTO_QML_FILES}
    RESOURCES
        shaders/outline.vert
        shaders/outline.frag
    SOURCES
        src/ProtoSceneModel.cpp
        src/ProtoSceneModel.h
        src/SceneBridge.cpp
        src/SceneBridge.h
        src/LineGeometry.cpp
        src/LineGeometry.h
        src/GridGeometry.cpp
        src/GridGeometry.h
        src/GridInstancing.cpp
        src/GridInstancing.h
        src/GizmoMathQml.h
        src/PerfProbe.cpp
        src/PerfProbe.h
)

target_include_directories(raf3d_viewport_prototype PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_link_libraries(raf3d_viewport_prototype PRIVATE
    raf3d::compile_options
    raf3d::core
    raf3d_viewport_math
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Quick3D
    psapi
    dxgi
)

if(RAF3D_DEPLOY_ON_BUILD AND TARGET Qt6::windeployqt)
    add_custom_command(TARGET raf3d_viewport_prototype POST_BUILD
        COMMAND Qt6::windeployqt
            --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/qml"
            --no-translations --no-system-d3d-compiler --no-compiler-runtime
            --no-opengl-sw --verbose 0
            "$<TARGET_FILE:raf3d_viewport_prototype>"
        COMMENT "Deploying Qt runtime next to RAF3D_ViewportPrototype.exe"
        VERBATIM)
endif()
