#include <cuda_runtime.h>
#include "../cuda/phi.cuh"
__global__ void check_bins(int *bins) { bins[threadIdx.x] = phi_index(threadIdx.x); }
extern "C" int check_phi(void) {
    int *device = nullptr, bins[32];
    if (cudaMalloc(&device,sizeof(bins)) != cudaSuccess) return 1;
    check_bins<<<1,32>>>(device);
    auto rc = cudaMemcpy(bins,device,sizeof(bins),cudaMemcpyDeviceToHost);
    if (cudaFree(device) != cudaSuccess || rc != cudaSuccess) return 1;
    for (int i = 0; i < 32; ++i) if (bins[i] != i) return 1;
    return 0;
}
