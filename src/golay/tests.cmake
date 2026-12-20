foreach(_golay_test IN ITEMS
    reference
    kat
    differential
    noise
    fuzz
    perf_smoke
    optical_batch
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/golay/${_golay_test}.cpp")
        add_executable(test_golay_${_golay_test} "tests/golay/${_golay_test}.cpp")
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_golay_${_golay_test} PRIVATE
                -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
                $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
            )
        endif()
        target_include_directories(test_golay_${_golay_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_golay_${_golay_test} PRIVATE bobcat::bobcat Threads::Threads)
        if(_golay_test STREQUAL "optical_batch")
            add_test(NAME test_golay_${_golay_test} COMMAND test_golay_${_golay_test} --smoke)
        else()
            add_test(NAME test_golay_${_golay_test} COMMAND test_golay_${_golay_test})
        endif()
    endif()
endforeach()

if(TARGET test_golay_perf_smoke)
    set_tests_properties(test_golay_perf_smoke PROPERTIES RUN_SERIAL TRUE)
endif()
if(TARGET test_golay_noise)
    set_tests_properties(test_golay_noise PROPERTIES RUN_SERIAL TRUE)
endif()

if(TARGET test_golay_optical_batch)
    set_tests_properties(test_golay_optical_batch PROPERTIES RUN_SERIAL TRUE)
endif()
