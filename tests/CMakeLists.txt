include(GoogleTest)

set(UNIT_TEST_SOURCES
    unit/test_smoke.cpp
    unit/test_crypto.cpp
    unit/test_noise.cpp
    unit/test_path_sanitizer.cpp
    unit/test_message_codec.cpp
    unit/test_discovery_codec.cpp
    unit/test_peer_registry.cpp
    unit/test_trust_store.cpp
    unit/test_pairing_code.cpp
    unit/test_qr_connect.cpp
    unit/test_ui_layout.cpp
    unit/test_web_share.cpp
    unit/test_resilience.cpp
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND UNIT_TEST_SOURCES unit/test_platform_linux.cpp)
    if(PIGEON_HAS_DBUS)
        list(APPEND UNIT_TEST_SOURCES
            unit/test_ui_platform_linux.cpp
            ${CMAKE_SOURCE_DIR}/src/ui/platform/linux_integration.cpp
            ${CMAKE_SOURCE_DIR}/src/ui/platform/linux_dbus.cpp
        )
    endif()
endif()

add_executable(unit_tests ${UNIT_TEST_SOURCES})
target_link_libraries(unit_tests
    PRIVATE
        pigeon_core
        pigeon_ui_layout
        $<$<AND:$<STREQUAL:${CMAKE_SYSTEM_NAME},Linux>,$<BOOL:${PIGEON_HAS_DBUS}>>:PkgConfig::DBUS>
        pigeon_warnings
        pigeon_sanitizers
        GTest::gtest
        GTest::gmock
        GTest::gtest_main
)
target_include_directories(unit_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")

gtest_discover_tests(unit_tests
    PROPERTIES
        LABELS "unit"
        DISCOVERY_TIMEOUT 15
)

set(INTEGRATION_TEST_SOURCES
    integration/test_secure_channel_loopback.cpp
    integration/test_transfer_loopback.cpp
    integration/test_session_two_nodes.cpp
    integration/test_web_share_loopback.cpp
    integration/test_transfer_resilience_loopback.cpp
)

add_executable(integration_tests ${INTEGRATION_TEST_SOURCES})
target_link_libraries(integration_tests
    PRIVATE
        pigeon_core
        pigeon_warnings
        pigeon_sanitizers
        GTest::gtest
        GTest::gmock
        GTest::gtest_main
)
target_include_directories(integration_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")

gtest_discover_tests(integration_tests
    PROPERTIES
        LABELS "integration"
        DISCOVERY_TIMEOUT 30
)
