#include <bobcat/bobcat_cuda.h>
#include <bobcat/bobcat.h>
#include <stdio.h>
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
int check_phi(void);
int main(void) {
    CHECK(!check_phi());
    CHECK(!check_shape(1024,512));
    CHECK(!check_shape(2048,512));
    CHECK(!check_shape(1536,384));
    CHECK(!check_shape(4096,64));
    CHECK(!check_shape(4096,128));
    CHECK(!check_shape(1024,968));
    CHECK(!check_shape(2048,1024));
    CHECK(!check_shape(128,64));
    return 0;
}
