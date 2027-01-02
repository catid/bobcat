enable_testing()
find_package(Threads REQUIRED)
add_executable(test_v2_2billion_dispatch tests/fec/test_v2_2billion_dispatch.cpp)
target_compile_features(test_v2_2billion_dispatch PRIVATE cxx_std_20)
target_link_libraries(test_v2_2billion_dispatch PRIVATE bobcat::bobcat_fec Threads::Threads)
add_test(NAME test_v2_2billion_dispatch COMMAND test_v2_2billion_dispatch)
set_tests_properties(test_v2_2billion_dispatch PROPERTIES RUN_SERIAL TRUE)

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

target_compile_options(test_v2_2billion_dispatch PRIVATE ${BOBCAT_TEST_CXX_FLAGS})

# The profile-independent tests check the active cap and the complete wire
# domain. The long-frame fixtures below require the Full library.
add_executable(test_fec_q8 tests/fec/test_fec_q8.cpp)
target_compile_options(test_fec_q8 PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
target_link_libraries(test_fec_q8 PRIVATE bobcat::bobcat_fec)
add_test(NAME test_fec_q8 COMMAND test_fec_q8)
# Some consumers compile all sources with SIMD enabled, including the scalar TU.
if(BOBCAT_IS_X86_64 AND NOT CMAKE_CROSSCOMPILING AND NOT BOBCAT_IS_CLANG_CL
   AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_test(NAME test_fec_scalar_compile COMMAND ${CMAKE_CXX_COMPILER}
        -std=c++20 -mssse3 -fsyntax-only -DBOBCAT_STATIC -DBOBCAT_HAS_FEC_SCALAR
        -DBOBCAT_MAX_BLOCK=${BOBCAT_MAX_BLOCK} -I${CMAKE_CURRENT_SOURCE_DIR}/include
        -I${CMAKE_CURRENT_SOURCE_DIR}/src/fec ${CMAKE_CURRENT_SOURCE_DIR}/src/fec/bobcat_fec_scalar.cpp)
endif()

# Generate a real object so GCC diagnoses unused constants after pruning.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT CMAKE_CROSSCOMPILING)
    foreach(cap IN ITEMS 256 2048)
        add_test(NAME test_fec_capped_compile_${cap} COMMAND ${CMAKE_CXX_COMPILER}
            -std=c++20 -Werror=unused-const-variable -DBOBCAT_STATIC -DBOBCAT_HAS_FEC_SCALAR
            -DBOBCAT_MAX_BLOCK=${cap} -I${CMAKE_CURRENT_SOURCE_DIR}/include
            -I${CMAKE_CURRENT_SOURCE_DIR}/src/fec -c ${CMAKE_CURRENT_SOURCE_DIR}/src/fec/bobcat_fec_scalar.cpp
            -o ${CMAKE_CURRENT_BINARY_DIR}/test_fec_capped_${cap}.o)
    endforeach()
endif()

if(BOBCAT_MAX_BLOCK EQUAL 65536)
add_executable(test_fec_plans tests/fec/test_fec_plans.cpp)
target_compile_features(test_fec_plans PRIVATE cxx_std_20)
target_link_libraries(test_fec_plans PRIVATE bobcat::bobcat_fec Threads::Threads)
add_test(NAME test_fec_plans COMMAND test_fec_plans)

    add_executable(test_fec_unified tests/fec/test_fec_unified.cpp)
    target_compile_features(test_fec_unified PRIVATE cxx_std_20)
    target_compile_options(test_fec_unified PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    target_link_libraries(test_fec_unified PRIVATE bobcat::bobcat_fec)
    add_test(NAME test_fec_unified COMMAND test_fec_unified)

    add_executable(test_fec_short_fast tests/fec/test_fec_short_fast.cpp)
    target_compile_features(test_fec_short_fast PRIVATE cxx_std_20)
    target_compile_options(test_fec_short_fast PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    target_link_libraries(test_fec_short_fast PRIVATE bobcat::bobcat_fec)
    add_test(NAME test_fec_short_fast COMMAND test_fec_short_fast)

    add_executable(test_fec_staged tests/fec/test_fec_staged.cpp)
    target_compile_features(test_fec_staged PRIVATE cxx_std_20)
    target_compile_options(test_fec_staged PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    target_link_libraries(test_fec_staged PRIVATE bobcat::bobcat_fec)
    add_test(NAME test_fec_staged COMMAND test_fec_staged)

    add_executable(test_fec_high_rate tests/fec/test_fec_high_rate.cpp)
    target_compile_features(test_fec_high_rate PRIVATE cxx_std_20)
    target_compile_options(test_fec_high_rate PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    target_link_libraries(test_fec_high_rate PRIVATE bobcat::bobcat_fec)
    add_test(NAME test_fec_high_rate COMMAND test_fec_high_rate --all)

    add_executable(test_fec_native tests/fec/test_fec_native.cpp)
    target_compile_features(test_fec_native PRIVATE cxx_std_20)
    target_compile_options(test_fec_native PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    target_link_libraries(test_fec_native PRIVATE bobcat::bobcat_fec)
    add_test(NAME test_fec_native COMMAND test_fec_native)

add_executable(test_fec_downstream_regressions tests/fec/test_fec_downstream_regressions.cpp)
target_compile_features(test_fec_downstream_regressions PRIVATE cxx_std_20)
target_compile_options(test_fec_downstream_regressions PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
target_link_libraries(test_fec_downstream_regressions PRIVATE bobcat::bobcat_fec Threads::Threads)
add_test(NAME test_fec_downstream_regressions COMMAND test_fec_downstream_regressions)

add_executable(test_fec_lifts tests/fec/test_fec_lifts.cpp)
target_compile_features(test_fec_lifts PRIVATE cxx_std_20)
target_compile_options(test_fec_lifts PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
target_link_libraries(test_fec_lifts PRIVATE bobcat::bobcat_fec)
add_test(NAME test_fec_lifts COMMAND test_fec_lifts)

add_executable(test_fec_multirate tests/fec/test_fec_multirate.cpp)
target_compile_features(test_fec_multirate PRIVATE cxx_std_20)
target_compile_options(test_fec_multirate PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
target_link_libraries(test_fec_multirate PRIVATE bobcat::bobcat_fec)
add_test(NAME test_fec_multirate COMMAND test_fec_multirate)

add_executable(test_tbcc_rank tests/fec/test_tbcc_rank.cpp)
target_compile_features(test_tbcc_rank PRIVATE cxx_std_20)
# The rank oracle compiles the private encoder directly. It must use the
# same baseline ISA restrictions as the public API that owns this code.
target_compile_options(test_tbcc_rank PRIVATE -UNDEBUG ${BOBCAT_BASELINE_ISA_FLAGS})
if(NOT MSVC)
    target_compile_options(test_tbcc_rank PRIVATE -fno-tree-vectorize -fno-tree-slp-vectorize)
endif()
foreach(length IN ITEMS 97 128 512 513 640)
    add_test(NAME test_fec_rank_${length} COMMAND test_tbcc_rank ${length} ${length})
endforeach()


# ----------------------------------------------------------------------------
# 0. Primary Arbitrary-(n, k) Bit-FEC Tests (`libbobcat` standalone)
# ----------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_dogfood_regressions.cpp")
    add_executable(test_fec_dogfood_regressions tests/fec/test_fec_dogfood_regressions.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_dogfood_regressions PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_dogfood_regressions PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fec_dogfood_regressions COMMAND test_fec_dogfood_regressions)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_trellis_order.cpp")
    add_executable(test_fec_trellis_order tests/fec/test_fec_trellis_order.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_trellis_order PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_trellis_order PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fec_trellis_order COMMAND test_fec_trellis_order)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_c99_abi.c")
    add_executable(test_fec_c99_abi tests/fec/test_fec_c99_abi.c)
    if(BOBCAT_TEST_C_FLAGS)
        target_compile_options(test_fec_c99_abi PRIVATE ${BOBCAT_TEST_C_FLAGS})
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND DEFINED CMAKE_SIZEOF_VOID_P AND CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|armv7|aarch64)")
        include(CheckLinkerFlag)
        check_linker_flag(C "LINKER:--no-enum-size-warning" BOBCAT_HAS_LD_NO_ENUM_WARN)
        if(BOBCAT_HAS_LD_NO_ENUM_WARN)
            target_link_options(test_fec_c99_abi PRIVATE "LINKER:--no-enum-size-warning")
        endif()
    endif()
    if(TARGET bobcat_shared)
        target_link_libraries(test_fec_c99_abi PRIVATE bobcat::bobcat_shared)
    else()
        target_link_libraries(test_fec_c99_abi PRIVATE bobcat::bobcat)
    endif()
    add_test(NAME test_fec_c99_abi COMMAND test_fec_c99_abi)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_6isa_parity.cpp")
    add_executable(test_fec_6isa_parity tests/fec/test_fec_6isa_parity.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_6isa_parity PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_6isa_parity PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fec_6isa_parity COMMAND test_fec_6isa_parity)
    add_executable(test_fec_timing EXCLUDE_FROM_ALL tests/fec/test_fec_6isa_parity.cpp)
    target_compile_definitions(test_fec_timing PRIVATE BOBCAT_TIMING_TEST=1)
    target_link_libraries(test_fec_timing PRIVATE bobcat::bobcat Threads::Threads)
    add_executable(test_fec_frames tests/fec/frame_probe.cpp)
    target_link_libraries(test_fec_frames PRIVATE bobcat::bobcat)
    add_test(NAME test_fec_frames COMMAND test_fec_frames 1 check)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_cxx20_alloc.cpp")
    add_executable(test_fec_cxx20_alloc tests/fec/test_fec_cxx20_alloc.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_cxx20_alloc PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_cxx20_alloc PRIVATE bobcat::bobcat Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME test_fec_cxx20_alloc COMMAND test_fec_cxx20_alloc)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_domain_linearity.cpp")
    add_executable(test_fec_domain_linearity tests/fec/test_fec_domain_linearity.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_domain_linearity PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_domain_linearity PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fec_domain_linearity COMMAND test_fec_domain_linearity)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_contracts_security.cpp")
    add_executable(test_fec_contracts_security tests/fec/test_fec_contracts_security.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_contracts_security PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_contracts_security PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fec_contracts_security COMMAND test_fec_contracts_security)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_wrap_alloc.cpp")
    add_executable(test_fec_wrap_alloc tests/fec/test_fec_wrap_alloc.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_wrap_alloc PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_wrap_alloc PRIVATE bobcat::bobcat Threads::Threads)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT "${CMAKE_CXX_FLAGS} ${CMAKE_EXE_LINKER_FLAGS}" MATCHES "fsanitize")
        include(CheckLinkerFlag)
        check_linker_flag(CXX "LINKER:--wrap=malloc" BOBCAT_HAS_LD_WRAP_MALLOC)
        if(BOBCAT_HAS_LD_WRAP_MALLOC)
            target_compile_definitions(test_fec_wrap_alloc PRIVATE BOBCAT_HAS_LD_WRAP_ALLOC=1)
            target_link_options(test_fec_wrap_alloc PRIVATE
                "LINKER:--wrap=malloc"
                "LINKER:--wrap=calloc"
                "LINKER:--wrap=realloc"
                "LINKER:--wrap=aligned_alloc"
                "LINKER:--wrap=posix_memalign"
                "LINKER:--wrap=free"
            )
        endif()
    endif()
    add_test(NAME test_fec_wrap_alloc COMMAND test_fec_wrap_alloc)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fec/test_fec_short_and_osd_decoders.cpp")
    add_executable(test_fec_short_and_osd_decoders tests/fec/test_fec_short_and_osd_decoders.cpp)
    if(BOBCAT_TEST_CXX_FLAGS)
        target_compile_options(test_fec_short_and_osd_decoders PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
    endif()
    target_link_libraries(test_fec_short_and_osd_decoders PRIVATE bobcat::bobcat Threads::Threads)
    add_test(NAME test_fec_short_and_osd_decoders COMMAND test_fec_short_and_osd_decoders)
endif()

# ----------------------------------------------------------------------------
endif()

# 1. Dual-Library Coexistence Tests (`libbobcat` + `libbobcat_soft_decision`)
# ----------------------------------------------------------------------------
if(WIN32 AND TARGET bobcat_shared AND TARGET bobcat_soft_decision_shared)
    add_executable(test_windows_dll tests/test_windows_dll.c)
    target_compile_features(test_windows_dll PRIVATE c_std_99)
    target_link_libraries(test_windows_dll PRIVATE bobcat_shared bobcat_soft_decision_shared)
    add_test(NAME test_windows_dll COMMAND test_windows_dll
        $<TARGET_FILE_NAME:bobcat_shared> $<TARGET_FILE_NAME:bobcat_soft_decision_shared>)
endif()

if(BOBCAT_BUILD_SOFT_DECISION AND BOBCAT_MAX_BLOCK EQUAL 65536)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_coexistence_c99.c")
        if(TARGET bobcat_shared AND TARGET bobcat_soft_decision_shared)
            add_executable(test_coexistence_c99 tests/test_coexistence_c99.c)
            if(BOBCAT_TEST_C_FLAGS)
                target_compile_options(test_coexistence_c99 PRIVATE ${BOBCAT_TEST_C_FLAGS})
            endif()
            target_link_libraries(test_coexistence_c99 PRIVATE
                bobcat::bobcat_shared
                bobcat::soft_decision_shared
            )
            add_test(NAME test_coexistence_c99 COMMAND test_coexistence_c99)
        endif()

        add_executable(test_coexistence_c99_static tests/test_coexistence_c99.c)
        if(BOBCAT_TEST_C_FLAGS)
            target_compile_options(test_coexistence_c99_static PRIVATE ${BOBCAT_TEST_C_FLAGS})
        endif()
        target_link_libraries(test_coexistence_c99_static PRIVATE
            bobcat::bobcat
            bobcat::soft_decision
            Threads::Threads
        )
        add_test(NAME test_coexistence_c99_static COMMAND test_coexistence_c99_static)
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_coexistence_cxx20.cpp")
        if(TARGET bobcat_shared AND TARGET bobcat_soft_decision_shared)
            add_executable(test_coexistence_cxx20 tests/test_coexistence_cxx20.cpp)
            if(BOBCAT_TEST_CXX_FLAGS)
                target_compile_options(test_coexistence_cxx20 PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
            endif()
            target_link_libraries(test_coexistence_cxx20 PRIVATE
                bobcat::bobcat_shared
                bobcat::soft_decision_shared
            )
            add_test(NAME test_coexistence_cxx20 COMMAND test_coexistence_cxx20)
        endif()

        add_executable(test_coexistence_cxx20_static tests/test_coexistence_cxx20.cpp)
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(test_coexistence_cxx20_static PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_link_libraries(test_coexistence_cxx20_static PRIVATE
            bobcat::bobcat
            bobcat::soft_decision
            Threads::Threads
        )
        add_test(NAME test_coexistence_cxx20_static COMMAND test_coexistence_cxx20_static)
    endif()
endif()

# ----------------------------------------------------------------------------
# 2. Existing Soft-Decision Standards Suite Tests (`bobcat::soft_decision`)
# ----------------------------------------------------------------------------
if(BOBCAT_BUILD_SOFT_DECISION)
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
        if(TARGET bobcat_soft_decision_shared)
            target_link_libraries(test_c99_abi PRIVATE bobcat::soft_decision_shared)
        else()
            target_link_libraries(test_c99_abi PRIVATE bobcat::soft_decision)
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
        test_decoder_contracts
        test_companion_validation
        test_companion_bounds
    )
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${_cxx_test}.cpp")
            add_executable(${_cxx_test} "tests/${_cxx_test}.cpp")
            if(BOBCAT_TEST_CXX_FLAGS)
                target_compile_options(${_cxx_test} PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
            endif()
            target_include_directories(${_cxx_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
            target_link_libraries(${_cxx_test} PRIVATE bobcat::soft_decision Threads::Threads)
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
            target_include_directories(test_verify_${_verify_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
            target_link_libraries(test_verify_${_verify_test} PRIVATE bobcat::soft_decision Threads::Threads)
            add_test(NAME test_verify_${_verify_test} COMMAND test_verify_${_verify_test})
        endif()
    endforeach()

    foreach(_sd_mod IN ITEMS rs1b golay viterbi osd ldpc vara_hf wireless tpc qr_model2)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/tests.cmake")
            include("${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/tests.cmake")
        endif()
    endforeach()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/fuzz_bobcat_c_api.cpp")
        add_executable(test_fuzz_c_api "fuzz/fuzz_bobcat_c_api.cpp")
        if(BOBCAT_TEST_CXX_FLAGS)
            target_compile_options(test_fuzz_c_api PRIVATE ${BOBCAT_TEST_CXX_FLAGS})
        endif()
        target_include_directories(test_fuzz_c_api PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
        target_link_libraries(test_fuzz_c_api PRIVATE bobcat::soft_decision Threads::Threads)
        add_test(NAME test_fuzz_c_api COMMAND test_fuzz_c_api)
    endif()
endif()

set(_bobcat_pure_abi_tests
    test_fec_dogfood_regressions
    test_fec_trellis_order
    test_fec_c99_abi
    test_fec_6isa_parity
    test_fec_cxx20_alloc
    test_fec_domain_linearity
    test_fec_contracts_security
    test_fec_wrap_alloc
    test_fec_short_and_osd_decoders
    test_c99_abi
    test_coexistence_c99
    test_coexistence_c99_static
    test_coexistence_cxx20
    test_coexistence_cxx20_static
)
get_property(_bobcat_all_tests DIRECTORY PROPERTY TESTS)
foreach(_test IN LISTS _bobcat_all_tests)
    if(TARGET ${_test} AND NOT _test IN_LIST _bobcat_pure_abi_tests)
        target_compile_definitions(${_test} PRIVATE BOBCAT_HAS_TU_TARGET_FLAGS=1 ${BOBCAT_SD_DISPATCH_DEFS})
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
