#ifndef BOBCAT_CORE_DEFERRED_COMMON_HPP
#define BOBCAT_CORE_DEFERRED_COMMON_HPP

#include "bobcat/bobcat.h"
#include "core/private.hpp"

namespace bobcat::deferred {

template <typename ParamsT>
[[maybe_unused]] static inline bobcat_status_t check_hdr_no_res(const ParamsT *p) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(ParamsT))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(ParamsT))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (p->struct_bytes != sizeof(ParamsT)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    return BOBCAT_OK;
}

template <typename ParamsT>
[[maybe_unused]] static inline bobcat_status_t check_hdr_res_arr(
    const ParamsT *p) noexcept {
    const bobcat_status_t st = check_hdr_no_res(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    for (size_t i = 0u; i < (sizeof(p->reserved) / sizeof(p->reserved[0])); ++i) {
        if (p->reserved[i] != 0u) {
            return BOBCAT_ERR_RESERVED_NONZERO;
        }
    }
    return BOBCAT_OK;
}

template <typename ParamsT>
[[maybe_unused]] static inline bobcat_status_t check_hdr_res1(
    const ParamsT *p) noexcept {
    const bobcat_status_t st = check_hdr_no_res(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (p->reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    return BOBCAT_OK;
}

[[maybe_unused]] static inline bobcat_status_t check_rx_ptr(const bobcat_rx_t *rx) noexcept {
    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bobcat_status_t st = validate_policy(rx->policy, /*require_positive_channel=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.reserved != 0u || rx->reference.reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if (rx->data.data == nullptr || rx->data.count == 0u ||
        rx->data.count > BOBCAT_MAX_OBSERVATIONS ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (rx->reference.data == nullptr || rx->reference.count > 256u ||
               (rx->reference.width != 8u && rx->reference.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return BOBCAT_OK;
}

} // namespace bobcat::deferred

#endif // BOBCAT_CORE_DEFERRED_COMMON_HPP
