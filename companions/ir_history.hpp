// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <bobcat/bobcat_ir_harq.h>
#include <cstring>

namespace bobcat::ir_detail {

// One history covers the base frame, the punctured mother word and the
// parity-assisted retry. Keep the stride fixed even on a malformed proposal.
struct History {
    static constexpr unsigned limit = 3 * BOBCAT_DEFAULT_VERIFY_CALLS;
    bobcat_verify_fn fn;
    void *ctx;
    uint8_t *seen;
    unsigned bytes;
    unsigned used = 0;

    static bool offer(const uint8_t *m, uint32_t k, void *opaque) {
        auto &g = *static_cast<History *>(opaque);
        if (k != 8 * g.bytes || g.used >= limit) return false;
        for (unsigned j = 0; j < g.used; ++j)
            if (!std::memcmp(g.seen + j * g.bytes, m, g.bytes)) return false;
        std::memcpy(g.seen + g.used * g.bytes, m, g.bytes);
        ++g.used;
        return g.fn(m, k, g.ctx);
    }
};

} // namespace bobcat::ir_detail
