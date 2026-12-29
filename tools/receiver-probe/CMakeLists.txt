# The desktop's receiver without a window: accepts a phone over the real TLS link,
# pairs, streams, decodes and prints what it measured. Used by the interoperability
# tests in android/core and for checking a phone from the command line.
set(DESKTOP_SOURCES ${PROJECT_SOURCE_DIR}/desktop/windows/src)

add_executable(framebird-receiver-probe
    src/main.cpp
    ${DESKTOP_SOURCES}/platform/mdns_advertiser.cpp
    ${DESKTOP_SOURCES}/platform/tls_server.cpp
    ${DESKTOP_SOURCES}/video/h264_decoder.cpp
)

target_include_directories(framebird-receiver-probe PRIVATE ${DESKTOP_SOURCES})
target_link_libraries(framebird-receiver-probe PRIVATE
    framebird::core mfplat mfuuid wmcodecdspuuid dnsapi ole32 crypt32 ncrypt secur32 advapi32)
framebird_configure_target(framebird-receiver-probe)
