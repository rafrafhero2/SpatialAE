# RAF 3D <-> After Effects integration.
#
#   protocol/   message format, validation and session state machines
#               (standard C++ only; also compiled into the AEGP plug-in)
#   transport/  Windows named-pipe transport (standard C++ and Win32)
#   native/     the application's Qt-facing link to the AEGP plug-in
#
# See docs/ipc-protocol.md.

add_library(raf3d_protocol STATIC
    protocol/Json.cpp
    protocol/Json.h
    protocol/Protocol.cpp
    protocol/Protocol.h
    protocol/Session.cpp
    protocol/Session.h
)
add_library(raf3d::protocol ALIAS raf3d_protocol)
target_include_directories(raf3d_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/protocol")
target_compile_features(raf3d_protocol PUBLIC cxx_std_20)
target_link_libraries(raf3d_protocol PRIVATE raf3d::compile_options)

add_library(raf3d_pipe STATIC
    transport/PipeConnection.cpp
    transport/PipeConnection.h
    transport/PipeServer.cpp
    transport/PipeServer.h
    transport/PipeClient.cpp
    transport/PipeClient.h
)
add_library(raf3d::pipe ALIAS raf3d_pipe)
target_include_directories(raf3d_pipe PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/transport")
target_link_libraries(raf3d_pipe
    PUBLIC raf3d::protocol
    PRIVATE raf3d::compile_options advapi32)

qt_add_library(raf3d_ae_link STATIC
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
add_library(raf3d::ae_link ALIAS raf3d_ae_link)
target_include_directories(raf3d_ae_link PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/native")
target_link_libraries(raf3d_ae_link
    PUBLIC Qt6::Core raf3d::protocol raf3d::core
    PRIVATE raf3d::compile_options raf3d::pipe)
