foreach(_ldpc_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/ldpc/${_ldpc_test}.cpp")
        add_executable(test_ldpc_${_ldpc_test} "tests/ldpc/${_ldpc_test}.cpp")
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_ldpc_${_ldpc_test} PRIVATE
                -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
                $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
            )
        endif()
        target_include_directories(test_ldpc_${_ldpc_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_ldpc_${_ldpc_test} PRIVATE bobcat::bobcat Threads::Threads)
        add_test(NAME test_ldpc_${_ldpc_test} COMMAND test_ldpc_${_ldpc_test})
    endif()
endforeach()

if(TARGET test_ldpc_perf_smoke)
    set_tests_properties(test_ldpc_perf_smoke PROPERTIES RUN_SERIAL TRUE)
endif()
