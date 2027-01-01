#include "batch_kernel.inl"
bobcat_batch_plan *bobcat_batch_avx2(int n, int k, double db) {
    return new CompactInt4BatchSoA(n,k,db);
}
