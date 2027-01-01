#ifndef BOBCAT_BATCH_H
#define BOBCAT_BATCH_H
#include <bobcat/bobcat.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct bobcat_batch_plan bobcat_batch_plan;
typedef bool (*bobcat_batch_verify)(const uint8_t *message, uint32_t k,
                                    unsigned frame, void *context);
/* Exactly 64 frames per call. Use one plan per thread. The design Es/N0
 * selects a quantizer at creation. All functions return Bobcat status codes
 * except destroy and the size query (compact BP workspace only). */
bobcat_status_t bobcat_batch_create(bobcat_batch_plan **out, unsigned n,
                                   unsigned k, double design_db);
void bobcat_batch_destroy(bobcat_batch_plan *plan);
size_t bobcat_batch_scratch_bytes(const bobcat_batch_plan *plan);
/* Convert one n-element signed Q4 frame to ceil(n/2) bytes, low nibble first. */
bobcat_status_t bobcat_batch_pack(const bobcat_batch_plan *plan,
                                 const int8_t *llr, uint8_t *packed);
/* Contiguous frames, disjoint buffers. Each verified ceil(k/8)-byte message
 * replaces its output slot. accepted[64] receives 1 (batch), 2 (DEEP retry)
 * or 0 (unchanged message). retry must be 0 or 1. */
bobcat_status_t bobcat_batch_decode(bobcat_batch_plan *plan, const uint8_t *packed,
    bobcat_batch_verify verify, void *context, int retry, uint8_t *messages, uint8_t *accepted);
#ifdef __cplusplus
}
#endif
#endif
