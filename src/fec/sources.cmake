set(BOBCAT_FEC_CORE_SOURCES
    src/fec/api.cpp
    src/fec/bobcat_fec_scalar.cpp
)
if(BOBCAT_SLIM_ZT AND BOBCAT_USE_WASM_SIMD128)
    list(REMOVE_ITEM BOBCAT_FEC_CORE_SOURCES src/fec/bobcat_fec_scalar.cpp)
endif()
