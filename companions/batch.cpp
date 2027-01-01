// SPDX-License-Identifier: BSD-3-Clause
#include "batch_kernel.inl"

bobcat_status_t bobcat_batch_create(bobcat_batch_plan **out, unsigned n,
                                   unsigned k, double db) try {
    if (!out || n < 648 || !bobcat_params_valid(n,k) || k <= 256 || k >= n-1 ||
        !(db >= -15 && db <= 15)) return BOBCAT_ERR_INVALID_ARG;
#ifdef BOBCAT_BATCH_WIDE
    const auto isa = bobcat_detected_isa();
    if (isa == BOBCAT_ISA_AVX512 || isa == BOBCAT_ISA_AVX512_GFNI) {
        *out = bobcat_batch_wide(n,k,db);
        return BOBCAT_OK;
    }
    if (isa == BOBCAT_ISA_AVX2 || isa == BOBCAT_ISA_AVX2_GFNI) {
        *out = bobcat_batch_avx2(n,k,db);
        return BOBCAT_OK;
    }
    if (isa == BOBCAT_ISA_SSSE3) {
        *out = bobcat_batch_ssse3(n,k,db);
        return BOBCAT_OK;
    }
#endif
    *out = new CompactInt4BatchSoA(n,k,db);
    return BOBCAT_OK;
} catch (const std::logic_error &) { return BOBCAT_ERR_UNSUPPORTED_PROFILE; }
  catch (...) { return BOBCAT_ERR_INTERNAL; }

void bobcat_batch_destroy(bobcat_batch_plan *p) { delete p; }
size_t bobcat_batch_scratch_bytes(const bobcat_batch_plan *p) {
    return p ? p->scratch_bytes : 0;
}
bobcat_status_t bobcat_batch_pack(const bobcat_batch_plan *p, const int8_t *llr,
                                  uint8_t *packed) {
    if (!p || !llr || !packed) return BOBCAT_ERR_INVALID_ARG;
    p->pack(llr,packed);
    return BOBCAT_OK;
}
bobcat_status_t bobcat_batch_decode(bobcat_batch_plan *p, const uint8_t *packed,
    bobcat_batch_verify verify, void *ctx, int retry, uint8_t *out, uint8_t *accepted) {
    if (!p || !packed || !verify || !out || !accepted || (retry != 0 && retry != 1))
        return BOBCAT_ERR_INVALID_ARG;
    p->decode(packed,verify,ctx,retry,out,accepted);
    return BOBCAT_OK;
}
