#include <bobcat/bobcat_kvrs.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed at %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int verify(const uint16_t *word, int n, void *ref) {
    return ref && memcmp(word,ref,n*sizeof(*word)) == 0;
}
int main(void) {
    bobcat_kvrs_plan *rs = NULL;
    CHECK(bobcat_kvrs_create(&rs,64,0) == -1);
    for (int n = 64; n <= 320; n += 256) {
        int k = n/2;
        uint16_t data[160], word[320], out[320], symbols[640];
        double pi[640];
        CHECK(bobcat_kvrs_create(&rs,n,k) == 0);
        for (int i = 0; i < k; ++i) data[i] = (i*37+13) & (n==64 ? 255 : 65535);
        CHECK(bobcat_kvrs_encode(rs,data,word) == 0);
        CHECK(!memcmp(word,data,k*sizeof(*data)));
        for (int i = 0; i < n; ++i) {
            int wrong = i <= n/4;
            symbols[2*i] = word[i] ^ wrong;
            symbols[2*i+1] = symbols[2*i] ^ 1;
            pi[2*i] = wrong ? 0.51 : 1;
            pi[2*i+1] = 1 - pi[2*i];
            out[i] = 0xaaaa;
        }
        CHECK(bobcat_kvrs_decode(rs,symbols,pi,2,3*n,verify,NULL,out) == 1);
        for (int i = 0; i < n; ++i) CHECK(out[i] == 0xaaaa);
        CHECK(bobcat_kvrs_decode(rs,symbols,pi,2,3*n,verify,word,out) == 0);
        CHECK(!memcmp(word,out,n*sizeof(*word)));
        pi[0] = -1;
        CHECK(bobcat_kvrs_decode(rs,symbols,pi,2,3*n,verify,word,out) == -1);
        bobcat_kvrs_destroy(rs);
    }
    return 0;
}
