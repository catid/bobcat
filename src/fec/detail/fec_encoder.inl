// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace bobcat::fec_detail {
namespace {
#include "fec_tbcc_wire.hpp"
#include "fec_plotkin32_wire.hpp"
#include "fec_multihub_ldpc_wire.hpp"

static bobcat_status_t encode_frame(int n, int k, const uint8_t *m, uint8_t *cw) noexcept {
    using namespace fec::short_wire;
    if (k == 1 || k == n) {
        if (k == 1)
            memset(cw, -int(m[0] & 1), (n + 7) / 8);
        else
            memcpy(cw, m, (n + 7) / 8);
        if (n % 8)
            cw[n / 8] &= (1 << (n % 8)) - 1;
    } else if (n <= 96) {
        uint64_t data[16];
        uint8_t tx[96];
        load_subblock_u64(m, 0, k, data);
        encode_single_block_u64(n, k, data, tx);
        memset(cw, 0, (n + 7) / 8);
        for (int i = 0; i < n; ++i)
            formula::set_bit_bytes(cw, i, tx[i]);
    } else if (k == n - 1) {
        int stride = formula::stride(n), pos = 0;
        unsigned sum = 0;
        memset(cw, 0, (n + 7) / 8);
        for (int i = 0; i < k; ++i) {
            unsigned bit = formula::bit_bytes(m, i);
            formula::set_bit_bytes(cw, pos, bit);
            sum ^= bit;
            if ((pos += stride) >= n)
                pos -= n;
        }
        formula::set_bit_bytes(cw, pos, sum);
    } else if (n <= 640) {
        tbcc::Compact w;
        w.init(n, k);
        w.encode(m, cw);
    } else if (n <= 2048) {
        plotkin_wire::Plan w;
        if (!make(w, n, k))
            return BOBCAT_ERR_INTERNAL;
        encode(w, m, cw);
    } else
        multihub::encode(n, k, m, cw);
    return BOBCAT_OK;
}
} // namespace
} // namespace bobcat::fec_detail
