foreach(_vit_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/viterbi/${_vit_test}.cpp")
        add_executable(test_viterbi_${_vit_test} "tests/viterbi/${_vit_test}.cpp")
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(test_viterbi_${_vit_test} PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_include_directories(test_viterbi_${_vit_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_viterbi_${_vit_test} PRIVATE bobcat::bobcat Threads::Threads)
        add_test(NAME test_viterbi_${_vit_test} COMMAND test_viterbi_${_vit_test})
    endif()
endforeach()

set_tests_properties(test_viterbi_perf_smoke PROPERTIES RUN_SERIAL TRUE)
