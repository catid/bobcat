# Which code does Bobcat use?

Only two numbers select the wire. A message contains `k` bits, its codeword contains `n` bits, and `p = n − k` is the redundancy. Use `1 ≤ k ≤ n ≤ 65,536`. Both ends must use the same dimensions. Bits are packed least significant bit first within each byte.

The [classifier and mode selector](../src/fec/detail/fec_wire_v2.hpp) are shared by the [encoder](../src/fec/detail/fec_encoder.inl), [decoder](../src/fec/detail/fec_unified.inl), [plan API](../src/fec/api.cpp) and [companion wire description](../companions/wire.cpp). Changing the instruction set, confidence format, effort, verifier budget, scratch size or use of a plan preserves the codeword. A build can exclude long frames. It never remaps them.

## First matching row wins

`wire_id` names the public `BOBCAT_WIRE_…` value. `engine_id` is zero for boundary codes. Rates and High share engine 4. The last three columns count distinct dimension pairs supported by each profile.

| Condition in priority order | Wire and ID | Engine | AirGap ≤ 256 | Caracal ≤ 2,048 | Full ≤ 65,536 |
|---|---|---:|---:|---:|---:|
| `k = n` | `IDENTITY` 1 | 0 | 256 | 2,048 | 65,536 |
| `k = 1` | `REPETITION` 2 | 0 | 255 | 2,047 | 65,535 |
| `p = 1` | `SPC` 3 | 0 | 254 | 2,046 | 65,534 |
| `k ≤ 16` | `FWHT` 4 | 1 | 3,690 | 30,570 | 982,890 |
| `n ≤ 96` or `p < p_alg(n)` | `ALGEBRAIC` 5 | 2 | 9,321 | 113,001 | 6,491,497 |
| `n ≤ 640` or both `k ≤ 256` and `3k ≤ n` | `TRELLIS` 6 | 3 | 19,120 | 504,624 | 15,741,744 |
| High band below | `HIGH` 8 | 4 | 0 | 169,178 | 127,813,850 |
| Every remaining pair | `RATES` 7 | 4 | 0 | 1,274,662 | 1,996,289,830 |
| **Valid pairs** | | | **32,896** | **2,098,176** | **2,147,516,416** |

The algebraic cutoff is **exclusive**. The High band applies only after the first six tests. For example, `641/576` has 65 parity bits. It selects High. `641/577` has 64 and selects Algebraic.

| Codeword length | `p_alg(n)` | High band |
|---|---:|---|
| 1–640 | 41 | Empty |
| 641–1,024 | 65 | `5p ≤ n + 4` |
| 1,025–2,048 | 65 | `p < floor(n/8)` |
| 2,049–3,072 | 65 | `16p ≤ n + 7` |
| 3,073–8,192 | 80 | `16p ≤ n + 7` |
| 8,193–32,768 | 96 | `16p ≤ n + 7` |
| 32,769–65,536 | 112 | `16p ≤ n + 7` |

`BOBCAT_MAX_BLOCK` accepts `256`, `2048` or `65536`. For invalid dimensions or an excluded frame, `bobcat_params_valid` is false, `bobcat_plan_bytes` and `bobcat_wire_fingerprint` return zero, and the codec rejects the request. `BOBCAT_WIRE_INVALID` is zero.

## Boundary codes

- **Identity** preserves every message bit. It includes `1/1`.
- **Repetition** sends the one message bit `n` times. It includes `2/1`.
- **Single parity check (SPC)** appends the XOR of all message bits. Logical bit `i` appears at `(i × stride) mod n`. The [stride](../src/fec/detail/fec_v2_short.hpp) starts at `floor(618034n/1000000)` with its low bit set. Advance by two, wrapping to one at `n`, until it is coprime to `n`. The [SPC decoder](../src/fec/detail/fec_v2_spc.inl) ranks flip sets whose parity equals the hard-decision syndrome. An odd syndrome requires an odd number of flips.

## Engine 1 · Walsh transform

A column is a `k`-bit mask. The transmitted bit is the parity of its intersection with the message. The [wire builder](../src/fec/detail/fec_v2_short_wire.inl) chooses the first applicable construction.

| Condition within FWHT | Mode | Column sequence |
|---|---|---|
| `n = 4` | `Block422` | `k = 2` and the four masks are `1, 2, 3, 2`. |
| `n ≤ 48` and `p ≤ 32` | `Parent` | Transpose the systematic short algebraic construction into column masks. Examples include `24/12` and `32/16`. |
| `k ≤ 10` and `n ≥ 2^k − 1` | `Simplex` | Cycle through the nonzero masks `1 … 2^k − 1`. |
| `k ≥ 11` and either `n > 2,048` or `n ≥ 2^k − 1` | `Hashed` | Begin with the `k` systematic unit masks and fill the remaining positions deterministically. The period is `1,024` above `2,048`, otherwise `n`. |
| All remaining FWHT pairs | `Prefix` | Use a prefix of a primitive shift-register sequence over `GF(2^k)` with the wire stride. |

At `2047/11` the Hashed row applies with period 2,047. At `2049/11` its period is 1,024. The [transform decoder](../src/fec/detail/fec_v2_fwht.inl) can sum observations of repeated columns before scoring the possible words.

## Engine 2 · Algebraic checks

- **`ShortAlgebraic`** covers `n ≤ 640`. The [short algebraic builder](../src/fec/detail/fec_v2_short_wire.inl) first consults its parent table for `9 ≤ n ≤ 32` and `4 ≤ k ≤ n − 4`. A nonzero entry selects the stored columns. The general construction builds the checks and systematic permutation for other pairs.
- **`LongAlgebraic`** covers `n > 640`. The [BCH builder](../src/fec/detail/fec_high_rate_wire.hpp) constructs polynomial remainder columns with supplementary checks. It uses a systematic message followed by `p` parity bits. This path belongs to engine 2 even though it shares implementation code with High.

## Engine 3 · Convolutional trellis

| Condition within Trellis | Mode | Memory and closure |
|---|---|---|
| `k < 80` and `n ≤ 256` | `Circular10` | 10 bits, 1,024 states, tail-biting |
| `k < 80` and `n > 256` | `Terminated10` | 10 bits, 1,024 states, ten tail ticks |
| `k ≥ 80` | `Circular12` | 12 bits, 4,096 states, tail-biting |

The [trellis builder](../src/fec/detail/fec_v2_short_wire.inl) adds `r = 4` check bits above 256 symbols. At smaller lengths `r = 2` if `3k ≥ 2n`, otherwise `r = 0`. The two-check polynomial is `0x7` and the four-check polynomial is `0x1d`. The `512/256` construction rotates check positions by 170 and normalizes the final four columns.

Let `t = k + r` plus the ten extra ticks for `Terminated10`. Start with `m = max(2, ceil(n/t))`. If `m > 4`, use eight legs when `n > 640` and four otherwise. The transmitted period is `min(n, m × t)`. The builder defines the generator taps, puncturing schedule and circular inverse. The [decoder](../src/fec/detail/fec_v2_trellis.inl) uses a bounded search for circular paths. Its compact schedules change memory use and candidate coverage without changing the taps.

## Engine 4 · High

High uses a systematic, sparse, quasi-cyclic matrix with a triangular parity part. Six dimension pairs select [stored progressive edge growth (PEG) tables](../src/fec/detail/fec_high_rate_tables.inl). The remaining pairs use `Generated` in the [matrix builder](../src/fec/detail/fec_high_rate_wire.hpp).

| `n` | `k` | `p` | Mode | Layers | Hub blocks | Bridge blocks | Hub degree |
|---:|---:|---:|---|---:|---:|---:|---:|
| 3,584 | 3,472 | 112 | `Peg3584` | 14 | 69 | 139 | 13 |
| 5,120 | 4,928 | 192 | `Peg5120` | 12 | 55 | 0 | 12 |
| 6,144 | 5,952 | 192 | `Peg6144` | 12 | 67 | 0 | 12 |
| 8,192 | 8,000 | 192 | `Peg8192` | 24 | 130 | 150 | 17 |
| 16,384 | 16,256 | 128 | `Peg16384` | 16 | 173 | 325 | 13 |
| 65,535 | 65,343 | 192 | `Peg65535` | 12 | 143 | 327 | 12 |

Generated matrices have 16 layers. With `L` layers, `z = floor(p/L)` and the first `p mod L` layers each have an extra check. At `65536/65424` the matrix has 112 parity bits and no degree-four data blocks. The [high-rate search](../src/fec/detail/fec_high_rate_search.inl) may prune its candidate search above 1,024 symbols. That choice leaves the matrix intact.

## Engine 4 · Rates

The [rate selector](../src/fec/detail/fec_rate_wire.hpp) chooses a base graph and a lift `z`. In the [table definitions](../src/fec/detail/fec_rate_graphs.inl), `K` is the information column count, `P` counts transmitted parity columns, `H` counts auxiliary columns and `Z` is the lift step. Shortening fixes unused information bits. The wire starts with the message and transmits up to `P × z` parity bits. The parity sampler handles each residue class separately. When `k + P × z < n` the encoder repeats the resulting period to fill the frame.

### SmallLift · 641 through 2,048 symbols

Apply these rules in order. A pair fits when `Kz ≥ k` and `Pz ≥ p`.

1. For `8k ≤ 3n`, or for `16k ≤ 9n` with `p > 1,024`, examine lifts `32, 48, 64` in order. At each lift try `quarter_36`, `quarter_44`, `quarter_52` and `quarter` in order. Among fitting pairs minimize `4(Kz − k) + (Pz − p)`, adding 640 when `z = 48`. Keep the first minimum.
2. If no match was selected and `16k ≤ 9n`, `k ≤ 1,024` and `p ≤ 1,024`, use the first fitting `half_16` lift in `24, 32, 48, 64`.
3. Choose `five_eighths` for `16k ≤ 11n`, then `three_quarters` for `24k ≤ 19n`, then `five_sixths` for `32k ≤ 27n`, otherwise `seven_eighths`. Use the first fitting lift from `16, 24, 32, 48, 64`. The selector returns lift 64 if the search reaches the end.

### LongLift · 2,049 through 65,536 symbols

For a base graph, define `block = (K + P)Z`. Let `a = ceil(k/(KZ))` and `b = floor((n + floor(block/2))/block)`, using `b = 1` when `10k < n`. The trial lift is `z = Z × max(a, b)`.

A fit requires `z ≤ 1,536`, `(K + P + H)z ≤ 81,920`, `(P + H)z ≤ 67,584`, `Ez ≤ 262,144` and `(2(K + P + H) + E)z ≤ 512,000`. Here `E` denotes the total **edge count** returned by `Base::size()`. The field `Base::E` separately describes the extension structure. The selector calculates `parts` using `Match::split()` for every build so that both scratch profiles use the same parity positions.

In the following list, `choose(A, B)` takes B when it fits and either `z ≥ 256` or `5k ≥ 4Kz` for B. Otherwise it tries A. The first applicable successful choice wins.

1. **`16k < 3n`**. Compare `eighth` and `eighth_80` by information capacity `Kz`, preferring `eighth_80` on a tie. Use the winner if it fits with one part. Otherwise try `long_eighth` when `6k ≤ n`, then `sixth`.
2. **`8k ≤ 3n`**. Start with `choose(quarter, long_quarter)`. If `k ≤ 384 × quarter_52.K`, also try `quarter_36`, `quarter_44` and `quarter_52` in that order at lifts up to 384. Replace the match only for strictly smaller `Kz` or when no match exists.
3. **`4k ≥ n` and `16k ≤ 9n`**. Use `half_16` through `n = 9,216`. Above that use `half` when `2k ≤ n`. Otherwise prefer a fitting `half_kplus2` if `k ≤ 66 × 128 × floor((n + 8192)/16384)`. Next try `bridge_9_17` and then any fitting `half_kplus2`.
4. **`2k > n` and `16k ≤ 11n`**. Use `five_eighths` when it fits with `z ≤ 1,024`.
5. **`10k > 9n` or `k > 57,344`**. Use `ten_elevenths`.
6. **`2k > n` and `24k ≤ 19n`**. Use `choose(three_quarters, long_three_quarters)`.
7. **`24k > 19n` and `32k ≤ 27n`**. If `k > 512 × long_five_sixths.K` use `five_sixths`. Otherwise use `choose(five_sixths, long_five_sixths)`.
8. **Remaining high ratios**. Use `seven_eighths_extra` if it fits and `p ≥ seven_eighths.P × z + floor(z/8)` at that lift. Otherwise use `choose(seven_eighths, long_seven_eighths)`.

## Checking an endpoint

Call `bobcat_plan_info(plan, &info)` to inspect `n_bits`, `k_bits`, `wire_id`, `engine_id`, `wire_fingerprint_u64` and the byte requirements. Plans are immutable local objects. Do not send their memory representation to a peer. Compare `bobcat_wire_fingerprint(n, k)` at the two endpoints as a configuration check. It uses FNV-1a over little-endian construction fields and supplies no message authentication.

The [dispatch test](../tests/fec/test_v2_2billion_dispatch.cpp) constructs independent intervals for each row of the triangle and checks all 2,147,516,416 family selections. Separate fixtures exercise plan metadata, transition neighbors, encoded words, fingerprints, and clean hard and Q8 decoding across the 22 modes. The full pair count measures routing parity. The [usage guide](USAGE.md) covers channel formats and acceptance.
