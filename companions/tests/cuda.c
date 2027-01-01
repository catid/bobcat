#include <bobcat/bobcat_cuda.h>
#include <bobcat/bobcat.h>
#include <stdio.h>
#include <cuda_runtime_api.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int check_shape(int n, int k) {
    enum { batch = 3 };
    uint8_t input[batch*512], wire[batch*512], actual[batch*512], decoded[batch*512];
    int8_t llr[batch*4096];
    uint8_t payload[256], accepted[batch];
    bobcat_cuda_plan *plan = NULL;
    bobcat_cuda_keys keys = {{3},{2},19};
    bobcat_cuda_opts opts = {BOBCAT_CUDA_PHI,24,0,0};
    int nb = (n+7)/8, kb = (k+7)/8;
    CHECK(!bobcat_cuda_create(&plan,n,k,batch));
    for (int f = 0; f < batch; ++f) {
        memset(payload,17+f,sizeof(payload));
        CHECK(!bobcat_sip40_seal(n,k,keys.frame_id+f,keys.mac,keys.whiten,payload,input+kb*f));
        CHECK(!bobcat_encode(n,k,input+kb*f,wire+nb*f));
        for (int j = 0; j < n; ++j)
            llr[n*f+j] = (wire[nb*f+j/8]>>(j%8))&1 ? -90 : 90;
    }
    // Reuse the same plan for a singleton and an odd batch.
    memset(actual,0xa5,sizeof(actual));
    memset(decoded,0xa5,sizeof(decoded));
    memset(accepted,0xa5,sizeof(accepted));
    CHECK(!bobcat_cuda_encode_batch(plan,1,input,actual,NULL));
    CHECK(!memcmp(wire,actual,nb) && actual[nb]==0xa5);
    CHECK(!bobcat_cuda_decode_batch(plan,1,llr,decoded,accepted,&keys,&opts,NULL));
    CHECK(accepted[0]==1 && accepted[1]==0xa5 && decoded[kb]==0xa5);
    CHECK(!memcmp(input,decoded,kb));
    CHECK(!bobcat_cuda_encode_batch(plan,batch,input,actual,NULL));
    CHECK(!memcmp(wire,actual,batch*nb));
    CHECK(!bobcat_cuda_decode_batch(plan,batch,llr,decoded,accepted,&keys,&opts,NULL));
    for (int f = 0; f < batch; ++f) CHECK(accepted[f] == 1);
    CHECK(!memcmp(input,decoded,batch*kb));
    keys.frame_id += 100;
    memset(decoded,0xa5,sizeof(decoded));
    CHECK(!bobcat_cuda_decode_batch(plan,batch,llr,decoded,accepted,&keys,&opts,NULL));
    for (int f = 0; f < batch; ++f) CHECK(!accepted[f]);
    for (int j = 0; j < batch*kb; ++j) CHECK(decoded[j] == 0xa5);
    bobcat_cuda_destroy(plan);
    return 0;
}
#if BOBCAT_MAX_BLOCK > 2048
static int check_split(void) {
    enum { n=8192, k=4096, batch=5, kb=k/8 };
    bobcat_cuda_plan *plan=NULL;
    bobcat_cuda_keys keys={{1},{2},0xfffffffeu};
    uint8_t input[batch*kb], payload[kb], wire[n/8], ok[batch];
    uint8_t *pinned=NULL, pageable[batch*kb];
    int8_t q[batch*n], packed[batch*n/2];
    CHECK(!bobcat_cuda_create(&plan,n,k,batch));
    CHECK(cudaHostAlloc((void**)&pinned,sizeof(pageable),cudaHostAllocMapped)==cudaSuccess);
    for(int f=0; f<batch; ++f) {
        memset(payload,41+f,kb);
        CHECK(!bobcat_sip40_seal(n,k,keys.frame_id+f+(f==2),keys.mac,keys.whiten,payload,input+f*kb));
        CHECK(!bobcat_encode(n,k,input+f*kb,wire));
        for(int j=0; j<n; ++j) q[f*n+j]=wire[j/8]&(1<<(j%8)) ? -52 : 52;
    }
    for(int j=0; j<batch*n; j+=2)
        packed[j/2]=(int8_t)(0x77 | ((q[j]<0)<<3) | ((q[j+1]<0)<<7));
    const int methods[]={BOBCAT_CUDA_H3,BOBCAT_CUDA_PHI4,BOBCAT_CUDA_FAST4};
    for(int m=0; m<3; ++m) for(int timed=0; timed<2; ++timed) {
        bobcat_cuda_opts opts={methods[m],3,m==1 ? 2 : 0,0};
        bobcat_cuda_stats stats={0};
        uint8_t *out=(m==2 || timed) ? pinned : pageable;
        memset(out,0x55,sizeof(pageable));
        CHECK(!bobcat_cuda_decode_batch(plan,batch,m ? packed : q,out,ok,&keys,&opts,timed ? &stats : NULL));
        if(timed) CHECK(stats.accepted==batch-1 && stats.kernel_us>0 && stats.wall_us>0);
        for(int f=0; f<batch; ++f) {
            CHECK(ok[f]==(f!=2));
            if(ok[f]) CHECK(!memcmp(out+f*kb,input+f*kb,kb));
            else for(int j=0; j<kb; ++j) CHECK(out[f*kb+j]==0x55);
        }
    }
    CHECK(cudaFreeHost(pinned)==cudaSuccess);
    bobcat_cuda_destroy(plan);
    return 0;
}
#endif
int check_phi(void);
int main(void) {
    CHECK(!check_phi());
#if BOBCAT_MAX_BLOCK > 2048
    CHECK(!check_split());
    CHECK(!check_shape(4096,64));
    CHECK(!check_shape(4096,128));
#endif
#if BOBCAT_MAX_BLOCK >= 2048
    CHECK(!check_shape(1024,512));
    CHECK(!check_shape(2048,512));
    CHECK(!check_shape(1536,384));
    CHECK(!check_shape(1024,968));
    CHECK(!check_shape(2048,1024));
    CHECK(!check_shape(648,540));
#endif
    CHECK(!check_shape(128,64));
    return 0;
}
