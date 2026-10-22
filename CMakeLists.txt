cmake_minimum_required(VERSION 3.25)

project(Framebird
    VERSION 0.1.0
    DESCRIPTION "Your iPhone camera, ready on your computer."
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(FRAMEBIRD_BUILD_TESTS "Build the core unit tests" ON)

include(cmake/FramebirdWarnings.cmake)

if(FRAMEBIRD_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(core)

if(WIN32)
    add_subdirectory(desktop/windows)
    add_subdirectory(tools/phone-simulator)
endif()
