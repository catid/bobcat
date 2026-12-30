if(BOBCAT_IS_X86_64)
    bobcat_add_sd_simd_tu(bobcat_wireless_ssse3
        src/soft_decision/wireless/wireless_kernels_ssse3.cpp BOBCAT_HAS_WIRELESS_SSSE3
        -march=x86-64 -mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_wireless_avx2
        src/soft_decision/wireless/wireless_kernels_avx2.cpp BOBCAT_HAS_WIRELESS_AVX2
        -march=x86-64 -mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_wireless_avx2_gfni
        src/soft_decision/wireless/wireless_kernels_avx2_gfni.cpp BOBCAT_HAS_WIRELESS_AVX2_GFNI
        -march=x86-64 -mavx2 -mgfni -mno-avx512f -mno-fma -mno-f16c
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_wireless_avx512
        src/soft_decision/wireless/wireless_kernels_avx512.cpp BOBCAT_HAS_WIRELESS_AVX512
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mno-gfni
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_wireless_avx512_gfni
        src/soft_decision/wireless/wireless_kernels_avx512_gfni.cpp BOBCAT_HAS_WIRELESS_AVX512_GFNI
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mgfni
        ${BOBCAT_X86_TAIL_DISABLES})
elseif(BOBCAT_IS_ARM64)
    bobcat_add_sd_simd_tu(bobcat_wireless_neon_v80
        src/soft_decision/wireless/wireless_kernels_neon_v80.cpp BOBCAT_HAS_WIRELESS_NEON_V80
        ${BOBCAT_NEON_V80_FLAGS})

    bobcat_add_sd_simd_tu(bobcat_wireless_neon_dotprod
        src/soft_decision/wireless/wireless_kernels_neon_dotprod.cpp BOBCAT_HAS_WIRELESS_NEON_DOTPROD
        ${BOBCAT_NEON_DOTPROD_FLAGS})
elseif(BOBCAT_USE_WASM_SIMD128)
    bobcat_add_sd_wasm_tu(bobcat_wireless_wasm_simd128
        src/soft_decision/wireless/wireless_kernels_wasm_simd128 BOBCAT_HAS_WIRELESS_WASM_SIMD128)
endif()
