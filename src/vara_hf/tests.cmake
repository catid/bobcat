foreach(_vara_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/vara_hf/${_vara_test}.cpp")
        add_executable(test_vara_hf_${_vara_test} "tests/vara_hf/${_vara_test}.cpp")
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_vara_hf_${_vara_test} PRIVATE
                -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
                $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
            )
        endif()
        target_include_directories(test_vara_hf_${_vara_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_vara_hf_${_vara_test} PRIVATE bobcat::bobcat Threads::Threads ${CMAKE_DL_LIBS})
        add_test(NAME test_vara_hf_${_vara_test} COMMAND test_vara_hf_${_vara_test})
    endif()
endforeach()

set_tests_properties(test_vara_hf_perf_smoke PROPERTIES RUN_SERIAL TRUE)
