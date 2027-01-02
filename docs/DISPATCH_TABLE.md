# Bobcat 2.0.0 · Bit-FEC dispatch for every frame size

Use this page to recover the wire from two integers. The [classifier and mode selector](../src/fec/detail/fec_wire_v2.hpp) run in the order below. The [public plan](../include/bobcat/bobcat.h) exposes the family as `wire_id` and its group as `engine_id`. The mode refines the family internally.

## First matching row wins

Set `p = n − k`. Reject `k = 0`, `k > n` or `n > 65536`. The public API also rejects dimensions above the build cap (256, 2048 or 65536). All comparisons use integer arithmetic. Division of nonnegative integers rounds down unless marked `ceil`.

| Test in order | Family | Wire ID | Engine ID | Mode or next decision |
| --- | --- | ---: | ---: | --- |
| `k = n` | Identity | 1 | 0 | `Identity` |
| `k = 1` | Repetition | 2 | 0 | `Repetition` |
| `p = 1` | Spc | 3 | 0 | `Spc` |
| `k ≤ 16` | Fwht | 4 | 1 | [Generator columns](#generator-columns) |
| `n ≤ 96` or `p < p_alg(n)` | Algebraic | 5 | 2 | `ShortAlgebraic` through 640, then `LongAlgebraic` |
| `n ≤ 640` or (`k ≤ 256` and `3k ≤ n`) | Trellis | 6 | 3 | [State and output](#state-and-output) |
| `n ≤ 1024` and `5p ≤ n + 4` | High | 8 | 4 | [High matrices](#high-matrices) |
| `1025 ≤ n ≤ 2048` and `p < floor(n/8)` | High | 8 | 4 | Same |
| `n > 2048` and `16p ≤ n + 7` | High | 8 | 4 | Same |
| Otherwise | Rates | 7 | 4 | `SmallLift` through 2048, then `LongLift` |

| Inclusive length range | 1–640 | 641–3072 | 3073–8192 | 8193–32768 | 32769–65536 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Exclusive `p_alg(n)` | 41 | 65 | 80 | 96 | 112 |

For example, `(2,1)` repeats. At `n = 640`, payloads 600 and 599 give Algebraic and Trellis. At `n = 1024` the High interval is `65…205` parity bits. At 1025 it is `65…127`. At 2049 it ends at 128. At `n = 4096`, increasing `k` from 256 to 257 crosses from Trellis to Rates.

## Wire conventions

Pack every bit array low bit first. Position `j` occupies bit `j mod 8` of byte `floor(j/8)`. Ignore spare high input bits and clear them on output. Where a stride is specified, [`stride_n`](../src/fec/detail/fec_v2_short.hpp) starts at `floor(618034n/1000000)` with the low bit set. Advance by two until coprime to `n`, wrapping to 1 whenever the value reaches `n`. Write `π(i) = i·stride_n(n) mod n`.

Identity copies the message. Repetition sends its one bit in every position. Spc writes message bit `i` at `π(i)` and the XOR of all message bits at `π(k)`. The following three families share the [short wire builder](../src/fec/detail/fec_v2_short_wire.inl).

## Generator columns

Fwht transmits the binary inner product of the message with column `j mod period`. Use the first applicable row. The period is `n` unless specified.

| Condition | Mode | Ordered columns |
| --- | --- | --- |
| `n = 4` | `Block422` | `1, 2, 3, 2` |
| `n ≤ 48` and `p ≤ 32` | `Parent` | Use the short algebraic plan. Unit vectors occupy the systematic positions. Parity column `r` collects bit `r` of each data check column. |
| (`n > 2048` or `n ≥ 2^k − 1`) and `k ≤ 10` | `Simplex` | `1…2^k − 1` in order, period `2^k − 1` |
| Same length test and `k > 10` | `Hashed` | Period `1024` if `n > 2048`, else `n`. Use `1 << j` for `j < k` and `1 + mix(j+1) mod (2^k − 1)` thereafter. |
| Otherwise | `Prefix` | Place successive powers starting at 1 at `π(i)`, doubling and reducing by `kPrims[k]`. |

`mix` uses unsigned 32-bit arithmetic. XOR with the value shifted right 16, multiply by `0x7feb352d`, XOR with the result shifted right 15, multiply by `0x846ca68b`, then XOR with the result shifted right 16. Each shift uses the current value.

## Algebraic parity

XOR the check columns of the set information bits. Write the result low bit first in check order. The parity columns form the identity.

* `ShortAlgebraic` and `Parent` use `build_alg_plan`. A nonzero `short_data::parent(n,k)` selects masked table columns in natural position order. The selector applies only for `9 ≤ n ≤ 32` and `4 ≤ k ≤ n − 4`. Otherwise set `d = max(3,ceil(log₂ n))`. For `p ≤ 6` or (`p ≤ d` and `n ≥ 2^p`), repeat the sequence of nonzero columns, skipping powers of two on the first pass, and place data then checks via `π`.
* For all other short plans, take the all-ones row unless `p = d` and `n < 2^d`. Add independent binary rows of odd powers from distinct doubling orbits in the field defined by `prims[d−3]`, then unit rows as needed to reach rank `p`. Pivot at the highest surviving coordinate. Assign ascending nonpivots to data, descending pivots to parity and apply `π`.
* `LongAlgebraic` writes data first. In [`high::BCH`](../src/fec/detail/fec_high_rate_wire.hpp), set `m = max(12,ceil(log₂ n))`. For `p ≤ m` use degree `p` and `taps[p−2]`. Otherwise restore the implicit leading term of each polynomial and multiply the first `floor((p−1)/m)` factors from `factors[m−12]` to obtain degree `D`. Data column `i` starts with the remainder of `x^(D+i)` modulo this polynomial (use `D = p` for the taps case). When `D < p`, append one bit to make that column odd, then the low `p−D−1` bits of `mix(i+1)`.

## State and output

| Condition | Trellis mode | Memory | Boundary |
| --- | --- | ---: | --- |
| `k ≥ 80` | `Circular12` | 12 | Start with the last 12 input bits |
| `k < 80` and `n > 256` | `Terminated10` | 10 | Start at zero and append ten zero ticks |
| Otherwise | `Circular10` | 10 | Start with the last ten input bits |

Append `r = 4` checks for `n > 256`, else 2 if `3k ≥ 2n`, else 0. For nonzero `r` generate check columns from right to left starting at 1, doubling modulo `0x1d` or `0x7` for four or two checks. At `(512,256)` rotate the destination back by 170 modulo `k+r` and transform columns by the inverse basis of the last four positions. Append the XOR of selected columns **most significant check bit first** before any zero ticks.

Let `t = k + r + zero ticks` and `q = ceil(n/t)`. Use `m = max(2,q)` through `q = 4`, otherwise 4 legs through length 640 and 8 above it. Use `taps[v == 12][m == 8 ? 3 : m−2]` in `build_trellis_plan`. At each tick shift the input into bit zero and take the parity against each retained tap in increasing leg order.

The period is `P = min(n,mt)`. Start an accumulator at `floor(t/2)` and a deletion counter `a = 0`. At tick `i` add `mt−P`. While the accumulator is at least `t`, subtract `t` and clear leg `m−1−(a mod m)`, incrementing `a` after each deletion. With two legs or on retry clear the highest remaining leg. Eight legs always use `2 + ((a+i) mod 6)`. A failed circular seam solve retries with tap zero set to octal `02011` or `010173` for memory 10 or 12. Repeat whole periods, then send tail index `j` from slot `(j mod t)m + floor(j/t)`, restarting `j` at zero.

## High matrices

[`select_peg` and `Matrix`](../src/fec/detail/fec_high_rate_wire.hpp) use these exact pairs. All six use the corresponding `arcs_n` table with no lag. Each byte encodes layer `floor(byte/z)` and turn `byte mod z`. Blocks occur in hub, degree-four bridge, then degree-three order.

| n | p | Mode | Layers L | z | Hubs | Bridges | Hub degree |
| ---: | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 3584 | 112 | `Peg3584` | 14 | 8 | 69 | 139 | 13 |
| 5120 | 192 | `Peg5120` | 12 | 16 | 55 | 0 | 12 |
| 6144 | 192 | `Peg6144` | 12 | 16 | 67 | 0 | 12 |
| 8192 | 192 | `Peg8192` | 24 | 8 | 130 | 150 | 17 |
| 16384 | 128 | `Peg16384` | 16 | 8 | 173 | 325 | 13 |
| 65535 | 192 | `Peg65535` | 12 | 16 | 143 | 327 | 12 |

All other High shapes use `Generated`, with `L = 16`, `z = floor(p/L)` and `B = ceil(k/z)`. Set the hub percentage to the first match of 16 for `n < 6144`, 17 for `B > 1024`, 22 for `352 ≤ B ≤ 640` and `n < 12288`, else 20. Round the hub count to nearest, ties up, and cap it at 512. Hub degree is 13.

Enable lag for `p < 192` or (`n < 6144` and (`p < 256` or `B < 352`)). Use `four = floor((39B+50)/100)` only with lag, `B ≥ 352` and (`p < 128` or `B ≤ 1024`). Otherwise use zero. Force `four = 0` for `n > 32768` and `p < 128`. The remaining blocks are triples. If `max(triples,four)` exceeds `128z²` with lag, `p ≥ 128` and `B > 1024`, or `96z²` in any other case, use expanded supports, clear lag and cap triples at `272z²`. Use `Matrix::layers` and `turn` in hub, triple, degree-four order.

Data comes first. Layer `r` has width `z + [r < p mod L]` and starts at `rz + min(r,p mod L)`. XOR each data lane into its selected layers at `(lane + turn) mod width`. Let `s` be these row sums. At time `t` use `i(t) = start(t mod L) + floor(t/L)`. Store `a(t) = s[i(t)] XOR a(t−1)` at `k+i(t)`, also XORing `a(t−7)` when lag is on. Negative times contribute zero.

## Rates base and lift

In [`rates::select`](../src/fec/detail/fec_rate_wire.hpp), each [base](../src/fec/detail/fec_rate_graphs.inl) supplies `K` data columns, `P` transmitted parity columns, `H` auxiliary columns, lift unit `Z` and extension count `E`. Let `C = K+P+H`, `R = P+H` and `S = start[R]` (socket count). A base name below refers to exactly that source object.

### SmallLift

1. If `8k ≤ 3n` or (`16k ≤ 9n` and `p > 1024`), loop over `z = 32,48,64`, then `quarter_36, quarter_44, quarter_52, quarter` in that order. Keep the first minimum of `4(Kz−k) + Pz−p + 640[z=48]` among choices with `Kz ≥ k` and `Pz ≥ p`. Return it if present.
2. If `16k ≤ 9n`, `k ≤ 1024` and `p ≤ 1024`, return `half_16` with the first of `24,32,48,64` covering both dimensions.
3. Choose `five_eighths` for `16k ≤ 11n`, else `three_quarters` for `24k ≤ 19n`, else `five_sixths` for `32k ≤ 27n`, else `seven_eighths`. Use the first covering lift in `16,24,32,48,64`, defaulting to 64. All small lifts have one part.

### LongLift

Define `fit(b)` using `D = (K+P)Z`, `u = 1` when `10k < n` and `u = floor((n+floor(D/2))/D)` otherwise. Take `z = Z·max(ceil(k/(KZ)),u)`. Reject if any of `z, Cz, Rz, Sz, (2C+S)z` exceeds its respective limit `1536, 81920, 67584, 262144, 512000`. Set `parts` by the rule below. For `choose(a,b)` return `fit(b)` if valid and (`z ≥ 256` or `5k ≥ 4Kz`) for that fit, else `fit(a)`.

Apply these tests in order. A conditional return that fails its stated qualification continues down the table.

| Test | Result |
| --- | --- |
| `16k < 3n` | Between fits of `eighth` and `eighth_80` minimize `Kz`, favoring `eighth_80` on a tie. Return the selected fit if valid with one part. Otherwise for `6k ≤ n` return `fit(long_eighth)` if valid. Finally return `fit(sixth)`. |
| `8k ≤ 3n` | Start at `choose(quarter,long_quarter)`. When `k ≤ 13·384` try fits of `quarter_36, quarter_44, quarter_52` in order with `z ≤ 384`. Keep a valid fit if none yet or if it strictly reduces `Kz`. Return if valid. |
| `4k ≥ n` and `16k ≤ 9n` | Through `n = 9216` return `fit(half_16)`. Then for `2k ≤ n` return `fit(half)`. Otherwise return valid `fit(half_kplus2)` if `k ≤ 66·128·floor((n+8192)/16384)`. Next try `fit(bridge_9_17)`, then `fit(half_kplus2)`, returning the first valid fit. |
| `2k > n` and `16k ≤ 11n` | Return valid `fit(five_eighths)` with `z ≤ 1024`. |
| `10k > 9n` or `k > 56·1024` | Return `fit(ten_elevenths)`. |
| `2k > n` and `24k ≤ 19n` | Return `choose(three_quarters,long_three_quarters)`. |
| `24k ≤ 19n` | Defensive empty result in `select`. An empty match in Rates decoding is an internal error. |
| `32k ≤ 27n` | For `k > 107·512` return `fit(five_sixths)`, else `choose(five_sixths,long_five_sixths)`. |
| Otherwise | Return valid `fit(seven_eighths_extra)` if `p ≥ 8z + floor(z/8)` for that lift. Otherwise return `choose(seven_eighths,long_seven_eighths)`. |

### Residue classes and transmission

For `Match::split` set `T = max(0,Cz/8−8512)` bytes, `A = 2(32768−T)` nibbles and `U = 2ceil(S/2)`. If `Uz ≤ A` take one part. Otherwise use the least `g ≥ 2` with `gZ` dividing `z` and `Uz/g + z·shared_count ≤ A`. This calculation belongs to the wire in **both** profiles.

`shared_count = H−1 + ceil((K−skip)/spacing)`. Skip two leading columns only for `(K,P) = (66,64)`. Use spacing 1 for `K < P`, then 6 for `K = 107`, 5 for other `K > 96`, 2 for `K` in `40,48,60` or `(56,10)`, 10 for `(64,64)` or `(66,64)`, 3 for `(36,32)`, else 8.

[`prepare`](../src/fec/detail/fec_rate_wire.hpp) uses [short rotations](../src/fec/detail/fec_rate_lifts.inl) below 64. Otherwise reduce each edge shift modulo `z/g` and multiply by `g`. Only when `g > 1`, add one on shared columns of odd rows satisfying (`r ≤ P−E` or `r ≥ P−E+H`). Shared columns are the spaced data columns starting at `skip` and auxiliaries above the root `K+P`. Working back from row `P−E`, advance root shifts by `gZ` modulo `z` until each root exponent including its chain suffix is divisible by the odd part of `z`.

Start data at column 0 if `E ≠ 0`, otherwise `K−ceil(k/z)`. Shorten unused information positions to zero. Solve the auxiliary and staircase checks as in [the derivation](math/08-general-bit-fec-and-list-search.md). Send the `k` data bits first. Send `h = min(p,Pz)` parity bits in column order if complete. Otherwise for output parity index `i` use residue `a = i mod g`, `b = ceil((h−a)/g)` and parity offset `g·floor(floor(i/g)·(Pz/g)/b) + a`. Repeat the resulting `k+h` bits cyclically to length `n`.

## Decoder and workspace

[`bobcat_scratch_bytes`](../src/fec/api.cpp) returns 8192 for the three boundaries or `GREEDY_ONLY`. Otherwise it returns 32768 with `LOW_RAM_32K` or `n ≤ 96`, and 524288 elsewhere. These are caller arena bytes, separate from plans and the call stack. Greedy checks the hard slice only and rejects erasures. For every family except Identity and Repetition, [`search_frame`](../src/fec/detail/fec_unified.inl) can submit a fully pinned message directly outside greedy mode.

| Family or mode | Default (512 KiB ceiling) | LOW_RAM_32K |
| --- | --- | --- |
| Identity | Slice, honor pins, optionally check alternatives on up to six free positions | Same |
| Repetition | Signed 64-bit sum, zero wins ties, then complement if allowed | Same |
| Spc | [Fast 2-State SPC](../src/fec/detail/fec_v2_spc.inl), at most 64 entries per parity. Unmasked long Q8 can merge 2048-sample spans on vector builds. | Same 8192-byte arena |
| Fwht | [Split transform](../src/fec/detail/fec_v2_fwht.inl) with up to 4096 bins | Same ranker, long Q8 input converted by span |
| ShortAlgebraic | [`DualOsd::run`](../src/fec/detail/fec_v2_alg.inl) | Same |
| LongAlgebraic | [`high::decode`](../src/fec/detail/fec_high_rate.inl), direct syndrome then `small`. The field search requires `n > 16384`, `p > 64`, soft input and no mask | Same wire and syndrome, bounded elimination span, no full-memory field search |
| Circular10 | [`search_graph`](../src/fec/detail/fec_v2_trellis.inl) | Reduced graph and fixed-start replay. Skip graph pass for verified `r = 0` at effort indices 2 and 3. |
| Terminated10 | `search_graph` | Reduced graph, no circular replay |
| Circular12 | `search_graph` | `compact_run` through 256, then [`dualcut`](../src/fec/detail/fec_v2_dualcut.inl) |
| High | Direct syndrome, then layered beliefs and bounded refinement | Try packed layers for `n ≤ 8192` and `p ≤ 512`. Otherwise or on fit failure try regular layers, then the reduced-state search. |
| Rates | [`rates::search`](../src/fec/detail/fec_rate_decode.inl) with byte or word beliefs | Same entry when it fits, else [check packets or nibbles](../src/fec/detail/fec_rate_packed.inl) |

For Trellis, a consistent inverse can finish first. With pins and at most six free bits the decoder can score the whole allowed set before entering any graph search. For High and LongAlgebraic a verifier with more than one call can accept a systematic proposal before syndrome work. For High, a one-bit data match that costs more than the two weakest unpinned Q4 magnitudes together can be [deferred to DEEP](math/08-general-bit-fec-and-list-search.md#when-does-a-syndrome-match-wait). A short pair test can also finish first for `n ≤ 2048`, `p ≥ 32`, no saved item and no mask.

**Q8 conversion.** [`decode_q8`](../src/fec/detail/fec_unified.inl) converts through 2048 readings locally. For longer frames it can buffer a full Fwht input at offset 32768 in the default non-greedy arena. Other long inputs use spans or individual readings. The [packed Rates decoder](../code_math.md#low-memory-check-storage) can stage directly mapped columns of up to 1536 readings at exponent 4 before selecting a residue. Across converted spans use [one exponent per frame](math/08-general-bit-fec-and-list-search.md#likelihood-and-quantization).

**Rates fit.** Subtract `64·ceil(k/512)` from the profile bytes to get available space. Byte state needs `2Cz + Sz + 2048`, word state `2C(z+32) + Sz + 2048`. Enter packed decoding when byte state fails or when (any active pin or `z = 24`) and word state fails. Use packets only for `z ≤ 384` and `K ≥ P`. Try `T + 2Rz + (z/8)·Σ max(0,d−3) ≤ 32768` over row degrees `d`. Next, only for `K = P` and maximum degree at most eight, try `T + Rz + (z/8)·Σ max(0,d−1) ≤ 32768`. If neither qualifies, store nibbles for one residue class at a time.

**High fit.** [`Packed::run`](../src/fec/detail/fec_high_rate.inl) requires at most 394 arcs per layer including staircase arcs. Budget two bytes per hub variable, one per other variable and `ceil(edges/2)+16` bytes for messages. Each allocation rounds up to eight bytes. Start with `32768 − pad(ceil(n/8))` bytes, where `pad` rounds up to eight. If the nibble budget exceeds this, borrow the word and use all 32768 bytes. Through `n = 5120` with `p ≤ 256`, try a precise layout first. It fits when `pad(edges) + 8w + pad(D + floor((LB−D)/floor(255/w))) + 2n` fits this allowance, with `D = data_links` and `w = width(0)`. Otherwise use the nibble budget. A 4096-byte local area holds the best candidate, any relocated word and the queue. Packed sweep limits by effort are 6, 14, 24 and 40, with 32 at DEEP for the precise layout. On failure, `Beliefs::init` needs four bytes per link, two per variable, one per edge and eight per lane of the widest layer, each array aligned to eight bytes after the word and list. If these do not fit, `high::compact` uses the same matrix with reduced state.

[Mathematical overview](../math.md) · [Storage and kernels](../code_math.md) · [Worked frames](../codec_details.md)
