/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Compiled immutable codec plan API (B-31 / B-19)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/private.hpp"
#include "golay/internal.hpp"
#include "ldpc/internal.hpp"
#include "osd/internal.hpp"
#include "osd/presets.hpp"
#include "rs1b/field.hpp"
#include "rs1b/internal.hpp"
#include "vara_hf/internal.hpp"
#include "viterbi/internal.hpp"
#include "qr_model2/internal.hpp"
#include "tpc/internal.hpp"
#include "wireless/internal.hpp"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct alignas(64) bobcat_plan_t {
    uint64_t magic;
    uint64_t self_addr;
    uint32_t abi_cookie;
    uint32_t codec;
    size_t batch;
    bobcat_context_t ctx;
    bobcat_geometry_t geom;

    union ParamsUnion {
        bobcat_rs1b_params_t rs1b;
        bobcat_golay_short_params_t golay_short;
        bobcat_viterbi_wava_params_t viterbi_wava;
        bobcat_mlse_params_t mlse;
        bobcat_osd_params_t osd;
        bobcat_ldpc_hf_params_t ldpc_hf;
        bobcat_vara_hf_params_t vara_hf;
        bobcat_adsb_params_t adsb;
        bobcat_ble_params_t ble;
        bobcat_rfid_params_t rfid;
        bobcat_tpc_params_t tpc;
        bobcat_qr_model2_params_t qr_model2;
    } u;

    const bobcat::rs1b::Rs1bPlan *rs1b_plan_ptr;
    uint32_t rs1b_inline;
    uint32_t pad0;
};

namespace bobcat {
namespace {

static constexpr uint64_t kBobcatPlanMagic = 0x424F4243504C414EULL; // "BOBCPLAN"

struct alignas(64) PlanWithRs1b {
    bobcat_plan_t hdr;
    alignas(64) rs1b::Rs1bPlan rs1b_storage;
};

struct alignas(64) PlanWithOsd {
    bobcat_plan_t hdr;
    alignas(64) uint64_t osd_g[osd::kOsdMaxK][osd::kOsdMaxLimbs];
    verify::DecoderCellSpec osd_cell_tag;
};

static constexpr size_t round_up_64_const(size_t n) noexcept {
    return (n + 63u) & ~static_cast<size_t>(63u);
}

static constexpr size_t kBasePlanBytes = round_up_64_const(sizeof(bobcat_plan_t));
static constexpr size_t kRs1bPlanBytes = round_up_64_const(sizeof(PlanWithRs1b));
static constexpr size_t kOsdPlanBytes  = round_up_64_const(sizeof(PlanWithOsd));

static_assert(kBasePlanBytes <= 16384u, "Base plan exceeds 16 KiB");
static_assert(kRs1bPlanBytes <= 16384u, "RS1B plan exceeds 16 KiB");
static_assert(kOsdPlanBytes  <= 16384u, "OSD plan exceeds 16 KiB");

static bobcat_status_t validate_plan_handle(const bobcat_plan_t *plan) noexcept {
    if (plan == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!is_aligned_ptr(plan, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    if (!span_address_valid(plan, sizeof(*plan))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    uint64_t magic = 0ULL;
    memcpy(&magic, &plan->magic, sizeof(magic));
    if (magic != kBobcatPlanMagic) {
        return BOBCAT_ERR_BAD_STATE;
    }
    if (plan->self_addr != static_cast<uint64_t>(reinterpret_cast<uintptr_t>(plan)) ||
        plan->abi_cookie != BOBCAT_SD_ABI_VERSION ||
        plan->codec < static_cast<uint32_t>(BOBCAT_CODEC_RS1B) ||
        plan->codec > static_cast<uint32_t>(BOBCAT_CODEC_QR_MODEL2)) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const size_t expected_plan_bytes =
        (plan->codec == static_cast<uint32_t>(BOBCAT_CODEC_RS1B)) ? kRs1bPlanBytes
        : (plan->codec == static_cast<uint32_t>(BOBCAT_CODEC_OSD)) ? kOsdPlanBytes
        : kBasePlanBytes;
    if (plan->geom.plan_bytes != expected_plan_bytes ||
        !span_address_valid(plan, plan->geom.plan_bytes)) {
        return BOBCAT_ERR_BAD_STATE;
    }
    return BOBCAT_OK;
}

static bobcat_status_t compute_spec_geometry(
    const bobcat_plan_spec_t *spec,
    bobcat_geometry_t *out_geom,
    size_t *out_params_bytes,
    uint32_t *out_rs1b_rep_id,
    bobcat_osd_params_t *out_osd_norm) noexcept {
    if (spec == nullptr || !is_aligned_ptr(spec, alignof(bobcat_plan_spec_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(spec, sizeof(*spec))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (spec->flags != 0u || spec->params == nullptr || spec->batch == 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat_geometry_t g{};
    g.codec = spec->codec;
    *out_rs1b_rep_id = 0u;

    switch (spec->codec) {
        case BOBCAT_CODEC_RS1B: {
            const auto *p = static_cast<const bobcat_rs1b_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_rs1b_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            bobcat_status_t st = rs1b::validate_rs1b_params(p, false, out_rs1b_rep_id);
            if (st != BOBCAT_OK) {
                return st;
            }
            size_t ws_bytes = 0u;
            st = rs1b::rs1b_workspace_bytes_entry(p, spec->batch, &ws_bytes);
            if (st != BOBCAT_OK) {
                return st;
            }
            size_t data_bytes = 0u;
            size_t wire_bytes = 0u;
            size_t data_bits = 0u;
            size_t wire_bits = 0u;
            if (!checked_mul_size(spec->batch, static_cast<size_t>(p->k), &data_bytes) ||
                !checked_mul_size(spec->batch, static_cast<size_t>(p->n), &wire_bytes) ||
                !checked_mul_size(data_bytes, 8u, &data_bits) ||
                !checked_mul_size(wire_bytes, 8u, &wire_bits)) {
                return BOBCAT_ERR_OVERFLOW;
            }
            const uint32_t batch_u32 =
                (spec->batch <= UINT32_MAX) ? static_cast<uint32_t>(spec->batch) : UINT32_MAX;
            g.min_looks = batch_u32;
            g.mandatory_checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
            g.max_batch = batch_u32;
            g.data_bits = data_bits;
            g.wire_bits = wire_bits;
            g.data_bytes = data_bytes;
            g.wire_bytes = wire_bytes;
            g.workspace_bytes = ws_bytes;
            g.plan_bytes = kRs1bPlanBytes;
            break;
        }

        case BOBCAT_CODEC_GOLAY_SHORT: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_golay_short_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_golay_short_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            golay::ProfileGeometry pg{};
            bobcat_status_t st = golay::validate_golay_short_params(p, &pg);
            if (st != BOBCAT_OK) {
                return st;
            }
            size_t ws_bytes = 0u;
            st = golay::golay_short_workspace_bytes_entry(p, &ws_bytes);
            if (st != BOBCAT_OK) {
                return st;
            }
            g.min_looks = 1u;
            g.mandatory_checks = pg.mandatory_checks;
            g.max_batch = 1u;
            g.data_bits = pg.data_bits;
            g.wire_bits = pg.obs_bits;
            g.data_bytes = pg.data_bytes;
            g.wire_bytes = pg.obs_bytes;
            g.workspace_bytes = ws_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_VITERBI_WAVA: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_viterbi_wava_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_viterbi_wava_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            viterbi::ViterbiGeometry vg{};
            bobcat_status_t st = viterbi::validate_viterbi_params_geom(p, &vg);
            if (st != BOBCAT_OK) {
                return st;
            }
            uint32_t mchk = BOBCAT_CHECK_REENCODE;
            if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
                mchk |= BOBCAT_CHECK_CRC;
            } else if (p->profile == BOBCAT_TRELLIS_CCSDS_RS) {
                mchk |= BOBCAT_CHECK_SYNDROME;
            }
            g.min_looks = 1u;
            g.mandatory_checks = mchk;
            g.max_batch = 1u;
            g.data_bits = vg.user_data_bits;
            g.wire_bits = vg.coded_bits;
            g.data_bytes = vg.user_data_bytes;
            g.wire_bytes = vg.coded_bytes;
            g.workspace_bytes = vg.req_ws_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_MLSE: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_mlse_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_mlse_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            viterbi::MlseGeometry mg{};
            bobcat_status_t st = viterbi::validate_mlse_params_geom(p, &mg);
            if (st != BOBCAT_OK) {
                return st;
            }
            g.min_looks = 1u;
            g.mandatory_checks = BOBCAT_CHECK_REENCODE;
            g.max_batch = 1u;
            g.data_bits = mg.T;
            g.wire_bits = mg.coded_obs;
            g.data_bytes = mg.data_bytes;
            g.wire_bytes = packed_bit_bytes(mg.coded_obs);
            g.workspace_bytes = mg.req_ws_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_OSD: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_osd_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_osd_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            bobcat_osd_params_t norm{};
            bobcat_status_t st = osd::validate_osd_params(p, &norm);
            if (st != BOBCAT_OK) {
                return st;
            }
            if (out_osd_norm != nullptr) {
                *out_osd_norm = norm;
            }
            g.min_looks = 1u;
            g.mandatory_checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
            if ((norm.flags & BOBCAT_OSD_FLAG_DMIN_TAIL) != 0u) {
                g.mandatory_checks |= BOBCAT_CHECK_SYNC;
            }
            g.max_batch = 1u;
            g.data_bits = norm.k;
            g.wire_bits = norm.n;
            g.data_bytes = packed_bit_bytes(norm.k);
            g.wire_bytes = packed_bit_bytes(norm.n);
            g.workspace_bytes = osd::kOsdNormativeWorkspaceBytes;
            g.plan_bytes = kOsdPlanBytes;
            break;
        }

        case BOBCAT_CODEC_LDPC_HF: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_ldpc_hf_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_ldpc_hf_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            const ldpc::LdpcProfileSpec *lspec = nullptr;
            ldpc::ParentGraphInfo parent{};
            bobcat_status_t st = ldpc::validate_ldpc_params_geom(p, &lspec, &parent);
            if (st != BOBCAT_OK) {
                return st;
            }
            uint32_t mchk = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
            if (p->fold_crc != 0u || lspec->outer_kind == ldpc::kOuterHash8Msk80) {
                mchk |= BOBCAT_CHECK_SYNTAX;
            } else if (lspec->outer_kind != ldpc::kOuterNone) {
                mchk |= BOBCAT_CHECK_CRC;
            }
            if (lspec->require_sync != 0u) {
                mchk |= BOBCAT_CHECK_SYNC;
            }
            g.min_looks = (p->order >= 1u) ? 2u : 1u;
            g.mandatory_checks = mchk;
            g.max_batch = 1u;
            g.data_bits = lspec->u_bits;
            g.wire_bits = lspec->n_wire;
            g.data_bytes = packed_bit_bytes(lspec->u_bits);
            g.wire_bytes = packed_bit_bytes(lspec->n_wire);
            g.workspace_bytes = ldpc::kLdpcWorkspaceBytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_VARA_HF: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_vara_hf_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_vara_hf_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            uint32_t pay_bits = 0u;
            uint32_t wire_bits = 0u;
            uint32_t min_looks = 1u;
            bobcat_status_t st = vara_hf::validate_vara_params_geom(p, &pay_bits, &wire_bits, &min_looks);
            if (st != BOBCAT_OK) {
                return st;
            }
            g.min_looks = min_looks;
            g.mandatory_checks =
                BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_CRC | BOBCAT_CHECK_SESSION |
                BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE;
            g.max_batch = 1u;
            g.data_bits = pay_bits;
            g.wire_bits = wire_bits;
            g.data_bytes = packed_bit_bytes(pay_bits);
            g.wire_bytes = packed_bit_bytes(wire_bits);
            g.workspace_bytes = vara_hf::kVaraWorkspaceBytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_ADSB: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_adsb_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_adsb_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            if ((p->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            size_t ws_bytes = 0u;
            bobcat_status_t st = wireless::adsb_workspace_bytes_entry(p, &ws_bytes);
            if (st != BOBCAT_OK) {
                return st;
            }
            g.min_looks = 1u;
            g.mandatory_checks =
                BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE;
            g.max_batch = 1u;
            g.data_bits = 88u;
            g.wire_bits = 112u;
            g.data_bytes = 11u;
            g.wire_bytes = 14u;
            g.workspace_bytes = ws_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_BLE: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_ble_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_ble_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            size_t ws_bytes = 0u;
            bobcat_status_t st = wireless::ble_workspace_bytes_entry(p, &ws_bytes);
            if (st != BOBCAT_OK) {
                return st;
            }
            const size_t t2 = static_cast<size_t>(p->pdu_bits) + 27u;
            const size_t total_chips = 296u + static_cast<size_t>(p->spreading) * t2;
            g.min_looks = 1u;
            g.mandatory_checks =
                BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE;
            g.max_batch = 1u;
            g.data_bits = p->pdu_bits;
            g.wire_bits = total_chips;
            g.data_bytes = p->pdu_bits >> 3u;
            g.wire_bytes = packed_bit_bytes(total_chips);
            g.workspace_bytes = ws_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_RFID: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_rfid_params_t *>(spec->params);
            if (!is_aligned_ptr(p, alignof(bobcat_rfid_params_t))) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            if (!span_address_valid(p, sizeof(*p))) {
                return BOBCAT_ERR_OVERFLOW;
            }
            *out_params_bytes = sizeof(*p);
            size_t ws_bytes = 0u;
            bobcat_status_t st = wireless::rfid_workspace_bytes_entry(p, &ws_bytes);
            if (st != BOBCAT_OK) {
                return st;
            }
            g.min_looks = 1u;
            g.mandatory_checks =
                BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE;
            g.max_batch = 1u;
            if (p->profile == BOBCAT_RFID_QUERY) {
                g.data_bits = 17u;
                g.wire_bits = 22u;
                g.data_bytes = 3u;
                g.wire_bytes = 3u;
            } else {
                g.data_bits = 112u;
                g.wire_bits = 256u;
                g.data_bytes = 14u;
                g.wire_bytes = 32u;
            }
            g.workspace_bytes = ws_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_TPC: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_tpc_params_t *>(spec->params);
            tpc::TpcProfileGeometry tg{};
            const bobcat_status_t st = tpc::validate_tpc_params(p, &tg);
            if (st != BOBCAT_OK) {
                return st;
            }
            *out_params_bytes = sizeof(*p);
            g.min_looks = 1u;
            g.mandatory_checks = tg.mandatory_checks;
            g.max_batch = 1u;
            g.data_bits = tg.data_bits;
            g.wire_bits = tg.wire_bits;
            g.data_bytes = tg.data_bytes;
            g.wire_bytes = tg.wire_bytes;
            g.workspace_bytes = tg.workspace_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        case BOBCAT_CODEC_QR_MODEL2: {
            if (spec->batch != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const auto *p = static_cast<const bobcat_qr_model2_params_t *>(spec->params);
            bobcat_qr_model2_geometry_t qg{};
            const bobcat_status_t st = qr_model2::qr_model2_geometry_entry(p, &qg);
            if (st != BOBCAT_OK) {
                return st;
            }
            *out_params_bytes = sizeof(*p);
            g.min_looks = qg.total_blocks;
            g.mandatory_checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
            g.max_batch = 1u;
            g.data_bits = qg.data_bytes * 8u;
            g.wire_bits = qg.expected_llr_count;
            g.data_bytes = qg.data_bytes;
            g.wire_bytes = (p->input_kind == BOBCAT_QR_INPUT_GRID_LLRS)
                ? (static_cast<size_t>(qg.dimension) * qg.dimension)
                : qg.total_codewords;
            g.workspace_bytes = qg.workspace_bytes;
            g.plan_bytes = kBasePlanBytes;
            break;
        }

        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }

    *out_geom = g;
    return BOBCAT_OK;
}

} // namespace
} // namespace bobcat

extern "C" {

bobcat_status_t bobcat_plan_storage_bytes(
    const bobcat_plan_spec_t *spec,
    size_t *bytes) {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_geometry_t geom{};
    size_t params_bytes = 0u;
    uint32_t rep_id = 0u;
    bobcat_osd_params_t osd_norm{};
    bobcat_status_t st = bobcat::compute_spec_geometry(
        spec, &geom, &params_bytes, &rep_id, &osd_norm);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat::SpanRef spans[4] = {
        { spec, sizeof(*spec), false },
        { spec->params, params_bytes, false },
        { bytes, sizeof(*bytes), true },
        { nullptr, 0u, false },
    };
    size_t n_spans = 3u;
    if (spec->codec == BOBCAT_CODEC_OSD && osd_norm.profile == BOBCAT_OSD_CUSTOM &&
        osd_norm.generator.data != nullptr && osd_norm.generator.bytes > 0u) {
        spans[n_spans++] = { osd_norm.generator.data, osd_norm.generator.bytes, false };
    }
    st = bobcat::check_no_writable_overlaps(spans, n_spans);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = geom.plan_bytes;
    return BOBCAT_OK;
}

bobcat_status_t bobcat_plan_init(
    const bobcat_context_t *ctx,
    const bobcat_plan_spec_t *spec,
    bobcat_rw_t plan_storage,
    const bobcat_plan_t **out) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(const bobcat_plan_t *))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(plan_storage, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat_geometry_t geom{};
    size_t params_bytes = 0u;
    uint32_t rs1b_rep_id = 0u;
    bobcat_osd_params_t osd_norm{};
    st = bobcat::compute_spec_geometry(spec, &geom, &params_bytes, &rs1b_rep_id, &osd_norm);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { spec, sizeof(*spec), false },
        { spec->params, params_bytes, false },
        { plan_storage.data, plan_storage.bytes, true },
        { out, sizeof(*out), true },
        { nullptr, 0u, false },
    };
    size_t n_spans = 5u;
    if (spec->codec == BOBCAT_CODEC_OSD && osd_norm.profile == BOBCAT_OSD_CUSTOM &&
        osd_norm.generator.data != nullptr && osd_norm.generator.bytes > 0u) {
        spans[n_spans++] = { osd_norm.generator.data, osd_norm.generator.bytes, false };
    }
    st = bobcat::check_no_writable_overlaps(spans, n_spans);
    if (st != BOBCAT_OK) {
        return st;
    }

    if (spec->codec == BOBCAT_CODEC_ADSB) {
        const auto *ap = static_cast<const bobcat_adsb_params_t *>(spec->params);
        if (((ctx->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u) ||
            ((ap->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u)) {
            return BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED;
        }
    }

    if (plan_storage.bytes < geom.plan_bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    memset(plan_storage.data, 0, geom.plan_bytes);
    auto *plan = static_cast<bobcat_plan_t *>(plan_storage.data);
    plan->magic = bobcat::kBobcatPlanMagic;
    plan->self_addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(plan));
    plan->abi_cookie = BOBCAT_SD_ABI_VERSION;
    plan->codec = spec->codec;
    plan->batch = spec->batch;
    plan->ctx = *ctx;
    plan->geom = geom;

    switch (spec->codec) {
        case BOBCAT_CODEC_RS1B: {
            auto *full = static_cast<bobcat::PlanWithRs1b *>(plan_storage.data);
            plan->u.rs1b = *static_cast<const bobcat_rs1b_params_t *>(spec->params);
            if (plan->u.rs1b.soft_mode == 0u) {
                plan->u.rs1b.soft_mode = BOBCAT_RS_GMD_CHASE;
            }
            const bobcat::rs1b::Rs1bPlan *rp = bobcat::rs1b::resolve_rs1b_plan(
                plan->u.rs1b, rs1b_rep_id, &full->rs1b_storage);
            plan->rs1b_plan_ptr = rp;
            plan->rs1b_inline = (rp == &full->rs1b_storage) ? 1u : 0u;
            break;
        }
        case BOBCAT_CODEC_GOLAY_SHORT:
            plan->u.golay_short = *static_cast<const bobcat_golay_short_params_t *>(spec->params);
            if (plan->u.golay_short.algorithm == 0u) {
                plan->u.golay_short.algorithm = BOBCAT_SHORT_ML;
            }
            break;
        case BOBCAT_CODEC_VITERBI_WAVA:
            plan->u.viterbi_wava = *static_cast<const bobcat_viterbi_wava_params_t *>(spec->params);
            if (plan->u.viterbi_wava.list == 0u) {
                plan->u.viterbi_wava.list = (plan->u.viterbi_wava.profile == BOBCAT_TRELLIS_CCSDS_RS) ? 32u : 1u;
            }
            break;
        case BOBCAT_CODEC_MLSE:
            plan->u.mlse = *static_cast<const bobcat_mlse_params_t *>(spec->params);
            if (plan->u.mlse.list == 0u) {
                plan->u.mlse.list = 1u;
            }
            break;
        case BOBCAT_CODEC_OSD: {
            auto *full = static_cast<bobcat::PlanWithOsd *>(plan_storage.data);
            plan->u.osd = osd_norm;
            full->osd_cell_tag = bobcat::verify::make_osd_cell_tag(osd_norm);
            bobcat::osd::load_validated_osd_generator(&osd_norm, full->osd_g);
            plan->u.osd.generator.data = nullptr;
            plan->u.osd.generator.bytes = 0u;
            break;
        }
        case BOBCAT_CODEC_LDPC_HF:
            plan->u.ldpc_hf = *static_cast<const bobcat_ldpc_hf_params_t *>(spec->params);
            if (plan->u.ldpc_hf.iterations == 0u) {
                plan->u.ldpc_hf.iterations = 25u;
            }
            break;
        case BOBCAT_CODEC_VARA_HF:
            plan->u.vara_hf = *static_cast<const bobcat_vara_hf_params_t *>(spec->params);
            break;
        case BOBCAT_CODEC_ADSB:
            plan->u.adsb = *static_cast<const bobcat_adsb_params_t *>(spec->params);
            break;
        case BOBCAT_CODEC_BLE:
            plan->u.ble = *static_cast<const bobcat_ble_params_t *>(spec->params);
            if (plan->u.ble.list == 0u) {
                plan->u.ble.list = 1u;
            }
            break;
        case BOBCAT_CODEC_RFID:
            plan->u.rfid = *static_cast<const bobcat_rfid_params_t *>(spec->params);
            if (plan->u.rfid.profile == BOBCAT_RFID_EPC && plan->u.rfid.line.list == 0u) {
                plan->u.rfid.line.list = 1u;
            }
            break;
        case BOBCAT_CODEC_TPC:
            plan->u.tpc = *static_cast<const bobcat_tpc_params_t *>(spec->params);
            break;
        case BOBCAT_CODEC_QR_MODEL2:
            plan->u.qr_model2 = *static_cast<const bobcat_qr_model2_params_t *>(spec->params);
            break;
        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }

    *out = plan;
    return BOBCAT_OK;
}

bobcat_status_t bobcat_plan_geometry(
    const bobcat_plan_t *plan,
    bobcat_geometry_t *out) {
    bobcat_status_t st = bobcat::validate_plan_handle(plan);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(bobcat_geometry_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bobcat::SpanRef spans[2] = {
        { plan, plan->geom.plan_bytes, false },
        { out, sizeof(*out), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    *out = plan->geom;
    return BOBCAT_OK;
}

bobcat_status_t bobcat_plan_encode(
    const bobcat_plan_t *plan,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t coded) {
    bobcat_status_t st = bobcat::validate_plan_handle(plan);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat::SpanRef plan_spans[4] = {
        { plan, plan->geom.plan_bytes, false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { coded.data, coded.bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(plan_spans, 4u);
    if (st != BOBCAT_OK) {
        return st;
    }

    switch (plan->codec) {
        case BOBCAT_CODEC_RS1B:
            return bobcat::rs1b::rs1b_encode_planned(
                &plan->ctx, &plan->u.rs1b, plan->rs1b_plan_ptr,
                plan->batch, data, workspace, coded);
        case BOBCAT_CODEC_GOLAY_SHORT:
            return bobcat::golay::golay_short_encode_entry(
                &plan->ctx, &plan->u.golay_short, data, workspace, coded);
        case BOBCAT_CODEC_VITERBI_WAVA:
            return bobcat::viterbi::viterbi_wava_encode_entry(
                &plan->ctx, &plan->u.viterbi_wava, data, workspace, coded);
        case BOBCAT_CODEC_MLSE:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        case BOBCAT_CODEC_OSD: {
            const auto *full = reinterpret_cast<const bobcat::PlanWithOsd *>(plan);
            return bobcat::osd::osd_encode_planned(
                &plan->ctx, &plan->u.osd, full->osd_g, data, workspace, coded);
        }
        case BOBCAT_CODEC_LDPC_HF:
            return bobcat::ldpc::ldpc_hf_encode_entry(
                &plan->ctx, &plan->u.ldpc_hf, data, workspace, coded);
        case BOBCAT_CODEC_VARA_HF: {
            const bobcat_round_t rv0 = {
                BOBCAT_HF_DATA,
                0u,
                0u,
                plan->u.vara_hf.session,
                plan->u.vara_hf.sequence,
                plan->u.vara_hf.k,
                plan->u.vara_hf.rate,
            };
            return bobcat::vara_hf::encode_entry(
                &plan->ctx, &plan->u.vara_hf, &rv0, data, workspace, coded);
        }
        case BOBCAT_CODEC_ADSB:
            return bobcat::wireless::adsb_encode_entry(
                &plan->ctx, &plan->u.adsb, data, workspace, coded);
        case BOBCAT_CODEC_BLE:
            return bobcat::wireless::ble_encode_entry(
                &plan->ctx, &plan->u.ble, data, workspace, coded);
        case BOBCAT_CODEC_RFID:
            return bobcat::wireless::rfid_encode_entry(
                &plan->ctx, &plan->u.rfid, data, workspace, coded);
        case BOBCAT_CODEC_TPC:
            return bobcat::tpc::tpc_encode_entry(
                &plan->ctx, &plan->u.tpc, data, workspace, coded);
        case BOBCAT_CODEC_QR_MODEL2:
            return bobcat::qr_model2::qr_model2_encode_entry(
                &plan->ctx, &plan->u.qr_model2, data, workspace, coded);
        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
}

bobcat_status_t bobcat_plan_decode(
    const bobcat_plan_t *plan,
    bobcat_ro_t received,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t decoded,
    bobcat_hard_result_t *reports,
    size_t report_count) {
    bobcat_status_t st = bobcat::validate_plan_handle(plan);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t rep_bytes = 0u;
    if (report_count > 0u) {
        if (reports == nullptr || !bobcat::is_aligned_ptr(reports, alignof(bobcat_hard_result_t))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (!bobcat::checked_mul_size(report_count, sizeof(bobcat_hard_result_t), &rep_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }
    const bobcat::SpanRef plan_spans[6] = {
        { plan, plan->geom.plan_bytes, false },
        { received.data, received.bytes, false },
        { erased.data, erased.bytes, false },
        { workspace.data, workspace.bytes, true },
        { decoded.data, decoded.bytes, true },
        { reports, rep_bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(plan_spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }

    switch (plan->codec) {
        case BOBCAT_CODEC_RS1B:
            return bobcat::rs1b::rs1b_decode_planned(
                &plan->ctx, &plan->u.rs1b, plan->rs1b_plan_ptr,
                plan->batch, received, erased, workspace, decoded, reports, report_count);
        case BOBCAT_CODEC_GOLAY_SHORT:
            if (erased.data != nullptr || erased.bytes != 0u ||
                reports == nullptr || report_count != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            return bobcat::golay::golay_short_decode_entry(
                &plan->ctx, &plan->u.golay_short, received, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_TPC:
            if (erased.data != nullptr || erased.bytes != 0u ||
                reports == nullptr || report_count != 1u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            return bobcat::tpc::tpc_decode_entry(
                &plan->ctx, &plan->u.tpc, received, workspace, decoded, &reports[0]);
        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
}

bobcat_status_t bobcat_plan_decode_soft(
    const bobcat_plan_t *plan,
    const bobcat_rx_t *rx,
    bobcat_ro_t aux,
    bobcat_rw_t workspace,
    bobcat_rw_t decoded,
    bobcat_soft_result_t *reports,
    size_t report_count) {
    bobcat_status_t st = bobcat::validate_plan_handle(plan);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t rep_bytes = 0u;
    if (report_count > 0u) {
        if (reports == nullptr || !bobcat::is_aligned_ptr(reports, alignof(bobcat_soft_result_t))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (!bobcat::checked_mul_size(report_count, sizeof(bobcat_soft_result_t), &rep_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }
    const bobcat::SpanRef plan_spans[5] = {
        { plan, plan->geom.plan_bytes, false },
        { aux.data, aux.bytes, false },
        { workspace.data, workspace.bytes, true },
        { decoded.data, decoded.bytes, true },
        { reports, rep_bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(plan_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }

    if (plan->codec == BOBCAT_CODEC_RS1B) {
        return bobcat::rs1b::rs1b_decode_soft_planned(
            &plan->ctx, &plan->u.rs1b, plan->rs1b_plan_ptr,
            rx, plan->batch, aux, workspace, decoded, reports, report_count);
    }

    if (reports == nullptr || report_count != 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (plan->codec != BOBCAT_CODEC_ADSB && (aux.data != nullptr || aux.bytes != 0u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    switch (plan->codec) {
        case BOBCAT_CODEC_GOLAY_SHORT:
            return bobcat::golay::golay_short_decode_soft_entry(
                &plan->ctx, &plan->u.golay_short, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_VITERBI_WAVA:
            return bobcat::viterbi::viterbi_wava_decode_entry(
                &plan->ctx, &plan->u.viterbi_wava, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_MLSE:
            return bobcat::viterbi::mlse_decode_entry(
                &plan->ctx, &plan->u.mlse, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_OSD: {
            const auto *full = reinterpret_cast<const bobcat::PlanWithOsd *>(plan);
            return bobcat::osd::osd_decode_planned(
                &plan->ctx, &plan->u.osd, full->osd_g, &full->osd_cell_tag,
                rx, workspace, decoded, &reports[0]);
        }
        case BOBCAT_CODEC_LDPC_HF:
            return bobcat::ldpc::ldpc_hf_decode_entry(
                &plan->ctx, &plan->u.ldpc_hf, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_VARA_HF:
            return bobcat::vara_hf::single_round_decode_planned(
                &plan->ctx, &plan->u.vara_hf, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_ADSB:
            return bobcat::wireless::adsb_decode_entry(
                &plan->ctx, &plan->u.adsb, rx, aux, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_BLE:
            return bobcat::wireless::ble_decode_entry(
                &plan->ctx, &plan->u.ble, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_RFID:
            return bobcat::wireless::rfid_decode_entry(
                &plan->ctx, &plan->u.rfid, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_TPC:
            return bobcat::tpc::tpc_decode_soft_entry(
                &plan->ctx, &plan->u.tpc, rx, workspace, decoded, &reports[0]);
        case BOBCAT_CODEC_QR_MODEL2:
            return bobcat::qr_model2::qr_model2_decode_soft_entry(
                &plan->ctx, &plan->u.qr_model2, rx, workspace, decoded, &reports[0]);
        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
}

} // extern "C"
