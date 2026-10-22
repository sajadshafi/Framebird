add_executable(framebird_core_tests
    test_main.cpp
    byte_io_tests.cpp
    protocol_tests.cpp
    plist_tests.cpp
    avc_tests.cpp
    session_tests.cpp
)
target_link_libraries(framebird_core_tests PRIVATE framebird::core)
framebird_configure_target(framebird_core_tests)

add_test(NAME framebird_core_tests COMMAND framebird_core_tests)
