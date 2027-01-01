#ifndef BOBCAT_IR_HARQ_H
#define BOBCAT_IR_HARQ_H
#include <bobcat/bobcat.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct bobcat_ir_plan bobcat_ir_plan;
/* Byte-aligned block codes with k+3*n <= 65536 and a systematic mother.
 * One plan per thread. Functions return Bobcat status codes. */
bobcat_status_t bobcat_ir_create(bobcat_ir_plan **out, unsigned n, unsigned k);
void bobcat_ir_destroy(bobcat_ir_plan *plan);
/* Encode one n-bit transmission (rv = 0..3). RV0 is exactly bobcat_encode. */
bobcat_status_t bobcat_ir_encode(bobcat_ir_plan *plan, unsigned rv,
                               const uint8_t *message, uint8_t *wire);
/* Supply rounds consecutive n-byte signed Q4 arrays starting with RV0.
 * The verifier always sees the original k-bit message. Rejections preserve
 * message. Only verified delivery is supported. */
bobcat_status_t bobcat_ir_decode(bobcat_ir_plan *plan, unsigned rounds,
    const int8_t *llr, bobcat_verify_fn verify, void *ctx, uint8_t *message);
#ifdef __cplusplus
}
#endif
#endif
