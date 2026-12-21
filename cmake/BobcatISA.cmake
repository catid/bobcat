set(BOBCAT_COMMON_CXX_FLAGS "")
set(BOBCAT_BASELINE_ISA_FLAGS "")
set(BOBCAT_SIMD_TU_SPECS "")

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" BOBCAT_PROC_LOWER)
set(BOBCAT_IS_X86_64 FALSE)
set(BOBCAT_IS_ARM64 FALSE)
if(BOBCAT_PROC_LOWER MATCHES "^(x86_64|amd64)$")
    set(BOBCAT_IS_X86_64 TRUE)
elseif(BOBCAT_PROC_LOWER MATCHES "^(aarch64|arm64)$")
    set(BOBCAT_IS_ARM64 TRUE)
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
            -march=armv8-a+nosimd+nocrypto
            -mgeneral-regs-only
            -mno-outline-atomics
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
        if(APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            list(APPEND BOBCAT_COMMON_CXX_FLAGS -mcpu=generic)
        endif()
        list(APPEND BOBCAT_BASELINE_ISA_FLAGS
            -march=armv8-a+nosimd+nocrypto
            -mgeneral-regs-only
            -mno-outline-atomics
        )
    endif()
elseif(MSVC)
    message(FATAL_ERROR
        "Native MSVC cl.exe cannot enforce BOBCAT_1.0 per-TU ISA isolation "
        "(-mno-sse/-mno-sse2 baseline, AVX2 without FMA, AVX512 without DQ). "
        "Build with Clang (clang-cl or clang++) or GCC.")
endif()

macro(bobcat_add_simd_tu _name _src_rel _def_name)
    set(_bobcat_tu_flags "")
    if(BOBCAT_IS_CLANG_CL)
        foreach(_f IN ITEMS ${ARGN})
            list(APPEND _bobcat_tu_flags "/clang:${_f}")
        endforeach()
    else()
        set(_bobcat_tu_flags ${ARGN})
    endif()
    add_library(${_name} OBJECT "${_src_rel}")
    target_include_directories(${_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(${_name} PRIVATE BOBCAT_BUILDING $<$<BOOL:${WIN32}>:BOBCAT_STATIC>)
    if(BOBCAT_TEST_HOOKS)
        target_compile_definitions(${_name} PRIVATE BOBCAT_ENABLE_TEST_HOOKS=1)
    endif()
    target_compile_options(${_name} PRIVATE ${BOBCAT_COMMON_CXX_FLAGS} ${_bobcat_tu_flags})
    list(APPEND BOBCAT_OBJ_TARGETS $<TARGET_OBJECTS:${_name}>)
    list(APPEND BOBCAT_DISPATCH_DEFS "${_def_name}=1")
    string(JOIN "|" _bobcat_simd_spec "${_name}" "${_src_rel}" ${_bobcat_tu_flags})
    list(APPEND BOBCAT_SIMD_TU_SPECS "${_bobcat_simd_spec}")
endmacro()
