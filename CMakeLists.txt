cmake_minimum_required(VERSION 3.25)

# Release builds pass the tag's version, e.g. -DFRAMEBIRD_VERSION=0.2.0.
set(FRAMEBIRD_VERSION "0.1.0" CACHE STRING "Framebird version (major.minor.patch)")

project(Framebird
    VERSION ${FRAMEBIRD_VERSION}
    DESCRIPTION "Your phone's camera, ready on your computer."
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Link the C++ runtime statically so Framebird.exe runs without the VC++
# redistributable, inside or outside an MSIX package.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(FRAMEBIRD_BUILD_TESTS "Build the core unit tests" ON)

include(cmake/FramebirdWarnings.cmake)

if(FRAMEBIRD_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(core)

if(WIN32)
    add_subdirectory(desktop/windows)
    add_subdirectory(tools/phone-simulator)
    add_subdirectory(tools/receiver-probe)
endif()
