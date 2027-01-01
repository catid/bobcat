cmake_minimum_required(VERSION 3.22)

project(bobcat
    VERSION 2.0.0
    LANGUAGES C CXX
)

set(_bobcat_native_default ON)
if(EMSCRIPTEN OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(wasm32|wasm)")
    set(_bobcat_native_default OFF)
endif()
# A profile is a contiguous prefix of the same wire, with no holes.
set(BOBCAT_MAX_BLOCK "65536" CACHE STRING "Maximum FEC frame in bits (AirGap 256, Caracal 2048, Full 65536)")
set_property(CACHE BOBCAT_MAX_BLOCK PROPERTY STRINGS 256 2048 65536)
if(NOT BOBCAT_MAX_BLOCK MATCHES "^(256|2048|65536)$")
    message(FATAL_ERROR "BOBCAT_MAX_BLOCK must be 256, 2048 or 65536")
endif()
add_compile_definitions(BOBCAT_MAX_BLOCK=${BOBCAT_MAX_BLOCK})

option(BOBCAT_BUILD_SHARED "Build shared libraries libbobcat and libbobcat_soft_decision with BOBCAT_2.0 version scripts" ${_bobcat_native_default})
option(BOBCAT_BUILD_SOFT_DECISION "Build libbobcat_soft_decision standards codec suite" ON)
option(BOBCAT_BUILD_TESTS "Build C99 ABI & C++20 unit/differential/null/coexistence test suite" ${_bobcat_native_default})
option(BOBCAT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(BOBCAT_BUILD_BENCH "Build pinned benchmark adapters" OFF)
option(BOBCAT_ENABLE_PGO "Enable Profile-Guided Optimization (OFF by default per AGENTS.md)" OFF)
option(BOBCAT_TEST_HOOKS "Enable internal fault-injection test hooks (OFF in production)" OFF)
option(BOBCAT_BUILD_FUZZERS "Build isolated Clang libFuzzer targets (OFF in production)" OFF)
option(BOBCAT_BUILD_CALIBRATION_RUNNER "Build holdout cell calibration runner" OFF)
if(ANDROID)
    set(_bobcat_default_16k_pages ON)
else()
    set(_bobcat_default_16k_pages OFF)
endif()
option(BOBCAT_ANDROID_16K_PAGES "Align ELF LOAD segments to 16 KiB pages for Android 15+" ${_bobcat_default_16k_pages})

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT (EMSCRIPTEN OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(wasm32|wasm)"))
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
set(CMAKE_UNITY_BUILD OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/BobcatISA.cmake")

set(BOBCAT_PAGE_LINK_OPTS "")
if(NOT APPLE AND NOT WIN32 AND NOT MSVC)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND BOBCAT_IS_ARM64)
        set(BOBCAT_PAGE_LINK_OPTS "-Wl,-z,max-page-size=65536")
    elseif(ANDROID OR BOBCAT_ANDROID_16K_PAGES)
        set(BOBCAT_PAGE_LINK_OPTS "-Wl,-z,max-page-size=16384")
    endif()
endif()

# Helper function to configure shared-library visibility, ELF page alignment, and version script
function(bobcat_configure_shared_target _target _output_name _win_exports_file _macho_exports_file _elf_map_file)
    if(BOBCAT_PAGE_LINK_OPTS)
        target_link_options(${_target} PRIVATE ${BOBCAT_PAGE_LINK_OPTS})
    endif()
    set_target_properties(${_target} PROPERTIES
        OUTPUT_NAME ${_output_name}
        LINKER_LANGUAGE CXX
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
    )
    set_target_properties(${_target} PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
    target_include_directories(${_target} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    if(WIN32)
        target_compile_definitions(${_target} INTERFACE BOBCAT_DLL)
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT BOBCAT_IS_CLANG_CL)
        target_link_options(${_target} PRIVATE -fno-lto)
    endif()
    if(APPLE)
        target_link_options(${_target} PRIVATE "LINKER:-exported_symbols_list,${_macho_exports_file}")
        set_property(TARGET ${_target} APPEND PROPERTY LINK_DEPENDS "${_macho_exports_file}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
        include(CheckLinkerFlag)
        if(ANDROID)
            set(_bobcat_elf_page_size 16384)
        elseif(BOBCAT_IS_ARM64)
            # 64 KiB (0x10000) is an exact multiple of 4 KiB, 16 KiB, and 64 KiB kernels.
            set(_bobcat_elf_page_size 65536)
        else()
            set(_bobcat_elf_page_size 16384)
        endif()
        check_linker_flag(CXX "LINKER:-z,max-page-size=${_bobcat_elf_page_size}" BOBCAT_LINKER_HAS_PAGE_ALIGN)
        if(BOBCAT_LINKER_HAS_PAGE_ALIGN)
            target_link_options(${_target} PRIVATE "LINKER:-z,max-page-size=${_bobcat_elf_page_size}")
        elseif(ANDROID)
            message(FATAL_ERROR "The Android shared library requires 16 KiB ELF page alignment")
        endif()
        target_link_options(${_target} PRIVATE
            "LINKER:--version-script=${_elf_map_file}"
            "LINKER:--no-undefined-version"
        )
        if(NOT "${CMAKE_CXX_FLAGS} ${CMAKE_SHARED_LINKER_FLAGS}" MATCHES "fsanitize")
            target_link_options(${_target} PRIVATE "LINKER:-z,defs")
        endif()
        set_property(TARGET ${_target} APPEND PROPERTY LINK_DEPENDS "${_elf_map_file}")
    endif()
endfunction()

# ============================================================================
# 1. Primary Arbitrary-(n, k) Bit-FEC Library (`libbobcat`, `bobcat::bobcat`)
# ============================================================================
include("${CMAKE_CURRENT_SOURCE_DIR}/src/fec/sources.cmake")

add_library(bobcat_fec_core_obj OBJECT ${BOBCAT_FEC_CORE_SOURCES})
target_include_directories(bobcat_fec_core_obj PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(bobcat_fec_core_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/fec")
target_compile_definitions(bobcat_fec_core_obj PRIVATE BOBCAT_BUILDING BOBCAT_HAS_FEC_SCALAR=1 BOBCAT_HAS_TU_TARGET_FLAGS=1 $<$<BOOL:${WIN32}>:BOBCAT_STATIC>)
if(BOBCAT_TEST_HOOKS)
    target_compile_definitions(bobcat_fec_core_obj PRIVATE BOBCAT_ENABLE_TEST_HOOKS=1)
endif()
target_compile_options(bobcat_fec_core_obj PRIVATE ${BOBCAT_COMMON_CXX_FLAGS} ${BOBCAT_BASELINE_ISA_FLAGS})
if(NOT MSVC)
    target_compile_options(bobcat_fec_core_obj PRIVATE -UNDEBUG -fno-strict-aliasing -fno-tree-vectorize -fno-tree-slp-vectorize)
endif()

set(BOBCAT_FEC_OBJ_TARGETS $<TARGET_OBJECTS:bobcat_fec_core_obj>)
set(BOBCAT_FEC_DISPATCH_DEFS "")

include("${CMAKE_CURRENT_SOURCE_DIR}/src/fec/simd.cmake")

# Share the GCC Release settings with the bundled Rust build. Keep the
# public API, AVX-512 and NEON kernels at the default -O3 settings.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND (BOBCAT_IS_X86_64 OR BOBCAT_IS_ARM64))
    foreach(_flag IN LISTS BOBCAT_FEC_SCALAR_FLAGS)
        set_property(SOURCE src/fec/bobcat_fec_scalar.cpp APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:${_flag}>")
    endforeach()
    if(BOBCAT_IS_X86_64)
        foreach(_flag IN LISTS BOBCAT_FEC_NARROW_FLAGS)
            set_property(SOURCE src/fec/bobcat_fec_ssse3.cpp src/fec/bobcat_fec_avx2.cpp
                APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:${_flag}>")
        endforeach()
    endif()
endif()

if(BOBCAT_FEC_DISPATCH_DEFS)
    target_compile_definitions(bobcat_fec_core_obj PRIVATE ${BOBCAT_FEC_DISPATCH_DEFS})
endif()

add_library(bobcat STATIC ${BOBCAT_FEC_OBJ_TARGETS})
add_library(bobcat::bobcat ALIAS bobcat)
add_library(bobcat::bobcat_fec ALIAS bobcat)
set_target_properties(bobcat PROPERTIES
    OUTPUT_NAME bobcat_static
    LINKER_LANGUAGE CXX
)
target_include_directories(bobcat PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_definitions(bobcat PUBLIC BOBCAT_STATIC)

if(BOBCAT_BUILD_SHARED)
    set(BOBCAT_FEC_SHARED_EXTRA_SRCS "")
    if(WIN32)
        file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/abi/exports.txt" _bobcat_win_exports)
        # Let the linker derive the import name from the actual DLL filename.
        set(_bobcat_def_content "EXPORTS\n")
        foreach(_sym IN LISTS _bobcat_win_exports)
            string(STRIP "${_sym}" _sym_clean)
            if(NOT "${_sym_clean}" STREQUAL "")
                string(APPEND _bobcat_def_content "    ${_sym_clean}\n")
            endif()
        endforeach()
        set(BOBCAT_WIN_DEF "${CMAKE_CURRENT_BINARY_DIR}/bobcat.def")
        file(WRITE "${BOBCAT_WIN_DEF}" "${_bobcat_def_content}")
        list(APPEND BOBCAT_FEC_SHARED_EXTRA_SRCS "${BOBCAT_WIN_DEF}")
    endif()
    add_library(bobcat_shared SHARED ${BOBCAT_FEC_OBJ_TARGETS} ${BOBCAT_FEC_SHARED_EXTRA_SRCS})
    add_library(bobcat::bobcat_shared ALIAS bobcat_shared)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # The codec has no static constructors or termination handlers.
        target_link_options(bobcat_shared PRIVATE -nostartfiles)
    endif()
    bobcat_configure_shared_target(
        bobcat_shared
        bobcat
        "${CMAKE_CURRENT_SOURCE_DIR}/abi/exports.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fec/bobcat.exports"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fec/bobcat.map"
    )
endif()

# ============================================================================
# 2. Soft-Decision Standards Library (`libbobcat_soft_decision`, `bobcat::soft_decision`)
# ============================================================================
if(BOBCAT_BUILD_SOFT_DECISION)
    set(BOBCAT_SD_CORE_SOURCES
        src/soft_decision/core/api.cpp
        src/soft_decision/core/dispatch.cpp
        src/soft_decision/core/commit.cpp
        src/soft_decision/core/plan.cpp
        src/soft_decision/verify/api.cpp
        src/soft_decision/verify/posterior.cpp
        src/soft_decision/verify/calibration.cpp
        src/soft_decision/kernels/bobcat_kernels_scalar.cpp
    )

    foreach(_mod IN ITEMS
        rs1b
        golay_short
        viterbi_wava
        mlse
        osd
        ldpc_hf
        vara_hf
        adsb
        ble
        rfid
        tpc
        qr_model2
    )
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_mod}/api.cpp")
            list(APPEND BOBCAT_SD_CORE_SOURCES "src/soft_decision/${_mod}/api.cpp")
        else()
            list(APPEND BOBCAT_SD_CORE_SOURCES "src/soft_decision/core/deferred/${_mod}.cpp")
        endif()
    endforeach()

    foreach(_sd_mod IN ITEMS rs1b golay viterbi osd ldpc vara_hf wireless tpc qr_model2)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/sources.cmake")
            include("${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/sources.cmake")
        endif()
    endforeach()

    add_library(bobcat_sd_core_obj OBJECT ${BOBCAT_SD_CORE_SOURCES})
    target_include_directories(bobcat_sd_core_obj PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_include_directories(bobcat_sd_core_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision")
    target_compile_definitions(bobcat_sd_core_obj PRIVATE BOBCAT_BUILDING BOBCAT_HAS_TU_TARGET_FLAGS=1 $<$<BOOL:${WIN32}>:BOBCAT_STATIC>)
    if(BOBCAT_TEST_HOOKS)
        target_compile_definitions(bobcat_sd_core_obj PRIVATE BOBCAT_ENABLE_TEST_HOOKS=1)
    endif()
    target_compile_options(bobcat_sd_core_obj PRIVATE ${BOBCAT_COMMON_CXX_FLAGS} ${BOBCAT_BASELINE_ISA_FLAGS})

    set(BOBCAT_SD_OBJ_TARGETS $<TARGET_OBJECTS:bobcat_sd_core_obj>)
    set(BOBCAT_SD_DISPATCH_DEFS "")

    if(BOBCAT_IS_X86_64)
        bobcat_add_sd_simd_tu(bobcat_k_ssse3
            src/soft_decision/kernels/bobcat_kernels_ssse3.cpp BOBCAT_HAS_KERNEL_SSSE3
            -march=x86-64 -mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni
            ${BOBCAT_X86_TAIL_DISABLES})

        bobcat_add_sd_simd_tu(bobcat_k_avx2
            src/soft_decision/kernels/bobcat_kernels_avx2.cpp BOBCAT_HAS_KERNEL_AVX2
            -march=x86-64 -mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
            ${BOBCAT_X86_TAIL_DISABLES})

        bobcat_add_sd_simd_tu(bobcat_k_avx2_gfni
            src/soft_decision/kernels/bobcat_kernels_avx2_gfni.cpp BOBCAT_HAS_KERNEL_AVX2_GFNI
            -march=x86-64 -mavx2 -mgfni -mno-avx512f -mno-fma -mno-f16c
            ${BOBCAT_X86_TAIL_DISABLES})

        bobcat_add_sd_simd_tu(bobcat_k_avx512
            src/soft_decision/kernels/bobcat_kernels_avx512.cpp BOBCAT_HAS_KERNEL_AVX512
            -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mno-gfni
            ${BOBCAT_X86_TAIL_DISABLES})

        bobcat_add_sd_simd_tu(bobcat_k_avx512_gfni
            src/soft_decision/kernels/bobcat_kernels_avx512_gfni.cpp BOBCAT_HAS_KERNEL_AVX512_GFNI
            -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mgfni
            ${BOBCAT_X86_TAIL_DISABLES})
    elseif(BOBCAT_IS_ARM64)
        bobcat_add_sd_simd_tu(bobcat_k_neon_v80
            src/soft_decision/kernels/bobcat_kernels_neon_v80.cpp BOBCAT_HAS_KERNEL_NEON_V80
            ${BOBCAT_NEON_V80_FLAGS})

        bobcat_add_sd_simd_tu(bobcat_k_neon_dotprod
            src/soft_decision/kernels/bobcat_kernels_neon_dotprod.cpp BOBCAT_HAS_KERNEL_NEON_DOTPROD
            ${BOBCAT_NEON_DOTPROD_FLAGS})

        bobcat_add_sd_simd_tu(bobcat_k_neon_sha3
            src/soft_decision/kernels/bobcat_kernels_neon_sha3.cpp BOBCAT_HAS_KERNEL_NEON_SHA3
            ${BOBCAT_NEON_SHA3_FLAGS})
    elseif(BOBCAT_USE_WASM_SIMD128)
        bobcat_add_sd_wasm_tu(bobcat_k_wasm_simd128
            src/soft_decision/kernels/bobcat_kernels_wasm_simd128 BOBCAT_HAS_KERNEL_WASM_SIMD128)
    endif()

    foreach(_sd_mod IN ITEMS rs1b golay viterbi osd ldpc vara_hf wireless tpc)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/simd.cmake")
            include("${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/${_sd_mod}/simd.cmake")
        endif()
    endforeach()

    if(BOBCAT_SD_DISPATCH_DEFS)
        target_compile_definitions(bobcat_sd_core_obj PRIVATE ${BOBCAT_SD_DISPATCH_DEFS})
    endif()

    add_library(bobcat_soft_decision STATIC ${BOBCAT_SD_OBJ_TARGETS})
    add_library(bobcat::soft_decision ALIAS bobcat_soft_decision)
    set_target_properties(bobcat_soft_decision PROPERTIES
        OUTPUT_NAME bobcat_soft_decision_static
        LINKER_LANGUAGE CXX
    )
    target_include_directories(bobcat_soft_decision PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_compile_definitions(bobcat_soft_decision PUBLIC BOBCAT_STATIC)

    if(BOBCAT_BUILD_SHARED)
        set(BOBCAT_SD_SHARED_EXTRA_SRCS "")
        if(WIN32)
            file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/abi/soft_decision_exports.txt" _bobcat_sd_win_exports)
            set(_bobcat_sd_def_content "EXPORTS\n")
            foreach(_sym IN LISTS _bobcat_sd_win_exports)
                string(STRIP "${_sym}" _sym_clean)
                if(NOT "${_sym_clean}" STREQUAL "")
                    string(APPEND _bobcat_sd_def_content "    ${_sym_clean}\n")
                endif()
            endforeach()
            set(BOBCAT_SD_WIN_DEF "${CMAKE_CURRENT_BINARY_DIR}/bobcat_soft_decision.def")
            file(WRITE "${BOBCAT_SD_WIN_DEF}" "${_bobcat_sd_def_content}")
            list(APPEND BOBCAT_SD_SHARED_EXTRA_SRCS "${BOBCAT_SD_WIN_DEF}")
        endif()
        add_library(bobcat_soft_decision_shared SHARED ${BOBCAT_SD_OBJ_TARGETS} ${BOBCAT_SD_SHARED_EXTRA_SRCS})
        add_library(bobcat::soft_decision_shared ALIAS bobcat_soft_decision_shared)
        bobcat_configure_shared_target(
            bobcat_soft_decision_shared
            bobcat_soft_decision
            "${CMAKE_CURRENT_SOURCE_DIR}/abi/soft_decision_exports.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/bobcat_soft_decision.exports"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision/bobcat_soft_decision.map"
        )
    endif()
endif()

# ============================================================================
# 3. Install, CMake Package Config & pkg-config
# ============================================================================
install(FILES include/bobcat/common.h include/bobcat/bobcat.h include/bobcat/bobcat.hpp
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/bobcat")
if(BOBCAT_BUILD_SOFT_DECISION)
    install(FILES include/bobcat/soft_decision.h include/bobcat/soft_decision.hpp
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/bobcat")
endif()
set(BOBCAT_INSTALL_TARGETS bobcat)
if(TARGET bobcat_shared)
    list(APPEND BOBCAT_INSTALL_TARGETS bobcat_shared)
endif()
if(TARGET bobcat_soft_decision)
    list(APPEND BOBCAT_INSTALL_TARGETS bobcat_soft_decision)
endif()
if(TARGET bobcat_soft_decision_shared)
    list(APPEND BOBCAT_INSTALL_TARGETS bobcat_soft_decision_shared)
endif()

install(TARGETS ${BOBCAT_INSTALL_TARGETS}
    EXPORT BobcatTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(EXPORT BobcatTargets
    FILE BobcatTargets.cmake
    NAMESPACE bobcat::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/bobcat"
)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BobcatConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/bobcat"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    cmake_path(NORMAL_PATH CMAKE_INSTALL_PREFIX OUTPUT_VARIABLE _bobcat_norm_prefix)
    cmake_path(NORMAL_PATH CMAKE_INSTALL_LIBDIR OUTPUT_VARIABLE _bobcat_norm_libdir)
    cmake_path(IS_PREFIX _bobcat_norm_prefix "${_bobcat_norm_libdir}" _bobcat_lib_in_prefix)
    if(_bobcat_lib_in_prefix)
        file(RELATIVE_PATH _bobcat_pc_prefix_rel "${_bobcat_norm_libdir}/pkgconfig" "${_bobcat_norm_prefix}")
        set(BOBCAT_PC_PREFIX "\${pcfiledir}/${_bobcat_pc_prefix_rel}")
        file(RELATIVE_PATH _bobcat_pc_lib_rel "${_bobcat_norm_prefix}" "${_bobcat_norm_libdir}")
        set(BOBCAT_PC_LIBDIR "\${prefix}/${_bobcat_pc_lib_rel}")
    else()
        set(BOBCAT_PC_PREFIX "${_bobcat_norm_prefix}")
        set(BOBCAT_PC_LIBDIR "${_bobcat_norm_libdir}")
    endif()
else()
    file(RELATIVE_PATH _bobcat_pc_prefix_rel "/_bobcat_root/${CMAKE_INSTALL_LIBDIR}/pkgconfig" "/_bobcat_root")
    set(BOBCAT_PC_PREFIX "\${pcfiledir}/${_bobcat_pc_prefix_rel}")
    set(BOBCAT_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
endif()
if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    cmake_path(NORMAL_PATH CMAKE_INSTALL_PREFIX OUTPUT_VARIABLE _bobcat_norm_prefix_inc)
    cmake_path(NORMAL_PATH CMAKE_INSTALL_INCLUDEDIR OUTPUT_VARIABLE _bobcat_norm_incdir)
    cmake_path(IS_PREFIX _bobcat_norm_prefix_inc "${_bobcat_norm_incdir}" _bobcat_inc_in_prefix)
    if(_bobcat_inc_in_prefix)
        file(RELATIVE_PATH _bobcat_pc_inc_rel "${_bobcat_norm_prefix_inc}" "${_bobcat_norm_incdir}")
        set(BOBCAT_PC_INCLUDEDIR "\${prefix}/${_bobcat_pc_inc_rel}")
    else()
        set(BOBCAT_PC_INCLUDEDIR "${_bobcat_norm_incdir}")
    endif()
else()
    set(BOBCAT_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()
if(BOBCAT_BUILD_SHARED)
    set(BOBCAT_PC_LIBS "-lbobcat")
    set(BOBCAT_SD_PC_LIBS "-lbobcat_soft_decision")
    set(BOBCAT_PC_LIBS_PRIVATE "")
    set(BOBCAT_PC_CFLAGS "")
else()
    set(BOBCAT_PC_LIBS "-lbobcat_static")
    set(BOBCAT_SD_PC_LIBS "-lbobcat_soft_decision_static")
    set(BOBCAT_PC_LIBS_PRIVATE "")
    set(BOBCAT_PC_CFLAGS "-DBOBCAT_STATIC ")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/bobcat.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/bobcat.pc"
    @ONLY
)
if(BOBCAT_BUILD_SOFT_DECISION)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/bobcat_soft_decision.pc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/bobcat_soft_decision.pc"
        @ONLY
    )
endif()
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/bobcat"
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfig.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/bobcat"
    RENAME bobcatConfig.cmake
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/bobcat"
    RENAME bobcatConfigVersion.cmake
)
set(_bobcat_pc_files "${CMAKE_CURRENT_BINARY_DIR}/bobcat.pc")
if(BOBCAT_BUILD_SOFT_DECISION)
    list(APPEND _bobcat_pc_files "${CMAKE_CURRENT_BINARY_DIR}/bobcat_soft_decision.pc")
endif()
install(FILES ${_bobcat_pc_files}
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)

# ============================================================================
# 4. Tests, Benchmarks, Fuzzers & Calibration Runner
# ============================================================================
if(BOBCAT_BUILD_TESTS)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/BobcatTests.cmake")
endif()

if(BOBCAT_BUILD_BENCH AND BOBCAT_BUILD_SOFT_DECISION AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench/CMakeLists.txt")
    add_subdirectory(bench)
endif()

if(BOBCAT_BUILD_FUZZERS AND BOBCAT_BUILD_SOFT_DECISION)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/BobcatFuzz.cmake")
endif()

if(BOBCAT_BUILD_CALIBRATION_RUNNER AND BOBCAT_BUILD_SOFT_DECISION)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(BOBCAT_RUNNER_TABLE_INC "${CMAKE_CURRENT_BINARY_DIR}/runner_cells.inc")
    add_custom_command(
        OUTPUT "${BOBCAT_RUNNER_TABLE_INC}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_cells.py"
                --emit-runner-table "${BOBCAT_RUNNER_TABLE_INC}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_cells.py"
        VERBATIM
    )
    add_executable(calibrate_cells_runner
        tools/calibrate_cells_runner.cpp
        "${BOBCAT_RUNNER_TABLE_INC}"
    )
    target_include_directories(calibrate_cells_runner PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision"
    )
    target_compile_definitions(calibrate_cells_runner PRIVATE
        BOBCAT_RUNNER_TABLE_PATH="${BOBCAT_RUNNER_TABLE_INC}"
    )
    target_link_libraries(calibrate_cells_runner PRIVATE bobcat::soft_decision Threads::Threads)
    if(BOBCAT_PAGE_LINK_OPTS)
        target_link_options(calibrate_cells_runner PRIVATE ${BOBCAT_PAGE_LINK_OPTS})
    endif()
endif()

# The extension flags belong only to the leaf. Keep the capability probe in the caller.
option(BOBCAT_SVE2 "Build optional Linux AArch64 SVE2 kernels" OFF)
if(BOBCAT_SVE2 AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    add_library(bobcat_sve2 OBJECT src/bobcat_sve2.cpp)
    set_target_properties(bobcat_sve2 PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_options(bobcat_sve2 PRIVATE -march=armv8-a+sve2+sha3+sve2-aes+sve2-bitperm
        -msve-vector-bits=scalable -fstack-usage -fvisibility=hidden -fno-exceptions -fno-rtti -fno-lto)
    set_property(SOURCE
        src/fec/bobcat_fec_neon_v80.cpp
        APPEND PROPERTY COMPILE_DEFINITIONS BOBCAT_SVE2=1)
    target_sources(bobcat PRIVATE $<TARGET_OBJECTS:bobcat_sve2>)
    if(TARGET bobcat_shared)
        target_sources(bobcat_shared PRIVATE $<TARGET_OBJECTS:bobcat_sve2>)
    endif()
endif()

option(BOBCAT_ENABLE_COMPANION_MODULES "Build all optional CPU companions" OFF)
option(BOBCAT_ENABLE_BATCH "Build the 64-frame LDPC decoder" OFF)
option(BOBCAT_ENABLE_IR_HARQ "Build incremental redundancy support" OFF)

option(BOBCAT_ENABLE_CUDA "Build CUDA acceleration" OFF)
option(BOBCAT_ENABLE_KVRS "Build soft Reed-Solomon decoding" OFF)
if(BOBCAT_ENABLE_COMPANION_MODULES)
    set(BOBCAT_ENABLE_BATCH ON)
    set(BOBCAT_ENABLE_IR_HARQ ON)
    set(BOBCAT_ENABLE_KVRS ON)
endif()
if(BOBCAT_ENABLE_CUDA OR BOBCAT_ENABLE_KVRS OR BOBCAT_ENABLE_BATCH OR BOBCAT_ENABLE_IR_HARQ)
    add_subdirectory(companions)
endif()

if(BOBCAT_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING AND
   NOT IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}" AND NOT IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}" AND
   NOT IS_ABSOLUTE "${CMAKE_INSTALL_BINDIR}")
    set(_consumer_generator -G "${CMAKE_GENERATOR}")
    if(CMAKE_GENERATOR_PLATFORM)
        list(APPEND _consumer_generator -A "${CMAKE_GENERATOR_PLATFORM}")
    endif()
    if(CMAKE_GENERATOR_TOOLSET)
        list(APPEND _consumer_generator -T "${CMAKE_GENERATOR_TOOLSET}")
    endif()
    set(_consumer_configs ${CMAKE_CONFIGURATION_TYPES} ${CMAKE_BUILD_TYPE})
    foreach(_config IN LISTS _consumer_configs)
        string(TOUPPER "${_config}" _upper)
        foreach(_flag CMAKE_CXX_FLAGS CMAKE_EXE_LINKER_FLAGS)
            list(APPEND _consumer_generator "-D${_flag}_${_upper}=${${_flag}_${_upper}}")
        endforeach()
    endforeach()
    add_test(NAME test_package_metadata COMMAND "${CMAKE_COMMAND}" ${_consumer_generator}
        "-DCMAKE_BUILD_TYPE=$<CONFIG>" "-DCMAKE_TRY_COMPILE_CONFIGURATION=$<CONFIG>"
        -S "${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging"
        -B "${CMAKE_CURRENT_BINARY_DIR}/test_package_metadata"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DCMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
        "-DCMAKE_EXE_LINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
        "-Dbuild_dir=${CMAKE_CURRENT_BINARY_DIR}" "-Dconfig=$<CONFIG>"
        "-Dincdir=${CMAKE_INSTALL_INCLUDEDIR}" "-Dlibdir=${CMAKE_INSTALL_LIBDIR}"
        "-Dwith_sd=${BOBCAT_BUILD_SOFT_DECISION}" "-Dwith_batch=${BOBCAT_ENABLE_BATCH}"
        "-Dwith_ir_harq=${BOBCAT_ENABLE_IR_HARQ}" "-Dwith_kvrs=${BOBCAT_ENABLE_KVRS}"
        "-Delf_shared=$<AND:$<PLATFORM_ID:Linux>,$<BOOL:${BOBCAT_BUILD_SHARED}>>")
endif()
