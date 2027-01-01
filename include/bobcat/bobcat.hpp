/*
 * Bobcat (BOBCAT_2.0) — Freestanding C++20 std::span / zero-heap / zero-exception wrapper
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_HPP
#define BOBCAT_HPP

#include "bobcat/bobcat.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace bobcat {

enum class Effort : uint32_t {
    UltraFast = BOBCAT_EFFORT_ULTRA_FAST,
    Fast      = BOBCAT_EFFORT_FAST,
    Balanced  = BOBCAT_EFFORT_BALANCED,
    Deep      = BOBCAT_EFFORT_DEEP,
};

inline constexpr uint32_t kFlagLowRam32K       = BOBCAT_FLAG_LOW_RAM_32K;
inline constexpr uint32_t kFlagAllowUnverified = BOBCAT_FLAG_ALLOW_UNVERIFIED;
inline constexpr uint32_t kFlagGreedyOnly      = BOBCAT_FLAG_GREEDY_ONLY;

[[nodiscard]] constexpr size_t packed_bytes(uint32_t bits) noexcept {
    return (static_cast<size_t>(bits) + 7u) >> 3u;
}

[[nodiscard]] inline bool params_valid(uint32_t n_bits, uint32_t k_bits) noexcept {
    return bobcat_params_valid(n_bits, k_bits);
}

[[nodiscard]] inline size_t scratch_bytes(
    uint32_t n_bits,
    uint32_t k_bits,
    Effort effort = Effort::Deep,
    uint32_t flags = 0u) noexcept {
    return bobcat_scratch_bytes(
        n_bits, k_bits, static_cast<bobcat_effort_t>(effort), flags);
}

class WorkspaceView {
public:
    constexpr WorkspaceView() noexcept = default;
    constexpr explicit WorkspaceView(std::span<std::byte> storage) noexcept
        : span_(storage) {}
    explicit WorkspaceView(std::span<uint8_t> storage) noexcept
        : span_(reinterpret_cast<std::byte *>(storage.data()), storage.size()) {}

    [[nodiscard]] constexpr void *data() const noexcept {
        return span_.empty() ? nullptr : span_.data();
    }
    [[nodiscard]] constexpr size_t size_bytes() const noexcept {
        return span_.size();
    }

private:
    std::span<std::byte> span_{};
};

/* Inline 64-byte-aligned scratch buffer. Avoid placing the 512 KiB default
 * Workspace on small secondary thread stacks (use Workspace<32768u> with
 * BOBCAT_FLAG_LOW_RAM_32K, static/thread_local storage, or heap WorkspaceView). */
template <size_t CapacityBytes = 524288u>
class Workspace {
    static_assert((CapacityBytes % BOBCAT_WORKSPACE_ALIGN) == 0u,
                  "Workspace CapacityBytes must be a multiple of 64");
public:
    Workspace() noexcept = default;
    Workspace(const Workspace &) = delete;
    Workspace &operator=(const Workspace &) = delete;

    [[nodiscard]] WorkspaceView view() noexcept {
        return WorkspaceView(std::span<std::byte>(buf_.data(), buf_.size()));
    }
    [[nodiscard]] void *data() noexcept { return buf_.data(); }
    [[nodiscard]] static constexpr size_t capacity() noexcept { return CapacityBytes; }

private:
    alignas(BOBCAT_WORKSPACE_ALIGN) std::array<std::byte, CapacityBytes> buf_{};
};

using WorkspaceL1 = Workspace<32768u>;
using WorkspaceL2 = Workspace<524288u>;

struct Options {
    Effort effort = Effort::Deep;
    uint32_t flags = 0u;
    uint32_t max_verify_calls = BOBCAT_DEFAULT_VERIFY_CALLS;
    bobcat_isa_t isa = BOBCAT_ISA_AUTO;
    bobcat_verify_fn verify_cb = nullptr;
    void *verify_ctx = nullptr;
    std::span<const uint8_t> known_mask{};
    std::span<const uint8_t> known_bits{};
};

struct DecodeOutcome {
    bobcat_status_t status = BOBCAT_ERR_INVALID_ARG;
    bobcat_diag_t diag{};

    [[nodiscard]] constexpr bool ok() const noexcept { return status == BOBCAT_OK; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return ok(); }
    [[nodiscard]] constexpr bool verified() const noexcept {
        return status == BOBCAT_OK && (diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) != 0u;
    }
};

namespace detail {

inline bool prepare_c_opts(
    uint32_t k_bits,
    const Options &opts,
    bobcat_decode_opts_t *out_c) noexcept {
    const size_t k_bytes = packed_bytes(k_bits);
    if (!opts.known_mask.empty() || !opts.known_bits.empty()) {
        if (opts.known_mask.size() < k_bytes || opts.known_bits.size() < k_bytes) {
            return false;
        }
    }
    out_c->effort = static_cast<bobcat_effort_t>(opts.effort);
    out_c->flags = opts.flags;
    out_c->max_verify_calls = opts.max_verify_calls;
    out_c->isa = opts.isa;
    out_c->verify_cb = opts.verify_cb;
    out_c->verify_ctx = opts.verify_ctx;
    out_c->known_mask = opts.known_mask.empty() ? nullptr : opts.known_mask.data();
    out_c->known_bits = opts.known_bits.empty() ? nullptr : opts.known_bits.data();
    return true;
}

template <class Fn>
inline constexpr bool kIsVerifyCallable =
    std::is_invocable_r_v<bool, Fn &, std::span<const uint8_t>, uint32_t> ||
    std::is_invocable_r_v<bool, Fn &, const uint8_t *, uint32_t>;

// Keep an addressable reference even when a bare function is passed.
template <class Fn>
struct VerifyRef { Fn &fn; };

template <class Fn>
bool verify_trampoline(const uint8_t *cand_bytes, uint32_t k_bits, void *ctx) noexcept {
    auto &fn = static_cast<VerifyRef<Fn> *>(ctx)->fn;
    if constexpr (std::is_invocable_r_v<bool, Fn &, std::span<const uint8_t>, uint32_t>) {
        return fn(std::span<const uint8_t>(cand_bytes, packed_bytes(k_bits)), k_bits);
    } else {
        return fn(cand_bytes, k_bits);
    }
}

} // namespace detail

inline bobcat_status_t encode(
    uint32_t n_bits,
    uint32_t k_bits,
    std::span<const uint8_t> msg_bytes,
    std::span<uint8_t> codeword_bytes) noexcept {
    if (!bobcat_params_valid(n_bits, k_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (msg_bytes.size() < packed_bytes(k_bits) ||
        codeword_bytes.size() < packed_bytes(n_bits)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_encode(n_bits, k_bits, msg_bytes.data(), codeword_bytes.data());
}

[[nodiscard]] inline uint64_t wire_fingerprint_u64(uint32_t n, uint32_t k) noexcept {
    return bobcat_wire_fingerprint(n, k);
}

[[nodiscard]] inline size_t plan_bytes(uint32_t n, uint32_t k) noexcept {
    return bobcat_plan_bytes(n, k);
}

[[nodiscard]] inline bobcat_status_t plan_init(
    uint32_t n, uint32_t k, WorkspaceView storage) noexcept {
    return bobcat_fec_plan_init(n, k, storage.data(), storage.size_bytes());
}

using PlanInfo = bobcat_plan_info_t;

// An immutable, non-owning view. A plan and a scratch workspace must be
// disjoint, and their backing storage must outlive all calls using them.
class PlanView {
public:
    explicit constexpr PlanView(std::span<const std::byte> storage) noexcept
        : data_(storage.data()), size_(storage.size()) {}
    explicit constexpr PlanView(std::span<const uint8_t> storage) noexcept
        : data_(storage.data()), size_(storage.size()) {}
    explicit constexpr PlanView(WorkspaceView storage) noexcept
        : data_(storage.data()), size_(storage.size_bytes()) {}

    [[nodiscard]] constexpr const void *data() const noexcept { return data_; }
    [[nodiscard]] bobcat_status_t info(PlanInfo &out) const noexcept {
        if (size_ < BOBCAT_WORKSPACE_ALIGN)
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        PlanInfo value{};
        const auto status = bobcat_plan_info(data_, &value);
        if (status != BOBCAT_OK)
            return status;
        if (value.plan_bytes > size_)
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        const auto plan = reinterpret_cast<uintptr_t>(data_);
        const auto dst = reinterpret_cast<uintptr_t>(&out);
        if (dst >= plan ? dst - plan < value.plan_bytes : plan - dst < sizeof(out))
            return BOBCAT_ERR_OVERLAP;
        out = value;
        return BOBCAT_OK;
    }

private:
    const void *data_;
    size_t size_;
};

[[nodiscard]] inline bobcat_status_t encode_with_plan(
    PlanView plan, std::span<const uint8_t> msg, std::span<uint8_t> cw) noexcept {
    PlanInfo info{};
    const auto status = plan.info(info);
    if (status != BOBCAT_OK)
        return status;
    if (msg.size() < packed_bytes(info.k_bits) || cw.size() < packed_bytes(info.n_bits))
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    return bobcat_encode_with_plan(plan.data(), msg.data(), cw.data());
}

namespace detail {
template <typename Sample>
inline DecodeOutcome decode_samples(
    uint32_t n, uint32_t k, const PlanView *plan, std::span<const Sample> llr,
    WorkspaceView scratch, std::span<uint8_t> out, const Options &opts) noexcept {
    DecodeOutcome res{};
    if (plan) {
        PlanInfo info{};
        res.status = plan->info(info);
        if (res.status != BOBCAT_OK)
            return res;
        n = info.n_bits;
        k = info.k_bits;
    } else if (!bobcat_params_valid(n, k)) {
        return res;
    }
    bobcat_decode_opts_t c{};
    if (llr.size() < n || out.size() < packed_bytes(k) || !prepare_c_opts(k, opts, &c)) {
        res.status = BOBCAT_ERR_BUFFER_TOO_SMALL;
        return res;
    }
    void *work = scratch.data();
    const size_t bytes = scratch.size_bytes();
    if constexpr (std::is_same_v<Sample, int16_t>) {
        res.status = plan
            ? bobcat_decode_soft_q8_with_plan(plan->data(), llr.data(), &c, work, bytes, out.data(), &res.diag)
            : bobcat_decode_soft_q8(n, k, llr.data(), &c, work, bytes, out.data(), &res.diag);
    } else {
        res.status = plan
            ? bobcat_decode_soft_with_plan(plan->data(), llr.data(), &c, work, bytes, out.data(), &res.diag)
            : bobcat_decode_soft(n, k, llr.data(), &c, work, bytes, out.data(), &res.diag);
    }
    return res;
}
} // namespace detail

inline DecodeOutcome decode_soft(
    uint32_t n, uint32_t k, std::span<const int8_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, const Options &opts = {}) noexcept {
    return detail::decode_samples(n, k, nullptr, llr, scratch, out, opts);
}

template <class VerifyFn, std::enable_if_t<detail::kIsVerifyCallable<VerifyFn>, int> = 0>
inline DecodeOutcome decode_soft(
    uint32_t n, uint32_t k, std::span<const int8_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, VerifyFn &&verify_fn, Options opts = {}) noexcept {
    detail::VerifyRef<VerifyFn> verify{verify_fn};
    opts.verify_cb = &detail::verify_trampoline<VerifyFn>;
    opts.verify_ctx = &verify;
    return decode_soft(n, k, llr, scratch, out, opts);
}

inline DecodeOutcome decode_soft_q8(
    uint32_t n, uint32_t k, std::span<const int16_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, const Options &opts = {}) noexcept {
    return detail::decode_samples(n, k, nullptr, llr, scratch, out, opts);
}

template <class VerifyFn, std::enable_if_t<detail::kIsVerifyCallable<VerifyFn>, int> = 0>
inline DecodeOutcome decode_soft_q8(
    uint32_t n, uint32_t k, std::span<const int16_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, VerifyFn &&verify_fn, Options opts = {}) noexcept {
    detail::VerifyRef<VerifyFn> verify{verify_fn};
    opts.verify_cb = &detail::verify_trampoline<VerifyFn>;
    opts.verify_ctx = &verify;
    return decode_soft_q8(n, k, llr, scratch, out, opts);
}

inline DecodeOutcome decode_soft_with_plan(
    PlanView plan, std::span<const int8_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, const Options &opts = {}) noexcept {
    return detail::decode_samples(0, 0, &plan, llr, scratch, out, opts);
}

template <class VerifyFn, std::enable_if_t<detail::kIsVerifyCallable<VerifyFn>, int> = 0>
inline DecodeOutcome decode_soft_with_plan(
    PlanView plan, std::span<const int8_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, VerifyFn &&verify_fn, Options opts = {}) noexcept {
    detail::VerifyRef<VerifyFn> verify{verify_fn};
    opts.verify_cb = &detail::verify_trampoline<VerifyFn>;
    opts.verify_ctx = &verify;
    return decode_soft_with_plan(plan, llr, scratch, out, opts);
}

inline DecodeOutcome decode_soft_q8_with_plan(
    PlanView plan, std::span<const int16_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, const Options &opts = {}) noexcept {
    return detail::decode_samples(0, 0, &plan, llr, scratch, out, opts);
}

template <class VerifyFn, std::enable_if_t<detail::kIsVerifyCallable<VerifyFn>, int> = 0>
inline DecodeOutcome decode_soft_q8_with_plan(
    PlanView plan, std::span<const int16_t> llr, WorkspaceView scratch,
    std::span<uint8_t> out, VerifyFn &&verify_fn, Options opts = {}) noexcept {
    detail::VerifyRef<VerifyFn> verify{verify_fn};
    opts.verify_cb = &detail::verify_trampoline<VerifyFn>;
    opts.verify_ctx = &verify;
    return decode_soft_q8_with_plan(plan, llr, scratch, out, opts);
}

inline DecodeOutcome decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    std::span<const uint8_t> codeword_bytes,
    WorkspaceView scratch,
    std::span<uint8_t> msg_out,
    const Options &opts = {}) noexcept {
    DecodeOutcome res{};
    if (!bobcat_params_valid(n_bits, k_bits)) {
        res.status = BOBCAT_ERR_INVALID_ARG;
        return res;
    }
    if (codeword_bytes.size() < packed_bytes(n_bits) ||
        msg_out.size() < packed_bytes(k_bits)) {
        res.status = BOBCAT_ERR_BUFFER_TOO_SMALL;
        return res;
    }
    bobcat_decode_opts_t c_opts{};
    if (!detail::prepare_c_opts(k_bits, opts, &c_opts)) {
        res.status = BOBCAT_ERR_BUFFER_TOO_SMALL;
        return res;
    }
    res.status = bobcat_decode_hard(
        n_bits,
        k_bits,
        codeword_bytes.data(),
        &c_opts,
        scratch.data(),
        scratch.size_bytes(),
        msg_out.data(),
        &res.diag);
    return res;
}

template <class VerifyFn,
          std::enable_if_t<detail::kIsVerifyCallable<VerifyFn>, int> = 0>
inline DecodeOutcome decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    std::span<const uint8_t> codeword_bytes,
    WorkspaceView scratch,
    std::span<uint8_t> msg_out,
    VerifyFn &&verify_fn,
    Options opts = {}) noexcept {
    detail::VerifyRef<VerifyFn> verify{verify_fn};
    opts.verify_cb = &detail::verify_trampoline<VerifyFn>;
    opts.verify_ctx = &verify;
    return decode_hard(n_bits, k_bits, codeword_bytes, scratch, msg_out, opts);
}

/* Layer-2 opt-in C++20 wrappers */
[[nodiscard]] inline int8_t boxplus_q4_i8(int8_t a_q4, int8_t b_q4) noexcept {
    return bobcat_boxplus_q4_i8(a_q4, b_q4);
}

inline bobcat_status_t boxplus_q4_array(
    std::span<const int8_t> a_q4,
    std::span<const int8_t> b_q4,
    std::span<int8_t> out_q4) noexcept {
    if (b_q4.size() < a_q4.size() || out_q4.size() < a_q4.size()) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_boxplus_q4_array(
        a_q4.empty() ? nullptr : a_q4.data(),
        b_q4.empty() ? nullptr : b_q4.data(),
        a_q4.size(),
        out_q4.empty() ? nullptr : out_q4.data());
}

inline bobcat_status_t combine_xor_q4(
    uint32_t n_bits,
    std::span<const int8_t> rx_target_llr_q4,
    std::span<const int8_t> rx_xor_llr_q4,
    std::span<const uint8_t> partner_codeword_bytes,
    std::span<int8_t> out_llr_q4) noexcept {
    if ((!rx_target_llr_q4.empty() && rx_target_llr_q4.size() < static_cast<size_t>(n_bits)) ||
        rx_xor_llr_q4.size() < static_cast<size_t>(n_bits) ||
        partner_codeword_bytes.size() < packed_bytes(n_bits) ||
        out_llr_q4.size() < static_cast<size_t>(n_bits)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_combine_xor_q4(
        n_bits,
        rx_target_llr_q4.empty() ? nullptr : rx_target_llr_q4.data(),
        rx_xor_llr_q4.data(),
        partner_codeword_bytes.data(),
        out_llr_q4.data());
}

inline bobcat_status_t glare_filter_q4(
    std::span<const int16_t> raw_samples_q3,
    std::span<int8_t> out_llr_q4,
    std::span<const uint8_t> sat_mask_bytes = {}) noexcept {
    if (out_llr_q4.size() < raw_samples_q3.size()) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if (!sat_mask_bytes.empty() &&
        sat_mask_bytes.size() < ((raw_samples_q3.size() + 7u) >> 3u)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_glare_filter_q4(
        raw_samples_q3.empty() ? nullptr : raw_samples_q3.data(),
        sat_mask_bytes.empty() ? nullptr : sat_mask_bytes.data(),
        raw_samples_q3.size(),
        out_llr_q4.empty() ? nullptr : out_llr_q4.data());
}

inline bobcat_status_t glare_filter_quads224_q4(
    std::span<const int16_t> raw_q3,
    std::span<int8_t> out_q4,
    std::span<const uint8_t> sat_lsb = {}) noexcept {
    if (raw_q3.size() < 4u || raw_q3.size() > 224u || (raw_q3.size() & 3u) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (out_q4.size() < raw_q3.size()) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if (!sat_lsb.empty() && sat_lsb.size() < ((raw_q3.size() + 7u) >> 3u)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_glare_filter_quads224_q4(
        raw_q3.data(),
        sat_lsb.empty() ? nullptr : sat_lsb.data(),
        static_cast<uint32_t>(raw_q3.size()),
        out_q4.data());
}

inline bobcat_status_t filter_quads(
    const int16_t *raw_q3,
    const uint8_t *sat_lsb,
    uint32_t valid_symbols,
    int8_t *out_q4) noexcept {
    return bobcat_glare_filter_quads224_q4(raw_q3, sat_lsb, valid_symbols, out_q4);
}

inline bobcat_status_t filter_quads(
    std::span<const int16_t> raw_q3,
    std::span<int8_t> out_q4,
    std::span<const uint8_t> sat_lsb = {}) noexcept {
    return glare_filter_quads224_q4(raw_q3, out_q4, sat_lsb);
}

inline bobcat_status_t sip40_seal(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    std::span<const uint8_t, BOBCAT_SIP40_KEY_BYTES> mac_key,
    std::span<const uint8_t, BOBCAT_SIP40_KEY_BYTES> whiten_key,
    std::span<const uint8_t> payload_bytes,
    std::span<uint8_t> framed_msg_out) noexcept {
    if (k_bits <= BOBCAT_SIP40_TAG_BITS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (payload_bytes.size() < packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS) ||
        framed_msg_out.size() < packed_bytes(k_bits)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_sip40_seal(
        n_bits,
        k_bits,
        frame_id,
        mac_key.data(),
        whiten_key.data(),
        payload_bytes.data(),
        framed_msg_out.data());
}

inline bobcat_status_t sip40_open(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    std::span<const uint8_t, BOBCAT_SIP40_KEY_BYTES> mac_key,
    std::span<const uint8_t, BOBCAT_SIP40_KEY_BYTES> whiten_key,
    std::span<const uint8_t> framed_msg_bytes,
    std::span<uint8_t> payload_out = {}) noexcept {
    if (k_bits <= BOBCAT_SIP40_TAG_BITS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (framed_msg_bytes.size() < packed_bytes(k_bits)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if (!payload_out.empty() &&
        payload_out.size() < packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return bobcat_sip40_open(
        n_bits,
        k_bits,
        frame_id,
        mac_key.data(),
        whiten_key.data(),
        framed_msg_bytes.data(),
        payload_out.empty() ? nullptr : payload_out.data());
}

} // namespace bobcat

#endif /* BOBCAT_HPP */
