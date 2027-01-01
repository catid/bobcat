#ifndef BOBCAT_GO_FEC_BRIDGE_H
#define BOBCAT_GO_FEC_BRIDGE_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200112L
#endif

#include <bobcat/bobcat.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t b[16];
} bobcat_go_key16_t;

typedef struct {
    bobcat_status_t status;
    bobcat_diag_t   diag;
} bobcat_go_fec_res_t;

void *bobcat_go_fec_alloc_aligned(size_t align, size_t bytes);
void  bobcat_go_fec_free_aligned(void *ptr);

bobcat_status_t bobcat_go_fec_sip40_seal(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    bobcat_go_key16_t mac_key,
    bobcat_go_key16_t wht_key,
    const uint8_t *payload_bytes,
    uint8_t *framed_msg_out);

bobcat_status_t bobcat_go_fec_sip40_open(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    bobcat_go_key16_t mac_key,
    bobcat_go_key16_t wht_key,
    const uint8_t *framed_msg_bytes,
    uint8_t *payload_out);

bobcat_go_fec_res_t bobcat_go_fec_decode_soft(
    const void *plan,
    uint32_t n_bits,
    uint32_t k_bits,
    const void *samples,
    size_t sample_bytes,
    uint32_t effort,
    uint32_t flags,
    uint32_t max_verify_calls,
    uint32_t isa,
    int verify_mode, /* 0 = none, 1 = native Sip40, 2 = Go cgo.Handle */
    uint32_t sip_n_bits,
    uint32_t sip_frame_id,
    bobcat_go_key16_t sip_mac_key,
    bobcat_go_key16_t sip_wht_key,
    uintptr_t go_handle,
    int has_known,
    const uint8_t *known_mask,
    const uint8_t *known_bits,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out);

bobcat_go_fec_res_t bobcat_go_fec_decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *codeword_bytes,
    uint32_t effort,
    uint32_t flags,
    uint32_t max_verify_calls,
    uint32_t isa,
    int verify_mode, /* 0 = none, 1 = native Sip40, 2 = Go cgo.Handle */
    uint32_t sip_n_bits,
    uint32_t sip_frame_id,
    bobcat_go_key16_t sip_mac_key,
    bobcat_go_key16_t sip_wht_key,
    uintptr_t go_handle,
    int has_known,
    const uint8_t *known_mask,
    const uint8_t *known_bits,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out);

#endif /* BOBCAT_GO_FEC_BRIDGE_H */
