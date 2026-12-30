/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Checked 64-byte-aligned caller workspace bump cursor
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_ARENA_HPP
#define BOBCAT_CORE_ARENA_HPP

#include "bobcat/soft_decision.h"
#include "core/checked.hpp"

namespace bobcat {

struct ArenaCursor {
    uint8_t *base;
    size_t capacity;
    size_t offset;

    static inline bool init(ArenaCursor *out, bobcat_rw_t ws) noexcept {
        if (ws.data == nullptr || !is_aligned_ptr(ws.data, BOBCAT_WORKSPACE_ALIGN) ||
            !span_address_valid(ws.data, ws.bytes)) {
            return false;
        }
        out->base = static_cast<uint8_t *>(ws.data);
        out->capacity = ws.bytes;
        out->offset = 0u;
        return true;
    }

    inline size_t mark() const noexcept { return offset; }

    inline bool rewind(size_t saved) noexcept {
        if (saved > offset || (saved & 63u) != 0u) {
            return false;
        }
        offset = saved;
        return true;
    }

    template <typename T>
    inline T *alloc_array(size_t count) noexcept {
        size_t raw_bytes = 0;
        size_t aligned_bytes = 0;
        size_t next_off = 0;
        if (!checked_mul_size(count, sizeof(T), &raw_bytes) ||
            !round_up_64(raw_bytes, &aligned_bytes) ||
            !checked_add_size(offset, aligned_bytes, &next_off) ||
            next_off > capacity) {
            return nullptr;
        }
        void *ptr = base + offset;
        offset = next_off;
        return static_cast<T *>(ptr);
    }
};

} // namespace bobcat

#endif // BOBCAT_CORE_ARENA_HPP
