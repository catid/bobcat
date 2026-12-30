/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared freestanding helpers for golay_short kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_GOLAY_SHORT_KERNELS_COMMON_HPP
#define BOBCAT_GOLAY_SHORT_KERNELS_COMMON_HPP

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "bobcat/soft_decision.h"
#include "golay/kernels.hpp"

#ifndef BOBCAT_GOLAY_KERN_NS
#define BOBCAT_GOLAY_KERN_NS golay_kern_default
#endif
namespace BOBCAT_GOLAY_KERN_NS {

static constexpr uint8_t kTurynHr8[8] = {
    0x00u, 0x1bu, 0x2du, 0x36u, 0x4eu, 0x55u, 0x63u, 0x78u,
};
static constexpr uint8_t kTurynTr8[8] = {
    0x00u, 0x1eu, 0x2bu, 0x35u, 0x47u, 0x59u, 0x6cu, 0x72u,
};
static constexpr uint8_t kTurynWireIdx24[24] = {
    11u, 17u, 16u, 23u, 12u, 22u, 20u, 18u,
    10u, 15u, 19u, 21u, 9u, 14u, 4u, 7u,
    5u, 8u, 0u, 13u, 1u, 6u, 3u, 2u,
};
static constexpr int32_t kTurynTNegMask64[64] = {
    0, 0, 0, 0, 0, 0, 0, 0,
    0, -1, 0, -1, 0, -1, 0, -1,
    0, 0, -1, -1, 0, 0, -1, -1,
    0, 0, -1, -1, -1, -1, 0, 0,
    0, 0, 0, 0, -1, -1, -1, -1,
    0, -1, -1, 0, -1, 0, 0, -1,
    0, -1, 0, -1, -1, 0, -1, 0,
    0, -1, -1, 0, 0, -1, -1, 0,
};
static constexpr uint32_t kTurynBlkCw24[768] = {
    0x000000u, 0x000001u, 0x000002u, 0x000003u, 0x000008u, 0x000009u, 0x00000au, 0x00000bu,
    0x000020u, 0x000021u, 0x000022u, 0x000023u, 0x000028u, 0x000029u, 0x00002au, 0x00002bu,
    0x000040u, 0x000041u, 0x000042u, 0x000043u, 0x000048u, 0x000049u, 0x00004au, 0x00004bu,
    0x000060u, 0x000061u, 0x000062u, 0x000063u, 0x000068u, 0x000069u, 0x00006au, 0x00006bu,
    0x000080u, 0x000081u, 0x000082u, 0x000083u, 0x000088u, 0x000089u, 0x00008au, 0x00008bu,
    0x0000a0u, 0x0000a1u, 0x0000a2u, 0x0000a3u, 0x0000a8u, 0x0000a9u, 0x0000aau, 0x0000abu,
    0x0000c0u, 0x0000c1u, 0x0000c2u, 0x0000c3u, 0x0000c8u, 0x0000c9u, 0x0000cau, 0x0000cbu,
    0x0000e0u, 0x0000e1u, 0x0000e2u, 0x0000e3u, 0x0000e8u, 0x0000e9u, 0x0000eau, 0x0000ebu,
    0x000800u, 0x000801u, 0x000802u, 0x000803u, 0x000808u, 0x000809u, 0x00080au, 0x00080bu,
    0x000820u, 0x000821u, 0x000822u, 0x000823u, 0x000828u, 0x000829u, 0x00082au, 0x00082bu,
    0x000840u, 0x000841u, 0x000842u, 0x000843u, 0x000848u, 0x000849u, 0x00084au, 0x00084bu,
    0x000860u, 0x000861u, 0x000862u, 0x000863u, 0x000868u, 0x000869u, 0x00086au, 0x00086bu,
    0x000880u, 0x000881u, 0x000882u, 0x000883u, 0x000888u, 0x000889u, 0x00088au, 0x00088bu,
    0x0008a0u, 0x0008a1u, 0x0008a2u, 0x0008a3u, 0x0008a8u, 0x0008a9u, 0x0008aau, 0x0008abu,
    0x0008c0u, 0x0008c1u, 0x0008c2u, 0x0008c3u, 0x0008c8u, 0x0008c9u, 0x0008cau, 0x0008cbu,
    0x0008e0u, 0x0008e1u, 0x0008e2u, 0x0008e3u, 0x0008e8u, 0x0008e9u, 0x0008eau, 0x0008ebu,
    0x001000u, 0x001001u, 0x001002u, 0x001003u, 0x001008u, 0x001009u, 0x00100au, 0x00100bu,
    0x001020u, 0x001021u, 0x001022u, 0x001023u, 0x001028u, 0x001029u, 0x00102au, 0x00102bu,
    0x001040u, 0x001041u, 0x001042u, 0x001043u, 0x001048u, 0x001049u, 0x00104au, 0x00104bu,
    0x001060u, 0x001061u, 0x001062u, 0x001063u, 0x001068u, 0x001069u, 0x00106au, 0x00106bu,
    0x001080u, 0x001081u, 0x001082u, 0x001083u, 0x001088u, 0x001089u, 0x00108au, 0x00108bu,
    0x0010a0u, 0x0010a1u, 0x0010a2u, 0x0010a3u, 0x0010a8u, 0x0010a9u, 0x0010aau, 0x0010abu,
    0x0010c0u, 0x0010c1u, 0x0010c2u, 0x0010c3u, 0x0010c8u, 0x0010c9u, 0x0010cau, 0x0010cbu,
    0x0010e0u, 0x0010e1u, 0x0010e2u, 0x0010e3u, 0x0010e8u, 0x0010e9u, 0x0010eau, 0x0010ebu,
    0x001800u, 0x001801u, 0x001802u, 0x001803u, 0x001808u, 0x001809u, 0x00180au, 0x00180bu,
    0x001820u, 0x001821u, 0x001822u, 0x001823u, 0x001828u, 0x001829u, 0x00182au, 0x00182bu,
    0x001840u, 0x001841u, 0x001842u, 0x001843u, 0x001848u, 0x001849u, 0x00184au, 0x00184bu,
    0x001860u, 0x001861u, 0x001862u, 0x001863u, 0x001868u, 0x001869u, 0x00186au, 0x00186bu,
    0x001880u, 0x001881u, 0x001882u, 0x001883u, 0x001888u, 0x001889u, 0x00188au, 0x00188bu,
    0x0018a0u, 0x0018a1u, 0x0018a2u, 0x0018a3u, 0x0018a8u, 0x0018a9u, 0x0018aau, 0x0018abu,
    0x0018c0u, 0x0018c1u, 0x0018c2u, 0x0018c3u, 0x0018c8u, 0x0018c9u, 0x0018cau, 0x0018cbu,
    0x0018e0u, 0x0018e1u, 0x0018e2u, 0x0018e3u, 0x0018e8u, 0x0018e9u, 0x0018eau, 0x0018ebu,
    0x000000u, 0x000004u, 0x000200u, 0x000204u, 0x080000u, 0x080004u, 0x080200u, 0x080204u,
    0x010000u, 0x010004u, 0x010200u, 0x010204u, 0x090000u, 0x090004u, 0x090200u, 0x090204u,
    0x000100u, 0x000104u, 0x000300u, 0x000304u, 0x080100u, 0x080104u, 0x080300u, 0x080304u,
    0x010100u, 0x010104u, 0x010300u, 0x010304u, 0x090100u, 0x090104u, 0x090300u, 0x090304u,
    0x000010u, 0x000014u, 0x000210u, 0x000214u, 0x080010u, 0x080014u, 0x080210u, 0x080214u,
    0x010010u, 0x010014u, 0x010210u, 0x010214u, 0x090010u, 0x090014u, 0x090210u, 0x090214u,
    0x000110u, 0x000114u, 0x000310u, 0x000314u, 0x080110u, 0x080114u, 0x080310u, 0x080314u,
    0x010110u, 0x010114u, 0x010310u, 0x010314u, 0x090110u, 0x090114u, 0x090310u, 0x090314u,
    0x004000u, 0x004004u, 0x004200u, 0x004204u, 0x084000u, 0x084004u, 0x084200u, 0x084204u,
    0x014000u, 0x014004u, 0x014200u, 0x014204u, 0x094000u, 0x094004u, 0x094200u, 0x094204u,
    0x004100u, 0x004104u, 0x004300u, 0x004304u, 0x084100u, 0x084104u, 0x084300u, 0x084304u,
    0x014100u, 0x014104u, 0x014300u, 0x014304u, 0x094100u, 0x094104u, 0x094300u, 0x094304u,
    0x004010u, 0x004014u, 0x004210u, 0x004214u, 0x084010u, 0x084014u, 0x084210u, 0x084214u,
    0x014010u, 0x014014u, 0x014210u, 0x014214u, 0x094010u, 0x094014u, 0x094210u, 0x094214u,
    0x004110u, 0x004114u, 0x004310u, 0x004314u, 0x084110u, 0x084114u, 0x084310u, 0x084314u,
    0x014110u, 0x014114u, 0x014310u, 0x014314u, 0x094110u, 0x094114u, 0x094310u, 0x094314u,
    0x002000u, 0x002004u, 0x002200u, 0x002204u, 0x082000u, 0x082004u, 0x082200u, 0x082204u,
    0x012000u, 0x012004u, 0x012200u, 0x012204u, 0x092000u, 0x092004u, 0x092200u, 0x092204u,
    0x002100u, 0x002104u, 0x002300u, 0x002304u, 0x082100u, 0x082104u, 0x082300u, 0x082304u,
    0x012100u, 0x012104u, 0x012300u, 0x012304u, 0x092100u, 0x092104u, 0x092300u, 0x092304u,
    0x002010u, 0x002014u, 0x002210u, 0x002214u, 0x082010u, 0x082014u, 0x082210u, 0x082214u,
    0x012010u, 0x012014u, 0x012210u, 0x012214u, 0x092010u, 0x092014u, 0x092210u, 0x092214u,
    0x002110u, 0x002114u, 0x002310u, 0x002314u, 0x082110u, 0x082114u, 0x082310u, 0x082314u,
    0x012110u, 0x012114u, 0x012310u, 0x012314u, 0x092110u, 0x092114u, 0x092310u, 0x092314u,
    0x006000u, 0x006004u, 0x006200u, 0x006204u, 0x086000u, 0x086004u, 0x086200u, 0x086204u,
    0x016000u, 0x016004u, 0x016200u, 0x016204u, 0x096000u, 0x096004u, 0x096200u, 0x096204u,
    0x006100u, 0x006104u, 0x006300u, 0x006304u, 0x086100u, 0x086104u, 0x086300u, 0x086304u,
    0x016100u, 0x016104u, 0x016300u, 0x016304u, 0x096100u, 0x096104u, 0x096300u, 0x096304u,
    0x006010u, 0x006014u, 0x006210u, 0x006214u, 0x086010u, 0x086014u, 0x086210u, 0x086214u,
    0x016010u, 0x016014u, 0x016210u, 0x016214u, 0x096010u, 0x096014u, 0x096210u, 0x096214u,
    0x006110u, 0x006114u, 0x006310u, 0x006314u, 0x086110u, 0x086114u, 0x086310u, 0x086314u,
    0x016110u, 0x016114u, 0x016310u, 0x016314u, 0x096110u, 0x096114u, 0x096310u, 0x096314u,
    0x000000u, 0x000400u, 0x020000u, 0x020400u, 0x100000u, 0x100400u, 0x120000u, 0x120400u,
    0x200000u, 0x200400u, 0x220000u, 0x220400u, 0x300000u, 0x300400u, 0x320000u, 0x320400u,
    0x008000u, 0x008400u, 0x028000u, 0x028400u, 0x108000u, 0x108400u, 0x128000u, 0x128400u,
    0x208000u, 0x208400u, 0x228000u, 0x228400u, 0x308000u, 0x308400u, 0x328000u, 0x328400u,
    0x800000u, 0x800400u, 0x820000u, 0x820400u, 0x900000u, 0x900400u, 0x920000u, 0x920400u,
    0xa00000u, 0xa00400u, 0xa20000u, 0xa20400u, 0xb00000u, 0xb00400u, 0xb20000u, 0xb20400u,
    0x808000u, 0x808400u, 0x828000u, 0x828400u, 0x908000u, 0x908400u, 0x928000u, 0x928400u,
    0xa08000u, 0xa08400u, 0xa28000u, 0xa28400u, 0xb08000u, 0xb08400u, 0xb28000u, 0xb28400u,
    0x400000u, 0x400400u, 0x420000u, 0x420400u, 0x500000u, 0x500400u, 0x520000u, 0x520400u,
    0x600000u, 0x600400u, 0x620000u, 0x620400u, 0x700000u, 0x700400u, 0x720000u, 0x720400u,
    0x408000u, 0x408400u, 0x428000u, 0x428400u, 0x508000u, 0x508400u, 0x528000u, 0x528400u,
    0x608000u, 0x608400u, 0x628000u, 0x628400u, 0x708000u, 0x708400u, 0x728000u, 0x728400u,
    0xc00000u, 0xc00400u, 0xc20000u, 0xc20400u, 0xd00000u, 0xd00400u, 0xd20000u, 0xd20400u,
    0xe00000u, 0xe00400u, 0xe20000u, 0xe20400u, 0xf00000u, 0xf00400u, 0xf20000u, 0xf20400u,
    0xc08000u, 0xc08400u, 0xc28000u, 0xc28400u, 0xd08000u, 0xd08400u, 0xd28000u, 0xd28400u,
    0xe08000u, 0xe08400u, 0xe28000u, 0xe28400u, 0xf08000u, 0xf08400u, 0xf28000u, 0xf28400u,
    0x040000u, 0x040400u, 0x060000u, 0x060400u, 0x140000u, 0x140400u, 0x160000u, 0x160400u,
    0x240000u, 0x240400u, 0x260000u, 0x260400u, 0x340000u, 0x340400u, 0x360000u, 0x360400u,
    0x048000u, 0x048400u, 0x068000u, 0x068400u, 0x148000u, 0x148400u, 0x168000u, 0x168400u,
    0x248000u, 0x248400u, 0x268000u, 0x268400u, 0x348000u, 0x348400u, 0x368000u, 0x368400u,
    0x840000u, 0x840400u, 0x860000u, 0x860400u, 0x940000u, 0x940400u, 0x960000u, 0x960400u,
    0xa40000u, 0xa40400u, 0xa60000u, 0xa60400u, 0xb40000u, 0xb40400u, 0xb60000u, 0xb60400u,
    0x848000u, 0x848400u, 0x868000u, 0x868400u, 0x948000u, 0x948400u, 0x968000u, 0x968400u,
    0xa48000u, 0xa48400u, 0xa68000u, 0xa68400u, 0xb48000u, 0xb48400u, 0xb68000u, 0xb68400u,
    0x440000u, 0x440400u, 0x460000u, 0x460400u, 0x540000u, 0x540400u, 0x560000u, 0x560400u,
    0x640000u, 0x640400u, 0x660000u, 0x660400u, 0x740000u, 0x740400u, 0x760000u, 0x760400u,
    0x448000u, 0x448400u, 0x468000u, 0x468400u, 0x548000u, 0x548400u, 0x568000u, 0x568400u,
    0x648000u, 0x648400u, 0x668000u, 0x668400u, 0x748000u, 0x748400u, 0x768000u, 0x768400u,
    0xc40000u, 0xc40400u, 0xc60000u, 0xc60400u, 0xd40000u, 0xd40400u, 0xd60000u, 0xd60400u,
    0xe40000u, 0xe40400u, 0xe60000u, 0xe60400u, 0xf40000u, 0xf40400u, 0xf60000u, 0xf60400u,
    0xc48000u, 0xc48400u, 0xc68000u, 0xc68400u, 0xd48000u, 0xd48400u, 0xd68000u, 0xd68400u,
    0xe48000u, 0xe48400u, 0xe68000u, 0xe68400u, 0xf48000u, 0xf48400u, 0xf68000u, 0xf68400u,
};

static constexpr uint64_t kTurynGfniMat = 0x1e2f353b09122400ULL;

static constexpr uint32_t kTurynBlkFullMask24[3] = {
    kTurynBlkCw24[0u * 256u + 0xFFu],
    kTurynBlkCw24[1u * 256u + 0xFFu],
    kTurynBlkCw24[2u * 256u + 0xFFu],
};

[[maybe_unused]] static inline uint32_t pick_turyn_blk_branchless(
    uint32_t blk, uint32_t base_oct, int32_t w) noexcept {
    const uint32_t mp = kTurynBlkCw24[blk * 256u + base_oct];
    const uint32_t mn = mp ^ kTurynBlkFullMask24[blk];
    uint32_t m = (mn < mp) ? mn : mp;
    m = (w > 0) ? mp : m;
    m = (w < 0) ? mn : m;
    return m;
}

static constexpr int32_t kTurynTPrioBase[8] = {
    511, 495, 479, 463, 447, 431, 415, 399,
};
static constexpr int32_t kTurynBPrioSub[8] = {
    0, 128, 256, 384, 1, 129, 257, 385,
};

[[maybe_unused]] static inline uint32_t turyn_prio9(uint32_t a, uint32_t b, uint32_t t) noexcept {
    const uint32_t l = ((b & 3u) << 3u) | t;
    const uint32_t m = (a << 1u) | (b >> 2u);
    return ((31u - l) << 4u) | (15u - m);
}

[[maybe_unused]] static inline uint32_t turyn_tr_from_prio9(uint32_t prio) noexcept {
    const uint32_t l = 31u - ((prio >> 4u) & 31u);
    const uint32_t m = 15u - (prio & 15u);
    return ((m >> 1u) << 6u) | ((((m & 1u) << 2u) | (l >> 3u)) << 3u) | (l & 7u);
}

[[maybe_unused]] static inline void finalize_turyn_top1_w32(
    const int32_t *w3x64,
    int32_t top1_key,
    uint32_t base0_override,
    uint32_t base1_override,
    uint32_t base2_override,
    bool has_base_override,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    const uint32_t u1 = static_cast<uint32_t>(top1_key);
    const int32_t c1 = static_cast<int32_t>(u1 >> 10u);
    const uint32_t tr1 = turyn_tr_from_prio9(u1 & 511u);

    const uint32_t a1 = (tr1 >> 6u) & 7u;
    const uint32_t b1 = (tr1 >> 3u) & 7u;
    const uint32_t g1 = a1 ^ b1;
    const uint32_t t1 = tr1 & 7u;

    const int32_t w0 = w3x64[0u * 64u + a1 * 8u + t1];
    const int32_t w1 = w3x64[1u * 64u + b1 * 8u + t1];
    const int32_t w2 = w3x64[2u * 64u + g1 * 8u + t1];

    const uint32_t base0 = has_base_override ? base0_override : static_cast<uint32_t>(kTurynTr8[t1] ^ kTurynHr8[a1]);
    const uint32_t base1 = has_base_override ? base1_override : static_cast<uint32_t>(kTurynTr8[t1] ^ kTurynHr8[b1]);
    const uint32_t base2 = has_base_override ? base2_override : static_cast<uint32_t>(kTurynTr8[t1] ^ kTurynHr8[g1]);

    const uint32_t cw =
        pick_turyn_blk_branchless(0u, base0, w0) |
        pick_turyn_blk_branchless(1u, base1, w1) |
        pick_turyn_blk_branchless(2u, base2, w2);

    out_summary_u32[0] = cw;
    out_summary_u32[1] = tr1;
    out_summary_u32[2] = 0u;
    out_summary_u32[3] = 0u;
    out_metrics_s32[0] = c1;
    out_metrics_s32[1] = 0;
}

[[maybe_unused]] static inline uint32_t best_cw_for_triple_scalar(
    const int32_t *w3x64, uint32_t tr) noexcept {
    const uint32_t a = (tr >> 6u) & 7u;
    const uint32_t b = (tr >> 3u) & 7u;
    const uint32_t c = a ^ b;
    const uint32_t t = tr & 7u;

    const int32_t w0 = w3x64[0u * 64u + a * 8u + t];
    const int32_t w1 = w3x64[1u * 64u + b * 8u + t];
    const int32_t w2 = w3x64[2u * 64u + c * 8u + t];

    const uint32_t base0 = static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[a]);
    const uint32_t base1 = static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[b]);
    const uint32_t base2 = static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[c]);

    return pick_turyn_blk_branchless(0u, base0, w0) |
           pick_turyn_blk_branchless(1u, base1, w1) |
           pick_turyn_blk_branchless(2u, base2, w2);
}

[[maybe_unused]] __attribute__((noinline)) static uint64_t resolve_turyn_tie_scan(
    const int32_t *w3x64,
    int32_t target_corr) noexcept {
    uint32_t min1 = 0xFFFFFFFFu;
    uint32_t min2 = 0xFFFFFFFFu;

    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t tr = 0u; tr < 512u; ++tr) {
        const uint32_t a = (tr >> 6u) & 7u;
        const uint32_t b = (tr >> 3u) & 7u;
        const uint32_t c = a ^ b;
        const uint32_t t = tr & 7u;

        const int32_t w0 = w3x64[0u * 64u + a * 8u + t];
        const int32_t w1 = w3x64[1u * 64u + b * 8u + t];
        const int32_t w2 = w3x64[2u * 64u + c * 8u + t];
        const int32_t a0 = (w0 < 0) ? -w0 : w0;
        const int32_t a1 = (w1 < 0) ? -w1 : w1;
        const int32_t a2 = (w2 < 0) ? -w2 : w2;
        if (a0 + a1 + a2 != target_corr) {
            continue;
        }

        const uint32_t base0 = static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[a]);
        const uint32_t base1 = static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[b]);
        const uint32_t base2 = static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[c]);

        for (uint32_t s = 0u; s < 8u; ++s) {
            if ((s & 1u) == 0u && w0 < 0) { continue; }
            if ((s & 1u) != 0u && w0 > 0) { continue; }
            if ((s & 2u) == 0u && w1 < 0) { continue; }
            if ((s & 2u) != 0u && w1 > 0) { continue; }
            if ((s & 4u) == 0u && w2 < 0) { continue; }
            if ((s & 4u) != 0u && w2 > 0) { continue; }

            const uint32_t o0 = base0 ^ ((s & 1u) != 0u ? 0xFFu : 0u);
            const uint32_t o1 = base1 ^ ((s & 2u) != 0u ? 0xFFu : 0u);
            const uint32_t o2 = base2 ^ ((s & 4u) != 0u ? 0xFFu : 0u);
            const uint32_t cw =
                kTurynBlkCw24[0u * 256u + o0] |
                kTurynBlkCw24[1u * 256u + o1] |
                kTurynBlkCw24[2u * 256u + o2];
            if (cw < min1) {
                min2 = min1;
                min1 = cw;
            } else if (cw != min1 && cw < min2) {
                min2 = cw;
            }
        }
    }
    return (static_cast<uint64_t>(min2) << 32u) | static_cast<uint64_t>(min1);
}

[[maybe_unused]] static inline void scalar_turyn_core(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    for (uint32_t blk = 0u; blk < 3u; ++blk) {
        int32_t r[8][8];
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t u = 0u; u < 8u; ++u) {
            const int32_t v = static_cast<int32_t>(llr_q8_24[kTurynWireIdx24[blk * 8u + u]]);
            for (uint32_t t = 0u; t < 8u; ++t) {
                const int32_t m = kTurynTNegMask64[u * 8u + t];
                r[u][t] = (v ^ m) - m;
            }
        }

        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t t = 0u; t < 8u; ++t) {
            const int32_t s1_0 = r[0][t] + r[1][t];
            const int32_t s1_1 = r[0][t] - r[1][t];
            const int32_t s1_2 = r[2][t] + r[3][t];
            const int32_t s1_3 = r[2][t] - r[3][t];
            const int32_t s1_4 = r[4][t] + r[5][t];
            const int32_t s1_5 = r[4][t] - r[5][t];
            const int32_t s1_6 = r[6][t] + r[7][t];
            const int32_t s1_7 = r[6][t] - r[7][t];

            const int32_t s2_0 = s1_0 + s1_2;
            const int32_t s2_1 = s1_1 + s1_3;
            const int32_t s2_2 = s1_0 - s1_2;
            const int32_t s2_3 = s1_1 - s1_3;
            const int32_t s2_4 = s1_4 + s1_6;
            const int32_t s2_5 = s1_5 + s1_7;
            const int32_t s2_6 = s1_4 - s1_6;
            const int32_t s2_7 = s1_5 - s1_7;

            out_w3x64[blk * 64u + 0u * 8u + t] = s2_0 + s2_4;
            out_w3x64[blk * 64u + 1u * 8u + t] = s2_1 + s2_5;
            out_w3x64[blk * 64u + 2u * 8u + t] = s2_2 + s2_6;
            out_w3x64[blk * 64u + 3u * 8u + t] = s2_3 + s2_7;
            out_w3x64[blk * 64u + 4u * 8u + t] = s2_0 - s2_4;
            out_w3x64[blk * 64u + 5u * 8u + t] = s2_1 - s2_5;
            out_w3x64[blk * 64u + 6u * 8u + t] = s2_2 - s2_6;
            out_w3x64[blk * 64u + 7u * 8u + t] = s2_3 - s2_7;
        }
    }

    int32_t best1 = -1;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t a = 0u; a < 8u; ++a) {
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            for (uint32_t t = 0u; t < 8u; ++t) {
                const int32_t w0 = out_w3x64[0u * 64u + a * 8u + t];
                const int32_t w1 = out_w3x64[1u * 64u + b * 8u + t];
                const int32_t w2 = out_w3x64[2u * 64u + c * 8u + t];
                const int32_t abs0 = (w0 < 0) ? -w0 : w0;
                const int32_t abs1 = (w1 < 0) ? -w1 : w1;
                const int32_t abs2 = (w2 < 0) ? -w2 : w2;
                const int32_t key = static_cast<int32_t>(
                    (static_cast<uint32_t>(abs0 + abs1 + abs2) << 10u) | turyn_prio9(a, b, t));
                if (key > best1) {
                    best1 = key;
                }
            }
        }
    }

    finalize_turyn_top1_w32(out_w3x64, best1, 0u, 0u, 0u, false, out_summary_u32, out_metrics_s32);
}

[[maybe_unused]] static inline void scalar_acs_expand_range(
    const int32_t *cur, int32_t *nxt, uint8_t *surv,
    uint32_t start, uint32_t cur_sz, int32_t c0, int32_t c1) noexcept {
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = start; i < cur_sz; ++i) {
        const int32_t v = cur[i];
        nxt[i] = v + c0;
        surv[i] = 0u;
        nxt[i + cur_sz] = v + c1;
        surv[i + cur_sz] = 1u;
    }
}

[[maybe_unused]] static inline void scalar_acs_stay_range(
    const int32_t *cur, int32_t *nxt, uint8_t *surv,
    uint32_t start, uint32_t nxt_sz, uint32_t delta, int32_t c0, int32_t c1) noexcept {
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = start; i < nxt_sz; ++i) {
        const int32_t v0 = cur[i] + c0;
        const int32_t lane_word_1 = cur[i ^ delta] + c1;
        const bool p1 = (lane_word_1 < v0);
        nxt[i] = p1 ? lane_word_1 : v0;
        surv[i] = p1 ? 1u : 0u;
    }
}

[[maybe_unused]] static inline void scalar_acs_contract_range(
    const int32_t *cur, int32_t *nxt, uint8_t *surv,
    uint32_t start, uint32_t nxt_sz, int32_t c0, int32_t c1) noexcept {
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = start; i < nxt_sz; ++i) {
        const int32_t v0 = cur[i] + c0;
        const int32_t lane_word_1 = cur[i + nxt_sz] + c1;
        const bool p1 = (lane_word_1 < v0);
        nxt[i] = p1 ? lane_word_1 : v0;
        surv[i] = p1 ? 1u : 0u;
    }
}

[[maybe_unused]] static inline void scalar_acs_bridge(
    const int32_t *cur, int32_t *nxt, uint8_t *surv,
    uint32_t nxt_sz, const uint16_t *src0, const uint16_t *src1,
    int32_t c0, int32_t c1) noexcept {
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 0u; i < nxt_sz; ++i) {
        const int32_t v0 = cur[src0[i]] + c0;
        const int32_t lane_word_1 = cur[src1[i]] + c1;
        const bool p1 = (lane_word_1 < v0);
        nxt[i] = p1 ? lane_word_1 : v0;
        surv[i] = p1 ? 1u : 0u;
    }
}

[[maybe_unused]] static inline void traceback_syndrome_acs(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int32_t *fwd_layers,
    const uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8) noexcept {
    *out_best_disagree_q8 = fwd_layers[cut_offsets[n_steps]];
    uint32_t idx = 0u;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t rev = 0u; rev < n_steps; ++rev) {
        const uint32_t t = n_steps - 1u - rev;
        const uint8_t b = survivors[cut_offsets[t + 1u] + idx];
        out_bits_wire[order[t]] = b;
        const uint8_t op = step_ops[t];
        if (op == 0u) {
            idx = (b == 0u) ? idx : (idx - static_cast<uint32_t>(step_cur_sz[t]));
        } else if (op == 1u) {
            idx = (b == 0u) ? idx : (idx ^ static_cast<uint32_t>(step_delta[t]));
        } else if (op == 2u) {
            idx = (b == 0u) ? idx : (idx + static_cast<uint32_t>(step_nxt_sz[t]));
        } else {
            idx = (b == 0u) ? static_cast<uint32_t>(bridge_src0[idx])
                            : static_cast<uint32_t>(bridge_src1[idx]);
        }
    }
}


[[maybe_unused]] static inline void turyn_runner_up_base(
    int32_t *w3x64,
    uint32_t summary_flag16,
    uint32_t cw0_in,
    uint32_t tr_win,
    int32_t corr0,
    uint32_t *out_cw0,
    uint32_t *out_cw1,
    int32_t *out_corr1) noexcept {
    if (summary_flag16 != 0u) {
        const uint8_t *src_b = reinterpret_cast<const uint8_t *>(w3x64);
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (int i = 191; i >= 0; --i) {
            int16_t v16 = 0;
            memcpy(&v16, src_b + static_cast<size_t>(i) * sizeof(int16_t), sizeof(int16_t));
            w3x64[i] = static_cast<int32_t>(v16);
        }
    }

    auto abs_s32 = [](int32_t v) noexcept -> int32_t { return (v < 0) ? -v : v; };

    tr_win &= 511u;
    int32_t best_other_key = -1;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t a = 0u; a < 8u; ++a) {
        const int32_t *pa = w3x64 + 0u * 64u + a * 8u;
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t b = 0u; b < 8u; ++b) {
            const int32_t *pb = w3x64 + 1u * 64u + b * 8u;
            const int32_t *pc = w3x64 + 2u * 64u + (a ^ b) * 8u;
            const uint32_t tr_base = (a << 6u) | (b << 3u);
            #if defined(__clang__)
            #pragma clang loop vectorize(disable) unroll(disable)
            #endif
            for (uint32_t t = 0u; t < 8u; ++t) {
                const uint32_t tr = tr_base | t;
                if (tr == tr_win) {
                    continue;
                }
                const int32_t c_tr = abs_s32(pa[t]) + abs_s32(pb[t]) + abs_s32(pc[t]);
                const int32_t key = (c_tr << 10) | static_cast<int32_t>(turyn_prio9(a, b, t));
                if (key > best_other_key) {
                    best_other_key = key;
                }
            }
        }
    }

    const int32_t max_other_c = static_cast<int32_t>(static_cast<uint32_t>(best_other_key) >> 10u);
    if (max_other_c == corr0) {
        const uint64_t pair = resolve_turyn_tie_scan(w3x64, corr0);
        *out_cw0 = static_cast<uint32_t>(pair & 0xFFFFFFFFULL);
        *out_cw1 = static_cast<uint32_t>(pair >> 32u);
        *out_corr1 = corr0;
        return;
    }

    *out_cw0 = cw0_in;
    const uint32_t a1 = (tr_win >> 6u) & 7u;
    const uint32_t b1 = (tr_win >> 3u) & 7u;
    const uint32_t g1 = a1 ^ b1;
    const uint32_t t1 = tr_win & 7u;
    const int32_t abs0 = abs_s32(w3x64[0u * 64u + a1 * 8u + t1]);
    const int32_t abs1 = abs_s32(w3x64[1u * 64u + b1 * 8u + t1]);
    const int32_t abs2 = abs_s32(w3x64[2u * 64u + g1 * 8u + t1]);
    int32_t min_abs = (abs0 < abs1) ? abs0 : abs1;
    if (abs2 < min_abs) {
        min_abs = abs2;
    }
    const int32_t intra_c2 = corr0 - 2 * min_abs;
    const uint32_t ca0 = (abs0 == min_abs) ? (cw0_in ^ kTurynBlkFullMask24[0]) : 0xFFFFFFFFu;
    const uint32_t ca1 = (abs1 == min_abs) ? (cw0_in ^ kTurynBlkFullMask24[1]) : 0xFFFFFFFFu;
    const uint32_t ca2 = (abs2 == min_abs) ? (cw0_in ^ kTurynBlkFullMask24[2]) : 0xFFFFFFFFu;
    uint32_t intra_cw = (ca0 < ca1) ? ca0 : ca1;
    intra_cw = (ca2 < intra_cw) ? ca2 : intra_cw;

    if (intra_c2 > max_other_c) {
        *out_corr1 = intra_c2;
        *out_cw1 = intra_cw;
        return;
    }

    const uint32_t tr_other = turyn_tr_from_prio9(static_cast<uint32_t>(best_other_key) & 511u);
    const uint32_t best_other_cw = best_cw_for_triple_scalar(w3x64, tr_other);
    if (max_other_c > intra_c2) {
        *out_corr1 = max_other_c;
        *out_cw1 = best_other_cw;
    } else {
        *out_corr1 = intra_c2;
        *out_cw1 = (best_other_cw < intra_cw) ? best_other_cw : intra_cw;
    }
}

[[maybe_unused]] static inline void find_trellis_runner_up_s32(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    const int32_t *fwd_layers,
    const uint8_t *survivors,
    const uint8_t *win_bits_wire,
    int32_t best_dis32,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_dis_q8) noexcept {
    uint16_t win_state[65];
    win_state[n_steps] = 0u;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t rev = 0u; rev < n_steps; ++rev) {
        const uint32_t t = n_steps - 1u - rev;
        const uint32_t idx = win_state[t + 1u];
        const uint8_t b = survivors[cut_offsets[t + 1u] + idx];
        const uint8_t op = step_ops[t];
        if (op == 0u) {
            win_state[t] = static_cast<uint16_t>(b == 0u ? idx : (idx - step_cur_sz[t]));
        } else if (op == 1u) {
            win_state[t] = static_cast<uint16_t>(b == 0u ? idx : (idx ^ step_delta[t]));
        } else if (op == 2u) {
            win_state[t] = static_cast<uint16_t>(b == 0u ? idx : (idx + step_nxt_sz[t]));
        } else {
            win_state[t] = (b == 0u) ? bridge_src0[idx] : bridge_src1[idx];
        }
    }

    int64_t best_sec = INT64_MAX;
    uint32_t best_merge_t = n_steps;
    uint32_t best_src_alt = 0u;
    uint8_t best_b_alt = 0u;

    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t t = 0u; t < n_steps; ++t) {
        const uint8_t op = step_ops[t];
        if (op == 0u) {
            continue;
        }
        const uint32_t dst = win_state[t + 1u];
        const uint8_t b_win = survivors[cut_offsets[t + 1u] + dst];
        const uint8_t b_alt = static_cast<uint8_t>(1u ^ b_win);

        uint32_t src_alt = 0u;
        if (op == 1u) {
            src_alt = (b_alt == 0u) ? dst : (dst ^ static_cast<uint32_t>(step_delta[t]));
        } else if (op == 2u) {
            src_alt = (b_alt == 0u) ? dst : (dst + static_cast<uint32_t>(step_nxt_sz[t]));
        } else {
            src_alt = (b_alt == 0u) ? static_cast<uint32_t>(bridge_src0[dst])
                                    : static_cast<uint32_t>(bridge_src1[dst]);
        }

        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t edge_alt = (b_alt == 0u) ? ((ell < 0) ? -ell : 0) : ((ell > 0) ? ell : 0);
        const int64_t suffix_win = static_cast<int64_t>(best_dis32) -
                                   static_cast<int64_t>(fwd_layers[cut_offsets[t + 1u] + dst]);
        const int64_t c_alt = static_cast<int64_t>(fwd_layers[cut_offsets[t] + src_alt]) +
                              static_cast<int64_t>(edge_alt) + suffix_win;
        if (c_alt < best_sec) {
            best_sec = c_alt;
            best_merge_t = t;
            best_src_alt = src_alt;
            best_b_alt = b_alt;
        }
    }

    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 0u; i < n_steps; ++i) {
        out_second_bits_wire[i] = win_bits_wire[i];
    }
    if (best_merge_t < n_steps) {
        out_second_bits_wire[order[best_merge_t]] = best_b_alt;
        uint32_t idx = best_src_alt;
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t rev = 0u; rev < best_merge_t; ++rev) {
            const uint32_t t = best_merge_t - 1u - rev;
            const uint8_t b = survivors[cut_offsets[t + 1u] + idx];
            out_second_bits_wire[order[t]] = b;
            const uint8_t op = step_ops[t];
            if (op == 0u) {
                idx = (b == 0u) ? idx : (idx - static_cast<uint32_t>(step_cur_sz[t]));
            } else if (op == 1u) {
                idx = (b == 0u) ? idx : (idx ^ static_cast<uint32_t>(step_delta[t]));
            } else if (op == 2u) {
                idx = (b == 0u) ? idx : (idx + static_cast<uint32_t>(step_nxt_sz[t]));
            } else {
                idx = (b == 0u) ? static_cast<uint32_t>(bridge_src0[idx])
                                : static_cast<uint32_t>(bridge_src1[idx]);
            }
        }
    }
    *out_second_dis_q8 = best_sec;
}


// 16-entry upward-chord integer block-exponential Turyn partition (Eq. 22)
// and 416 B 52-limb exact base-2^32 multi-look accumulator (Eq. 23).
static constexpr uint16_t kTurynBlockExpC[16] = {
    32768u, 31379u, 30049u, 28775u, 27555u, 26387u, 25268u, 24197u,
    23171u, 22189u, 21248u, 20347u, 19484u, 18658u, 17867u, 17110u
};
alignas(16) static constexpr uint8_t kTurynBlockExpCLo[16] = {
    0x00u, 0x93u, 0x61u, 0x67u, 0xA3u, 0x13u, 0xB4u, 0x85u,
    0x83u, 0xADu, 0x00u, 0x7Bu, 0x1Cu, 0xE2u, 0xCBu, 0xD6u
};
alignas(16) static constexpr uint8_t kTurynBlockExpCHi[16] = {
    0x80u, 0x7Au, 0x75u, 0x70u, 0x6Bu, 0x67u, 0x62u, 0x5Eu,
    0x5Au, 0x56u, 0x53u, 0x4Fu, 0x4Cu, 0x48u, 0x45u, 0x42u
};

static inline uint32_t turyn_block_exp_p_q31(uint32_t d) noexcept {
    const uint32_t idx_a = (d >> 12u) & 15u;
    const uint32_t r = d & 4095u;
    const uint32_t f_r = 65536u - ((2778u * r) >> 12u);
    return static_cast<uint32_t>(kTurynBlockExpC[idx_a]) * f_r;
}

[[maybe_unused]] static inline uint64_t scalar_turyn_part512(
    const int32_t *lblk,
    int32_t h_anchor) noexcept {
    uint64_t sum_y = 512ULL;
    for (uint32_t a = 0u; a < 8u; ++a) {
        const int32_t *la = lblk + 0u * 64u + a * 8u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            const int32_t *lb = lblk + 1u * 64u + b * 8u;
            const int32_t *lc = lblk + 2u * 64u + c * 8u;
            for (uint32_t t = 0u; t < 8u; ++t) {
                const uint32_t d = static_cast<uint32_t>(h_anchor - (la[t] + lb[t] + lc[t]));
                const uint32_t q = d >> 16u;
                if (q <= 24u) {
                    sum_y += static_cast<uint64_t>(turyn_block_exp_p_q31(d) >> (7u + q));
                }
            }
        }
    }
    return sum_y;
}

static inline uint32_t clz32_nz_portable(uint32_t x) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    return static_cast<uint32_t>(__builtin_clz(x));
#else
    uint32_t n = 0u;
    if ((x & 0xFFFF0000u) == 0u) { n += 16u; x <<= 16u; }
    if ((x & 0xFF000000u) == 0u) { n += 8u;  x <<= 8u;  }
    if ((x & 0xF0000000u) == 0u) { n += 4u;  x <<= 4u;  }
    if ((x & 0xC0000000u) == 0u) { n += 2u;  x <<= 2u;  }
    if ((x & 0x80000000u) == 0u) { n += 1u; }
    return n;
#endif
}

// Sound upward-rounded Q16 fractional binary logarithm ceil(65536 * log2(mant64 / 2^63))
// for mant64 in [2^63, 2^64 - 1], using 16 exact 64-bit integer squarings (0 floats, <= 1 ULP).
[[maybe_unused]] static inline int64_t ceil_log2_mant64_q16(uint64_t mant64) noexcept {
    uint64_t m = (mant64 >> 32u) + (((mant64 & 0xFFFFFFFFULL) != 0ULL) ? 1ULL : 0ULL);
    if (m >= (uint64_t{1} << 32u)) {
        return int64_t{65536};
    }
    uint32_t frac = 0u;
    for (int bit = 15; bit >= 0; --bit) {
        const uint64_t sq = m * m;
        m = (sq >> 31u) + (((sq & 0x7FFFFFFFULL) != 0ULL) ? 1ULL : 0ULL);
        if (m >= (uint64_t{1} << 32u)) {
            frac |= (1u << static_cast<uint32_t>(bit));
            m = (m + 1ULL) >> 1u;
        }
    }
    if (m > (uint64_t{1} << 31u)) {
        ++frac;
    }
    return static_cast<int64_t>(frac);
}

[[maybe_unused]] static inline int64_t ceil_log2_u64_exact_q16(uint64_t v) noexcept {
    if (v == 0ULL) {
        return BOBCAT_LOG_ZERO;
    }
    const uint32_t hi = static_cast<uint32_t>(v >> 32u);
    if (hi != 0u) {
        const uint32_t lz = clz32_nz_portable(hi);
        const int64_t exp_i = static_cast<int64_t>(63u - lz);
        const uint64_t mant64 = v << lz;
        return exp_i * int64_t{65536} + ceil_log2_mant64_q16(mant64);
    }
    const uint32_t lo = static_cast<uint32_t>(v);
    const uint32_t lz = clz32_nz_portable(lo);
    const int64_t exp_i = static_cast<int64_t>(31u - lz);
    const uint64_t mant64 = static_cast<uint64_t>(lo) << (32u + lz);
    return exp_i * int64_t{65536} + ceil_log2_mant64_q16(mant64);
}

static inline void m17_split_jk_digits(
    uint64_t j_ell,
    int32_t k_ell,
    uint32_t *out_word,
    uint32_t out_d[3]) noexcept {
    const int32_t e_s = (k_ell < -1545) ? 0 : ((k_ell > 15) ? 1560 : (k_ell + 1545));
    const uint32_t e = static_cast<uint32_t>(e_s);
    const uint32_t word = e >> 5u;
    const uint32_t bit = e & 31u;
    *out_word = word;
    if (bit == 0u) {
        out_d[0] = static_cast<uint32_t>(j_ell & 0xFFFFFFFFULL);
        out_d[1] = static_cast<uint32_t>(j_ell >> 32u);
        out_d[2] = 0u;
    } else {
        out_d[0] = static_cast<uint32_t>((j_ell << bit) & 0xFFFFFFFFULL);
        out_d[1] = static_cast<uint32_t>((j_ell >> (32u - bit)) & 0xFFFFFFFFULL);
        out_d[2] = static_cast<uint32_t>(j_ell >> (64u - bit));
    }
}

static inline void m17_part_accum_push_best(
    ::bobcat::golay::M17BatchPartAccum *acc,
    size_t idx,
    int64_t val) noexcept {
    if (acc->top0_idx == SIZE_MAX || val > acc->top0_hi) {
        acc->top1_hi = acc->top0_hi;
        acc->top1_idx = acc->top0_idx;
        acc->top0_hi = val;
        acc->top0_idx = idx;
    } else if (acc->top1_idx == SIZE_MAX || val > acc->top1_hi) {
        acc->top1_hi = val;
        acc->top1_idx = idx;
    }
}

static inline void m17_part_accum_add(
    ::bobcat::golay::M17BatchPartAccum *acc,
    uint64_t j_ell,
    int32_t k_ell) noexcept {
    uint32_t word = 0u;
    uint32_t d[3] = { 0u, 0u, 0u };
    m17_split_jk_digits(j_ell, k_ell, &word, d);
    acc->limbs[word] += d[0];
    acc->limbs[word + 1u] += d[1];
    acc->limbs[word + 2u] += d[2];
}

[[maybe_unused]] static inline int64_t m17_part_accum_finalize_q16(
    const ::bobcat::golay::M17BatchPartAccum &acc,
    uint64_t win_j,
    int32_t win_k) noexcept {
    uint32_t norm[52];
    uint64_t carry = 0ULL;
    for (uint32_t i = 0u; i < 52u; ++i) {
        const uint64_t v = acc.limbs[i] + carry;
        norm[i] = static_cast<uint32_t>(v & 0xFFFFFFFFULL);
        carry = v >> 32u;
    }

    uint32_t w_word = 0u;
    uint32_t wd[3] = { 0u, 0u, 0u };
    m17_split_jk_digits(win_j, win_k, &w_word, wd);
    uint64_t borrow = 0ULL;
    for (uint32_t i = w_word; i < 52u; ++i) {
        const uint64_t sub_v = ((i - w_word) < 3u) ? static_cast<uint64_t>(wd[i - w_word]) : 0ULL;
        const uint64_t need = sub_v + borrow;
        if (static_cast<uint64_t>(norm[i]) >= need) {
            norm[i] = static_cast<uint32_t>(static_cast<uint64_t>(norm[i]) - need);
            borrow = 0ULL;
            if ((i - w_word) >= 2u) {
                break;
            }
        } else {
            norm[i] = static_cast<uint32_t>((uint64_t{1} << 32u) + static_cast<uint64_t>(norm[i]) - need);
            borrow = 1ULL;
        }
    }

    int top = 51;
    while (top >= 0 && norm[top] == 0u) {
        --top;
    }
    if (top < 0) {
        return BOBCAT_LOG_ZERO;
    }

    const uint32_t t_idx = static_cast<uint32_t>(top);
    const uint32_t hi = norm[t_idx];
    const uint32_t lz = clz32_nz_portable(hi);
    const uint32_t blen = 32u - lz;
    int64_t msb_pos = static_cast<int64_t>(t_idx) * int64_t{32} + static_cast<int64_t>(blen - 1u);

    uint64_t mant64 = 0ULL;
    bool has_rem = false;
    if (t_idx == 0u) {
        mant64 = static_cast<uint64_t>(hi) << (32u + lz);
    } else if (t_idx == 1u) {
        mant64 = ((static_cast<uint64_t>(hi) << 32u) | static_cast<uint64_t>(norm[0])) << lz;
    } else if (lz == 0u) {
        mant64 = (static_cast<uint64_t>(hi) << 32u) | static_cast<uint64_t>(norm[t_idx - 1u]);
        for (uint32_t k = 0u; k + 1u < t_idx; ++k) {
            if (norm[k] != 0u) {
                has_rem = true;
                break;
            }
        }
    } else {
        const uint64_t top2 = (static_cast<uint64_t>(hi) << 32u) | static_cast<uint64_t>(norm[t_idx - 1u]);
        const uint32_t w2 = norm[t_idx - 2u];
        mant64 = (top2 << lz) | (static_cast<uint64_t>(w2) >> (32u - lz));
        const uint32_t rem_mask = (uint32_t{1} << (32u - lz)) - 1u;
        has_rem = ((w2 & rem_mask) != 0u);
        for (uint32_t k = 0u; k + 2u < t_idx && !has_rem; ++k) {
            if (norm[k] != 0u) {
                has_rem = true;
            }
        }
    }

    if (has_rem) {
        if (mant64 == ~uint64_t{0}) {
            mant64 = (uint64_t{1} << 63u);
            ++msb_pos;
        } else {
            ++mant64;
        }
    }

    return (msb_pos - int64_t{1593}) * int64_t{65536} + ceil_log2_mant64_q16(mant64);
}

template <typename PartFn>
__attribute__((noinline)) static void m17_accum_one_look_noinline(
    ::bobcat::golay::M17BatchPartAccum *acc,
    size_t look_idx,
    bool sign_model,
    const int16_t *scratch_adj32,
    const int32_t *scratch_w3x64,
    uint32_t flag16,
    int32_t corr0,
    int64_t sum_abs_q8,
    int64_t dis0,
    const uint32_t *logadd_ceil_q16,
    PartFn part_fn,
    uint64_t *out_j,
    int32_t *out_k) noexcept {
    int64_t common_hi = 0;
    if (sign_model) {
        const uint32_t *fl_tbl = acc->logadd_floor_q16;
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t i = 0u; i < 24u; ++i) {
            const int32_t v = static_cast<int32_t>(scratch_adj32[i]);
            const uint32_t m = static_cast<uint32_t>(v < 0 ? -v : v);
            if (m != 0u) {
                const int64_t ff = (m <= 8192u) ? static_cast<int64_t>(fl_tbl[m]) : int64_t{0};
                common_hi += (int64_t{65536} - ff);
            }
        }
    }
    const int64_t base_hi =
        (sign_model ? common_hi : int64_t{0}) - int64_t{12} * int64_t{65536};
    const int64_t lk_best_hi = base_hi - dis0 * int64_t{256};
    m17_part_accum_push_best(acc, look_idx, lk_best_hi);

    uint64_t cur_j = 0ULL;
    int32_t cur_k = 0;
    if (acc->track_partition) {
        int32_t *lblk = acc->scratch_lblk192;
        if (flag16 != 0u) {
            const int16_t *w16 = reinterpret_cast<const int16_t *>(scratch_w3x64);
            #if defined(__clang__)
            #pragma clang loop vectorize(disable) unroll(disable)
            #endif
            for (uint32_t idx = 0u; idx < 192u; ++idx) {
                const int32_t w = static_cast<int32_t>(w16[idx]);
                const uint32_t abs_w = static_cast<uint32_t>(w < 0 ? -w : w);
                lblk[idx] = static_cast<int32_t>(
                    (abs_w << 7u) + (abs_w <= 8192u ? logadd_ceil_q16[abs_w] : 1u));
            }
        } else {
            #if defined(__clang__)
            #pragma clang loop vectorize(disable) unroll(disable)
            #endif
            for (uint32_t idx = 0u; idx < 192u; ++idx) {
                const int32_t w = scratch_w3x64[idx];
                const uint32_t abs_w = static_cast<uint32_t>(w < 0 ? -w : w);
                lblk[idx] = static_cast<int32_t>(
                    (abs_w << 7u) + (abs_w <= 8192u ? logadd_ceil_q16[abs_w] : 1u));
            }
        }
        const int32_t h_anchor = corr0 * 128 + 3 * 65536;
        const uint64_t y_ell = part_fn(lblk, h_anchor);
        const int64_t lambda_ell =
            base_hi - sum_abs_q8 * int64_t{128} + static_cast<int64_t>(h_anchor);
        const int64_t biased = lambda_ell + int64_t{2048} * int64_t{65536};
        cur_k =
            static_cast<int32_t>((static_cast<uint64_t>(biased) + 65535ULL) >> 16u) - 2048;
        const uint32_t d_ell =
            static_cast<uint32_t>(static_cast<int64_t>(cur_k) * int64_t{65536} - lambda_ell);
        const uint32_t v_ell = (turyn_block_exp_p_q31(d_ell) + 127u) >> 7u;
        cur_j = y_ell * static_cast<uint64_t>(v_ell);
        m17_part_accum_add(acc, cur_j, cur_k);
    }
    *out_j = cur_j;
    *out_k = cur_k;
}

template <typename MlFn, typename RuFn, typename PrepFn, typename PartFn>
[[maybe_unused]] static inline void run_turyn_batch_scan_generic(
    const int16_t *looks_q8,
    size_t looks,
    uint32_t coset_mask24,
    uint32_t flags,
    uint32_t model,
    const uint32_t *logadd_ceil_q16,
    int16_t *scratch_adj32,
    int32_t *scratch_w3x64,
    bobcat_short_look_t *out_looks,
    size_t *out_best_idx,
    ::bobcat::golay::M17BatchPartAccum *opt_part_acc,
    MlFn ml_fn,
    RuFn ru_fn,
    PrepFn prep_fn,
    PartFn part_fn) noexcept {
    const bool pol_inv = ((flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) != 0u);
    const bool strict_half_only =
        ((flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u) && !pol_inv;
    const bool sign_model = (model == BOBCAT_MODEL_SIGN);

    bool have_best = false;
    bool best_adm = false;
    int64_t best_score_lo = INT64_MIN;
    int64_t best_margin = INT64_MIN;
    size_t best_idx = 0u;
    uint64_t best_part_j = 0ULL;
    int32_t best_part_k = 0;

    for (size_t s = 0u; s < looks; ++s) {
        const int16_t *src24 = looks_q8 + s * 24u;
        int64_t sum_abs_q8 = 0;
        int64_t common_lo = 0;
        prep_fn(src24, coset_mask24, sign_model, logadd_ceil_q16, scratch_adj32, &sum_abs_q8, &common_lo);

        uint32_t summary_u32[4] = { 0u, 0u, 0u, 0u };
        int32_t metrics_s32[2] = { 0, 0 };
        ml_fn(scratch_adj32, scratch_w3x64, summary_u32, metrics_s32);

        const int32_t corr0 = metrics_s32[0];
        const int64_t dis0 = (sum_abs_q8 - static_cast<int64_t>(corr0)) >> 1u;
        const int64_t score_lo = (sign_model ? common_lo : int64_t{0}) - dis0 * int64_t{256};

        uint64_t cur_part_j = 0ULL;
        int32_t cur_part_k = 0;
        if (opt_part_acc != nullptr) {
            m17_accum_one_look_noinline(
                opt_part_acc, opt_part_acc->base_s + s, sign_model,
                scratch_adj32, scratch_w3x64, summary_u32[3], corr0,
                sum_abs_q8, dis0, logadd_ceil_q16, part_fn,
                &cur_part_j, &cur_part_k);
        }

        const bool need_ru =
            (out_looks != nullptr) ||
            strict_half_only ||
            !have_best ||
            !best_adm ||
            (score_lo >= best_score_lo);

        if (!need_ru) {
            continue;
        }

        uint32_t cw0 = 0u;
        uint32_t cw1 = 0u;
        int32_t corr1 = 0;
        ru_fn(
            scratch_w3x64,
            summary_u32[3],
            summary_u32[0],
            summary_u32[1] & 511u,
            corr0,
            &cw0,
            &cw1,
            &corr1);

        const int64_t dis1 = (sum_abs_q8 - static_cast<int64_t>(corr1)) >> 1u;
        const int64_t margin = dis1 - dis0;
        const bool msb1 = (((cw0 >> 23u) & 1u) != 0u);
        const uint8_t flipped = (pol_inv && msb1) ? uint8_t{1} : uint8_t{0};

        if (out_looks != nullptr) {
            uint32_t chg = 0u;
            uint32_t cw_shift = cw0;
            uint32_t cm_shift = coset_mask24;
            #if defined(__clang__)
            #pragma clang loop vectorize(disable) unroll(disable)
            #endif
            for (uint32_t i = 0u; i < 24u; ++i) {
                const uint32_t hard_b = (src24[i] < 0) ? 1u : 0u;
                const uint32_t cw_b = ((cw_shift >> 23u) ^ cm_shift) & 1u;
                chg += (hard_b ^ cw_b);
                cw_shift <<= 1u;
                cm_shift >>= 1u;
#if defined(__GNUC__) && !defined(__clang__)
                __asm__ volatile("" : "+r"(cm_shift));
#endif
            }
            bobcat_short_look_t lk{};
            lk.best_metric = dis0;
            lk.second_metric = dis1;
            lk.corrected = chg;
            lk.polarity_flipped = flipped;
            out_looks[s] = lk;
        }

        const bool adm = !(strict_half_only && msb1);
        const bool better =
            !have_best ||
            (adm && !best_adm) ||
            (adm == best_adm &&
             (score_lo > best_score_lo || (score_lo == best_score_lo && margin > best_margin)));
        if (better) {
            have_best = true;
            best_adm = adm;
            best_score_lo = score_lo;
            best_margin = margin;
            best_idx = s;
            best_part_j = cur_part_j;
            best_part_k = cur_part_k;
        }
    }

    *out_best_idx = best_idx;
    if (opt_part_acc != nullptr) {
        opt_part_acc->chunk_best_J = best_part_j;
        opt_part_acc->chunk_best_k = best_part_k;
    }
}

[[maybe_unused]] static inline void scalar_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    int64_t sum_abs = 0;
    int64_t common_lo = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 0u; i < 24u; ++i) {
        int32_t v = static_cast<int32_t>(src24[i]);
        if (((coset_mask24 >> i) & 1u) != 0u) {
            v = -v;
        }
        dst_adj32[i] = static_cast<int16_t>(v);
        const uint32_t m = static_cast<uint32_t>(v < 0 ? -v : v);
        sum_abs += static_cast<int64_t>(m);
        if (sign_model && m != 0u) {
            const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
            common_lo += (int64_t{65536} - fc);
        }
    }
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 24u; i < 32u; ++i) {
        dst_adj32[i] = 0;
    }
    *out_sum_abs_q8 = sum_abs;
    *out_common_lo = common_lo;
}


[[maybe_unused]] static inline int32_t prep_p25_tbin(
    const int16_t *llr_q8_64,
    int32_t *scratch_tbin384,
    bool pack_u8_lohi) noexcept {
    int32_t sum_abs = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 0u; i < 64u; ++i) {
        const int32_t ell = static_cast<int32_t>(llr_q8_64[i]);
        sum_abs += (ell < 0) ? -ell : ell;
    }

    int32_t (*tbin)[16] = reinterpret_cast<int32_t (*)[16]>(scratch_tbin384);
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t m = 0u; m < 16u; ++m) {
        tbin[0][m] = 0;
    }

    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t g = 1u; g < 16u; ++g) {
        const uint32_t sz = bobcat::golay::kP25Nested.bin_sz[g];
        const int32_t y0 = static_cast<int32_t>(llr_q8_64[bobcat::golay::kP25Nested.bin_cols[g][0]]);
        const int32_t y1 = static_cast<int32_t>(llr_q8_64[bobcat::golay::kP25Nested.bin_cols[g][1]]);
        const int32_t y2 = static_cast<int32_t>(llr_q8_64[bobcat::golay::kP25Nested.bin_cols[g][2]]);
        const int32_t y3 = (sz == 4u) ? static_cast<int32_t>(llr_q8_64[bobcat::golay::kP25Nested.bin_cols[g][3]]) : 0;
        const int32_t s00 = y0 + y1;
        const int32_t s01 = -y0 + y1;
        const int32_t s10 = y0 - y1;
        const int32_t s11 = -y0 - y1;
        const int32_t t00 = y2 + y3;
        const int32_t t01 = -y2 + y3;
        const int32_t t10 = y2 - y3;
        const int32_t t11 = -y2 - y3;
        int32_t *dst = tbin[g];
        dst[0]  = s00 + t00; dst[1]  = s01 + t00; dst[2]  = s10 + t00; dst[3]  = s11 + t00;
        dst[4]  = s00 + t01; dst[5]  = s01 + t01; dst[6]  = s10 + t01; dst[7]  = s11 + t01;
        dst[8]  = s00 + t10; dst[9]  = s01 + t10; dst[10] = s10 + t10; dst[11] = s11 + t10;
        dst[12] = s00 + t11; dst[13] = s01 + t11; dst[14] = s10 + t11; dst[15] = s11 + t11;
    }

    if (pack_u8_lohi && sum_abs <= 32767) {
        uint8_t (*lohi)[32] = reinterpret_cast<uint8_t (*)[32]>(scratch_tbin384 + 256);
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t g = 1u; g < 16u; ++g) {
            const int32_t *src = tbin[g];
            uint8_t *lo = lohi[g];
            uint8_t *hi = lohi[g] + 16;
            #if defined(__clang__)
            #pragma clang loop vectorize(disable) unroll(disable)
            #endif
            for (uint32_t m = 0u; m < 16u; ++m) {
                const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(src[m]));
                lo[m] = static_cast<uint8_t>(u & 0xFFu);
                hi[m] = static_cast<uint8_t>((u >> 8u) & 0xFFu);
            }
        }
    }
    return sum_abs;
}

[[maybe_unused]] static inline int32_t p25_duid_zero_bias(
    const int16_t *llr_q8_64, uint32_t di) noexcept {
    int32_t c0 = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t z = 0u; z < bobcat::golay::kP25Nested.zero_cnt; ++z) {
        const int32_t ell = static_cast<int32_t>(llr_q8_64[bobcat::golay::kP25Nested.zero_cols[z]]);
        c0 += (bobcat::golay::kP25Nested.duid_zero_sign[di][z] != 0u) ? -ell : ell;
    }
    return c0;
}

[[maybe_unused]] static inline int32_t scalar_p25_nid_propose_from_tbin(
    const int16_t *llr_q8_64,
    int32_t sum_abs,
    const int32_t (*tbin)[16],
    int32_t *out_nested_scores,
    int32_t *out_bmax_256) noexcept {
    if (out_bmax_256 != nullptr) {
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t b = 0u; b < 256u; ++b) {
            out_bmax_256[b] = -0x3fffffff;
        }
    }

    for (uint32_t di = 0u; di < 7u; ++di) {
        const int32_t c0 = p25_duid_zero_bias(llr_q8_64, di);
        int32_t *dst_di = out_nested_scores + di * 4096u;
        const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];

        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t b = 0u; b < 256u; ++b) {
            int32_t h0  = c0;
            int32_t h1  = tbin[1][bobcat::golay::kP25Nested.v_mask_u8[1][b] ^ dm[1]];
            int32_t h2  = tbin[2][bobcat::golay::kP25Nested.v_mask_u8[2][b] ^ dm[2]];
            int32_t h3  = tbin[3][bobcat::golay::kP25Nested.v_mask_u8[3][b] ^ dm[3]];
            int32_t h4  = tbin[4][bobcat::golay::kP25Nested.v_mask_u8[4][b] ^ dm[4]];
            int32_t h5  = tbin[5][bobcat::golay::kP25Nested.v_mask_u8[5][b] ^ dm[5]];
            int32_t h6  = tbin[6][bobcat::golay::kP25Nested.v_mask_u8[6][b] ^ dm[6]];
            int32_t h7  = tbin[7][bobcat::golay::kP25Nested.v_mask_u8[7][b] ^ dm[7]];
            int32_t h8  = tbin[8][bobcat::golay::kP25Nested.v_mask_u8[8][b] ^ dm[8]];
            int32_t h9  = tbin[9][bobcat::golay::kP25Nested.v_mask_u8[9][b] ^ dm[9]];
            int32_t h10 = tbin[10][bobcat::golay::kP25Nested.v_mask_u8[10][b] ^ dm[10]];
            int32_t h11 = tbin[11][bobcat::golay::kP25Nested.v_mask_u8[11][b] ^ dm[11]];
            int32_t h12 = tbin[12][bobcat::golay::kP25Nested.v_mask_u8[12][b] ^ dm[12]];
            int32_t h13 = tbin[13][bobcat::golay::kP25Nested.v_mask_u8[13][b] ^ dm[13]];
            int32_t h14 = tbin[14][bobcat::golay::kP25Nested.v_mask_u8[14][b] ^ dm[14]];
            int32_t h15 = tbin[15][bobcat::golay::kP25Nested.v_mask_u8[15][b] ^ dm[15]];

            auto fwht4 = [](int32_t &x0, int32_t &x1, int32_t &x2, int32_t &x3) noexcept {
                const int32_t s0 = x0 + x1, d0 = x0 - x1;
                const int32_t s1 = x2 + x3, d1 = x2 - x3;
                x0 = s0 + s1; x1 = d0 + d1;
                x2 = s0 - s1; x3 = d0 - d1;
            };
            fwht4(h0, h1, h2, h3);
            fwht4(h4, h5, h6, h7);
            fwht4(h8, h9, h10, h11);
            fwht4(h12, h13, h14, h15);

            fwht4(h0, h4, h8, h12);
            fwht4(h1, h5, h9, h13);
            fwht4(h2, h6, h10, h14);
            fwht4(h3, h7, h11, h15);

            dst_di[0u  * 256u + b] = h0;  dst_di[1u  * 256u + b] = h1;
            dst_di[2u  * 256u + b] = h2;  dst_di[3u  * 256u + b] = h3;
            dst_di[4u  * 256u + b] = h4;  dst_di[5u  * 256u + b] = h5;
            dst_di[6u  * 256u + b] = h6;  dst_di[7u  * 256u + b] = h7;
            dst_di[8u  * 256u + b] = h8;  dst_di[9u  * 256u + b] = h9;
            dst_di[10u * 256u + b] = h10; dst_di[11u * 256u + b] = h11;
            dst_di[12u * 256u + b] = h12; dst_di[13u * 256u + b] = h13;
            dst_di[14u * 256u + b] = h14; dst_di[15u * 256u + b] = h15;

            if (out_bmax_256 != nullptr) {
                int32_t m = out_bmax_256[b];
                m = (h0 > m) ? h0 : m;
                m = (h1 > m) ? h1 : m;
                m = (h2 > m) ? h2 : m;
                m = (h3 > m) ? h3 : m;
                m = (h4 > m) ? h4 : m;
                m = (h5 > m) ? h5 : m;
                m = (h6 > m) ? h6 : m;
                m = (h7 > m) ? h7 : m;
                m = (h8 > m) ? h8 : m;
                m = (h9 > m) ? h9 : m;
                m = (h10 > m) ? h10 : m;
                m = (h11 > m) ? h11 : m;
                m = (h12 > m) ? h12 : m;
                m = (h13 > m) ? h13 : m;
                m = (h14 > m) ? h14 : m;
                m = (h15 > m) ? h15 : m;
                out_bmax_256[b] = m;
            }
        }
    }
    return sum_abs;
}

[[maybe_unused]] static inline int32_t scalar_p25_nid_propose_core(
    const int16_t *llr_q8_64,
    int32_t *scratch_tbin384,
    int32_t *out_nested_scores,
    int32_t *out_bmax_256) noexcept {
    const int32_t sum_abs = prep_p25_tbin(llr_q8_64, scratch_tbin384, false);
    const int32_t (*tbin)[16] = reinterpret_cast<const int32_t (*)[16]>(scratch_tbin384);
    return scalar_p25_nid_propose_from_tbin(
        llr_q8_64, sum_abs, tbin, out_nested_scores, out_bmax_256);
}

} // namespace BOBCAT_GOLAY_KERN_NS
namespace golay_kern = BOBCAT_GOLAY_KERN_NS;


#endif // BOBCAT_GOLAY_SHORT_KERNELS_COMMON_HPP
