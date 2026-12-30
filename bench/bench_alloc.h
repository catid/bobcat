/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef BOBCAT_BENCH_ALLOC_H
#define BOBCAT_BENCH_ALLOC_H

#include <stdint.h>
#include <stdlib.h>

/* Bionic only exports aligned_alloc starting at API 28. */
#if defined(__ANDROID__) && (!defined(__ANDROID_API__) || __ANDROID_API__ < 28)
#define BOBCAT_BENCH_HAS_ALIGNED_ALLOC 0
#else
#define BOBCAT_BENCH_HAS_ALIGNED_ALLOC 1
#endif

/* Keep C99 adapters and older Apple deployment targets on the POSIX API.
 * The entire rounded capacity can be initialized by the caller. */
static inline void *bench_alloc64(size_t bytes) {
    if (bytes > SIZE_MAX - 63u) return NULL;
    const size_t cap = bytes == 0u ? 64u : (bytes + 63u) & ~(size_t)63u;
    void *ptr = NULL;
    return posix_memalign(&ptr, 64u, cap) == 0 ? ptr : NULL;
}

#endif
