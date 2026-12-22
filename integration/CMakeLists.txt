# SpatialAe <-> After Effects integration.
#
#   protocol/   message format, validation and session state machines
#               (standard C++ only; also compiled into the AEGP plug-in)
#   transport/  Windows named-pipe transport (standard C++ and Win32)
#   native/     the application's Qt-facing link to the AEGP plug-in
#
# See docs/ipc-protocol.md.

add_library(spatialae_protocol STATIC
    protocol/Json.cpp
    protocol/Json.h
    protocol/Protocol.cpp
    protocol/Protocol.h
    protocol/Session.cpp
    protocol/Session.h
)
add_library(spatialae::protocol ALIAS spatialae_protocol)
target_include_directories(spatialae_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/protocol")
target_compile_features(spatialae_protocol PUBLIC cxx_std_20)
target_link_libraries(spatialae_protocol PRIVATE spatialae::compile_options)

add_library(spatialae_pipe STATIC
    transport/PipeConnection.cpp
    transport/PipeConnection.h
    transport/PipeServer.cpp
    transport/PipeServer.h
    transport/PipeClient.cpp
    transport/PipeClient.h
)
add_library(spatialae::pipe ALIAS spatialae_pipe)
target_include_directories(spatialae_pipe PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/transport")
target_link_libraries(spatialae_pipe
    PUBLIC spatialae::protocol
    PRIVATE spatialae::compile_options advapi32)

qt_add_library(spatialae_ae_link STATIC
    native/AeCompReader.cpp
    native/AeCompReader.h
    native/AeCompWriter.cpp
    native/AeCompWriter.h
    native/AeCompWatcher.cpp
    native/AeCompWatcher.h
    native/AeLink.cpp
    native/AeLink.h
    native/AeRouter.cpp
    native/AeRouter.h
)
add_library(spatialae::ae_link ALIAS spatialae_ae_link)
target_include_directories(spatialae_ae_link PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/native")
target_link_libraries(spatialae_ae_link
    PUBLIC Qt6::Core spatialae::protocol spatialae::core
    PRIVATE spatialae::compile_options spatialae::pipe)
