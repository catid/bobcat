set(BOBCAT_FEC_CORE_SOURCES
    src/fec/api.cpp
    src/fec/bobcat_fec_scalar.cpp
)

# Limit duplication across the three fallback ISA translation units.
set(BOBCAT_FEC_SCALAR_FLAGS
    -fno-ipa-cp-clone -fno-partial-inlining -fno-peel-loops -fno-unroll-loops -fno-unswitch-loops
    -fno-align-functions -fno-align-labels -fno-align-loops -fno-align-jumps
    --param=inline-unit-growth=4 --param=max-inline-insns-auto=8
    --param=max-inline-insns-single=32 --param=max-completely-peel-times=0
)
set(BOBCAT_FEC_NARROW_FLAGS
    -fno-align-functions -fno-align-labels -fno-align-loops -fno-align-jumps
    --param=inline-unit-growth=0
)
