add_executable(ssrcam_tests
    test_main.cpp
    test_adb_protocol.cpp
    test_adb_crypto.cpp
    test_ring_buffer.cpp
    test_frame_parser.cpp
    test_audio_decoder.cpp
    test_app_state.cpp
    test_vcam_shared_mem.cpp
)

target_include_directories(ssrcam_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party/doctest
)

target_link_libraries(ssrcam_tests PRIVATE
    ssrcam_core
    ssrcam_warnings
)

add_test(NAME ssrcam_unit_tests COMMAND ssrcam_tests)
