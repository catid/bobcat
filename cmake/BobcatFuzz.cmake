# Isolated Clang libFuzzer targets (zero instrumentation on production libraries)
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "BOBCAT_BUILD_FUZZERS=ON requires Clang (-fsanitize=fuzzer).")
endif()

add_library(bobcat_fuzz_core_obj OBJECT ${BOBCAT_SD_CORE_SOURCES})
target_include_directories(bobcat_fuzz_core_obj PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision"
)
target_compile_definitions(bobcat_fuzz_core_obj PRIVATE BOBCAT_BUILDING BOBCAT_STATIC ${BOBCAT_SD_DISPATCH_DEFS})
target_compile_options(bobcat_fuzz_core_obj PRIVATE
    ${BOBCAT_COMMON_CXX_FLAGS}
    ${BOBCAT_BASELINE_ISA_FLAGS}
    -fsanitize=fuzzer-no-link
)

set(BOBCAT_FUZZ_OBJ_TARGETS $<TARGET_OBJECTS:bobcat_fuzz_core_obj>)

foreach(_spec IN LISTS BOBCAT_SD_SIMD_TU_SPECS)
    string(REPLACE "|" ";" _parts "${_spec}")
    list(GET _parts 0 _orig_name)
    list(GET _parts 1 _src_rel)
    list(SUBLIST _parts 2 -1 _isa_flags)
    set(_fz_name "${_orig_name}_fuzz")
    add_library(${_fz_name} OBJECT "${_src_rel}")
    target_include_directories(${_fz_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision"
    )
    target_compile_definitions(${_fz_name} PRIVATE BOBCAT_BUILDING BOBCAT_STATIC)
    target_compile_options(${_fz_name} PRIVATE
        ${BOBCAT_COMMON_CXX_FLAGS}
        ${_isa_flags}
        -fsanitize=fuzzer-no-link
    )
    list(APPEND BOBCAT_FUZZ_OBJ_TARGETS $<TARGET_OBJECTS:${_fz_name}>)
endforeach()

add_executable(fuzz_bobcat_c_api
    fuzz/fuzz_bobcat_c_api.cpp
    ${BOBCAT_FUZZ_OBJ_TARGETS}
)
target_include_directories(fuzz_bobcat_c_api PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision"
)
target_compile_definitions(fuzz_bobcat_c_api PRIVATE BOBCAT_STATIC BOBCAT_LIBFUZZER_MAIN=1)
target_compile_options(fuzz_bobcat_c_api PRIVATE
    -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti -fno-lto
    $<$<BOOL:${BOBCAT_WARNINGS_AS_ERRORS}>:-Werror>
    -fsanitize=fuzzer
)
target_link_options(fuzz_bobcat_c_api PRIVATE -fsanitize=fuzzer -fno-lto)

enable_testing()
add_test(
    NAME fuzz_bobcat_c_api_smoke
    COMMAND fuzz_bobcat_c_api -runs=512 -max_len=128
)
