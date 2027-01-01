/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Zero-allocation baseline-ISA CPython C11 bridge
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Compiled strictly at general-register baseline ISA (-mno-mmx -mno-sse
 * -mno-sse2 ... on x86-64; -mgeneral-regs-only on ARM64) so zero SIMD
 * instructions exist in the Python extension wrapper.
 *
 * Provides:
 * - Compile-time C11 _Static_assert(_Generic(...)) signature verification
 * across all 67 BOBCAT_SOFT_DECISION_1.0 C99 ABI functions and 28 ABI structs.
 * - Cross-platform POSIX/Win32 NativeContext, NativePlan, NativeWorkspace
 * (64B-aligned arena + mutex + PEP 3118 buffer + soft/hard workspace diag),
 * NativeVaraState, ChannelModel, VerifyPolicy, VerifyResult, HardResult,
 * SoftResult (Result), and ShortBatchResult.
 * - METH_FASTCALL zero-heap-allocation hot-path trampolines (0 B current /
 * 0 B peak in Python tracemalloc, 0 C malloc) with GIL release, strict
 * C-contiguous stride/dtype/alignment validation, and immediate
 * PyBuffer_Release before exception materialization.
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif
#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "bobcat/bobcat.h"
#include "bobcat/soft_decision.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <malloc.h>
#else
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
#define BOBCAT_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define BOBCAT_NOINLINE __declspec(noinline)
#else
#define BOBCAT_NOINLINE
#endif

/* --------------------------------------------------------------------------
 * Cross-platform synchronization, atomics & 64B-aligned allocation (B-7)
 * -------------------------------------------------------------------------- */

#if defined(_WIN32)

typedef CRITICAL_SECTION bc_mutex_t;
typedef SRWLOCK bc_rwlock_t;
typedef SRWLOCK bc_static_mutex_t;
typedef CONDITION_VARIABLE bc_cond_t;
typedef DWORD bc_tid_t;

#define BC_STATIC_MUTEX_INIT SRWLOCK_INIT
#define BC_STATIC_COND_INIT  CONDITION_VARIABLE_INIT

static inline int bc_mutex_init(bc_mutex_t *m) {
    InitializeCriticalSection(m);
    return 0;
}
static inline void bc_mutex_destroy(bc_mutex_t *m) { DeleteCriticalSection(m); }
static inline void bc_mutex_lock(bc_mutex_t *m) { EnterCriticalSection(m); }
static inline void bc_mutex_unlock(bc_mutex_t *m) { LeaveCriticalSection(m); }

static inline void bc_static_mutex_lock(bc_static_mutex_t *m) { AcquireSRWLockExclusive(m); }
static inline void bc_static_mutex_unlock(bc_static_mutex_t *m) { ReleaseSRWLockExclusive(m); }

static inline int bc_rwlock_init(bc_rwlock_t *rw) {
    InitializeSRWLock(rw);
    return 0;
}
static inline void bc_rwlock_destroy(bc_rwlock_t *rw) { (void)rw; }
static inline void bc_rwlock_rdlock(bc_rwlock_t *rw) { AcquireSRWLockShared(rw); }
static inline void bc_rwlock_rdunlock(bc_rwlock_t *rw) { ReleaseSRWLockShared(rw); }
static inline void bc_rwlock_wrlock(bc_rwlock_t *rw) { AcquireSRWLockExclusive(rw); }
static inline void bc_rwlock_wrunlock(bc_rwlock_t *rw) { ReleaseSRWLockExclusive(rw); }

static inline int bc_cond_init(bc_cond_t *cv) {
    InitializeConditionVariable(cv);
    return 0;
}
static inline void bc_cond_destroy(bc_cond_t *cv) { (void)cv; }
static inline void bc_cond_wait(bc_cond_t *cv, bc_mutex_t *m) {
    (void)SleepConditionVariableCS(cv, m, INFINITE);
}
static inline void bc_cond_signal(bc_cond_t *cv) { WakeConditionVariable(cv); }

static inline bc_tid_t bc_tid_self(void) { return GetCurrentThreadId(); }
static inline int bc_tid_equal(bc_tid_t a, bc_tid_t b) { return a == b; }

static inline int bc_atomic_load_int(const int *p) {
    return (int)InterlockedCompareExchange((volatile LONG *)p, 0, 0);
}
static inline void bc_atomic_store_int(int *p, int v) {
    (void)InterlockedExchange((volatile LONG *)p, (LONG)v);
}

static inline int bc_aligned_alloc_raw(void **out, size_t nbytes) {
    size_t sz = (nbytes == 0u) ? 64u : ((nbytes + 63u) & ~(size_t)63u);
    void *p = _aligned_malloc(sz, 64u);
    if (p == NULL) {
        *out = NULL;
        return -1;
    }
    *out = p;
    return 0;
}
static inline void bc_aligned_free_raw(void *p) {
    if (p != NULL) {
        _aligned_free(p);
    }
}

static inline int64_t bc_current_pid(void) {
    return (int64_t)GetCurrentProcessId();
}

#else

typedef pthread_mutex_t bc_mutex_t;
typedef pthread_rwlock_t bc_rwlock_t;
typedef pthread_mutex_t bc_static_mutex_t;
typedef pthread_cond_t bc_cond_t;
typedef pthread_t bc_tid_t;

#define BC_STATIC_MUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#define BC_STATIC_COND_INIT  PTHREAD_COND_INITIALIZER

static inline int bc_mutex_init(bc_mutex_t *m) { return pthread_mutex_init(m, NULL); }
static inline void bc_mutex_destroy(bc_mutex_t *m) { pthread_mutex_destroy(m); }
static inline void bc_mutex_lock(bc_mutex_t *m) { pthread_mutex_lock(m); }
static inline void bc_mutex_unlock(bc_mutex_t *m) { pthread_mutex_unlock(m); }

static inline void bc_static_mutex_lock(bc_static_mutex_t *m) { pthread_mutex_lock(m); }
static inline void bc_static_mutex_unlock(bc_static_mutex_t *m) { pthread_mutex_unlock(m); }

static inline int bc_rwlock_init(bc_rwlock_t *rw) { return pthread_rwlock_init(rw, NULL); }
static inline void bc_rwlock_destroy(bc_rwlock_t *rw) { pthread_rwlock_destroy(rw); }
static inline void bc_rwlock_rdlock(bc_rwlock_t *rw) { pthread_rwlock_rdlock(rw); }
static inline void bc_rwlock_rdunlock(bc_rwlock_t *rw) { pthread_rwlock_unlock(rw); }
static inline void bc_rwlock_wrlock(bc_rwlock_t *rw) { pthread_rwlock_wrlock(rw); }
static inline void bc_rwlock_wrunlock(bc_rwlock_t *rw) { pthread_rwlock_unlock(rw); }

static inline int bc_cond_init(bc_cond_t *cv) { return pthread_cond_init(cv, NULL); }
static inline void bc_cond_destroy(bc_cond_t *cv) { pthread_cond_destroy(cv); }
static inline void bc_cond_wait(bc_cond_t *cv, bc_mutex_t *m) { pthread_cond_wait(cv, m); }
static inline void bc_cond_signal(bc_cond_t *cv) { pthread_cond_signal(cv); }

static inline bc_tid_t bc_tid_self(void) { return pthread_self(); }
static inline int bc_tid_equal(bc_tid_t a, bc_tid_t b) { return pthread_equal(a, b); }

static inline int bc_atomic_load_int(const int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void bc_atomic_store_int(int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

static inline int bc_aligned_alloc_raw(void **out, size_t nbytes) {
    size_t sz = (nbytes == 0u) ? 64u : ((nbytes + 63u) & ~(size_t)63u);
    void *p = NULL;
    if (posix_memalign(&p, 64u, sz) != 0 || p == NULL) {
        *out = NULL;
        return -1;
    }
    *out = p;
    return 0;
}
static inline void bc_aligned_free_raw(void *p) { free(p); }

static int64_t g_cached_pid = 0;
static int g_atfork_err = 0;
static int g_raw_sync_state = 0; /* 0 = ready, 1 = forked dirty, 2 = reinitializing */
static pthread_once_t g_atfork_once = PTHREAD_ONCE_INIT;
static void bc_after_fork_child(void);

static void bc_register_atfork_once(void) {
    int rc = pthread_atfork(NULL, NULL, bc_after_fork_child);
    if (rc != 0) {
        __atomic_store_n(&g_atfork_err, rc, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&g_cached_pid, (int64_t)getpid(), __ATOMIC_RELEASE);
}

static inline int64_t bc_current_pid(void) {
    int64_t p = __atomic_load_n(&g_cached_pid, __ATOMIC_ACQUIRE);
    return (p != 0) ? p : (int64_t)getpid();
}

#endif

/* --------------------------------------------------------------------------
 * Compile-time struct & 60-symbol ABI verification against bobcat/bobcat.h
 * -------------------------------------------------------------------------- */

_Static_assert(sizeof(bobcat_status_t) == 4, "bobcat_status_t size");
_Static_assert(sizeof(bobcat_isa_t) == 4, "bobcat_isa_t size");
_Static_assert(sizeof(bobcat_codec_t) == 4, "bobcat_codec_t size");
_Static_assert(sizeof(bobcat_context_t) == 16, "bobcat_context_t size");
_Static_assert(sizeof(bobcat_channel_model_t) == 4, "bobcat_channel_model_t size");
_Static_assert(sizeof(bobcat_verify_policy_t) == 40, "bobcat_verify_policy_t size");
_Static_assert(sizeof(bobcat_candidate_t) == 32, "bobcat_candidate_t size");
_Static_assert(sizeof(bobcat_verify_result_t) == 32, "bobcat_verify_result_t size");
_Static_assert(sizeof(bobcat_hard_result_t) == 20, "bobcat_hard_result_t size");
_Static_assert(sizeof(bobcat_soft_result_t) == 64, "bobcat_soft_result_t size");
_Static_assert(sizeof(bobcat_rs1b_params_t) == 28, "bobcat_rs1b_params_t size");
_Static_assert(sizeof(bobcat_golay_short_params_t) == 24 + offsetof(bobcat_evidence_t, omitted_hi), "bobcat_golay_short_params_t size");
_Static_assert(sizeof(bobcat_short_look_t) == 24, "bobcat_short_look_t size");
_Static_assert(sizeof(bobcat_short_batch_result_t) == 72 + offsetof(bobcat_evidence_t, omitted_hi), "bobcat_short_batch_result_t size");
_Static_assert(sizeof(bobcat_viterbi_wava_params_t) == 48 + offsetof(bobcat_evidence_t, omitted_hi), "bobcat_viterbi_wava_params_t size");
_Static_assert(sizeof(bobcat_mlse_params_t) == 24, "bobcat_mlse_params_t size");
_Static_assert(sizeof(bobcat_ldpc_hf_params_t) == 16, "bobcat_ldpc_hf_params_t size");
_Static_assert(sizeof(bobcat_vara_hf_params_t) == 20, "bobcat_vara_hf_params_t size");
_Static_assert(sizeof(bobcat_round_t) == 28, "bobcat_round_t size");
_Static_assert(sizeof(bobcat_qrn_params_t) == 20, "bobcat_qrn_params_t size");
_Static_assert(sizeof(bobcat_adsb_params_t) == 20, "bobcat_adsb_params_t size");
_Static_assert(sizeof(bobcat_ble_params_t) == 24, "bobcat_ble_params_t size");
_Static_assert(sizeof(bobcat_rfid_params_t) == 28, "bobcat_rfid_params_t size");
_Static_assert(sizeof(bobcat_tpc_params_t) == 16, "bobcat_tpc_params_t size");
_Static_assert(sizeof(bobcat_qr_model2_params_t) == 24, "bobcat_qr_model2_params_t size");
#if INTPTR_MAX == INT64_MAX
_Static_assert(sizeof(bobcat_ro_t) == 16, "bobcat_ro_t size");
_Static_assert(sizeof(bobcat_rw_t) == 16, "bobcat_rw_t size");
_Static_assert(sizeof(bobcat_llr_t) == 24, "bobcat_llr_t size");
_Static_assert(sizeof(bobcat_rx_t) == 56, "bobcat_rx_t size");
_Static_assert(sizeof(bobcat_evidence_t) == 24, "bobcat_evidence_t size");
_Static_assert(sizeof(bobcat_osd_params_t) == 40, "bobcat_osd_params_t size");
_Static_assert(sizeof(bobcat_qr_model2_geometry_t) == 72, "bobcat_qr_model2_geometry_t size");
_Static_assert(sizeof(bobcat_plan_spec_t) == 24, "bobcat_plan_spec_t size");
_Static_assert(sizeof(bobcat_geometry_t) == 64, "bobcat_geometry_t size");
#else
_Static_assert(sizeof(bobcat_qr_model2_geometry_t) == 56, "bobcat_qr_model2_geometry_t size 32-bit");
#endif

typedef const char *(*fn_01_version_string_t)(void);
typedef uint32_t (*fn_02_abi_version_t)(void);
typedef const char *(*fn_03_status_string_t)(bobcat_status_t);
typedef const char *(*fn_04_isa_name_t)(bobcat_isa_t);
typedef bobcat_isa_t (*fn_05_detected_isa_t)(void);
typedef bobcat_status_t (*fn_06_context_init_abi_t)(bobcat_context_t *, bobcat_isa_t, uint32_t, uint32_t);
typedef size_t (*fn_07_workspace_alignment_t)(void);
typedef bobcat_status_t (*fn_08_workspace_soft_diag_t)(bobcat_ro_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_09_workspace_hard_diag_t)(bobcat_ro_t, bobcat_hard_result_t *, size_t, size_t *);
typedef bobcat_status_t (*fn_10_plan_storage_bytes_t)(const bobcat_plan_spec_t *, size_t *);
typedef bobcat_status_t (*fn_11_plan_init_t)(const bobcat_context_t *, const bobcat_plan_spec_t *, bobcat_rw_t, const bobcat_plan_t **);
typedef bobcat_status_t (*fn_12_plan_geometry_t)(const bobcat_plan_t *, bobcat_geometry_t *);
typedef bobcat_status_t (*fn_13_plan_encode_t)(const bobcat_plan_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_14_plan_decode_t)(const bobcat_plan_t *, bobcat_ro_t, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_hard_result_t *, size_t);
typedef bobcat_status_t (*fn_15_plan_decode_soft_t)(const bobcat_plan_t *, const bobcat_rx_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *, size_t);
typedef bobcat_status_t (*fn_16_verify_policy_init_t)(bobcat_verify_policy_t *);
typedef bobcat_status_t (*fn_17_quantize_t)(const bobcat_context_t *, const bobcat_channel_model_t *, bobcat_ro_t, uint32_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_18_llr_accumulate_t)(const bobcat_context_t *, int16_t *, const int8_t *, const uint8_t *, size_t, uint16_t);
typedef bobcat_status_t (*fn_19_llr_finalize_i8_t)(const bobcat_context_t *, const int16_t *, int8_t *, size_t);
typedef bobcat_status_t (*fn_20_verify_workspace_bytes_t)(size_t, size_t *);
typedef bobcat_status_t (*fn_21_verify_t)(const bobcat_context_t *, const bobcat_verify_policy_t *, const bobcat_evidence_t *, const bobcat_candidate_t *, size_t, bobcat_rw_t, bobcat_verify_result_t *);
typedef bobcat_status_t (*fn_22_rs1b_workspace_bytes_t)(const bobcat_rs1b_params_t *, size_t, size_t *);
typedef bobcat_status_t (*fn_23_rs1b_encode_t)(const bobcat_context_t *, const bobcat_rs1b_params_t *, size_t, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_24_rs1b_decode_t)(const bobcat_context_t *, const bobcat_rs1b_params_t *, size_t, bobcat_ro_t, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_hard_result_t *, size_t);
typedef bobcat_status_t (*fn_25_rs1b_decode_soft_t)(const bobcat_context_t *, const bobcat_rs1b_params_t *, const bobcat_rx_t *, size_t, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *, size_t);
typedef bobcat_status_t (*fn_26_golay_short_workspace_bytes_t)(const bobcat_golay_short_params_t *, size_t *);
typedef bobcat_status_t (*fn_27_golay_short_encode_t)(const bobcat_context_t *, const bobcat_golay_short_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_28_golay_short_decode_t)(const bobcat_context_t *, const bobcat_golay_short_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_hard_result_t *);
typedef bobcat_status_t (*fn_29_golay_short_decode_soft_t)(const bobcat_context_t *, const bobcat_golay_short_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_30_short_decode_batch_t)(const bobcat_context_t *, const bobcat_golay_short_params_t *, const bobcat_rx_t *, size_t, bobcat_rw_t, bobcat_rw_t, bobcat_short_batch_result_t *, bobcat_short_look_t *, size_t);
typedef bobcat_status_t (*fn_31_viterbi_wava_workspace_bytes_t)(const bobcat_viterbi_wava_params_t *, size_t *);
typedef bobcat_status_t (*fn_32_viterbi_wava_encode_t)(const bobcat_context_t *, const bobcat_viterbi_wava_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_33_viterbi_wava_decode_t)(const bobcat_context_t *, const bobcat_viterbi_wava_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_34_mlse_workspace_bytes_t)(const bobcat_mlse_params_t *, size_t *);
typedef bobcat_status_t (*fn_35_mlse_decode_t)(const bobcat_context_t *, const bobcat_mlse_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_36_osd_workspace_bytes_t)(const bobcat_osd_params_t *, size_t *);
typedef bobcat_status_t (*fn_37_osd_encode_t)(const bobcat_context_t *, const bobcat_osd_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_38_osd_decode_t)(const bobcat_context_t *, const bobcat_osd_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_39_ldpc_hf_workspace_bytes_t)(const bobcat_ldpc_hf_params_t *, size_t *);
typedef bobcat_status_t (*fn_40_ldpc_hf_encode_t)(const bobcat_context_t *, const bobcat_ldpc_hf_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_41_ldpc_hf_decode_t)(const bobcat_context_t *, const bobcat_ldpc_hf_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_42_vara_hf_workspace_bytes_t)(const bobcat_vara_hf_params_t *, size_t *);
typedef bobcat_status_t (*fn_43_vara_hf_state_bytes_t)(const bobcat_vara_hf_params_t *, size_t *);
typedef bobcat_status_t (*fn_44_vara_hf_init_t)(const bobcat_context_t *, const bobcat_vara_hf_params_t *, const bobcat_verify_policy_t *, bobcat_rw_t, bobcat_vara_state_t **);
typedef bobcat_status_t (*fn_45_vara_hf_qrn_t)(const bobcat_context_t *, const bobcat_qrn_params_t *, bobcat_ro_t, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_46_vara_hf_control_encode_t)(const bobcat_context_t *, const bobcat_vara_hf_params_t *, const bobcat_round_t *, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_47_vara_hf_control_decode_t)(const bobcat_context_t *, const bobcat_vara_hf_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_round_t *, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_48_vara_hf_encode_t)(const bobcat_context_t *, const bobcat_vara_hf_params_t *, const bobcat_round_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_49_vara_hf_combine_t)(const bobcat_context_t *, bobcat_vara_state_t *, const bobcat_round_t *, const bobcat_rx_t *, bobcat_rw_t);
typedef bobcat_status_t (*fn_50_vara_hf_decode_t)(const bobcat_context_t *, const bobcat_vara_state_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_51_vara_hf_ack_t)(const bobcat_context_t *, const bobcat_vara_state_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_52_adsb_workspace_bytes_t)(const bobcat_adsb_params_t *, size_t *);
typedef bobcat_status_t (*fn_53_adsb_encode_t)(const bobcat_context_t *, const bobcat_adsb_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_54_adsb_decode_t)(const bobcat_context_t *, const bobcat_adsb_params_t *, const bobcat_rx_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_55_ble_workspace_bytes_t)(const bobcat_ble_params_t *, size_t *);
typedef bobcat_status_t (*fn_56_ble_encode_t)(const bobcat_context_t *, const bobcat_ble_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_57_ble_decode_t)(const bobcat_context_t *, const bobcat_ble_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_58_rfid_workspace_bytes_t)(const bobcat_rfid_params_t *, size_t *);
typedef bobcat_status_t (*fn_59_rfid_encode_t)(const bobcat_context_t *, const bobcat_rfid_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_60_rfid_decode_t)(const bobcat_context_t *, const bobcat_rfid_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_61_tpc_workspace_bytes_t)(const bobcat_tpc_params_t *, size_t *);
typedef bobcat_status_t (*fn_62_tpc_encode_t)(const bobcat_context_t *, const bobcat_tpc_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_63_tpc_decode_t)(const bobcat_context_t *, const bobcat_tpc_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t, bobcat_hard_result_t *);
typedef bobcat_status_t (*fn_64_tpc_decode_soft_t)(const bobcat_context_t *, const bobcat_tpc_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);
typedef bobcat_status_t (*fn_65_qr_model2_geometry_t)(const bobcat_qr_model2_params_t *, bobcat_qr_model2_geometry_t *);
typedef bobcat_status_t (*fn_66_qr_model2_encode_t)(const bobcat_context_t *, const bobcat_qr_model2_params_t *, bobcat_ro_t, bobcat_rw_t, bobcat_rw_t);
typedef bobcat_status_t (*fn_67_qr_model2_decode_soft_t)(const bobcat_context_t *, const bobcat_qr_model2_params_t *, const bobcat_rx_t *, bobcat_rw_t, bobcat_rw_t, bobcat_soft_result_t *);

#define BOBCAT_ASSERT_FN(sym, ty) \
    _Static_assert(_Generic(&(sym), ty: 1, default: 0), "ABI signature mismatch: " #sym)

BOBCAT_ASSERT_FN(bobcat_sd_version_string, fn_01_version_string_t);
BOBCAT_ASSERT_FN(bobcat_sd_abi_version, fn_02_abi_version_t);
BOBCAT_ASSERT_FN(bobcat_sd_status_string, fn_03_status_string_t);
BOBCAT_ASSERT_FN(bobcat_sd_isa_name, fn_04_isa_name_t);
BOBCAT_ASSERT_FN(bobcat_sd_detected_isa, fn_05_detected_isa_t);
BOBCAT_ASSERT_FN(bobcat_context_init_abi, fn_06_context_init_abi_t);
BOBCAT_ASSERT_FN(bobcat_sd_workspace_alignment, fn_07_workspace_alignment_t);
BOBCAT_ASSERT_FN(bobcat_workspace_soft_diag, fn_08_workspace_soft_diag_t);
BOBCAT_ASSERT_FN(bobcat_workspace_hard_diag, fn_09_workspace_hard_diag_t);
BOBCAT_ASSERT_FN(bobcat_plan_storage_bytes, fn_10_plan_storage_bytes_t);
BOBCAT_ASSERT_FN(bobcat_plan_init, fn_11_plan_init_t);
BOBCAT_ASSERT_FN(bobcat_plan_geometry, fn_12_plan_geometry_t);
BOBCAT_ASSERT_FN(bobcat_plan_encode, fn_13_plan_encode_t);
BOBCAT_ASSERT_FN(bobcat_plan_decode, fn_14_plan_decode_t);
BOBCAT_ASSERT_FN(bobcat_plan_decode_soft, fn_15_plan_decode_soft_t);
BOBCAT_ASSERT_FN(bobcat_verify_policy_init, fn_16_verify_policy_init_t);
BOBCAT_ASSERT_FN(bobcat_quantize, fn_17_quantize_t);
BOBCAT_ASSERT_FN(bobcat_llr_accumulate, fn_18_llr_accumulate_t);
BOBCAT_ASSERT_FN(bobcat_llr_finalize_i8, fn_19_llr_finalize_i8_t);
BOBCAT_ASSERT_FN(bobcat_verify_workspace_bytes, fn_20_verify_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_verify, fn_21_verify_t);
BOBCAT_ASSERT_FN(bobcat_rs1b_workspace_bytes, fn_22_rs1b_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_rs1b_encode, fn_23_rs1b_encode_t);
BOBCAT_ASSERT_FN(bobcat_rs1b_decode, fn_24_rs1b_decode_t);
BOBCAT_ASSERT_FN(bobcat_rs1b_decode_soft, fn_25_rs1b_decode_soft_t);
BOBCAT_ASSERT_FN(bobcat_golay_short_workspace_bytes, fn_26_golay_short_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_golay_short_encode, fn_27_golay_short_encode_t);
BOBCAT_ASSERT_FN(bobcat_golay_short_decode, fn_28_golay_short_decode_t);
BOBCAT_ASSERT_FN(bobcat_golay_short_decode_soft, fn_29_golay_short_decode_soft_t);
BOBCAT_ASSERT_FN(bobcat_short_decode_batch, fn_30_short_decode_batch_t);
BOBCAT_ASSERT_FN(bobcat_viterbi_wava_workspace_bytes, fn_31_viterbi_wava_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_viterbi_wava_encode, fn_32_viterbi_wava_encode_t);
BOBCAT_ASSERT_FN(bobcat_viterbi_wava_decode, fn_33_viterbi_wava_decode_t);
BOBCAT_ASSERT_FN(bobcat_mlse_workspace_bytes, fn_34_mlse_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_mlse_decode, fn_35_mlse_decode_t);
BOBCAT_ASSERT_FN(bobcat_osd_workspace_bytes, fn_36_osd_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_osd_encode, fn_37_osd_encode_t);
BOBCAT_ASSERT_FN(bobcat_osd_decode, fn_38_osd_decode_t);
BOBCAT_ASSERT_FN(bobcat_ldpc_hf_workspace_bytes, fn_39_ldpc_hf_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_ldpc_hf_encode, fn_40_ldpc_hf_encode_t);
BOBCAT_ASSERT_FN(bobcat_ldpc_hf_decode, fn_41_ldpc_hf_decode_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_workspace_bytes, fn_42_vara_hf_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_state_bytes, fn_43_vara_hf_state_bytes_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_init, fn_44_vara_hf_init_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_qrn, fn_45_vara_hf_qrn_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_control_encode, fn_46_vara_hf_control_encode_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_control_decode, fn_47_vara_hf_control_decode_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_encode, fn_48_vara_hf_encode_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_combine, fn_49_vara_hf_combine_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_decode, fn_50_vara_hf_decode_t);
BOBCAT_ASSERT_FN(bobcat_vara_hf_ack, fn_51_vara_hf_ack_t);
BOBCAT_ASSERT_FN(bobcat_adsb_workspace_bytes, fn_52_adsb_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_adsb_encode, fn_53_adsb_encode_t);
BOBCAT_ASSERT_FN(bobcat_adsb_decode, fn_54_adsb_decode_t);
BOBCAT_ASSERT_FN(bobcat_ble_workspace_bytes, fn_55_ble_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_ble_encode, fn_56_ble_encode_t);
BOBCAT_ASSERT_FN(bobcat_ble_decode, fn_57_ble_decode_t);
BOBCAT_ASSERT_FN(bobcat_rfid_workspace_bytes, fn_58_rfid_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_rfid_encode, fn_59_rfid_encode_t);
BOBCAT_ASSERT_FN(bobcat_rfid_decode, fn_60_rfid_decode_t);
BOBCAT_ASSERT_FN(bobcat_tpc_workspace_bytes, fn_61_tpc_workspace_bytes_t);
BOBCAT_ASSERT_FN(bobcat_tpc_encode, fn_62_tpc_encode_t);
BOBCAT_ASSERT_FN(bobcat_tpc_decode, fn_63_tpc_decode_t);
BOBCAT_ASSERT_FN(bobcat_tpc_decode_soft, fn_64_tpc_decode_soft_t);
BOBCAT_ASSERT_FN(bobcat_qr_model2_geometry, fn_65_qr_model2_geometry_t);
BOBCAT_ASSERT_FN(bobcat_qr_model2_encode, fn_66_qr_model2_encode_t);
BOBCAT_ASSERT_FN(bobcat_qr_model2_decode_soft, fn_67_qr_model2_decode_soft_t);

#undef BOBCAT_ASSERT_FN

typedef struct {
    fn_01_version_string_t version_string;
    fn_02_abi_version_t abi_version;
    fn_03_status_string_t status_string;
    fn_04_isa_name_t isa_name;
    fn_05_detected_isa_t detected_isa;
    fn_06_context_init_abi_t context_init_abi;
    fn_07_workspace_alignment_t workspace_alignment;
    fn_08_workspace_soft_diag_t workspace_soft_diag;
    fn_09_workspace_hard_diag_t workspace_hard_diag;
    fn_10_plan_storage_bytes_t plan_storage_bytes;
    fn_11_plan_init_t plan_init;
    fn_12_plan_geometry_t plan_geometry;
    fn_13_plan_encode_t plan_encode;
    fn_14_plan_decode_t plan_decode;
    fn_15_plan_decode_soft_t plan_decode_soft;
    fn_16_verify_policy_init_t verify_policy_init;
    fn_17_quantize_t quantize;
    fn_18_llr_accumulate_t llr_accumulate;
    fn_19_llr_finalize_i8_t llr_finalize_i8;
    fn_20_verify_workspace_bytes_t verify_workspace_bytes;
    fn_21_verify_t verify;
    fn_22_rs1b_workspace_bytes_t rs1b_workspace_bytes;
    fn_23_rs1b_encode_t rs1b_encode;
    fn_24_rs1b_decode_t rs1b_decode;
    fn_25_rs1b_decode_soft_t rs1b_decode_soft;
    fn_26_golay_short_workspace_bytes_t golay_short_workspace_bytes;
    fn_27_golay_short_encode_t golay_short_encode;
    fn_28_golay_short_decode_t golay_short_decode;
    fn_29_golay_short_decode_soft_t golay_short_decode_soft;
    fn_30_short_decode_batch_t short_decode_batch;
    fn_31_viterbi_wava_workspace_bytes_t viterbi_wava_workspace_bytes;
    fn_32_viterbi_wava_encode_t viterbi_wava_encode;
    fn_33_viterbi_wava_decode_t viterbi_wava_decode;
    fn_34_mlse_workspace_bytes_t mlse_workspace_bytes;
    fn_35_mlse_decode_t mlse_decode;
    fn_36_osd_workspace_bytes_t osd_workspace_bytes;
    fn_37_osd_encode_t osd_encode;
    fn_38_osd_decode_t osd_decode;
    fn_39_ldpc_hf_workspace_bytes_t ldpc_hf_workspace_bytes;
    fn_40_ldpc_hf_encode_t ldpc_hf_encode;
    fn_41_ldpc_hf_decode_t ldpc_hf_decode;
    fn_42_vara_hf_workspace_bytes_t vara_hf_workspace_bytes;
    fn_43_vara_hf_state_bytes_t vara_hf_state_bytes;
    fn_44_vara_hf_init_t vara_hf_init;
    fn_45_vara_hf_qrn_t vara_hf_qrn;
    fn_46_vara_hf_control_encode_t vara_hf_control_encode;
    fn_47_vara_hf_control_decode_t vara_hf_control_decode;
    fn_48_vara_hf_encode_t vara_hf_encode;
    fn_49_vara_hf_combine_t vara_hf_combine;
    fn_50_vara_hf_decode_t vara_hf_decode;
    fn_51_vara_hf_ack_t vara_hf_ack;
    fn_52_adsb_workspace_bytes_t adsb_workspace_bytes;
    fn_53_adsb_encode_t adsb_encode;
    fn_54_adsb_decode_t adsb_decode;
    fn_55_ble_workspace_bytes_t ble_workspace_bytes;
    fn_56_ble_encode_t ble_encode;
    fn_57_ble_decode_t ble_decode;
    fn_58_rfid_workspace_bytes_t rfid_workspace_bytes;
    fn_59_rfid_encode_t rfid_encode;
    fn_60_rfid_decode_t rfid_decode;
    fn_61_tpc_workspace_bytes_t tpc_workspace_bytes;
    fn_62_tpc_encode_t tpc_encode;
    fn_63_tpc_decode_t tpc_decode;
    fn_64_tpc_decode_soft_t tpc_decode_soft;
    fn_65_qr_model2_geometry_t qr_model2_geometry;
    fn_66_qr_model2_encode_t qr_model2_encode;
    fn_67_qr_model2_decode_soft_t qr_model2_decode_soft;
} BobcatFnTable;

static BobcatFnTable g_fn;
static int g_fn_bound = 0;

/* --------------------------------------------------------------------------
 * Compile-time struct & 26-symbol BOBCAT_2.0 Bit-FEC ABI verification
 * -------------------------------------------------------------------------- */

_Static_assert(sizeof(bobcat_effort_t) == 4, "bobcat_effort_t size");
_Static_assert(sizeof(bobcat_decode_opts_t) == 16 + 4 * sizeof(void *), "bobcat_decode_opts_t size");
_Static_assert(offsetof(bobcat_decode_opts_t, verify_cb) == 16, "bobcat_decode_opts_t verify_cb offset");
_Static_assert(sizeof(bobcat_diag_t) == 24, "bobcat_diag_t size");

_Static_assert(sizeof(bobcat_plan_info_t) == 40, "bobcat_plan_info_t size");

typedef uint32_t (*fec_01_abi_version_t)(void);
typedef const char *(*fec_02_version_string_t)(void);
typedef bobcat_isa_t (*fec_03_detected_isa_t)(void);
typedef const char *(*fec_04_isa_name_t)(bobcat_isa_t);
typedef const char *(*fec_05_status_string_t)(bobcat_status_t);
typedef size_t (*fec_06_workspace_alignment_t)(void);
typedef bool (*fec_07_params_valid_t)(uint32_t, uint32_t);
typedef uint64_t (*fec_08_wire_fingerprint_t)(uint32_t, uint32_t);
typedef size_t (*fec_09_plan_bytes_t)(uint32_t, uint32_t);
typedef bobcat_status_t (*fec_10_fec_plan_init_t)(uint32_t, uint32_t, void *, size_t);
typedef bobcat_status_t (*fec_11_plan_info_t)(const void *, bobcat_plan_info_t *);
typedef bobcat_status_t (*fec_12_encode_with_plan_t)(const void *, const uint8_t *, uint8_t *);
typedef bobcat_status_t (*fec_13_decode_soft_with_plan_t)(const void *, const int8_t *, const bobcat_decode_opts_t *, void *, size_t, uint8_t *, bobcat_diag_t *);
typedef bobcat_status_t (*fec_14_decode_soft_q8_with_plan_t)(const void *, const int16_t *, const bobcat_decode_opts_t *, void *, size_t, uint8_t *, bobcat_diag_t *);
typedef size_t (*fec_15_scratch_bytes_t)(uint32_t, uint32_t, bobcat_effort_t, uint32_t);
typedef bobcat_status_t (*fec_16_encode_t)(uint32_t, uint32_t, const uint8_t *, uint8_t *);
typedef bobcat_status_t (*fec_17_decode_soft_t)(uint32_t, uint32_t, const int8_t *, const bobcat_decode_opts_t *, void *, size_t, uint8_t *, bobcat_diag_t *);
typedef bobcat_status_t (*fec_18_decode_soft_q8_t)(uint32_t, uint32_t, const int16_t *, const bobcat_decode_opts_t *, void *, size_t, uint8_t *, bobcat_diag_t *);
typedef bobcat_status_t (*fec_19_decode_hard_t)(uint32_t, uint32_t, const uint8_t *, const bobcat_decode_opts_t *, void *, size_t, uint8_t *, bobcat_diag_t *);
typedef int8_t (*fec_20_boxplus_q4_i8_t)(int8_t, int8_t);
typedef bobcat_status_t (*fec_21_boxplus_q4_array_t)(const int8_t *, const int8_t *, size_t, int8_t *);
typedef bobcat_status_t (*fec_22_combine_xor_q4_t)(uint32_t, const int8_t *, const int8_t *, const uint8_t *, int8_t *);
typedef bobcat_status_t (*fec_23_glare_filter_q4_t)(const int16_t *, const uint8_t *, size_t, int8_t *);
typedef bobcat_status_t (*fec_24_glare_filter_quads224_q4_t)(const int16_t *, const uint8_t *, uint32_t, int8_t *);
typedef bobcat_status_t (*fec_25_sip40_seal_t)(uint32_t, uint32_t, uint32_t, const uint8_t *, const uint8_t *, const uint8_t *, uint8_t *);
typedef bobcat_status_t (*fec_26_sip40_open_t)(uint32_t, uint32_t, uint32_t, const uint8_t *, const uint8_t *, const uint8_t *, uint8_t *);

#define BOBCAT_ASSERT_FEC_FN(sym, ty) \
    _Static_assert(_Generic(&(sym), ty: 1, default: 0), "BOBCAT_2.0 ABI signature mismatch: " #sym)

BOBCAT_ASSERT_FEC_FN(bobcat_abi_version, fec_01_abi_version_t);
BOBCAT_ASSERT_FEC_FN(bobcat_version_string, fec_02_version_string_t);
BOBCAT_ASSERT_FEC_FN(bobcat_detected_isa, fec_03_detected_isa_t);
BOBCAT_ASSERT_FEC_FN(bobcat_isa_name, fec_04_isa_name_t);
BOBCAT_ASSERT_FEC_FN(bobcat_status_string, fec_05_status_string_t);
BOBCAT_ASSERT_FEC_FN(bobcat_workspace_alignment, fec_06_workspace_alignment_t);
BOBCAT_ASSERT_FEC_FN(bobcat_params_valid, fec_07_params_valid_t);
BOBCAT_ASSERT_FEC_FN(bobcat_wire_fingerprint, fec_08_wire_fingerprint_t);
BOBCAT_ASSERT_FEC_FN(bobcat_plan_bytes, fec_09_plan_bytes_t);
BOBCAT_ASSERT_FEC_FN(bobcat_fec_plan_init, fec_10_fec_plan_init_t);
BOBCAT_ASSERT_FEC_FN(bobcat_plan_info, fec_11_plan_info_t);
BOBCAT_ASSERT_FEC_FN(bobcat_encode_with_plan, fec_12_encode_with_plan_t);
BOBCAT_ASSERT_FEC_FN(bobcat_decode_soft_with_plan, fec_13_decode_soft_with_plan_t);
BOBCAT_ASSERT_FEC_FN(bobcat_decode_soft_q8_with_plan, fec_14_decode_soft_q8_with_plan_t);
BOBCAT_ASSERT_FEC_FN(bobcat_scratch_bytes, fec_15_scratch_bytes_t);
BOBCAT_ASSERT_FEC_FN(bobcat_encode, fec_16_encode_t);
BOBCAT_ASSERT_FEC_FN(bobcat_decode_soft, fec_17_decode_soft_t);
BOBCAT_ASSERT_FEC_FN(bobcat_decode_soft_q8, fec_18_decode_soft_q8_t);
BOBCAT_ASSERT_FEC_FN(bobcat_decode_hard, fec_19_decode_hard_t);
BOBCAT_ASSERT_FEC_FN(bobcat_boxplus_q4_i8, fec_20_boxplus_q4_i8_t);
BOBCAT_ASSERT_FEC_FN(bobcat_boxplus_q4_array, fec_21_boxplus_q4_array_t);
BOBCAT_ASSERT_FEC_FN(bobcat_combine_xor_q4, fec_22_combine_xor_q4_t);
BOBCAT_ASSERT_FEC_FN(bobcat_glare_filter_q4, fec_23_glare_filter_q4_t);
BOBCAT_ASSERT_FEC_FN(bobcat_glare_filter_quads224_q4, fec_24_glare_filter_quads224_q4_t);
BOBCAT_ASSERT_FEC_FN(bobcat_sip40_seal, fec_25_sip40_seal_t);
BOBCAT_ASSERT_FEC_FN(bobcat_sip40_open, fec_26_sip40_open_t);

#undef BOBCAT_ASSERT_FEC_FN

typedef struct {
    fec_01_abi_version_t abi_version;
    fec_02_version_string_t version_string;
    fec_03_detected_isa_t detected_isa;
    fec_04_isa_name_t isa_name;
    fec_05_status_string_t status_string;
    fec_06_workspace_alignment_t workspace_alignment;
    fec_07_params_valid_t params_valid;
    fec_08_wire_fingerprint_t wire_fingerprint;
    fec_09_plan_bytes_t plan_bytes;
    fec_10_fec_plan_init_t fec_plan_init;
    fec_11_plan_info_t plan_info;
    fec_12_encode_with_plan_t encode_with_plan;
    fec_13_decode_soft_with_plan_t decode_soft_with_plan;
    fec_14_decode_soft_q8_with_plan_t decode_soft_q8_with_plan;
    fec_15_scratch_bytes_t scratch_bytes;
    fec_16_encode_t encode;
    fec_17_decode_soft_t decode_soft;
    fec_18_decode_soft_q8_t decode_soft_q8;
    fec_19_decode_hard_t decode_hard;
    fec_20_boxplus_q4_i8_t boxplus_q4_i8;
    fec_21_boxplus_q4_array_t boxplus_q4_array;
    fec_22_combine_xor_q4_t combine_xor_q4;
    fec_23_glare_filter_q4_t glare_filter_q4;
    fec_24_glare_filter_quads224_q4_t glare_filter_quads224_q4;
    fec_25_sip40_seal_t sip40_seal;
    fec_26_sip40_open_t sip40_open;
} BobcatFecFnTable;

static BobcatFecFnTable g_fec_fn;
static int g_fec_fn_bound = 0;

static PyObject *g_exc_base = NULL;
static PyObject *g_exc_rejected = NULL;
static PyObject *g_exc_uncorrectable = NULL;
static PyObject *g_exc_invalid_arg = NULL;
static PyObject *g_exc_unsupported = NULL;
static PyObject *g_exc_state = NULL;
static PyObject *g_exc_budget = NULL;

static int ensure_fec_bound(void) {
    if (!g_fec_fn_bound) {
        PyErr_SetString(PyExc_RuntimeError, "bobcat BOBCAT_2.0 FEC function table is not bound");
        return -1;
    }
    return 0;
}

static int ensure_bound(void) {
    if (!g_fn_bound) {
        PyErr_SetString(PyExc_RuntimeError, "bobcat native function table is not bound");
        return -1;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * Error helpers & integer parsing
 * -------------------------------------------------------------------------- */

static PyObject *exc_class_for_status(bobcat_status_t st) {
    switch (st) {
        case BOBCAT_ERR_REJECTED_UNVERIFIED:
            return g_exc_rejected ? g_exc_rejected : PyExc_RuntimeError;
        case BOBCAT_ERR_BUDGET_EXHAUSTED:
            return g_exc_budget ? g_exc_budget : (g_exc_rejected ? g_exc_rejected : PyExc_RuntimeError);
        case BOBCAT_ERR_UNCORRECTABLE:
            return g_exc_uncorrectable ? g_exc_uncorrectable : PyExc_RuntimeError;
        case BOBCAT_ERR_INVALID_ARG:
        case BOBCAT_ERR_BUFFER_TOO_SMALL:
        case BOBCAT_ERR_WORKSPACE_TOO_SMALL:
        case BOBCAT_ERR_UNALIGNED_WORKSPACE:
        case BOBCAT_ERR_OVERLAP:
            return g_exc_invalid_arg ? g_exc_invalid_arg : PyExc_ValueError;
        case BOBCAT_ERR_UNSUPPORTED_ISA:
        case BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED:
        case BOBCAT_ERR_UNSUPPORTED_PROFILE:
        case BOBCAT_ERR_ABI_MISMATCH:
            return g_exc_unsupported ? g_exc_unsupported : PyExc_RuntimeError;
        default:
            return g_exc_state ? g_exc_state : PyExc_RuntimeError;
    }
}

static PyObject *raise_bobcat_status(bobcat_status_t st, const char *detail) {
    PyObject *cls = exc_class_for_status(st);
    const char *st_str = (g_fec_fn_bound && g_fec_fn.status_string)
        ? g_fec_fn.status_string(st)
        : ((g_fn_bound && g_fn.status_string) ? g_fn.status_string(st) : "BOBCAT_ERR");
    PyObject *msg = (detail != NULL && detail[0] != 0)
        ? PyUnicode_FromFormat("%s (%d): %s", st_str, (int)st, detail)
        : PyUnicode_FromFormat("%s (%d)", st_str, (int)st);
    if (msg == NULL) {
        return NULL;
    }
    PyObject *inst = PyObject_CallOneArg(cls, msg);
    Py_DECREF(msg);
    if (inst == NULL) {
        return NULL;
    }
    PyObject *code_obj = PyLong_FromLong((long)st);
    if (code_obj == NULL || PyObject_SetAttrString(inst, "status", code_obj) < 0) {
        Py_XDECREF(code_obj);
        Py_DECREF(inst);
        return NULL;
    }
    Py_DECREF(code_obj);
    PyErr_SetObject(cls, inst);
    Py_DECREF(inst);
    return NULL;
}

static int parse_u32_strict(PyObject *obj, uint32_t *out, const char *name) {
    if (PyBool_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be int, not bool", name);
        return -1;
    }
    int overflow = 0;
    long long v = 0;
    if (PyLong_Check(obj)) {
        v = PyLong_AsLongLongAndOverflow(obj, &overflow);
    } else {
        PyObject *idx = PyNumber_Index(obj);
        if (idx == NULL) {
            return -1;
        }
        v = PyLong_AsLongLongAndOverflow(idx, &overflow);
        Py_DECREF(idx);
    }
    if (v == -1 && PyErr_Occurred()) {
        return -1;
    }
    if (overflow != 0 || v < 0 || (unsigned long long)v > 0xFFFFFFFFULL) {
        PyErr_Format(PyExc_ValueError, "%s out of uint32 range", name);
        return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

static int parse_i32_strict(PyObject *obj, int32_t *out, const char *name) {
    if (PyBool_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be int, not bool", name);
        return -1;
    }
    PyObject *idx = PyNumber_Index(obj);
    if (idx == NULL) {
        return -1;
    }
    int overflow = 0;
    long long v = PyLong_AsLongLongAndOverflow(idx, &overflow);
    Py_DECREF(idx);
    if (v == -1 && PyErr_Occurred()) {
        return -1;
    }
    if (overflow != 0 || v < INT32_MIN || v > INT32_MAX) {
        PyErr_Format(PyExc_ValueError, "%s out of int32 range", name);
        return -1;
    }
    *out = (int32_t)v;
    return 0;
}

static int parse_size_strict(PyObject *obj, size_t *out, const char *name) {
    if (PyBool_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be int, not bool", name);
        return -1;
    }
    PyObject *idx = PyNumber_Index(obj);
    if (idx == NULL) {
        return -1;
    }
    Py_ssize_t v = PyLong_AsSsize_t(idx);
    Py_DECREF(idx);
    if (v == -1 && PyErr_Occurred()) {
        return -1;
    }
    if (v < 0) {
        PyErr_Format(PyExc_ValueError, "%s must be >= 0", name);
        return -1;
    }
    *out = (size_t)v;
    return 0;
}

static void *alloc_aligned_64(size_t nbytes) {
    size_t sz = (nbytes == 0u) ? 64u : ((nbytes + 63u) & ~(size_t)63u);
    void *ptr = NULL;
    if (bc_aligned_alloc_raw(&ptr, sz) != 0 || ptr == NULL) {
        PyErr_NoMemory();
        return NULL;
    }
    memset(ptr, 0, sz);
    return ptr;
}

/* --------------------------------------------------------------------------
 * Overflow-checked size arithmetic & intrinsic BOBCAT_SOFT_DECISION_1.0 buffer dimensions
 * -------------------------------------------------------------------------- */

static int checked_mul_sz(size_t a, size_t b, size_t *out) {
    if (a != 0u && b > SIZE_MAX / a) {
        return 0;
    }
    *out = a * b;
    return 1;
}

static uint32_t popcount_u64_swar(uint64_t x) {
    x = x - ((x >> 1u) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2u) & 0x3333333333333333ULL);
    x = (x + (x >> 4u)) & 0x0F0F0F0F0F0F0F0FULL;
    return (uint32_t)((x * 0x0101010101010101ULL) >> 56u);
}

static size_t count_kept_coded_bits_c(uint32_t total_steps, uint32_t period, uint64_t puncture) {
    const uint64_t raw_bits = 2ULL * (uint64_t)total_steps;
    const uint64_t full_periods = raw_bits / (uint64_t)period;
    const uint32_t rem_bits = (uint32_t)(raw_bits % (uint64_t)period);
    const uint64_t period_mask = (period == 64u) ? ~0ULL : ((1ULL << period) - 1ULL);
    const uint64_t ones_per = (uint64_t)popcount_u64_swar(puncture & period_mask);
    const uint64_t rem_mask = (rem_bits == 0u) ? 0ULL : (puncture & ((1ULL << rem_bits) - 1ULL));
    return (size_t)(full_periods * ones_per + (uint64_t)popcount_u64_swar(rem_mask));
}

static int golay_short_dims(
    uint32_t profile,
    uint32_t copies,
    size_t *out_data_bytes,
    size_t *out_cw_bytes,
    size_t *out_cw_bits) {
    static const uint8_t kDBytes[11] = { 0u, 2u, 3u, 3u, 2u, 2u, 7u, 2u, 1u, 1u, 1u };
    static const uint8_t kOBytes[11] = { 0u, 3u, 4u, 4u, 2u, 7u, 8u, 8u, 2u, 2u, 3u };
    static const uint8_t kOBits[11]  = { 0u, 24u, 31u, 32u, 15u, 54u, 64u, 64u, 16u, 15u, 18u };
    if (profile < 1u || profile > 10u) {
        return 0;
    }
    if (profile == BOBCAT_SHORT_QR_FORMAT || profile == BOBCAT_SHORT_QR_VERSION) {
        if (copies > 2u) {
            return 0;
        }
        const size_t eff_copies = (copies == 0u) ? 1u : (size_t)copies;
        const size_t bits = (size_t)kOBits[profile] * eff_copies;
        *out_data_bytes = 1u;
        *out_cw_bits = bits;
        *out_cw_bytes = (bits + 7u) / 8u;
        return 1;
    }
    if (copies > 1u) {
        return -1;
    }
    *out_data_bytes = (size_t)kDBytes[profile];
    *out_cw_bytes = (size_t)kOBytes[profile];
    *out_cw_bits = (size_t)kOBits[profile];
    return 1;
}

static int viterbi_dims(
    const bobcat_viterbi_wava_params_t *p,
    int require_ccsds,
    size_t *out_user_bytes,
    size_t *out_coded_bytes,
    size_t *out_coded_bits) {
    if (p->constraint < 3u || p->constraint > 9u ||
        p->period < 1u || p->period > 64u ||
        p->data_bits < 1u || p->data_bits > BOBCAT_MAX_OBSERVATIONS) {
        return 0;
    }
    if (require_ccsds && p->profile != BOBCAT_TRELLIS_CCSDS_RS) {
        return 0;
    }
    size_t user_bytes = 0u;
    if (p->profile == BOBCAT_TRELLIS_RAW) {
        user_bytes = ((size_t)p->data_bits + 7u) / 8u;
    } else if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
        if (p->data_bits != 240u) {
            return 0;
        }
        user_bytes = 28u;
    } else if (p->profile == BOBCAT_TRELLIS_CCSDS_RS) {
        if (p->interleave < 1u || p->interleave > 5u ||
            p->data_bits != 2040u * p->interleave) {
            return 0;
        }
        user_bytes = 223u * (size_t)p->interleave;
    } else {
        return 0;
    }
    const uint32_t total_steps = (p->termination == BOBCAT_ZERO_TAIL)
        ? (p->data_bits + (p->constraint - 1u))
        : p->data_bits;
    const size_t coded_bits = count_kept_coded_bits_c(total_steps, p->period, p->puncture);
    if (coded_bits == 0u || coded_bits > BOBCAT_MAX_OBSERVATIONS) {
        return 0;
    }
    *out_user_bytes = user_bytes;
    *out_coded_bits = coded_bits;
    *out_coded_bytes = (coded_bits + 7u) / 8u;
    return 1;
}

static int mlse_dims(const bobcat_mlse_params_t *p, size_t *out_data_bytes, size_t *out_coded_obs) {
    if ((p->line_code != BOBCAT_FM0 && p->line_code != BOBCAT_MILLER) ||
        p->data_bits < 1u || p->data_bits > 2048u) {
        return 0;
    }
    *out_data_bytes = ((size_t)p->data_bits + 7u) / 8u;
    *out_coded_obs = 2u * (size_t)p->data_bits;
    return 1;
}

static int osd_dims(
    const bobcat_osd_params_t *p,
    size_t *out_data_bytes,
    size_t *out_cw_bytes,
    size_t *out_n_bits,
    size_t *out_gen_bytes,
    int *out_need_gen) {
    if (p->profile > BOBCAT_OSD_IL2P15) {
        return 0;
    }
    uint32_t eff_n = p->n;
    uint32_t eff_k = p->k;
    if (p->profile != BOBCAT_OSD_CUSTOM) {
        uint32_t pre_n = 0u, pre_k = 0u;
        if (p->profile == BOBCAT_OSD_QR1H) { pre_n = 208u; pre_k = 72u; }
        else if (p->profile == BOBCAT_OSD_QR2H) { pre_n = 352u; pre_k = 128u; }
        else if (p->profile == BOBCAT_OSD_EBCH128) { pre_n = 128u; pre_k = 64u; }
        else if (p->profile == BOBCAT_OSD_IL2P15) { pre_n = 120u; pre_k = 104u; }
        if (eff_n == 0u && eff_k == 0u) {
            eff_n = pre_n;
            eff_k = pre_k;
        } else if (eff_n != pre_n || eff_k != pre_k) {
            return -1;
        }
    } else if (eff_k < 1u || eff_k >= eff_n || eff_n > 512u) {
        return -1;
    }
    const size_t cw_bytes = ((size_t)eff_n + 7u) / 8u;
    *out_data_bytes = ((size_t)eff_k + 7u) / 8u;
    *out_cw_bytes = cw_bytes;
    *out_n_bits = (size_t)eff_n;
    *out_need_gen = (p->profile == BOBCAT_OSD_CUSTOM) ? 1 : 0;
    *out_gen_bytes = (p->profile == BOBCAT_OSD_CUSTOM) ? ((size_t)eff_k * cw_bytes) : 0u;
    return 1;
}

static int ldpc_dims(
    const bobcat_ldpc_hf_params_t *p,
    size_t *out_data_bytes,
    size_t *out_cw_bytes,
    size_t *out_n_wire) {
    static const uint16_t kNWire[23] = {
        0u, 174u, 128u, 128u, 240u, 240u, 128u, 256u, 512u, 112u, 224u, 256u,
        512u, 504u, 2580u, 2048u, 8192u, 256u, 8192u, 2048u, 1472u, 384u, 420u
    };
    static const uint16_t kUBits[23] = {
        0u, 77u, 72u, 77u, 77u, 50u, 64u, 128u, 256u, 56u, 112u, 128u,
        256u, 396u, 2064u, 1024u, 4096u, 112u, 4080u, 1008u, 432u, 112u, 312u
    };
    if (p->graph < 1u || p->graph > 22u) {
        return 0;
    }
    const size_t n_wire = (size_t)kNWire[p->graph];
    const size_t u_bits = (size_t)kUBits[p->graph];
    *out_n_wire = n_wire;
    *out_cw_bytes = (n_wire + 7u) / 8u;
    *out_data_bytes = (u_bits + 7u) / 8u;
    return 1;
}

static int vara_valid_k(uint32_t k) {
    return (k == 128u || k == 256u || k == 512u || k == 1024u || k == 2048u);
}

static int vara_rv_tx_bits_c(uint32_t k, uint32_t rate, uint32_t rv, size_t *out_tx_bits) {
    if (!vara_valid_k(k) || rate > BOBCAT_RATE_1_4 || rv > (4u - rate)) {
        return 0;
    }
    uint32_t d[5];
    d[0] = (k + 6u) / 7u;
    d[1] = (k + 2u) / 3u;
    d[2] = k;
    d[3] = 2u * k;
    d[4] = 3u * k;
    if (rv == 0u) {
        *out_tx_bits = (size_t)k + (size_t)d[rate];
    } else {
        *out_tx_bits = (size_t)(k >> 2u) + (size_t)(d[rate + rv] - d[rate + rv - 1u]);
    }
    return 1;
}

static int ble_dims(
    const bobcat_ble_params_t *p,
    size_t *out_pdu_bytes,
    size_t *out_chip_bytes,
    size_t *out_chips) {
    if (p->spreading != 2u && p->spreading != 8u) {
        return 0;
    }
    if (p->pdu_bits < 16u || p->pdu_bits > 2056u || (p->pdu_bits & 7u) != 0u) {
        return -1;
    }
    const size_t chips = 296u + (size_t)p->spreading * ((size_t)p->pdu_bits + 27u);
    *out_pdu_bytes = (size_t)(p->pdu_bits >> 3u);
    *out_chips = chips;
    *out_chip_bytes = (chips + 7u) / 8u;
    return 1;
}

static int rfid_dims(const bobcat_rfid_params_t *p, size_t *out_data_bytes, size_t *out_obs_llrs) {
    if (p->profile == BOBCAT_RFID_QUERY) {
        *out_data_bytes = 3u;
        *out_obs_llrs = 22u;
        return 1;
    }
    if (p->profile == BOBCAT_RFID_EPC) {
        *out_data_bytes = 14u;
        *out_obs_llrs = 256u;
        return 1;
    }
    return 0;
}

/* --------------------------------------------------------------------------
 * NativeContext
 * -------------------------------------------------------------------------- */

typedef struct {
    PyObject_HEAD
    bobcat_context_t *ctx;
    int64_t owner_pid;
    bc_rwlock_t rwlock;
    int rwlock_init;
    int initialized;
    int closed;
} NativeContextObj;

static PyTypeObject NativeContextType;

static PyObject *NativeContext_new(PyTypeObject *type, PyObject *Py_UNUSED(args), PyObject *Py_UNUSED(kwds)) {
    NativeContextObj *self = (NativeContextObj *)type->tp_alloc(type, 0);
    if (self == NULL) {
        return NULL;
    }
    self->ctx = NULL;
    self->owner_pid = bc_current_pid();
    self->rwlock_init = 0;
    self->initialized = 0;
    self->closed = 1;
    if (bc_rwlock_init(&self->rwlock) != 0) {
        Py_DECREF(self);
        PyErr_SetString(PyExc_RuntimeError, "rwlock_init failed");
        return NULL;
    }
    self->rwlock_init = 1;
    return (PyObject *)self;
}

static void NativeContext_dealloc(NativeContextObj *self) {
    if (self->owner_pid != bc_current_pid()) {
        bobcat_context_t *detached = self->ctx;
        self->ctx = NULL;
        self->closed = 1;
        self->rwlock_init = 0;
        bc_aligned_free_raw(detached);
        Py_TYPE(self)->tp_free((PyObject *)self);
        return;
    }
    if (self->rwlock_init) {
        bc_rwlock_wrlock(&self->rwlock);
        self->closed = 1;
        bobcat_context_t *detached = self->ctx;
        self->ctx = NULL;
        bc_rwlock_wrunlock(&self->rwlock);
        if (detached != NULL) {
            memset(detached, 0, sizeof(*detached));
            bc_aligned_free_raw(detached);
        }
        bc_rwlock_destroy(&self->rwlock);
        self->rwlock_init = 0;
    } else if (self->ctx != NULL) {
        bobcat_context_t *detached = self->ctx;
        self->ctx = NULL;
        bc_aligned_free_raw(detached);
    }
    Py_TYPE(self)->tp_free((PyObject *)self);
}

struct RawSyncState;
static int bc_ensure_raw_sync_ready(struct RawSyncState **out_sync);

static int NativeContext_init(NativeContextObj *self, PyObject *args, PyObject *kwds) {
    if (self->owner_pid != bc_current_pid()) {
        raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context inherited across fork() cannot be used in child process");
        return -1;
    }
    if (!self->rwlock_init) {
        PyErr_SetString(PyExc_RuntimeError, "Context rwlock uninitialized");
        return -1;
    }
    if (bc_atomic_load_int(&self->initialized) != 0) {
        PyErr_SetString(PyExc_RuntimeError, "Context is already initialized");
        return -1;
    }
    static char *kwlist[] = {"requested_isa", "flags", NULL};
    PyObject *isa_obj = NULL;
    PyObject *flags_obj = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OO", kwlist, &isa_obj, &flags_obj)) {
        return -1;
    }
    if (ensure_bound() < 0) {
        return -1;
    }
    uint32_t req_isa = (uint32_t)BOBCAT_ISA_AUTO;
    uint32_t flags = 0u;
    if (isa_obj != NULL && isa_obj != Py_None && parse_u32_strict(isa_obj, &req_isa, "requested_isa") < 0) {
        return -1;
    }
    if (flags_obj != NULL && flags_obj != Py_None && parse_u32_strict(flags_obj, &flags, "flags") < 0) {
        return -1;
    }
    if (self->owner_pid != bc_current_pid()) {
        raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context inherited across fork() cannot be used in child process");
        return -1;
    }
    /* Eagerly initialize post-fork global raw sync state during child Context construction
     * so subsequent preallocated fast-path encode/decode calls remain strictly 0-alloc. */
    struct RawSyncState *raw_sync_ready = NULL;
    if (bc_ensure_raw_sync_ready(&raw_sync_ready) != 0) {
        raise_bobcat_status(BOBCAT_ERR_INTERNAL, "Failed to initialize post-fork synchronization state");
        return -1;
    }
    bobcat_context_t *c = (bobcat_context_t *)alloc_aligned_64(sizeof(bobcat_context_t));
    if (c == NULL) {
        return -1;
    }
    if (self->owner_pid != bc_current_pid()) {
        bc_aligned_free_raw(c);
        raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context inherited across fork() cannot be used in child process");
        return -1;
    }

    int already_init = 0;
    bobcat_status_t st = BOBCAT_OK;
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_wrlock(&self->rwlock);
    if (self->initialized) {
        already_init = 1;
    } else {
        st = g_fn.context_init_abi(c, (bobcat_isa_t)req_isa, flags, BOBCAT_SD_ABI_VERSION);
        if (st == BOBCAT_OK) {
            self->ctx = c;
            c = NULL;
            bc_atomic_store_int(&self->initialized, 1);
            self->closed = 0;
        }
    }
    bc_rwlock_wrunlock(&self->rwlock);
    Py_END_ALLOW_THREADS

    bc_aligned_free_raw(c);
    if (already_init) {
        PyErr_SetString(PyExc_RuntimeError, "Context is already initialized");
        return -1;
    }
    if (st != BOBCAT_OK) {
        raise_bobcat_status(st, "bobcat_context_init_abi failed");
        return -1;
    }
    return 0;
}

static PyObject *NativeContext_close(NativeContextObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        bobcat_context_t *detached = self->ctx;
        self->ctx = NULL;
        self->closed = 1;
        self->rwlock_init = 0;
        bc_aligned_free_raw(detached);
        Py_RETURN_NONE;
    }
    if (self->rwlock_init) {
        bobcat_context_t *detached = NULL;
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_wrlock(&self->rwlock);
        self->closed = 1;
        detached = self->ctx;
        self->ctx = NULL;
        bc_rwlock_wrunlock(&self->rwlock);
        if (detached != NULL) {
            memset(detached, 0, sizeof(*detached));
            bc_aligned_free_raw(detached);
        }
        Py_END_ALLOW_THREADS
    }
    Py_RETURN_NONE;
}

static PyObject *NativeContext_enter(NativeContextObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context inherited across fork() cannot be used in child process");
    }
    int is_closed = 1;
    if (self->rwlock_init) {
        bc_rwlock_rdlock(&self->rwlock);
        is_closed = self->closed;
        bc_rwlock_rdunlock(&self->rwlock);
    }
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context is closed");
    }
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *NativeContext_exit(NativeContextObj *self, PyObject *args) {
    (void)args;
    return NativeContext_close(self, NULL);
}

static PyObject *NativeContext_get_field(NativeContextObj *self, void *closure) {
    uintptr_t which = (uintptr_t)closure;
    if (self->owner_pid != bc_current_pid()) {
        if (which == 3u) {
            return PyBool_FromLong(1);
        }
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context inherited across fork() cannot be used in child process");
    }
    int is_closed = 1;
    uint32_t val = 0u;
    if (self->rwlock_init) {
        bc_rwlock_rdlock(&self->rwlock);
        is_closed = self->closed;
        if (!is_closed && self->ctx != NULL) {
            if (which == 0u) val = self->ctx->requested_isa;
            else if (which == 1u) val = self->ctx->active_isa;
            else if (which == 2u) val = self->ctx->flags;
        }
        bc_rwlock_rdunlock(&self->rwlock);
    }
    if (which == 3u) {
        return PyBool_FromLong(is_closed);
    }
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context is closed");
    }
    return PyLong_FromUnsignedLong((unsigned long)val);
}

static PyMethodDef NativeContext_methods[] = {
    {"close", (PyCFunction)NativeContext_close, METH_NOARGS, "Close context and free native storage."},
    {"__enter__", (PyCFunction)NativeContext_enter, METH_NOARGS, "Enter context manager."},
    {"__exit__", (PyCFunction)NativeContext_exit, METH_VARARGS, "Exit context manager."},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef NativeContext_getset[] = {
    {"requested_isa", (getter)NativeContext_get_field, NULL, "Requested ISA enum value", (void *)(uintptr_t)0u},
    {"active_isa", (getter)NativeContext_get_field, NULL, "Active ISA enum value", (void *)(uintptr_t)1u},
    {"flags", (getter)NativeContext_get_field, NULL, "Context capability flags", (void *)(uintptr_t)2u},
    {"closed", (getter)NativeContext_get_field, NULL, "True if closed", (void *)(uintptr_t)3u},
    {NULL, NULL, NULL, NULL, NULL}
};

/* Forward declarations for preallocated BatchScratch */
typedef struct NativeResultObj NativeResultObj;
typedef struct NativeHardResultObj NativeHardResultObj;

#define BATCH_REP_HASH_CAP  (BOBCAT_MAX_WORDS * 2u)
#define BATCH_REP_HASH_MASK (BATCH_REP_HASH_CAP - 1u)

typedef struct {
    PyObject *rep_objs[BOBCAT_MAX_WORDS];
    union {
        _Alignas(64) bobcat_soft_result_t soft[BOBCAT_MAX_WORDS];
        _Alignas(64) bobcat_hard_result_t hard[BOBCAT_MAX_WORDS];
    } reps;
    _Alignas(64) bobcat_rx_t rxs[BOBCAT_MAX_WORDS];
    uint32_t rep_seen_gen;
    uint32_t rep_seen_stamp[BATCH_REP_HASH_CAP];
    const void *rep_seen_ptr[BATCH_REP_HASH_CAP];
} BatchScratch;

static int batch_scratch_has_dup_results(BatchScratch *scr, PyObject *const *items, size_t words) {
    scr->rep_seen_gen += 1u;
    if (scr->rep_seen_gen == 0u) {
        memset(scr->rep_seen_stamp, 0, sizeof(scr->rep_seen_stamp));
        scr->rep_seen_gen = 1u;
    }
    const uint32_t gen = scr->rep_seen_gen;
    for (size_t i = 0u; i < words; ++i) {
        const void *p = (const void *)items[i];
        uint64_t h = (uint64_t)(uintptr_t)p;
        h ^= h >> 16u;
        h *= UINT64_C(0x9e3779b97f4a7c15);
        h ^= h >> 32u;
        size_t slot = (size_t)(h & (uint64_t)BATCH_REP_HASH_MASK);
        while (scr->rep_seen_stamp[slot] == gen) {
            if (scr->rep_seen_ptr[slot] == p) {
                return 1;
            }
            slot = (slot + 1u) & BATCH_REP_HASH_MASK;
        }
        scr->rep_seen_stamp[slot] = gen;
        scr->rep_seen_ptr[slot] = p;
    }
    return 0;
}

typedef struct RawSyncState {
    bc_static_mutex_t batch_mu;
    bc_cond_t batch_cv;
    bc_static_mutex_t ws_mu;
} RawSyncState;

static RawSyncState g_raw_sync_initial = {
    BC_STATIC_MUTEX_INIT,
    BC_STATIC_COND_INIT,
    BC_STATIC_MUTEX_INIT,
};
static RawSyncState *g_raw_sync = &g_raw_sync_initial;

#define RAW_BATCH_POOL_SLOTS 16
static _Alignas(64) BatchScratch g_raw_batch_pool[RAW_BATCH_POOL_SLOTS];
static uint32_t g_raw_batch_free_mask = (1u << RAW_BATCH_POOL_SLOTS) - 1u;

static int first_free_raw_pool_slot(uint32_t mask) {
    for (int i = 0; i < RAW_BATCH_POOL_SLOTS; ++i) {
        if ((mask & (1u << (unsigned)i)) != 0u) {
            return i;
        }
    }
    return -1;
}

/* --------------------------------------------------------------------------
 * Unified workspace address-range exclusion registry (native + raw memoryview)
 * -------------------------------------------------------------------------- */

enum {
    LOCK_OK = 0,
    LOCK_CTX_CLOSED = 1,
    LOCK_WS_CLOSED = 2,
    LOCK_STATE_CLOSED = 3,
    LOCK_WS_OVERLAP = 4,
    LOCK_WS_OVERFLOW = 5,
    LOCK_WS_REGISTRY_FULL = 6,
    LOCK_PLAN_CLOSED = 7,
    LOCK_CTX_FORKED = 8,
    LOCK_WS_FORKED = 9,
    LOCK_STATE_FORKED = 10,
    LOCK_PLAN_FORKED = 11,
    LOCK_SYNC_INIT_FAILED = 12
};

#define RAW_WS_REGISTRY_SLOTS 256

typedef struct {
    uintptr_t lo;
    uintptr_t hi;
    int active;
} RawWsClaim;

static RawWsClaim g_raw_ws_claims[RAW_WS_REGISTRY_SLOTS];

static int raw_ws_try_claim_nogil(const void *buf, size_t len, int *out_slot) {
    *out_slot = -1;
    if (len == 0u || buf == NULL) {
        return LOCK_OK;
    }
    const uintptr_t lo = (uintptr_t)buf;
    const uintptr_t hi = lo + len;
    if (hi < lo) {
        return LOCK_WS_OVERFLOW;
    }
    RawSyncState *sync = NULL;
    if (bc_ensure_raw_sync_ready(&sync) != 0) {
        return LOCK_SYNC_INIT_FAILED;
    }
    bc_static_mutex_lock(&sync->ws_mu);
    int free_slot = -1;
    for (int i = 0; i < RAW_WS_REGISTRY_SLOTS; ++i) {
        if (g_raw_ws_claims[i].active) {
            if (lo < g_raw_ws_claims[i].hi && g_raw_ws_claims[i].lo < hi) {
                bc_static_mutex_unlock(&sync->ws_mu);
                return LOCK_WS_OVERLAP;
            }
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }
    if (free_slot < 0) {
        bc_static_mutex_unlock(&sync->ws_mu);
        return LOCK_WS_REGISTRY_FULL;
    }
    g_raw_ws_claims[free_slot].lo = lo;
    g_raw_ws_claims[free_slot].hi = hi;
    g_raw_ws_claims[free_slot].active = 1;
    bc_static_mutex_unlock(&sync->ws_mu);
    *out_slot = free_slot;
    return LOCK_OK;
}

static void raw_ws_release(int slot) {
    if (slot >= 0 && slot < RAW_WS_REGISTRY_SLOTS) {
        RawSyncState *sync = NULL;
        if (bc_ensure_raw_sync_ready(&sync) != 0) {
            return;
        }
        bc_static_mutex_lock(&sync->ws_mu);
        g_raw_ws_claims[slot].active = 0;
        g_raw_ws_claims[slot].lo = 0u;
        g_raw_ws_claims[slot].hi = 0u;
        bc_static_mutex_unlock(&sync->ws_mu);
    }
}

#if !defined(_WIN32)
static void bc_after_fork_child(void) {
    /* Async-signal-safe only: update cached PID and mark global sync state for fresh child allocation. */
    __atomic_store_n(&g_cached_pid, (int64_t)getpid(), __ATOMIC_RELEASE);
    __atomic_store_n(&g_raw_sync_state, 1, __ATOMIC_RELEASE);
}

static int bc_ensure_raw_sync_ready(RawSyncState **out_sync) {
    int st = __atomic_load_n(&g_raw_sync_state, __ATOMIC_ACQUIRE);
    if (__builtin_expect(st == 0, 1)) {
        *out_sync = __atomic_load_n(&g_raw_sync, __ATOMIC_ACQUIRE);
        return (*out_sync != NULL) ? 0 : -1;
    }
    for (;;) {
        int expected = 1;
        if (__atomic_compare_exchange_n(
                &g_raw_sync_state, &expected, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            /* Allocate fresh, never-initialized storage so pthread_mutex_init / pthread_cond_init
             * never re-initialize an inherited already-initialized pthread object (POSIX UB). */
            RawSyncState *fresh = (RawSyncState *)calloc(1u, sizeof(RawSyncState));
            if (fresh == NULL) {
                __atomic_store_n(&g_raw_sync_state, 1, __ATOMIC_RELEASE);
                return -1;
            }
            if (pthread_mutex_init(&fresh->batch_mu, NULL) != 0) {
                free(fresh);
                __atomic_store_n(&g_raw_sync_state, 1, __ATOMIC_RELEASE);
                return -1;
            }
            if (pthread_cond_init(&fresh->batch_cv, NULL) != 0) {
                (void)pthread_mutex_destroy(&fresh->batch_mu);
                free(fresh);
                __atomic_store_n(&g_raw_sync_state, 1, __ATOMIC_RELEASE);
                return -1;
            }
            if (pthread_mutex_init(&fresh->ws_mu, NULL) != 0) {
                (void)pthread_cond_destroy(&fresh->batch_cv);
                (void)pthread_mutex_destroy(&fresh->batch_mu);
                free(fresh);
                __atomic_store_n(&g_raw_sync_state, 1, __ATOMIC_RELEASE);
                return -1;
            }
            memset(g_raw_batch_pool, 0, sizeof(g_raw_batch_pool));
            g_raw_batch_free_mask = (1u << RAW_BATCH_POOL_SLOTS) - 1u;
            memset(g_raw_ws_claims, 0, sizeof(g_raw_ws_claims));
            __atomic_store_n(&g_raw_sync, fresh, __ATOMIC_RELEASE);
            __atomic_store_n(&g_raw_sync_state, 0, __ATOMIC_RELEASE);
            *out_sync = fresh;
            return 0;
        }
        if (__atomic_load_n(&g_raw_sync_state, __ATOMIC_ACQUIRE) == 0) {
            *out_sync = __atomic_load_n(&g_raw_sync, __ATOMIC_ACQUIRE);
            return (*out_sync != NULL) ? 0 : -1;
        }
        (void)sched_yield();
    }
}
#else
static int bc_ensure_raw_sync_ready(RawSyncState **out_sync) {
    *out_sync = g_raw_sync;
    return 0;
}
#endif

static PyObject *raise_lock_error(int lock_err) {
    switch (lock_err) {
        case LOCK_CTX_CLOSED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context is closed");
        case LOCK_WS_CLOSED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace is closed");
        case LOCK_STATE_CLOSED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "VaraState is closed");
        case LOCK_PLAN_CLOSED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Plan is closed");
        case LOCK_CTX_FORKED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Context inherited across fork() cannot be used in child process");
        case LOCK_WS_FORKED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace inherited across fork() cannot be used in child process");
        case LOCK_STATE_FORKED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "VaraState inherited across fork() cannot be used in child process");
        case LOCK_PLAN_FORKED:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Plan inherited across fork() cannot be used in child process");
        case LOCK_WS_OVERLAP:
            return raise_bobcat_status(BOBCAT_ERR_OVERLAP, "concurrent workspace buffers overlap");
        case LOCK_WS_OVERFLOW:
            return raise_bobcat_status(BOBCAT_ERR_OVERFLOW, "workspace address range overflow");
        case LOCK_WS_REGISTRY_FULL:
            return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "too many concurrent workspace buffers");
        case LOCK_SYNC_INIT_FAILED:
            return raise_bobcat_status(BOBCAT_ERR_INTERNAL, "Failed to initialize post-fork synchronization state");
        default:
            return raise_bobcat_status(BOBCAT_ERR_INTERNAL, "unexpected workspace lock status");
    }
}

/* --------------------------------------------------------------------------
 * NativeChannelModel, NativeVerifyPolicy, NativeVerifyResult,
 * NativeHardResult, NativeResult (SoftResult), NativeShortBatchResult
 * -------------------------------------------------------------------------- */

typedef struct {
    PyObject_HEAD
    bobcat_channel_model_t cm;
} NativeChannelModelObj;

static PyTypeObject NativeChannelModelType;

static int NativeChannelModel_init(NativeChannelModelObj *self, PyObject *args, PyObject *kwds) {
    static char *kwlist[] = {"sigma2_q20", NULL};
    PyObject *o_sig = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|O", kwlist, &o_sig)) {
        return -1;
    }
    self->cm.sigma2_q20 = 524288u; /* Default 0.50 in Q20 (0 dB Es/N0 = 1.0) */
    if (o_sig && o_sig != Py_None && parse_u32_strict(o_sig, &self->cm.sigma2_q20, "sigma2_q20") < 0) {
        return -1;
    }
    return 0;
}

static PyObject *NativeChannelModel_copy(NativeChannelModelObj *self, PyObject *Py_UNUSED(ignored)) {
    NativeChannelModelObj *cp = PyObject_New(NativeChannelModelObj, &NativeChannelModelType);
    if (cp == NULL) return NULL;
    cp->cm = self->cm;
    return (PyObject *)cp;
}

static PyObject *NativeChannelModel_to_bytes(NativeChannelModelObj *self, PyObject *Py_UNUSED(ignored)) {
    return PyBytes_FromStringAndSize((const char *)&self->cm, (Py_ssize_t)sizeof(self->cm));
}

static PyObject *NativeChannelModel_get_sig(NativeChannelModelObj *self, void *Py_UNUSED(closure)) {
    return PyLong_FromUnsignedLong((unsigned long)self->cm.sigma2_q20);
}

static int NativeChannelModel_set_sig(NativeChannelModelObj *self, PyObject *val, void *Py_UNUSED(closure)) {
    if (val == NULL) {
        PyErr_SetString(PyExc_AttributeError, "Cannot delete sigma2_q20");
        return -1;
    }
    return parse_u32_strict(val, &self->cm.sigma2_q20, "sigma2_q20");
}

static PyMethodDef NativeChannelModel_methods[] = {
    {"copy", (PyCFunction)NativeChannelModel_copy, METH_NOARGS, "Return an independent copy of this ChannelModel."},
    {"to_bytes", (PyCFunction)NativeChannelModel_to_bytes, METH_NOARGS, "Serialize 4-byte C bobcat_channel_model_t."},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef NativeChannelModel_getset[] = {
    {"sigma2_q20", (getter)NativeChannelModel_get_sig, (setter)NativeChannelModel_set_sig, "Noise variance sigma^2 in Q20", NULL},
    {NULL, NULL, NULL, NULL, NULL}
};

typedef struct {
    PyObject_HEAD
    bobcat_verify_policy_t pol;
} NativeVerifyPolicyObj;

static PyTypeObject NativeVerifyPolicyType;

static int NativeVerifyPolicy_init(NativeVerifyPolicyObj *self, PyObject *args, PyObject *kwds) {
    static char *kwlist[] = {
        "model", "tail_mode", "llr_scale_q16", "es_n0_q20",
        "fa_bits", "odds_bits", "looks", "required_checks", "calibration_id",
        "log_h0_h1_q16", NULL
    };
    PyObject *o_model = NULL, *o_tail = NULL, *o_scale = NULL, *o_es = NULL;
    PyObject *o_fa = NULL, *o_odds = NULL, *o_looks = NULL, *o_req = NULL, *o_cal = NULL, *o_prior = NULL;
    if (!PyArg_ParseTupleAndKeywords(
            args, kwds, "|OOOOOOOOOO", kwlist,
            &o_model, &o_tail, &o_scale, &o_es,
            &o_fa, &o_odds, &o_looks, &o_req, &o_cal, &o_prior)) {
        return -1;
    }
    if (ensure_bound() < 0) {
        return -1;
    }
    memset(&self->pol, 0, sizeof(self->pol));
    bobcat_status_t st = g_fn.verify_policy_init(&self->pol);
    if (st != BOBCAT_OK) {
        raise_bobcat_status(st, "bobcat_verify_policy_init failed");
        return -1;
    }
    if (o_model && o_model != Py_None && parse_u32_strict(o_model, &self->pol.model, "model") < 0) return -1;
    if (o_tail && o_tail != Py_None && parse_u32_strict(o_tail, &self->pol.tail_mode, "tail_mode") < 0) return -1;
    if (o_scale && o_scale != Py_None && parse_u32_strict(o_scale, &self->pol.llr_scale_q16, "llr_scale_q16") < 0) return -1;
    if (o_es && o_es != Py_None && parse_u32_strict(o_es, &self->pol.es_n0_q20, "es_n0_q20") < 0) return -1;
    if (o_fa && o_fa != Py_None && parse_u32_strict(o_fa, &self->pol.fa_bits, "fa_bits") < 0) return -1;
    if (o_odds && o_odds != Py_None && parse_u32_strict(o_odds, &self->pol.odds_bits, "odds_bits") < 0) return -1;
    if (o_looks && o_looks != Py_None && parse_u32_strict(o_looks, &self->pol.looks, "looks") < 0) return -1;
    if (o_req && o_req != Py_None && parse_u32_strict(o_req, &self->pol.required_checks, "required_checks") < 0) return -1;
    if (o_cal && o_cal != Py_None && parse_u32_strict(o_cal, &self->pol.calibration_id, "calibration_id") < 0) return -1;
    if (o_prior && o_prior != Py_None && parse_i32_strict(o_prior, &self->pol.log_h0_h1_q16, "log_h0_h1_q16") < 0) return -1;
    return 0;
}

static PyObject *NativeVerifyPolicy_copy(NativeVerifyPolicyObj *self, PyObject *Py_UNUSED(ignored)) {
    NativeVerifyPolicyObj *cp = PyObject_New(NativeVerifyPolicyObj, &NativeVerifyPolicyType);
    if (cp == NULL) {
        return NULL;
    }
    cp->pol = self->pol;
    return (PyObject *)cp;
}

static PyObject *NativeVerifyPolicy_to_bytes(NativeVerifyPolicyObj *self, PyObject *Py_UNUSED(ignored)) {
    return PyBytes_FromStringAndSize((const char *)&self->pol, (Py_ssize_t)sizeof(self->pol));
}

static PyObject *NativeVerifyPolicy_get_u32(NativeVerifyPolicyObj *self, void *closure) {
    size_t off = (size_t)(uintptr_t)closure;
    uint32_t v = 0u;
    memcpy(&v, (const uint8_t *)&self->pol + off, sizeof(v));
    return PyLong_FromUnsignedLong((unsigned long)v);
}

static int NativeVerifyPolicy_set_u32(NativeVerifyPolicyObj *self, PyObject *val, void *closure) {
    if (val == NULL) {
        PyErr_SetString(PyExc_AttributeError, "Cannot delete policy field");
        return -1;
    }
    uint32_t v = 0u;
    if (parse_u32_strict(val, &v, "policy_field") < 0) {
        return -1;
    }
    size_t off = (size_t)(uintptr_t)closure;
    memcpy((uint8_t *)&self->pol + off, &v, sizeof(v));
    return 0;
}

static PyObject *NativeVerifyPolicy_get_i32(NativeVerifyPolicyObj *self, void *Py_UNUSED(closure)) {
    return PyLong_FromLong((long)self->pol.log_h0_h1_q16);
}

static int NativeVerifyPolicy_set_i32(NativeVerifyPolicyObj *self, PyObject *val, void *Py_UNUSED(closure)) {
    if (val == NULL) {
        PyErr_SetString(PyExc_AttributeError, "Cannot delete log_h0_h1_q16");
        return -1;
    }
    int32_t v = 0;
    if (parse_i32_strict(val, &v, "log_h0_h1_q16") < 0) {
        return -1;
    }
    self->pol.log_h0_h1_q16 = v;
    return 0;
}

static PyMethodDef NativeVerifyPolicy_methods[] = {
    {"copy", (PyCFunction)NativeVerifyPolicy_copy, METH_NOARGS, "Return an independent copy of this VerifyPolicy."},
    {"to_bytes", (PyCFunction)NativeVerifyPolicy_to_bytes, METH_NOARGS, "Serialize 40-byte C bobcat_verify_policy_t."},
    {NULL, NULL, 0, NULL}
};

#define POL_U32_GS(name) \
    {#name, (getter)NativeVerifyPolicy_get_u32, (setter)NativeVerifyPolicy_set_u32, #name, (void *)(uintptr_t)offsetof(bobcat_verify_policy_t, name)}

static PyGetSetDef NativeVerifyPolicy_getset[] = {
    POL_U32_GS(model),
    POL_U32_GS(tail_mode),
    POL_U32_GS(llr_scale_q16),
    POL_U32_GS(es_n0_q20),
    POL_U32_GS(fa_bits),
    POL_U32_GS(odds_bits),
    POL_U32_GS(looks),
    POL_U32_GS(required_checks),
    POL_U32_GS(calibration_id),
    {"log_h0_h1_q16", (getter)NativeVerifyPolicy_get_i32, (setter)NativeVerifyPolicy_set_i32, "log_h0_h1_q16", NULL},
    {NULL, NULL, NULL, NULL, NULL}
};

#undef POL_U32_GS

typedef struct {
    PyObject_HEAD
    bobcat_verify_result_t v;
} NativeVerifyResultObj;

static PyTypeObject NativeVerifyResultType;

static int NativeVerifyResult_init(NativeVerifyResultObj *self, PyObject *args, PyObject *kwds) {
    (void)args;
    (void)kwds;
    memset(&self->v, 0, sizeof(self->v));
    self->v.winner = BOBCAT_NO_INDEX;
    return 0;
}

static PyObject *NativeVerifyResult_get(NativeVerifyResultObj *self, void *closure) {
    uintptr_t idx = (uintptr_t)closure;
    switch (idx) {
        case 0u: return PyLong_FromLongLong((long long)self->v.log_post_ratio);
        case 1u: return PyBool_FromLong(self->v.accepted != 0u);
        case 2u: return PyLong_FromUnsignedLong((unsigned long)self->v.accepted);
        case 3u: return PyLong_FromUnsignedLong((unsigned long)self->v.candidate_count);
        case 4u: return PyLong_FromLong((long)self->v.pfa_bound_log2);
        case 5u: return PyLong_FromUnsignedLong((unsigned long)self->v.flags);
        case 6u: return PyLong_FromUnsignedLong((unsigned long)self->v.winner);
        case 7u: return PyLong_FromUnsignedLong((unsigned long)self->v.residual_rank);
        default: Py_RETURN_NONE;
    }
}

static PyGetSetDef NativeVerifyResult_getset[] = {
    {"log_post_ratio", (getter)NativeVerifyResult_get, NULL, "Downward-rounded Q16 log2 posterior odds bound", (void *)(uintptr_t)0u},
    {"accepted", (getter)NativeVerifyResult_get, NULL, "True iff verification accepted", (void *)(uintptr_t)1u},
    {"accepted_raw", (getter)NativeVerifyResult_get, NULL, "Raw uint32 accepted field", (void *)(uintptr_t)2u},
    {"candidate_count", (getter)NativeVerifyResult_get, NULL, "Evaluated candidate count", (void *)(uintptr_t)3u},
    {"pfa_bound_log2", (getter)NativeVerifyResult_get, NULL, "Negative whole-bit false-accept exponent", (void *)(uintptr_t)4u},
    {"flags", (getter)NativeVerifyResult_get, NULL, "BOBCAT_V_* verification flags", (void *)(uintptr_t)5u},
    {"winner", (getter)NativeVerifyResult_get, NULL, "Winning candidate index or BOBCAT_NO_INDEX", (void *)(uintptr_t)6u},
    {"residual_rank", (getter)NativeVerifyResult_get, NULL, "Residual null-space check rank", (void *)(uintptr_t)7u},
    {NULL, NULL, NULL, NULL, NULL}
};

struct NativeHardResultObj {
    PyObject_HEAD
    bobcat_hard_result_t r;
};

static PyTypeObject NativeHardResultType;

static int NativeHardResult_init(NativeHardResultObj *self, PyObject *args, PyObject *kwds) {
    (void)args;
    (void)kwds;
    memset(&self->r, 0, sizeof(self->r));
    self->r.status = (int32_t)BOBCAT_ERR_UNCORRECTABLE;
    self->r.failing_word_index = BOBCAT_NO_INDEX;
    return 0;
}

static PyObject *NativeHardResult_get(NativeHardResultObj *self, void *closure) {
    uintptr_t idx = (uintptr_t)closure;
    switch (idx) {
        case 0u: return PyLong_FromLong((long)self->r.status);
        case 1u: return PyLong_FromUnsignedLong((unsigned long)self->r.kind);
        case 2u: return PyLong_FromUnsignedLong((unsigned long)self->r.corrected);
        case 3u: return PyLong_FromUnsignedLong((unsigned long)self->r.erased_used);
        case 4u: return PyLong_FromUnsignedLong((unsigned long)self->r.failing_word_index);
        default: Py_RETURN_NONE;
    }
}

static PyGetSetDef NativeHardResult_getset[] = {
    {"status", (getter)NativeHardResult_get, NULL, "BOBCAT_OK or hard decode error code", (void *)(uintptr_t)0u},
    {"kind", (getter)NativeHardResult_get, NULL, "BOBCAT_* hard confirmation kind", (void *)(uintptr_t)1u},
    {"corrected", (getter)NativeHardResult_get, NULL, "Corrected bit/symbol count", (void *)(uintptr_t)2u},
    {"erased_used", (getter)NativeHardResult_get, NULL, "Erasure count consumed", (void *)(uintptr_t)3u},
    {"failing_word_index", (getter)NativeHardResult_get, NULL, "First failing word index or BOBCAT_NO_INDEX", (void *)(uintptr_t)4u},
    {NULL, NULL, NULL, NULL, NULL}
};

struct NativeResultObj {
    PyObject_HEAD
    bobcat_soft_result_t r;
};

static PyTypeObject NativeResultType;

static int NativeResult_init(NativeResultObj *self, PyObject *args, PyObject *kwds) {
    (void)args;
    (void)kwds;
    memset(&self->r, 0, sizeof(self->r));
    self->r.verify.winner = BOBCAT_NO_INDEX;
    return 0;
}

static PyObject *NativeResult_get(NativeResultObj *self, void *closure) {
    uintptr_t idx = (uintptr_t)closure;
    switch (idx) {
        case 0u: return PyLong_FromLongLong((long long)self->r.verify.log_post_ratio);
        case 1u: return PyBool_FromLong(self->r.verify.accepted != 0u);
        case 2u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.accepted);
        case 3u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.candidate_count);
        case 4u: return PyLong_FromLong((long)self->r.verify.pfa_bound_log2);
        case 5u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.flags);
        case 6u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.winner);
        case 7u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.residual_rank);
        case 8u: return PyLong_FromLongLong((long long)self->r.best_metric);
        case 9u: return PyLong_FromLongLong((long long)self->r.second_metric);
        case 10u: return PyLong_FromUnsignedLong((unsigned long)self->r.kind);
        case 11u: return PyLong_FromUnsignedLong((unsigned long)self->r.corrected);
        case 12u: return PyLong_FromUnsignedLong((unsigned long)self->r.iterations);
        case 13u: return PyLong_FromUnsignedLong((unsigned long)self->r.trials);
        case 14u: {
            NativeVerifyResultObj *vr = PyObject_New(NativeVerifyResultObj, &NativeVerifyResultType);
            if (vr == NULL) return NULL;
            vr->v = self->r.verify;
            return (PyObject *)vr;
        }
        default: Py_RETURN_NONE;
    }
}

static PyGetSetDef NativeResult_getset[] = {
    {"log_post_ratio", (getter)NativeResult_get, NULL, "Downward-rounded Q16 log2 posterior odds bound", (void *)(uintptr_t)0u},
    {"accepted", (getter)NativeResult_get, NULL, "True iff verification accepted", (void *)(uintptr_t)1u},
    {"accepted_raw", (getter)NativeResult_get, NULL, "Raw uint32 accepted field", (void *)(uintptr_t)2u},
    {"candidate_count", (getter)NativeResult_get, NULL, "Evaluated candidate count", (void *)(uintptr_t)3u},
    {"pfa_bound_log2", (getter)NativeResult_get, NULL, "Negative whole-bit false-accept exponent", (void *)(uintptr_t)4u},
    {"flags", (getter)NativeResult_get, NULL, "BOBCAT_V_* verification flags", (void *)(uintptr_t)5u},
    {"winner", (getter)NativeResult_get, NULL, "Winning candidate index or BOBCAT_NO_INDEX", (void *)(uintptr_t)6u},
    {"residual_rank", (getter)NativeResult_get, NULL, "Residual null-space check rank", (void *)(uintptr_t)7u},
    {"best_metric", (getter)NativeResult_get, NULL, "Best candidate metric", (void *)(uintptr_t)8u},
    {"second_metric", (getter)NativeResult_get, NULL, "Runner-up candidate metric", (void *)(uintptr_t)9u},
    {"kind", (getter)NativeResult_get, NULL, "BOBCAT_* confirmation kind", (void *)(uintptr_t)10u},
    {"corrected", (getter)NativeResult_get, NULL, "Corrected bit/symbol count", (void *)(uintptr_t)11u},
    {"iterations", (getter)NativeResult_get, NULL, "Iterations executed", (void *)(uintptr_t)12u},
    {"trials", (getter)NativeResult_get, NULL, "Candidate trials evaluated", (void *)(uintptr_t)13u},
    {"verify", (getter)NativeResult_get, NULL, "Snapshot VerifyResult sub-record", (void *)(uintptr_t)14u},
    {NULL, NULL, NULL, NULL, NULL}
};

typedef struct {
    PyObject_HEAD
    bobcat_short_batch_result_t r;
} NativeShortBatchResultObj;

static PyTypeObject NativeShortBatchResultType;

static int NativeShortBatchResult_init(NativeShortBatchResultObj *self, PyObject *args, PyObject *kwds) {
    (void)args;
    (void)kwds;
    memset(&self->r, 0, sizeof(self->r));
    self->r.verify.winner = BOBCAT_NO_INDEX;
    self->r.hypothesis_index = BOBCAT_NO_INDEX;
    return 0;
}

static PyObject *NativeShortBatchResult_get(NativeShortBatchResultObj *self, void *closure) {
    uintptr_t idx = (uintptr_t)closure;
    switch (idx) {
        case 0u: return PyLong_FromLongLong((long long)self->r.verify.log_post_ratio);
        case 1u: return PyBool_FromLong(self->r.verify.accepted != 0u);
        case 2u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.accepted);
        case 3u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.candidate_count);
        case 4u: return PyLong_FromLong((long)self->r.verify.pfa_bound_log2);
        case 5u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.flags);
        case 6u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.winner);
        case 7u: return PyLong_FromUnsignedLong((unsigned long)self->r.verify.residual_rank);
        case 8u: return PyLong_FromLongLong((long long)self->r.best_metric);
        case 9u: return PyLong_FromLongLong((long long)self->r.second_metric);
        case 10u: return PyLong_FromLongLong((long long)self->r.llr_margin);
        case 11u: return PyLong_FromUnsignedLong((unsigned long)self->r.hypothesis_index);
        case 12u: return PyLong_FromUnsignedLong((unsigned long)self->r.kind);
        case 13u: return PyLong_FromUnsignedLong((unsigned long)self->r.corrected);
        case 14u: return PyLong_FromUnsignedLong((unsigned long)self->r.effective_looks);
        case 15u: return PyLong_FromUnsignedLong((unsigned long)self->r.polarity_flipped);
        case 16u: {
            NativeVerifyResultObj *vr = PyObject_New(NativeVerifyResultObj, &NativeVerifyResultType);
            if (vr == NULL) return NULL;
            vr->v = self->r.verify;
            return (PyObject *)vr;
        }
        default: Py_RETURN_NONE;
    }
}

static PyObject *NativeShortBatchResult_subscript(NativeShortBatchResultObj *self, PyObject *key) {
    if (!PyUnicode_Check(key)) {
        PyErr_SetString(PyExc_KeyError, "ShortBatchResult keys must be strings");
        return NULL;
    }
    PyObject *val = PyObject_GetAttr((PyObject *)self, key);
    if (val == NULL && PyErr_ExceptionMatches(PyExc_AttributeError)) {
        PyErr_Clear();
        PyErr_SetObject(PyExc_KeyError, key);
    }
    return val;
}

static PyObject *NativeShortBatchResult_to_dict(NativeShortBatchResultObj *self, PyObject *Py_UNUSED(ignored)) {
    static const char *const kKeys[] = {
        "accepted", "accepted_raw", "log_post_ratio", "posterior_q",
        "pfa_bound_log2", "flags", "candidate_count", "winner",
        "residual_rank", "best_metric", "second_metric", "llr_margin",
        "hypothesis_index", "kind", "corrected", "effective_looks",
        "polarity_flipped"
    };
    PyObject *d = PyDict_New();
    if (d == NULL) return NULL;
    for (size_t i = 0u; i < sizeof(kKeys) / sizeof(kKeys[0]); ++i) {
        PyObject *v = PyObject_GetAttrString((PyObject *)self, kKeys[i]);
        if (v == NULL) {
            Py_DECREF(d);
            return NULL;
        }
        int rc = PyDict_SetItemString(d, kKeys[i], v);
        Py_DECREF(v);
        if (rc < 0) {
            Py_DECREF(d);
            return NULL;
        }
    }
    return d;
}

static PyMappingMethods NativeShortBatchResult_as_mapping = {
    NULL,
    (binaryfunc)NativeShortBatchResult_subscript,
    NULL,
};

static PyMethodDef NativeShortBatchResult_methods[] = {
    {"to_dict", (PyCFunction)NativeShortBatchResult_to_dict, METH_NOARGS, "Convert batch report fields to a dict."},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef NativeShortBatchResult_getset[] = {
    {"log_post_ratio", (getter)NativeShortBatchResult_get, NULL, "Downward-rounded Q16 log2 posterior odds bound", (void *)(uintptr_t)0u},
    {"posterior_q", (getter)NativeShortBatchResult_get, NULL, "Alias for Q16 integer log2 posterior odds bound", (void *)(uintptr_t)0u},
    {"accepted", (getter)NativeShortBatchResult_get, NULL, "True iff verification accepted", (void *)(uintptr_t)1u},
    {"accepted_raw", (getter)NativeShortBatchResult_get, NULL, "Raw uint32 accepted field", (void *)(uintptr_t)2u},
    {"candidate_count", (getter)NativeShortBatchResult_get, NULL, "Evaluated candidate count", (void *)(uintptr_t)3u},
    {"pfa_bound_log2", (getter)NativeShortBatchResult_get, NULL, "Negative whole-bit false-accept exponent", (void *)(uintptr_t)4u},
    {"flags", (getter)NativeShortBatchResult_get, NULL, "BOBCAT_V_* verification flags", (void *)(uintptr_t)5u},
    {"winner", (getter)NativeShortBatchResult_get, NULL, "Winning candidate index or BOBCAT_NO_INDEX", (void *)(uintptr_t)6u},
    {"residual_rank", (getter)NativeShortBatchResult_get, NULL, "Residual null-space check rank", (void *)(uintptr_t)7u},
    {"best_metric", (getter)NativeShortBatchResult_get, NULL, "Best candidate metric on winning look", (void *)(uintptr_t)8u},
    {"second_metric", (getter)NativeShortBatchResult_get, NULL, "Runner-up candidate metric on winning look", (void *)(uintptr_t)9u},
    {"llr_margin", (getter)NativeShortBatchResult_get, NULL, "Signed LLR margin between best and runner-up", (void *)(uintptr_t)10u},
    {"hypothesis_index", (getter)NativeShortBatchResult_get, NULL, "Winning look index (0..looks-1)", (void *)(uintptr_t)11u},
    {"kind", (getter)NativeShortBatchResult_get, NULL, "BOBCAT_* confirmation kind", (void *)(uintptr_t)12u},
    {"corrected", (getter)NativeShortBatchResult_get, NULL, "Corrected hard-bit count on winning look", (void *)(uintptr_t)13u},
    {"effective_looks", (getter)NativeShortBatchResult_get, NULL, "Effective Bonferroni look budget charged", (void *)(uintptr_t)14u},
    {"polarity_flipped", (getter)NativeShortBatchResult_get, NULL, "1 if inverted (-LLR) polarity won, else 0", (void *)(uintptr_t)15u},
    {"verify", (getter)NativeShortBatchResult_get, NULL, "Snapshot VerifyResult sub-record", (void *)(uintptr_t)16u},
    {NULL, NULL, NULL, NULL, NULL}
};

/* --------------------------------------------------------------------------
 * NativeWorkspace (64B-aligned reusable arena + mutex + PEP 3118 + diag)
 * -------------------------------------------------------------------------- */

typedef struct {
    PyObject_HEAD
    uint8_t *buf;
    size_t nbytes;
    BatchScratch *scratch;
    int64_t owner_pid;
    bc_mutex_t lock;
    bc_mutex_t scratch_mu;
    bc_cond_t scratch_cv;
    int lock_init;
    int scratch_mu_init;
    int scratch_cv_init;
    int scratch_in_use;
    bc_tid_t scratch_owner;
    int initialized;
    int closed;
    Py_ssize_t exports;
} NativeWorkspaceObj;

static PyTypeObject NativeWorkspaceType;

static PyObject *NativeWorkspace_new(PyTypeObject *type, PyObject *Py_UNUSED(args), PyObject *Py_UNUSED(kwds)) {
    NativeWorkspaceObj *self = (NativeWorkspaceObj *)type->tp_alloc(type, 0);
    if (self == NULL) {
        return NULL;
    }
    self->buf = NULL;
    self->nbytes = 0u;
    self->scratch = NULL;
    self->owner_pid = bc_current_pid();
    self->lock_init = 0;
    self->scratch_mu_init = 0;
    self->scratch_cv_init = 0;
    self->scratch_in_use = 0;
    memset(&self->scratch_owner, 0, sizeof(self->scratch_owner));
    self->initialized = 0;
    self->closed = 1;
    self->exports = 0;
    if (bc_mutex_init(&self->lock) != 0) {
        Py_DECREF(self);
        PyErr_SetString(PyExc_RuntimeError, "mutex_init failed");
        return NULL;
    }
    self->lock_init = 1;
    if (bc_mutex_init(&self->scratch_mu) != 0) {
        Py_DECREF(self);
        PyErr_SetString(PyExc_RuntimeError, "mutex_init(scratch_mu) failed");
        return NULL;
    }
    self->scratch_mu_init = 1;
    if (bc_cond_init(&self->scratch_cv) != 0) {
        Py_DECREF(self);
        PyErr_SetString(PyExc_RuntimeError, "cond_init(scratch_cv) failed");
        return NULL;
    }
    self->scratch_cv_init = 1;
    return (PyObject *)self;
}

static void NativeWorkspace_dealloc(NativeWorkspaceObj *self) {
    if (self->owner_pid != bc_current_pid()) {
        uint8_t *detached_buf = self->buf;
        BatchScratch *detached_stg = self->scratch;
        self->buf = NULL;
        self->nbytes = 0u;
        self->scratch = NULL;
        self->scratch_in_use = 0;
        self->closed = 1;
        self->lock_init = 0;
        self->scratch_mu_init = 0;
        self->scratch_cv_init = 0;
        bc_aligned_free_raw(detached_buf);
        bc_aligned_free_raw(detached_stg);
        Py_TYPE(self)->tp_free((PyObject *)self);
        return;
    }
    BatchScratch *stg = NULL;
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        self->closed = 1;
        uint8_t *detached_buf = self->buf;
        self->buf = NULL;
        self->nbytes = 0u;
        if (self->scratch_mu_init) {
            bc_mutex_lock(&self->scratch_mu);
            stg = self->scratch;
            self->scratch = NULL;
            self->scratch_in_use = 0;
            bc_mutex_unlock(&self->scratch_mu);
        } else {
            stg = self->scratch;
            self->scratch = NULL;
        }
        bc_mutex_unlock(&self->lock);
        bc_aligned_free_raw(detached_buf);
        bc_aligned_free_raw(stg);
        if (self->scratch_cv_init) {
            bc_cond_destroy(&self->scratch_cv);
            self->scratch_cv_init = 0;
        }
        if (self->scratch_mu_init) {
            bc_mutex_destroy(&self->scratch_mu);
            self->scratch_mu_init = 0;
        }
        bc_mutex_destroy(&self->lock);
        self->lock_init = 0;
    } else {
        bc_aligned_free_raw(self->buf);
        self->buf = NULL;
        bc_aligned_free_raw(self->scratch);
        self->scratch = NULL;
        if (self->scratch_cv_init) {
            bc_cond_destroy(&self->scratch_cv);
            self->scratch_cv_init = 0;
        }
        if (self->scratch_mu_init) {
            bc_mutex_destroy(&self->scratch_mu);
            self->scratch_mu_init = 0;
        }
    }
    Py_TYPE(self)->tp_free((PyObject *)self);
}

static int NativeWorkspace_init(NativeWorkspaceObj *self, PyObject *args, PyObject *kwds) {
    if (self->owner_pid != bc_current_pid()) {
        raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace inherited across fork() cannot be used in child process");
        return -1;
    }
    if (!self->lock_init || !self->scratch_mu_init || !self->scratch_cv_init) {
        PyErr_SetString(PyExc_RuntimeError, "Workspace mutex uninitialized");
        return -1;
    }
    if (bc_atomic_load_int(&self->initialized) != 0) {
        PyErr_SetString(PyExc_RuntimeError, "Workspace is already initialized");
        return -1;
    }
    static char *kwlist[] = {"nbytes", NULL};
    PyObject *nb_obj = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", kwlist, &nb_obj)) {
        return -1;
    }
    size_t nbytes = 0u;
    if (parse_size_strict(nb_obj, &nbytes, "nbytes") < 0) {
        return -1;
    }
    if (self->owner_pid != bc_current_pid()) {
        raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace inherited across fork() cannot be used in child process");
        return -1;
    }
    /* Eagerly initialize post-fork global raw sync state during child Workspace construction
     * so preallocated fast-path encode/decode calls remain strictly 0-alloc. */
    struct RawSyncState *raw_sync_ready = NULL;
    if (bc_ensure_raw_sync_ready(&raw_sync_ready) != 0) {
        raise_bobcat_status(BOBCAT_ERR_INTERNAL, "Failed to initialize post-fork synchronization state");
        return -1;
    }

    int already_init = 0;
    int oom = 0;
    Py_BEGIN_ALLOW_THREADS
    bc_mutex_lock(&self->lock);
    if (self->initialized) {
        already_init = 1;
    } else {
        size_t sz = (nbytes == 0u) ? 64u : ((nbytes + 63u) & ~(size_t)63u);
        size_t stg_sz = (sizeof(BatchScratch) + 63u) & ~(size_t)63u;
        void *p = NULL;
        void *stg_mem = NULL;
        if (bc_aligned_alloc_raw(&stg_mem, stg_sz) != 0 || stg_mem == NULL ||
            bc_aligned_alloc_raw(&p, sz) != 0 || p == NULL) {
            bc_aligned_free_raw(p);
            bc_aligned_free_raw(stg_mem);
            oom = 1;
        } else {
            memset(stg_mem, 0, stg_sz);
            memset(p, 0, sz);
            bc_mutex_lock(&self->scratch_mu);
            self->buf = (uint8_t *)p;
            self->nbytes = nbytes;
            self->scratch = (BatchScratch *)stg_mem;
            self->scratch_in_use = 0;
            self->closed = 0;
            bc_atomic_store_int(&self->initialized, 1);
            bc_mutex_unlock(&self->scratch_mu);
        }
    }
    bc_mutex_unlock(&self->lock);
    Py_END_ALLOW_THREADS

    if (already_init) {
        PyErr_SetString(PyExc_RuntimeError, "Workspace is already initialized");
        return -1;
    }
    if (oom) {
        PyErr_NoMemory();
        return -1;
    }
    return 0;
}

static PyObject *NativeWorkspace_close(NativeWorkspaceObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        if (self->exports > 0) {
            PyErr_SetString(PyExc_BufferError, "Cannot close Workspace while a memoryview is exported or active");
            return NULL;
        }
        uint8_t *detached_buf = self->buf;
        self->buf = NULL;
        self->nbytes = 0u;
        self->closed = 1;
        self->lock_init = 0;
        bc_aligned_free_raw(detached_buf);
        Py_RETURN_NONE;
    }
    int has_exports = 0;
    int overlap_busy = 0;
    if (self->lock_init) {
        uint8_t *detached_buf = NULL;
        Py_BEGIN_ALLOW_THREADS
        bc_mutex_lock(&self->lock);
        if (self->exports > 0) {
            has_exports = 1;
        } else if (!self->closed && self->buf != NULL) {
            int slot = -1;
            if (raw_ws_try_claim_nogil(self->buf, self->nbytes, &slot) != LOCK_OK) {
                overlap_busy = 1;
            } else {
                self->closed = 1;
                detached_buf = self->buf;
                self->buf = NULL;
                self->nbytes = 0u;
                raw_ws_release(slot);
            }
        } else {
            self->closed = 1;
        }
        bc_mutex_unlock(&self->lock);
        bc_aligned_free_raw(detached_buf);
        Py_END_ALLOW_THREADS
    }
    if (has_exports || overlap_busy) {
        PyErr_SetString(PyExc_BufferError, "Cannot close Workspace while a memoryview is exported or active");
        return NULL;
    }
    Py_RETURN_NONE;
}

static PyObject *NativeWorkspace_zero(NativeWorkspaceObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        return raise_lock_error(LOCK_WS_FORKED);
    }
    int lock_err = LOCK_OK;
    if (self->lock_init) {
        Py_BEGIN_ALLOW_THREADS
        bc_mutex_lock(&self->lock);
        if (self->closed || self->buf == NULL) {
            lock_err = LOCK_WS_CLOSED;
        } else if (self->nbytes > 0u) {
            int slot = -1;
            lock_err = raw_ws_try_claim_nogil(self->buf, self->nbytes, &slot);
            if (lock_err == LOCK_OK) {
                memset(self->buf, 0, self->nbytes);
                raw_ws_release(slot);
            }
        }
        bc_mutex_unlock(&self->lock);
        Py_END_ALLOW_THREADS
    } else {
        lock_err = LOCK_WS_CLOSED;
    }
    if (lock_err != LOCK_OK) {
        return raise_lock_error(lock_err);
    }
    Py_RETURN_NONE;
}

static PyObject *NativeWorkspace_soft_diag(NativeWorkspaceObj *self, PyObject *args, PyObject *kwds) {
    if (ensure_bound() < 0) return NULL;
    if (self->owner_pid != bc_current_pid()) {
        return raise_lock_error(LOCK_WS_FORKED);
    }
    static char *kwlist[] = {"out", NULL};
    PyObject *out_arg = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|O", kwlist, &out_arg)) {
        return NULL;
    }
    NativeResultObj *out_obj = NULL;
    int allocated = 0;
    if (out_arg == NULL || out_arg == Py_None) {
        out_obj = PyObject_New(NativeResultObj, &NativeResultType);
        if (out_obj == NULL) return NULL;
        (void)NativeResult_init(out_obj, NULL, NULL);
        allocated = 1;
    } else if (PyObject_TypeCheck(out_arg, &NativeResultType)) {
        out_obj = (NativeResultObj *)out_arg;
        Py_INCREF(out_obj);
    } else {
        PyErr_SetString(PyExc_TypeError, "out must be a SoftResult (Result) or None");
        return NULL;
    }

    bobcat_soft_result_t local_rep = out_obj->r;
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;
    if (self->owner_pid != bc_current_pid()) {
        lock_err = LOCK_WS_FORKED;
    } else if (self->lock_init) {
        Py_BEGIN_ALLOW_THREADS
        bc_mutex_lock(&self->lock);
        if (self->closed || self->buf == NULL) {
            lock_err = LOCK_WS_CLOSED;
        } else {
            int slot = -1;
            lock_err = raw_ws_try_claim_nogil(self->buf, self->nbytes, &slot);
            if (lock_err == LOCK_OK) {
                bobcat_ro_t ro = { self->buf, self->nbytes };
                st = g_fn.workspace_soft_diag(ro, &local_rep);
                raw_ws_release(slot);
            }
        }
        bc_mutex_unlock(&self->lock);
        Py_END_ALLOW_THREADS
    } else {
        lock_err = LOCK_WS_CLOSED;
    }

    if (lock_err != LOCK_OK) {
        Py_DECREF(out_obj);
        return raise_lock_error(lock_err);
    }
    if (st != BOBCAT_OK) {
        Py_DECREF(out_obj);
        return raise_bobcat_status(st, "bobcat_workspace_soft_diag failed");
    }
    out_obj->r = local_rep;
    (void)allocated;
    return (PyObject *)out_obj;
}

static int hard_diag_has_dup_targets(PyObject *const *items, size_t cap) {
    if (cap <= 64u) {
        for (size_t i = 0u; i < cap; ++i) {
            for (size_t j = 0u; j < i; ++j) {
                if (items[j] == items[i]) {
                    return 1;
                }
            }
        }
        return 0;
    }
    const void **seen = (const void **)alloc_aligned_64(BATCH_REP_HASH_CAP * sizeof(const void *));
    if (seen == NULL) {
        return -1;
    }
    memset(seen, 0, BATCH_REP_HASH_CAP * sizeof(const void *));
    for (size_t i = 0u; i < cap; ++i) {
        const void *p = (const void *)items[i];
        uint64_t h = (uint64_t)(uintptr_t)p;
        h ^= h >> 16u;
        h *= UINT64_C(0x9e3779b97f4a7c15);
        h ^= h >> 32u;
        size_t slot = (size_t)(h & (uint64_t)BATCH_REP_HASH_MASK);
        while (seen[slot] != NULL) {
            if (seen[slot] == p) {
                bc_aligned_free_raw((void *)seen);
                return 1;
            }
            slot = (slot + 1u) & BATCH_REP_HASH_MASK;
        }
        seen[slot] = p;
    }
    bc_aligned_free_raw((void *)seen);
    return 0;
}

static PyObject *NativeWorkspace_hard_diag(NativeWorkspaceObj *self, PyObject *args, PyObject *kwds) {
    if (ensure_bound() < 0) return NULL;
    if (self->owner_pid != bc_current_pid()) {
        return raise_lock_error(LOCK_WS_FORKED);
    }
    static char *kwlist[] = {"out", "max_words", NULL};
    PyObject *out_arg = NULL;
    PyObject *max_obj = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OO", kwlist, &out_arg, &max_obj)) {
        return NULL;
    }
    const int has_out_seq = (out_arg != NULL && out_arg != Py_None);
    size_t cap = 64u;
    if (max_obj != NULL && max_obj != Py_None) {
        if (parse_size_strict(max_obj, &cap, "max_words") < 0) return NULL;
    }
    if (has_out_seq) {
        if (!PyTuple_Check(out_arg) && !PyList_Check(out_arg)) {
            PyErr_SetString(PyExc_TypeError, "out must be a list/tuple of HardResult or None");
            return NULL;
        }
        cap = (size_t)PySequence_Fast_GET_SIZE(out_arg);
    }
    if (cap == 0u || cap > BOBCAT_MAX_WORDS) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "hard_diag capacity must be in 1..BOBCAT_MAX_WORDS");
    }

    NativeHardResultObj *stack_ret[64];
    NativeHardResultObj **heap_ret = NULL;
    NativeHardResultObj **ret_objs = stack_ret;
    size_t n_retained = 0u;

    if (has_out_seq) {
        if (cap > 64u) {
            heap_ret = (NativeHardResultObj **)alloc_aligned_64(cap * sizeof(NativeHardResultObj *));
            if (heap_ret == NULL) return NULL;
            ret_objs = heap_ret;
        }
        PyObject **items = PySequence_Fast_ITEMS(out_arg);
        for (size_t i = 0u; i < cap; ++i) {
            if (!PyObject_TypeCheck(items[i], &NativeHardResultType)) {
                bc_aligned_free_raw(heap_ret);
                PyErr_SetString(PyExc_TypeError, "every element of out must be a HardResult");
                return NULL;
            }
        }
        int dup_rc = hard_diag_has_dup_targets(items, cap);
        if (dup_rc < 0) {
            bc_aligned_free_raw(heap_ret);
            return NULL;
        }
        if (dup_rc > 0) {
            bc_aligned_free_raw(heap_ret);
            return raise_bobcat_status(BOBCAT_ERR_OVERLAP, "duplicate HardResult object in out");
        }
        for (size_t i = 0u; i < cap; ++i) {
            NativeHardResultObj *hobj = (NativeHardResultObj *)items[i];
            Py_INCREF(hobj);
            ret_objs[i] = hobj;
        }
        n_retained = cap;
    }

    bobcat_hard_result_t stack_hard[64];
    bobcat_hard_result_t *heap_hard = NULL;
    bobcat_hard_result_t *dst = stack_hard;
    if (cap > 64u) {
        heap_hard = (bobcat_hard_result_t *)alloc_aligned_64(cap * sizeof(bobcat_hard_result_t));
        if (heap_hard == NULL) {
            for (size_t i = 0u; i < n_retained; ++i) {
                Py_DECREF(ret_objs[i]);
            }
            bc_aligned_free_raw(heap_ret);
            return NULL;
        }
        dst = heap_hard;
    }

    size_t out_count = 0u;
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;
    if (self->owner_pid != bc_current_pid()) {
        lock_err = LOCK_WS_FORKED;
    } else if (self->lock_init) {
        Py_BEGIN_ALLOW_THREADS
        bc_mutex_lock(&self->lock);
        if (self->closed || self->buf == NULL) {
            lock_err = LOCK_WS_CLOSED;
        } else {
            int slot = -1;
            lock_err = raw_ws_try_claim_nogil(self->buf, self->nbytes, &slot);
            if (lock_err == LOCK_OK) {
                bobcat_ro_t ro = { self->buf, self->nbytes };
                st = g_fn.workspace_hard_diag(ro, dst, cap, &out_count);
                raw_ws_release(slot);
            }
        }
        bc_mutex_unlock(&self->lock);
        Py_END_ALLOW_THREADS
    } else {
        lock_err = LOCK_WS_CLOSED;
    }

    if (lock_err != LOCK_OK) {
        for (size_t i = 0u; i < n_retained; ++i) {
            Py_DECREF(ret_objs[i]);
        }
        bc_aligned_free_raw(heap_ret);
        bc_aligned_free_raw(heap_hard);
        return raise_lock_error(lock_err);
    }
    if (st != BOBCAT_OK) {
        for (size_t i = 0u; i < n_retained; ++i) {
            Py_DECREF(ret_objs[i]);
        }
        bc_aligned_free_raw(heap_ret);
        bc_aligned_free_raw(heap_hard);
        return raise_bobcat_status(st, "bobcat_workspace_hard_diag failed");
    }

    if (has_out_seq) {
        const size_t n_copy = (out_count < n_retained) ? out_count : n_retained;
        for (size_t i = 0u; i < n_copy; ++i) {
            ret_objs[i]->r = dst[i];
        }
        for (size_t i = 0u; i < n_retained; ++i) {
            Py_DECREF(ret_objs[i]);
        }
        bc_aligned_free_raw(heap_ret);
        bc_aligned_free_raw(heap_hard);
        return PyLong_FromSize_t(n_copy);
    }

    const size_t n_ret = (out_count < cap) ? out_count : cap;
    PyObject *lst = PyList_New((Py_ssize_t)n_ret);
    if (lst == NULL) {
        bc_aligned_free_raw(heap_hard);
        return NULL;
    }
    for (size_t i = 0u; i < n_ret; ++i) {
        NativeHardResultObj *hr = PyObject_New(NativeHardResultObj, &NativeHardResultType);
        if (hr == NULL) {
            Py_DECREF(lst);
            bc_aligned_free_raw(heap_hard);
            return NULL;
        }
        hr->r = dst[i];
        PyList_SET_ITEM(lst, (Py_ssize_t)i, (PyObject *)hr);
    }
    bc_aligned_free_raw(heap_hard);
    return lst;
}

static PyObject *NativeWorkspace_enter(NativeWorkspaceObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        return raise_lock_error(LOCK_WS_FORKED);
    }
    int is_closed = 1;
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        is_closed = self->closed;
        bc_mutex_unlock(&self->lock);
    }
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace is closed");
    }
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *NativeWorkspace_exit(NativeWorkspaceObj *self, PyObject *args) {
    (void)args;
    return NativeWorkspace_close(self, NULL);
}

static int NativeWorkspace_getbuffer(NativeWorkspaceObj *self, Py_buffer *view, int flags) {
    if (self->owner_pid != bc_current_pid()) {
        (void)raise_lock_error(LOCK_WS_FORKED);
        return -1;
    }
    if (!self->lock_init) {
        PyErr_SetString(PyExc_BufferError, "Workspace uninitialized");
        return -1;
    }
    bc_mutex_lock(&self->lock);
    if (self->closed || self->buf == NULL) {
        bc_mutex_unlock(&self->lock);
        PyErr_SetString(PyExc_ValueError, "Workspace is closed");
        return -1;
    }
    int rc = PyBuffer_FillInfo(view, (PyObject *)self, self->buf, (Py_ssize_t)self->nbytes, 0, flags);
    if (rc == 0) {
        self->exports += 1;
    }
    bc_mutex_unlock(&self->lock);
    return rc;
}

static void NativeWorkspace_releasebuffer(NativeWorkspaceObj *self, Py_buffer *Py_UNUSED(view)) {
    if (self->owner_pid != bc_current_pid()) {
        if (self->exports > 0) {
            self->exports -= 1;
        }
        return;
    }
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        if (self->exports > 0) {
            self->exports -= 1;
        }
        bc_mutex_unlock(&self->lock);
    }
}

static PyObject *NativeWorkspace_get_prop(NativeWorkspaceObj *self, void *closure) {
    uintptr_t which = (uintptr_t)closure;
    if (self->owner_pid != bc_current_pid()) {
        if (which == 1u) {
            return PyBool_FromLong(1);
        }
        return raise_lock_error(LOCK_WS_FORKED);
    }
    int is_closed = 1;
    size_t nb = 0u;
    uintptr_t addr = 0u;
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        is_closed = self->closed;
        nb = self->nbytes;
        addr = (uintptr_t)self->buf;
        bc_mutex_unlock(&self->lock);
    }
    if (which == 0u) {
        return PyLong_FromSize_t(nb);
    }
    if (which == 1u) {
        return PyBool_FromLong(is_closed);
    }
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace is closed");
    }
    return PyLong_FromUnsignedLongLong((unsigned long long)addr);
}

static PyBufferProcs NativeWorkspace_as_buffer = {
    (getbufferproc)NativeWorkspace_getbuffer,
    (releasebufferproc)NativeWorkspace_releasebuffer,
};

static PyMethodDef NativeWorkspace_methods[] = {
    {"close", (PyCFunction)NativeWorkspace_close, METH_NOARGS, "Close workspace and free aligned memory."},
    {"zero", (PyCFunction)NativeWorkspace_zero, METH_NOARGS, "Zero workspace bytes in place."},
    {"soft_diag", (PyCFunction)(void (*)(void))NativeWorkspace_soft_diag, METH_VARARGS | METH_KEYWORDS, "Inspect last soft-decode diagnostic record stored in workspace."},
    {"hard_diag", (PyCFunction)(void (*)(void))NativeWorkspace_hard_diag, METH_VARARGS | METH_KEYWORDS, "Inspect last per-word hard-decode diagnostic records stored in workspace."},
    {"__enter__", (PyCFunction)NativeWorkspace_enter, METH_NOARGS, "Enter context manager."},
    {"__exit__", (PyCFunction)NativeWorkspace_exit, METH_VARARGS, "Exit context manager."},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef NativeWorkspace_getset[] = {
    {"nbytes", (getter)NativeWorkspace_get_prop, NULL, "Logical workspace size in bytes", (void *)(uintptr_t)0u},
    {"closed", (getter)NativeWorkspace_get_prop, NULL, "True if closed", (void *)(uintptr_t)1u},
    {"address", (getter)NativeWorkspace_get_prop, NULL, "64-byte-aligned native pointer address", (void *)(uintptr_t)2u},
    {NULL, NULL, NULL, NULL, NULL}
};

/* --------------------------------------------------------------------------
 * Preallocated BatchScratch acquisition & release (0 steady-state C malloc!)
 * -------------------------------------------------------------------------- */

typedef struct {
    BatchScratch *scr;
    NativeWorkspaceObj *ws_owner;
    int raw_pool_slot;
} ScratchHandle;

typedef enum {
    SCRATCH_ACQ_OK = 0,
    SCRATCH_ACQ_UNINIT = -1,
    SCRATCH_ACQ_REENTRANT = -2,
    SCRATCH_ACQ_RAW_BUSY = -3
} ScratchAcquireRc;

static int acquire_batch_scratch(PyObject *ws_arg, ScratchHandle *out) {
    out->scr = NULL;
    out->ws_owner = NULL;
    out->raw_pool_slot = -1;

    if (ws_arg != NULL && PyObject_TypeCheck(ws_arg, &NativeWorkspaceType)) {
        NativeWorkspaceObj *ws = (NativeWorkspaceObj *)ws_arg;
        if (ws->owner_pid != bc_current_pid()) {
            return SCRATCH_ACQ_UNINIT;
        }
        if (!ws->lock_init || !ws->scratch_mu_init || !ws->scratch_cv_init) {
            return SCRATCH_ACQ_UNINIT;
        }
        const bc_tid_t self_tid = bc_tid_self();
        int bad_state = 0;
        int reentrant = 0;
        int need_wait = 0;
        BatchScratch *stg = NULL;
        bc_mutex_lock(&ws->scratch_mu);
        if (bc_atomic_load_int(&ws->initialized) == 0 || ws->scratch == NULL) {
            bad_state = 1;
        } else if (!ws->scratch_in_use) {
            ws->scratch_in_use = 1;
            ws->scratch_owner = self_tid;
            stg = ws->scratch;
        } else if (bc_tid_equal(ws->scratch_owner, self_tid)) {
            reentrant = 1;
        } else {
            need_wait = 1;
        }
        bc_mutex_unlock(&ws->scratch_mu);

        if (bad_state) {
            return SCRATCH_ACQ_UNINIT;
        }
        if (reentrant) {
            return SCRATCH_ACQ_REENTRANT;
        }
        Py_INCREF(ws);
        if (need_wait) {
            Py_BEGIN_ALLOW_THREADS
            bc_mutex_lock(&ws->scratch_mu);
            while (ws->scratch_in_use &&
                   !bc_tid_equal(ws->scratch_owner, self_tid) &&
                   bc_atomic_load_int(&ws->initialized) != 0 &&
                   ws->scratch != NULL) {
                bc_cond_wait(&ws->scratch_cv, &ws->scratch_mu);
            }
            if (bc_atomic_load_int(&ws->initialized) == 0 || ws->scratch == NULL) {
                bad_state = 1;
            } else if (ws->scratch_in_use) {
                reentrant = 1;
            } else {
                ws->scratch_in_use = 1;
                ws->scratch_owner = self_tid;
                stg = ws->scratch;
            }
            bc_mutex_unlock(&ws->scratch_mu);
            Py_END_ALLOW_THREADS
            if (bad_state || reentrant) {
                Py_DECREF(ws);
                return reentrant ? SCRATCH_ACQ_REENTRANT : SCRATCH_ACQ_UNINIT;
            }
        }
        out->scr = stg;
        out->ws_owner = ws;
        out->raw_pool_slot = -1;
        return SCRATCH_ACQ_OK;
    }

    RawSyncState *sync = NULL;
    if (bc_ensure_raw_sync_ready(&sync) != 0) {
        return SCRATCH_ACQ_RAW_BUSY;
    }
    int slot = -1;
    bc_static_mutex_lock(&sync->batch_mu);
    if (g_raw_batch_free_mask != 0u) {
        slot = first_free_raw_pool_slot(g_raw_batch_free_mask);
        g_raw_batch_free_mask &= ~(1u << (unsigned)slot);
    }
    bc_static_mutex_unlock(&sync->batch_mu);

    if (slot < 0) {
        return SCRATCH_ACQ_RAW_BUSY;
    }

    out->scr = &g_raw_batch_pool[slot];
    out->ws_owner = NULL;
    out->raw_pool_slot = slot;
    return SCRATCH_ACQ_OK;
}

static void release_batch_scratch_empty(ScratchHandle *h, NativeWorkspaceObj **out_ws) {
    *out_ws = NULL;
    if (h->scr == NULL) {
        return;
    }
    if (h->ws_owner != NULL) {
        NativeWorkspaceObj *ws = h->ws_owner;
        if (ws->owner_pid == bc_current_pid()) {
            bc_mutex_lock(&ws->scratch_mu);
            ws->scratch_in_use = 0;
            memset(&ws->scratch_owner, 0, sizeof(ws->scratch_owner));
            bc_cond_signal(&ws->scratch_cv);
            bc_mutex_unlock(&ws->scratch_mu);
        }
        *out_ws = ws;
    } else if (h->raw_pool_slot >= 0 && h->raw_pool_slot < RAW_BATCH_POOL_SLOTS) {
        RawSyncState *sync = NULL;
        if (bc_ensure_raw_sync_ready(&sync) == 0) {
            bc_static_mutex_lock(&sync->batch_mu);
            g_raw_batch_free_mask |= (1u << (unsigned)h->raw_pool_slot);
            bc_cond_signal(&sync->batch_cv);
            bc_static_mutex_unlock(&sync->batch_mu);
        }
    }
    h->scr = NULL;
    h->ws_owner = NULL;
    h->raw_pool_slot = -1;
}

static size_t detach_and_release_batch_scratch(
    ScratchHandle *h,
    size_t retained_reps,
    PyObject **out_reps,
    NativeWorkspaceObj **out_ws) {
    *out_ws = NULL;
    if (h->scr == NULL) {
        return 0u;
    }
    if (retained_reps > BOBCAT_MAX_WORDS) {
        retained_reps = BOBCAT_MAX_WORDS;
    }
    for (size_t i = 0u; i < retained_reps; ++i) {
        out_reps[i] = h->scr->rep_objs[i];
        h->scr->rep_objs[i] = NULL;
    }
    release_batch_scratch_empty(h, out_ws);
    return retained_reps;
}

/* --------------------------------------------------------------------------
 * NativeVaraState & NativePlan
 * -------------------------------------------------------------------------- */

typedef struct {
    PyObject_HEAD
    uint8_t *storage;
    size_t storage_bytes;
    uint32_t k;
    bobcat_vara_state_t *state;
    int64_t owner_pid;
    bc_mutex_t lock;
    int lock_init;
    int closed;
} NativeVaraStateObj;

static PyTypeObject NativeVaraStateType;

static void NativeVaraState_dealloc(NativeVaraStateObj *self) {
    if (self->owner_pid != bc_current_pid()) {
        uint8_t *detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        self->state = NULL;
        self->closed = 1;
        self->lock_init = 0;
        bc_aligned_free_raw(detached);
        Py_TYPE(self)->tp_free((PyObject *)self);
        return;
    }
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        self->closed = 1;
        self->state = NULL;
        uint8_t *detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        bc_mutex_unlock(&self->lock);
        bc_aligned_free_raw(detached);
        bc_mutex_destroy(&self->lock);
        self->lock_init = 0;
    } else if (self->storage != NULL) {
        uint8_t *detached = self->storage;
        self->storage = NULL;
        bc_aligned_free_raw(detached);
    }
    Py_TYPE(self)->tp_free((PyObject *)self);
}

static PyObject *NativeVaraState_close(NativeVaraStateObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        uint8_t *detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        self->state = NULL;
        self->closed = 1;
        self->lock_init = 0;
        bc_aligned_free_raw(detached);
        Py_RETURN_NONE;
    }
    if (self->lock_init) {
        uint8_t *detached = NULL;
        Py_BEGIN_ALLOW_THREADS
        bc_mutex_lock(&self->lock);
        self->closed = 1;
        self->state = NULL;
        detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        bc_mutex_unlock(&self->lock);
        bc_aligned_free_raw(detached);
        Py_END_ALLOW_THREADS
    }
    Py_RETURN_NONE;
}

static PyObject *NativeVaraState_enter(NativeVaraStateObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        return raise_lock_error(LOCK_STATE_FORKED);
    }
    int is_closed = 1;
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        is_closed = self->closed;
        bc_mutex_unlock(&self->lock);
    }
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "VaraState is closed");
    }
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *NativeVaraState_exit(NativeVaraStateObj *self, PyObject *args) {
    (void)args;
    return NativeVaraState_close(self, NULL);
}

static PyObject *NativeVaraState_get_prop(NativeVaraStateObj *self, void *closure) {
    uintptr_t which = (uintptr_t)closure;
    if (self->owner_pid != bc_current_pid()) {
        if (which == 1u) {
            return PyBool_FromLong(1);
        }
        return raise_lock_error(LOCK_STATE_FORKED);
    }
    int is_closed = 1;
    size_t sb = 0u;
    if (self->lock_init) {
        bc_mutex_lock(&self->lock);
        is_closed = self->closed;
        sb = self->storage_bytes;
        bc_mutex_unlock(&self->lock);
    }
    if (which == 0u) return PyLong_FromSize_t(sb);
    return PyBool_FromLong(is_closed);
}

static PyMethodDef NativeVaraState_methods[] = {
    {"close", (PyCFunction)NativeVaraState_close, METH_NOARGS, "Close VARA state and free aligned storage."},
    {"__enter__", (PyCFunction)NativeVaraState_enter, METH_NOARGS, "Enter context manager."},
    {"__exit__", (PyCFunction)NativeVaraState_exit, METH_VARARGS, "Exit context manager."},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef NativeVaraState_getset[] = {
    {"storage_bytes", (getter)NativeVaraState_get_prop, NULL, "State storage size in bytes", (void *)(uintptr_t)0u},
    {"closed", (getter)NativeVaraState_get_prop, NULL, "True if closed", (void *)(uintptr_t)1u},
    {NULL, NULL, NULL, NULL, NULL}
};

typedef struct {
    PyObject_HEAD
    uint8_t *storage;
    size_t storage_bytes;
    size_t batch;
    const bobcat_plan_t *plan;
    bobcat_geometry_t geom;
    int64_t owner_pid;
    bc_rwlock_t rwlock;
    int rwlock_init;
    int closed;
} NativePlanObj;

static PyTypeObject NativePlanType;

static void NativePlan_dealloc(NativePlanObj *self) {
    if (self->owner_pid != bc_current_pid()) {
        uint8_t *detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        self->plan = NULL;
        self->closed = 1;
        self->rwlock_init = 0;
        bc_aligned_free_raw(detached);
        Py_TYPE(self)->tp_free((PyObject *)self);
        return;
    }
    if (self->rwlock_init) {
        bc_rwlock_wrlock(&self->rwlock);
        self->closed = 1;
        self->plan = NULL;
        uint8_t *detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        bc_rwlock_wrunlock(&self->rwlock);
        bc_aligned_free_raw(detached);
        bc_rwlock_destroy(&self->rwlock);
        self->rwlock_init = 0;
    } else if (self->storage != NULL) {
        uint8_t *detached = self->storage;
        self->storage = NULL;
        bc_aligned_free_raw(detached);
    }
    Py_TYPE(self)->tp_free((PyObject *)self);
}

static PyObject *NativePlan_close(NativePlanObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        uint8_t *detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        self->plan = NULL;
        self->closed = 1;
        self->rwlock_init = 0;
        bc_aligned_free_raw(detached);
        Py_RETURN_NONE;
    }
    if (self->rwlock_init) {
        uint8_t *detached = NULL;
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_wrlock(&self->rwlock);
        self->closed = 1;
        self->plan = NULL;
        detached = self->storage;
        self->storage = NULL;
        self->storage_bytes = 0u;
        bc_rwlock_wrunlock(&self->rwlock);
        bc_aligned_free_raw(detached);
        Py_END_ALLOW_THREADS
    }
    Py_RETURN_NONE;
}

static PyObject *NativePlan_enter(NativePlanObj *self, PyObject *Py_UNUSED(ignored)) {
    if (self->owner_pid != bc_current_pid()) {
        return raise_lock_error(LOCK_PLAN_FORKED);
    }
    int is_closed = 1;
    if (self->rwlock_init) {
        bc_rwlock_rdlock(&self->rwlock);
        is_closed = self->closed;
        bc_rwlock_rdunlock(&self->rwlock);
    }
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Plan is closed");
    }
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *NativePlan_exit(NativePlanObj *self, PyObject *args) {
    (void)args;
    return NativePlan_close(self, NULL);
}

static PyObject *NativePlan_get_prop(NativePlanObj *self, void *closure) {
    uintptr_t idx = (uintptr_t)closure;
    if (self->owner_pid != bc_current_pid()) {
        if (idx == 0u) {
            return PyBool_FromLong(1);
        }
        return raise_lock_error(LOCK_PLAN_FORKED);
    }
    int is_closed = 1;
    bobcat_geometry_t g;
    size_t batch = 0u;
    memset(&g, 0, sizeof(g));
    if (self->rwlock_init) {
        bc_rwlock_rdlock(&self->rwlock);
        is_closed = self->closed;
        g = self->geom;
        batch = self->batch;
        bc_rwlock_rdunlock(&self->rwlock);
    }
    if (idx == 0u) return PyBool_FromLong(is_closed);
    if (is_closed) {
        return raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Plan is closed");
    }
    switch (idx) {
        case 1u: return PyLong_FromUnsignedLong((unsigned long)g.codec);
        case 2u: return PyLong_FromSize_t(batch);
        case 3u: return PyLong_FromUnsignedLong((unsigned long)g.min_looks);
        case 4u: return PyLong_FromUnsignedLong((unsigned long)g.mandatory_checks);
        case 5u: return PyLong_FromUnsignedLong((unsigned long)g.max_batch);
        case 6u: return PyLong_FromSize_t(g.data_bits);
        case 7u: return PyLong_FromSize_t(g.wire_bits);
        case 8u: return PyLong_FromSize_t(g.data_bytes);
        case 9u: return PyLong_FromSize_t(g.wire_bytes);
        case 10u: return PyLong_FromSize_t(g.workspace_bytes);
        case 11u: return PyLong_FromSize_t(g.plan_bytes);
        default: Py_RETURN_NONE;
    }
}

static PyMethodDef NativePlan_methods[] = {
    {"close", (PyCFunction)NativePlan_close, METH_NOARGS, "Close Plan and free 64B-aligned native plan storage."},
    {"__enter__", (PyCFunction)NativePlan_enter, METH_NOARGS, "Enter context manager."},
    {"__exit__", (PyCFunction)NativePlan_exit, METH_VARARGS, "Exit context manager."},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef NativePlan_getset[] = {
    {"closed", (getter)NativePlan_get_prop, NULL, "True if closed", (void *)(uintptr_t)0u},
    {"codec", (getter)NativePlan_get_prop, NULL, "BOBCAT_CODEC_* identifier", (void *)(uintptr_t)1u},
    {"batch", (getter)NativePlan_get_prop, NULL, "Compiled batch size", (void *)(uintptr_t)2u},
    {"min_looks", (getter)NativePlan_get_prop, NULL, "Minimum policy looks required", (void *)(uintptr_t)3u},
    {"mandatory_checks", (getter)NativePlan_get_prop, NULL, "BOBCAT_CHECK_* bitmask", (void *)(uintptr_t)4u},
    {"max_batch", (getter)NativePlan_get_prop, NULL, "Maximum batch size supported by plan", (void *)(uintptr_t)5u},
    {"data_bits", (getter)NativePlan_get_prop, NULL, "Logical data bits", (void *)(uintptr_t)6u},
    {"wire_bits", (getter)NativePlan_get_prop, NULL, "Wire codeword / observation bits", (void *)(uintptr_t)7u},
    {"data_bytes", (getter)NativePlan_get_prop, NULL, "Packed payload bytes", (void *)(uintptr_t)8u},
    {"wire_bytes", (getter)NativePlan_get_prop, NULL, "Packed wire codeword bytes", (void *)(uintptr_t)9u},
    {"workspace_bytes", (getter)NativePlan_get_prop, NULL, "Required 64B-aligned workspace bytes", (void *)(uintptr_t)10u},
    {"plan_bytes", (getter)NativePlan_get_prop, NULL, "Compiled plan arena bytes", (void *)(uintptr_t)11u},
    {NULL, NULL, NULL, NULL, NULL}
};

/* --------------------------------------------------------------------------
 * Strict PEP 3118 buffer & unified Workspace acquisition helpers
 * -------------------------------------------------------------------------- */

static int has_negative_stride(const Py_buffer *view) {
    if (view->strides != NULL) {
        for (int d = 0; d < view->ndim; ++d) {
            if (view->strides[d] < 0) {
                return 1;
            }
        }
    }
    return 0;
}

static int is_little_endian_host(void) {
    const uint16_t one = 1u;
    return *((const uint8_t *)&one) == 1u;
}

static int match_pep3118_fmt(const char *fmt, char req_fmt, size_t item_bytes) {
    if (fmt == NULL) {
        return 0;
    }
    const char *p = fmt;
    if (p[0] == '@' || p[0] == '=') {
        ++p;
    } else if (item_bytes == 1u && (p[0] == '<' || p[0] == '>' || p[0] == '!')) {
        ++p;
    } else if (p[0] == '<' && is_little_endian_host()) {
        ++p;
    } else if ((p[0] == '>' || p[0] == '!') && !is_little_endian_host()) {
        ++p;
    }
    return (p[0] == req_fmt && p[1] == 0);
}

static int acquire_byte_buf(
    PyObject *obj,
    int writable,
    size_t expected_bytes,
    int require_exact,
    const char *label,
    Py_buffer *out) {
    memset(out, 0, sizeof(*out));
    if (PyUnicode_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be a bytes-like buffer, not str", label);
        return -1;
    }
    int flags = PyBUF_ND | PyBUF_STRIDES | PyBUF_FORMAT | (writable ? PyBUF_WRITABLE : 0);
    if (PyObject_GetBuffer(obj, out, flags) < 0) {
        return -1;
    }
    if (out->len < 0 || (out->len > 0 && out->buf == NULL) ||
        has_negative_stride(out) || !PyBuffer_IsContiguous(out, 'C')) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_ValueError, "%s must be C-contiguous with non-negative strides", label);
        return -1;
    }
    const char *fmt = out->format;
    if (out->itemsize != 1 ||
        (fmt != NULL && !(match_pep3118_fmt(fmt, 'B', 1u) || match_pep3118_fmt(fmt, 'c', 1u)))) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_TypeError, "%s must have uint8 (B) byte dtype", label);
        return -1;
    }
    if (require_exact && (size_t)out->len != expected_bytes) {
        size_t got = (size_t)out->len;
        PyBuffer_Release(out);
        raise_bobcat_status(
            (got < expected_bytes) ? BOBCAT_ERR_BUFFER_TOO_SMALL : BOBCAT_ERR_INVALID_ARG,
            label);
        return -1;
    }
    return 0;
}

static int acquire_typed_buf_ex(
    PyObject *obj,
    int writable,
    char req_fmt,
    size_t item_bytes,
    size_t expected_count,
    int require_exact,
    int require_item_align,
    const char *label,
    Py_buffer *out) {
    memset(out, 0, sizeof(*out));
    if (PyUnicode_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be a typed buffer, not str", label);
        return -1;
    }
    int flags = PyBUF_ND | PyBUF_STRIDES | PyBUF_FORMAT | (writable ? PyBUF_WRITABLE : 0);
    if (PyObject_GetBuffer(obj, out, flags) < 0) {
        return -1;
    }
    if (out->len < 0 || (out->len > 0 && out->buf == NULL) ||
        has_negative_stride(out) || !PyBuffer_IsContiguous(out, 'C')) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_ValueError, "%s must be C-contiguous with non-negative strides", label);
        return -1;
    }
    if ((size_t)out->itemsize != item_bytes ||
        ((size_t)out->len % item_bytes) != 0u ||
        !match_pep3118_fmt(out->format, req_fmt, item_bytes)) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_TypeError, "%s requires buffer format %c (%zu-byte items)", label, req_fmt, item_bytes);
        return -1;
    }
    if (require_item_align && out->buf != NULL && (((uintptr_t)out->buf) % item_bytes) != 0u) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_ValueError, "%s buffer pointer is misaligned for %zu-byte items", label, item_bytes);
        return -1;
    }
    size_t got_count = (size_t)out->len / item_bytes;
    if (require_exact && got_count != expected_count) {
        PyBuffer_Release(out);
        raise_bobcat_status(
            (got_count < expected_count) ? BOBCAT_ERR_BUFFER_TOO_SMALL : BOBCAT_ERR_INVALID_ARG,
            label);
        return -1;
    }
    return 0;
}

static int acquire_typed_buf(
    PyObject *obj,
    int writable,
    char req_fmt,
    size_t item_bytes,
    size_t expected_count,
    int require_exact,
    const char *label,
    Py_buffer *out) {
    return acquire_typed_buf_ex(obj, writable, req_fmt, item_bytes, expected_count, require_exact, 1, label, out);
}

static int acquire_llr_buf(
    PyObject *obj,
    uint32_t width,
    size_t expected_count,
    int require_exact,
    const char *label,
    Py_buffer *out,
    bobcat_llr_t *llr_out) {
    if (width == 8u) {
        if (acquire_typed_buf_ex(obj, 0, 'b', 1u, expected_count, require_exact, 0, label, out) < 0) {
            return -1;
        }
        llr_out->data = out->buf;
        llr_out->count = (size_t)out->len;
        llr_out->width = (out->len == 0 && out->buf == NULL) ? 0u : 8u;
        return 0;
    }
    if (width == 16u) {
        /* B-34: bobcat_llr_i16 accepts arbitrary byte alignment safely */
        if (acquire_typed_buf_ex(obj, 0, 'h', 2u, expected_count, require_exact, 0, label, out) < 0) {
            return -1;
        }
        llr_out->data = out->buf;
        llr_out->count = (size_t)out->len / 2u;
        llr_out->width = (out->len == 0 && out->buf == NULL) ? 0u : 16u;
        return 0;
    }
    raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "LLR width must be 8 or 16");
    return -1;
}

typedef struct {
    NativeWorkspaceObj *ws_obj;
    Py_buffer raw_view;
    int has_raw_view;
    int raw_claim_slot;
    int ws_locked;
    int ws_claim_slot;
} WsHandle;

static int acquire_ws_arg(PyObject *obj, WsHandle *out) {
    out->ws_obj = NULL;
    out->has_raw_view = 0;
    out->raw_claim_slot = -1;
    out->ws_locked = 0;
    out->ws_claim_slot = -1;
    memset(&out->raw_view, 0, sizeof(out->raw_view));
    if (PyObject_TypeCheck(obj, &NativeWorkspaceType)) {
        out->ws_obj = (NativeWorkspaceObj *)obj;
        if (out->ws_obj->owner_pid != bc_current_pid()) {
            (void)raise_lock_error(LOCK_WS_FORKED);
            return -1;
        }
        if (!out->ws_obj->lock_init ||
            bc_atomic_load_int(&out->ws_obj->initialized) == 0) {
            raise_bobcat_status(BOBCAT_ERR_BAD_STATE, "Workspace uninitialized");
            return -1;
        }
        Py_INCREF(out->ws_obj);
        return 0;
    }
    if (acquire_byte_buf(obj, 1, 0u, 0, "workspace", &out->raw_view) < 0) {
        return -1;
    }
    out->has_raw_view = 1;
    if (out->raw_view.buf == NULL || (((uintptr_t)out->raw_view.buf) & 63u) != 0u) {
        PyBuffer_Release(&out->raw_view);
        out->has_raw_view = 0;
        raise_bobcat_status(BOBCAT_ERR_UNALIGNED_WORKSPACE, "workspace buffer is not 64-byte aligned");
        return -1;
    }
    int claim_rc = raw_ws_try_claim_nogil(out->raw_view.buf, (size_t)out->raw_view.len, &out->raw_claim_slot);
    if (claim_rc != LOCK_OK) {
        PyBuffer_Release(&out->raw_view);
        out->has_raw_view = 0;
        (void)raise_lock_error(claim_rc);
        return -1;
    }
    return 0;
}

static int ws_enter_nogil(WsHandle *h, bobcat_rw_t *out_rw) {
    out_rw->data = NULL;
    out_rw->bytes = 0u;
    h->ws_locked = 0;
    h->ws_claim_slot = -1;
    if (h->ws_obj != NULL) {
        if (h->ws_obj->owner_pid != bc_current_pid()) {
            return LOCK_WS_FORKED;
        }
        bc_mutex_lock(&h->ws_obj->lock);
        h->ws_locked = 1;
        if (h->ws_obj->closed || h->ws_obj->buf == NULL) {
            bc_mutex_unlock(&h->ws_obj->lock);
            h->ws_locked = 0;
            return LOCK_WS_CLOSED;
        }
        int claim_rc = raw_ws_try_claim_nogil(h->ws_obj->buf, h->ws_obj->nbytes, &h->ws_claim_slot);
        if (claim_rc != LOCK_OK) {
            bc_mutex_unlock(&h->ws_obj->lock);
            h->ws_locked = 0;
            return claim_rc;
        }
        out_rw->data = h->ws_obj->buf;
        out_rw->bytes = h->ws_obj->nbytes;
        return LOCK_OK;
    }
    out_rw->data = h->raw_view.buf;
    out_rw->bytes = (size_t)h->raw_view.len;
    return LOCK_OK;
}

static void ws_leave_nogil(WsHandle *h) {
    if (h->ws_claim_slot >= 0) {
        raw_ws_release(h->ws_claim_slot);
        h->ws_claim_slot = -1;
    }
    if (h->ws_locked && h->ws_obj != NULL) {
        bc_mutex_unlock(&h->ws_obj->lock);
        h->ws_locked = 0;
    }
}

static void release_ws_arg(WsHandle *h) {
    if (h->raw_claim_slot >= 0) {
        raw_ws_release(h->raw_claim_slot);
        h->raw_claim_slot = -1;
    }
    if (h->has_raw_view) {
        PyBuffer_Release(&h->raw_view);
        h->has_raw_view = 0;
    }
    if (h->ws_obj != NULL) {
        Py_DECREF(h->ws_obj);
        h->ws_obj = NULL;
    }
}

static int extract_params_bytes(PyObject *obj, void *dst, size_t expected_sz, const char *name) {
    if (!PyBytes_Check(obj) || (size_t)PyBytes_GET_SIZE(obj) != expected_sz) {
        PyErr_Format(PyExc_TypeError, "%s must be frozen %zu-byte params bytes", name, expected_sz);
        return -1;
    }
    memcpy(dst, PyBytes_AS_STRING(obj), expected_sz);
    return 0;
}

static PyObject *g_int_ok = NULL;
static PyObject *g_int_uncorrectable = NULL;
static PyObject *g_int_rejected = NULL;
static PyObject *g_int_bad_state = NULL;
static PyObject *g_int_budget = NULL;

static PyObject *finish_status(bobcat_status_t st, int raise_on_err) {
    if (st == BOBCAT_OK) {
        Py_INCREF(g_int_ok);
        return g_int_ok;
    }
    if (!raise_on_err) {
        if (st == BOBCAT_ERR_REJECTED_UNVERIFIED) {
            Py_INCREF(g_int_rejected);
            return g_int_rejected;
        }
        if (st == BOBCAT_ERR_UNCORRECTABLE) {
            Py_INCREF(g_int_uncorrectable);
            return g_int_uncorrectable;
        }
        if (st == BOBCAT_ERR_BUDGET_EXHAUSTED && g_int_budget != NULL) {
            Py_INCREF(g_int_budget);
            return g_int_budget;
        }
    }
    return raise_bobcat_status(st, NULL);
}

typedef enum {
    DEFER_NONE = 0,
    DEFER_FINISH_STATUS = 1,
    DEFER_LOCK_ERROR = 2,
    DEFER_STATUS = 3,
    DEFER_TYPE_ERROR = 4,
    DEFER_CACHED_BAD_STATE = 5
} DeferredKind;

static const char *scratch_acq_detail(int scr_rc) {
    if (scr_rc == SCRATCH_ACQ_REENTRANT) {
        return "reentrant Workspace batch scratch acquisition on same thread";
    }
    if (scr_rc == SCRATCH_ACQ_RAW_BUSY) {
        return "raw workspace batch scratch pool busy (16/16 static slots active); pass bobcat.Workspace for dedicated scratch";
    }
    return "Workspace uninitialized";
}

static PyObject *materialize_deferred_outcome(
    DeferredKind kind,
    bobcat_status_t st,
    int lock_err,
    const char *detail,
    int raise_flag) {
    switch (kind) {
        case DEFER_FINISH_STATUS:
            return finish_status(st, raise_flag);
        case DEFER_LOCK_ERROR:
            return raise_lock_error(lock_err);
        case DEFER_STATUS:
            return raise_bobcat_status(st, detail);
        case DEFER_TYPE_ERROR:
            PyErr_SetString(PyExc_TypeError, (detail != NULL) ? detail : "invalid argument type");
            return NULL;
        case DEFER_CACHED_BAD_STATE:
            Py_INCREF(g_int_bad_state);
            return g_int_bad_state;
        case DEFER_NONE:
        default:
            return NULL;
    }
}

static BOBCAT_NOINLINE void cleanup_batch_with_retained_reps(
    ScratchHandle *sh,
    size_t retained_reps,
    WsHandle *wsh,
    Py_buffer *b0,
    Py_buffer *b1,
    Py_buffer *b2,
    Py_buffer *b3) {
    PyObject *detached_reps[BOBCAT_MAX_WORDS];
    NativeWorkspaceObj *detached_ws = NULL;
    const size_t n_detached = detach_and_release_batch_scratch(
        sh, retained_reps, detached_reps, &detached_ws);
    if (wsh != NULL) release_ws_arg(wsh);
    if (b0 != NULL) PyBuffer_Release(b0);
    if (b1 != NULL) PyBuffer_Release(b1);
    if (b2 != NULL) PyBuffer_Release(b2);
    if (b3 != NULL) PyBuffer_Release(b3);
    for (size_t i = 0u; i < n_detached; ++i) {
        Py_XDECREF(detached_reps[i]);
    }
    Py_XDECREF(detached_ws);
}

/* --------------------------------------------------------------------------
 * Fastcall hot-path entrypoints (0 B / 0 B tracemalloc & 0 C malloc)
 * -------------------------------------------------------------------------- */

/* _bind_fn_table(tuple_of_67_ints, exc_tuple_of_6) */
static PyObject *py_bind_fn_table(PyObject *Py_UNUSED(self), PyObject *args) {
    PyObject *fn_seq = NULL;
    PyObject *exc_seq = NULL;
    if (!PyArg_ParseTuple(args, "OO", &fn_seq, &exc_seq)) {
        return NULL;
    }
    if (!PyTuple_Check(fn_seq) || PyTuple_GET_SIZE(fn_seq) != 67) {
        PyErr_SetString(PyExc_ValueError, "fn_seq must be a 67-element tuple of function addresses");
        return NULL;
    }
    if (!PyTuple_Check(exc_seq) || PyTuple_GET_SIZE(exc_seq) != 6) {
        PyErr_SetString(PyExc_ValueError, "exc_seq must be a 6-element tuple of exception classes");
        return NULL;
    }
    uintptr_t addrs[67];
    for (int i = 0; i < 67; ++i) {
        unsigned long long v = PyLong_AsUnsignedLongLong(PyTuple_GET_ITEM(fn_seq, i));
        if (PyErr_Occurred() || v == 0ULL) {
            if (!PyErr_Occurred()) {
                PyErr_Format(PyExc_ValueError, "NULL function pointer at slot %d", i);
            }
            return NULL;
        }
        addrs[i] = (uintptr_t)v;
    }

    BobcatFnTable tbl;
    _Static_assert(sizeof(BobcatFnTable) == 67 * sizeof(void *), "BobcatFnTable must have 67 pointers");
    memcpy(&tbl, addrs, sizeof(tbl));

    uint32_t abi = tbl.abi_version();
    if (abi != BOBCAT_SD_ABI_VERSION) {
        PyErr_Format(PyExc_RuntimeError, "BOBCAT ABI mismatch: header=0x%08x library=0x%08x",
                     (unsigned)BOBCAT_SD_ABI_VERSION, (unsigned)abi);
        return NULL;
    }
    g_fn = tbl;
    g_fn_bound = 1;

    PyObject **targets[6] = {
        &g_exc_base, &g_exc_rejected, &g_exc_uncorrectable,
        &g_exc_invalid_arg, &g_exc_unsupported, &g_exc_state
    };
    for (int i = 0; i < 6; ++i) {
        PyObject *cls = PyTuple_GET_ITEM(exc_seq, i);
        Py_INCREF(cls);
        Py_XDECREF(*targets[i]);
        *targets[i] = cls;
    }
    Py_RETURN_NONE;
}

typedef struct {
    const void *ptr;
    size_t len;
    int writable;
} PySpanCheck;

static bobcat_status_t check_py_spans_no_writable_overlap(const PySpanCheck *spans, size_t n) {
    for (size_t i = 0u; i < n; ++i) {
        if (spans[i].ptr == NULL || spans[i].len == 0u) {
            continue;
        }
        const uintptr_t a0 = (uintptr_t)spans[i].ptr;
        const uintptr_t a1 = a0 + spans[i].len;
        if (a1 < a0) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }
    for (size_t i = 0u; i < n; ++i) {
        if (spans[i].ptr == NULL || spans[i].len == 0u) {
            continue;
        }
        const uintptr_t a0 = (uintptr_t)spans[i].ptr;
        const uintptr_t a1 = a0 + spans[i].len;
        for (size_t j = i + 1u; j < n; ++j) {
            if (spans[j].ptr == NULL || spans[j].len == 0u) {
                continue;
            }
            if (!spans[i].writable && !spans[j].writable) {
                continue;
            }
            const uintptr_t b0 = (uintptr_t)spans[j].ptr;
            const uintptr_t b1 = b0 + spans[j].len;
            if (a0 < b1 && b0 < a1) {
                return BOBCAT_ERR_OVERLAP;
            }
        }
    }
    return BOBCAT_OK;
}

/* quantize_fast(ctx, channel_or_sigma2_q20, samples_q12, width, out_llrs) */
static PyObject *py_quantize_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 5) {
        PyErr_SetString(PyExc_TypeError, "quantize_fast expects 5 arguments");
        return NULL;
    }
    if (!PyObject_TypeCheck(args[0], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "Expected NativeContext");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    bobcat_channel_model_t cm;
    if (PyObject_TypeCheck(args[1], &NativeChannelModelType)) {
        cm = ((NativeChannelModelObj *)args[1])->cm;
    } else if (args[1] == Py_None) {
        cm.sigma2_q20 = 524288u;
    } else if (!PyObject_TypeCheck(args[1], &NativeVerifyPolicyType)) {
        if (parse_u32_strict(args[1], &cm.sigma2_q20, "sigma2_q20") < 0) return NULL;
    } else {
        PyErr_SetString(PyExc_TypeError, "Expected ChannelModel or uint32 sigma2_q20 (not VerifyPolicy)");
        return NULL;
    }

    uint32_t width = 0u;
    if (parse_u32_strict(args[3], &width, "width") < 0) return NULL;
    if (width != 8u && width != 16u) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "quantize width must be 8 or 16");
    }

    Py_buffer samp_buf, out_buf;
    if (acquire_typed_buf(args[2], 0, 'h', 2u, 0u, 0, "samples_q12", &samp_buf) < 0) {
        return NULL;
    }
    size_t count = (size_t)samp_buf.len / 2u;
    char out_fmt = (width == 8u) ? 'b' : 'h';
    size_t out_item = (width == 8u) ? 1u : 2u;
    if (acquire_typed_buf(args[4], 1, out_fmt, out_item, count, 1, "llrs_out", &out_buf) < 0) {
        PyBuffer_Release(&samp_buf);
        return NULL;
    }

    bobcat_ro_t ro_s = { samp_buf.buf, (size_t)samp_buf.len };
    bobcat_rw_t rw_l = { out_buf.buf, (size_t)out_buf.len };
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        st = g_fn.quantize(ctx_obj->ctx, &cm, ro_s, width, rw_l);
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    PyBuffer_Release(&out_buf);
    PyBuffer_Release(&samp_buf);

    if (lock_err != LOCK_OK) {
        return raise_lock_error(lock_err);
    }
    return finish_status(st, 1);
}

/* verify_fast(ctx, policy, evidence_bytes, candidates_bytes, count, ws, out_verify_result) */
static PyObject *py_verify_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 7) {
        PyErr_SetString(PyExc_TypeError, "verify_fast expects 7 arguments");
        return NULL;
    }
    if (!PyObject_TypeCheck(args[0], &NativeContextType) ||
        !PyObject_TypeCheck(args[1], &NativeVerifyPolicyType) ||
        !PyObject_TypeCheck(args[6], &NativeVerifyResultType)) {
        PyErr_SetString(PyExc_TypeError, "Expected (NativeContext, NativeVerifyPolicy, ..., NativeVerifyResult)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    NativeVerifyPolicyObj *pol_obj = (NativeVerifyPolicyObj *)args[1];
    NativeVerifyResultObj *vr_obj = (NativeVerifyResultObj *)args[6];

    bobcat_evidence_t ev;
    if (extract_params_bytes(args[2], &ev, sizeof(ev), "evidence") < 0) return NULL;

    size_t count = 0u;
    if (parse_size_strict(args[4], &count, "count") < 0) return NULL;
    if (count == 0u || count > BOBCAT_MAX_CANDIDATES) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "count must be in 1..BOBCAT_MAX_CANDIDATES");
    }
    const size_t req_cand_bytes = count * sizeof(bobcat_candidate_t);

    Py_buffer cand_buf;
    if (acquire_byte_buf(args[3], 0, req_cand_bytes, 1, "candidates", &cand_buf) < 0) {
        return NULL;
    }
    if ((size_t)cand_buf.len != req_cand_bytes) {
        PyBuffer_Release(&cand_buf);
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "candidates byte length must equal count * sizeof(bobcat_candidate_t)");
    }
    bobcat_candidate_t stack_cands[BOBCAT_MAX_CANDIDATES];

    WsHandle wsh;
    if (acquire_ws_arg(args[5], &wsh) < 0) {
        PyBuffer_Release(&cand_buf);
        return NULL;
    }

    Py_INCREF(vr_obj);
    bobcat_verify_policy_t pol = pol_obj->pol;
    bobcat_verify_result_t local_vr = vr_obj->v;
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        bobcat_rw_t rw_ws = { NULL, 0u };
        lock_err = ws_enter_nogil(&wsh, &rw_ws);
        if (lock_err == LOCK_OK) {
            const PySpanCheck v_spans[2] = {
                { cand_buf.buf, (size_t)cand_buf.len, 0 },
                { rw_ws.data, rw_ws.bytes, 1 },
            };
            st = check_py_spans_no_writable_overlap(v_spans, 2u);
            if (st == BOBCAT_OK) {
                memcpy(stack_cands, cand_buf.buf, req_cand_bytes);
                st = g_fn.verify(ctx_obj->ctx, &pol, &ev, stack_cands, count, rw_ws, &local_vr);
            }
            ws_leave_nogil(&wsh);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    if (lock_err == LOCK_OK && st == BOBCAT_OK) {
        vr_obj->v = local_vr;
    }

    release_ws_arg(&wsh);
    PyBuffer_Release(&cand_buf);
    Py_DECREF(vr_obj);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* Generic byte-to-byte encode dispatcher:
 * encode_fast(kind, ctx, params_bytes, aux_bytes_or_none, words, data_buf, exp_in_bytes, ws, out_buf, exp_out_bytes)
 */
static PyObject *py_encode_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 10) {
        PyErr_SetString(PyExc_TypeError, "encode_fast expects 10 arguments");
        return NULL;
    }
    uint32_t kind = 0u;
    size_t words = 0u, exp_in = 0u, exp_out = 0u;
    if (parse_u32_strict(args[0], &kind, "kind") < 0) return NULL;
    if (!PyObject_TypeCheck(args[1], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "Expected NativeContext");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[1];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    if (parse_size_strict(args[4], &words, "words") < 0) return NULL;
    if (parse_size_strict(args[6], &exp_in, "exp_in") < 0) return NULL;
    if (parse_size_strict(args[9], &exp_out, "exp_out") < 0) return NULL;

    if (kind != 1u && words != 1u) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be 1 for non-RS1B codecs");
    }
    if (kind != 4u && args[3] != Py_None) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "unexpected auxiliary buffer");
    }

    union {
        bobcat_rs1b_params_t rs1b;
        bobcat_golay_short_params_t golay;
        bobcat_viterbi_wava_params_t vit;
        bobcat_osd_params_t osd;
        bobcat_ldpc_hf_params_t ldpc;
        bobcat_ble_params_t ble;
        bobcat_adsb_params_t adsb;
        bobcat_rfid_params_t rfid;
        bobcat_tpc_params_t tpc;
        bobcat_qr_model2_params_t qr;
    } p;
    memset(&p, 0, sizeof(p));

    Py_buffer gen_buf;
    int has_gen = 0;
    size_t req_in = 0u, req_out = 0u;
    int has_req_dims = 0;

    switch (kind) {
        case 1u: {
            if (extract_params_bytes(args[2], &p.rs1b, sizeof(p.rs1b), "rs1b_params") < 0) return NULL;
            if (words < 1u || words > BOBCAT_MAX_WORDS) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be in 1..BOBCAT_MAX_WORDS");
            }
            if (p.rs1b.n < 2u || p.rs1b.n > 255u || p.rs1b.k < 1u || p.rs1b.k >= p.rs1b.n) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid RS1B (n, k) dimensions");
            }
            if (!checked_mul_sz(words, (size_t)p.rs1b.k, &req_in) ||
                !checked_mul_sz(words, (size_t)p.rs1b.n, &req_out)) {
                return raise_bobcat_status(BOBCAT_ERR_OVERFLOW, "RS1B batch byte length overflow");
            }
            has_req_dims = 1;
            break;
        }
        case 2u: {
            if (extract_params_bytes(args[2], &p.golay, sizeof(p.golay), "golay_params") < 0) return NULL;
            size_t cw_bits = 0u;
            int gd_rc = golay_short_dims(p.golay.profile, p.golay.copies, &req_in, &req_out, &cw_bits);
            if (gd_rc < 0) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid GolayShort copies parameter");
            }
            has_req_dims = gd_rc;
            break;
        }
        case 3u: {
            if (extract_params_bytes(args[2], &p.vit, sizeof(p.vit), "viterbi_params") < 0) return NULL;
            size_t coded_bits = 0u;
            has_req_dims = viterbi_dims(&p.vit, 0, &req_in, &req_out, &coded_bits);
            break;
        }
        case 4u: {
            if (extract_params_bytes(args[2], &p.osd, sizeof(p.osd), "osd_params") < 0) return NULL;
            size_t n_bits = 0u, gen_bytes = 0u;
            int need_gen = 0;
            int od_rc = osd_dims(&p.osd, &req_in, &req_out, &n_bits, &gen_bytes, &need_gen);
            if (od_rc < 0) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid OSD (n, k) dimensions");
            }
            has_req_dims = od_rc;
            if (args[3] != Py_None) {
                if (has_req_dims && !need_gen) {
                    return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "preset OSD forbids custom generator");
                }
                if (acquire_byte_buf(args[3], 0, gen_bytes, has_req_dims ? 1 : 0, "generator", &gen_buf) < 0) {
                    return NULL;
                }
                has_gen = 1;
                p.osd.generator.data = gen_buf.buf;
                p.osd.generator.bytes = (size_t)gen_buf.len;
            } else {
                if (has_req_dims && need_gen) {
                    return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "custom OSD requires generator");
                }
                p.osd.generator.data = NULL;
                p.osd.generator.bytes = 0u;
            }
            break;
        }
        case 5u: {
            if (extract_params_bytes(args[2], &p.ldpc, sizeof(p.ldpc), "ldpc_params") < 0) return NULL;
            size_t n_wire = 0u;
            has_req_dims = ldpc_dims(&p.ldpc, &req_in, &req_out, &n_wire);
            break;
        }
        case 6u: {
            if (extract_params_bytes(args[2], &p.ble, sizeof(p.ble), "ble_params") < 0) return NULL;
            size_t chips = 0u;
            int ble_rc = ble_dims(&p.ble, &req_in, &req_out, &chips);
            if (ble_rc < 0) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid BLE pdu_bits");
            }
            has_req_dims = ble_rc;
            break;
        }
        case 7u: {
            if (extract_params_bytes(args[2], &p.adsb, sizeof(p.adsb), "adsb_params") < 0) return NULL;
            has_req_dims = 0;
            break;
        }
        case 8u: {
            if (extract_params_bytes(args[2], &p.rfid, sizeof(p.rfid), "rfid_params") < 0) return NULL;
            if (p.rfid.profile == BOBCAT_RFID_QUERY) {
                req_in = 3u;
                req_out = 3u;
                has_req_dims = 1;
            } else if (p.rfid.profile == BOBCAT_RFID_EPC) {
                req_in = 14u;
                req_out = 32u;
                has_req_dims = 1;
            }
            break;
        }
        case 9u: {
            if (extract_params_bytes(args[2], &p.tpc, sizeof(p.tpc), "tpc_params") < 0) return NULL;
            has_req_dims = 0;
            break;
        }
        case 10u: {
            if (extract_params_bytes(args[2], &p.qr, sizeof(p.qr), "qr_model2_params") < 0) return NULL;
            has_req_dims = 0;
            break;
        }
        default:
            PyErr_SetString(PyExc_ValueError, "Unknown encode kind");
            return NULL;
    }

    /* B-11: Only check exp_* hints when profile dimensions are recognized so unrecognized profiles reach C and return ERR_UNSUPPORTED_PROFILE */
    if (has_req_dims) {
        if ((exp_in != 0u && exp_in != req_in) || (exp_out != 0u && exp_out != req_out)) {
            if (has_gen) PyBuffer_Release(&gen_buf);
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "encode buffer length hint mismatches codec parameters");
        }
    }

    Py_buffer in_buf;
    if (acquire_byte_buf(args[5], 0, req_in, has_req_dims, "data", &in_buf) < 0) {
        if (has_gen) PyBuffer_Release(&gen_buf);
        return NULL;
    }
    Py_buffer out_buf;
    if (acquire_byte_buf(args[8], 1, req_out, has_req_dims, "codeword", &out_buf) < 0) {
        PyBuffer_Release(&in_buf);
        if (has_gen) PyBuffer_Release(&gen_buf);
        return NULL;
    }
    WsHandle wsh;
    if (acquire_ws_arg(args[7], &wsh) < 0) {
        PyBuffer_Release(&out_buf);
        PyBuffer_Release(&in_buf);
        if (has_gen) PyBuffer_Release(&gen_buf);
        return NULL;
    }

    bobcat_ro_t ro_in = { in_buf.buf, (size_t)in_buf.len };
    bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        bobcat_rw_t rw_ws = { NULL, 0u };
        lock_err = ws_enter_nogil(&wsh, &rw_ws);
        if (lock_err == LOCK_OK) {
            switch (kind) {
                case 1u: st = g_fn.rs1b_encode(ctx_obj->ctx, &p.rs1b, words, ro_in, rw_ws, rw_out); break;
                case 2u: st = g_fn.golay_short_encode(ctx_obj->ctx, &p.golay, ro_in, rw_ws, rw_out); break;
                case 3u: st = g_fn.viterbi_wava_encode(ctx_obj->ctx, &p.vit, ro_in, rw_ws, rw_out); break;
                case 4u: st = g_fn.osd_encode(ctx_obj->ctx, &p.osd, ro_in, rw_ws, rw_out); break;
                case 5u: st = g_fn.ldpc_hf_encode(ctx_obj->ctx, &p.ldpc, ro_in, rw_ws, rw_out); break;
                case 6u: st = g_fn.ble_encode(ctx_obj->ctx, &p.ble, ro_in, rw_ws, rw_out); break;
                case 7u: st = g_fn.adsb_encode(ctx_obj->ctx, &p.adsb, ro_in, rw_ws, rw_out); break;
                case 8u: st = g_fn.rfid_encode(ctx_obj->ctx, &p.rfid, ro_in, rw_ws, rw_out); break;
                case 9u: st = g_fn.tpc_encode(ctx_obj->ctx, &p.tpc, ro_in, rw_ws, rw_out); break;
                case 10u: st = g_fn.qr_model2_encode(ctx_obj->ctx, &p.qr, ro_in, rw_ws, rw_out); break;
                default: st = BOBCAT_ERR_INVALID_ARG; break;
            }
            ws_leave_nogil(&wsh);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    release_ws_arg(&wsh);
    PyBuffer_Release(&out_buf);
    PyBuffer_Release(&in_buf);
    if (has_gen) PyBuffer_Release(&gen_buf);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* Hard decode dispatcher:
 * decode_hard_fast(kind, ctx, params_bytes, words, rx_bytes, exp_rx, erased_or_none, ws, out_buf, exp_out, report_or_seq, raise_on_err)
 */
static PyObject *py_decode_hard_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 12) {
        PyErr_SetString(PyExc_TypeError, "decode_hard_fast expects 12 arguments");
        return NULL;
    }
    uint32_t kind = 0u, raise_flag = 1u;
    size_t words = 1u, exp_rx = 0u, exp_out = 0u;
    if (parse_u32_strict(args[0], &kind, "kind") < 0) return NULL;
    if (!PyObject_TypeCheck(args[1], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "Expected NativeContext");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[1];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    if (parse_size_strict(args[3], &words, "words") < 0) return NULL;
    if (parse_size_strict(args[5], &exp_rx, "exp_rx") < 0) return NULL;
    if (parse_size_strict(args[9], &exp_out, "exp_out") < 0) return NULL;
    if (parse_u32_strict(args[11], &raise_flag, "raise_on_err") < 0) return NULL;

    union {
        bobcat_rs1b_params_t rs1b;
        bobcat_golay_short_params_t golay;
        bobcat_tpc_params_t tpc;
    } p;
    memset(&p, 0, sizeof(p));

    size_t req_rx = 0u, req_out = 0u;
    int has_req_dims = 0;

    if (kind == 1u) {
        if (extract_params_bytes(args[2], &p.rs1b, sizeof(p.rs1b), "rs1b_params") < 0) return NULL;
        if (words < 1u || words > BOBCAT_MAX_WORDS) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be in 1..BOBCAT_MAX_WORDS");
        }
        if (p.rs1b.n < 2u || p.rs1b.n > 255u || p.rs1b.k < 1u || p.rs1b.k >= p.rs1b.n) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid RS1B (n, k) dimensions");
        }
        size_t req_data_bytes = 0u;
        if (!checked_mul_sz(words, (size_t)p.rs1b.k, &req_data_bytes) ||
            !checked_mul_sz(words, (size_t)p.rs1b.n, &req_rx)) {
            return raise_bobcat_status(BOBCAT_ERR_OVERFLOW, "RS1B batch byte length overflow");
        }
        (void)req_data_bytes;
        req_out = req_rx;
        has_req_dims = 1;
    } else if (kind == 2u) {
        if (words != 1u) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be 1 for GolayShort");
        }
        if (args[6] != Py_None) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "GolayShort hard decode does not accept erasure mask");
        }
        if (extract_params_bytes(args[2], &p.golay, sizeof(p.golay), "golay_params") < 0) return NULL;
        size_t cw_bits = 0u;
        int gd_rc = golay_short_dims(p.golay.profile, p.golay.copies, &req_out, &req_rx, &cw_bits);
        if (gd_rc < 0) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid GolayShort copies parameter");
        }
        has_req_dims = gd_rc;
    } else if (kind == 3u) {
        if (words != 1u) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be 1 for TPC");
        }
        if (args[6] != Py_None) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "TPC hard decode does not accept erasure mask");
        }
        if (extract_params_bytes(args[2], &p.tpc, sizeof(p.tpc), "tpc_params") < 0) return NULL;
        has_req_dims = 0;
    } else {
        PyErr_SetString(PyExc_ValueError, "Unknown hard decode kind");
        return NULL;
    }

    /* B-11: Do not reject nonzero hints when profile is unrecognized */
    if (has_req_dims) {
        if ((exp_rx != 0u && exp_rx != req_rx) || (exp_out != 0u && exp_out != req_out)) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "hard decode buffer length hint mismatches codec parameters");
        }
    }

    ScratchHandle sh = { NULL, NULL, -1 };
    size_t retained_reps = 0u;
    NativeHardResultObj *single_rep = NULL;
    bobcat_hard_result_t *batch_reps = NULL;

    Py_buffer rx_buf, er_buf, out_buf;
    int has_rx = 0, has_er = 0, has_out = 0, has_ws = 0;
    WsHandle wsh;
    memset(&wsh, 0, sizeof(wsh));
    DeferredKind deferred_kind = DEFER_NONE;
    bobcat_status_t deferred_st = BOBCAT_OK;
    int deferred_lock_err = LOCK_OK;
    const char *deferred_detail = NULL;

    if (kind == 2u || kind == 3u || (words == 1u && !PyTuple_Check(args[10]) && !PyList_Check(args[10]))) {
        if (!PyObject_TypeCheck(args[10], &NativeHardResultType)) {
            PyErr_SetString(PyExc_TypeError, "report must be a HardResult instance");
            return NULL;
        }
        single_rep = (NativeHardResultObj *)args[10];
        Py_INCREF(single_rep);
    } else if (!PyTuple_Check(args[10]) && !PyList_Check(args[10])) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "reports sequence length must equal words");
    }

    if (acquire_byte_buf(args[4], 0, req_rx, has_req_dims, "received", &rx_buf) < 0) {
        goto cleanup;
    }
    has_rx = 1;

    if (args[6] != Py_None) {
        if (acquire_byte_buf(args[6], 0, req_rx, has_req_dims, "erased", &er_buf) < 0) {
            goto cleanup;
        }
        has_er = 1;
    }

    if (acquire_byte_buf(args[8], 1, req_out, has_req_dims, "output", &out_buf) < 0) {
        goto cleanup;
    }
    has_out = 1;

    if (acquire_ws_arg(args[7], &wsh) < 0) {
        goto cleanup;
    }
    has_ws = 1;

    if (single_rep == NULL) {
        const int scr_rc = acquire_batch_scratch(args[7], &sh);
        if (scr_rc != SCRATCH_ACQ_OK) {
            if (scr_rc == SCRATCH_ACQ_RAW_BUSY && !raise_flag) {
                deferred_kind = DEFER_CACHED_BAD_STATE;
            } else {
                deferred_kind = DEFER_STATUS;
                deferred_st = BOBCAT_ERR_BAD_STATE;
                deferred_detail = scratch_acq_detail(scr_rc);
            }
            goto cleanup;
        }
        if ((size_t)PySequence_Fast_GET_SIZE(args[10]) != words) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "reports sequence length must equal words";
            goto cleanup;
        }
        PyObject **items = PySequence_Fast_ITEMS(args[10]);
        for (size_t i = 0u; i < words; ++i) {
            if (!PyObject_TypeCheck(items[i], &NativeHardResultType)) {
                deferred_kind = DEFER_TYPE_ERROR;
                deferred_detail = "every element of reports must be a HardResult instance";
                goto cleanup;
            }
        }
        if (batch_scratch_has_dup_results(sh.scr, items, words)) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_OVERLAP;
            deferred_detail = "duplicate HardResult object in reports";
            goto cleanup;
        }
        batch_reps = sh.scr->reps.hard;
        for (size_t i = 0u; i < words; ++i) {
            NativeHardResultObj *robj = (NativeHardResultObj *)items[i];
            Py_INCREF(robj);
            sh.scr->rep_objs[i] = (PyObject *)robj;
            batch_reps[i] = robj->r;
        }
        retained_reps = words;
    }

    if (kind == 1u) {
        if ((size_t)rx_buf.len != req_rx ||
            (size_t)out_buf.len != req_out ||
            (has_er && (size_t)er_buf.len != req_rx)) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "RS1B hard buffer byte count mismatch";
            goto cleanup;
        }
    }

    {
        bobcat_ro_t ro_rx = { rx_buf.buf, (size_t)rx_buf.len };
        bobcat_ro_t ro_er = has_er ? (bobcat_ro_t){ er_buf.buf, (size_t)er_buf.len } : (bobcat_ro_t){ NULL, 0u };
        bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
        bobcat_hard_result_t local_single_rep;
        if (single_rep != NULL) {
            local_single_rep = single_rep->r;
        } else {
            memset(&local_single_rep, 0, sizeof(local_single_rep));
        }
        bobcat_hard_result_t *rep_ptr = (single_rep != NULL) ? &local_single_rep : batch_reps;
        int lock_err = LOCK_OK;
        bobcat_status_t st = BOBCAT_OK;

        if (ctx_obj->owner_pid != bc_current_pid()) {
            lock_err = LOCK_CTX_FORKED;
        } else {
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_rdlock(&ctx_obj->rwlock);
        if (ctx_obj->closed || ctx_obj->ctx == NULL) {
            lock_err = LOCK_CTX_CLOSED;
        } else {
            bobcat_rw_t rw_ws = { NULL, 0u };
            lock_err = ws_enter_nogil(&wsh, &rw_ws);
            if (lock_err == LOCK_OK) {
                const PySpanCheck h_spans[4] = {
                    { ro_rx.data, ro_rx.bytes, 0 },
                    { ro_er.data, ro_er.bytes, 0 },
                    { rw_out.data, rw_out.bytes, 1 },
                    { rw_ws.data, rw_ws.bytes, 1 },
                };
                st = check_py_spans_no_writable_overlap(h_spans, 4u);
                if (st == BOBCAT_OK) {
                    if (kind == 1u) {
                        st = g_fn.rs1b_decode(ctx_obj->ctx, &p.rs1b, words, ro_rx, ro_er, rw_ws, rw_out, rep_ptr, words);
                    } else if (kind == 2u) {
                        st = g_fn.golay_short_decode(ctx_obj->ctx, &p.golay, ro_rx, rw_ws, rw_out, rep_ptr);
                    } else {
                        st = g_fn.tpc_decode(ctx_obj->ctx, &p.tpc, ro_rx, rw_ws, rw_out, rep_ptr);
                    }
                }
                ws_leave_nogil(&wsh);
            }
        }
        bc_rwlock_rdunlock(&ctx_obj->rwlock);
        Py_END_ALLOW_THREADS
        }

        if (lock_err == LOCK_OK && st == BOBCAT_OK) {
            if (single_rep != NULL) {
                single_rep->r = local_single_rep;
            } else if (retained_reps > 0u) {
                for (size_t i = 0u; i < retained_reps; ++i) {
                    ((NativeHardResultObj *)sh.scr->rep_objs[i])->r = batch_reps[i];
                }
            }
        }

        if (lock_err != LOCK_OK) {
            deferred_kind = DEFER_LOCK_ERROR;
            deferred_lock_err = lock_err;
        } else {
            deferred_kind = DEFER_FINISH_STATUS;
            deferred_st = st;
        }
    }

cleanup:
    if (retained_reps > 0u) {
        cleanup_batch_with_retained_reps(
            &sh,
            retained_reps,
            has_ws ? &wsh : NULL,
            has_out ? &out_buf : NULL,
            has_er ? &er_buf : NULL,
            has_rx ? &rx_buf : NULL,
            NULL);
    } else {
        NativeWorkspaceObj *detached_ws = NULL;
        release_batch_scratch_empty(&sh, &detached_ws);
        if (has_ws) release_ws_arg(&wsh);
        if (has_out) PyBuffer_Release(&out_buf);
        if (has_er) PyBuffer_Release(&er_buf);
        if (has_rx) PyBuffer_Release(&rx_buf);
        Py_XDECREF(single_rep);
        Py_XDECREF(detached_ws);
    }
    return materialize_deferred_outcome(
        deferred_kind, deferred_st, deferred_lock_err, deferred_detail, (int)raise_flag);
}

/* Soft decode dispatcher (covers all soft decoders with 0 B / 0 B tracemalloc & 0 C malloc) */
static PyObject *py_decode_soft_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 16) {
        PyErr_SetString(PyExc_TypeError, "decode_soft_fast expects 16 arguments");
        return NULL;
    }
    uint32_t kind = 0u, llr_w = 16u, ref_w = 16u, raise_flag = 1u;
    size_t exp_llr = 0u, words = 1u, exp_out = 0u;
    if (parse_u32_strict(args[0], &kind, "kind") < 0) return NULL;
    if (!PyObject_TypeCheck(args[1], &NativeContextType) ||
        !PyObject_TypeCheck(args[4], &NativeVerifyPolicyType)) {
        PyErr_SetString(PyExc_TypeError, "Expected NativeContext and NativeVerifyPolicy");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[1];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    NativeVerifyPolicyObj *pol_obj = (NativeVerifyPolicyObj *)args[4];
    if (parse_u32_strict(args[6], &llr_w, "llr_width") < 0) return NULL;
    if (parse_size_strict(args[7], &exp_llr, "exp_llr_count") < 0) return NULL;
    if (parse_u32_strict(args[9], &ref_w, "ref_width") < 0) return NULL;
    if (parse_size_strict(args[10], &words, "words") < 0) return NULL;
    if (parse_size_strict(args[13], &exp_out, "exp_out_bytes") < 0) return NULL;
    if (parse_u32_strict(args[15], &raise_flag, "raise_on_err") < 0) return NULL;

    if (kind != 1u && words != 1u) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be 1 for non-RS1B codecs");
    }
    if (kind != 1u && kind != 7u && kind != 9u && args[3] != Py_None) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "unexpected auxiliary buffer");
    }

    union {
        bobcat_rs1b_params_t rs1b;
        bobcat_golay_short_params_t golay;
        bobcat_viterbi_wava_params_t vit;
        bobcat_mlse_params_t mlse;
        bobcat_osd_params_t osd;
        bobcat_ldpc_hf_params_t ldpc;
        bobcat_adsb_params_t adsb;
        bobcat_ble_params_t ble;
        bobcat_rfid_params_t rfid;
        bobcat_tpc_params_t tpc;
        bobcat_qr_model2_params_t qr;
    } p;
    memset(&p, 0, sizeof(p));

    Py_buffer aux_buf;
    int has_aux = 0;
    size_t req_llrs = 0u, req_out_bytes = 0u;
    int has_req_llr = 0, has_req_out = 0;

    switch (kind) {
        case 1u: {
            if (extract_params_bytes(args[2], &p.rs1b, sizeof(p.rs1b), "rs1b_params") < 0) return NULL;
            if (words < 1u || words > BOBCAT_MAX_WORDS) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "words must be in 1..BOBCAT_MAX_WORDS");
            }
            if (p.rs1b.n < 2u || p.rs1b.n > 255u || p.rs1b.k < 1u || p.rs1b.k >= p.rs1b.n) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid RS1B (n, k) dimensions");
            }
            size_t req_data_bytes = 0u;
            if (!checked_mul_sz(words, (size_t)p.rs1b.k, &req_data_bytes) ||
                !checked_mul_sz(words, (size_t)p.rs1b.n, &req_out_bytes) ||
                !checked_mul_sz(req_out_bytes, 8u, &req_llrs)) {
                return raise_bobcat_status(BOBCAT_ERR_OVERFLOW, "RS1B soft batch dimension overflow");
            }
            (void)req_data_bytes;
            has_req_llr = 1;
            has_req_out = 1;
            if ((exp_llr != 0u && exp_llr != req_llrs) || (exp_out != 0u && exp_out != req_out_bytes)) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "RS1B soft length hint mismatches codec parameters");
            }
            if (p.rs1b.soft_mode == BOBCAT_RS_BIT_ERASURES && args[3] == Py_None) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "RS1B bit-erasure soft mode requires erased byte mask");
            }
            if (args[3] != Py_None) {
                if (acquire_byte_buf(args[3], 0, req_out_bytes, 1, "erased", &aux_buf) < 0) return NULL;
                if ((size_t)aux_buf.len != req_out_bytes) {
                    PyBuffer_Release(&aux_buf);
                    return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "RS1B soft erased mask length must equal words * n");
                }
                has_aux = 1;
            }
            break;
        }
        case 2u: {
            if (extract_params_bytes(args[2], &p.golay, sizeof(p.golay), "golay_params") < 0) return NULL;
            if (p.golay.profile != BOBCAT_SHORT_QR_FORMAT && p.golay.profile != BOBCAT_SHORT_QR_VERSION) {
                if (p.golay.profile >= 1u && p.golay.profile <= 10u) {
                    return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "QrHeader decode requires QR_FORMAT or QR_VERSION profile");
                }
                break;
            }
            size_t cw_bytes = 0u;
            int gd_rc = golay_short_dims(p.golay.profile, p.golay.copies, &req_out_bytes, &cw_bytes, &req_llrs);
            if (gd_rc > 0) {
                has_req_llr = 1;
                has_req_out = 1;
            } else if (p.golay.copies > 2u) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "QrHeader copies must be in 0..2");
            }
            break;
        }
        case 3u: {
            if (extract_params_bytes(args[2], &p.golay, sizeof(p.golay), "golay_params") < 0) return NULL;
            size_t cw_bytes = 0u;
            int gd_rc = golay_short_dims(p.golay.profile, p.golay.copies, &req_out_bytes, &cw_bytes, &req_llrs);
            if (gd_rc < 0) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid GolayShort copies parameter");
            }
            if (gd_rc > 0) {
                has_req_llr = 1;
                has_req_out = 1;
            }
            break;
        }
        case 4u:
        case 5u: {
            if (extract_params_bytes(args[2], &p.vit, sizeof(p.vit), "viterbi_params") < 0) return NULL;
            size_t coded_bytes = 0u;
            if (viterbi_dims(&p.vit, (kind == 5u) ? 1 : 0, &req_out_bytes, &coded_bytes, &req_llrs)) {
                has_req_llr = 1;
                has_req_out = 1;
            }
            break;
        }
        case 6u: {
            if (extract_params_bytes(args[2], &p.mlse, sizeof(p.mlse), "mlse_params") < 0) return NULL;
            if (mlse_dims(&p.mlse, &req_out_bytes, &req_llrs)) {
                has_req_llr = 1;
                has_req_out = 1;
            }
            break;
        }
        case 7u: {
            if (extract_params_bytes(args[2], &p.osd, sizeof(p.osd), "osd_params") < 0) return NULL;
            size_t cw_bytes = 0u, gen_bytes = 0u;
            int need_gen = 0;
            int od_rc = osd_dims(&p.osd, &req_out_bytes, &cw_bytes, &req_llrs, &gen_bytes, &need_gen);
            if (od_rc < 0) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid OSD (n, k) dimensions");
            }
            has_req_llr = od_rc;
            has_req_out = od_rc;
            if (args[3] != Py_None) {
                if (od_rc && !need_gen) {
                    return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "preset OSD forbids custom generator");
                }
                if (acquire_byte_buf(args[3], 0, gen_bytes, od_rc ? 1 : 0, "generator", &aux_buf) < 0) return NULL;
                has_aux = 1;
                p.osd.generator.data = aux_buf.buf;
                p.osd.generator.bytes = (size_t)aux_buf.len;
            } else {
                if (od_rc && need_gen) {
                    return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "custom OSD requires generator");
                }
                p.osd.generator.data = NULL;
                p.osd.generator.bytes = 0u;
            }
            break;
        }
        case 8u: {
            if (extract_params_bytes(args[2], &p.ldpc, sizeof(p.ldpc), "ldpc_params") < 0) return NULL;
            size_t cw_bytes = 0u;
            if (ldpc_dims(&p.ldpc, &req_out_bytes, &cw_bytes, &req_llrs)) {
                has_req_llr = 1;
                has_req_out = 1;
            }
            break;
        }
        case 9u: {
            if (extract_params_bytes(args[2], &p.adsb, sizeof(p.adsb), "adsb_params") < 0) return NULL;
            req_llrs = 112u;
            req_out_bytes = 14u;
            has_req_llr = 1;
            has_req_out = 1;
            if (args[3] == Py_None) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "ADSB decode requires 112-element sums_q12 buffer");
            }
            if (acquire_typed_buf(args[3], 0, 'h', 2u, 112u, 1, "sums_q12", &aux_buf) < 0) return NULL;
            has_aux = 1;
            break;
        }
        case 10u: {
            if (extract_params_bytes(args[2], &p.ble, sizeof(p.ble), "ble_params") < 0) return NULL;
            size_t chip_bytes = 0u;
            int ble_rc = ble_dims(&p.ble, &req_out_bytes, &chip_bytes, &req_llrs);
            if (ble_rc < 0) {
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid BLE pdu_bits");
            }
            has_req_llr = ble_rc;
            has_req_out = ble_rc;
            break;
        }
        case 11u: {
            if (extract_params_bytes(args[2], &p.rfid, sizeof(p.rfid), "rfid_params") < 0) return NULL;
            if (rfid_dims(&p.rfid, &req_out_bytes, &req_llrs)) {
                has_req_llr = 1;
                has_req_out = 1;
            }
            break;
        }
        case 12u: {
            if (extract_params_bytes(args[2], &p.tpc, sizeof(p.tpc), "tpc_params") < 0) return NULL;
            break;
        }
        case 13u: {
            if (extract_params_bytes(args[2], &p.qr, sizeof(p.qr), "qr_model2_params") < 0) return NULL;
            break;
        }
        default:
            PyErr_SetString(PyExc_ValueError, "Unknown soft decode kind");
            return NULL;
    }

    /* B-11: Only check exp_* hints when profile dimensions are recognized */
    if ((has_req_llr && exp_llr != 0u && exp_llr != req_llrs) ||
        (has_req_out && exp_out != 0u && exp_out != req_out_bytes)) {
        if (has_aux) PyBuffer_Release(&aux_buf);
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "soft decode buffer length hint mismatches codec parameters");
    }

    ScratchHandle sh = { NULL, NULL, -1 };
    size_t retained_reps = 0u;
    NativeResultObj *single_rep = NULL;
    bobcat_soft_result_t *batch_reps = NULL;

    Py_buffer llr_buf, ref_buf, out_buf;
    int has_llr = 0, has_ref = 0, has_out = 0, has_ws = 0;
    WsHandle wsh;
    memset(&wsh, 0, sizeof(wsh));
    DeferredKind deferred_kind = DEFER_NONE;
    bobcat_status_t deferred_st = BOBCAT_OK;
    int deferred_lock_err = LOCK_OK;
    const char *deferred_detail = NULL;

    if (kind != 1u || (words == 1u && !PyTuple_Check(args[14]) && !PyList_Check(args[14]))) {
        if (!PyObject_TypeCheck(args[14], &NativeResultType)) {
            deferred_kind = DEFER_TYPE_ERROR;
            deferred_detail = "report must be a SoftResult (Result) instance";
            goto cleanup;
        }
        single_rep = (NativeResultObj *)args[14];
        Py_INCREF(single_rep);
    } else if (!PyTuple_Check(args[14]) && !PyList_Check(args[14])) {
        deferred_kind = DEFER_STATUS;
        deferred_st = BOBCAT_ERR_INVALID_ARG;
        deferred_detail = "reports sequence length must equal words";
        goto cleanup;
    }

    bobcat_llr_t llr_data;
    if (acquire_llr_buf(args[5], llr_w, req_llrs, has_req_llr, "llrs", &llr_buf, &llr_data) < 0) {
        goto cleanup;
    }
    has_llr = 1;

    bobcat_llr_t llr_ref = bobcat_llr_empty();
    if (args[8] != Py_None) {
        if (acquire_llr_buf(args[8], ref_w, 0u, 0, "reference_llrs", &ref_buf, &llr_ref) < 0) {
            goto cleanup;
        }
        has_ref = 1;
        if (llr_ref.count == 0u || llr_ref.count > BOBCAT_MAX_OBSERVATIONS) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "reference_llrs element count must be in 1..BOBCAT_MAX_OBSERVATIONS";
            goto cleanup;
        }
    }

    if (acquire_byte_buf(args[12], 1, req_out_bytes, has_req_out, "output", &out_buf) < 0) {
        goto cleanup;
    }
    has_out = 1;

    if (acquire_ws_arg(args[11], &wsh) < 0) {
        goto cleanup;
    }
    has_ws = 1;

    if (single_rep == NULL) {
        const int scr_rc = acquire_batch_scratch(args[11], &sh);
        if (scr_rc != SCRATCH_ACQ_OK) {
            if (scr_rc == SCRATCH_ACQ_RAW_BUSY && !raise_flag) {
                deferred_kind = DEFER_CACHED_BAD_STATE;
            } else {
                deferred_kind = DEFER_STATUS;
                deferred_st = BOBCAT_ERR_BAD_STATE;
                deferred_detail = scratch_acq_detail(scr_rc);
            }
            goto cleanup;
        }
        if ((size_t)PySequence_Fast_GET_SIZE(args[14]) != words) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "reports sequence length must equal words";
            goto cleanup;
        }
        PyObject **items = PySequence_Fast_ITEMS(args[14]);
        for (size_t i = 0u; i < words; ++i) {
            if (!PyObject_TypeCheck(items[i], &NativeResultType)) {
                deferred_kind = DEFER_TYPE_ERROR;
                deferred_detail = "every element of reports must be a SoftResult (Result) instance";
                goto cleanup;
            }
        }
        if (batch_scratch_has_dup_results(sh.scr, items, words)) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_OVERLAP;
            deferred_detail = "duplicate Result object in reports";
            goto cleanup;
        }
        batch_reps = sh.scr->reps.soft;
        for (size_t i = 0u; i < words; ++i) {
            NativeResultObj *robj = (NativeResultObj *)items[i];
            Py_INCREF(robj);
            sh.scr->rep_objs[i] = (PyObject *)robj;
            batch_reps[i] = robj->r;
        }
        retained_reps = words;
    }

    if (kind == 1u) {
        const size_t elem_bytes = (llr_data.width == 8u) ? 1u : 2u;
        size_t req_llr_bytes = 0u;
        if (!checked_mul_sz(req_llrs, elem_bytes, &req_llr_bytes) ||
            llr_data.count != req_llrs ||
            (size_t)llr_buf.len != req_llr_bytes ||
            (size_t)out_buf.len != req_out_bytes ||
            (has_aux && (size_t)aux_buf.len != req_out_bytes)) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "RS1B soft buffer count mismatch";
            goto cleanup;
        }
    } else if (kind == 2u && has_req_out) {
        if ((size_t)out_buf.len != 1u || out_buf.buf == NULL) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "QrHeader output buffer must be 1 byte";
            goto cleanup;
        }
    }

    {
        bobcat_verify_policy_t pol = pol_obj->pol;
        bobcat_rx_t rx;
        rx.policy = &pol;
        rx.data = llr_data;
        rx.reference = llr_ref;

        bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
        bobcat_soft_result_t local_single_rep;
        if (single_rep != NULL) {
            local_single_rep = single_rep->r;
        } else {
            memset(&local_single_rep, 0, sizeof(local_single_rep));
        }
        bobcat_soft_result_t *rep_ptr = (single_rep != NULL) ? &local_single_rep : batch_reps;
        int lock_err = LOCK_OK;
        bobcat_status_t st = BOBCAT_OK;

        if (ctx_obj->owner_pid != bc_current_pid()) {
            lock_err = LOCK_CTX_FORKED;
        } else {
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_rdlock(&ctx_obj->rwlock);
        if (ctx_obj->closed || ctx_obj->ctx == NULL) {
            lock_err = LOCK_CTX_CLOSED;
        } else {
            bobcat_rw_t rw_ws = { NULL, 0u };
            lock_err = ws_enter_nogil(&wsh, &rw_ws);
            if (lock_err == LOCK_OK) {
                const PySpanCheck s_spans[5] = {
                    { llr_buf.buf, (size_t)llr_buf.len, 0 },
                    { has_ref ? ref_buf.buf : NULL, has_ref ? (size_t)ref_buf.len : 0u, 0 },
                    { has_aux ? aux_buf.buf : NULL, has_aux ? (size_t)aux_buf.len : 0u, 0 },
                    { rw_out.data, rw_out.bytes, 1 },
                    { rw_ws.data, rw_ws.bytes, 1 },
                };
                st = check_py_spans_no_writable_overlap(s_spans, 5u);
                if (st == BOBCAT_OK) {
                    const bobcat_rx_t *rx_ptr = &rx;
                    if (kind == 1u && words > 1u) {
                        bobcat_rx_t *rx_arr = sh.scr->rxs;
                        const size_t cw_bits = (size_t)p.rs1b.n * 8u;
                        const size_t elem_bytes = (llr_data.width == 8u) ? 1u : 2u;
                        const uint8_t *base_llr = (const uint8_t *)llr_data.data;
                        for (size_t w = 0u; w < words; ++w) {
                            rx_arr[w].policy = &pol;
                            rx_arr[w].data.data = base_llr + w * cw_bits * elem_bytes;
                            rx_arr[w].data.count = cw_bits;
                            rx_arr[w].data.width = llr_data.width;
                            rx_arr[w].reference = llr_ref;
                        }
                        rx_ptr = rx_arr;
                    }
                    switch (kind) {
                        case 1u: {
                            bobcat_ro_t ro_er = has_aux ? (bobcat_ro_t){ aux_buf.buf, (size_t)aux_buf.len } : (bobcat_ro_t){ NULL, 0u };
                            st = g_fn.rs1b_decode_soft(ctx_obj->ctx, &p.rs1b, rx_ptr, words, ro_er, rw_ws, rw_out, rep_ptr, words);
                            break;
                        }
                        case 2u: {
                            if (p.golay.profile != BOBCAT_SHORT_QR_FORMAT &&
                                p.golay.profile != BOBCAT_SHORT_QR_VERSION) {
                                st = (p.golay.profile >= 1u && p.golay.profile <= 10u)
                                    ? BOBCAT_ERR_INVALID_ARG
                                    : BOBCAT_ERR_UNSUPPORTED_PROFILE;
                                break;
                            }
                            uint8_t msg_msb = 0u;
                            st = g_fn.golay_short_decode_soft(
                                ctx_obj->ctx, &p.golay, &rx, rw_ws, (bobcat_rw_t){ &msg_msb, 1u }, rep_ptr);
                            if (st == BOBCAT_OK) {
                                const uint32_t shift = (p.golay.profile == BOBCAT_SHORT_QR_FORMAT) ? 3u : 2u;
                                ((uint8_t *)rw_out.data)[0] = (uint8_t)(msg_msb >> shift);
                            }
                            break;
                        }
                        case 3u:
                            st = g_fn.golay_short_decode_soft(ctx_obj->ctx, &p.golay, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 4u:
                        case 5u:
                            if (kind == 5u && p.vit.profile != BOBCAT_TRELLIS_CCSDS_RS) {
                                st = BOBCAT_ERR_INVALID_ARG;
                            } else {
                                st = g_fn.viterbi_wava_decode(ctx_obj->ctx, &p.vit, &rx, rw_ws, rw_out, rep_ptr);
                            }
                            break;
                        case 6u:
                            st = g_fn.mlse_decode(ctx_obj->ctx, &p.mlse, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 7u:
                            st = g_fn.osd_decode(ctx_obj->ctx, &p.osd, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 8u:
                            st = g_fn.ldpc_hf_decode(ctx_obj->ctx, &p.ldpc, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 9u: {
                            bobcat_ro_t ro_sums = has_aux ? (bobcat_ro_t){ aux_buf.buf, (size_t)aux_buf.len } : (bobcat_ro_t){ NULL, 0u };
                            st = g_fn.adsb_decode(ctx_obj->ctx, &p.adsb, &rx, ro_sums, rw_ws, rw_out, rep_ptr);
                            break;
                        }
                        case 10u:
                            st = g_fn.ble_decode(ctx_obj->ctx, &p.ble, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 11u:
                            st = g_fn.rfid_decode(ctx_obj->ctx, &p.rfid, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 12u:
                            st = g_fn.tpc_decode_soft(ctx_obj->ctx, &p.tpc, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        case 13u:
                            st = g_fn.qr_model2_decode_soft(ctx_obj->ctx, &p.qr, &rx, rw_ws, rw_out, rep_ptr);
                            break;
                        default:
                            st = BOBCAT_ERR_INVALID_ARG;
                            break;
                    }
                }
                ws_leave_nogil(&wsh);
            }
        }
        bc_rwlock_rdunlock(&ctx_obj->rwlock);
        Py_END_ALLOW_THREADS
        }

        if (lock_err == LOCK_OK && st == BOBCAT_OK) {
            if (single_rep != NULL) {
                single_rep->r = local_single_rep;
            } else if (retained_reps > 0u) {
                for (size_t i = 0u; i < retained_reps; ++i) {
                    ((NativeResultObj *)sh.scr->rep_objs[i])->r = batch_reps[i];
                }
            }
        }

        if (lock_err != LOCK_OK) {
            deferred_kind = DEFER_LOCK_ERROR;
            deferred_lock_err = lock_err;
        } else {
            deferred_kind = DEFER_FINISH_STATUS;
            deferred_st = st;
        }
    }

cleanup:
    if (retained_reps > 0u) {
        cleanup_batch_with_retained_reps(
            &sh,
            retained_reps,
            has_ws ? &wsh : NULL,
            has_out ? &out_buf : NULL,
            has_ref ? &ref_buf : NULL,
            has_llr ? &llr_buf : NULL,
            has_aux ? &aux_buf : NULL);
    } else {
        NativeWorkspaceObj *detached_ws = NULL;
        release_batch_scratch_empty(&sh, &detached_ws);
        if (has_ws) release_ws_arg(&wsh);
        if (has_out) PyBuffer_Release(&out_buf);
        if (has_ref) PyBuffer_Release(&ref_buf);
        if (has_llr) PyBuffer_Release(&llr_buf);
        if (has_aux) PyBuffer_Release(&aux_buf);
        Py_XDECREF(single_rep);
        Py_XDECREF(detached_ws);
    }
    return materialize_deferred_outcome(
        deferred_kind, deferred_st, deferred_lock_err, deferred_detail, (int)raise_flag);
}

/* vara_state_create(ctx, params_bytes, policy) */
static PyObject *py_vara_state_create(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 3 || !PyObject_TypeCheck(args[0], &NativeContextType) ||
        !PyObject_TypeCheck(args[2], &NativeVerifyPolicyType)) {
        PyErr_SetString(PyExc_TypeError, "vara_state_create expects (NativeContext, params_bytes, VerifyPolicy)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    NativeVerifyPolicyObj *pol_obj = (NativeVerifyPolicyObj *)args[2];
    bobcat_vara_hf_params_t p;
    if (extract_params_bytes(args[1], &p, sizeof(p), "vara_hf_params") < 0) return NULL;

    size_t st_bytes = 0u;
    bobcat_status_t st = g_fn.vara_hf_state_bytes(&p, &st_bytes);
    if (st != BOBCAT_OK) {
        return raise_bobcat_status(st, "bobcat_vara_hf_state_bytes failed");
    }

    NativeVaraStateObj *obj = PyObject_New(NativeVaraStateObj, &NativeVaraStateType);
    if (obj == NULL) return NULL;
    obj->storage = NULL;
    obj->storage_bytes = 0u;
    obj->k = 0u;
    obj->state = NULL;
    obj->owner_pid = bc_current_pid();
    obj->lock_init = 0;
    obj->closed = 1;

    if (bc_mutex_init(&obj->lock) != 0) {
        Py_DECREF(obj);
        PyErr_SetString(PyExc_RuntimeError, "mutex_init failed");
        return NULL;
    }
    obj->lock_init = 1;

    uint8_t *mem = (uint8_t *)alloc_aligned_64(st_bytes);
    if (mem == NULL) {
        Py_DECREF(obj);
        return NULL;
    }

    bobcat_verify_policy_t pol = pol_obj->pol;
    int lock_err = LOCK_OK;
    bobcat_vara_state_t *out_state = NULL;
    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        bobcat_rw_t rw_mem = { mem, st_bytes };
        st = g_fn.vara_hf_init(ctx_obj->ctx, &p, &pol, rw_mem, &out_state);
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    if (lock_err != LOCK_OK) {
        bc_aligned_free_raw(mem);
        Py_DECREF(obj);
        return raise_lock_error(lock_err);
    }
    if (st != BOBCAT_OK) {
        bc_aligned_free_raw(mem);
        Py_DECREF(obj);
        return raise_bobcat_status(st, "bobcat_vara_hf_init failed");
    }
    obj->storage = mem;
    obj->storage_bytes = st_bytes;
    obj->k = p.k;
    obj->state = out_state;
    obj->closed = 0;
    return (PyObject *)obj;
}

/* vara_hf_qrn_fast(ctx, qrn_params_bytes, residuals_q12, matched_q12, variance_q24, llrs_q8) */
static PyObject *py_vara_qrn_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 6 || !PyObject_TypeCheck(args[0], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "vara_qrn_fast expects 6 arguments");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    bobcat_qrn_params_t p;
    if (extract_params_bytes(args[1], &p, sizeof(p), "qrn_params") < 0) return NULL;

    size_t req_res = 0u, req_mat = 0u, req_var = 0u;
    int has_req = 0;
    if (p.symbols >= 1u && p.symbols <= 512u &&
        p.tones >= 1u && p.tones <= 256u &&
        (size_t)p.symbols * (size_t)p.tones <= BOBCAT_MAX_OBSERVATIONS &&
        p.pilots >= 5u && p.pilots <= 64u) {
        req_res = (size_t)p.symbols * (size_t)p.pilots;
        req_mat = (size_t)p.symbols * (size_t)p.tones;
        req_var = (size_t)p.symbols;
        has_req = 1;
    }

    Py_buffer res_b, mat_b, var_b, llr_b;
    if (acquire_typed_buf(args[2], 0, 'h', 2u, req_res, has_req, "residuals_q12", &res_b) < 0) return NULL;
    if (acquire_typed_buf(args[3], 0, 'h', 2u, req_mat, has_req, "matched_q12", &mat_b) < 0) {
        PyBuffer_Release(&res_b);
        return NULL;
    }
    if (acquire_typed_buf(args[4], 1, 'I', 4u, req_var, has_req, "variance_q24", &var_b) < 0) {
        PyBuffer_Release(&mat_b);
        PyBuffer_Release(&res_b);
        return NULL;
    }
    if (acquire_typed_buf(args[5], 1, 'h', 2u, req_mat, has_req, "llrs_q8", &llr_b) < 0) {
        PyBuffer_Release(&var_b);
        PyBuffer_Release(&mat_b);
        PyBuffer_Release(&res_b);
        return NULL;
    }

    bobcat_ro_t ro_res = { res_b.buf, (size_t)res_b.len };
    bobcat_ro_t ro_mat = { mat_b.buf, (size_t)mat_b.len };
    bobcat_rw_t rw_var = { var_b.buf, (size_t)var_b.len };
    bobcat_rw_t rw_llr = { llr_b.buf, (size_t)llr_b.len };
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        st = g_fn.vara_hf_qrn(ctx_obj->ctx, &p, ro_res, ro_mat, rw_var, rw_llr);
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    PyBuffer_Release(&llr_b);
    PyBuffer_Release(&var_b);
    PyBuffer_Release(&mat_b);
    PyBuffer_Release(&res_b);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* vara_op_fast(...) */
static PyObject *py_vara_op_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 13 || !PyObject_TypeCheck(args[1], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "vara_op_fast expects 13 arguments");
        return NULL;
    }
    uint32_t op = 0u, llr_w = 16u, ref_w = 16u, raise_flag = 1u;
    if (parse_u32_strict(args[0], &op, "op") < 0) return NULL;
    NativeContextObj *ctx_obj = (NativeContextObj *)args[1];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    if (parse_u32_strict(args[6], &llr_w, "llr_width") < 0) return NULL;
    if (parse_u32_strict(args[8], &ref_w, "ref_width") < 0) return NULL;
    if (parse_u32_strict(args[12], &raise_flag, "raise_on_err") < 0) return NULL;

    bobcat_vara_hf_params_t p;
    memset(&p, 0, sizeof(p));
    NativeVaraStateObj *st_obj = NULL;
    if (op >= 1u && op <= 3u) {
        if (extract_params_bytes(args[2], &p, sizeof(p), "vara_hf_params") < 0) return NULL;
    } else if (op >= 4u && op <= 6u) {
        if (!PyObject_TypeCheck(args[2], &NativeVaraStateType)) {
            PyErr_SetString(PyExc_TypeError, "Expected NativeVaraState");
            return NULL;
        }
        st_obj = (NativeVaraStateObj *)args[2];
        if (st_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_STATE_FORKED);
    } else {
        PyErr_SetString(PyExc_ValueError, "Unknown VARA op");
        return NULL;
    }

    bobcat_round_t rnd;
    memset(&rnd, 0, sizeof(rnd));
    if (op == 1u || op == 3u || op == 4u) {
        if (extract_params_bytes(args[3], &rnd, sizeof(rnd), "round") < 0) return NULL;
    }

    bobcat_verify_policy_t pol;
    memset(&pol, 0, sizeof(pol));
    int has_pol = 0;
    if (op == 2u) {
        if (!PyObject_TypeCheck(args[4], &NativeVerifyPolicyType)) {
            PyErr_SetString(PyExc_TypeError, "Expected NativeVerifyPolicy");
            return NULL;
        }
        pol = ((NativeVerifyPolicyObj *)args[4])->pol;
        has_pol = 1;
    } else if (op == 4u && args[4] != Py_None) {
        if (!PyObject_TypeCheck(args[4], &NativeVerifyPolicyType)) {
            PyErr_SetString(PyExc_TypeError, "Expected NativeVerifyPolicy or None");
            return NULL;
        }
        pol = ((NativeVerifyPolicyObj *)args[4])->pol;
        has_pol = 1;
    }

    NativeResultObj *rep_obj = NULL;
    if (op == 2u || op == 5u) {
        if (!PyObject_TypeCheck(args[11], &NativeResultType)) {
            PyErr_SetString(PyExc_TypeError, "Expected SoftResult (Result)");
            return NULL;
        }
        rep_obj = (NativeResultObj *)args[11];
    }

    size_t req_in_bytes = 0u, req_llr_cnt = 0u, req_out_bytes = 0u;
    int has_req_in = 0, has_req_llr = 0, has_req_out = 0;
    if (op == 1u) {
        req_out_bytes = 16u;
        has_req_out = 1;
    } else if (op == 2u) {
        req_llr_cnt = 128u;
        has_req_llr = 1;
        req_out_bytes = sizeof(bobcat_round_t);
        has_req_out = 1;
    } else if (op == 3u) {
        size_t tx_bits = 0u;
        if (vara_rv_tx_bits_c(p.k, p.rate, rnd.rv, &tx_bits)) {
            req_in_bytes = (size_t)((p.k - 80u) >> 3u);
            req_out_bytes = (tx_bits + 7u) / 8u;
            has_req_in = 1;
            has_req_out = 1;
        }
    } else if (op == 4u) {
        size_t tx_bits = 0u;
        if (vara_rv_tx_bits_c(rnd.k, rnd.rate, rnd.rv, &tx_bits)) {
            req_llr_cnt = tx_bits;
            has_req_llr = 1;
        }
    } else if (op == 5u) {
        if (vara_valid_k(st_obj->k)) {
            req_out_bytes = (size_t)((st_obj->k - 80u) >> 3u);
            has_req_out = 1;
        }
    } else if (op == 6u) {
        req_out_bytes = 16u;
        has_req_out = 1;
        if (vara_valid_k(st_obj->k)) {
            req_in_bytes = (size_t)((st_obj->k - 80u) >> 3u);
            has_req_in = 1;
        }
    }

    Py_buffer in_buf, ref_buf, out_buf;
    int has_in = 0, has_ref = 0, has_out = 0;
    bobcat_llr_t llr_data = bobcat_llr_empty();
    bobcat_llr_t llr_ref = bobcat_llr_empty();

    if (op == 3u || op == 6u) {
        if (acquire_byte_buf(args[5], 0, req_in_bytes, has_req_in, "data", &in_buf) < 0) return NULL;
        has_in = 1;
    } else if (op == 2u || op == 4u) {
        if (acquire_llr_buf(args[5], llr_w, req_llr_cnt, has_req_llr, "llrs", &in_buf, &llr_data) < 0) return NULL;
        has_in = 1;
        if (args[7] != Py_None) {
            if (acquire_llr_buf(args[7], ref_w, 0u, 0, "reference_llrs", &ref_buf, &llr_ref) < 0) {
                PyBuffer_Release(&in_buf);
                return NULL;
            }
            if (llr_ref.count == 0u || llr_ref.count > BOBCAT_MAX_OBSERVATIONS) {
                PyBuffer_Release(&ref_buf);
                PyBuffer_Release(&in_buf);
                return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "VARA reference_llrs count must be in 1..BOBCAT_MAX_OBSERVATIONS");
            }
            has_ref = 1;
        }
    }

    if (op != 4u) {
        if (acquire_byte_buf(args[10], 1, req_out_bytes, has_req_out, "output", &out_buf) < 0) {
            if (has_ref) PyBuffer_Release(&ref_buf);
            if (has_in) PyBuffer_Release(&in_buf);
            return NULL;
        }
        if (op == 2u && (size_t)out_buf.len < sizeof(bobcat_round_t)) {
            PyBuffer_Release(&out_buf);
            if (has_ref) PyBuffer_Release(&ref_buf);
            if (has_in) PyBuffer_Release(&in_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "control_decode output buffer must be >= 28 bytes");
        }
        has_out = 1;
    }

    WsHandle wsh;
    if (acquire_ws_arg(args[9], &wsh) < 0) {
        if (has_out) PyBuffer_Release(&out_buf);
        if (has_ref) PyBuffer_Release(&ref_buf);
        if (has_in) PyBuffer_Release(&in_buf);
        return NULL;
    }

    if (rep_obj != NULL) {
        Py_INCREF(rep_obj);
    }
    bobcat_rx_t rx = { has_pol ? &pol : NULL, llr_data, llr_ref };
    bobcat_soft_result_t local_vara_rep;
    if (rep_obj != NULL) {
        local_vara_rep = rep_obj->r;
    } else {
        memset(&local_vara_rep, 0, sizeof(local_vara_rep));
    }
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else if (st_obj != NULL && st_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_STATE_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        if (st_obj != NULL) {
            bc_mutex_lock(&st_obj->lock);
            if (st_obj->closed || st_obj->state == NULL) {
                lock_err = LOCK_STATE_CLOSED;
            }
        }
        if (lock_err == LOCK_OK) {
            bobcat_rw_t rw_ws = { NULL, 0u };
            lock_err = ws_enter_nogil(&wsh, &rw_ws);
            if (lock_err == LOCK_OK) {
                const PySpanCheck vara_spans[5] = {
                    { has_in ? in_buf.buf : NULL, has_in ? (size_t)in_buf.len : 0u, 0 },
                    { has_ref ? ref_buf.buf : NULL, has_ref ? (size_t)ref_buf.len : 0u, 0 },
                    { has_out ? out_buf.buf : NULL, has_out ? (size_t)out_buf.len : 0u, 1 },
                    { rw_ws.data, rw_ws.bytes, 1 },
                    { (st_obj != NULL) ? st_obj->storage : NULL, (st_obj != NULL) ? st_obj->storage_bytes : 0u, (op == 4u) ? 1 : 0 },
                };
                st = check_py_spans_no_writable_overlap(vara_spans, 5u);
                if (st == BOBCAT_OK) switch (op) {
                    case 1u:
                        st = g_fn.vara_hf_control_encode(ctx_obj->ctx, &p, &rnd, rw_ws, (bobcat_rw_t){ out_buf.buf, (size_t)out_buf.len });
                        break;
                    case 2u: {
                        bobcat_round_t out_rnd;
                        memset(&out_rnd, 0, sizeof(out_rnd));
                        st = g_fn.vara_hf_control_decode(ctx_obj->ctx, &p, &rx, rw_ws, &out_rnd, &local_vara_rep);
                        if (st == BOBCAT_OK) {
                            memcpy(out_buf.buf, &out_rnd, sizeof(out_rnd));
                        }
                        break;
                    }
                    case 3u:
                        st = g_fn.vara_hf_encode(ctx_obj->ctx, &p, &rnd, (bobcat_ro_t){ in_buf.buf, (size_t)in_buf.len }, rw_ws, (bobcat_rw_t){ out_buf.buf, (size_t)out_buf.len });
                        break;
                    case 4u:
                        st = g_fn.vara_hf_combine(ctx_obj->ctx, st_obj->state, &rnd, &rx, rw_ws);
                        break;
                    case 5u:
                        st = g_fn.vara_hf_decode(ctx_obj->ctx, st_obj->state, rw_ws, (bobcat_rw_t){ out_buf.buf, (size_t)out_buf.len }, &local_vara_rep);
                        break;
                    case 6u:
                        st = g_fn.vara_hf_ack(ctx_obj->ctx, st_obj->state, (bobcat_ro_t){ in_buf.buf, (size_t)in_buf.len }, rw_ws, (bobcat_rw_t){ out_buf.buf, (size_t)out_buf.len });
                        break;
                    default:
                        st = BOBCAT_ERR_INVALID_ARG;
                        break;
                }
                ws_leave_nogil(&wsh);
            }
        }
        if (st_obj != NULL) {
            bc_mutex_unlock(&st_obj->lock);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    if (lock_err == LOCK_OK && st == BOBCAT_OK && rep_obj != NULL) {
        rep_obj->r = local_vara_rep;
    }

    release_ws_arg(&wsh);
    if (has_out) PyBuffer_Release(&out_buf);
    if (has_ref) PyBuffer_Release(&ref_buf);
    if (has_in) PyBuffer_Release(&in_buf);
    Py_XDECREF(rep_obj);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, (int)raise_flag);
}

/* llr_accumulate_fast(ctx, accum_i16, frame_i8, mask_u8_or_none, weight_u32) */
static PyObject *py_llr_accumulate_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 5 || !PyObject_TypeCheck(args[0], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "llr_accumulate_fast expects (NativeContext, accum_i16, frame_i8, mask_or_none, weight)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    uint32_t weight = 0u;
    if (parse_u32_strict(args[4], &weight, "confidence_weight") < 0) return NULL;
    if (weight > 0xFFFFu) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "confidence_weight must be <= 65535");
    }

    Py_buffer acc_b, frm_b, msk_b;
    int has_msk = 0;
    if (acquire_typed_buf(args[1], 1, 'h', 2u, 0u, 0, "accum", &acc_b) < 0) return NULL;
    const size_t count = (size_t)acc_b.len / 2u;
    if (count == 0u || count > BOBCAT_MAX_OBSERVATIONS) {
        PyBuffer_Release(&acc_b);
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "accum element count must be in 1..BOBCAT_MAX_OBSERVATIONS");
    }
    if (acquire_typed_buf(args[2], 0, 'b', 1u, count, 1, "frame_llr", &frm_b) < 0) {
        PyBuffer_Release(&acc_b);
        return NULL;
    }
    if (args[3] != Py_None) {
        if (acquire_byte_buf(args[3], 0, count, 1, "glare_erasure_mask", &msk_b) < 0) {
            PyBuffer_Release(&frm_b);
            PyBuffer_Release(&acc_b);
            return NULL;
        }
        has_msk = 1;
    }

    bobcat_rw_t rw_acc = { acc_b.buf, (size_t)acc_b.len };
    bobcat_ro_t ro_frm = { frm_b.buf, (size_t)frm_b.len };
    bobcat_ro_t ro_msk = has_msk ? (bobcat_ro_t){ msk_b.buf, (size_t)msk_b.len } : (bobcat_ro_t){ NULL, 0u };
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        const PySpanCheck spans[3] = {
            { rw_acc.data, rw_acc.bytes, 1 },
            { ro_frm.data, ro_frm.bytes, 0 },
            { ro_msk.data, ro_msk.bytes, 0 },
        };
        st = check_py_spans_no_writable_overlap(spans, 3u);
        if (st == BOBCAT_OK) {
            st = g_fn.llr_accumulate(ctx_obj->ctx, (int16_t *)rw_acc.data, (const int8_t *)ro_frm.data, (const uint8_t *)ro_msk.data, count, (uint16_t)weight);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    if (has_msk) PyBuffer_Release(&msk_b);
    PyBuffer_Release(&frm_b);
    PyBuffer_Release(&acc_b);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* llr_finalize_i8_fast(ctx, accum_i16, out_i8) */
static PyObject *py_llr_finalize_i8_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 3 || !PyObject_TypeCheck(args[0], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "llr_finalize_i8_fast expects (NativeContext, accum_i16, out_i8)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);

    Py_buffer acc_b, out_b;
    if (acquire_typed_buf(args[1], 0, 'h', 2u, 0u, 0, "accum", &acc_b) < 0) return NULL;
    const size_t count = (size_t)acc_b.len / 2u;
    if (count == 0u || count > BOBCAT_MAX_OBSERVATIONS) {
        PyBuffer_Release(&acc_b);
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "accum element count must be in 1..BOBCAT_MAX_OBSERVATIONS");
    }
    if (acquire_typed_buf(args[2], 1, 'b', 1u, count, 1, "out_llr", &out_b) < 0) {
        PyBuffer_Release(&acc_b);
        return NULL;
    }

    bobcat_ro_t ro_acc = { acc_b.buf, (size_t)acc_b.len };
    bobcat_rw_t rw_out = { out_b.buf, (size_t)out_b.len };
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        const PySpanCheck spans[2] = {
            { ro_acc.data, ro_acc.bytes, 0 },
            { rw_out.data, rw_out.bytes, 1 },
        };
        st = check_py_spans_no_writable_overlap(spans, 2u);
        if (st == BOBCAT_OK) {
            st = g_fn.llr_finalize_i8(ctx_obj->ctx, (const int16_t *)ro_acc.data, (int8_t *)rw_out.data, count);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    PyBuffer_Release(&out_b);
    PyBuffer_Release(&acc_b);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* qr_header_encode_fast(ctx, golay_params_bytes, value_u32, ws, out_buf) */
static PyObject *py_qr_header_encode_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 5 || !PyObject_TypeCheck(args[0], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "qr_header_encode_fast expects (NativeContext, golay_params_bytes, value, ws, codeword_out)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    bobcat_golay_short_params_t gp;
    if (extract_params_bytes(args[1], &gp, sizeof(gp), "golay_params") < 0) return NULL;
    uint32_t val = 0u;
    if (parse_u32_strict(args[2], &val, "value") < 0) return NULL;

    uint8_t msg_b = 0u;
    if (gp.profile == BOBCAT_SHORT_QR_FORMAT) {
        if (val > 31u) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "QR format value must be in 0..31");
        }
        msg_b = (uint8_t)(val << 3u);
    } else if (gp.profile == BOBCAT_SHORT_QR_VERSION) {
        if (val > 63u) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "QR version value out of range");
        }
        msg_b = (uint8_t)(val << 2u);
    } else if (gp.profile >= 1u && gp.profile <= 10u) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "QrHeader encode requires QR_FORMAT or QR_VERSION profile");
    } else {
        return raise_bobcat_status(BOBCAT_ERR_UNSUPPORTED_PROFILE, "unsupported QrHeader profile");
    }

    size_t req_in = 0u, req_out = 0u, cw_bits = 0u;
    int gd_rc = golay_short_dims(gp.profile, gp.copies, &req_in, &req_out, &cw_bits);
    if (gd_rc <= 0) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "QrHeader copies must be in 0..2");
    }
    int has_req = 1;

    Py_buffer out_buf;
    if (acquire_byte_buf(args[4], 1, req_out, has_req, "codeword", &out_buf) < 0) return NULL;
    WsHandle wsh;
    if (acquire_ws_arg(args[3], &wsh) < 0) {
        PyBuffer_Release(&out_buf);
        return NULL;
    }

    bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        bobcat_rw_t rw_ws = { NULL, 0u };
        lock_err = ws_enter_nogil(&wsh, &rw_ws);
        if (lock_err == LOCK_OK) {
            const PySpanCheck spans[2] = {
                { rw_out.data, rw_out.bytes, 1 },
                { rw_ws.data, rw_ws.bytes, 1 },
            };
            st = check_py_spans_no_writable_overlap(spans, 2u);
            if (st == BOBCAT_OK) {
                st = g_fn.golay_short_encode(ctx_obj->ctx, &gp, (bobcat_ro_t){ &msg_b, 1u }, rw_ws, rw_out);
            }
            ws_leave_nogil(&wsh);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    release_ws_arg(&wsh);
    PyBuffer_Release(&out_buf);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* short_decode_batch_fast(ctx, params_bytes, policy, llrs, llr_width, ref_or_none, ref_width, looks, ws, out_buf, batch_report, look_reports_or_none, raise_on_err) */
static PyObject *py_short_decode_batch_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 13) {
        PyErr_SetString(PyExc_TypeError, "short_decode_batch_fast expects 13 arguments");
        return NULL;
    }
    if (!PyObject_TypeCheck(args[0], &NativeContextType) ||
        !PyObject_TypeCheck(args[2], &NativeVerifyPolicyType) ||
        !PyObject_TypeCheck(args[10], &NativeShortBatchResultType)) {
        PyErr_SetString(PyExc_TypeError, "Expected (NativeContext, params, VerifyPolicy, ..., ShortBatchResult, ...)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    NativeVerifyPolicyObj *pol_obj = (NativeVerifyPolicyObj *)args[2];
    NativeShortBatchResultObj *rep_obj = (NativeShortBatchResultObj *)args[10];

    bobcat_golay_short_params_t gp;
    if (extract_params_bytes(args[1], &gp, sizeof(gp), "golay_params") < 0) return NULL;

    uint32_t llr_w = 16u, ref_w = 16u, raise_flag = 1u;
    size_t looks = 0u;
    if (parse_u32_strict(args[4], &llr_w, "llr_width") < 0) return NULL;
    if (parse_u32_strict(args[6], &ref_w, "ref_width") < 0) return NULL;
    if (parse_size_strict(args[7], &looks, "looks") < 0) return NULL;
    if (parse_u32_strict(args[12], &raise_flag, "raise_on_err") < 0) return NULL;

    if (looks < 1u || looks > 1048576u) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "looks must be in 1..1048576");
    }

    size_t req_out_bytes = 0u, cw_bytes = 0u, cw_bits = 0u, req_llrs = 0u, req_look_bytes = 0u;
    int gd_rc = golay_short_dims(gp.profile, gp.copies, &req_out_bytes, &cw_bytes, &cw_bits);
    if (gd_rc < 0) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid GolayShort copies parameter");
    }
    int has_dims = gd_rc;
    if (has_dims && !checked_mul_sz(looks, cw_bits, &req_llrs)) {
        return raise_bobcat_status(BOBCAT_ERR_OVERFLOW, "short batch LLR count overflow");
    }
    if (!checked_mul_sz(looks, sizeof(bobcat_short_look_t), &req_look_bytes)) {
        return raise_bobcat_status(BOBCAT_ERR_OVERFLOW, "short batch look_reports size overflow");
    }

    Py_buffer llr_buf, ref_buf, out_buf, look_buf;
    int has_llr = 0, has_ref = 0, has_out = 0, has_look = 0, has_ws = 0;
    WsHandle wsh;
    memset(&wsh, 0, sizeof(wsh));
    DeferredKind deferred_kind = DEFER_NONE;
    bobcat_status_t deferred_st = BOBCAT_OK;
    int deferred_lock_err = LOCK_OK;
    const char *deferred_detail = NULL;

    Py_INCREF(rep_obj);

    bobcat_llr_t llr_data;
    if (acquire_llr_buf(args[3], llr_w, req_llrs, has_dims, "llrs", &llr_buf, &llr_data) < 0) {
        goto cleanup;
    }
    has_llr = 1;

    bobcat_llr_t llr_ref = bobcat_llr_empty();
    if (args[5] != Py_None) {
        if (acquire_llr_buf(args[5], ref_w, 0u, 0, "reference_llrs", &ref_buf, &llr_ref) < 0) {
            goto cleanup;
        }
        has_ref = 1;
        if (llr_ref.count == 0u || llr_ref.count > BOBCAT_MAX_OBSERVATIONS) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "reference_llrs element count must be in 1..BOBCAT_MAX_OBSERVATIONS";
            goto cleanup;
        }
    }

    if (acquire_byte_buf(args[9], 1, req_out_bytes, has_dims, "output", &out_buf) < 0) {
        goto cleanup;
    }
    has_out = 1;

    if (args[11] != Py_None) {
        if (acquire_byte_buf(args[11], 1, req_look_bytes, 1, "look_reports", &look_buf) < 0) {
            goto cleanup;
        }
        has_look = 1;
        if (look_buf.buf != NULL && (((uintptr_t)look_buf.buf) & 7u) != 0u) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "look_reports buffer must be 8-byte aligned";
            goto cleanup;
        }
    }

    if (acquire_ws_arg(args[8], &wsh) < 0) {
        goto cleanup;
    }
    has_ws = 1;

    {
        bobcat_verify_policy_t pol = pol_obj->pol;
        bobcat_rx_t rx = { &pol, llr_data, llr_ref };
        bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
        bobcat_short_batch_result_t local_rep = rep_obj->r;
        bobcat_short_look_t *look_ptr = has_look ? (bobcat_short_look_t *)look_buf.buf : NULL;
        const size_t look_cap = has_look ? looks : 0u;
        int lock_err = LOCK_OK;
        bobcat_status_t st = BOBCAT_OK;

        if (ctx_obj->owner_pid != bc_current_pid()) {
            lock_err = LOCK_CTX_FORKED;
        } else {
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_rdlock(&ctx_obj->rwlock);
        if (ctx_obj->closed || ctx_obj->ctx == NULL) {
            lock_err = LOCK_CTX_CLOSED;
        } else {
            bobcat_rw_t rw_ws = { NULL, 0u };
            lock_err = ws_enter_nogil(&wsh, &rw_ws);
            if (lock_err == LOCK_OK) {
                const PySpanCheck spans[5] = {
                    { llr_buf.buf, (size_t)llr_buf.len, 0 },
                    { has_ref ? ref_buf.buf : NULL, has_ref ? (size_t)ref_buf.len : 0u, 0 },
                    { rw_out.data, rw_out.bytes, 1 },
                    { has_look ? look_buf.buf : NULL, has_look ? (size_t)look_buf.len : 0u, 1 },
                    { rw_ws.data, rw_ws.bytes, 1 },
                };
                st = check_py_spans_no_writable_overlap(spans, 5u);
                if (st == BOBCAT_OK) {
                    st = g_fn.short_decode_batch(
                        ctx_obj->ctx, &gp, &rx, looks, rw_ws, rw_out, &local_rep, look_ptr, look_cap);
                }
                ws_leave_nogil(&wsh);
            }
        }
        bc_rwlock_rdunlock(&ctx_obj->rwlock);
        Py_END_ALLOW_THREADS
        }

        if (lock_err == LOCK_OK && st == BOBCAT_OK) {
            rep_obj->r = local_rep;
        }
        if (lock_err != LOCK_OK) {
            deferred_kind = DEFER_LOCK_ERROR;
            deferred_lock_err = lock_err;
        } else {
            deferred_kind = DEFER_FINISH_STATUS;
            deferred_st = st;
        }
    }

cleanup:
    if (has_ws) release_ws_arg(&wsh);
    if (has_look) PyBuffer_Release(&look_buf);
    if (has_out) PyBuffer_Release(&out_buf);
    if (has_ref) PyBuffer_Release(&ref_buf);
    if (has_llr) PyBuffer_Release(&llr_buf);
    Py_DECREF(rep_obj);
    return materialize_deferred_outcome(
        deferred_kind, deferred_st, deferred_lock_err, deferred_detail, (int)raise_flag);
}

/* --------------------------------------------------------------------------
 * Immutable compiled Plan entrypoints (B-31, exports 10..15)
 * -------------------------------------------------------------------------- */

/* plan_create(ctx, codec_u32, flags_u32, batch_sz, params_bytes, aux_gen_or_none) */
static PyObject *py_plan_create(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 6 || !PyObject_TypeCheck(args[0], &NativeContextType)) {
        PyErr_SetString(PyExc_TypeError, "plan_create expects (NativeContext, codec, flags, batch, params_bytes, gen_or_none)");
        return NULL;
    }
    NativeContextObj *ctx_obj = (NativeContextObj *)args[0];
    if (ctx_obj->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_CTX_FORKED);
    uint32_t codec = 0u, flags = 0u;
    size_t batch = 1u;
    if (parse_u32_strict(args[1], &codec, "codec") < 0) return NULL;
    if (parse_u32_strict(args[2], &flags, "flags") < 0) return NULL;
    if (parse_size_strict(args[3], &batch, "batch") < 0) return NULL;

    union {
        _Alignas(8) bobcat_rs1b_params_t rs1b;
        _Alignas(8) bobcat_golay_short_params_t golay;
        _Alignas(8) bobcat_viterbi_wava_params_t vit;
        _Alignas(8) bobcat_mlse_params_t mlse;
        _Alignas(8) bobcat_osd_params_t osd;
        _Alignas(8) bobcat_ldpc_hf_params_t ldpc;
        _Alignas(8) bobcat_vara_hf_params_t vara;
        _Alignas(8) bobcat_adsb_params_t adsb;
        _Alignas(8) bobcat_ble_params_t ble;
        _Alignas(8) bobcat_rfid_params_t rfid;
        _Alignas(8) bobcat_tpc_params_t tpc;
        _Alignas(8) bobcat_qr_model2_params_t qr;
        _Alignas(8) uint8_t raw[64];
    } p;
    memset(&p, 0, sizeof(p));

    Py_buffer gen_buf;
    int has_gen = 0;

    switch (codec) {
        case BOBCAT_CODEC_RS1B:
            if (extract_params_bytes(args[4], &p.rs1b, sizeof(p.rs1b), "rs1b_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_GOLAY_SHORT:
            if (extract_params_bytes(args[4], &p.golay, sizeof(p.golay), "golay_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_VITERBI_WAVA:
            if (extract_params_bytes(args[4], &p.vit, sizeof(p.vit), "viterbi_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_MLSE:
            if (extract_params_bytes(args[4], &p.mlse, sizeof(p.mlse), "mlse_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_OSD:
            if (extract_params_bytes(args[4], &p.osd, sizeof(p.osd), "osd_params") < 0) return NULL;
            if (args[5] != Py_None) {
                if (acquire_byte_buf(args[5], 0, 0u, 0, "generator", &gen_buf) < 0) return NULL;
                has_gen = 1;
                p.osd.generator.data = gen_buf.buf;
                p.osd.generator.bytes = (size_t)gen_buf.len;
            } else {
                p.osd.generator.data = NULL;
                p.osd.generator.bytes = 0u;
            }
            break;
        case BOBCAT_CODEC_LDPC_HF:
            if (extract_params_bytes(args[4], &p.ldpc, sizeof(p.ldpc), "ldpc_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_VARA_HF:
            if (extract_params_bytes(args[4], &p.vara, sizeof(p.vara), "vara_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_ADSB:
            if (extract_params_bytes(args[4], &p.adsb, sizeof(p.adsb), "adsb_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_BLE:
            if (extract_params_bytes(args[4], &p.ble, sizeof(p.ble), "ble_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_RFID:
            if (extract_params_bytes(args[4], &p.rfid, sizeof(p.rfid), "rfid_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_TPC:
            if (extract_params_bytes(args[4], &p.tpc, sizeof(p.tpc), "tpc_params") < 0) return NULL;
            break;
        case BOBCAT_CODEC_QR_MODEL2:
            if (extract_params_bytes(args[4], &p.qr, sizeof(p.qr), "qr_model2_params") < 0) return NULL;
            break;
        default:
            break;
    }

    bobcat_plan_spec_t spec;
    spec.codec = codec;
    spec.flags = flags;
    spec.batch = batch;
    spec.params = &p;

    size_t plan_bytes = 0u;
    bobcat_status_t st = g_fn.plan_storage_bytes(&spec, &plan_bytes);
    if (st != BOBCAT_OK) {
        if (has_gen) PyBuffer_Release(&gen_buf);
        return raise_bobcat_status(st, "bobcat_plan_storage_bytes failed");
    }

    NativePlanObj *obj = PyObject_New(NativePlanObj, &NativePlanType);
    if (obj == NULL) {
        if (has_gen) PyBuffer_Release(&gen_buf);
        return NULL;
    }
    obj->storage = NULL;
    obj->storage_bytes = 0u;
    obj->batch = batch;
    obj->plan = NULL;
    memset(&obj->geom, 0, sizeof(obj->geom));
    obj->owner_pid = bc_current_pid();
    obj->rwlock_init = 0;
    obj->closed = 1;

    if (bc_rwlock_init(&obj->rwlock) != 0) {
        if (has_gen) PyBuffer_Release(&gen_buf);
        Py_DECREF(obj);
        PyErr_SetString(PyExc_RuntimeError, "rwlock_init failed");
        return NULL;
    }
    obj->rwlock_init = 1;

    uint8_t *mem = (uint8_t *)alloc_aligned_64(plan_bytes);
    if (mem == NULL) {
        if (has_gen) PyBuffer_Release(&gen_buf);
        Py_DECREF(obj);
        return NULL;
    }

    const bobcat_plan_t *out_plan = NULL;
    bobcat_geometry_t out_geom;
    memset(&out_geom, 0, sizeof(out_geom));
    int lock_err = LOCK_OK;

    if (ctx_obj->owner_pid != bc_current_pid()) {
        lock_err = LOCK_CTX_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&ctx_obj->rwlock);
    if (ctx_obj->closed || ctx_obj->ctx == NULL) {
        lock_err = LOCK_CTX_CLOSED;
    } else {
        st = g_fn.plan_init(ctx_obj->ctx, &spec, (bobcat_rw_t){ mem, plan_bytes }, &out_plan);
        if (st == BOBCAT_OK) {
            st = g_fn.plan_geometry(out_plan, &out_geom);
        }
    }
    bc_rwlock_rdunlock(&ctx_obj->rwlock);
    Py_END_ALLOW_THREADS
    }

    if (has_gen) PyBuffer_Release(&gen_buf);

    if (lock_err != LOCK_OK) {
        bc_aligned_free_raw(mem);
        Py_DECREF(obj);
        return raise_lock_error(lock_err);
    }
    if (st != BOBCAT_OK) {
        bc_aligned_free_raw(mem);
        Py_DECREF(obj);
        return raise_bobcat_status(st, "bobcat_plan_init failed");
    }

    obj->storage = mem;
    obj->storage_bytes = plan_bytes;
    obj->plan = out_plan;
    obj->geom = out_geom;
    obj->closed = 0;
    return (PyObject *)obj;
}

/* plan_encode_fast(plan, data_buf, ws, coded_out) */
static PyObject *py_plan_encode_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 4 || !PyObject_TypeCheck(args[0], &NativePlanType)) {
        PyErr_SetString(PyExc_TypeError, "plan_encode_fast expects (NativePlan, data, workspace, coded_out)");
        return NULL;
    }
    NativePlanObj *pl = (NativePlanObj *)args[0];
    if (pl->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_PLAN_FORKED);

    Py_buffer in_b, out_b;
    if (acquire_byte_buf(args[1], 0, 0u, 0, "data", &in_b) < 0) return NULL;
    if (acquire_byte_buf(args[3], 1, 0u, 0, "coded", &out_b) < 0) {
        PyBuffer_Release(&in_b);
        return NULL;
    }
    WsHandle wsh;
    if (acquire_ws_arg(args[2], &wsh) < 0) {
        PyBuffer_Release(&out_b);
        PyBuffer_Release(&in_b);
        return NULL;
    }

    int lock_err = LOCK_OK;
    bobcat_status_t st = BOBCAT_OK;
    if (pl->owner_pid != bc_current_pid()) {
        lock_err = LOCK_PLAN_FORKED;
    } else {
    Py_BEGIN_ALLOW_THREADS
    bc_rwlock_rdlock(&pl->rwlock);
    if (pl->closed || pl->plan == NULL) {
        lock_err = LOCK_PLAN_CLOSED;
    } else {
        bobcat_rw_t rw_ws = { NULL, 0u };
        lock_err = ws_enter_nogil(&wsh, &rw_ws);
        if (lock_err == LOCK_OK) {
            if ((size_t)in_b.len != pl->geom.data_bytes && pl->geom.codec != BOBCAT_CODEC_ADSB) {
                st = ((size_t)in_b.len < pl->geom.data_bytes) ? BOBCAT_ERR_BUFFER_TOO_SMALL : BOBCAT_ERR_INVALID_ARG;
            } else if ((size_t)out_b.len != pl->geom.wire_bytes && pl->geom.codec != BOBCAT_CODEC_ADSB) {
                st = ((size_t)out_b.len < pl->geom.wire_bytes) ? BOBCAT_ERR_BUFFER_TOO_SMALL : BOBCAT_ERR_INVALID_ARG;
            } else {
                st = g_fn.plan_encode(
                    pl->plan,
                    (bobcat_ro_t){ in_b.buf, (size_t)in_b.len },
                    rw_ws,
                    (bobcat_rw_t){ out_b.buf, (size_t)out_b.len });
            }
            ws_leave_nogil(&wsh);
        }
    }
    bc_rwlock_rdunlock(&pl->rwlock);
    Py_END_ALLOW_THREADS
    }

    release_ws_arg(&wsh);
    PyBuffer_Release(&out_b);
    PyBuffer_Release(&in_b);

    if (lock_err != LOCK_OK) return raise_lock_error(lock_err);
    return finish_status(st, 1);
}

/* plan_decode_fast(plan, received, erased_or_none, ws, decoded_out, report_or_seq, raise_on_err) */
static PyObject *py_plan_decode_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 7 || !PyObject_TypeCheck(args[0], &NativePlanType)) {
        PyErr_SetString(PyExc_TypeError, "plan_decode_fast expects 7 arguments");
        return NULL;
    }
    NativePlanObj *pl = (NativePlanObj *)args[0];
    if (pl->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_PLAN_FORKED);
    uint32_t raise_flag = 1u;
    if (parse_u32_strict(args[6], &raise_flag, "raise_on_err") < 0) return NULL;

    size_t words = pl->batch;
    if (words < 1u || words > BOBCAT_MAX_WORDS) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "plan batch out of range");
    }

    ScratchHandle sh = { NULL, NULL, -1 };
    size_t retained_reps = 0u;
    NativeHardResultObj *single_rep = NULL;
    bobcat_hard_result_t *batch_reps = NULL;

    Py_buffer rx_buf, er_buf, out_buf;
    int has_rx = 0, has_er = 0, has_out = 0, has_ws = 0;
    WsHandle wsh;
    memset(&wsh, 0, sizeof(wsh));
    DeferredKind deferred_kind = DEFER_NONE;
    bobcat_status_t deferred_st = BOBCAT_OK;
    int deferred_lock_err = LOCK_OK;
    const char *deferred_detail = NULL;

    if (words == 1u && !PyTuple_Check(args[5]) && !PyList_Check(args[5])) {
        if (!PyObject_TypeCheck(args[5], &NativeHardResultType)) {
            PyErr_SetString(PyExc_TypeError, "report must be a HardResult instance");
            return NULL;
        }
        single_rep = (NativeHardResultObj *)args[5];
        Py_INCREF(single_rep);
    } else if (!PyTuple_Check(args[5]) && !PyList_Check(args[5])) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "reports sequence length must equal plan.batch");
    }

    if (acquire_byte_buf(args[1], 0, 0u, 0, "received", &rx_buf) < 0) goto cleanup;
    has_rx = 1;
    if (args[2] != Py_None) {
        if (acquire_byte_buf(args[2], 0, 0u, 0, "erased", &er_buf) < 0) goto cleanup;
        has_er = 1;
    }
    if (acquire_byte_buf(args[4], 1, 0u, 0, "decoded", &out_buf) < 0) goto cleanup;
    has_out = 1;
    if (acquire_ws_arg(args[3], &wsh) < 0) goto cleanup;
    has_ws = 1;

    if (single_rep == NULL) {
        const int scr_rc = acquire_batch_scratch(args[3], &sh);
        if (scr_rc != SCRATCH_ACQ_OK) {
            if (scr_rc == SCRATCH_ACQ_RAW_BUSY && !raise_flag) {
                deferred_kind = DEFER_CACHED_BAD_STATE;
            } else {
                deferred_kind = DEFER_STATUS;
                deferred_st = BOBCAT_ERR_BAD_STATE;
                deferred_detail = scratch_acq_detail(scr_rc);
            }
            goto cleanup;
        }
        if ((size_t)PySequence_Fast_GET_SIZE(args[5]) != words) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "reports sequence length must equal plan.batch";
            goto cleanup;
        }
        PyObject **items = PySequence_Fast_ITEMS(args[5]);
        for (size_t i = 0u; i < words; ++i) {
            if (!PyObject_TypeCheck(items[i], &NativeHardResultType)) {
                deferred_kind = DEFER_TYPE_ERROR;
                deferred_detail = "every element of reports must be a HardResult instance";
                goto cleanup;
            }
        }
        if (batch_scratch_has_dup_results(sh.scr, items, words)) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_OVERLAP;
            deferred_detail = "duplicate HardResult object in reports";
            goto cleanup;
        }
        batch_reps = sh.scr->reps.hard;
        for (size_t i = 0u; i < words; ++i) {
            NativeHardResultObj *robj = (NativeHardResultObj *)items[i];
            Py_INCREF(robj);
            sh.scr->rep_objs[i] = (PyObject *)robj;
            batch_reps[i] = robj->r;
        }
        retained_reps = words;
    }

    {
        bobcat_ro_t ro_rx = { rx_buf.buf, (size_t)rx_buf.len };
        bobcat_ro_t ro_er = has_er ? (bobcat_ro_t){ er_buf.buf, (size_t)er_buf.len } : (bobcat_ro_t){ NULL, 0u };
        bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
        bobcat_hard_result_t local_single_rep;
        if (single_rep != NULL) {
            local_single_rep = single_rep->r;
        } else {
            memset(&local_single_rep, 0, sizeof(local_single_rep));
        }
        bobcat_hard_result_t *rep_ptr = (single_rep != NULL) ? &local_single_rep : batch_reps;
        int lock_err = LOCK_OK;
        bobcat_status_t st = BOBCAT_OK;

        if (pl->owner_pid != bc_current_pid()) {
            lock_err = LOCK_PLAN_FORKED;
        } else {
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_rdlock(&pl->rwlock);
        if (pl->closed || pl->plan == NULL) {
            lock_err = LOCK_PLAN_CLOSED;
        } else {
            bobcat_rw_t rw_ws = { NULL, 0u };
            lock_err = ws_enter_nogil(&wsh, &rw_ws);
            if (lock_err == LOCK_OK) {
                const size_t exp_dec = (pl->geom.codec == BOBCAT_CODEC_RS1B || pl->geom.codec == BOBCAT_CODEC_ADSB)
                    ? pl->geom.wire_bytes
                    : pl->geom.data_bytes;
                if (ro_rx.bytes != pl->geom.wire_bytes ||
                    rw_out.bytes < exp_dec ||
                    (has_er && ro_er.bytes != pl->geom.wire_bytes)) {
                    st = (ro_rx.bytes < pl->geom.wire_bytes || rw_out.bytes < exp_dec)
                        ? BOBCAT_ERR_BUFFER_TOO_SMALL : BOBCAT_ERR_INVALID_ARG;
                } else {
                    st = g_fn.plan_decode(pl->plan, ro_rx, ro_er, rw_ws, rw_out, rep_ptr, words);
                }
                ws_leave_nogil(&wsh);
            }
        }
        bc_rwlock_rdunlock(&pl->rwlock);
        Py_END_ALLOW_THREADS
        }

        if (lock_err == LOCK_OK && st == BOBCAT_OK) {
            if (single_rep != NULL) {
                single_rep->r = local_single_rep;
            } else if (retained_reps > 0u) {
                for (size_t i = 0u; i < retained_reps; ++i) {
                    ((NativeHardResultObj *)sh.scr->rep_objs[i])->r = batch_reps[i];
                }
            }
        }
        if (lock_err != LOCK_OK) {
            deferred_kind = DEFER_LOCK_ERROR;
            deferred_lock_err = lock_err;
        } else {
            deferred_kind = DEFER_FINISH_STATUS;
            deferred_st = st;
        }
    }

cleanup:
    if (retained_reps > 0u) {
        cleanup_batch_with_retained_reps(
            &sh, retained_reps, has_ws ? &wsh : NULL,
            has_out ? &out_buf : NULL, has_er ? &er_buf : NULL, has_rx ? &rx_buf : NULL, NULL);
    } else {
        NativeWorkspaceObj *detached_ws = NULL;
        release_batch_scratch_empty(&sh, &detached_ws);
        if (has_ws) release_ws_arg(&wsh);
        if (has_out) PyBuffer_Release(&out_buf);
        if (has_er) PyBuffer_Release(&er_buf);
        if (has_rx) PyBuffer_Release(&rx_buf);
        Py_XDECREF(single_rep);
        Py_XDECREF(detached_ws);
    }
    return materialize_deferred_outcome(
        deferred_kind, deferred_st, deferred_lock_err, deferred_detail, (int)raise_flag);
}

/* plan_decode_soft_fast(plan, policy, llrs, llr_w, ref_or_none, ref_w, aux_or_none, ws, decoded_out, report_or_seq, raise_on_err) */
static PyObject *py_plan_decode_soft_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_bound() < 0) return NULL;
    if (nargs != 11 || !PyObject_TypeCheck(args[0], &NativePlanType) ||
        !PyObject_TypeCheck(args[1], &NativeVerifyPolicyType)) {
        PyErr_SetString(PyExc_TypeError, "plan_decode_soft_fast expects 11 arguments");
        return NULL;
    }
    NativePlanObj *pl = (NativePlanObj *)args[0];
    if (pl->owner_pid != bc_current_pid()) return raise_lock_error(LOCK_PLAN_FORKED);
    NativeVerifyPolicyObj *pol_obj = (NativeVerifyPolicyObj *)args[1];
    uint32_t llr_w = 16u, ref_w = 16u, raise_flag = 1u;
    if (parse_u32_strict(args[3], &llr_w, "llr_width") < 0) return NULL;
    if (parse_u32_strict(args[5], &ref_w, "ref_width") < 0) return NULL;
    if (parse_u32_strict(args[10], &raise_flag, "raise_on_err") < 0) return NULL;

    size_t words = pl->batch;
    if (words < 1u || words > BOBCAT_MAX_WORDS) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "plan batch out of range");
    }

    ScratchHandle sh = { NULL, NULL, -1 };
    size_t retained_reps = 0u;
    NativeResultObj *single_rep = NULL;
    bobcat_soft_result_t *batch_reps = NULL;

    Py_buffer llr_buf, ref_buf, aux_buf, out_buf;
    int has_llr = 0, has_ref = 0, has_aux = 0, has_out = 0, has_ws = 0;
    WsHandle wsh;
    memset(&wsh, 0, sizeof(wsh));
    DeferredKind deferred_kind = DEFER_NONE;
    bobcat_status_t deferred_st = BOBCAT_OK;
    int deferred_lock_err = LOCK_OK;
    const char *deferred_detail = NULL;

    if (words == 1u && !PyTuple_Check(args[9]) && !PyList_Check(args[9])) {
        if (!PyObject_TypeCheck(args[9], &NativeResultType)) {
            PyErr_SetString(PyExc_TypeError, "report must be a SoftResult (Result) instance");
            return NULL;
        }
        single_rep = (NativeResultObj *)args[9];
        Py_INCREF(single_rep);
    } else if (!PyTuple_Check(args[9]) && !PyList_Check(args[9])) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "reports sequence length must equal plan.batch");
    }

    bobcat_llr_t llr_data;
    if (acquire_llr_buf(args[2], llr_w, 0u, 0, "llrs", &llr_buf, &llr_data) < 0) goto cleanup;
    has_llr = 1;

    bobcat_llr_t llr_ref = bobcat_llr_empty();
    if (args[4] != Py_None) {
        if (acquire_llr_buf(args[4], ref_w, 0u, 0, "reference_llrs", &ref_buf, &llr_ref) < 0) goto cleanup;
        has_ref = 1;
        if (llr_ref.count == 0u || llr_ref.count > BOBCAT_MAX_OBSERVATIONS) {
            deferred_kind = DEFER_STATUS;
            deferred_st = BOBCAT_ERR_INVALID_ARG;
            deferred_detail = "reference_llrs count must be in 1..BOBCAT_MAX_OBSERVATIONS";
            goto cleanup;
        }
    }

    if (args[6] != Py_None) {
        if (pl->geom.codec == BOBCAT_CODEC_ADSB) {
            if (acquire_typed_buf(args[6], 0, 'h', 2u, 112u, 1, "sums_q12", &aux_buf) < 0) goto cleanup;
        } else {
            if (acquire_byte_buf(args[6], 0, 0u, 0, "aux", &aux_buf) < 0) goto cleanup;
        }
        has_aux = 1;
    }

    if (acquire_byte_buf(args[8], 1, 0u, 0, "decoded", &out_buf) < 0) goto cleanup;
    has_out = 1;

    if (acquire_ws_arg(args[7], &wsh) < 0) goto cleanup;
    has_ws = 1;

    if (single_rep == NULL || words > 1u) {
        const int scr_rc = acquire_batch_scratch(args[7], &sh);
        if (scr_rc != SCRATCH_ACQ_OK) {
            if (scr_rc == SCRATCH_ACQ_RAW_BUSY && !raise_flag) {
                deferred_kind = DEFER_CACHED_BAD_STATE;
            } else {
                deferred_kind = DEFER_STATUS;
                deferred_st = BOBCAT_ERR_BAD_STATE;
                deferred_detail = scratch_acq_detail(scr_rc);
            }
            goto cleanup;
        }
        if (single_rep == NULL) {
            if ((size_t)PySequence_Fast_GET_SIZE(args[9]) != words) {
                deferred_kind = DEFER_STATUS;
                deferred_st = BOBCAT_ERR_INVALID_ARG;
                deferred_detail = "reports sequence length must equal plan.batch";
                goto cleanup;
            }
            PyObject **items = PySequence_Fast_ITEMS(args[9]);
            for (size_t i = 0u; i < words; ++i) {
                if (!PyObject_TypeCheck(items[i], &NativeResultType)) {
                    deferred_kind = DEFER_TYPE_ERROR;
                    deferred_detail = "every element of reports must be a SoftResult (Result) instance";
                    goto cleanup;
                }
            }
            if (batch_scratch_has_dup_results(sh.scr, items, words)) {
                deferred_kind = DEFER_STATUS;
                deferred_st = BOBCAT_ERR_OVERLAP;
                deferred_detail = "duplicate Result object in reports";
                goto cleanup;
            }
            batch_reps = sh.scr->reps.soft;
            for (size_t i = 0u; i < words; ++i) {
                NativeResultObj *robj = (NativeResultObj *)items[i];
                Py_INCREF(robj);
                sh.scr->rep_objs[i] = (PyObject *)robj;
                batch_reps[i] = robj->r;
            }
            retained_reps = words;
        }
    }

    {
        bobcat_verify_policy_t pol = pol_obj->pol;
        bobcat_rx_t rx = { &pol, llr_data, llr_ref };
        bobcat_ro_t ro_aux = has_aux ? (bobcat_ro_t){ aux_buf.buf, (size_t)aux_buf.len } : (bobcat_ro_t){ NULL, 0u };
        bobcat_rw_t rw_out = { out_buf.buf, (size_t)out_buf.len };
        bobcat_soft_result_t local_single_rep;
        if (single_rep != NULL) {
            local_single_rep = single_rep->r;
        } else {
            memset(&local_single_rep, 0, sizeof(local_single_rep));
        }
        bobcat_soft_result_t *rep_ptr = (single_rep != NULL) ? &local_single_rep : batch_reps;
        int lock_err = LOCK_OK;
        bobcat_status_t st = BOBCAT_OK;

        if (pl->owner_pid != bc_current_pid()) {
            lock_err = LOCK_PLAN_FORKED;
        } else {
        Py_BEGIN_ALLOW_THREADS
        bc_rwlock_rdlock(&pl->rwlock);
        if (pl->closed || pl->plan == NULL) {
            lock_err = LOCK_PLAN_CLOSED;
        } else {
            bobcat_rw_t rw_ws = { NULL, 0u };
            lock_err = ws_enter_nogil(&wsh, &rw_ws);
            if (lock_err == LOCK_OK) {
                const size_t exp_dec = (pl->geom.codec == BOBCAT_CODEC_RS1B || pl->geom.codec == BOBCAT_CODEC_ADSB)
                    ? pl->geom.wire_bytes
                    : pl->geom.data_bytes;
                if (llr_data.count != pl->geom.wire_bits || rw_out.bytes < exp_dec) {
                    st = (llr_data.count < pl->geom.wire_bits || rw_out.bytes < exp_dec)
                        ? BOBCAT_ERR_BUFFER_TOO_SMALL : BOBCAT_ERR_INVALID_ARG;
                } else {
                    const bobcat_rx_t *rx_ptr = &rx;
                    if (pl->geom.codec == BOBCAT_CODEC_RS1B && words > 1u) {
                        bobcat_rx_t *rx_arr = sh.scr->rxs;
                        const size_t cw_bits = pl->geom.wire_bits / words;
                        const size_t elem_bytes = (llr_data.width == 8u) ? 1u : 2u;
                        const uint8_t *base_llr = (const uint8_t *)llr_data.data;
                        for (size_t w = 0u; w < words; ++w) {
                            rx_arr[w].policy = &pol;
                            rx_arr[w].data.data = base_llr + w * cw_bits * elem_bytes;
                            rx_arr[w].data.count = cw_bits;
                            rx_arr[w].data.width = llr_data.width;
                            rx_arr[w].reference = llr_ref;
                        }
                        rx_ptr = rx_arr;
                    }
                    st = g_fn.plan_decode_soft(pl->plan, rx_ptr, ro_aux, rw_ws, rw_out, rep_ptr, words);
                }
                ws_leave_nogil(&wsh);
            }
        }
        bc_rwlock_rdunlock(&pl->rwlock);
        Py_END_ALLOW_THREADS
        }

        if (lock_err == LOCK_OK && st == BOBCAT_OK) {
            if (single_rep != NULL) {
                single_rep->r = local_single_rep;
            } else if (retained_reps > 0u) {
                for (size_t i = 0u; i < retained_reps; ++i) {
                    ((NativeResultObj *)sh.scr->rep_objs[i])->r = batch_reps[i];
                }
            }
        }
        if (lock_err != LOCK_OK) {
            deferred_kind = DEFER_LOCK_ERROR;
            deferred_lock_err = lock_err;
        } else {
            deferred_kind = DEFER_FINISH_STATUS;
            deferred_st = st;
        }
    }

cleanup:
    if (retained_reps > 0u) {
        cleanup_batch_with_retained_reps(
            &sh, retained_reps, has_ws ? &wsh : NULL,
            has_out ? &out_buf : NULL, has_ref ? &ref_buf : NULL,
            has_llr ? &llr_buf : NULL, has_aux ? &aux_buf : NULL);
    } else {
        NativeWorkspaceObj *detached_ws = NULL;
        release_batch_scratch_empty(&sh, &detached_ws);
        if (has_ws) release_ws_arg(&wsh);
        if (has_out) PyBuffer_Release(&out_buf);
        if (has_aux) PyBuffer_Release(&aux_buf);
        if (has_ref) PyBuffer_Release(&ref_buf);
        if (has_llr) PyBuffer_Release(&llr_buf);
        Py_XDECREF(single_rep);
        Py_XDECREF(detached_ws);
    }
    return materialize_deferred_outcome(
        deferred_kind, deferred_st, deferred_lock_err, deferred_detail, (int)raise_flag);
}

/* --------------------------------------------------------------------------
 * BOBCAT_2.0 Arbitrary-(n, k) Bit-FEC & Layer-2 Native Types & Fastcalls
 * -------------------------------------------------------------------------- */

typedef struct {
    PyObject_HEAD
    bobcat_diag_t d;
} NativeFecDiagObj;

static PyTypeObject NativeFecDiagType;

static int NativeFecDiag_init(NativeFecDiagObj *self, PyObject *args, PyObject *kwds) {
    (void)args;
    (void)kwds;
    memset(&self->d, 0, sizeof(self->d));
    return 0;
}

static PyObject *NativeFecDiag_get(NativeFecDiagObj *self, void *closure) {
    uintptr_t idx = (uintptr_t)closure;
    switch (idx) {
        case 0u: return PyLong_FromUnsignedLong((unsigned long)self->d.verify_calls);
        case 1u: return PyLong_FromUnsignedLong((unsigned long)self->d.subblocks);
        case 2u: return PyLong_FromUnsignedLong((unsigned long)self->d.subblocks_verified);
        case 3u: return PyLong_FromUnsignedLong((unsigned long)self->d.effort_used);
        case 4u: return PyLong_FromUnsignedLong((unsigned long)self->d.isa_used);
        case 5u: return PyLong_FromUnsignedLong((unsigned long)self->d.flags_out);
        case 6u: return PyBool_FromLong((self->d.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) != 0u);
        case 7u: return PyBool_FromLong((self->d.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST) != 0u);
        case 8u: return PyBool_FromLong((self->d.flags_out & BOBCAT_DIAG_FLAG_LOW_RAM_32K) != 0u);
        case 9u: return PyBool_FromLong((self->d.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) != 0u);
        default: Py_RETURN_NONE;
    }
}

static PyGetSetDef NativeFecDiag_getset[] = {
    {"verify_calls", (getter)NativeFecDiag_get, NULL, "External verify_cb invocations", (void *)(uintptr_t)0u},
    {"subblocks", (getter)NativeFecDiag_get, NULL, "Number of complete frames presented for decoding", (void *)(uintptr_t)1u},
    {"subblocks_verified", (getter)NativeFecDiag_get, NULL, "Number of complete frames verified", (void *)(uintptr_t)2u},
    {"effort_used", (getter)NativeFecDiag_get, NULL, "Resolved bobcat_effort_t", (void *)(uintptr_t)3u},
    {"isa_used", (getter)NativeFecDiag_get, NULL, "Resolved bobcat_isa_t", (void *)(uintptr_t)4u},
    {"flags_out", (getter)NativeFecDiag_get, NULL, "BOBCAT_DIAG_FLAG_* bitmask", (void *)(uintptr_t)5u},
    {"verified", (getter)NativeFecDiag_get, NULL, "True iff BOBCAT_DIAG_FLAG_VERIFIED is set", (void *)(uintptr_t)6u},
    {"unverified_best", (getter)NativeFecDiag_get, NULL, "True iff BOBCAT_DIAG_FLAG_UNVERIFIED_BEST is set", (void *)(uintptr_t)7u},
    {"low_ram_32k", (getter)NativeFecDiag_get, NULL, "True iff BOBCAT_DIAG_FLAG_LOW_RAM_32K is set", (void *)(uintptr_t)8u},
    {"budget_hit", (getter)NativeFecDiag_get, NULL, "True iff BOBCAT_DIAG_FLAG_BUDGET_HIT is set", (void *)(uintptr_t)9u},
    {NULL, NULL, NULL, NULL, NULL}
};

typedef struct {
    PyObject_HEAD
    uint32_t frame_id;
    uint8_t mac_key[16];
    uint8_t whiten_key[16];
} NativeSip40VerifierObj;

static PyTypeObject NativeSip40VerifierType;

static int NativeSip40Verifier_init(NativeSip40VerifierObj *self, PyObject *args, PyObject *kwds) {
    static char *kwlist[] = {"frame_id", "mac_key", "whiten_key", NULL};
    PyObject *o_fid = NULL, *o_mk = NULL, *o_wk = NULL;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOO", kwlist, &o_fid, &o_mk, &o_wk)) {
        return -1;
    }
    if (parse_u32_strict(o_fid, &self->frame_id, "frame_id") < 0) {
        return -1;
    }
    Py_buffer mk_buf, wk_buf;
    if (acquire_byte_buf(o_mk, 0, 16u, 1, "mac_key", &mk_buf) < 0) {
        return -1;
    }
    if (acquire_byte_buf(o_wk, 0, 16u, 1, "whiten_key", &wk_buf) < 0) {
        PyBuffer_Release(&mk_buf);
        return -1;
    }
    memcpy(self->mac_key, mk_buf.buf, 16u);
    memcpy(self->whiten_key, wk_buf.buf, 16u);
    PyBuffer_Release(&wk_buf);
    PyBuffer_Release(&mk_buf);
    return 0;
}

static PyObject *NativeSip40Verifier_get_fid(NativeSip40VerifierObj *self, void *Py_UNUSED(closure)) {
    return PyLong_FromUnsignedLong((unsigned long)self->frame_id);
}

static int NativeSip40Verifier_set_fid(NativeSip40VerifierObj *self, PyObject *val, void *Py_UNUSED(closure)) {
    if (val == NULL) {
        PyErr_SetString(PyExc_AttributeError, "Cannot delete frame_id");
        return -1;
    }
    return parse_u32_strict(val, &self->frame_id, "frame_id");
}

static PyGetSetDef NativeSip40Verifier_getset[] = {
    {"frame_id", (getter)NativeSip40Verifier_get_fid, (setter)NativeSip40Verifier_set_fid, "32-bit SipHash-40 frame_id", NULL},
    {NULL, NULL, NULL, NULL, NULL}
};

static PyObject *py_bind_fec_fn_table(PyObject *Py_UNUSED(self), PyObject *args) {
    PyObject *fn_seq = NULL;
    PyObject *budget_cls = NULL;
    if (!PyArg_ParseTuple(args, "OO", &fn_seq, &budget_cls)) {
        return NULL;
    }
    if (!PyTuple_Check(fn_seq) || PyTuple_GET_SIZE(fn_seq) != 26) {
        PyErr_SetString(PyExc_ValueError, "fn_seq must be a 26-element tuple of BOBCAT_2.0 function addresses");
        return NULL;
    }
    uintptr_t addrs[26];
    for (int i = 0; i < 26; ++i) {
        unsigned long long v = PyLong_AsUnsignedLongLong(PyTuple_GET_ITEM(fn_seq, i));
        if (PyErr_Occurred() || v == 0ULL) {
            if (!PyErr_Occurred()) {
                PyErr_Format(PyExc_ValueError, "NULL BOBCAT_2.0 function pointer at slot %d", i);
            }
            return NULL;
        }
        addrs[i] = (uintptr_t)v;
    }
    BobcatFecFnTable tbl;
    _Static_assert(sizeof(BobcatFecFnTable) == 26 * sizeof(void *), "BobcatFecFnTable must have 26 pointers");
    memcpy(&tbl, addrs, sizeof(tbl));
    uint32_t abi = tbl.abi_version();
    if (abi != BOBCAT_ABI_VERSION) {
        PyErr_Format(PyExc_RuntimeError, "BOBCAT_2.0 ABI mismatch: header=0x%08x library=0x%08x",
                     (unsigned)BOBCAT_ABI_VERSION, (unsigned)abi);
        return NULL;
    }
    g_fec_fn = tbl;
    g_fec_fn_bound = 1;
    if (budget_cls != Py_None) {
        Py_INCREF(budget_cls);
        Py_XDECREF(g_exc_budget);
        g_exc_budget = budget_cls;
    }
    Py_RETURN_NONE;
}

static int acquire_i8_or_u8_buf(
    PyObject *obj,
    int writable,
    size_t expected_count,
    int require_min,
    const char *label,
    Py_buffer *out) {
    memset(out, 0, sizeof(*out));
    if (PyUnicode_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be an int8/byte buffer, not str", label);
        return -1;
    }
    int flags = PyBUF_ND | PyBUF_STRIDES | PyBUF_FORMAT | (writable ? PyBUF_WRITABLE : 0);
    if (PyObject_GetBuffer(obj, out, flags) < 0) {
        return -1;
    }
    if (out->len < 0 || (out->len > 0 && out->buf == NULL) ||
        has_negative_stride(out) || !PyBuffer_IsContiguous(out, 'C')) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_ValueError, "%s must be C-contiguous with non-negative strides", label);
        return -1;
    }
    const char *fmt = out->format;
    if (out->itemsize != 1 ||
        (fmt != NULL && !(match_pep3118_fmt(fmt, 'b', 1u) ||
                          match_pep3118_fmt(fmt, 'B', 1u) ||
                          match_pep3118_fmt(fmt, 'c', 1u)))) {
        PyBuffer_Release(out);
        PyErr_Format(PyExc_TypeError, "%s must have 1-byte int8 ('b') or uint8 ('B') dtype", label);
        return -1;
    }
    if (require_min && (size_t)out->len < expected_count) {
        PyBuffer_Release(out);
        raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, label);
        return -1;
    }
    return 0;
}

typedef struct {
    uint32_t n_bits;
    uint32_t frame_id;
    uint8_t mac_key[16];
    uint8_t whiten_key[16];
} FecSip40CbCtx;

static bool c_fec_sip40_verify_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const FecSip40CbCtx *c = (const FecSip40CbCtx *)opaque;
    return g_fec_fn.sip40_open(c->n_bits, k_bits, c->frame_id, c->mac_key, c->whiten_key, cand, NULL) == BOBCAT_OK;
}

typedef struct {
    PyObject *callable;
    int had_err;
} FecPyCbCtx;

static bool c_fec_py_verify_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    FecPyCbCtx *c = (FecPyCbCtx *)opaque;
    if (c->had_err) {
        return false;
    }
    const size_t kb = bobcat_packed_bytes(k_bits);
    PyObject *b = PyBytes_FromStringAndSize((const char *)cand, (Py_ssize_t)kb);
    if (b == NULL) {
        c->had_err = 1;
        return false;
    }
    PyObject *k_obj = PyLong_FromUnsignedLong((unsigned long)k_bits);
    if (k_obj == NULL) {
        Py_DECREF(b);
        c->had_err = 1;
        return false;
    }
    PyObject *call_args[2] = { b, k_obj };
    PyObject *res = PyObject_Vectorcall(c->callable, call_args, 2, NULL);
    Py_DECREF(k_obj);
    Py_DECREF(b);
    if (res == NULL) {
        c->had_err = 1;
        return false;
    }
    /* A coroutine, task or nonempty container is truthy even when
     * verification has not succeeded. Only an explicit bool is valid. */
    if (!PyBool_Check(res)) {
        if (PyCoro_CheckExact(res)) {
            PyObject *closed = PyObject_CallMethod(res, "close", NULL);
            Py_XDECREF(closed);
            PyErr_Clear();
        }
        Py_DECREF(res);
        c->had_err = 1;
        PyErr_SetString(PyExc_TypeError, "verify_cb must return a synchronous bool");
        return false;
    }
    const bool accepted = res == Py_True;
    Py_DECREF(res);
    return accepted;
}

/* fec_encode_fast(n_bits, k_bits, msg_buf, out_cw_buf) */
static PyObject *py_fec_encode_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 4) {
        PyErr_SetString(PyExc_TypeError, "fec_encode_fast expects 4 arguments");
        return NULL;
    }
    uint32_t n_bits = 0u, k_bits = 0u;
    if (parse_u32_strict(args[0], &n_bits, "n_bits") < 0) return NULL;
    if (parse_u32_strict(args[1], &k_bits, "k_bits") < 0) return NULL;
    if (!g_fec_fn.params_valid(n_bits, k_bits)) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "bobcat_params_valid(n_bits, k_bits) failed");
    }
    const size_t k_bytes = bobcat_packed_bytes(k_bits);
    const size_t n_bytes = bobcat_packed_bytes(n_bits);
    Py_buffer msg_buf, cw_buf;
    if (acquire_byte_buf(args[2], 0, k_bytes, 0, "msg", &msg_buf) < 0) return NULL;
    if ((size_t)msg_buf.len < k_bytes) {
        PyBuffer_Release(&msg_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "msg");
    }
    if (acquire_byte_buf(args[3], 1, n_bytes, 0, "out_codeword", &cw_buf) < 0) {
        PyBuffer_Release(&msg_buf);
        return NULL;
    }
    if ((size_t)cw_buf.len < n_bytes) {
        PyBuffer_Release(&cw_buf);
        PyBuffer_Release(&msg_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "out_codeword");
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.encode(n_bits, k_bits, (const uint8_t *)msg_buf.buf, (uint8_t *)cw_buf.buf);
    Py_END_ALLOW_THREADS
    PyBuffer_Release(&cw_buf);
    PyBuffer_Release(&msg_buf);
    return finish_status(st, 1);
}

enum { FEC_Q4, FEC_HARD, FEC_Q8 };

static bobcat_status_t dispatch_fec_decode(
    const void *plan, uint32_t mode, uint32_t n, uint32_t k, const void *rx, const bobcat_decode_opts_t *opts,
    void *scratch, size_t size, uint8_t *out, bobcat_diag_t *diag) {
    if (plan) {
        if (mode == FEC_Q8)
            return g_fec_fn.decode_soft_q8_with_plan(plan, (const int16_t *)rx, opts, scratch, size, out, diag);
        return g_fec_fn.decode_soft_with_plan(plan, (const int8_t *)rx, opts, scratch, size, out, diag);
    }
    if (mode == FEC_Q8)
        return g_fec_fn.decode_soft_q8(n, k, (const int16_t *)rx, opts, scratch, size, out, diag);
    if (mode == FEC_HARD)
        return g_fec_fn.decode_hard(n, k, (const uint8_t *)rx, opts, scratch, size, out, diag);
    return g_fec_fn.decode_soft(n, k, (const int8_t *)rx, opts, scratch, size, out, diag);
}

/* fec_decode_fast(mode, n_bits, k_bits, rx_buf, effort, flags, max_verify_calls, isa,
 * verify_obj_or_none, known_mask_or_none, known_bits_or_none,
 * ws_obj, out_msg_buf, diag_or_none, raise_flag[, plan]) */
static PyObject *py_fec_decode_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 15 && nargs != 16) {
        PyErr_SetString(PyExc_TypeError, "fec_decode_fast expects 15 or 16 arguments");
        return NULL;
    }
    uint32_t mode = 0u, n_bits = 0u, k_bits = 0u, effort = 0u, flags = 0u, max_vc = 0u, isa = 0u, raise_flag = 1u;
    if (parse_u32_strict(args[0], &mode, "mode") < 0) return NULL;
    if (mode > FEC_Q8)
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid decode mode");
    if (parse_u32_strict(args[1], &n_bits, "n_bits") < 0) return NULL;
    if (parse_u32_strict(args[2], &k_bits, "k_bits") < 0) return NULL;
    if (parse_u32_strict(args[4], &effort, "effort") < 0) return NULL;
    if (parse_u32_strict(args[5], &flags, "flags") < 0) return NULL;
    if (parse_u32_strict(args[6], &max_vc, "max_verify_calls") < 0) return NULL;
    if (parse_u32_strict(args[7], &isa, "isa") < 0) return NULL;
    if (parse_u32_strict(args[14], &raise_flag, "raise_flag") < 0) return NULL;

    if (!g_fec_fn.params_valid(n_bits, k_bits)) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "bobcat_params_valid(n_bits, k_bits) failed");
    }

    PyObject *verify_obj = args[8];
    int use_sip40 = 0;
    int use_py_cb = 0;
    FecSip40CbCtx sip_ctx;
    memset(&sip_ctx, 0, sizeof(sip_ctx));
    FecPyCbCtx py_ctx = { NULL, 0 };

    if (verify_obj != Py_None) {
        if (PyObject_TypeCheck(verify_obj, &NativeSip40VerifierType)) {
            NativeSip40VerifierObj *sv = (NativeSip40VerifierObj *)verify_obj;
            use_sip40 = 1;
            sip_ctx.n_bits = n_bits;
            sip_ctx.frame_id = sv->frame_id;
            memcpy(sip_ctx.mac_key, sv->mac_key, 16u);
            memcpy(sip_ctx.whiten_key, sv->whiten_key, 16u);
        } else if (PyCallable_Check(verify_obj)) {
            use_py_cb = 1;
            py_ctx.callable = verify_obj;
        } else {
            PyErr_SetString(PyExc_TypeError, "verify_cb must be None, Sip40Verifier, or a Python callable");
            return NULL;
        }
    }

    NativeFecDiagObj *diag_obj = NULL;
    if (args[13] != Py_None) {
        if (!PyObject_TypeCheck(args[13], &NativeFecDiagType)) {
            PyErr_SetString(PyExc_TypeError, "diag must be FecDiag or None");
            return NULL;
        }
        diag_obj = (NativeFecDiagObj *)args[13];
    }

    const size_t k_bytes = bobcat_packed_bytes(k_bits);
    const size_t rx_req = mode == FEC_HARD ? bobcat_packed_bytes(n_bits) : (size_t)n_bits;

    Py_buffer rx_buf, out_buf, km_buf, kb_buf, plan_buf = {0};
    int has_rx = 0, has_out = 0, has_km = 0, has_kb = 0, has_ws = 0;
    WsHandle wsh;
    memset(&wsh, 0, sizeof(wsh));

    if (mode == FEC_Q8) {
        if (acquire_typed_buf(args[3], 0, 'h', 2u, n_bits, 1, "llr_q8", &rx_buf) < 0) return NULL;
    } else if (mode == FEC_HARD) {
        if (acquire_byte_buf(args[3], 0, rx_req, 0, "codeword", &rx_buf) < 0) return NULL;
        if ((size_t)rx_buf.len < rx_req) {
            PyBuffer_Release(&rx_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "codeword");
        }
    } else {
        if (acquire_i8_or_u8_buf(args[3], 0, rx_req, 1, "llr_q4", &rx_buf) < 0) return NULL;
    }
    has_rx = 1;

    if ((args[9] == Py_None) != (args[10] == Py_None)) {
        PyBuffer_Release(&rx_buf);
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "known_mask and known_bits must both be provided or both None");
    }
    if (args[9] != Py_None) {
        if (acquire_byte_buf(args[9], 0, k_bytes, 0, "known_mask", &km_buf) < 0) goto fail_early;
        has_km = 1;
        if ((size_t)km_buf.len < k_bytes) {
            PyBuffer_Release(&km_buf);
            PyBuffer_Release(&rx_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "known_mask");
        }
        if (acquire_byte_buf(args[10], 0, k_bytes, 0, "known_bits", &kb_buf) < 0) goto fail_early;
        has_kb = 1;
        if ((size_t)kb_buf.len < k_bytes) {
            PyBuffer_Release(&kb_buf);
            PyBuffer_Release(&km_buf);
            PyBuffer_Release(&rx_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "known_bits");
        }
    }

    if (acquire_byte_buf(args[12], 1, k_bytes, 0, "msg_out", &out_buf) < 0) goto fail_early;
    has_out = 1;
    if ((size_t)out_buf.len < k_bytes) {
        PyBuffer_Release(&out_buf);
        if (has_kb) PyBuffer_Release(&kb_buf);
        if (has_km) PyBuffer_Release(&km_buf);
        PyBuffer_Release(&rx_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "msg_out");
    }

    if (nargs == 16 && args[15] != Py_None) {
        const size_t size = g_fec_fn.plan_bytes(n_bits, k_bits);
        if (!size || mode == FEC_HARD) {
            raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "invalid Bit-FEC plan");
            goto fail_early;
        }
        if (acquire_byte_buf(args[15], 0, size, 1, "plan", &plan_buf) < 0) goto fail_early;
        bobcat_plan_info_t info;
        bobcat_status_t rc = g_fec_fn.plan_info(plan_buf.buf, &info);
        if (rc != BOBCAT_OK || info.plan_bytes != size || info.n_bits != n_bits || info.k_bits != k_bits) {
            raise_bobcat_status(rc != BOBCAT_OK ? rc : BOBCAT_ERR_INVALID_ARG, "mismatched Bit-FEC plan");
            goto fail_early;
        }
    }

    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    opts.effort = (bobcat_effort_t)effort;
    opts.flags = flags;
    opts.max_verify_calls = max_vc;
    opts.isa = (bobcat_isa_t)isa;
    if (use_sip40) {
        opts.verify_cb = &c_fec_sip40_verify_cb;
        opts.verify_ctx = &sip_ctx;
    } else if (use_py_cb) {
        opts.verify_cb = &c_fec_py_verify_cb;
        opts.verify_ctx = &py_ctx;
    }
    if (has_km) {
        opts.known_mask = (const uint8_t *)km_buf.buf;
        opts.known_bits = (const uint8_t *)kb_buf.buf;
    }

    bobcat_diag_t local_diag;
    memset(&local_diag, 0, sizeof(local_diag));
    bobcat_status_t st = BOBCAT_OK;
    int lock_err = LOCK_OK;

    if (use_py_cb) {
        /* Python callback path: keep GIL held and export workspace via PEP 3118 buffer
         * (increments ws->exports without holding ws->lock across Python code -> 0 AB-BA risk). */
        Py_buffer ws_pybuf;
        if (acquire_byte_buf(args[11], 1, 0u, 0, "scratch", &ws_pybuf) < 0) goto fail_early;
        if (ws_pybuf.buf == NULL || (((uintptr_t)ws_pybuf.buf) & 63u) != 0u) {
            PyBuffer_Release(&ws_pybuf);
            if (plan_buf.obj) PyBuffer_Release(&plan_buf);
            if (has_out) PyBuffer_Release(&out_buf);
            if (has_kb) PyBuffer_Release(&kb_buf);
            if (has_km) PyBuffer_Release(&km_buf);
            if (has_rx) PyBuffer_Release(&rx_buf);
            return raise_bobcat_status(BOBCAT_ERR_UNALIGNED_WORKSPACE, "scratch buffer is not 64-byte aligned");
        }
        int ws_slot = -1;
        lock_err = raw_ws_try_claim_nogil(ws_pybuf.buf, (size_t)ws_pybuf.len, &ws_slot);
        if (lock_err == LOCK_OK) {
            st = dispatch_fec_decode(plan_buf.buf, mode, n_bits, k_bits, rx_buf.buf, &opts,
                                     ws_pybuf.buf, (size_t)ws_pybuf.len, (uint8_t *)out_buf.buf, &local_diag);
            raw_ws_release(ws_slot);
        }
        PyBuffer_Release(&ws_pybuf);
    } else {
        if (acquire_ws_arg(args[11], &wsh) < 0) goto fail_early;
        has_ws = 1;
        Py_BEGIN_ALLOW_THREADS
        bobcat_rw_t rw_ws;
        lock_err = ws_enter_nogil(&wsh, &rw_ws);
        if (lock_err == LOCK_OK) {
            st = dispatch_fec_decode(plan_buf.buf, mode, n_bits, k_bits, rx_buf.buf, &opts,
                                     rw_ws.data, rw_ws.bytes, (uint8_t *)out_buf.buf, &local_diag);
            ws_leave_nogil(&wsh);
        }
        Py_END_ALLOW_THREADS
        release_ws_arg(&wsh);
        has_ws = 0;
    }

    if (plan_buf.obj) PyBuffer_Release(&plan_buf);
    if (has_out) PyBuffer_Release(&out_buf);
    if (has_kb) PyBuffer_Release(&kb_buf);
    if (has_km) PyBuffer_Release(&km_buf);
    if (has_rx) PyBuffer_Release(&rx_buf);

    if (py_ctx.had_err) {
        return NULL;
    }
    if (lock_err != LOCK_OK) {
        return raise_lock_error(lock_err);
    }
    if (diag_obj != NULL) {
        diag_obj->d = local_diag;
    }
    return finish_status(st, (int)raise_flag);

fail_early:
    if (has_ws) release_ws_arg(&wsh);
    if (plan_buf.obj) PyBuffer_Release(&plan_buf);
    if (has_out) PyBuffer_Release(&out_buf);
    if (has_kb) PyBuffer_Release(&kb_buf);
    if (has_km) PyBuffer_Release(&km_buf);
    if (has_rx) PyBuffer_Release(&rx_buf);
    return NULL;
}

/* fec_boxplus_array_fast(a_buf, b_buf, count_or_none, out_buf) */
static PyObject *py_fec_boxplus_array_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 4) {
        PyErr_SetString(PyExc_TypeError, "fec_boxplus_array_fast expects 4 arguments");
        return NULL;
    }
    Py_buffer a_buf, b_buf, out_buf;
    size_t count = 0u;
    if (args[2] == Py_None) {
        if (acquire_i8_or_u8_buf(args[0], 0, 0u, 0, "a_q4", &a_buf) < 0) return NULL;
        count = (size_t)a_buf.len;
    } else {
        if (parse_size_strict(args[2], &count, "count") < 0) return NULL;
        if (acquire_i8_or_u8_buf(args[0], 0, count, 1, "a_q4", &a_buf) < 0) return NULL;
    }
    if (acquire_i8_or_u8_buf(args[1], 0, count, 1, "b_q4", &b_buf) < 0) {
        PyBuffer_Release(&a_buf);
        return NULL;
    }
    if (acquire_i8_or_u8_buf(args[3], 1, count, 1, "out_q4", &out_buf) < 0) {
        PyBuffer_Release(&b_buf);
        PyBuffer_Release(&a_buf);
        return NULL;
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.boxplus_q4_array(
        (const int8_t *)a_buf.buf, (const int8_t *)b_buf.buf, count, (int8_t *)out_buf.buf);
    Py_END_ALLOW_THREADS
    PyBuffer_Release(&out_buf);
    PyBuffer_Release(&b_buf);
    PyBuffer_Release(&a_buf);
    return finish_status(st, 1);
}

/* fec_combine_xor_fast(n_bits, rx_target_buf, rx_xor_buf, partner_cw_buf, out_buf) */
static PyObject *py_fec_combine_xor_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 5) {
        PyErr_SetString(PyExc_TypeError, "fec_combine_xor_fast expects 5 arguments");
        return NULL;
    }
    uint32_t n_bits = 0u;
    if (parse_u32_strict(args[0], &n_bits, "n_bits") < 0) return NULL;
    if (n_bits < 1u || n_bits > BOBCAT_MAX_N_BITS) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "n_bits out of range");
    }
    const size_t n_bytes = bobcat_packed_bytes(n_bits);
    Py_buffer tgt_buf, xor_buf, cw_buf, out_buf;
    if (acquire_i8_or_u8_buf(args[1], 0, (size_t)n_bits, 1, "rx_target_llr_q4", &tgt_buf) < 0) return NULL;
    if (acquire_i8_or_u8_buf(args[2], 0, (size_t)n_bits, 1, "rx_xor_llr_q4", &xor_buf) < 0) {
        PyBuffer_Release(&tgt_buf);
        return NULL;
    }
    if (acquire_byte_buf(args[3], 0, n_bytes, 0, "partner_codeword", &cw_buf) < 0) {
        PyBuffer_Release(&xor_buf);
        PyBuffer_Release(&tgt_buf);
        return NULL;
    }
    if ((size_t)cw_buf.len < n_bytes) {
        PyBuffer_Release(&cw_buf);
        PyBuffer_Release(&xor_buf);
        PyBuffer_Release(&tgt_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "partner_codeword");
    }
    if (acquire_i8_or_u8_buf(args[4], 1, (size_t)n_bits, 1, "out_llr_q4", &out_buf) < 0) {
        PyBuffer_Release(&cw_buf);
        PyBuffer_Release(&xor_buf);
        PyBuffer_Release(&tgt_buf);
        return NULL;
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.combine_xor_q4(
        n_bits,
        (const int8_t *)tgt_buf.buf,
        (const int8_t *)xor_buf.buf,
        (const uint8_t *)cw_buf.buf,
        (int8_t *)out_buf.buf);
    Py_END_ALLOW_THREADS
    PyBuffer_Release(&out_buf);
    PyBuffer_Release(&cw_buf);
    PyBuffer_Release(&xor_buf);
    PyBuffer_Release(&tgt_buf);
    return finish_status(st, 1);
}

/* fec_glare_filter_fast(raw_q3_buf, sat_mask_or_none, count_or_none, out_buf) */
static PyObject *py_fec_glare_filter_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 4) {
        PyErr_SetString(PyExc_TypeError, "fec_glare_filter_fast expects 4 arguments");
        return NULL;
    }
    Py_buffer raw_buf, mask_buf, out_buf;
    int has_mask = 0;
    size_t count = 0u;
    if (args[2] == Py_None) {
        if (acquire_typed_buf_ex(args[0], 0, 'h', 2u, 0u, 0, 1, "raw_samples_q3", &raw_buf) < 0) return NULL;
        count = (size_t)raw_buf.len / 2u;
    } else {
        if (parse_size_strict(args[2], &count, "count") < 0) return NULL;
        if (acquire_typed_buf_ex(args[0], 0, 'h', 2u, count, 0, 1, "raw_samples_q3", &raw_buf) < 0) return NULL;
        if ((size_t)raw_buf.len / 2u < count) {
            PyBuffer_Release(&raw_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "raw_samples_q3");
        }
    }
    if (args[1] != Py_None) {
        const size_t req_mask = (count + 7u) >> 3u;
        if (acquire_byte_buf(args[1], 0, req_mask, 0, "sat_mask", &mask_buf) < 0) {
            PyBuffer_Release(&raw_buf);
            return NULL;
        }
        if ((size_t)mask_buf.len < req_mask) {
            PyBuffer_Release(&mask_buf);
            PyBuffer_Release(&raw_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "sat_mask");
        }
        has_mask = 1;
    }
    if (acquire_i8_or_u8_buf(args[3], 1, count, 1, "out_llr_q4", &out_buf) < 0) {
        if (has_mask) PyBuffer_Release(&mask_buf);
        PyBuffer_Release(&raw_buf);
        return NULL;
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.glare_filter_q4(
        (const int16_t *)raw_buf.buf,
        has_mask ? (const uint8_t *)mask_buf.buf : NULL,
        count,
        (int8_t *)out_buf.buf);
    Py_END_ALLOW_THREADS
    PyBuffer_Release(&out_buf);
    if (has_mask) PyBuffer_Release(&mask_buf);
    PyBuffer_Release(&raw_buf);
    return finish_status(st, 1);
}

/* fec_glare_filter_quads224_fast(raw_q3_buf, sat_lsb_or_none, valid_symbols_or_none, out_buf) */
static PyObject *py_fec_glare_filter_quads224_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 4) {
        PyErr_SetString(PyExc_TypeError, "fec_glare_filter_quads224_fast expects 4 arguments");
        return NULL;
    }
    Py_buffer raw_buf, sat_buf, out_buf;
    int has_sat = 0;
    uint32_t valid_symbols = 0u;
    if (args[2] == Py_None) {
        if (acquire_typed_buf_ex(args[0], 0, 'h', 2u, 0u, 0, 1, "raw_q3", &raw_buf) < 0) return NULL;
        const size_t n_elems = (size_t)raw_buf.len / 2u;
        if (n_elems < 4u || n_elems > 224u || (n_elems & 3u) != 0u) {
            PyBuffer_Release(&raw_buf);
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "valid_symbols");
        }
        valid_symbols = (uint32_t)n_elems;
    } else {
        if (parse_u32_strict(args[2], &valid_symbols, "valid_symbols") < 0) return NULL;
        if (valid_symbols < 4u || valid_symbols > 224u || (valid_symbols & 3u) != 0u) {
            return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "valid_symbols");
        }
        if (acquire_typed_buf_ex(args[0], 0, 'h', 2u, (size_t)valid_symbols, 0, 1, "raw_q3", &raw_buf) < 0) return NULL;
        if ((size_t)raw_buf.len / 2u < (size_t)valid_symbols) {
            PyBuffer_Release(&raw_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "raw_q3");
        }
    }
    if (args[1] != Py_None) {
        const size_t req_sat = ((size_t)valid_symbols + 7u) >> 3u;
        if (acquire_byte_buf(args[1], 0, req_sat, 0, "sat_lsb", &sat_buf) < 0) {
            PyBuffer_Release(&raw_buf);
            return NULL;
        }
        if ((size_t)sat_buf.len < req_sat) {
            PyBuffer_Release(&sat_buf);
            PyBuffer_Release(&raw_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "sat_lsb");
        }
        has_sat = 1;
    }
    if (acquire_i8_or_u8_buf(args[3], 1, (size_t)valid_symbols, 1, "out_q4", &out_buf) < 0) {
        if (has_sat) PyBuffer_Release(&sat_buf);
        PyBuffer_Release(&raw_buf);
        return NULL;
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.glare_filter_quads224_q4(
        (const int16_t *)raw_buf.buf,
        has_sat ? (const uint8_t *)sat_buf.buf : NULL,
        valid_symbols,
        (int8_t *)out_buf.buf);
    Py_END_ALLOW_THREADS
    PyBuffer_Release(&out_buf);
    if (has_sat) PyBuffer_Release(&sat_buf);
    PyBuffer_Release(&raw_buf);
    return finish_status(st, 1);
}

/* fec_sip40_seal_fast(n_bits, k_bits, frame_id, mac_key, whiten_key, payload, out_framed) */
static PyObject *py_fec_sip40_seal_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 7) {
        PyErr_SetString(PyExc_TypeError, "fec_sip40_seal_fast expects 7 arguments");
        return NULL;
    }
    uint32_t n_bits = 0u, k_bits = 0u, frame_id = 0u;
    if (parse_u32_strict(args[0], &n_bits, "n_bits") < 0) return NULL;
    if (parse_u32_strict(args[1], &k_bits, "k_bits") < 0) return NULL;
    if (parse_u32_strict(args[2], &frame_id, "frame_id") < 0) return NULL;
    if (!g_fec_fn.params_valid(n_bits, k_bits) || k_bits <= BOBCAT_SIP40_TAG_BITS) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "bobcat_sip40_seal requires valid (n_bits, k_bits) with k_bits >= 41");
    }
    const size_t pay_bytes = bobcat_packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS);
    const size_t frm_bytes = bobcat_packed_bytes(k_bits);
    Py_buffer mk_buf, wk_buf, pay_buf, out_buf;
    if (acquire_byte_buf(args[3], 0, 16u, 1, "mac_key", &mk_buf) < 0) return NULL;
    if (acquire_byte_buf(args[4], 0, 16u, 1, "whiten_key", &wk_buf) < 0) {
        PyBuffer_Release(&mk_buf);
        return NULL;
    }
    if (acquire_byte_buf(args[5], 0, pay_bytes, 0, "payload", &pay_buf) < 0) {
        PyBuffer_Release(&wk_buf);
        PyBuffer_Release(&mk_buf);
        return NULL;
    }
    if ((size_t)pay_buf.len < pay_bytes) {
        PyBuffer_Release(&pay_buf);
        PyBuffer_Release(&wk_buf);
        PyBuffer_Release(&mk_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "payload");
    }
    if (acquire_byte_buf(args[6], 1, frm_bytes, 0, "framed_msg_out", &out_buf) < 0) {
        PyBuffer_Release(&pay_buf);
        PyBuffer_Release(&wk_buf);
        PyBuffer_Release(&mk_buf);
        return NULL;
    }
    if ((size_t)out_buf.len < frm_bytes) {
        PyBuffer_Release(&out_buf);
        PyBuffer_Release(&pay_buf);
        PyBuffer_Release(&wk_buf);
        PyBuffer_Release(&mk_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "framed_msg_out");
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.sip40_seal(
        n_bits, k_bits, frame_id,
        (const uint8_t *)mk_buf.buf,
        (const uint8_t *)wk_buf.buf,
        (const uint8_t *)pay_buf.buf,
        (uint8_t *)out_buf.buf);
    Py_END_ALLOW_THREADS
    PyBuffer_Release(&out_buf);
    PyBuffer_Release(&pay_buf);
    PyBuffer_Release(&wk_buf);
    PyBuffer_Release(&mk_buf);
    return finish_status(st, 1);
}

/* fec_sip40_open_fast(n_bits, k_bits, frame_id, mac_key, whiten_key, framed, out_payload_or_none, raise_flag) */
static PyObject *py_fec_sip40_open_fast(PyObject *Py_UNUSED(self), PyObject *const *args, Py_ssize_t nargs) {
    if (ensure_fec_bound() < 0) return NULL;
    if (nargs != 8) {
        PyErr_SetString(PyExc_TypeError, "fec_sip40_open_fast expects 8 arguments");
        return NULL;
    }
    uint32_t n_bits = 0u, k_bits = 0u, frame_id = 0u, raise_flag = 1u;
    if (parse_u32_strict(args[0], &n_bits, "n_bits") < 0) return NULL;
    if (parse_u32_strict(args[1], &k_bits, "k_bits") < 0) return NULL;
    if (parse_u32_strict(args[2], &frame_id, "frame_id") < 0) return NULL;
    if (parse_u32_strict(args[7], &raise_flag, "raise_flag") < 0) return NULL;
    if (!g_fec_fn.params_valid(n_bits, k_bits) || k_bits <= BOBCAT_SIP40_TAG_BITS) {
        return raise_bobcat_status(BOBCAT_ERR_INVALID_ARG, "bobcat_sip40_open requires valid (n_bits, k_bits) with k_bits >= 41");
    }
    const size_t pay_bytes = bobcat_packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS);
    const size_t frm_bytes = bobcat_packed_bytes(k_bits);
    Py_buffer mk_buf, wk_buf, frm_buf, out_buf;
    int has_out = 0;
    if (acquire_byte_buf(args[3], 0, 16u, 1, "mac_key", &mk_buf) < 0) return NULL;
    if (acquire_byte_buf(args[4], 0, 16u, 1, "whiten_key", &wk_buf) < 0) {
        PyBuffer_Release(&mk_buf);
        return NULL;
    }
    if (acquire_byte_buf(args[5], 0, frm_bytes, 0, "framed_msg", &frm_buf) < 0) {
        PyBuffer_Release(&wk_buf);
        PyBuffer_Release(&mk_buf);
        return NULL;
    }
    if ((size_t)frm_buf.len < frm_bytes) {
        PyBuffer_Release(&frm_buf);
        PyBuffer_Release(&wk_buf);
        PyBuffer_Release(&mk_buf);
        return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "framed_msg");
    }
    if (args[6] != Py_None) {
        if (acquire_byte_buf(args[6], 1, pay_bytes, 0, "payload_out", &out_buf) < 0) {
            PyBuffer_Release(&frm_buf);
            PyBuffer_Release(&wk_buf);
            PyBuffer_Release(&mk_buf);
            return NULL;
        }
        if ((size_t)out_buf.len < pay_bytes) {
            PyBuffer_Release(&out_buf);
            PyBuffer_Release(&frm_buf);
            PyBuffer_Release(&wk_buf);
            PyBuffer_Release(&mk_buf);
            return raise_bobcat_status(BOBCAT_ERR_BUFFER_TOO_SMALL, "payload_out");
        }
        has_out = 1;
    }
    bobcat_status_t st;
    Py_BEGIN_ALLOW_THREADS
    st = g_fec_fn.sip40_open(
        n_bits, k_bits, frame_id,
        (const uint8_t *)mk_buf.buf,
        (const uint8_t *)wk_buf.buf,
        (const uint8_t *)frm_buf.buf,
        has_out ? (uint8_t *)out_buf.buf : NULL);
    Py_END_ALLOW_THREADS
    if (has_out) PyBuffer_Release(&out_buf);
    PyBuffer_Release(&frm_buf);
    PyBuffer_Release(&wk_buf);
    PyBuffer_Release(&mk_buf);
    return finish_status(st, (int)raise_flag);
}

static PyTypeObject NativeFecDiagType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.FecDiag",
    .tp_basicsize = sizeof(NativeFecDiagObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Reusable 24-byte BOBCAT_2.0 Bit-FEC decode diagnostics record.",
    .tp_getset = NativeFecDiag_getset,
    .tp_init = (initproc)NativeFecDiag_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeSip40VerifierType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.Sip40Verifier",
    .tp_basicsize = sizeof(NativeSip40VerifierObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Pure-C zero-allocation GIL-released SipHash-40 verifier for BOBCAT_2.0 decode_soft / decode_hard.",
    .tp_getset = NativeSip40Verifier_getset,
    .tp_init = (initproc)NativeSip40Verifier_init,
    .tp_new = PyType_GenericNew,
};

/* --------------------------------------------------------------------------
 * Type definitions & module initialization
 * -------------------------------------------------------------------------- */

static PyTypeObject NativeContextType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.NativeContext",
    .tp_basicsize = sizeof(NativeContextObj),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)NativeContext_dealloc,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Thread-safe immutable BOBCAT_SOFT_DECISION_1.0 execution context.",
    .tp_methods = NativeContext_methods,
    .tp_getset = NativeContext_getset,
    .tp_init = (initproc)NativeContext_init,
    .tp_new = NativeContext_new,
};

static PyTypeObject NativeWorkspaceType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.NativeWorkspace",
    .tp_basicsize = sizeof(NativeWorkspaceObj),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)NativeWorkspace_dealloc,
    .tp_as_buffer = &NativeWorkspace_as_buffer,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Reusable 64-byte-aligned native workspace with mutex serialization and diagnostics.",
    .tp_methods = NativeWorkspace_methods,
    .tp_getset = NativeWorkspace_getset,
    .tp_init = (initproc)NativeWorkspace_init,
    .tp_new = NativeWorkspace_new,
};

static PyTypeObject NativeChannelModelType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.ChannelModel",
    .tp_basicsize = sizeof(NativeChannelModelObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "4-byte BOBCAT_SOFT_DECISION_1.0 channel variance model (sigma^2 in Q20).",
    .tp_methods = NativeChannelModel_methods,
    .tp_getset = NativeChannelModel_getset,
    .tp_init = (initproc)NativeChannelModel_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeVerifyPolicyType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.VerifyPolicy",
    .tp_basicsize = sizeof(NativeVerifyPolicyObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "40-byte BOBCAT_SOFT_DECISION_1.0 verification policy.",
    .tp_methods = NativeVerifyPolicy_methods,
    .tp_getset = NativeVerifyPolicy_getset,
    .tp_init = (initproc)NativeVerifyPolicy_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeVerifyResultType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.VerifyResult",
    .tp_basicsize = sizeof(NativeVerifyResultObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Reusable 32-byte BOBCAT_SOFT_DECISION_1.0 verification report.",
    .tp_getset = NativeVerifyResult_getset,
    .tp_init = (initproc)NativeVerifyResult_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeHardResultType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.HardResult",
    .tp_basicsize = sizeof(NativeHardResultObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Reusable 20-byte BOBCAT_SOFT_DECISION_1.0 hard bounded-distance / erasure decode report.",
    .tp_getset = NativeHardResult_getset,
    .tp_init = (initproc)NativeHardResult_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeResultType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.SoftResult",
    .tp_basicsize = sizeof(NativeResultObj),
    .tp_itemsize = 0,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Reusable 64-byte BOBCAT_SOFT_DECISION_1.0 verified soft-decision decode report.",
    .tp_getset = NativeResult_getset,
    .tp_init = (initproc)NativeResult_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeShortBatchResultType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.ShortBatchResult",
    .tp_basicsize = sizeof(NativeShortBatchResultObj),
    .tp_itemsize = 0,
    .tp_as_mapping = &NativeShortBatchResult_as_mapping,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "Reusable 80-byte BOBCAT_SOFT_DECISION_1.0 multi-hypothesis short-code batch report.",
    .tp_methods = NativeShortBatchResult_methods,
    .tp_getset = NativeShortBatchResult_getset,
    .tp_init = (initproc)NativeShortBatchResult_init,
    .tp_new = PyType_GenericNew,
};

static PyTypeObject NativeVaraStateType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.NativeVaraState",
    .tp_basicsize = sizeof(NativeVaraStateObj),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)NativeVaraState_dealloc,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = "64-byte-aligned VARA-HF incremental redundancy combining state.",
    .tp_methods = NativeVaraState_methods,
    .tp_getset = NativeVaraState_getset,
};

static PyTypeObject NativePlanType = {
    PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "bobcat._libbobcat_ext.NativePlan",
    .tp_basicsize = sizeof(NativePlanObj),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)NativePlan_dealloc,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = "Thread-safe immutable 64-byte-aligned BOBCAT_SOFT_DECISION_1.0 compiled codec plan.",
    .tp_methods = NativePlan_methods,
    .tp_getset = NativePlan_getset,
};

static PyMethodDef ext_methods[] = {
    {"_bind_fn_table", py_bind_fn_table, METH_VARARGS, "Bind 67 BOBCAT_SOFT_DECISION_1.0 C function pointers."},
    {"_bind_fec_fn_table", py_bind_fec_fn_table, METH_VARARGS, "Bind 26 BOBCAT_2.0 Bit-FEC C function pointers."},
    {"fec_encode_fast", (PyCFunction)(void (*)(void))py_fec_encode_fast, METH_FASTCALL, "Zero-alloc bobcat_encode."},
    {"fec_decode_fast", (PyCFunction)(void (*)(void))py_fec_decode_fast, METH_FASTCALL, "Zero-alloc bobcat_decode_soft / bobcat_decode_hard."},
    {"fec_boxplus_array_fast", (PyCFunction)(void (*)(void))py_fec_boxplus_array_fast, METH_FASTCALL, "Zero-alloc bobcat_boxplus_q4_array."},
    {"fec_combine_xor_fast", (PyCFunction)(void (*)(void))py_fec_combine_xor_fast, METH_FASTCALL, "Zero-alloc bobcat_combine_xor_q4."},
    {"fec_glare_filter_fast", (PyCFunction)(void (*)(void))py_fec_glare_filter_fast, METH_FASTCALL, "Zero-alloc bobcat_glare_filter_q4."},
    {"fec_glare_filter_quads224_fast", (PyCFunction)(void (*)(void))py_fec_glare_filter_quads224_fast, METH_FASTCALL, "Zero-alloc bobcat_glare_filter_quads224_q4."},
    {"fec_sip40_seal_fast", (PyCFunction)(void (*)(void))py_fec_sip40_seal_fast, METH_FASTCALL, "Zero-alloc bobcat_sip40_seal."},
    {"fec_sip40_open_fast", (PyCFunction)(void (*)(void))py_fec_sip40_open_fast, METH_FASTCALL, "Zero-alloc bobcat_sip40_open."},
    {"quantize_fast", (PyCFunction)(void (*)(void))py_quantize_fast, METH_FASTCALL, "Zero-alloc bobcat_quantize."},
    {"llr_accumulate_fast", (PyCFunction)(void (*)(void))py_llr_accumulate_fast, METH_FASTCALL, "Zero-alloc bobcat_llr_accumulate."},
    {"llr_finalize_i8_fast", (PyCFunction)(void (*)(void))py_llr_finalize_i8_fast, METH_FASTCALL, "Zero-alloc bobcat_llr_finalize_i8."},
    {"qr_header_encode_fast", (PyCFunction)(void (*)(void))py_qr_header_encode_fast, METH_FASTCALL, "Zero-alloc QR header encode via bobcat_golay_short_encode."},
    {"short_decode_batch_fast", (PyCFunction)(void (*)(void))py_short_decode_batch_fast, METH_FASTCALL, "Zero-alloc bobcat_short_decode_batch."},
    {"verify_fast", (PyCFunction)(void (*)(void))py_verify_fast, METH_FASTCALL, "Zero-alloc bobcat_verify."},
    {"encode_fast", (PyCFunction)(void (*)(void))py_encode_fast, METH_FASTCALL, "Zero-alloc byte-span encoder."},
    {"decode_hard_fast", (PyCFunction)(void (*)(void))py_decode_hard_fast, METH_FASTCALL, "Zero-alloc hard decoder."},
    {"decode_soft_fast", (PyCFunction)(void (*)(void))py_decode_soft_fast, METH_FASTCALL, "Zero-alloc soft decoder."},
    {"vara_state_create", (PyCFunction)(void (*)(void))py_vara_state_create, METH_FASTCALL, "Create aligned VARA-HF state with pinned VerifyPolicy."},
    {"vara_qrn_fast", (PyCFunction)(void (*)(void))py_vara_qrn_fast, METH_FASTCALL, "Zero-alloc bobcat_vara_hf_qrn."},
    {"vara_op_fast", (PyCFunction)(void (*)(void))py_vara_op_fast, METH_FASTCALL, "Zero-alloc VARA-HF operations."},
    {"plan_create", (PyCFunction)(void (*)(void))py_plan_create, METH_FASTCALL, "Compile immutable bobcat_plan_t."},
    {"plan_encode_fast", (PyCFunction)(void (*)(void))py_plan_encode_fast, METH_FASTCALL, "Zero-alloc bobcat_plan_encode."},
    {"plan_decode_fast", (PyCFunction)(void (*)(void))py_plan_decode_fast, METH_FASTCALL, "Zero-alloc bobcat_plan_decode."},
    {"plan_decode_soft_fast", (PyCFunction)(void (*)(void))py_plan_decode_soft_fast, METH_FASTCALL, "Zero-alloc bobcat_plan_decode_soft."},
    {NULL, NULL, 0, NULL}
};

static struct PyModuleDef ext_module = {
    PyModuleDef_HEAD_INIT,
    .m_name = "bobcat._libbobcat_ext",
    .m_doc = "Baseline-ISA zero-allocation CPython bridge for BOBCAT_2.0 & BOBCAT_SOFT_DECISION_1.0.",
    .m_size = -1,
    .m_methods = ext_methods,
};

PyMODINIT_FUNC PyInit__libbobcat_ext(void) {
#if !defined(_WIN32)
    int once_rc = pthread_once(&g_atfork_once, bc_register_atfork_once);
    int af_err = __atomic_load_n(&g_atfork_err, __ATOMIC_ACQUIRE);
    if (once_rc != 0 || af_err != 0) {
        PyErr_Format(
            PyExc_RuntimeError,
            "bobcat: pthread_atfork registration failed (once=%d, atfork=%d)",
            once_rc,
            af_err);
        return NULL;
    }
#endif
    PyTypeObject *types[] = {
        &NativeContextType,
        &NativeWorkspaceType,
        &NativeChannelModelType,
        &NativeVerifyPolicyType,
        &NativeVerifyResultType,
        &NativeHardResultType,
        &NativeResultType,
        &NativeShortBatchResultType,
        &NativeVaraStateType,
        &NativePlanType,
        &NativeFecDiagType,
        &NativeSip40VerifierType,
    };
    for (size_t i = 0u; i < sizeof(types) / sizeof(types[0]); ++i) {
        if (PyType_Ready(types[i]) < 0) {
            return NULL;
        }
    }

    PyObject *m = PyModule_Create(&ext_module);
    if (m == NULL) {
        return NULL;
    }
    const char *names[] = {
        "NativeContext",
        "Workspace",
        "ChannelModel",
        "VerifyPolicy",
        "VerifyResult",
        "HardResult",
        "SoftResult",
        "ShortBatchResult",
        "NativeVaraState",
        "NativePlan",
        "FecDiag",
        "Sip40Verifier",
    };
    for (size_t i = 0u; i < sizeof(types) / sizeof(types[0]); ++i) {
        Py_INCREF(types[i]);
        if (PyModule_AddObject(m, names[i], (PyObject *)types[i]) < 0) {
            Py_DECREF(types[i]);
            Py_DECREF(m);
            return NULL;
        }
    }
    Py_INCREF(&NativeResultType);
    if (PyModule_AddObject(m, "Result", (PyObject *)&NativeResultType) < 0) {
        Py_DECREF(&NativeResultType);
        Py_DECREF(m);
        return NULL;
    }

    if (g_int_ok == NULL || g_int_uncorrectable == NULL || g_int_rejected == NULL ||
        g_int_bad_state == NULL || g_int_budget == NULL) {
        PyObject *i_ok = PyLong_FromLong(0L);
        PyObject *i_unc = PyLong_FromLong((long)BOBCAT_ERR_UNCORRECTABLE);
        PyObject *i_rej = PyLong_FromLong((long)BOBCAT_ERR_REJECTED_UNVERIFIED);
        PyObject *i_bad = PyLong_FromLong((long)BOBCAT_ERR_BAD_STATE);
        PyObject *i_bud = PyLong_FromLong((long)BOBCAT_ERR_BUDGET_EXHAUSTED);
        if (i_ok == NULL || i_unc == NULL || i_rej == NULL || i_bad == NULL || i_bud == NULL) {
            Py_XDECREF(i_ok);
            Py_XDECREF(i_unc);
            Py_XDECREF(i_rej);
            Py_XDECREF(i_bad);
            Py_XDECREF(i_bud);
            Py_DECREF(m);
            return NULL;
        }
        g_int_ok = i_ok;
        g_int_uncorrectable = i_unc;
        g_int_rejected = i_rej;
        g_int_bad_state = i_bad;
        g_int_budget = i_bud;
    }
    return m;
}
