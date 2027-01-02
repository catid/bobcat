if(BOBCAT_IS_X86_64)
    # Use explicit SIMD for the codec. GCC's scalar-to-vector pass can
    # keep small aggregates in XMM registers across unrelated calls.
    bobcat_add_fec_simd_tu(bobcat_fec_k_ssse3
        src/fec/bobcat_fec_ssse3.cpp BOBCAT_HAS_FEC_SSSE3
        -march=x86-64 -mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni
        $<$<CXX_COMPILER_ID:GNU>:-mno-stv> ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_fec_simd_tu(bobcat_fec_k_avx2
        src/fec/bobcat_fec_avx2.cpp BOBCAT_HAS_FEC_AVX2
        -march=x86-64 -mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c
        $<$<CXX_COMPILER_ID:GNU>:-mno-stv> ${BOBCAT_X86_TAIL_DISABLES})

    bobcat_add_fec_simd_tu(bobcat_fec_k_avx512
        src/fec/bobcat_fec_avx512.cpp BOBCAT_HAS_FEC_AVX512
        -march=x86-64 -mavx512f -mavx512bw -mavx512vl -mprefer-vector-width=256
        $<$<CXX_COMPILER_ID:GNU>:-mmove-max=256> $<$<CXX_COMPILER_ID:GNU>:-mtune=znver4> $<$<CXX_COMPILER_ID:GNU>:-mstore-max=256> -mno-avx512dq -mno-gfni
        $<$<CXX_COMPILER_ID:GNU>:-mno-stv> ${BOBCAT_X86_TAIL_DISABLES})
elseif(BOBCAT_IS_ARM64)
    bobcat_add_fec_simd_tu(bobcat_fec_k_neon_v80
        src/fec/bobcat_fec_neon_v80.cpp BOBCAT_HAS_FEC_NEON_V80
        ${BOBCAT_NEON_V80_FLAGS}
        # Keep aggregate copies scalar. The kernels use explicit intrinsics.
        $<$<CXX_COMPILER_ID:Clang,AppleClang>:-mno-implicit-float>
        # Keep x29 dedicated to the frame even in leaf functions. Otherwise
        # the stack audit cannot distinguish indexed packet loads from spills.
        $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-omit-frame-pointer>
        $<$<CXX_COMPILER_ID:Clang,AppleClang>:-mno-omit-leaf-frame-pointer>)
elseif(BOBCAT_USE_WASM_SIMD128)
    bobcat_add_fec_wasm_tu(bobcat_fec_k_wasm_simd128
        src/fec/bobcat_fec_wasm_simd128 BOBCAT_HAS_FEC_WASM_SIMD128)
endif()
