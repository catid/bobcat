foreach(_osd_test IN ITEMS
    reference
    kat
    differential
    noise
    perf_smoke
    ebch_d22_optin
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/osd/${_osd_test}.cpp")
        add_executable(test_osd_${_osd_test} "tests/osd/${_osd_test}.cpp")
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(test_osd_${_osd_test} PRIVATE
                -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
                $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
            )
        endif()
        target_include_directories(test_osd_${_osd_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_osd_${_osd_test} PRIVATE bobcat::bobcat Threads::Threads ${CMAKE_DL_LIBS})
        add_test(NAME test_osd_${_osd_test} COMMAND test_osd_${_osd_test})
    endif()
endforeach()
