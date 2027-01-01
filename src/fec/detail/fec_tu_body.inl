// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_simd.inl"
#include "fec_layer2_kernels.inl"
#include "fec_unified.inl"
const FecKernelTable kTuKernelTable = {
    BOBCAT_FEC_TU_ISA_ENUM,
    &decode_frame,
    &layer2_impl::boxplus_q4_array_impl,
    &layer2_impl::combine_xor_q4_impl,
    &layer2_impl::glare_filter_q4_impl,
    &layer2_impl::glare_filter_quads224_q4_impl,
};
