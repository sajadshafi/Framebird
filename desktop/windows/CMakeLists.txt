configure_file(resources/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.h @ONLY)

add_executable(Framebird WIN32
    src/main.cpp
    src/app/application.cpp
    src/app/device_directory.cpp
    src/platform/mdns_browser.cpp
    src/ui/canvas.cpp
    src/ui/main_window.cpp
    src/video/color_convert.cpp
    src/video/frame_store.cpp
    src/video/h264_decoder.cpp
    src/video/preview_sink.cpp
    src/video/video_pipeline.cpp
    resources/framebird.rc
    resources/framebird.manifest
)

target_include_directories(Framebird PRIVATE
    src
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}/generated
)

target_link_libraries(Framebird PRIVATE
    framebird::core
    d2d1 dwrite dwmapi dnsapi
    mfplat mfuuid wmcodecdspuuid
    ole32 shell32
)

framebird_configure_target(Framebird)
