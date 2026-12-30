foreach(_wl_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/wireless/${_wl_test}.cpp")
        add_executable(test_wireless_${_wl_test} "tests/wireless/${_wl_test}.cpp")
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(test_wireless_${_wl_test} PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_include_directories(test_wireless_${_wl_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
        target_link_libraries(test_wireless_${_wl_test} PRIVATE bobcat::soft_decision Threads::Threads ${CMAKE_DL_LIBS})
        add_test(NAME test_wireless_${_wl_test} COMMAND test_wireless_${_wl_test})
    endif()
endforeach()

set_tests_properties(test_wireless_perf_smoke PROPERTIES RUN_SERIAL TRUE)
