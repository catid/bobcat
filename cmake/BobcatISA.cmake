set(BOBCAT_COMMON_CXX_FLAGS "")
set(BOBCAT_BASELINE_ISA_FLAGS "")
set(BOBCAT_SIMD_TU_SPECS "")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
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

    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
        set(BOBCAT_X86_TAIL_DISABLES
            -mno-aes -mno-pclmul -mno-vaes -mno-vpclmulqdq
            -mno-bmi -mno-bmi2 -mno-lzcnt -mno-popcnt -mno-movbe -mno-adx
        )
        list(APPEND BOBCAT_BASELINE_ISA_FLAGS
            -march=x86-64
            -mno-mmx -mno-sse -mno-sse2 -mno-ssse3 -mno-sse4.1 -mno-sse4.2
            -mno-avx -mno-avx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
            ${BOBCAT_X86_TAIL_DISABLES}
        )
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        # Darwin Clang otherwise retains Apple CPU features (e.g. EOR3 and
        # RCpc) in code generation even with an explicit ARMv8-A -march.
        if(APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            list(APPEND BOBCAT_COMMON_CXX_FLAGS -mcpu=generic)
        endif()
        list(APPEND BOBCAT_BASELINE_ISA_FLAGS
            -march=armv8-a+nosimd+nocrypto
            -mgeneral-regs-only
            -mno-outline-atomics
        )
    endif()
endif()

macro(bobcat_add_simd_tu _name _src_rel _def_name)
    add_library(${_name} OBJECT "${_src_rel}")
    target_include_directories(${_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(${_name} PRIVATE BOBCAT_BUILDING BOBCAT_DLL)
    if(BOBCAT_TEST_HOOKS)
        target_compile_definitions(${_name} PRIVATE BOBCAT_ENABLE_TEST_HOOKS=1)
    endif()
    target_compile_options(${_name} PRIVATE ${BOBCAT_COMMON_CXX_FLAGS} ${ARGN})
    list(APPEND BOBCAT_OBJ_TARGETS $<TARGET_OBJECTS:${_name}>)
    list(APPEND BOBCAT_DISPATCH_DEFS "${_def_name}=1")
    string(JOIN "|" _bobcat_simd_spec "${_name}" "${_src_rel}" ${ARGN})
    list(APPEND BOBCAT_SIMD_TU_SPECS "${_bobcat_simd_spec}")
endmacro()
