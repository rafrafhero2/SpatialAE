# raf3d_core: UI-independent application logic.
#
# Depends on Qt Core only. Must never depend on Qt Gui, Qml or Quick so that
# scene, math and integration logic stays testable without a UI.

qt_add_library(raf3d_core STATIC
    Diagnostics/ErrorReporter.cpp
    Diagnostics/ErrorReporter.h
    Diagnostics/Logging.cpp
    Diagnostics/Logging.h
    Math/Vec3.h
    Math/Quat.cpp
    Math/Quat.h
    Math/Mat4.cpp
    Math/Mat4.h
    Math/Transform.cpp
    Math/Transform.h
    Math/Euler.cpp
    Math/Euler.h
    Math/AeCoordinates.cpp
    Math/AeCoordinates.h
    Camera/CameraMath.cpp
    Camera/CameraPath.cpp
    Camera/CameraPath.h
    Camera/CameraMath.h
    Camera/CameraRig.cpp
    Camera/CameraRig.h
    Camera/CameraSetup.cpp
    Camera/RigAnimation.cpp
    Camera/RigAnimation.h
    Camera/CameraSetup.h
    Animation/Animation.cpp
    Animation/Animation.h
    Animation/KeyEditing.cpp
    Animation/KeyEditing.h
    Animation/Sampling.cpp
    Animation/Sampling.h
    Animation/Time.cpp
    Animation/Time.h
    Scene/ObjectId.h
    Scene/SceneTypes.cpp
    Scene/SceneTypes.h
    Scene/SceneObject.h
    Scene/ChangeSet.h
    Scene/SceneData.cpp
    Scene/SceneData.h
    Serialization/SceneSerializer.cpp
    Serialization/SceneSerializer.h
    Sync/AeCompSnapshot.cpp
    Sync/AeCompSnapshot.h
    Undo/UndoSerial.cpp
    Undo/UndoSerial.h
    Sync/AeEdits.cpp
    Sync/AeEdits.h
    Sync/AeSceneImport.cpp
    Sync/AeSceneImport.h
    Sync/AeSync.cpp
    Sync/AeSync.h
    Sync/AePathCommit.cpp
    Sync/AePathCommit.h
    Sync/AeTimeSampling.cpp
    Sync/AeTimeSampling.h
    Sync/AeRigLayers.cpp
    Sync/AeRigLayers.h
    Sync/AeTransformEdits.cpp
    Sync/AeTransformEdits.h
    Sync/NativeRigs.cpp
    Sync/NativeRigs.h
    Sync/NativeStore.cpp
    Sync/NativeStore.h
)
add_library(raf3d::core ALIAS raf3d_core)

target_include_directories(raf3d_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${PROJECT_BINARY_DIR}/generated"
)

target_link_libraries(raf3d_core
    PUBLIC
        Qt6::Core
    PRIVATE
        raf3d::compile_options
)
