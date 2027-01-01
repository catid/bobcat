#include <bobcat/bobcat_batch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
static bool verify(const uint8_t *m, uint32_t k, unsigned f, void *ctx) {
    return f != 33 && !memcmp(m,(uint8_t *)ctx+f*((k+7)/8),(k+7)/8);
}
static int run(int n, int k, double db) {
    int size = (k+7)/8, stride = (n+1)/2;
    uint8_t *messages = malloc(64*size), *out = malloc(64*size), *packed = malloc(64*stride);
    int8_t *llr = malloc(n);
    uint8_t wire[8192], accepted[64];
    bobcat_batch_plan *p = NULL;
    CHECK(messages && out && packed && llr);
    CHECK(!bobcat_batch_create(&p,n,k,db));
    CHECK(bobcat_batch_scratch_bytes(p) <= 4424990);
    printf("%d/%d compact workspace %zu bytes\n",n,k,bobcat_batch_scratch_bytes(p));
    // Reuse the same plan across clean, damaged and clean tiles. A zero
    // syndrome must still leave the rejected slot untouched.
    for (int pass = 0; pass < 3; ++pass) {
        for (int f = 0; f < 64; ++f) {
            uint8_t *m = messages+f*size;
            for (int j = 0; j < size; ++j) m[j] = (uint8_t)(f*47+j*19+1+pass*23);
            if (k%8) m[size-1] &= (1u << (k%8))-1;
            CHECK(!bobcat_encode(n,k,m,wire));
            for (int i = 0; i < n; ++i) llr[i] = (wire[i/8]>>(i%8))&1 ? -96 : 96;
            if (pass == 1) llr[f] = -llr[f]/16;
            CHECK(!bobcat_batch_pack(p,llr,packed+f*stride));
        }
        memset(out,0x55,64*size);
        CHECK(!bobcat_batch_decode(p,packed,verify,messages,n==1024,out,accepted));
        for (int f = 0; f < 64; ++f) {
            CHECK(accepted[f] == (f!=33));
            if (f != 33) CHECK(!memcmp(messages+f*size,out+f*size,size));
            else for (int i = 0; i < size; ++i) CHECK(out[f*size+i] == 0x55);
        }
    }
    bobcat_batch_destroy(p);
    free(messages); free(out); free(packed); free(llr);
    return 0;
}
// An odd length leaves a scalar pair and a final low nibble. Compare
// every input byte in both lane parities, including zero and -128.
static int pack_tail(double db) {
    bobcat_batch_plan *p = NULL;
    int8_t q[651];
    uint8_t packed[327];
    CHECK(!bobcat_batch_create(&p,651,325,db));
    for (int a = -128; a <= 127; ++a) {
        memset(q,a,sizeof(q));
        memset(packed,0xff,sizeof(packed));
        CHECK(!bobcat_batch_pack(p,q,packed));
        for (int j = 0; j < 324; ++j) CHECK(packed[j] == packed[324]);
        CHECK(packed[325] == (packed[324] & 15) && packed[326] == 0xff);
    }
    bobcat_batch_destroy(p);
    return 0;
}
int main(void) {
    bobcat_batch_plan *p = NULL;
    CHECK(bobcat_batch_create(&p,1024,3,4) == BOBCAT_ERR_INVALID_ARG);
    if (BOBCAT_MAX_BLOCK < 648) {
        CHECK(bobcat_batch_create(&p,648,540,4) == BOBCAT_ERR_INVALID_ARG && !p);
        return 0;
    }
    CHECK(!run(648,540,7));
    CHECK(!pack_tail(-15));
    CHECK(!pack_tail(2.5));
    CHECK(!pack_tail(15));
    CHECK(!run(1024,512,2.5));
    CHECK(!run(2048,1024,2.5));
    if (BOBCAT_MAX_BLOCK <= 2048) {
        CHECK(bobcat_batch_create(&p,4096,2048,4) == BOBCAT_ERR_INVALID_ARG && !p);
        return 0;
    }
    CHECK(!run(4096,2048,2.5));
    CHECK(!run(4096,3840,7));
    CHECK(!run(16200,7200,4));
    CHECK(!run(16200,14400,7));
    CHECK(!run(64800,32400,4));
    CHECK(!run(64800,54000,6.5));
    CHECK(!run(6144,5952,7));
    CHECK(!run(65536,32769,4));
    return 0;
}
