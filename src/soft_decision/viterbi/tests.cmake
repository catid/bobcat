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
        target_include_directories(test_viterbi_${_vit_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
        target_link_libraries(test_viterbi_${_vit_test} PRIVATE bobcat::soft_decision Threads::Threads)
        add_test(NAME test_viterbi_${_vit_test} COMMAND test_viterbi_${_vit_test})
    endif()
endforeach()

set_tests_properties(test_viterbi_perf_smoke PROPERTIES RUN_SERIAL TRUE)

if(BOBCAT_IS_X86_64 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/viterbi/k7_witness_main.cpp")
    add_executable(viterbi_k7_witness
        "tests/viterbi/k7_witness_main.cpp"
        "tests/viterbi/k7_witness_avx512.cpp"
    )
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(viterbi_k7_witness PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    set(_k7w_flags -mavx512f -mavx512bw -mavx512vl -mno-avx512dq)
    if(BOBCAT_IS_CLANG_CL)
        set(_k7w_flags /clang:-mavx512f /clang:-mavx512bw /clang:-mavx512vl /clang:-mno-avx512dq)
    endif()
    set_source_files_properties(
        "tests/viterbi/k7_witness_avx512.cpp"
        PROPERTIES COMPILE_OPTIONS "${_k7w_flags}"
    )
    target_include_directories(viterbi_k7_witness PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
    target_link_libraries(viterbi_k7_witness PRIVATE bobcat::soft_decision)
    add_test(NAME test_viterbi_k7_witness COMMAND viterbi_k7_witness)
    set_tests_properties(test_viterbi_k7_witness PROPERTIES SKIP_RETURN_CODE 77)
endif()
