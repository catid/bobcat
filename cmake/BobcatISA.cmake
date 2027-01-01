set(BOBCAT_COMMON_CXX_FLAGS "")
set(BOBCAT_BASELINE_ISA_FLAGS "")
set(BOBCAT_FEC_SIMD_TU_SPECS "")
set(BOBCAT_SD_SIMD_TU_SPECS "")

set(_bobcat_effective_proc "${CMAKE_SYSTEM_PROCESSOR}")
if(APPLE)
    if(CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES _bobcat_osx_arch_count)
        if(_bobcat_osx_arch_count EQUAL 1)
            set(_bobcat_effective_proc "${CMAKE_OSX_ARCHITECTURES}")
        elseif(_bobcat_osx_arch_count GREATER 1)
            set(_bobcat_effective_proc "multi_arch")
            message(WARNING "Bobcat: universal multi-arch build detected; building scalar only. Configure one architecture per build tree and combine with lipo.")
        endif()
    elseif(NOT _bobcat_effective_proc AND CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS|watchOS|visionOS)$")
        set(_bobcat_effective_proc "arm64")
    endif()
endif()
if(DEFINED CMAKE_SIZEOF_VOID_P AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    if(_bobcat_effective_proc MATCHES "^([Aa][Aa][Rr][Cc][Hh]64|[Aa][Rr][Mm]64|[Aa][Rr][Mm]64[Ee])$")
        set(_bobcat_effective_proc "armv7l")
    elseif(_bobcat_effective_proc MATCHES "^([Xx]86_64|[Aa][Mm][Dd]64)$")
        set(_bobcat_effective_proc "i686")
    endif()
endif()
string(TOLOWER "${_bobcat_effective_proc}" BOBCAT_PROC_LOWER)
if(NOT MSVC AND DEFINED CMAKE_SIZEOF_VOID_P AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   NOT BOBCAT_PROC_LOWER MATCHES "^(x86_64|amd64|aarch64|arm64|arm64e|multi_arch)$")
    include(CheckCXXSourceCompiles)
    function(bobcat_probe_target _var _cond)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        check_cxx_source_compiles("
#if !(${_cond})
#error target mismatch
#endif
int bobcat_target_probe(void) { return 0; }
" ${_var})
    endfunction()
    bobcat_probe_target(BOBCAT_TARGET_ARM64 "defined(__aarch64__) || defined(_M_ARM64)")
    if(BOBCAT_TARGET_ARM64)
        set(BOBCAT_PROC_LOWER "aarch64")
    else()
        bobcat_probe_target(BOBCAT_TARGET_X86_64 "defined(__x86_64__) || defined(_M_X64)")
        if(BOBCAT_TARGET_X86_64)
            set(BOBCAT_PROC_LOWER "x86_64")
        endif()
    endif()
endif()
set(BOBCAT_IS_X86_64 FALSE)
set(BOBCAT_IS_ARM64 FALSE)
set(BOBCAT_IS_WASM32 FALSE)
if((EMSCRIPTEN OR BOBCAT_PROC_LOWER MATCHES "^wasm") AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(BOBCAT_IS_WASM32 TRUE)
elseif(BOBCAT_PROC_LOWER MATCHES "^(x86_64|amd64)$" AND (NOT DEFINED CMAKE_SIZEOF_VOID_P OR CMAKE_SIZEOF_VOID_P EQUAL 8))
    set(BOBCAT_IS_X86_64 TRUE)
elseif(BOBCAT_PROC_LOWER MATCHES "^(aarch64|arm64|arm64e)$" AND (NOT DEFINED CMAKE_SIZEOF_VOID_P OR CMAKE_SIZEOF_VOID_P EQUAL 8))
    set(BOBCAT_IS_ARM64 TRUE)
    if(NOT APPLE)
        set(BOBCAT_ARM64_FLAGS -mno-outline-atomics)
    else()
        # Override AppleClang's CPU defaults on both core and SIMD objects.
        set(BOBCAT_ARM64_FLAGS -mcpu=generic)
    endif()
    set(BOBCAT_NEON_V80_FLAGS ${BOBCAT_ARM64_FLAGS} -march=armv8-a+simd+nocrypto)
    set(BOBCAT_NEON_PMULL_FLAGS ${BOBCAT_ARM64_FLAGS} -march=armv8-a+simd+crypto)
    set(BOBCAT_NEON_DOTPROD_FLAGS ${BOBCAT_ARM64_FLAGS} -march=armv8-a+simd+crypto+dotprod)
    set(BOBCAT_NEON_SHA3_FLAGS ${BOBCAT_ARM64_FLAGS} -march=armv8-a+simd+crypto+dotprod+sha3)
endif()

option(BOBCAT_WASM_SIMD128 "Build WebAssembly SIMD128 kernel TUs on wasm32" ON)
option(BOBCAT_WASM_RELAXED_SIMD "Enable opt-in WebAssembly Relaxed SIMD on SIMD128 kernel TUs" OFF)
set(BOBCAT_USE_WASM_SIMD128 FALSE)
if(BOBCAT_IS_WASM32)
    set(_bobcat_saw_no_simd128 FALSE)
    set(_bobcat_saw_allow_simd128 FALSE)
    if(CMAKE_CONFIGURATION_TYPES)
        foreach(_cfg IN LISTS CMAKE_CONFIGURATION_TYPES)
            string(TOUPPER "${_cfg}" _cfg_up)
            set(_cfg_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${_cfg_up}}")
            if(_cfg_flags MATCHES "(^| )-mno-simd128( |$)")
                set(_bobcat_saw_no_simd128 TRUE)
            else()
                set(_bobcat_saw_allow_simd128 TRUE)
            endif()
        endforeach()
        if(BOBCAT_WASM_SIMD128 AND _bobcat_saw_no_simd128 AND _bobcat_saw_allow_simd128)
            message(FATAL_ERROR "Bobcat: multi-config WASM build cannot mix -mno-simd128 and SIMD128 across configurations; set -DBOBCAT_WASM_SIMD128=OFF for scalar-only WASM.")
        endif()
    else()
        string(TOUPPER "${CMAKE_BUILD_TYPE}" _bobcat_cfg_upper)
        set(_bobcat_active_cxx_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${_bobcat_cfg_upper}}")
        if(_bobcat_active_cxx_flags MATCHES "(^| )-mno-simd128( |$)")
            set(_bobcat_saw_no_simd128 TRUE)
        endif()
    endif()
    if(BOBCAT_WASM_SIMD128 AND NOT _bobcat_saw_no_simd128)
        set(BOBCAT_USE_WASM_SIMD128 TRUE)
    endif()
endif()

set(BOBCAT_IS_CLANG_CL FALSE)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    set(BOBCAT_IS_CLANG_CL TRUE)
endif()

if(BOBCAT_IS_X86_64)
    set(BOBCAT_X86_TAIL_DISABLES
        -mno-aes -mno-pclmul -mno-vaes -mno-vpclmulqdq
        -mno-bmi -mno-bmi2 -mno-lzcnt -mno-popcnt -mno-movbe -mno-adx
    )
endif()

if(BOBCAT_IS_CLANG_CL)
    list(APPEND BOBCAT_COMMON_CXX_FLAGS
        /W4
        /EHs-c-
        /GR-
        /D_HAS_EXCEPTIONS=0
        /clang:-fno-lto
        /clang:-fstack-usage
    )
    if(BOBCAT_WARNINGS_AS_ERRORS)
        list(APPEND BOBCAT_COMMON_CXX_FLAGS /WX)
    endif()
    if(BOBCAT_IS_X86_64)
        foreach(_f IN ITEMS
            -march=x86-64
            -mno-mmx -mno-sse -mno-sse2 -mno-ssse3 -mno-sse4.1 -mno-sse4.2
            -mno-avx -mno-avx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
            ${BOBCAT_X86_TAIL_DISABLES}
        )
            list(APPEND BOBCAT_BASELINE_ISA_FLAGS "/clang:${_f}")
        endforeach()
    elseif(BOBCAT_IS_ARM64)
        foreach(_f IN ITEMS
            ${BOBCAT_ARM64_FLAGS}
            -march=armv8-a+nosimd+nocrypto
            -mgeneral-regs-only
        )
            list(APPEND BOBCAT_BASELINE_ISA_FLAGS "/clang:${_f}")
        endforeach()
    endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    list(APPEND BOBCAT_COMMON_CXX_FLAGS
        -Wall
        -Wextra
        -Wpedantic
        -Wvla
        -Wunused-function
        -Wunused-const-variable
        -fno-exceptions
        -fno-rtti
        -fno-lto
        -fvisibility=hidden
        -fvisibility-inlines-hidden
        -fstack-usage
    )
    if(BOBCAT_WARNINGS_AS_ERRORS)
        list(APPEND BOBCAT_COMMON_CXX_FLAGS -Werror)
    endif()

    if(BOBCAT_IS_X86_64)
        list(APPEND BOBCAT_BASELINE_ISA_FLAGS
            -march=x86-64
            -mno-mmx -mno-sse -mno-sse2 -mno-ssse3 -mno-sse4.1 -mno-sse4.2
            -mno-avx -mno-avx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
            ${BOBCAT_X86_TAIL_DISABLES}
        )
    elseif(BOBCAT_IS_ARM64)
        list(APPEND BOBCAT_BASELINE_ISA_FLAGS
            ${BOBCAT_ARM64_FLAGS}
            -march=armv8-a+nosimd+nocrypto
            -mgeneral-regs-only
        )
    elseif(APPLE AND BOBCAT_PROC_LOWER STREQUAL "multi_arch")
        foreach(_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
            string(TOLOWER "${_arch}" _arch_lc)
            if(_arch_lc MATCHES "^(arm64|arm64e|aarch64)$")
                foreach(_af IN ITEMS -mcpu=generic -march=armv8-a+nosimd+nocrypto -mgeneral-regs-only)
                    list(APPEND BOBCAT_BASELINE_ISA_FLAGS "-Xarch_${_arch}" "${_af}")
                endforeach()
            elseif(_arch_lc MATCHES "^(x86_64|amd64)$")
                foreach(_xf IN ITEMS
                    -march=x86-64
                    -mno-mmx -mno-sse -mno-sse2 -mno-ssse3 -mno-sse4.1 -mno-sse4.2
                    -mno-avx -mno-avx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
                    -mno-aes -mno-pclmul -mno-vaes -mno-vpclmulqdq
                    -mno-bmi -mno-bmi2 -mno-lzcnt -mno-popcnt -mno-movbe -mno-adx
                )
                    list(APPEND BOBCAT_BASELINE_ISA_FLAGS "-Xarch_${_arch}" "${_xf}")
                endforeach()
            endif()
        endforeach()
    elseif(BOBCAT_IS_WASM32)
        list(APPEND BOBCAT_COMMON_CXX_FLAGS
            -DBOBCAT_HAS_WASM32=1
            -Wno-unused-command-line-argument
        )
        list(APPEND BOBCAT_BASELINE_ISA_FLAGS
            -mno-simd128
            -mno-relaxed-simd
        )
        if(BOBCAT_WASM_RELAXED_SIMD)
            set(BOBCAT_WASM_SIMD_FLAGS -msimd128 -mrelaxed-simd -DBOBCAT_HAS_WASM_RELAXED_SIMD=1)
        else()
            set(BOBCAT_WASM_SIMD_FLAGS -msimd128 -mno-relaxed-simd)
        endif()
    endif()
elseif(MSVC)
    message(FATAL_ERROR
        "Native MSVC cl.exe cannot enforce BOBCAT_2.0 per-TU ISA isolation "
        "(-mno-sse/-mno-sse2 baseline, AVX2 without FMA, AVX512 without DQ). "
        "Build with Clang (clang-cl or clang++) or GCC.")
endif()

macro(bobcat_add_lib_simd_tu _obj_list_var _defs_var _specs_var _priv_inc_dir _name _src_rel _def_name)
    set(_bobcat_tu_flags "")
    if(BOBCAT_IS_CLANG_CL)
        foreach(_f IN ITEMS ${ARGN})
            # A disabled compiler-specific option must omit its prefix too.
            list(APPEND _bobcat_tu_flags "$<$<BOOL:${_f}>:/clang:${_f}>")
        endforeach()
    else()
        set(_bobcat_tu_flags ${ARGN})
    endif()
    add_library(${_name} OBJECT "${_src_rel}")
    target_include_directories(${_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${_priv_inc_dir}"
    )
    target_compile_definitions(${_name} PRIVATE BOBCAT_BUILDING BOBCAT_HAS_TU_TARGET_FLAGS=1 $<$<BOOL:${WIN32}>:BOBCAT_STATIC>)
    if(BOBCAT_TEST_HOOKS)
        target_compile_definitions(${_name} PRIVATE BOBCAT_ENABLE_TEST_HOOKS=1)
    endif()
    target_compile_options(${_name} PRIVATE ${BOBCAT_COMMON_CXX_FLAGS} ${_bobcat_tu_flags})
    list(APPEND ${_obj_list_var} $<TARGET_OBJECTS:${_name}>)
    list(APPEND ${_defs_var} "${_def_name}=1")
    string(JOIN "|" _bobcat_simd_spec "${_name}" "${_src_rel}" ${_bobcat_tu_flags})
    list(APPEND ${_specs_var} "${_bobcat_simd_spec}")
endmacro()

macro(bobcat_add_fec_simd_tu _name _src_rel _def_name)
    bobcat_add_lib_simd_tu(
        BOBCAT_FEC_OBJ_TARGETS
        BOBCAT_FEC_DISPATCH_DEFS
        BOBCAT_FEC_SIMD_TU_SPECS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/fec"
        ${_name} "${_src_rel}" ${_def_name} ${ARGN})
    if(BOBCAT_IS_X86_64 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_definitions(${_name} PRIVATE "$<$<CONFIG:Release>:BOBCAT_FEC_GCC_X86_RELEASE=1>")
    endif()
    if(BOBCAT_IS_ARM64 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        foreach(reg RANGE 8 15)
            target_compile_options(${_name} PRIVATE "-ffixed-v${reg}")
        endforeach()
    endif()
    if(NOT MSVC)
        target_compile_options(${_name} PRIVATE -UNDEBUG -fno-strict-aliasing -fno-tree-vectorize -fno-tree-slp-vectorize)
    endif()
endmacro()

macro(bobcat_add_fec_wasm_tu _name _stem _def_name)
    set(_bobcat_wasm_src "${CMAKE_CURRENT_BINARY_DIR}/${_stem}.cpp")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${_stem}.inl" "${_bobcat_wasm_src}" COPYONLY)
    bobcat_add_fec_simd_tu(${_name} "${_bobcat_wasm_src}" ${_def_name} ${BOBCAT_WASM_SIMD_FLAGS})
endmacro()

macro(bobcat_add_sd_simd_tu _name _src_rel _def_name)
    bobcat_add_lib_simd_tu(
        BOBCAT_SD_OBJ_TARGETS
        BOBCAT_SD_DISPATCH_DEFS
        BOBCAT_SD_SIMD_TU_SPECS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/soft_decision"
        ${_name} "${_src_rel}" ${_def_name} ${ARGN})
endmacro()

macro(bobcat_add_sd_wasm_tu _name _stem _def_name)
    set(_bobcat_wasm_src "${CMAKE_CURRENT_BINARY_DIR}/${_stem}.cpp")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${_stem}.inl" "${_bobcat_wasm_src}" COPYONLY)
    bobcat_add_sd_simd_tu(${_name} "${_bobcat_wasm_src}" ${_def_name} ${BOBCAT_WASM_SIMD_FLAGS})
endmacro()
