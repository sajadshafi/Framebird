# A stand-in for the iPhone app: serves the Framebird protocol, advertises itself
# over mDNS and streams an H.264 test pattern encoded with Media Foundation.
add_executable(framebird-phone-sim
    src/main.cpp
    src/h264_encoder.cpp
    ${PROJECT_SOURCE_DIR}/desktop/windows/src/platform/mdns_advertiser.cpp
    src/phone_server.cpp
    src/test_pattern.cpp
)

target_include_directories(framebird-phone-sim PRIVATE src ${PROJECT_SOURCE_DIR}/desktop/windows/src)
target_link_libraries(framebird-phone-sim PRIVATE framebird::core mfplat mfuuid wmcodecdspuuid dnsapi ole32)
framebird_configure_target(framebird-phone-sim)
