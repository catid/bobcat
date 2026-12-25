enable_testing()
find_package(Threads REQUIRED)

set(BOBCAT_TEST_C_FLAGS "")
set(BOBCAT_TEST_CXX_FLAGS "")
if(BOBCAT_IS_CLANG_CL)
    set(BOBCAT_TEST_C_FLAGS
        /W4
        $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:/WX>
    )
    set(BOBCAT_TEST_CXX_FLAGS
        /W4 /EHs-c- /GR- /D_HAS_EXCEPTIONS=0 /clang:-fno-lto
        $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:/WX>
    )
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(BOBCAT_TEST_C_FLAGS
        -Wall -Wextra -Wpedantic -Wpadded -fshort-enums
        $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
    )
    set(BOBCAT_TEST_CXX_FLAGS
        -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
        $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
    )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_c99_abi.c")
    add_executable(test_c99_abi tests/test_c99_abi.c)
    if(BOBCAT_TEST_C_FLAGS)
        target_compile_options(test_c99_abi PRIVATE ${BOBCAT_TEST_C_FLAGS})
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND DEFINED CMAKE_SIZEOF_VOID_P AND CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|armv7|aarch64)")
        include(CheckLinkerFlag)
        check_linker_flag(C "LINKER:--no-enum-size-warning" BOBCAT_HAS_LD_NO_ENUM_WARN)
        if(BOBCAT_HAS_LD_NO_ENUM_WARN)
            target_link_options(test_c99_abi PRIVATE "LINKER:--no-enum-size-warning")
        endif()
    endif()
    if(TARGET bobcat_shared)
        target_link_libraries(test_c99_abi PRIVATE bobcat::bobcat_shared)
    else()
        target_link_libraries(test_c99_abi PRIVATE bobcat::bobcat)
    endif()
    add_test(NAME test_c99_abi COMMAND test_c99_abi)
endif()

foreach(_cxx_test IN ITEMS
    test_layout
    test_dispatch
    test_guard
    test_cross_isa
    test_alloc
    test_threads
    test_adversarial
    test_round2_regressions
    test_round3_regressions
    test_round4_breakthroughs
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${_cxx_test}.cpp")
        add_executable(${_cxx_test} "tests/${_cxx_test}.cpp")
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(${_cxx_test} PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_include_directories(${_cxx_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(${_cxx_test} PRIVATE bobcat::bobcat Threads::Threads)
        if(_cxx_test STREQUAL "test_alloc")
            target_link_libraries(${_cxx_test} PRIVATE ${CMAKE_DL_LIBS})
        endif()
        add_test(NAME ${_cxx_test} COMMAND ${_cxx_test})
    endif()
endforeach()

foreach(_verify_test IN ITEMS
    reference
    kat
    differential
    noise
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/verify/${_verify_test}.cpp")
        add_executable(test_verify_${_verify_test} "tests/verify/${_verify_test}.cpp")
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(test_verify_${_verify_test} PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_include_directories(test_verify_${_verify_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(test_verify_${_verify_test} PRIVATE bobcat::bobcat Threads::Threads)
        add_test(NAME test_verify_${_verify_test} COMMAND test_verify_${_verify_test})
    endif()
endforeach()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rs1b/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/rs1b/tests.cmake")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/golay/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/golay/tests.cmake")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/viterbi/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/viterbi/tests.cmake")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/osd/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/osd/tests.cmake")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ldpc/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/ldpc/tests.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vara_hf/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/vara_hf/tests.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/wireless/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/wireless/tests.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/tpc/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/tpc/tests.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/qr_model2/tests.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/qr_model2/tests.cmake")
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/fuzz_bobcat_c_api.cpp")
    add_executable(test_fuzz_c_api "fuzz/fuzz_bobcat_c_api.cpp")
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fuzz_c_api PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_include_directories(test_fuzz_c_api PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(test_fuzz_c_api PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fuzz_c_api COMMAND test_fuzz_c_api)
endif()

get_property(_bobcat_all_tests DIRECTORY PROPERTY TESTS)
foreach(_test IN LISTS _bobcat_all_tests)
    if(TARGET ${_test} AND NOT _test STREQUAL "test_c99_abi")
        target_compile_definitions(${_test} PRIVATE BOBCAT_HAS_TU_TARGET_FLAGS=1 ${BOBCAT_DISPATCH_DEFS})
    endif()
endforeach()

# Keep libgcc's runtime-selected LSE helpers out of the linked ARMv8.0 tests.
if(BOBCAT_IS_ARM64 AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT BOBCAT_IS_CLANG_CL)
    get_property(_bobcat_tests DIRECTORY PROPERTY TESTS)
    foreach(_test IN LISTS _bobcat_tests)
        if(TARGET ${_test})
            target_compile_options(${_test} PRIVATE ${BOBCAT_ARM64_FLAGS})
        endif()
    endforeach()
endif()
