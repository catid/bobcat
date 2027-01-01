#pragma once
#include <bobcat/bobcat_batch.h>
struct bobcat_batch_plan {
    size_t scratch_bytes = 0;
    virtual ~bobcat_batch_plan() = default;
    virtual void pack(const int8_t *, uint8_t *) const = 0;
    virtual void decode(const uint8_t *, bobcat_batch_verify, void *, bool, uint8_t *, uint8_t *) = 0;
};
bobcat_batch_plan *bobcat_batch_wide(int n, int k, double db);
bobcat_batch_plan *bobcat_batch_avx2(int n, int k, double db);
bobcat_batch_plan *bobcat_batch_ssse3(int n, int k, double db);
