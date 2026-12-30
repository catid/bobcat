/*
 * Bobcat Soft-Decision Standards Suite (BOBCAT_SOFT_DECISION_1.0) — Freestanding C++20 wrapper
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_SOFT_DECISION_HPP
#define BOBCAT_SOFT_DECISION_HPP

#include "bobcat/soft_decision.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

namespace bobcat::soft_decision {

inline bobcat_ro_t as_ro(std::span<const uint8_t> s) noexcept {
    return bobcat_ro_t{ s.empty() ? nullptr : s.data(), s.size() };
}

inline bobcat_ro_t as_ro(std::span<const std::byte> s) noexcept {
    return bobcat_ro_t{ s.empty() ? nullptr : s.data(), s.size() };
}

inline bobcat_rw_t as_rw(std::span<uint8_t> s) noexcept {
    return bobcat_rw_t{ s.empty() ? nullptr : s.data(), s.size() };
}

inline bobcat_rw_t as_rw(std::span<std::byte> s) noexcept {
    return bobcat_rw_t{ s.empty() ? nullptr : s.data(), s.size() };
}

inline bobcat_llr_t llr_span(std::span<const int8_t> s) noexcept {
    return bobcat_llr_t{ s.empty() ? nullptr : s.data(), s.size(), s.empty() ? 0u : 8u };
}

inline bobcat_llr_t llr_span(std::span<const int16_t> s) noexcept {
    return bobcat_llr_t{ s.empty() ? nullptr : s.data(), s.size(), s.empty() ? 0u : 16u };
}

struct HardOutcome {
    bobcat_status_t status = BOBCAT_ERR_INVALID_ARG;
    bool has_diag = false;
    bobcat_hard_result_t report{};

    [[nodiscard]] constexpr bool ok() const noexcept { return status == BOBCAT_OK; }
    [[nodiscard]] constexpr bool uncorrectable() const noexcept {
        return status == BOBCAT_ERR_UNCORRECTABLE;
    }
};

struct SoftOutcome {
    bobcat_status_t status = BOBCAT_ERR_INVALID_ARG;
    bool has_diag = false;
    bobcat_soft_result_t report{};

    [[nodiscard]] constexpr bool accepted() const noexcept { return status == BOBCAT_OK; }
    [[nodiscard]] constexpr bool rejected() const noexcept {
        return status == BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
};

class Context {
public:
    Context() noexcept = default;

    static bobcat_status_t create(
        Context *out,
        bobcat_isa_t requested = BOBCAT_ISA_AUTO,
        uint32_t flags = 0u) noexcept {
        if (out == nullptr) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        return bobcat_context_init(&out->ctx_, requested, flags);
    }

    [[nodiscard]] bobcat_isa_t active_isa() const noexcept {
        return static_cast<bobcat_isa_t>(ctx_.active_isa);
    }
    [[nodiscard]] const bobcat_context_t *raw() const noexcept { return &ctx_; }

    bobcat_status_t quantize(
        uint32_t sigma2_q20,
        std::span<const int16_t> samples_q12,
        std::span<int8_t> out_q3) const noexcept {
        const bobcat_channel_model_t ch{ sigma2_q20 };
        const bobcat_ro_t in{ samples_q12.empty() ? nullptr : samples_q12.data(),
                              samples_q12.size_bytes() };
        const bobcat_rw_t out{ out_q3.empty() ? nullptr : out_q3.data(), out_q3.size_bytes() };
        return bobcat_quantize(&ctx_, &ch, in, 8u, out);
    }

    bobcat_status_t quantize(
        uint32_t sigma2_q20,
        std::span<const int16_t> samples_q12,
        std::span<int16_t> out_q8) const noexcept {
        const bobcat_channel_model_t ch{ sigma2_q20 };
        const bobcat_ro_t in{ samples_q12.empty() ? nullptr : samples_q12.data(),
                              samples_q12.size_bytes() };
        const bobcat_rw_t out{ out_q8.empty() ? nullptr : out_q8.data(), out_q8.size_bytes() };
        return bobcat_quantize(&ctx_, &ch, in, 16u, out);
    }

private:
    bobcat_context_t ctx_{};
};

class WorkspaceView {
public:
    constexpr WorkspaceView() noexcept = default;
    constexpr explicit WorkspaceView(std::span<std::byte> storage) noexcept
        : span_(storage) {}
    explicit WorkspaceView(std::span<uint8_t> storage) noexcept
        : span_(reinterpret_cast<std::byte *>(storage.data()), storage.size()) {}

    [[nodiscard]] bobcat_rw_t rw() const noexcept { return as_rw(span_); }
    [[nodiscard]] bobcat_ro_t ro() const noexcept {
        return bobcat_ro_t{ span_.empty() ? nullptr : span_.data(), span_.size() };
    }
    [[nodiscard]] constexpr size_t size_bytes() const noexcept { return span_.size(); }

private:
    std::span<std::byte> span_{};
};

/* Storage is inline. Do not place the 512 KiB default on a thread stack: it
 * equals the whole default stack of an iOS secondary thread. Use static
 * storage, or wrap a 64-byte-aligned heap buffer in WorkspaceView. */
template <size_t CapacityBytes = 524288u>
class Workspace {
    static_assert((CapacityBytes % BOBCAT_WORKSPACE_ALIGN) == 0u,
                  "Workspace CapacityBytes must be a multiple of 64");
public:
    Workspace() noexcept = default;
private:
    Workspace(const Workspace &);
    void operator=(const Workspace &);
public:

    [[nodiscard]] WorkspaceView view() noexcept {
        return WorkspaceView(std::span<std::byte>(buf_.data(), buf_.size()));
    }
    [[nodiscard]] bobcat_rw_t rw() noexcept { return view().rw(); }
    [[nodiscard]] bobcat_ro_t ro() const noexcept {
        return bobcat_ro_t{ buf_.data(), buf_.size() };
    }
    [[nodiscard]] static constexpr size_t capacity() noexcept { return CapacityBytes; }

private:
    alignas(BOBCAT_WORKSPACE_ALIGN) std::array<std::byte, CapacityBytes> buf_{};
};

inline bobcat_verify_policy_t default_verify_policy() noexcept {
    bobcat_verify_policy_t pol{};
    (void)bobcat_verify_policy_init(&pol);
    return pol;
}

[[nodiscard]] inline constexpr size_t decoded_bytes(const bobcat_geometry_t &g) noexcept {
    return (g.codec == static_cast<uint32_t>(BOBCAT_CODEC_RS1B) ||
            g.codec == static_cast<uint32_t>(BOBCAT_CODEC_ADSB))
        ? g.wire_bytes
        : g.data_bytes;
}

class PlanView {
public:
    constexpr PlanView() noexcept = default;

    static bobcat_status_t init(
        const Context &ctx,
        const bobcat_plan_spec_t &spec,
        std::span<std::byte> plan_storage,
        PlanView *out) noexcept {
        if (out == nullptr) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        const bobcat_plan_t *p = nullptr;
        const bobcat_status_t st = bobcat_plan_init(ctx.raw(), &spec, as_rw(plan_storage), &p);
        if (st != BOBCAT_OK) {
            return st;
        }
        bobcat_geometry_t g{};
        const bobcat_status_t gst = bobcat_plan_geometry(p, &g);
        if (gst != BOBCAT_OK) {
            return gst;
        }
        out->plan_ = p;
        out->geom_ = g;
        return BOBCAT_OK;
    }

    [[nodiscard]] const bobcat_plan_t *raw() const noexcept { return plan_; }
    [[nodiscard]] const bobcat_geometry_t &geometry() const noexcept { return geom_; }
    [[nodiscard]] constexpr size_t decoded_bytes() const noexcept { return bobcat::soft_decision::decoded_bytes(geom_); }

    bobcat_status_t encode(
        std::span<const uint8_t> data,
        WorkspaceView ws,
        std::span<uint8_t> coded) const noexcept {
        return bobcat_plan_encode(plan_, as_ro(data), ws.rw(), as_rw(coded));
    }

    HardOutcome decode(
        std::span<const uint8_t> received,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<const uint8_t> erased = {}) const noexcept {
        HardOutcome out{};
        if (plan_ != nullptr) {
            bobcat_geometry_t live_geom{};
            const bobcat_status_t gst = bobcat_plan_geometry(plan_, &live_geom);
            if (gst != BOBCAT_OK) {
                out.status = gst;
                return out;
            }
            if (live_geom.max_batch != 1u) {
                out.status = BOBCAT_ERR_INVALID_ARG;
                return out;
            }
        }
        out.status = bobcat_plan_decode(
            plan_, as_ro(received), as_ro(erased), ws.rw(), as_rw(decoded), &out.report, 1u);
        if (out.status == BOBCAT_OK) {
            out.has_diag = true;
        } else if (out.status == BOBCAT_ERR_UNCORRECTABLE) {
            size_t cnt = 0u;
            if (bobcat_workspace_hard_diag(ws.ro(), &out.report, 1u, &cnt) == BOBCAT_OK && cnt > 0u) {
                out.has_diag = true;
            }
        }
        return out;
    }

    bobcat_status_t decode_batch(
        std::span<const uint8_t> received,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<bobcat_hard_result_t> reports,
        std::span<const uint8_t> erased = {}) const noexcept {
        return bobcat_plan_decode(
            plan_,
            as_ro(received),
            as_ro(erased),
            ws.rw(),
            as_rw(decoded),
            reports.empty() ? nullptr : reports.data(),
            reports.size());
    }

    SoftOutcome decode_soft(
        const bobcat_rx_t &rx,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<const uint8_t> aux = {}) const noexcept {
        SoftOutcome out{};
        if (plan_ != nullptr) {
            bobcat_geometry_t live_geom{};
            const bobcat_status_t gst = bobcat_plan_geometry(plan_, &live_geom);
            if (gst != BOBCAT_OK) {
                out.status = gst;
                return out;
            }
            if (live_geom.max_batch != 1u) {
                out.status = BOBCAT_ERR_INVALID_ARG;
                return out;
            }
        }
        out.status = bobcat_plan_decode_soft(
            plan_, &rx, as_ro(aux), ws.rw(), as_rw(decoded), &out.report, 1u);
        if (out.status == BOBCAT_OK) {
            out.has_diag = true;
        } else if ((out.status == BOBCAT_ERR_REJECTED_UNVERIFIED ||
                    out.status == BOBCAT_ERR_UNCORRECTABLE) &&
                   bobcat_workspace_soft_diag(ws.ro(), &out.report) == BOBCAT_OK) {
            out.has_diag = true;
        }
        return out;
    }

    bobcat_status_t decode_soft_batch(
        std::span<const bobcat_rx_t> rx_batch,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<bobcat_soft_result_t> reports,
        std::span<const uint8_t> aux = {}) const noexcept {
        if (plan_ != nullptr) {
            bobcat_geometry_t live_geom{};
            const bobcat_status_t gst = bobcat_plan_geometry(plan_, &live_geom);
            if (gst != BOBCAT_OK) {
                return gst;
            }
            if (rx_batch.size() != live_geom.max_batch) {
                return BOBCAT_ERR_INVALID_ARG;
            }
        }
        return bobcat_plan_decode_soft(
            plan_,
            rx_batch.empty() ? nullptr : rx_batch.data(),
            as_ro(aux),
            ws.rw(),
            as_rw(decoded),
            reports.empty() ? nullptr : reports.data(),
            reports.size());
    }

private:
    const bobcat_plan_t *plan_ = nullptr;
    bobcat_geometry_t geom_{};
};

template <size_t PlanStorageBytes = 16384u>
class Plan {
    static_assert((PlanStorageBytes % BOBCAT_WORKSPACE_ALIGN) == 0u,
                  "PlanStorageBytes must be a multiple of 64");
public:
    Plan() noexcept = default;
private:
    Plan(const Plan &);
    void operator=(const Plan &);
public:

    /* Note: Reinitializing a Plan in place invalidates any previously copied PlanView. */
    bobcat_status_t init(const Context &ctx, const bobcat_plan_spec_t &spec) noexcept {
        return PlanView::init(
            ctx, spec, std::span<std::byte>(storage_.data(), storage_.size()), &view_);
    }

    [[nodiscard]] const PlanView &view() const noexcept { return view_; }
    [[nodiscard]] const bobcat_geometry_t &geometry() const noexcept { return view_.geometry(); }
    [[nodiscard]] constexpr size_t decoded_bytes() const noexcept { return view_.decoded_bytes(); }

    bobcat_status_t encode(
        std::span<const uint8_t> data,
        WorkspaceView ws,
        std::span<uint8_t> coded) const noexcept {
        return view_.encode(data, ws, coded);
    }

    HardOutcome decode(
        std::span<const uint8_t> received,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<const uint8_t> erased = {}) const noexcept {
        return view_.decode(received, ws, decoded, erased);
    }

    bobcat_status_t decode_batch(
        std::span<const uint8_t> received,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<bobcat_hard_result_t> reports,
        std::span<const uint8_t> erased = {}) const noexcept {
        return view_.decode_batch(received, ws, decoded, reports, erased);
    }

    SoftOutcome decode_soft(
        const bobcat_rx_t &rx,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<const uint8_t> aux = {}) const noexcept {
        return view_.decode_soft(rx, ws, decoded, aux);
    }

    bobcat_status_t decode_soft_batch(
        std::span<const bobcat_rx_t> rx_batch,
        WorkspaceView ws,
        std::span<uint8_t> decoded,
        std::span<bobcat_soft_result_t> reports,
        std::span<const uint8_t> aux = {}) const noexcept {
        return view_.decode_soft_batch(rx_batch, ws, decoded, reports, aux);
    }

private:
    alignas(BOBCAT_WORKSPACE_ALIGN) std::array<std::byte, PlanStorageBytes> storage_{};
    PlanView view_{};
};

template <size_t MaxK = 2048u>
class HfSession {
    static constexpr size_t kStorageBytes = 512u + 32u * MaxK;
public:
    HfSession() noexcept = default;
private:
    HfSession(const HfSession &);
    void operator=(const HfSession &);
public:

    bobcat_status_t init(
        const Context &ctx,
        const bobcat_vara_hf_params_t &params,
        const bobcat_verify_policy_t &policy) noexcept {
        size_t req_state_bytes = 0u;
        const bobcat_status_t sbt = bobcat_vara_hf_state_bytes(&params, &req_state_bytes);
        if (sbt != BOBCAT_OK) {
            return sbt;
        }
        if (storage_.size() < req_state_bytes) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        const bobcat_context_t staged_ctx = *ctx.raw();
        bobcat_vara_state_t *staged_state = nullptr;
        const bobcat_status_t st = bobcat_vara_hf_init(
            &staged_ctx, &params, &policy,
            bobcat_rw_t{ storage_.data(), storage_.size() }, &staged_state);
        if (st != BOBCAT_OK) {
            return st;
        }
        ctx_ = staged_ctx;
        state_ = staged_state;
        has_ctx_ = true;
        return BOBCAT_OK;
    }

    bobcat_status_t combine(
        const bobcat_round_t &round,
        bobcat_llr_t data_llrs,
        WorkspaceView ws,
        bobcat_llr_t ref_llrs = bobcat_llr_t{ nullptr, 0u, 0u }) noexcept {
        if (!has_ctx_ || state_ == nullptr) {
            return BOBCAT_ERR_BAD_STATE;
        }
        bobcat_rx_t rx{ nullptr, data_llrs, ref_llrs };
        return bobcat_vara_hf_combine(&ctx_, state_, &round, &rx, ws.rw());
    }

    SoftOutcome decode(WorkspaceView ws, std::span<uint8_t> dst_payload) const noexcept {
        SoftOutcome out{};
        if (!has_ctx_ || state_ == nullptr) {
            out.status = BOBCAT_ERR_BAD_STATE;
            return out;
        }
        out.status = bobcat_vara_hf_decode(
            &ctx_, state_, ws.rw(), as_rw(dst_payload), &out.report);
        if (out.status == BOBCAT_OK) {
            out.has_diag = true;
        } else if ((out.status == BOBCAT_ERR_REJECTED_UNVERIFIED ||
                    out.status == BOBCAT_ERR_UNCORRECTABLE) &&
                   bobcat_workspace_soft_diag(ws.ro(), &out.report) == BOBCAT_OK) {
            out.has_diag = true;
        }
        return out;
    }

    bobcat_status_t ack(
        std::span<const uint8_t> trusted_payload,
        WorkspaceView ws,
        std::span<uint8_t> dst_coded) const noexcept {
        if (!has_ctx_ || state_ == nullptr) {
            return BOBCAT_ERR_BAD_STATE;
        }
        return bobcat_vara_hf_ack(
            &ctx_, state_, as_ro(trusted_payload), ws.rw(), as_rw(dst_coded));
    }

private:
    alignas(BOBCAT_WORKSPACE_ALIGN) std::array<std::byte, kStorageBytes> storage_{};
    bobcat_context_t ctx_{};
    bobcat_vara_state_t *state_ = nullptr;
    bool has_ctx_ = false;
};


inline bobcat_status_t tpc_workspace_bytes(
    const bobcat_tpc_params_t &p,
    size_t *bytes) noexcept {
    return bobcat_tpc_workspace_bytes(&p, bytes);
}

inline bobcat_status_t tpc_encode(
    const Context &ctx,
    const bobcat_tpc_params_t &p,
    std::span<const uint8_t> data,
    WorkspaceView ws,
    std::span<uint8_t> codeword) noexcept {
    return bobcat_tpc_encode(ctx.raw(), &p, as_ro(data), ws.rw(), as_rw(codeword));
}

inline HardOutcome tpc_decode(
    const Context &ctx,
    const bobcat_tpc_params_t &p,
    std::span<const uint8_t> received,
    WorkspaceView ws,
    std::span<uint8_t> data) noexcept {
    HardOutcome out{};
    out.status = bobcat_tpc_decode(ctx.raw(), &p, as_ro(received), ws.rw(), as_rw(data), &out.report);
    if (out.status == BOBCAT_OK) {
        out.has_diag = true;
    } else if (out.status == BOBCAT_ERR_UNCORRECTABLE) {
        size_t cnt = 0u;
        if (bobcat_workspace_hard_diag(ws.ro(), &out.report, 1u, &cnt) == BOBCAT_OK && cnt > 0u) {
            out.has_diag = true;
        }
    }
    return out;
}

inline SoftOutcome tpc_decode_soft(
    const Context &ctx,
    const bobcat_tpc_params_t &p,
    const bobcat_rx_t &rx,
    WorkspaceView ws,
    std::span<uint8_t> data) noexcept {
    SoftOutcome out{};
    out.status = bobcat_tpc_decode_soft(ctx.raw(), &p, &rx, ws.rw(), as_rw(data), &out.report);
    if (out.status == BOBCAT_OK) {
        out.has_diag = true;
    } else if ((out.status == BOBCAT_ERR_REJECTED_UNVERIFIED || out.status == BOBCAT_ERR_UNCORRECTABLE) &&
               bobcat_workspace_soft_diag(ws.ro(), &out.report) == BOBCAT_OK) {
        out.has_diag = true;
    }
    return out;
}

inline bobcat_status_t qr_model2_geometry(
    const bobcat_qr_model2_params_t &p,
    bobcat_qr_model2_geometry_t *out) noexcept {
    return bobcat_qr_model2_geometry(&p, out);
}

inline bobcat_status_t qr_model2_encode(
    const Context &ctx,
    const bobcat_qr_model2_params_t &p,
    std::span<const uint8_t> data,
    WorkspaceView ws,
    std::span<uint8_t> output) noexcept {
    return bobcat_qr_model2_encode(ctx.raw(), &p, as_ro(data), ws.rw(), as_rw(output));
}

inline SoftOutcome qr_model2_decode_soft(
    const Context &ctx,
    const bobcat_qr_model2_params_t &p,
    const bobcat_rx_t &rx,
    WorkspaceView ws,
    std::span<uint8_t> data) noexcept {
    SoftOutcome out{};
    out.status = bobcat_qr_model2_decode_soft(ctx.raw(), &p, &rx, ws.rw(), as_rw(data), &out.report);
    if (out.status == BOBCAT_OK) {
        out.has_diag = true;
    } else if ((out.status == BOBCAT_ERR_REJECTED_UNVERIFIED || out.status == BOBCAT_ERR_UNCORRECTABLE) &&
               bobcat_workspace_soft_diag(ws.ro(), &out.report) == BOBCAT_OK) {
        out.has_diag = true;
    }
    return out;
}

} // namespace bobcat::soft_decision

#endif // BOBCAT_SOFT_DECISION_HPP
