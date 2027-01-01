// SPDX-License-Identifier: BSD-3-Clause
// Bobcat Sip40 framing. Read packed bytes without assuming alignment.
using U64 = unsigned long long;
__device__ inline U64 load8(const uint8_t* p, int count=8) {
    U64 x=0;
    #pragma unroll
    for(int j=0;j<8;j++) if(j<count) x|=U64(p[j])<<(8*j);
    return x;
}
struct Sip {
    U64 a,b,c,d;
    __device__ Sip(const uint8_t* key) {
        U64 x=load8(key), y=load8(key+8);
        a=x^0x736f6d6570736575ULL; b=y^0x646f72616e646f6dULL;
        c=x^0x6c7967656e657261ULL; d=y^0x7465646279746573ULL;
    }
    __device__ static U64 rot(U64 a,int s) {return (a<<s)|(a>>(64-s));}
    __device__ void round() {
        a+=b; b=rot(b,13)^a; a=rot(a,32);
        c+=d; d=rot(d,16)^c;
        a+=d; d=rot(d,21)^a;
        c+=b; b=rot(b,17)^c; c=rot(c,32);
    }
    __device__ void absorb(U64 m) { d^=m; round(); round(); a^=m; }
    __device__ U64 finish(U64 tail) {
        absorb(tail); c^=255; round(); round(); round(); round(); return a^b^c^d;
    }
};
__device__ bool verify(const uint8_t* msg,int n,int k,bobcat_cuda_keys keys,unsigned f) {
    Sip white(keys.whiten), tag(keys.mac);
    white.absorb(0x57344741ULL | (U64(n&65535)<<32) | (U64(k)<<48));
    tag.absorb(0x4104d344741ULL);
    tag.absorb((n>>16) | ((k>>16)<<8) | (U64(n&65535)<<16) | (U64(k&255)<<32) | (U64(k>>8)<<56));
    const unsigned id=keys.frame_id+f;
    int payload=k-40, bytes=(payload+7)/8;
    U64 carry=id, rx=0;
    for(int i=0;i<bytes+5;i+=8) {
        Sip s=white;
        U64 index=U64(i/8)<<32 | id;
        if(i>=2048) { s.absorb(index); index=16ULL<<56; }
        else index|=13ULL<<56;
        U64 x=load8(msg+i,bytes+5-i)^s.finish(index);
        int rem=payload-8*i;
        if(rem<64) {
            if(rem<=0) { rx|=x<<(-rem); break; }
            rx=x>>rem;
            x&=(1ULL<<rem)-1;
        }
        carry|=x<<32;
        if(bytes-i>=4) {tag.absorb(carry); carry=x>>32;}
    }
    return !((tag.finish(carry|(U64(bytes+20)<<56))^rx)&0xffffffffffULL);
}
