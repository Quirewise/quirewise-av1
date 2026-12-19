# Test suite for quirewise-av1.  Tests link the static library and use only
# the public header plus the test-only helpers in this directory.

set(QWAV1_KNOWN_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data/known")

function(quirewise_av1_add_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE Quirewise::av1)
    target_include_directories(${name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_BINARY_DIR})
    set_target_properties(${name} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON
                                             C_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(NOT WIN32)
        target_link_libraries(${name} PRIVATE m)
    endif()
endfunction()

quirewise_av1_add_test(test_api test_api.c)
add_test(NAME api COMMAND test_api)
set_tests_properties(api PROPERTIES TIMEOUT 60)

quirewise_av1_add_test(test_known_decode test_known_decode.c)
add_test(NAME known_decode
    COMMAND test_known_decode "${QWAV1_KNOWN_DATA_DIR}")
set_tests_properties(known_decode PROPERTIES TIMEOUT 120)

quirewise_av1_add_test(test_negative test_negative.c)
add_test(NAME negative
    COMMAND test_negative "${QWAV1_KNOWN_DATA_DIR}")
set_tests_properties(negative PROPERTIES TIMEOUT 120)

quirewise_av1_add_test(test_encode_structure test_encode_structure.c)
add_test(NAME encode_structure COMMAND test_encode_structure)
set_tests_properties(encode_structure PROPERTIES TIMEOUT 120)

quirewise_av1_add_test(test_roundtrip test_roundtrip.c)
add_test(NAME roundtrip COMMAND test_roundtrip)
set_tests_properties(roundtrip PROPERTIES TIMEOUT 180)
