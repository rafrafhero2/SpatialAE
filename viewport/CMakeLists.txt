# spatialae_viewport: editor viewport logic that does not need a renderer.
#
# Turns SceneData into world-space drawing data, picks objects under the
# cursor and runs the viewport's navigation camera. Plain C++ on Qt Core, so
# it is unit-tested without a GPU; the Qt Quick 3D side (ui/Viewport) only
# uploads what this produces.

add_library(spatialae_viewport STATIC
    CameraControls/FocusDrawing.cpp
    CameraControls/FocusDrawing.h
    CameraControls/RigDrawing.cpp
    CameraControls/RigDrawing.h
    Gizmos/TransformGizmo.cpp
    Gizmos/TransformGizmo.h
    Navigation/OrbitView.cpp
    Navigation/OrbitView.h
    Navigation/ViewProjection.cpp
    Navigation/ViewProjection.h
    Overlays/SafeGuides.cpp
    Overlays/SafeGuides.h
    Scene/SceneDrawing.cpp
    Scene/SceneDrawing.h
    Selection/ScenePicking.cpp
    Selection/ScenePicking.h
)
add_library(spatialae::viewport ALIAS spatialae_viewport)

target_include_directories(spatialae_viewport PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(spatialae_viewport
    PUBLIC spatialae::core
    PRIVATE spatialae::compile_options)
