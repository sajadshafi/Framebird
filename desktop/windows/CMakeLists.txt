configure_file(resources/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.h @ONLY)

add_executable(Framebird WIN32
    src/main.cpp
    src/app/application.cpp
    src/app/cable_link.cpp
    src/app/device_directory.cpp
    src/app/phone_receiver.cpp
    src/app/settings.cpp
    src/app/trusted_phones.cpp
    src/platform/local_address.cpp
    src/platform/mdns_advertiser.cpp
    src/platform/mdns_browser.cpp
    src/platform/tls_server.cpp
    src/ui/camera_controls_panel.cpp
    src/ui/camera_name_dialog.cpp
    src/ui/canvas.cpp
    src/ui/main_window.cpp
    src/ui/pairing_dialog.cpp
    src/vcam/camera_sink.cpp
    src/vcam/virtual_camera.cpp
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
    d2d1 dwrite dwmapi dnsapi comctl32
    mf mfplat mfuuid wmcodecdspuuid
    ole32 shell32 advapi32 avrt
    crypt32 ncrypt secur32 iphlpapi
)

framebird_configure_target(Framebird)

# FramebirdCamera.dll: the media source Windows loads for "Framebird Camera".
# It's built next to Framebird.exe, which installs it (see src/vcam/virtual_camera.cpp).
add_library(FramebirdCamera SHARED
    camera/activator.cpp
    camera/dll_main.cpp
    camera/frame_reader.cpp
    camera/media_source.cpp
    camera/media_stream.cpp
    camera/framebird_camera.def
)

target_include_directories(FramebirdCamera PRIVATE src)

target_link_libraries(FramebirdCamera PRIVATE
    mfplat mfuuid mfsensorgroup
    advapi32 ole32
)

framebird_configure_target(FramebirdCamera)
# Virtual camera sources are a Windows 11 feature (NTDDI_WIN10_NI).
target_compile_definitions(FramebirdCamera PRIVATE NTDDI_VERSION=0x0A00000C)
# Reproducible output: the app re-runs the elevated setup whenever the DLL bytes
# change, so a rebuild without camera changes mustn't produce a different file.
target_compile_options(FramebirdCamera PRIVATE /Brepro)
target_link_options(FramebirdCamera PRIVATE /Brepro /INCREMENTAL:NO)

add_dependencies(Framebird FramebirdCamera)
