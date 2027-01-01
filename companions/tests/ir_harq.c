#include <bobcat/bobcat_ir_harq.h>
#include <string.h>
#include <stdio.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)
static bool matches(const uint8_t *m, uint32_t k, void *ctx) {
    return ctx && memcmp(m,ctx,k/8)==0;
}
static int run(unsigned n, unsigned k) {
    bobcat_ir_plan *p = NULL;
    uint8_t m[512], out[512], wire[512], reference[512], wide[2048];
    int8_t llr[4*4096];
    for (unsigned j = 0; j < k/8; ++j) m[j] = (uint8_t)(17*j+5);
    CHECK(!bobcat_ir_create(&p,n,k));
    CHECK(!bobcat_encode(n,k,m,reference));
    CHECK(!bobcat_encode(k+3*n,k,m,wide));
    for (unsigned rv = 0; rv < 4; ++rv) {
        CHECK(!bobcat_ir_encode(p,rv,m,wire));
        if (!rv) CHECK(!memcmp(wire,reference,n/8));
        for (unsigned j = 0; j < n; ++j) {
            int bit = (wire[j/8] >> (j%8)) & 1;
            unsigned i = k+3*j+rv-1;
            if (rv) CHECK(bit == ((wide[i/8] >> (i%8)) & 1));
            llr[rv*n+j] = bit ? -96 : 96;
        }
        CHECK(!bobcat_ir_decode(p,rv+1,llr,matches,m,out));
        CHECK(!memcmp(m,out,k/8));
    }
    // With every extra transmission erased, RV0 parity still repairs
    // a wrong systematic observation.
    if (n==1024 && k==512) {
        memset(llr+n,0,3*n);
        llr[0] = llr[0] > 0 ? -12 : 12;
        for (unsigned rounds=2; rounds<=4; ++rounds) {
            memset(out,0x55,sizeof(out));
            CHECK(!bobcat_ir_decode(p,rounds,llr,matches,m,out));
            CHECK(!memcmp(m,out,k/8));
        }
    }
    memset(out,0x55,sizeof(out));
    CHECK(bobcat_ir_decode(p,4,llr,matches,NULL,out) != BOBCAT_OK);
    for (unsigned j = 0; j < k/8; ++j) CHECK(out[j] == 0x55);
    CHECK(bobcat_ir_encode(p,4,m,wire) == BOBCAT_ERR_INVALID_ARG);
    bobcat_ir_destroy(p);
    return 0;
}
int main(void) {
    bobcat_ir_plan *p = NULL;
    CHECK(bobcat_ir_create(&p,648,540) == BOBCAT_ERR_INVALID_ARG && !p);
    CHECK(bobcat_ir_create(&p,65536,32769) == BOBCAT_ERR_INVALID_ARG && !p);
    if (BOBCAT_MAX_BLOCK <= 2048) {
        // Even the smallest aligned mother (264 + 3*648) exceeds the cap.
        CHECK(bobcat_ir_create(&p,648,264) == BOBCAT_ERR_INVALID_ARG && !p);
        return 0;
    }
    CHECK(!run(1024,512));
    CHECK(!run(1024,768));
    CHECK(!run(2048,1792));
    CHECK(!run(4096,2048));
    CHECK(!run(4096,3840));
    return 0;
}
