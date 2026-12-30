# Bobcat 1.0 code manifest

**Release hold · `v1.0.0` · C99 · 1 ≤ k ≤ n ≤ 65,536**

The primary and companion libraries expose `BOBCAT_1.0` and `BOBCAT_SOFT_DECISION_1.0`. The six implementations produced the same wire and ordered callback bytes for the test corpus. Two release checks remain open.

* **Speed.** The independent quiet timing test measured 2,664 ns for AVX2 and 2,774 ns for scalar at 512/256 ULTRA_FAST. The [test](results/timing_gate.csv) requires a twofold speedup. Sibling 82 recorded 0 busy and 133 idle ticks during this failure. Separate clean DEEP measurements exceeded the 2 µs target at several convolutional shapes, including 512/256 and 640/320.
* **Register spills.** The linked auditor passed its ZMM and Q checks. A [GCC spill-slot audit](results/compiler_spills.csv) reproduced all three x86 SIMD object files byte for byte and found vector or mask spill-slot traffic in each one.

The channel measurements below are finite samples. The measured noise levels and latency percentiles describe these samples. Certifying sensitivity thresholds and error floors requires larger, independent trials.

## Source and binary indexes

* [File inventory](results/source_files.csv) covers 487 entries of source, binding, test, build and proof paths with line counts, byte sizes and SHA-256 digests.
* [Source definitions](results/source_symbols.csv) covers 6,451 entries of C and C++ syntax with inclusive line ranges and conditional implementations.
* [Linked definitions](results/linked_symbols.csv) covers 2,285 entries of addresses, sizes and demangled names from the two release ELF libraries.

Use the source index for navigation and the linked index for emitted definitions. Preprocessing, inlining and templates can change the correspondence. [The indexer](scripts/index_codec.py) uses Git, Python, tree-sitter-cpp and GNU nm. Rerun it after staging source changes and rebuilding.

| File | Bytes | SHA-256 |
| --- | --- | --- |
| `build/libbobcat.so.1.0.0` | 2,172,560 | `646437b223c4f028c70e5c1870571e42b1da0e10847331a7e89c1ebcee801477` |
| `build/libbobcat_static.a` | 2,276,338 | `f718f46e051b08a3fc498087aa739144a5d9ff03a4eec24695923881e50ad0d7` |
| `build/libbobcat_soft_decision.so.1.0.0` | 2,378,848 | `40ea05c7523114c2ee3b4fa3ab6af360640f855e8de9afaf8078a78af1b14cc5` |
| `build/libbobcat_soft_decision_static.a` | 3,004,514 | `5d3d4e751fa5e444a628a46abc560261c876e0ca60b8fcee9593c3e23b84ad39` |
| `build-wasm/bobcat.wasm` | 442,337 | `0ea13c4d2d0803afb0460661a7cc684d7c0afb860c8157883f39f4b2192aeafe` |

The freestanding module compresses to **120,815 bytes** at Brotli quality 11. It has zero imports, 18 C functions, exported linear memory, a growable table and `__heap_base`. The caller supplies storage. The instruction audit counted 6,324 SIMD128 instructions among 194,567 instructions and zero floating-point operations. The linked measurement harness adds its own entry points to the same codec objects.

## Public contract

Use [the C header](include/bobcat/bobcat.h), [the symbol map](src/fec/bobcat.map), [the primary export list](abi/exports.txt) and [the companion export list](abi/soft_decision_exports.txt) for interoperability. The size query is `bobcat_scratch_bytes`. A zero result rejects invalid arguments. The arena must be 64-byte aligned. The reservation excludes caller input, caller output, and the machine stack.

| First matching case | Arena bytes |
| --- | --- |
| Greedy only, repetition, identity or single parity | 8,192 |
| Low memory or remaining n ≤ 96 | 32,768 |
| All other valid calls | 524,288 |

Pack bits least significant first and clear unused high bits. Positive channel values favor zero. Identity and repetition take precedence when shapes coincide. The encoder accepts only lengths and message bytes, so every effort and memory profile must share one wire. A callback sees a complete candidate. A rejected search preserves the caller's output. The default maximum is 64 calls. A one-call limit can change which proposal is tried.

| Function or data | Source |
| --- | --- |
| Scratch bounds | [`src/fec/internal.hpp#L14-L16`](src/fec/internal.hpp#L14-L16) |
| bobcat_scratch_bytes | [`src/fec/api.cpp#L1049-L1066`](src/fec/api.cpp#L1049-L1066) |
| bobcat_encode, bobcat_decode_soft and bobcat_decode_hard | [`src/fec/api.cpp#L1068-L1117`](src/fec/api.cpp#L1068-L1117) |
| decode_common_entry | [`src/fec/api.cpp#L747-L906`](src/fec/api.cpp#L747-L906) |
| encode_frame | [`src/fec/detail/fec_encoder.inl#L9-L50`](src/fec/detail/fec_encoder.inl#L9-L50) |
| Channel and Gate::offer | [`src/fec/detail/fec_unified.inl#L7-L127`](src/fec/detail/fec_unified.inl#L7-L127) |
| spc | [`src/fec/detail/fec_unified.inl#L131-L197`](src/fec/detail/fec_unified.inl#L131-L197) |
| search_medium and medium | [`src/fec/detail/fec_unified.inl#L266-L349`](src/fec/detail/fec_unified.inl#L266-L349) |
| decode_frame | [`src/fec/detail/fec_unified.inl#L351-L386`](src/fec/detail/fec_unified.inl#L351-L386) |
| Assertion requirement | [`src/fec/detail/fec_platform.hpp#L4-L6`](src/fec/detail/fec_platform.hpp#L4-L6) |

## Short words and degenerate dimensions

Repetition sums the observations. Identity passes the packed bits. Single parity uses Wagner decoding and ranks admissible flips by cost. The short wire takes degrees 3, 4, 5, 6 and 7 through lengths 8, 16, 32, 64 and 96 respectively. Its binary primitive masks are `0x0b, 0x13, 0x25, 0x43, 0x83`. Start the stride at the odd integer obtained by setting the low bit of `floor(618034 n / 1000000)`. Add two until coprime with n, wrapping to one.

Through 32 bits the decoder scores small codebooks exactly, including 31/16. For more than 16 free bits the pivot search bounds the remaining cost before descending. Longer short words use the extended BCH search. Progressive verification applies when a verifier is live, greedy only is off, the budget exceeds one call, and either n exceeds 32 or k exceeds 16. Its ceilings are 8, 20, 40 and the final callback budget. A 31/16 search can use all 64 calls at the first effort.

* stride_u32 in [`src/fec/fec_short_wire.hpp#L43-L56`](src/fec/fec_short_wire.hpp#L43-L56)
* short check rows, field and encoding in [`src/fec/fec_short_wire.hpp#L163-L511`](src/fec/fec_short_wire.hpp#L163-L511)
* exact codebook, pivot bounds and dispatch in [`src/fec/detail/fec_short32_ml.inl#L1444-L1883`](src/fec/detail/fec_short32_ml.inl#L1444-L1883)
* extended BCH decoder in [`src/fec/detail/fec_ebch_bma.inl#L1-L1957`](src/fec/detail/fec_ebch_bma.inl#L1-L1957)
* decode_single_block_impl in [`src/fec/detail/fec_tu_body.inl#L793-L825`](src/fec/detail/fec_tu_body.inl#L793-L825)

## Tail-biting convolutional code, 97 through 640 bits

Let d = n − k. Use zero extra input bits for d ≤ 24 and two for 25 ≤ d ≤ 40. For larger d use two when n ≤ 256 and 3k ≥ 2n, zero otherwise through 256, and four above 256. Then t = k + r. The feedback masks are `7` for r = 2 and `0x1d` for r = 4. Rotate the constraint columns by 170 at 512/256 and zero elsewhere. Use the short-code stride rule. The leg count m is `ceil(n/t)` clamped to [2, 4]. Repeat after `min(n, mt)` outputs.

The octal masks below are indexed by register width 6 through 12 and leg count 2 through 4. An anchor uses width 12 and replaces the first mask by `010173`. The puncture accumulator starts at `floor(t/2)`. Its increment is `mt − min(n, mt)`. A threshold crossing removes one leg.


[`src/fec/detail/fec_tbcc_wire.hpp#L171-L178`](src/fec/detail/fec_tbcc_wire.hpp#L171-L178)

```cpp
constexpr int codes[7][3][4] = {
    {{0133, 0171}, {0133, 0145, 0175}, {0135, 0135, 0147, 0163}},
    {{0247, 0371}, {0225, 0331, 0367}, {0235, 0275, 0313, 0357}},
    {{0561, 0753}, {0557, 0663, 0711}, {0463, 0535, 0733, 0745}},
    {{01131, 01537}, {01117, 01365, 01633}, {01117, 01365, 01633, 01653}},
    {{02473, 03217}, {02353, 02671, 03175}, {02327, 02353, 02671, 03175}},
    {{05735, 06723}, {04767, 05723, 06265}, {04767, 05723, 06265, 07455}},
    {{010627, 016765}, {010533, 010675, 017661}, {011145, 012477, 015573, 016727}}};
```

* Compact::solve reduces the entering-state equations in [`src/fec/detail/fec_tbcc_wire.hpp#L75-L131`](src/fec/detail/fec_tbcc_wire.hpp#L75-L131)
* Compact::init determines width, rotations, puncturing and anchor selection in [`src/fec/detail/fec_tbcc_wire.hpp#L132-L220`](src/fec/detail/fec_tbcc_wire.hpp#L132-L220)
* Encoding and triangular inversion in [`src/fec/detail/fec_tbcc_wire.hpp#L221-L280`](src/fec/detail/fec_tbcc_wire.hpp#L221-L280)
* Engine::run selects the cuts, progressive radius and event budget in [`src/fec/detail/fec_tbcc.inl#L1280-L1369`](src/fec/detail/fec_tbcc.inl#L1280-L1369)
* Hard-slice checks in [`src/fec/detail/fec_tbcc.inl#L1967-L1990`](src/fec/detail/fec_tbcc.inl#L1967-L1990)
* Low-memory and codebook dispatch in [`src/fec/detail/fec_tbcc.inl#L3577-L3632`](src/fec/detail/fec_tbcc.inl#L3577-L3632)

| Effort | Engine calls per pass | Starts at width 12 | Events | Radius | Search budget |
| --- | --- | --- | --- | --- | --- |
| ULTRA_FAST | 8 | 12 | 880 | 94 | 8,000 |
| FAST | 20 | 16 | 1,750 | 102 | 22,000 |
| BALANCED | 40 | 20 | 3,100 | 115 | 55,000 |
| DEEP | 64 | 24 | 3,990 | 125 | 160,000 |

The limits above apply to each Engine::run pass. Distinct candidates accumulate across passes up to the shared 64-call limit. For width v below 12, multiply the start count by `2^(12−v)` and cap at the lesser of 256 and the state count. The wide search limits its arena to 491,520 bytes. Each [allocation](src/fec/detail/fec_tbcc.inl#L694-L704) rounds the offset up to 64 and adds the element count times its size. The compact direct and solver paths budget 24,192 bytes. Above 512 bits the low-memory search uses a 19,456-byte working region. Small codebooks and tight parity have separate paths.

The [full-rank sweep](results/tbcc_rank.csv) checked **198,832 of 198,832** nondegenerate pairs over 97 ≤ n ≤ 640, 2 ≤ k ≤ n − 2. The test round-tripped 43,342,656 unit vectors and 198,832 all-one messages. The [test](tests/fec/test_tbcc_rank.cpp) accepts inclusive length bounds.

## Plotkin construction, 641 through 2,048 bits

Use 32 leaves through 1,024 bits and 64 leaves above that, each with 32 coordinates. The special dimensions are 2, 3 and 12. All other dimensions take the leading rows of the base matrix. The [projection](src/fec/detail/fec_plotkin32_wire.hpp#L48-L103) puts pivots first in the final partial block. The [fold](src/fec/detail/fec_plotkin32_wire.hpp#L108-L113) XORs the left child into the right child.


[`src/fec/detail/fec_plotkin32_wire.hpp#L16-L38`](src/fec/detail/fec_plotkin32_wire.hpp#L16-L38)

```cpp
inline constexpr W base[] = {
    0xffffffffu, 0xaaaaaaaau, 0xccccccccu, 0xf0f0f0f0u, 0xff00ff00u, 0xffff0000u, 0xfcc0566au, 0x2d872d78u,
    0xb24de8e8u, 0x9699333cu, 0xcaf6a360u, 0xaaaa0000u, 0xcccc0000u, 0xf0f00000u, 0xff000000u, 0x88888888u,
    0x48a0e800u, 0xa8c8e080u, 0x0a882800u, 0x24886000u, 0xd0802080u, 0xc000c000u, 0x80808080u, 0x88008800u,
    0xc0884800u, 0xa000a000u, 0x80008000u, 0x80800000u, 0x88000000u, 0xa0000000u, 0xc0000000u, 0x80000000u,
};
inline constexpr W simple2[] = {1840700269u, 3067833782u},
                   simple3[] = {2595580629u, 2899948390u, 3474865272u};
inline constexpr W bv[] = {0xDC8F0201u,
                           0x53B04202u,
                           0x8F490204u,
                           0x365E0008u,
                           0xEABE8210u,
                           0x7EA2C040u,
                           0xA3D7C280u,
                           0xC1D88300u ^ 0xC03B4220u,
                           0x576FC400u ^ 0xC03B4220u,
                           0xE9838800u ^ 0xC03B4220u,
                           0x8DEE9000u ^ 0xC03B4220u,
                           0xEF946000u ^ 0xC03B4220u};
constexpr const W *rows(int d) {
    return d == 2 ? simple2 : d == 3 ? simple3 : d == 12 ? bv : base;
}
```

The integer channel recursion uses Q = 65,536 and rounds products by adding 32,768 before shifting right 16 bits. The following constants give the weak-channel correction, the information thresholds in units of 1/1,024, and distance tie breaks.

[`src/fec/detail/fec_plotkin32_wire.hpp#L124-L154`](src/fec/detail/fec_plotkin32_wire.hpp#L124-L154)

```cpp
constexpr int Q = 65536;
constexpr int mul(int a, int b) {
    return int((int64_t(a) * b + 32768) >> 16);
}
void channels(int *x, int M, int active, int root) {
    for (int i = 0; i < M; i++)
        x[i] = i < active ? root : 0;
    for (int h = M / 2, level = 0; h; h /= 2, level++)
        for (int j = 0; j < M; j += h * 2)
            for (int i = j; i < j + h; i++) {
                int a = x[i], b = x[i + h];
                int z = mul(a, b);
                int curve = -1689 + mul(11171, (a + b - Q) / 2) - 5196 * (level - 2) + (M == 64 ? 4531 : 0);
                int weak = z + mul(mul(z, mul(Q - a, Q - b)), curve);
                if (weak < 0)
                    weak = 0;
                if (weak < a + b - Q)
                    weak = a + b - Q;
                if (weak > a)
                    weak = a;
                if (weak > b)
                    weak = b;
                x[i] = a + b - weak;
                x[i + h] = weak;
            }
}
// Required effective channel information, scaled by 1024.
constexpr int threshold[] = {9,   26,  47,  67,  74,  126, 169, 223, 263, 270, 280, 363, 370, 416, 443, 560,
                             567, 581, 615, 645, 663, 707, 765, 776, 819, 855, 889, 926, 948, 978, 998, 1021};
constexpr B distance[] = {32, 21, 18, 16, 16, 16, 12, 12, 12, 12, 12, 10, 8, 8, 8, 8,
                          6,  6,  6,  6,  6,  4,  4,  4,  4,  4,  2,  2,  2, 2, 2, 1};
```

The root-rate correction, high-rate price adjustment, dimension assignment and partial-leaf selection are specified in [`src/fec/detail/fec_plotkin32_wire.hpp#L155-L245`](src/fec/detail/fec_plotkin32_wire.hpp#L155-L245).

[`src/fec/detail/fec_plotkin32_wire.hpp#L181-L193`](src/fec/detail/fec_plotkin32_wire.hpp#L181-L193)

```cpp
int a[64], b[64];
int rate = (k * Q + n / 2) / n, u = rate - Q / 2;
int correction = -811 + (M == 64 ? 471 : 0) + mul(1933, u) + mul(24569, mul(u, u));
// Ease the design channel below rate 1/4, with a smaller change at
// greater depth. This keeps more weak repetition leaves in the list.
if (rate < Q / 4)
    correction -= (Q / 4 - rate) * 32 / M;
int root = rate + mul(correction, mul(rate, Q - rate));
channels(a, M, q, root);
if (r)
    channels(b, M, q + 1, root);
for (int j = 0; j < m; j++)
    a[j] = ((32 - r) * a[j] + (r ? r * b[j] : 0) + 1024) >> 11;
```

The [profile selector](src/fec/detail/fec_plotkin32.inl#L980-L1097) selects `pack_carry = 3` for low-memory regeneration and zero otherwise. The [fast algebraic option](src/fec/detail/fec_plotkin32.inl#L65-L66) is disabled.

Let A(x) round up to 64 bytes, M be the mother length, L the beam width and C the chunk length. The [layout calculator](src/fec/detail/fec_plotkin32.inl#L6706-L6833) charges

* fixed bytes of `64 + 3584 + A(n) + 256 + 192 + 2560`,
* root bytes of `A(M/2 + (n == M ? 0 : M))`,
* subtree bytes of `max(2048, A((2C − 32)L))`,
* right-sibling and parent slabs, each rounded to 64 after summation over the depth caps,
* state bytes of `704 + (pack_carry ? 64 + M/8 : 0)`, plus the aligned hit, auxiliary, deduplication, cost and index regions and any lookahead.

The calculator halves the power-of-two chunk down to 32 as needed. The profile selector limits the resulting layout to the requested arena.

## Multi-hub QC-LDPC, 2,049 through 65,536 bits

For each graph let K denote data columns, Z the lift, h the auxiliary hubs and R = K + h. Each check row has six sockets. A socket (c,s) connects coordinate a to column c at `(a+s) mod Z`. The following links contain all socket coordinates, parity inverse words and any explicit vote schedules. A blank seed denotes a directly specified graph.

| Graph | K | Z | h | Seed | Socket and inverse data |
| --- | --- | --- | --- | --- | --- |
| `g24_64` | 24 | 64 | 3 |  | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L54-L90`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L54-L90) |
| `g32_64` | 32 | 64 | 4 |  | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L91-L119`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L91-L119) |
| `g24_128` | 24 | 128 | 3 |  | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L120-L157`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L120-L157) |
| `g32_128` | 32 | 128 | 4 |  | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L158-L188`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L158-L188) |
| `g24_256` | 24 | 256 | 3 |  | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L189-L226`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L189-L226) |
| `g32_256` | 32 | 256 | 4 |  | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L227-L257`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L227-L257) |
| `g24_48` | 24 | 48 | 3 | 3 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L259-L288`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L259-L288) |
| `g32_40` | 32 | 40 | 4 | 6 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L290-L324`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L290-L324) |
| `g24_56` | 24 | 56 | 3 | 2 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L326-L355`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L326-L355) |
| `g24_72` | 24 | 72 | 3 | 3 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L357-L386`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L357-L386) |
| `g32_56` | 32 | 56 | 4 | 4 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L388-L422`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L388-L422) |
| `g32_72` | 32 | 72 | 4 | 3 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L424-L458`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L424-L458) |
| `g32_80` | 32 | 80 | 4 | 4 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L460-L494`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L460-L494) |
| `g32_88` | 32 | 88 | 4 | 5 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L496-L530`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L496-L530) |
| `g32_96` | 32 | 96 | 4 | 2 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L532-L566`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L532-L566) |
| `g32_104` | 32 | 104 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L568-L604`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L568-L604) |
| `g32_112` | 32 | 112 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L606-L642`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L606-L642) |
| `g32_120` | 32 | 120 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L644-L680`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L644-L680) |
| `g32_144` | 32 | 144 | 4 | 2 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L682-L718`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L682-L718) |
| `g32_160` | 32 | 160 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L720-L756`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L720-L756) |
| `g32_176` | 32 | 176 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L758-L794`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L758-L794) |
| `g32_192` | 32 | 192 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L796-L832`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L796-L832) |
| `g32_208` | 32 | 208 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L834-L870`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L834-L870) |
| `g32_224` | 32 | 224 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L872-L908`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L872-L908) |
| `g32_240` | 32 | 240 | 4 | 1 | [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L910-L946`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L910-L946) |

The [selector](src/fec/detail/fec_multihub_ldpc_wire.hpp#L1056-L1149) uses the smooth ladder at half rate. At 32,768/16,384 and 65,536/32,768 it uses a single native graph lifted from `g32_256`. These are the high shift bits and inverse words used for 512 and 1,024.


[`src/fec/detail/fec_multihub_ldpc_wire.hpp#L947-L965`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L947-L965)

```cpp
constexpr Graph lift(int z) {
    constexpr Word high[] = {
        0x6200104303f0184ULL,  0x703c0e50a60350dcULL, 0xa0370990fd0eb00ULL,  0x2900c0fd0c707b0ULL,
        0x500a0ab0330250beULL, 0x360bd0b50210af02ULL, 0xdfdc17cefc2c8530ULL, 0x533063ULL};
    constexpr Word inverse[] = {
        0x18d148b1be316c10ULL, 0x3e47649b44d5b01bULL, 0xef2765f14253ef78ULL, 0xd58e29ad88a9dd8cULL,
        0x83944ad5fbee87feULL, 0x6b11e9865dbfba9eULL, 0xb384f926d9832091ULL, 0x27580bc78bbe13faULL,
        0x8b8fb25cf08574dfULL, 0x8fa9ef23b893b27eULL, 0x16b24ebc1aebf84eULL, 0x71dc265e69b1f196ULL,
        0x562d45b61a2bde38ULL, 0x5c6c677a842980afULL, 0x3762c201ffff6ed7ULL, 0xb9b72c1c37628a15ULL};
    Graph g = g32_256;
    g.z = z;
    for (int i = 0; i < 236; i++) {
        auto &e = i < 216 ? g.edge[i] : g.votes[i - 216];
        e.s |= (high[i / 32] >> (i % 32 * 2) & 3) * 256 & (z - 1);
    }
    for (int j = 0; j < 16; j++)
        g.inv[j] = inverse[j] ^ (z == 512 && j < 8 ? inverse[j + 8] : 0);
    return g;
}
```

The [rate rules](src/fec/detail/fec_multihub_ldpc_wire.hpp#L978-L1055) include staircase sockets at 8,192/6,144 and at 15/16 for 4,096 and 8,192 bits. The shortened column permutations use 54 and 83. At 12,345/6,172 the encoder selects 192 parity bits from each 256 and adds 29 tail bits. The [wire builder](src/fec/detail/fec_multihub_ldpc_wire.hpp#L1151-L1234) also handles repetition at low dimension and the [sparse taps](src/fec/detail/fec_multihub_ldpc_wire.hpp#L31-L43) near rate one. In [wire comparisons](results/wire_comparison.csv) all 32 messages at each of 38 shapes agreed with the supplied component encoders.

The [precise kernel](src/fec/detail/fec_multihub_ldpc.inl#L229-L414) uses clip 511, DS = 2, T = 40 and GAP = 42. Byte updates clip at ±127. The [decoder](src/fec/detail/fec_multihub_ldpc.inl#L848-L1030) chooses the representation and sweep count. For ordinary multi-hub graphs DEEP can run 16-bit refinement through Z = 256. The two largest native lifts use byte updates in standard memory.

* The packed output reserve is `64 ceil(k/512)` bytes. Let N = (2K+h)Z and b be the bytes per belief. The [layered decoder](src/fec/detail/fec_multihub_ldpc.inl#L787-L846) requires `b [N + (6R+10) pitch]` additional bytes. Pitch is Z rounded up to a multiple of 64/b.
* The [compact checks](src/fec/detail/fec_multihub_ldpc.inl#L646-L715) require `2N + 3RZ` bytes. At 8,192/4,096 this gives 31,232 bytes plus 512 for output. Each three-byte record stores six signs, the minimum index and two seven-bit magnitudes. This preserves the same wire as standard memory.
* The [vote decoder](src/fec/detail/fec_multihub_ldpc.inl#L719-L781) uses `N + 6RZ/4` bytes or `N/2 + 6RZ/4` with packed beliefs. At half rate with Z = 512 or 1,024, LOW_RAM_32K relies on the systematic proposal and [packed hard repair](src/fec/detail/fec_multihub_ldpc.inl#L521-L645). Iterative soft refinement at these two lifts requires standard memory.

## Quiet clean decode measurements

The [native probe](tests/fec/frame_probe.cpp) and [V8 driver](tests/fec/frame_probe.js) call the public soft decoder with DEEP effort, Q4 magnitudes of 64 and an exact message callback. Each call checks the selected ISA, the single accepted callback and the output bytes. Timing includes constructing any required plan. Multi-hub decoding can return after the first systematic proposal, before check iterations. These times describe accepted clean frames only.

The table shows median nanoseconds per call. Each shape has four warmups and 21 batches of `max(1, min(256, floor(4096/n)))` calls. [Full measurements](results/clean_decode.csv) include the largest batch average. V8 includes runtime and compilation variability.

* Zen 5 ran AVX-512F+BW+VL on CPU 18. Sibling 82 accumulated zero busy ticks and three idle ticks.
* Grace ran ARMv8.0-A NEON on CPU 4. The monitored CPU and the child each accumulated four busy ticks. Native timing batches rejected context switches.
* V8 13.6.233.10-node.27 ran SIMD128 on CPU 18. Sibling 82 accumulated zero busy ticks and eleven idle ticks.

[Window records](results/quiet_windows.csv) include whole-process involuntary switches. The [launcher](scripts/quiet_frames.py) checks CPU accounting before and after each trial. The host masks were `16-23,80-87` for Zen and `0-11` for Grace. The jobs used nice level 15 and an empty CUDA device list.

| n | k | Zen 5 ns | Grace ns | V8 ns |
| --- | --- | --- | --- | --- |
| 1 | 1 | 22 | 28 | 64 |
| 31 | 16 | 1,081 | 1,535 | 1,751 |
| 32 | 19 | 1,032 | 1,545 | 1,265 |
| 65 | 32 | 1,862 | 2,491 | 2,193 |
| 96 | 48 | 3,555 | 4,823 | 3,663 |
| 97 | 48 | 972 | 1,336 | 1,686 |
| 128 | 64 | 1,260 | 1,622 | 2,064 |
| 256 | 192 | 3,017 | 4,178 | 4,933 |
| 512 | 172 | 2,836 | 4,040 | 4,375 |
| 512 | 256 | 3,257 | 4,284 | 4,785 |
| 513 | 256 | 3,279 | 4,361 | 4,813 |
| 640 | 320 | 3,737 | 5,024 | 5,484 |
| 641 | 320 | 1,755 | 2,352 | 6,236 |
| 1000 | 503 | 2,471 | 3,416 | 9,043 |
| 1024 | 512 | 2,188 | 3,152 | 8,502 |
| 1025 | 513 | 3,468 | 4,042 | 10,555 |
| 2048 | 3 | 5,062 | 6,192 | 18,913 |
| 2048 | 1024 | 4,557 | 6,576 | 8,423 |
| 2049 | 1024 | 60 | 160 | 190 |
| 2052 | 1026 | 60 | 160 | 201 |
| 3072 | 1536 | 60 | 224 | 231 |
| 4096 | 2048 | 60 | 256 | 281 |
| 4096 | 3072 | 70 | 352 | 380 |
| 8192 | 4096 | 70 | 416 | 461 |
| 16384 | 8192 | 91 | 800 | 851 |
| 32768 | 16384 | 160 | 1,472 | 1,573 |
| 3072 | 2304 | 60 | 288 | 301 |
| 3072 | 768 | 50 | 128 | 161 |
| 4096 | 512 | 50 | 128 | 151 |
| 8192 | 1024 | 60 | 160 | 190 |
| 4096 | 3840 | 70 | 416 | 440 |
| 8192 | 7680 | 90 | 736 | 802 |
| 8192 | 6144 | 80 | 608 | 661 |
| 12345 | 6172 | 90 | 608 | 691 |
| 65536 | 32767 | 271 | 2,944 | 3,044 |
| 65536 | 2 | 28,152 | 41,376 | 64,076 |
| 65536 | 32768 | 270 | 2,912 | 3,024 |
| 65536 | 65535 | 167,039 | 166,177 | 176,674 |
| 65536 | 1 | 32,088 | 41,728 | 70,134 |
| 65536 | 65536 | 233,719 | 277,026 | 114,892 |

## Channel samples and reference points

The [deterministic BPSK experiment](tests/fec/awgn_probe.cpp) used AVX-512, DEEP, the default callback budget and an exact message comparison. Variance is `0.5 × 10^(−Es/N0[dB]/10)`. Round `16y/variance` to the nearest integer and clip to ±127. The random seed is `0x864cd029 + 65537n + k`. Reusing it pairs the observations across signal levels and memory settings for a given shape.

The [45 sampled points](results/channel_samples.csv) total 60,000 frames with 834 misses. Each row below shows the middle of three levels spaced by 0.10 dB. Intervals are two-sided 95% Wilson score intervals for a single binomial proportion. Zero misses still permit a positive error probability.

All signal levels and reference values are Es/N0 in dB. The [5G NR controls](research/5g_extended_controls.csv) and [reference measurements](research/5g_reference_controls.csv) supply matching Shannon, PPV list-64 and 5G NR list-128 budget-64 entries. The 5G NR column gives its interpolated 1% threshold. Bobcat columns report observed errors at a fixed level. A dash marks missing comparison data. Differences in verifier and payload conventions limit direct comparisons.

| n | k | Memory | Level | Misses of trials | BLER | 95% interval | Shannon | PPV | 5G NR |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 96 | 48 | Standard | -1.82 | 16 of 2,000 | 0.80% | 0.49% to 1.30% | -2.8232 | -1.8993 | -1.6578 |
| 128 | 64 | Standard | -1.80 | 21 of 2,000 | 1.05% | 0.69% to 1.60% | -2.8232 | -1.8688 | -1.6915 |
| 128 | 64 | 32 KiB | -1.79 | 22 of 2,000 | 1.10% | 0.73% to 1.66% | -2.8232 | -1.8688 | -1.6915 |
| 512 | 172 | Standard | -4.14 | 20 of 2,000 | 1.00% | 0.65% to 1.54% | — | — | — |
| 512 | 256 | Standard | -1.87 | 21 of 2,000 | 1.05% | 0.69% to 1.60% | -2.8232 | -2.0724 | -1.6502 |
| 512 | 256 | 32 KiB | -1.83 | 23 of 2,000 | 1.15% | 0.77% to 1.72% | -2.8232 | -2.0724 | -1.6502 |
| 640 | 320 | Standard | -1.85 | 8 of 1,000 | 0.80% | 0.41% to 1.57% | -2.8232 | — | — |
| 1024 | 512 | Standard | -1.87 | 12 of 1,000 | 1.20% | 0.69% to 2.09% | -2.8232 | -2.2282 | -1.7162 |
| 2048 | 1024 | Standard | -1.98 | 6 of 1,000 | 0.60% | 0.28% to 1.30% | -2.8232 | — | — |
| 3072 | 1536 | Standard | -2.01 | 14 of 1,000 | 1.40% | 0.84% to 2.34% | -2.8232 | — | — |
| 4096 | 2048 | Standard | -2.05 | 12 of 1,000 | 1.20% | 0.69% to 2.09% | -2.8232 | — | — |
| 8192 | 4096 | Standard | -2.15 | 6 of 1,000 | 0.60% | 0.28% to 1.30% | -2.8232 | — | — |
| 8192 | 4096 | 32 KiB | -1.99 | 0 of 1,500 | 0.00% | 0.00% to 0.26% | -2.8232 | — | — |
| 32768 | 16384 | Standard | -2.37 | 1 of 250 | 0.40% | 0.07% to 2.23% | -2.8232 | — | — |
| 65536 | 32768 | Standard | -2.43 | 7 of 250 | 2.80% | 1.36% to 5.67% | -2.8232 | — | — |

## Quiet noisy-channel decode measurements

The [native and freestanding replay](tests/fec/channel_latency.cpp) uses the first 128 inputs at each middle level above, or 64 for the two longest blocks. All three targets used the same packed message and signed Q4 observation bytes. These 1,792 frames are part of the channel sample. The [per-frame records](results/noisy_frames.csv) agree on all return codes and callback counts across Zen 5 AVX-512, Grace NEON and V8 SIMD128. The 18 missed frames on each target left output unchanged. All misses contribute to latency.

Each cell shows **median / 95th percentile in µs**. The median averages the two middle values. The 95th percentile uses rank `ceil(0.95 × count)` starting from one. The [summary](results/noisy_decode.csv) includes maxima and the sum of verifier calls. The sample sizes make the upper tail sensitive to individual frames. The default DEEP search stops at the first exact match. Planning and verification occur inside the timed call. Loading channel data and checking the result occur outside it.

| n | k | Memory | Es/N0 dB | Misses / frames | Zen 5 µs | Grace µs | V8 µs |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 96 | 48 | Standard | -1.82 | 1 / 128 | 43.80 / 46.76 | 55.36 / 57.63 | 57.19 / 90.44 |
| 128 | 64 | Standard | -1.80 | 1 / 128 | 13.43 / 19.49 | 24.40 / 31.10 | 25.81 / 156.55 |
| 128 | 64 | 32 KiB | -1.79 | 1 / 128 | 26.05 / 129.11 | 99.27 / 214.69 | 74.48 / 308.37 |
| 512 | 172 | Standard | -4.14 | 3 / 128 | 54.59 / 68.14 | 240.67 / 250.75 | 187.80 / 1,444.20 |
| 512 | 256 | Standard | -1.87 | 0 / 128 | 72.26 / 90.41 | 326.02 / 338.98 | 254.22 / 873.17 |
| 512 | 256 | 32 KiB | -1.83 | 0 / 128 | 126.18 / 185.67 | 444.80 / 505.70 | 287.28 / 1,175.68 |
| 640 | 320 | Standard | -1.85 | 0 / 128 | 86.34 / 98.18 | 392.10 / 401.86 | 306.00 / 390.59 |
| 1024 | 512 | Standard | -1.87 | 1 / 128 | 42.31 / 60.20 | 75.79 / 114.21 | 100.88 / 1,139.03 |
| 2048 | 1024 | Standard | -1.98 | 2 / 128 | 63.62 / 82.24 | 124.43 / 167.04 | 132.42 / 752.53 |
| 3072 | 1536 | Standard | -2.01 | 4 / 128 | 46.97 / 297.17 | 77.25 / 598.28 | 69.33 / 903.29 |
| 4096 | 2048 | Standard | -2.05 | 1 / 128 | 63.19 / 103.11 | 103.33 / 184.61 | 92.73 / 218.16 |
| 8192 | 4096 | Standard | -2.15 | 1 / 128 | 130.72 / 163.28 | 265.15 / 342.08 | 216.57 / 289.87 |
| 8192 | 4096 | 32 KiB | -1.99 | 0 / 128 | 2,339.67 / 3,028.67 | 2,095.57 / 2,712.40 | 1,397.33 / 2,089.24 |
| 32768 | 16384 | Standard | -2.37 | 0 / 64 | 1,408.04 / 2,396.98 | 3,108.85 / 5,503.62 | 2,291.74 / 4,089.65 |
| 65536 | 32768 | Standard | -2.43 | 3 / 64 | 4,806.45 / 6,072.06 | 10,323.56 / 13,664.60 | 7,567.63 / 10,183.84 |

The [window log](results/noisy_windows.csv) includes one discarded V8 run at 640/320 with a busy sibling. All accepted Zen and V8 windows used CPU 18 with zero busy ticks and at least two idle ticks on CPU 82. Grace used CPU 4 with at most one busy tick beyond child CPU time. Native warmup repeated the first input at least eight times and for at least 25 ms. Native calls interrupted by a context switch retried the same frame with a limit of 64 attempts. Grace retried one frame at 8,192/4,096 in low memory and one at 65,536/32,768. Zen had zero retries. The [V8 host](tests/fec/channel_latency.js) used 32 warmup calls per point, a whole-process quiet window, and no per-call filtering. Its measurements include the JavaScript call boundary and any runtime scheduling or compilation.

At 8,192/4,096 the compact decoder took a median 2.34 ms on Zen at −1.99 dB. The standard decoder took 0.13 ms at −2.15 dB. The memory profiles were sampled at different signal levels, so their ratio does not isolate the effect of storage.

## Verification record

| Check | Evidence and scope |
| --- | --- |
| Native CTest | 78 of 78 passed in 468.11 s on the release build. A separate run of 22 affected primary, companion and coexistence tests also passed. The timing executable runs separately. |
| Sanitizers | 15 of 15 primary tests passed under Clang 20 AddressSanitizer and UndefinedBehaviorSanitizer. |
| Bindings | 51 Python tests using the C extension and staged shared libraries. Both Go test packages passed with the race detector and cgocheck2 against the static libraries. All 22 Rust tests passed in the offline release workspace. Allocation tests use separate processes to isolate their global counters. |
| Lean 4 | [71 public obligations](proofs/bobcat_bounds/AxiomAudit.lean#L1642) in the companion proof suite. The proof scope is described [here](proofs/bobcat_bounds/README.md). |
| ABI and reachability | 18 of 18 primary and 67 of 67 companion versioned exports. Source check reached 54 of 54 kernel slots across ten tables and 71 translation units. The 8,193 fixture values matched. |
| ISA audit | 103 objects and 76 linked binaries. Hooks disabled. No forbidden ISA leakage, ZMM or Q spills under the linked audit rules. The primary Linux shared library has zero bytes of `.bss`. |
| Source and artifact policy | The source and ELF scanner checked the allowlist and symbol and string rules. The scope is defined by [the scanner](scripts/verify_patent_clean.py). |
| Cross-ISA parity | Scalar, SSSE3, AVX2, AVX-512F+BW+VL, native ARMv8.0-A NEON and freestanding WASM32 SIMD128 agreed on [240 ordered records](results/ordered_candidates.csv). |

The [transcript comparison](scripts/check_frames.py) checked 40 shapes with four effort settings, low memory and greedy only. Each shape exercised clean soft and hard decode, then a forced-reject soft input. Each implementation produced 4,266 verifier calls, including 38 complete 64-call lists. No reject-only trial delivered bytes. The comparison checked padding, duplicate candidates, unmodified output on rejection and 120 adjacent effort prefixes. This coverage samples the domain. Forced rejection checks callback handling and does not determine an independent false-accept probability.

The six streams each contain 6,031,532 bytes with SHA-256 `db09bc8349de686a94a4eb80554a0fcc89fdfb6638bf3ce7e65bd099bb8a1d63`. The [noisy replay tests](tests/fec/test_fec_short_and_osd_decoders.cpp#L1097-L1169) assert recovery on six witnesses. Two additional cases, 128/96 at index 520 and level 24 and 97/48 at index 272 and level 14, allowed rejection after missed recovery. They check monotonicity, output preservation and rejection status.

### Stack-access review

[The conservative scan](scripts/scan_vector_stack.py) counts memory operands based on stack or frame registers. This includes local arrays and potential general-purpose uses of the frame register. The counts alone cannot distinguish a compiler spill, intentional storage or an unrelated base address.

| Object | XMM | YMM | ZMM | Mask |
| --- | --- | --- | --- | --- |
| Scalar and API | 0 | 0 | 0 | 0 |
| SSSE3 | 318 | 0 | 0 | 0 |
| AVX2 | 196 | 115 | 0 | 0 |
| AVX-512 | 215 | 69 | 5 | 9 |

The native NEON disassembly had zero direct SP or X29 references involving Q, D, S or V registers, including structured stores. Indirect address computations require separate analysis.

[The GCC check](scripts/scan_gcc_spills.py) replays each x86 SIMD compilation with a final RTL dump, compares the object against the linked input and looks for vector or mask operations involving GCC's `%sfp` slots. It found 49 instruction and mode pairs for SSSE3, 41 for AVX2 and 18 for AVX-512. A spill and a reload can both contribute. This diagnostic does not classify every possible memory access. The zero-spill requirement remains unmet. The two SSSE3 Plotkin functions `adjust_leaf32` and `batch_expand_mask32` have no such entries in this build.

### Reproduction

Use GCC 13.3 for the native release build. The [ISA configuration](cmake/BobcatISA.cmake#L240-L259) enables local optimization attributes on x86 release kernels to limit unrolling and reduce register pressure. The codec requires assertions and uses `-fno-exceptions -fno-rtti -fno-lto`. Set `WASM_LD` to the installed LLVM 20 linker if it is outside PATH. Run from the source root with CPU affinity, process priority and CUDA visibility set as above.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build
ctest --test-dir build --output-on-failure
scripts/build_frame_probe.sh native
scripts/build_frame_probe.sh wasm
python3 -B scripts/verify_perf_gates.py --check-source . --build-dir build
python3 -B scripts/audit_isa.py --build-dir build --hooks-off --require-shared --check-linked-elfs \
    --wasm-module build-wasm/bobcat.wasm --wasm-caller-memory
python3 -B scripts/verify_patent_clean.py --build-dir build --require-elf
python3 -B scripts/scan_gcc_spills.py
for isa in 1 2 3 5
do
    build/check "$isa" >"build/$isa.bin"
done
node tests/fec/frame_probe.js build/probe.wasm >build/8.bin
```

On native Grace use `scripts/build_frame_probe.sh neon`, then `build/check 7 >build/7.bin`. The script reserves V8 through V15 in the NEON translation unit. Transfer the transcript to the measurement directory and run the following on the Zen host. The last command independently enforces the speed ratio and currently exits with failure.

```sh
python3 -B scripts/check_frames.py build/1.bin build/2.bin build/3.bin build/5.bin build/7.bin build/8.bin
python3 -B scripts/quiet_frames.py 18 82 build/check 5 measure
python3 -B scripts/quiet_frames.py 18 82 node tests/fec/frame_probe.js build/probe.wasm measure
scripts/sample_channel.sh
cmake --build build --target test_fec_timing
python3 -B scripts/quiet_frames.py 18 82 build/test_fec_timing
```

The native Grace measurement command is `python3 -B scripts/quiet_frames.py 4 -1 build/check 7 measure`. The channel script emits the measured columns. Join the reference columns by n, k and control decoder. Use [the source index](results/source_symbols.csv) to look up individual definitions within these primary files.

### Replaying the noisy channel

After building the native and WebAssembly probes, use the [build script](scripts/build_channel_latency.sh) to link the timing harnesses to those codec objects. Run the following on the Zen host.

```sh
scripts/build_channel_latency.sh native
scripts/build_channel_latency.sh wasm
python3 -B scripts/channel_latency.py generate
python3 -B scripts/channel_latency.py Zen
python3 -B scripts/channel_latency.py V8
```

Copy `build-channel/data/` and `results/channel_samples.csv` to the corresponding paths in the native Grace checkout. Build the NEON probe as above, then run `scripts/build_channel_latency.sh neon` and `python3 -B scripts/channel_latency.py Grace`. Copy `build-channel/Grace.csv` and `build-channel/Grace.windows` back to the Zen host. The [comparison script](scripts/channel_latency.py) checks the SHA-256 digests of the fixture bytes, the quiet windows, frame order, statuses and verification counts before writing the three CSV files. Run it with `python3 -B scripts/channel_latency.py compare`.

## Primary translation units and headers

| File and inclusive lines | Bytes |
| --- | --- |
| [`CMakeLists.txt#L1-L482`](CMakeLists.txt#L1-L482) | 21,133 |
| [`abi/exports.txt#L1-L18`](abi/exports.txt#L1-L18) | 376 |
| [`abi/soft_decision_exports.txt#L1-L67`](abi/soft_decision_exports.txt#L1-L67) | 1,590 |
| [`cmake/BobcatISA.cmake#L1-L279`](cmake/BobcatISA.cmake#L1-L279) | 11,542 |
| [`cmake/BobcatTests.cmake#L1-L319`](cmake/BobcatTests.cmake#L1-L319) | 14,884 |
| [`include/bobcat/bobcat.h#L1-L214`](include/bobcat/bobcat.h#L1-L214) | 7,706 |
| [`src/fec/api.cpp#L1-L1404`](src/fec/api.cpp#L1-L1404) | 51,530 |
| [`src/fec/bobcat.exports#L1-L18`](src/fec/bobcat.exports#L1-L18) | 394 |
| [`src/fec/bobcat.map#L1-L23`](src/fec/bobcat.map#L1-L23) | 508 |
| [`src/fec/bobcat_fec_avx2.cpp#L1-L38`](src/fec/bobcat_fec_avx2.cpp#L1-L38) | 863 |
| [`src/fec/bobcat_fec_avx512.cpp#L1-L38`](src/fec/bobcat_fec_avx512.cpp#L1-L38) | 865 |
| [`src/fec/bobcat_fec_neon_v80.cpp#L1-L38`](src/fec/bobcat_fec_neon_v80.cpp#L1-L38) | 885 |
| [`src/fec/bobcat_fec_scalar.cpp#L1-L28`](src/fec/bobcat_fec_scalar.cpp#L1-L28) | 676 |
| [`src/fec/bobcat_fec_ssse3.cpp#L1-L38`](src/fec/bobcat_fec_ssse3.cpp#L1-L38) | 862 |
| [`src/fec/bobcat_fec_wasm_simd128.inl#L1-L43`](src/fec/bobcat_fec_wasm_simd128.inl#L1-L43) | 1,018 |
| [`src/fec/detail/fec_ebch_bma.inl#L1-L1957`](src/fec/detail/fec_ebch_bma.inl#L1-L1957) | 90,536 |
| [`src/fec/detail/fec_encoder.inl#L1-L52`](src/fec/detail/fec_encoder.inl#L1-L52) | 1,637 |
| [`src/fec/detail/fec_freestanding.hpp#L1-L73`](src/fec/detail/fec_freestanding.hpp#L1-L73) | 1,708 |
| [`src/fec/detail/fec_layer2_kernels.inl#L1-L1863`](src/fec/detail/fec_layer2_kernels.inl#L1-L1863) | 96,529 |
| [`src/fec/detail/fec_multihub_ldpc.inl#L1-L1030`](src/fec/detail/fec_multihub_ldpc.inl#L1-L1030) | 36,897 |
| [`src/fec/detail/fec_multihub_ldpc_wire.hpp#L1-L1234`](src/fec/detail/fec_multihub_ldpc_wire.hpp#L1-L1234) | 76,334 |
| [`src/fec/detail/fec_platform.hpp#L1-L93`](src/fec/detail/fec_platform.hpp#L1-L93) | 3,391 |
| [`src/fec/detail/fec_plotkin32.inl#L1-L8837`](src/fec/detail/fec_plotkin32.inl#L1-L8837) | 379,802 |
| [`src/fec/detail/fec_plotkin32_wire.hpp#L1-L464`](src/fec/detail/fec_plotkin32_wire.hpp#L1-L464) | 16,059 |
| [`src/fec/detail/fec_short32_ml.inl#L1-L1883`](src/fec/detail/fec_short32_ml.inl#L1-L1883) | 81,387 |
| [`src/fec/detail/fec_simd.inl#L1-L421`](src/fec/detail/fec_simd.inl#L1-L421) | 19,313 |
| [`src/fec/detail/fec_tbcc.inl#L1-L3636`](src/fec/detail/fec_tbcc.inl#L1-L3636) | 146,802 |
| [`src/fec/detail/fec_tbcc_wire.hpp#L1-L280`](src/fec/detail/fec_tbcc_wire.hpp#L1-L280) | 10,057 |
| [`src/fec/detail/fec_tu_body.inl#L1-L835`](src/fec/detail/fec_tu_body.inl#L1-L835) | 33,613 |
| [`src/fec/detail/fec_unified.inl#L1-L386`](src/fec/detail/fec_unified.inl#L1-L386) | 13,962 |
| [`src/fec/detail/fec_wasm_memory.inl#L1-L24`](src/fec/detail/fec_wasm_memory.inl#L1-L24) | 659 |
| [`src/fec/fec_short_wire.hpp#L1-L565`](src/fec/fec_short_wire.hpp#L1-L565) | 19,526 |
| [`src/fec/internal.hpp#L1-L146`](src/fec/internal.hpp#L1-L146) | 4,938 |
| [`src/fec/simd.cmake#L1-L23`](src/fec/simd.cmake#L1-L23) | 1,050 |
| [`src/fec/sources.cmake#L1-L4`](src/fec/sources.cmake#L1-L4) | 84 |

## C entry points

The address and length columns come from the linked ELF symbol tables. Addresses are offsets within each library image before relocation. Follow the definition links for the exact source bodies.

### `BOBCAT_1.0`

| C name | Definition | Address | Bytes |
| --- | --- | --- | --- |
| `bobcat_abi_version` | [`src/fec/api.cpp#L989-L991`](src/fec/api.cpp#L989-L991) | `0xe220` | 10 |
| `bobcat_boxplus_q4_array` | [`src/fec/api.cpp#L1123-L1139`](src/fec/api.cpp#L1123-L1139) | `0xf9e0` | 326 |
| `bobcat_boxplus_q4_i8` | [`src/fec/api.cpp#L1119-L1121`](src/fec/api.cpp#L1119-L1121) | `0xf780` | 600 |
| `bobcat_combine_xor_q4` | [`src/fec/api.cpp#L1141-L1158`](src/fec/api.cpp#L1141-L1158) | `0xfb30` | 359 |
| `bobcat_decode_hard` | [`src/fec/api.cpp#L1103-L1117`](src/fec/api.cpp#L1103-L1117) | `0xf740` | 50 |
| `bobcat_decode_soft` | [`src/fec/api.cpp#L1087-L1101`](src/fec/api.cpp#L1087-L1101) | `0xf710` | 47 |
| `bobcat_detected_isa` | [`src/fec/api.cpp#L997-L999`](src/fec/api.cpp#L997-L999) | `0xe240` | 94 |
| `bobcat_encode` | [`src/fec/api.cpp#L1068-L1085`](src/fec/api.cpp#L1068-L1085) | `0xf670` | 151 |
| `bobcat_glare_filter_q4` | [`src/fec/api.cpp#L1160-L1176`](src/fec/api.cpp#L1160-L1176) | `0xfca0` | 326 |
| `bobcat_glare_filter_quads224_q4` | [`src/fec/api.cpp#L1178-L1202`](src/fec/api.cpp#L1178-L1202) | `0xfdf0` | 220 |
| `bobcat_isa_name` | [`src/fec/api.cpp#L1001-L1014`](src/fec/api.cpp#L1001-L1014) | `0xe2a0` | 176 |
| `bobcat_params_valid` | [`src/fec/api.cpp#L1045-L1047`](src/fec/api.cpp#L1045-L1047) | `0xe4b0` | 26 |
| `bobcat_scratch_bytes` | [`src/fec/api.cpp#L1049-L1066`](src/fec/api.cpp#L1049-L1066) | `0xe4d0` | 127 |
| `bobcat_sip40_open` | [`src/fec/api.cpp#L1246-L1402`](src/fec/api.cpp#L1246-L1402) | `0x10070` | 6148 |
| `bobcat_sip40_seal` | [`src/fec/api.cpp#L1204-L1244`](src/fec/api.cpp#L1204-L1244) | `0xfed0` | 408 |
| `bobcat_status_string` | [`src/fec/api.cpp#L1016-L1039`](src/fec/api.cpp#L1016-L1039) | `0xe350` | 336 |
| `bobcat_version_string` | [`src/fec/api.cpp#L993-L995`](src/fec/api.cpp#L993-L995) | `0xe230` | 12 |
| `bobcat_workspace_alignment` | [`src/fec/api.cpp#L1041-L1043`](src/fec/api.cpp#L1041-L1043) | `0xe4a0` | 10 |

### `BOBCAT_SOFT_DECISION_1.0`

| C name | Definition | Address | Bytes |
| --- | --- | --- | --- |
| `bobcat_adsb_decode` | [`src/soft_decision/core/deferred/adsb.cpp#L22-L27`](src/soft_decision/core/deferred/adsb.cpp#L22-L27) | `0xbf90` | 9 |
| `bobcat_adsb_encode` | [`src/soft_decision/core/deferred/adsb.cpp#L16-L20`](src/soft_decision/core/deferred/adsb.cpp#L16-L20) | `0xbf80` | 9 |
| `bobcat_adsb_workspace_bytes` | [`src/soft_decision/core/deferred/adsb.cpp#L11-L14`](src/soft_decision/core/deferred/adsb.cpp#L11-L14) | `0xbf70` | 9 |
| `bobcat_ble_decode` | [`src/soft_decision/core/deferred/ble.cpp#L22-L27`](src/soft_decision/core/deferred/ble.cpp#L22-L27) | `0xbfc0` | 9 |
| `bobcat_ble_encode` | [`src/soft_decision/core/deferred/ble.cpp#L16-L20`](src/soft_decision/core/deferred/ble.cpp#L16-L20) | `0xbfb0` | 9 |
| `bobcat_ble_workspace_bytes` | [`src/soft_decision/core/deferred/ble.cpp#L11-L14`](src/soft_decision/core/deferred/ble.cpp#L11-L14) | `0xbfa0` | 9 |
| `bobcat_context_init_abi` | [`src/soft_decision/core/api.cpp#L68-L106`](src/soft_decision/core/api.cpp#L68-L106) | `0x44c0` | 227 |
| `bobcat_golay_short_decode` | [`src/soft_decision/core/deferred/golay_short.cpp#L25-L33`](src/soft_decision/core/deferred/golay_short.cpp#L25-L33) | `0xbdf0` | 9 |
| `bobcat_golay_short_decode_soft` | [`src/soft_decision/core/deferred/golay_short.cpp#L35-L43`](src/soft_decision/core/deferred/golay_short.cpp#L35-L43) | `0xbe00` | 9 |
| `bobcat_golay_short_encode` | [`src/soft_decision/core/deferred/golay_short.cpp#L16-L23`](src/soft_decision/core/deferred/golay_short.cpp#L16-L23) | `0xbde0` | 9 |
| `bobcat_golay_short_workspace_bytes` | [`src/soft_decision/core/deferred/golay_short.cpp#L11-L14`](src/soft_decision/core/deferred/golay_short.cpp#L11-L14) | `0xbdd0` | 9 |
| `bobcat_ldpc_hf_decode` | [`src/soft_decision/core/deferred/ldpc_hf.cpp#L22-L27`](src/soft_decision/core/deferred/ldpc_hf.cpp#L22-L27) | `0xbec0` | 9 |
| `bobcat_ldpc_hf_encode` | [`src/soft_decision/core/deferred/ldpc_hf.cpp#L16-L20`](src/soft_decision/core/deferred/ldpc_hf.cpp#L16-L20) | `0xbeb0` | 9 |
| `bobcat_ldpc_hf_workspace_bytes` | [`src/soft_decision/core/deferred/ldpc_hf.cpp#L11-L14`](src/soft_decision/core/deferred/ldpc_hf.cpp#L11-L14) | `0xbea0` | 9 |
| `bobcat_llr_accumulate` | [`src/soft_decision/verify/api.cpp#L198-L231`](src/soft_decision/verify/api.cpp#L198-L231) | `0x8bc0` | 420 |
| `bobcat_llr_finalize_i8` | [`src/soft_decision/verify/api.cpp#L233-L263`](src/soft_decision/verify/api.cpp#L233-L263) | `0x8d70` | 275 |
| `bobcat_mlse_decode` | [`src/soft_decision/core/deferred/mlse.cpp#L16-L21`](src/soft_decision/core/deferred/mlse.cpp#L16-L21) | `0xbe60` | 9 |
| `bobcat_mlse_workspace_bytes` | [`src/soft_decision/core/deferred/mlse.cpp#L11-L14`](src/soft_decision/core/deferred/mlse.cpp#L11-L14) | `0xbe50` | 9 |
| `bobcat_osd_decode` | [`src/soft_decision/core/deferred/osd.cpp#L22-L27`](src/soft_decision/core/deferred/osd.cpp#L22-L27) | `0xbe90` | 9 |
| `bobcat_osd_encode` | [`src/soft_decision/core/deferred/osd.cpp#L16-L20`](src/soft_decision/core/deferred/osd.cpp#L16-L20) | `0xbe80` | 9 |
| `bobcat_osd_workspace_bytes` | [`src/soft_decision/core/deferred/osd.cpp#L11-L14`](src/soft_decision/core/deferred/osd.cpp#L11-L14) | `0xbe70` | 9 |
| `bobcat_plan_decode` | [`src/soft_decision/core/plan.cpp#L821-L877`](src/soft_decision/core/plan.cpp#L821-L877) | `0x6ff0` | 1811 |
| `bobcat_plan_decode_soft` | [`src/soft_decision/core/plan.cpp#L879-L965`](src/soft_decision/core/plan.cpp#L879-L965) | `0x7710` | 2513 |
| `bobcat_plan_encode` | [`src/soft_decision/core/plan.cpp#L747-L819`](src/soft_decision/core/plan.cpp#L747-L819) | `0x69d0` | 1553 |
| `bobcat_plan_geometry` | [`src/soft_decision/core/plan.cpp#L725-L745`](src/soft_decision/core/plan.cpp#L725-L745) | `0x68a0` | 297 |
| `bobcat_plan_init` | [`src/soft_decision/core/plan.cpp#L581-L723`](src/soft_decision/core/plan.cpp#L581-L723) | `0x5dd0` | 2761 |
| `bobcat_plan_storage_bytes` | [`src/soft_decision/core/plan.cpp#L547-L579`](src/soft_decision/core/plan.cpp#L547-L579) | `0x5a70` | 850 |
| `bobcat_qr_model2_decode_soft` | [`src/soft_decision/core/deferred/qr_model2.cpp#L22-L27`](src/soft_decision/core/deferred/qr_model2.cpp#L22-L27) | `0xc060` | 9 |
| `bobcat_qr_model2_encode` | [`src/soft_decision/core/deferred/qr_model2.cpp#L16-L20`](src/soft_decision/core/deferred/qr_model2.cpp#L16-L20) | `0xc050` | 9 |
| `bobcat_qr_model2_geometry` | [`src/soft_decision/core/deferred/qr_model2.cpp#L11-L14`](src/soft_decision/core/deferred/qr_model2.cpp#L11-L14) | `0xc040` | 9 |
| `bobcat_quantize` | [`src/soft_decision/verify/api.cpp#L40-L106`](src/soft_decision/verify/api.cpp#L40-L106) | `0x81d0` | 1033 |
| `bobcat_rfid_decode` | [`src/soft_decision/core/deferred/rfid.cpp#L22-L27`](src/soft_decision/core/deferred/rfid.cpp#L22-L27) | `0xbff0` | 9 |
| `bobcat_rfid_encode` | [`src/soft_decision/core/deferred/rfid.cpp#L16-L20`](src/soft_decision/core/deferred/rfid.cpp#L16-L20) | `0xbfe0` | 9 |
| `bobcat_rfid_workspace_bytes` | [`src/soft_decision/core/deferred/rfid.cpp#L11-L14`](src/soft_decision/core/deferred/rfid.cpp#L11-L14) | `0xbfd0` | 9 |
| `bobcat_rs1b_decode` | [`src/soft_decision/core/deferred/rs1b.cpp#L22-L28`](src/soft_decision/core/deferred/rs1b.cpp#L22-L28) | `0xbdb0` | 9 |
| `bobcat_rs1b_decode_soft` | [`src/soft_decision/core/deferred/rs1b.cpp#L30-L37`](src/soft_decision/core/deferred/rs1b.cpp#L30-L37) | `0xbdc0` | 9 |
| `bobcat_rs1b_encode` | [`src/soft_decision/core/deferred/rs1b.cpp#L16-L20`](src/soft_decision/core/deferred/rs1b.cpp#L16-L20) | `0xbda0` | 9 |
| `bobcat_rs1b_workspace_bytes` | [`src/soft_decision/core/deferred/rs1b.cpp#L11-L14`](src/soft_decision/core/deferred/rs1b.cpp#L11-L14) | `0xbd90` | 9 |
| `bobcat_sd_abi_version` | [`src/soft_decision/core/api.cpp#L20-L22`](src/soft_decision/core/api.cpp#L20-L22) | `0x42a0` | 10 |
| `bobcat_sd_detected_isa` | [`src/soft_decision/core/api.cpp#L64-L66`](src/soft_decision/core/api.cpp#L64-L66) | `0x44b0` | 9 |
| `bobcat_sd_isa_name` | [`src/soft_decision/core/api.cpp#L49-L62`](src/soft_decision/core/api.cpp#L49-L62) | `0x4400` | 176 |
| `bobcat_sd_status_string` | [`src/soft_decision/core/api.cpp#L24-L47`](src/soft_decision/core/api.cpp#L24-L47) | `0x42b0` | 336 |
| `bobcat_sd_version_string` | [`src/soft_decision/core/api.cpp#L16-L18`](src/soft_decision/core/api.cpp#L16-L18) | `0x4290` | 12 |
| `bobcat_sd_workspace_alignment` | [`src/soft_decision/core/api.cpp#L108-L110`](src/soft_decision/core/api.cpp#L108-L110) | `0x45b0` | 10 |
| `bobcat_short_decode_batch` | [`src/soft_decision/core/deferred/golay_short.cpp#L45-L57`](src/soft_decision/core/deferred/golay_short.cpp#L45-L57) | `0xbe10` | 9 |
| `bobcat_tpc_decode` | [`src/soft_decision/core/deferred/tpc.cpp#L22-L27`](src/soft_decision/core/deferred/tpc.cpp#L22-L27) | `0xc020` | 9 |
| `bobcat_tpc_decode_soft` | [`src/soft_decision/core/deferred/tpc.cpp#L29-L34`](src/soft_decision/core/deferred/tpc.cpp#L29-L34) | `0xc030` | 9 |
| `bobcat_tpc_encode` | [`src/soft_decision/core/deferred/tpc.cpp#L16-L20`](src/soft_decision/core/deferred/tpc.cpp#L16-L20) | `0xc010` | 9 |
| `bobcat_tpc_workspace_bytes` | [`src/soft_decision/core/deferred/tpc.cpp#L11-L14`](src/soft_decision/core/deferred/tpc.cpp#L11-L14) | `0xc000` | 9 |
| `bobcat_vara_hf_ack` | [`src/soft_decision/core/deferred/vara_hf.cpp#L67-L71`](src/soft_decision/core/deferred/vara_hf.cpp#L67-L71) | `0xbf60` | 9 |
| `bobcat_vara_hf_combine` | [`src/soft_decision/core/deferred/vara_hf.cpp#L55-L59`](src/soft_decision/core/deferred/vara_hf.cpp#L55-L59) | `0xbf40` | 9 |
| `bobcat_vara_hf_control_decode` | [`src/soft_decision/core/deferred/vara_hf.cpp#L41-L46`](src/soft_decision/core/deferred/vara_hf.cpp#L41-L46) | `0xbf20` | 9 |
| `bobcat_vara_hf_control_encode` | [`src/soft_decision/core/deferred/vara_hf.cpp#L35-L39`](src/soft_decision/core/deferred/vara_hf.cpp#L35-L39) | `0xbf10` | 9 |
| `bobcat_vara_hf_decode` | [`src/soft_decision/core/deferred/vara_hf.cpp#L61-L65`](src/soft_decision/core/deferred/vara_hf.cpp#L61-L65) | `0xbf50` | 9 |
| `bobcat_vara_hf_encode` | [`src/soft_decision/core/deferred/vara_hf.cpp#L48-L53`](src/soft_decision/core/deferred/vara_hf.cpp#L48-L53) | `0xbf30` | 9 |
| `bobcat_vara_hf_init` | [`src/soft_decision/core/deferred/vara_hf.cpp#L21-L26`](src/soft_decision/core/deferred/vara_hf.cpp#L21-L26) | `0xbef0` | 9 |
| `bobcat_vara_hf_qrn` | [`src/soft_decision/core/deferred/vara_hf.cpp#L28-L33`](src/soft_decision/core/deferred/vara_hf.cpp#L28-L33) | `0xbf00` | 9 |
| `bobcat_vara_hf_state_bytes` | [`src/soft_decision/core/deferred/vara_hf.cpp#L16-L19`](src/soft_decision/core/deferred/vara_hf.cpp#L16-L19) | `0xbee0` | 9 |
| `bobcat_vara_hf_workspace_bytes` | [`src/soft_decision/core/deferred/vara_hf.cpp#L11-L14`](src/soft_decision/core/deferred/vara_hf.cpp#L11-L14) | `0xbed0` | 9 |
| `bobcat_verify` | [`src/soft_decision/verify/api.cpp#L127-L196`](src/soft_decision/verify/api.cpp#L127-L196) | `0x8620` | 1432 |
| `bobcat_verify_policy_init` | [`src/soft_decision/verify/api.cpp#L16-L38`](src/soft_decision/verify/api.cpp#L16-L38) | `0x80f0` | 220 |
| `bobcat_verify_workspace_bytes` | [`src/soft_decision/verify/api.cpp#L108-L125`](src/soft_decision/verify/api.cpp#L108-L125) | `0x85e0` | 54 |
| `bobcat_viterbi_wava_decode` | [`src/soft_decision/core/deferred/viterbi_wava.cpp#L22-L27`](src/soft_decision/core/deferred/viterbi_wava.cpp#L22-L27) | `0xbe40` | 9 |
| `bobcat_viterbi_wava_encode` | [`src/soft_decision/core/deferred/viterbi_wava.cpp#L16-L20`](src/soft_decision/core/deferred/viterbi_wava.cpp#L16-L20) | `0xbe30` | 9 |
| `bobcat_viterbi_wava_workspace_bytes` | [`src/soft_decision/core/deferred/viterbi_wava.cpp#L11-L14`](src/soft_decision/core/deferred/viterbi_wava.cpp#L11-L14) | `0xbe20` | 9 |
| `bobcat_workspace_hard_diag` | [`src/soft_decision/core/api.cpp#L141-L190`](src/soft_decision/core/api.cpp#L141-L190) | `0x4710` | 615 |
| `bobcat_workspace_soft_diag` | [`src/soft_decision/core/api.cpp#L112-L139`](src/soft_decision/core/api.cpp#L112-L139) | `0x45c0` | 334 |
