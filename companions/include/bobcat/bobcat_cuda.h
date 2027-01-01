#ifndef BOBCAT_CUDA_H
#define BOBCAT_CUDA_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct bobcat_cuda_plan bobcat_cuda_plan;
typedef struct {
    uint8_t mac[16], whiten[16];
    uint32_t frame_id; /* consecutive, wraps modulo 2^32 */
} bobcat_cuda_keys;
enum bobcat_cuda_method {
    BOBCAT_CUDA_H1=1, BOBCAT_CUDA_H2=2, BOBCAT_CUDA_H3=3, BOBCAT_CUDA_MAPPED=4,
    BOBCAT_CUDA_DEEP=5, BOBCAT_CUDA_FAST=6, BOBCAT_CUDA_MANAGED=7,
    BOBCAT_CUDA_PHI=8, BOBCAT_CUDA_PHI4=9, BOBCAT_CUDA_MIN4=10, BOBCAT_CUDA_FAST4=11
};
typedef struct {
    int method, iterations, branches; /* DEEP requires B=1, 512..2048 branches */
    int cpu_retry; /* apply CPU DEEP to failed GPU frames */
} bobcat_cuda_opts;
typedef struct {
    double kernel_us, wall_us; /* H3 kernel measured by separate resident replay */
    int accepted, cpu_calls, shared_bytes, reserved;
} bobcat_cuda_stats;
/* One plan per host thread on current device. 97 <= n <= 65536, 1 <= k <= n.
 * Batch 1..capacity <= 8192. All functions synchronous. 0 success, -1 invalid
 * argument, -2 runtime/plan error. Buffers must be disjoint and tightly packed.
 * The mapped method requires cudaHostAllocMapped input, message and status.
 * The managed method requires all three buffers from cudaMallocManaged.
 * Giving stats enables timing and an extra resident replay for split streams. */
int bobcat_cuda_create(bobcat_cuda_plan **plan,int n,int k,int capacity);
void bobcat_cuda_destroy(bobcat_cuda_plan *plan);
int bobcat_cuda_encode_batch(bobcat_cuda_plan *plan,int batch,const uint8_t *messages,
                             uint8_t *wire,bobcat_cuda_stats *stats);
/* LLRs are signed Q4, positive for zero. Output is still sealed, LSB first.
 * k>40 required. accepted[i] is 0 rejected (message unchanged), 1 GPU, 2 CPU.
 * For trellises H1 selects wrap-around Viterbi. FAST first tests systematic
 * decisions on block codes. No CPU work on failed frames unless cpu_retry. */
int bobcat_cuda_decode_batch(bobcat_cuda_plan *plan,int batch,const int8_t *llr,
                             uint8_t *messages,uint8_t *accepted,const bobcat_cuda_keys *keys,
                             const bobcat_cuda_opts *opts,bobcat_cuda_stats *stats);
/* Modes 8..10 use four-lap list WAVA for trellises. 8 takes Q4, 9 and 10
 * take ceil(n/2) bytes/frame, low nibble first. Bit 3 is sign, magnitudes
 * 1,4,8,13,19,26,36,52 in Q4. Packed modes require cpu_retry=0.
 * FAST4 accepts non-trellis codes and packed input as above, with a mapped
 * pinned destination. It uses a Sip40 systematic gate before min-sum.
 * For modes 8,9, optional branches in 2..32 retry rejects with alternate
 * row orders (LDPC) or evenly spaced seams (trellis). Modes 8..10 on
 * trellises report lengths on the final attempted seam only.
 * Query list lengths immediately after a successful list decode of batch. */
int bobcat_cuda_ring_sizes(bobcat_cuda_plan *,int batch,uint8_t *lengths);
/* For 1..40 message bits only, a positive callback return accepts the
 * staged proposal. The callback receives the zero-based batch index. */
typedef int (*bobcat_cuda_verify_fn)(const uint8_t *,int k,int frame,void *);
int bobcat_cuda_decode_short_batch(bobcat_cuda_plan *,int batch,const int8_t *llr,
                                    uint8_t *messages,uint8_t *accepted,
                                    bobcat_cuda_verify_fn verify,void *ctx);
#ifdef __cplusplus
}
#endif
#endif
