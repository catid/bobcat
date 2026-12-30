foreach(_rs1b_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/rs1b/${_rs1b_test}.cpp")
        add_executable(test_rs1b_${_rs1b_test} "tests/rs1b/${_rs1b_test}.cpp")
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(test_rs1b_${_rs1b_test} PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_include_directories(test_rs1b_${_rs1b_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
        target_link_libraries(test_rs1b_${_rs1b_test} PRIVATE bobcat::soft_decision Threads::Threads)
        add_test(NAME test_rs1b_${_rs1b_test} COMMAND test_rs1b_${_rs1b_test})
    endif()
endforeach()
