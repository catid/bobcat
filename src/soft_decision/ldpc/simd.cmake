if(BOBCAT_IS_X86_64)
    bobcat_add_sd_simd_tu(bobcat_ldpc_k_ssse3
        src/soft_decision/ldpc/ldpc_kernels_ssse3.cpp BOBCAT_HAS_LDPC_SSSE3
        -march=x86-64 -mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_avx2
        src/soft_decision/ldpc/ldpc_kernels_avx2.cpp BOBCAT_HAS_LDPC_AVX2
        -march=x86-64 -mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_avx2_gfni
        src/soft_decision/ldpc/ldpc_kernels_avx2_gfni.cpp BOBCAT_HAS_LDPC_AVX2_GFNI
        -march=x86-64 -mavx2 -mgfni -mno-avx512f -mno-fma -mno-f16c
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_avx512
        src/soft_decision/ldpc/ldpc_kernels_avx512.cpp BOBCAT_HAS_LDPC_AVX512
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mno-gfni
        ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_avx512_gfni
        src/soft_decision/ldpc/ldpc_kernels_avx512_gfni.cpp BOBCAT_HAS_LDPC_AVX512_GFNI
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mgfni
        ${BOBCAT_X86_TAIL_DISABLES})
elseif(BOBCAT_IS_ARM64)
    bobcat_add_sd_simd_tu(bobcat_ldpc_k_neon_v80
        src/soft_decision/ldpc/ldpc_kernels_neon_v80.cpp BOBCAT_HAS_LDPC_NEON_V80
        ${BOBCAT_NEON_V80_FLAGS})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_neon_pmull
        src/soft_decision/ldpc/ldpc_kernels_neon_pmull.cpp BOBCAT_HAS_LDPC_NEON_PMULL
        ${BOBCAT_NEON_PMULL_FLAGS})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_neon_dotprod
        src/soft_decision/ldpc/ldpc_kernels_neon_dotprod.cpp BOBCAT_HAS_LDPC_NEON_DOTPROD
        ${BOBCAT_NEON_DOTPROD_FLAGS})

    bobcat_add_sd_simd_tu(bobcat_ldpc_k_neon_sha3
        src/soft_decision/ldpc/ldpc_kernels_neon_sha3.cpp BOBCAT_HAS_LDPC_NEON_SHA3
        ${BOBCAT_NEON_SHA3_FLAGS})
elseif(BOBCAT_USE_WASM_SIMD128)
    bobcat_add_sd_wasm_tu(bobcat_ldpc_k_wasm_simd128
        src/soft_decision/ldpc/ldpc_kernels_wasm_simd128 BOBCAT_HAS_LDPC_WASM_SIMD128)
endif()
