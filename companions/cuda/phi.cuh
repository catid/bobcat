#pragma once
// Explicit small-bin handling prevents unsigned wrap in the leading-zero
// subtraction with CUDA 13.2. Keep the cast on the intrinsic argument.
__device__ inline int phi_index(unsigned value) {
    if(value<32u) return int(value);
    int shift=27-__clz(int(value));
    return min(255,int(value>>shift)+16*shift);
}
