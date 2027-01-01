#include <bobcat/bobcat_kvrs.h>
#include <bobcat/bobcat_kvrs_cuda.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int matches(const uint16_t *w, int n, void *ref) {
    return !memcmp(w,ref,n*sizeof(*w));
}
int main(void) {
    bobcat_kvrs_plan *rs = NULL;
    bobcat_kvrs_cuda_plan *gpu = NULL;
    uint16_t data[32], words[128];
    double p[128];
    uint8_t messages[64], ok[2];
    CHECK(!bobcat_kvrs_create(&rs,64,32));
    CHECK(!bobcat_kvrs_cuda_create(&gpu,2));
    uint32_t crc = ~0u;
    for (int i = 0; i < 28; ++i) {
        data[i] = (33*i+17)&255;
        crc ^= data[i];
        for (int j = 0; j < 8; ++j) crc = (crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    for (int i = 0; i < 4; ++i) data[28+i] = (~crc>>(8*i))&255;
    CHECK(!bobcat_kvrs_encode(rs,data,words));
    data[31] ^= 1;
    CHECK(!bobcat_kvrs_encode(rs,data,words+64));
    for (int i = 0; i < 128; ++i) p[i] = 1;
    words[37] ^= 7;
    memset(messages,0x55,sizeof(messages));
    CHECK(bobcat_kvrs_cuda_decode(gpu,3,words,p,1,messages,ok) == -1);
    CHECK(!bobcat_kvrs_cuda_decode(gpu,2,words,p,1,messages,ok));
    CHECK(ok[0] && !ok[1]);
    for (int i = 0; i < 32; ++i) CHECK(messages[i] == words[i] && messages[32+i] == 0x55);
    uint16_t s[128], cpu[64];
    words[37] ^= 7;
    for (int i = 0; i < 64; ++i) {
        s[2*i] = words[i] ^ (i < 5);
        s[2*i+1] = s[2*i] ^ 1;
        p[2*i] = i < 5 ? 0.51 : 1;
        p[2*i+1] = 1 - p[2*i];
    }
    CHECK(!bobcat_kvrs_decode(rs,s,p,2,64,matches,words,cpu));
    memset(messages,0,sizeof(messages));
    CHECK(!bobcat_kvrs_cuda_decode(gpu,1,s,p,2,messages,ok));
    CHECK(ok[0]);
    for (int i = 0; i < 32; ++i) CHECK(messages[i] == cpu[i]);
    // An invalid final row must leave even the first valid word private.
    uint16_t syms[128*16];
    double prob[128*16];
    for (int w = 1; w <= 16; ++w) {
        for (int i = 0; i < 128; ++i) for (int j = 0; j < w; ++j) {
            syms[i*w+j] = words[i]^j;
            prob[i*w+j] = j ? 0 : 1;
        }
        CHECK(!bobcat_kvrs_cuda_decode(gpu,2,syms,prob,w,messages,ok));
        CHECK(ok[0] && !ok[1]);
        memset(ok,0xa5,sizeof(ok));
        memset(messages,0x55,sizeof(messages));
        if (w > 1) {
            prob[128*w-1] = 0x1p-54;
            CHECK(bobcat_kvrs_cuda_decode(gpu,2,syms,prob,w,messages,ok) == -1);
            CHECK(ok[0]==0xa5 && ok[1]==0xa5);
            for (int j=0; j<64; ++j) CHECK(messages[j]==0x55);
            prob[128*w-1] = 0;
        }
        syms[128*w-1] = w == 1 ? 256 : syms[127*w];
        CHECK(bobcat_kvrs_cuda_decode(gpu,2,syms,prob,w,messages,ok) == -1);
        CHECK(ok[0]==0xa5 && ok[1]==0xa5);
        for (int j=0; j<64; ++j) CHECK(messages[j]==0x55);
    }
    // Rounded products can tie at one comparison but differ at another.
    // The final unit of budget distinguishes the two assignments here.
    for (int i=0; i<64; ++i) {
        s[i] = words[i] ^ (i>=3 && i<=17);
        p[i] = 0.31;
    }
    p[0]=0.2; p[1]=0.6000000000000001; p[2]=0.20000000000000004; p[63]=0.01;
    CHECK(!bobcat_kvrs_decode(rs,s,p,1,64,matches,words,cpu));
    CHECK(!bobcat_kvrs_cuda_decode(gpu,1,s,p,1,messages,ok));
    CHECK(ok[0]);
    for (int i=0; i<32; ++i) CHECK(messages[i]==cpu[i]);
    bobcat_kvrs_cuda_destroy(gpu);
    bobcat_kvrs_destroy(rs);
    return 0;
}
