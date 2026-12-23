cmake_minimum_required(VERSION 3.22)

project(bobcat
    VERSION 2.0.0
    LANGUAGES C CXX
)

set(_bobcat_native_default ON)
if(EMSCRIPTEN OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(wasm32|wasm)")
    set(_bobcat_native_default OFF)
endif()
option(BOBCAT_BUILD_SHARED "Build shared library libbobcat.so with BOBCAT_2.0 version script" ${_bobcat_native_default})
option(BOBCAT_BUILD_TESTS "Build C99 ABI & C++20 unit/differential/null test suite" ${_bobcat_native_default})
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

set(BOBCAT_CORE_SOURCES
    src/core/api.cpp
    src/core/dispatch.cpp
    src/core/commit.cpp
    src/core/plan.cpp
    src/verify/api.cpp
    src/verify/posterior.cpp
    src/verify/calibration.cpp
    src/kernels/bobcat_kernels_scalar.cpp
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
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${_mod}/api.cpp")
        list(APPEND BOBCAT_CORE_SOURCES "src/${_mod}/api.cpp")
    else()
        list(APPEND BOBCAT_CORE_SOURCES "src/core/deferred/${_mod}.cpp")
    endif()
endforeach()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rs1b/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/rs1b/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/golay/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/golay/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/viterbi/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/viterbi/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/osd/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/osd/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ldpc/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/ldpc/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vara_hf/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/vara_hf/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/wireless/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/wireless/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/tpc/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/tpc/sources.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/qr_model2/sources.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/qr_model2/sources.cmake")
endif()

add_library(bobcat_core_obj OBJECT ${BOBCAT_CORE_SOURCES})
target_include_directories(bobcat_core_obj PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(bobcat_core_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(bobcat_core_obj PRIVATE BOBCAT_BUILDING BOBCAT_HAS_TU_TARGET_FLAGS=1 $<$<BOOL:${WIN32}>:BOBCAT_STATIC>)
if(BOBCAT_TEST_HOOKS)
    target_compile_definitions(bobcat_core_obj PRIVATE BOBCAT_ENABLE_TEST_HOOKS=1)
endif()
target_compile_options(bobcat_core_obj PRIVATE ${BOBCAT_COMMON_CXX_FLAGS} ${BOBCAT_BASELINE_ISA_FLAGS})

set(BOBCAT_OBJ_TARGETS $<TARGET_OBJECTS:bobcat_core_obj>)
set(BOBCAT_DISPATCH_DEFS "")

if(BOBCAT_IS_X86_64)
    bobcat_add_simd_tu(bobcat_k_ssse3
        src/kernels/bobcat_kernels_ssse3.cpp BOBCAT_HAS_KERNEL_SSSE3
        -march=x86-64 -mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_simd_tu(bobcat_k_avx2
        src/kernels/bobcat_kernels_avx2.cpp BOBCAT_HAS_KERNEL_AVX2
        -march=x86-64 -mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_simd_tu(bobcat_k_avx2_gfni
        src/kernels/bobcat_kernels_avx2_gfni.cpp BOBCAT_HAS_KERNEL_AVX2_GFNI
        -march=x86-64 -mavx2 -mgfni -mno-avx512f -mno-fma -mno-f16c
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_simd_tu(bobcat_k_avx512
        src/kernels/bobcat_kernels_avx512.cpp BOBCAT_HAS_KERNEL_AVX512
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mno-gfni
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_simd_tu(bobcat_k_avx512_gfni
        src/kernels/bobcat_kernels_avx512_gfni.cpp BOBCAT_HAS_KERNEL_AVX512_GFNI
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mgfni
        ${BOBCAT_X86_TAIL_DISABLES})
elseif(BOBCAT_IS_ARM64)
    bobcat_add_simd_tu(bobcat_k_neon_v80
        src/kernels/bobcat_kernels_neon_v80.cpp BOBCAT_HAS_KERNEL_NEON_V80
        ${BOBCAT_NEON_V80_FLAGS})

    bobcat_add_simd_tu(bobcat_k_neon_dotprod
        src/kernels/bobcat_kernels_neon_dotprod.cpp BOBCAT_HAS_KERNEL_NEON_DOTPROD
        ${BOBCAT_NEON_DOTPROD_FLAGS})

    bobcat_add_simd_tu(bobcat_k_neon_sha3
        src/kernels/bobcat_kernels_neon_sha3.cpp BOBCAT_HAS_KERNEL_NEON_SHA3
        ${BOBCAT_NEON_SHA3_FLAGS})
elseif(BOBCAT_USE_WASM_SIMD128)
    bobcat_add_wasm_tu(bobcat_k_wasm_simd128
        src/kernels/bobcat_kernels_wasm_simd128 BOBCAT_HAS_KERNEL_WASM_SIMD128)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rs1b/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/rs1b/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/golay/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/golay/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/viterbi/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/viterbi/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/osd/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/osd/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ldpc/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/ldpc/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vara_hf/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/vara_hf/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/wireless/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/wireless/simd.cmake")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/tpc/simd.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/tpc/simd.cmake")
endif()

if(BOBCAT_DISPATCH_DEFS)
    target_compile_definitions(bobcat_core_obj PRIVATE ${BOBCAT_DISPATCH_DEFS})
endif()

set(BOBCAT_PAGE_LINK_OPTS "")
if(NOT APPLE AND NOT WIN32 AND NOT MSVC)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND BOBCAT_IS_ARM64)
        set(BOBCAT_PAGE_LINK_OPTS "-Wl,-z,max-page-size=65536")
    elseif(ANDROID OR BOBCAT_ANDROID_16K_PAGES)
        set(BOBCAT_PAGE_LINK_OPTS "-Wl,-z,max-page-size=16384")
    endif()
endif()

add_library(bobcat STATIC ${BOBCAT_OBJ_TARGETS})
add_library(bobcat::bobcat ALIAS bobcat)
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
    set(BOBCAT_SHARED_EXTRA_SRCS "")
    if(WIN32)
        file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/abi/exports.txt" _bobcat_win_exports)
        set(_bobcat_def_content "LIBRARY bobcat\nEXPORTS\n")
        foreach(_sym IN LISTS _bobcat_win_exports)
            string(STRIP "${_sym}" _sym_clean)
            if(NOT "${_sym_clean}" STREQUAL "")
                string(APPEND _bobcat_def_content "    ${_sym_clean}\n")
            endif()
        endforeach()
        set(BOBCAT_WIN_DEF "${CMAKE_CURRENT_BINARY_DIR}/bobcat.def")
        file(WRITE "${BOBCAT_WIN_DEF}" "${_bobcat_def_content}")
        list(APPEND BOBCAT_SHARED_EXTRA_SRCS "${BOBCAT_WIN_DEF}")
    endif()
    add_library(bobcat_shared SHARED ${BOBCAT_OBJ_TARGETS} ${BOBCAT_SHARED_EXTRA_SRCS})
    if(BOBCAT_PAGE_LINK_OPTS)
        target_link_options(bobcat_shared PRIVATE ${BOBCAT_PAGE_LINK_OPTS})
    endif()
    add_library(bobcat::bobcat_shared ALIAS bobcat_shared)
    set_target_properties(bobcat_shared PROPERTIES
        OUTPUT_NAME bobcat
        LINKER_LANGUAGE CXX
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
    )
    if(NOT ANDROID)
        set_target_properties(bobcat_shared PROPERTIES
            VERSION ${PROJECT_VERSION}
            SOVERSION ${PROJECT_VERSION_MAJOR}
        )
    endif()
    target_include_directories(bobcat_shared PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    if(WIN32)
        target_compile_definitions(bobcat_shared INTERFACE BOBCAT_DLL)
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT BOBCAT_IS_CLANG_CL)
        target_link_options(bobcat_shared PRIVATE -fno-lto)
    endif()
    if(APPLE)
        set(BOBCAT_MACHO_EXPORT_LIST "${CMAKE_CURRENT_SOURCE_DIR}/src/bobcat.exports")
        target_link_options(bobcat_shared PRIVATE "LINKER:-exported_symbols_list,${BOBCAT_MACHO_EXPORT_LIST}")
        set_property(TARGET bobcat_shared APPEND PROPERTY LINK_DEPENDS "${BOBCAT_MACHO_EXPORT_LIST}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
        include(CheckLinkerFlag)
        if(ANDROID)
            set(_bobcat_elf_page_size 16384)
        elseif(BOBCAT_IS_ARM64)
            # 64 KiB (0x10000) is an exact multiple of 4 KiB (Pi 3/4), 16 KiB
            # (Pi 5 kernel_2712), AND 64 KiB (Grace/RHEL 64K kernels).
            set(_bobcat_elf_page_size 65536)
        else()
            set(_bobcat_elf_page_size 16384)
        endif()
        check_linker_flag(CXX "LINKER:-z,max-page-size=${_bobcat_elf_page_size}" BOBCAT_LINKER_HAS_PAGE_ALIGN)
        if(BOBCAT_LINKER_HAS_PAGE_ALIGN)
            target_link_options(bobcat_shared PRIVATE "LINKER:-z,max-page-size=${_bobcat_elf_page_size}")
        elseif(ANDROID)
            message(FATAL_ERROR "The Android shared library requires 16 KiB ELF page alignment")
        endif()
        set(BOBCAT_VERSION_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/src/bobcat.map")
        target_link_options(bobcat_shared PRIVATE
            "LINKER:--version-script=${BOBCAT_VERSION_SCRIPT}"
            "LINKER:--no-undefined-version"
        )
        if(NOT "${CMAKE_CXX_FLAGS} ${CMAKE_SHARED_LINKER_FLAGS}" MATCHES "fsanitize")
            target_link_options(bobcat_shared PRIVATE "LINKER:-z,defs")
        endif()
        set_property(TARGET bobcat_shared APPEND PROPERTY LINK_DEPENDS "${BOBCAT_VERSION_SCRIPT}")
    endif()
endif()

install(DIRECTORY include/bobcat DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
set(BOBCAT_INSTALL_TARGETS bobcat)
if(TARGET bobcat_shared)
    list(APPEND BOBCAT_INSTALL_TARGETS bobcat_shared)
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
    set(BOBCAT_PC_LIBS_PRIVATE "")
    set(BOBCAT_PC_CFLAGS "")
else()
    set(BOBCAT_PC_LIBS "-lbobcat_static")
    set(BOBCAT_PC_LIBS_PRIVATE "")
    set(BOBCAT_PC_CFLAGS "-DBOBCAT_STATIC ")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/bobcat.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/bobcat.pc"
    @ONLY
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/BobcatConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/bobcat"
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/bobcat.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)

if(BOBCAT_BUILD_TESTS)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/BobcatTests.cmake")
endif()

if(BOBCAT_BUILD_BENCH AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench/CMakeLists.txt")
    add_subdirectory(bench)
endif()

if(BOBCAT_BUILD_FUZZERS)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/BobcatFuzz.cmake")
endif()

if(BOBCAT_BUILD_CALIBRATION_RUNNER)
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
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(calibrate_cells_runner PRIVATE
        BOBCAT_RUNNER_TABLE_PATH="${BOBCAT_RUNNER_TABLE_INC}"
    )
    target_link_libraries(calibrate_cells_runner PRIVATE bobcat Threads::Threads)
    if(BOBCAT_PAGE_LINK_OPTS)
        target_link_options(calibrate_cells_runner PRIVATE ${BOBCAT_PAGE_LINK_OPTS})
    endif()
endif()
