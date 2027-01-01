// Bobcat 2.0 public OSD transcript for native and WebAssembly byte comparisons.
// SPDX-License-Identifier: BSD-3-Clause
#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include <stdint.h>
#include <string.h>
#ifndef __wasm__
#include <stdio.h>
#endif

namespace {
struct Mode {
    uint32_t profile, n, k, order, calibrated_trials;
};
constexpr Mode modes[] = {{BOBCAT_OSD_QR1H, 208, 72, 2, 2629},    {BOBCAT_OSD_QR1H, 208, 72, 3, 0},
                          {BOBCAT_OSD_QR2H, 352, 128, 2, 8257},   {BOBCAT_OSD_IL2P15, 120, 104, 2, 5461},
                          {BOBCAT_OSD_EBCH128, 128, 64, 2, 2081}, {BOBCAT_OSD_EBCH128, 128, 64, 3, 43745},
                          {BOBCAT_OSD_CUSTOM, 109, 37, 2, 0},     {BOBCAT_OSD_CUSTOM, 109, 37, 3, 0}};

// All tested targets are little endian. Require a dense record with no pointers or padding.
struct Record {
    uint32_t profile, order, calibrated, frame;
    int32_t status;
    uint8_t wire[44], decoded[16];
    bobcat_soft_result_t report, diag;
};
static_assert(sizeof(bobcat_soft_result_t) == 64 && sizeof(Record) == 208);
constexpr uint32_t frames = 128;
Record records[13 * frames];
alignas(64) uint8_t ws[131072];

uint64_t next(uint64_t &s) {
    uint64_t z = (s += UINT64_C(0x9e3779b97f4a7c15));
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

bool staged(const Record &r) {
    for (auto b : r.decoded)
        if (b != 0xa5)
            return false;
    uint8_t poison[sizeof(r.report)];
    memset(poison, 0xa5, sizeof(poison));
    return memcmp(&r.report, poison, sizeof(poison)) == 0;
}
} // namespace

extern "C" const uint8_t *report_data() {
    return reinterpret_cast<const uint8_t *>(records);
}

// Return zero on any contract violation. Include staged bytes in each rejected record.
extern "C" uint32_t report_probe(uint32_t isa) {
    if (isa < BOBCAT_ISA_SCALAR || isa > BOBCAT_ISA_WASM_SIMD128)
        return 0;
    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, static_cast<bobcat_isa_t>(isa), 0) != BOBCAT_OK || ctx.active_isa != isa)
        return 0;
    uint8_t matrix[37][14] = {};
    uint64_t state = 146000000;
    for (unsigned r = 0; r < 37; ++r) {
        matrix[r][r / 8] |= 128u >> (r % 8);
        for (unsigned i = 37; i < 109; ++i)
            if (next(state) & 1)
                matrix[r][i / 8] |= 128u >> (i % 8);
    }
    int16_t reference[24];
    for (auto &x : reference)
        x = 1024;
    unsigned count = 0;
    for (auto m : modes) {
        bobcat_osd_params_t p{m.profile, m.order, m.n, m.k, 0, {}};
        if (m.profile == BOBCAT_OSD_CUSTOM)
            p.generator = {matrix, sizeof(matrix)};
        const size_t bytes = (m.k + 7) / 8;
        size_t needed = 0;
        if (bobcat_osd_workspace_bytes(&p, &needed) != BOBCAT_OK || needed > sizeof(ws))
            return 0;
        for (unsigned calibrated = 0; calibrated <= (m.calibrated_trials != 0); ++calibrated) {
            bobcat_verify_policy_t pol{};
            if (bobcat_verify_policy_init(&pol) != BOBCAT_OK)
                return 0;
            if (calibrated) {
                pol.tail_mode = BOBCAT_TAIL_CELL;
                pol.odds_bits = 4;
                pol.calibration_id =
                    bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &pol);
                if (!pol.calibration_id)
                    return 0;
            }
            for (unsigned f = 0; f < frames; ++f) {
                if (count >= sizeof(records) / sizeof(Record))
                    return 0;
                Record &r = records[count++];
                r = {m.profile, m.order, calibrated, f, 0, {}, {}, {}, {}};
                memset(r.decoded, 0xa5, sizeof(r.decoded));
                memset(&r.report, 0xa5, sizeof(r.report));
                uint64_t seed = 146000001 + m.profile * frames + f;
                uint8_t msg[16];
                for (auto &b : msg)
                    b = static_cast<uint8_t>(next(seed));
                msg[0] |= 128;
                if (m.k % 8)
                    msg[bytes - 1] &= 0xffu << (8 - m.k % 8);
                if (bobcat_osd_encode(&ctx, &p, {msg, bytes}, {ws, needed}, {r.wire, (m.n + 7) / 8}) !=
                    BOBCAT_OK)
                    return 0;
                int16_t llr[352];
                for (unsigned i = 0; i < m.n; ++i) {
                    const unsigned a = static_cast<unsigned>(next(seed));
                    int mag = 256 * (1 + int(a % 8));
                    if (f % 8 == 0)
                        mag = 1024;
                    if (f % 8 == 1 || (f % 8 == 2 && (a & 16)))
                        mag = 0;
                    if (f % 8 == 3 && i < 12)
                        mag = 31000;
                    if (f % 8 == 4)
                        mag = 256;
                    if (f % 8 >= 5)
                        mag = 1 + int(a % 32000);
                    const bool flip = f % 8 >= 3 && (a >> 24) < (f % 8 == 7 ? 96u : 8u);
                    const bool bit = (r.wire[i / 8] & (128u >> (i % 8))) != 0;
                    llr[i] = static_cast<int16_t>(bit != flip ? -mag : mag);
                }
                bobcat_rx_t rx{};
                rx.data = {llr, m.n, 16};
                rx.policy = &pol;
                if (m.profile == BOBCAT_OSD_IL2P15)
                    rx.reference = {reference, 24, 16};
                auto decode = [&](const bobcat_osd_params_t &args) {
                    return bobcat_osd_decode(&ctx, &args, &rx, {ws, needed}, {r.decoded, bytes}, &r.report);
                };
                if (!f && !calibrated && m.order == 2) {
                    auto bad = p;
                    for (bad.order = m.k > 101 ? 3 : 4; bad.order <= 4; ++bad.order)
                        if (decode(bad) != BOBCAT_ERR_INVALID_ARG || !staged(r))
                            return 0;
                }
                r.status = decode(p);
                const auto diag = bobcat_workspace_soft_diag({ws, needed}, &r.diag);
                if (r.status == BOBCAT_OK) {
                    if (diag != BOBCAT_ERR_BAD_STATE || r.report.verify.accepted != 1 || f % 8 == 1)
                        return 0;
                    if (f % 8 == 0 && memcmp(r.decoded, msg, bytes))
                        return 0;
                } else if (r.status != BOBCAT_ERR_REJECTED_UNVERIFIED || !staged(r) || diag != BOBCAT_OK ||
                           r.diag.verify.accepted != 0 || (calibrated && f % 8 == 0))
                    return 0;
                const auto &result = r.status == BOBCAT_OK ? r.report : r.diag;
                if (f % 8 == 1 && (!(result.verify.flags & BOBCAT_V_TIE) || result.best_metric != 0 ||
                                   result.second_metric != 0))
                    return 0;
                if (calibrated && result.trials != m.calibrated_trials)
                    return 0;
            }
        }
    }
    return count * sizeof(Record) == sizeof(records) ? sizeof(records) : 0;
}

#ifndef __wasm__
int main(int argc, char **argv) {
    if (argc != 2 || argv[1][0] < '1' || argv[1][0] > '8' || argv[1][1])
        return 2;
    const uint32_t n = report_probe(static_cast<uint32_t>(argv[1][0] - '0'));
    return n && fwrite(report_data(), 1, n, stdout) == n && fflush(stdout) == 0 ? 0 : 1;
}
#endif
