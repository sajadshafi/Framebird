add_library(framebird_core STATIC
    src/util/byte_io.cpp
    src/util/crypto.cpp
    src/util/log.cpp
    src/util/plist.cpp
    src/net/adb.cpp
    src/net/socket.cpp
    src/net/usbmux.cpp
    src/protocol/packet.cpp
    src/protocol/messages.cpp
    src/protocol/channel.cpp
    src/session/pairing.cpp
    src/session/quality.cpp
    src/session/receiver.cpp
    src/session/session.cpp
    src/video/avc.cpp
)
add_library(framebird::core ALIAS framebird_core)

target_include_directories(framebird_core PUBLIC include)
target_compile_features(framebird_core PUBLIC cxx_std_20)
framebird_configure_target(framebird_core)

if(WIN32)
    target_link_libraries(framebird_core PUBLIC ws2_32 bcrypt)
endif()

if(FRAMEBIRD_BUILD_TESTS)
    add_subdirectory(tests)
endif()
