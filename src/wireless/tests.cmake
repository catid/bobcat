foreach(_wl_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/wireless/${_wl_test}.cpp")
        add_executable(test_wireless_${_wl_test} "tests/wireless/${_wl_test}.cpp")
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_wireless_${_wl_test} PRIVATE
                -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
                $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
            )
        endif()
        target_include_directories(test_wireless_${_wl_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_wireless_${_wl_test} PRIVATE bobcat::bobcat Threads::Threads ${CMAKE_DL_LIBS})
        add_test(NAME test_wireless_${_wl_test} COMMAND test_wireless_${_wl_test})
    endif()
endforeach()

set_tests_properties(test_wireless_perf_smoke PROPERTIES RUN_SERIAL TRUE)
