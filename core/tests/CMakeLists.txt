add_executable(framebird_core_tests
    test_main.cpp
    byte_io_tests.cpp
    protocol_tests.cpp
    plist_tests.cpp
    avc_tests.cpp
    session_tests.cpp
    golden_tests.cpp
    receiver_tests.cpp
    adb_tests.cpp
)
target_link_libraries(framebird_core_tests PRIVATE framebird::core)
framebird_configure_target(framebird_core_tests)

add_test(NAME framebird_core_tests COMMAND framebird_core_tests)

target_compile_definitions(framebird_core_tests PRIVATE
    FRAMEBIRD_GOLDEN_FILE="${PROJECT_SOURCE_DIR}/docs/golden/messages.txt")
