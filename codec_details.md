# Bobcat 1.0.0 · Decoder architecture and worked examples

## Architecture and core innovations

Bobcat packages two zero-allocation, `-fno-exceptions -fno-rtti -fno-lto` C99/C++20 soft-decision FEC engines (`0 B` of `.bss` in the primary `libbobcat`; the companion keeps an `8 B` dispatch cache) behind caller-owned 64-byte-aligned workspaces: **[`libbobcat`](include/bobcat/bobcat.h)** (`BOBCAT_1.0`, `18` C99 exports) for arbitrary-length `(n, k)` headerless binary block coding (`1 ≤ k ≤ n ≤ 65,536`, `0` implicit wire headers, bit-exact across 6 ISAs: Scalar, SSSE3, AVX2, AVX-512BW, ARMv8.0-A NEON, WASM32 SIMD128) paired with an external authenticity callback `verify_cb(cand_msg, k_bits, verify_ctx)`, and **[`libbobcat_soft_decision`](include/bobcat/soft_decision.h)** (`BOBCAT_SOFT_DECISION_1.0`, `67` C99 exports across 9 ISAs including `AVX2+GFNI` and `AVX-512+GFNI`) for fixed wire standards gated by a unified outward-rounded integer Bayesian posterior and pure-noise (`H0`) detector. Neither library ever writes an unverified candidate to caller output buffers.

```mermaid
flowchart LR
    In["Q4 LLRs / Hard Bits + (n, k)"] --> L2["Optional Layer-2 Conditioning (Glare / Quad224 / Boxplus / XOR)"]
    L2 --> R5["5-Regime Router (Boundary ML, eBCH-BMA, Zero-Tail Trellis, Multi-Subblock Chase)"]
    R5 --> Fast["O(N) Strict Clean Greedy + Budget-Guarded Fano (1963) Probe"]
    Fast -->|"Unresolved"| Graph["Biased-int8 Half-Gap Builder (512 KiB L2 Cap 8,703 / 32 KiB L1 Griewank Cap 511)"]
    Graph --> IDA["32/64/128-Syndrome Min-Plus Korf IDA* + Early-Reconvergent Traceback"]
    Fast -->|"Candidate"| Gate["Deduplicated 128-Entry Verify Gate (verify_cb / Sip40)"]
    IDA -->|"CRC-Valid Candidates"| Gate
    Gate -->|"Accepted"| Out["Atomic Commit to msg_out (Untouched on Reject)"]
```

### Unified 5-regime bit-FEC dispatch (`1 ≤ k ≤ n ≤ 65,536`)

Every [`bobcat_encode`](src/fec/api.cpp#L1663-L1686), [`bobcat_decode_soft`](src/fec/api.cpp#L1688-L1702), and [`bobcat_decode_hard`](src/fec/api.cpp#L1704-L1718) call classifies `(n_bits, k_bits)` deterministically from lengths alone ([`classify_single_block`](src/fec/fec_wire_rc2.hpp#L676-L688), [`decode_common_entry`](src/fec/api.cpp#L1318-L1484)) with zero profile negotiation or packet headers:

| Regime (`1 ≤ k ≤ n ≤ 65,536`) | Wire Construction & Interleaving | Decoder Algorithm & Scratch Contract ([`bobcat_scratch_bytes`](src/fec/api.cpp#L1627-L1661)) | Primary Source Anchors |
| :--- | :--- | :--- | :--- |
| **1. Identity (`k == n`)** | Direct systematic bits (`0` parity) | `O(n)` hard slice + ordered weakest-LLR bit-flip Chase up to effort verify budget (`8 KiB` with `BOBCAT_FLAG_GREEDY_ONLY`; `32 KiB` otherwise) | [`decode_identity_all_n`](src/fec/api.cpp#L551-L692), [`solve_identity_block`](src/fec/detail/fec_tu_body.inl#L1874-L1950) |
| **2. Repetition (`k == 1`, `n ≥ 2`)** | Single bit repeated across `n` positions | `O(n)` signed Q4 aggregate ML (strict unanimous non-erased check under `BOBCAT_FLAG_GREEDY_ONLY`), `8 KiB` greedy / `32 KiB` L1 | [`decode_repetition1_all_n`](src/fec/api.cpp#L695-L771), [`decode_single_block_impl`](src/fec/detail/fec_tu_body.inl#L2005-L2184) |
| **3. Wagner SPC (`97 ≤ n ≤ 1,024`, `k == n - 1`)** | Single overall parity bit + coprime stride `stride_u32(n)` | Exact `O(n)` Wagner soft ML + ordered even-parity subsets over the 7 weakest free coordinates (`2⁶ = 64` valid-parity hypotheses) | [`solve_spc_wagner_block`](src/fec/detail/fec_tu_body.inl#L923-L1046) |
| **4. Short `eBCH-BMA` (`2 ≤ k < n ≤ 96`, `4,465` pairs)** | Shortened/extended `eBCH` parity synthesis on the fly from 5 primitive polynomials (`0x0B`, `0x13`, `0x25`, `0x43`, `0x83`; zero static `.rodata` code catalogs, bit-identical wire) + coprime stride `stride(n)` | 4-octad Walsh–Hadamard trellis & nibble-LUT exact ML/list solver for `n ≤ 32` (`≤ 4 KiB`), plus transposed nibble-shuffle OSD-2/OSD-3 + coroutine-resumable 2,048-bucket Order-4 Box-and-Match list search across 8 incremental bases in `32,768 B` (`32 KiB` L1) for `33 ≤ n ≤ 96` | [`fec_short32_ml.inl`](src/fec/detail/fec_short32_ml.inl), [`build_short_ebch_nk`](src/fec/fec_wire_rc2.hpp#L321-L626), [`fec_ebch_bma.inl`](src/fec/detail/fec_ebch_bma.inl), [`solve_short_ebch_block`](src/fec/detail/fec_tu_body.inl#L868-L920) |
| **5a. Single-Block Zero-Tail Trellis & Tight-Parity OSD (`97 ≤ n ≤ 1,024`, `2 ≤ k ≤ n - 2`)** | Homogeneous (`crc_init = 0`) `r`-bit inner CRC (`r ∈ {0..7}`) + `v ≤ 11` Zero-Tail convolutional code (unpunctured weight-9 `g₁ = 06747₈` at `v = 11`; `v ≤ 8` high-rate `897 ≤ k ≤ 1,022`; cycled low-rate wrapper for `k < ceil(n/8)`) + boundary-tapered puncturing + coprime stride `s · j mod n` | Two-leg `GF(2)` unit-triangular deconvolution + Fano probe + stateless backward-adjoint OSD + Order-4 BMA (`≤ 32 KiB` L1) on tight-parity `m = 2` shapes (`k ≤ 896` with `n − k ≤ 20`, `k > 896` with `n − k ≤ 34`), dedicated `(1024, 512)` Dial / `Cap = 8,703` / `Quick32` solvers, and arena-overlaid biased-`int8_t` half-gap detour graph (`512 KiB` L2 `C1WorkspaceT`, or `32 KiB` L1 `Quick32` + Griewank `C2L1WorkspaceT`, or `8 KiB` `BOBCAT_FLAG_GREEDY_ONLY`) + reachability-pruned `32/64/128`-syndrome `IDA*` | [`fec_deconvolution.inl`](src/fec/detail/fec_deconvolution.inl), [`fec_frozen_osd.inl`](src/fec/detail/fec_frozen_osd.inl), [`fec_fixed_1024.inl`](src/fec/detail/fec_fixed_1024.inl), [`fec_treetrellis.inl`](src/fec/detail/fec_treetrellis.inl), [`fec_fast_u8.inl`](src/fec/detail/fec_fast_u8.inl) |
| **5b. Multi-Subblock Chase (`1,025 ≤ n ≤ 65,536`, `2 ≤ k ≤ n - 1`)** | Balanced `S = ceil(n / 1024)` subblocks (`n_i ∈ {⌊n/S⌋, ⌈n/S⌉}`, `k_i = ⌊(i+1)k/S⌋ − ⌊ik/S⌋` or parity-deficit `n_i − (⌊(i+1)(n−k)/S⌋ − ⌊i(n−k)/S⌋)` whenever floor cuts would yield `k_i > n_i`) globally interleaved across `n` with `stride_u32(n)` | Sequential constant-scratch subblock solve (`512 KiB` L2 or `32 KiB` L1 via `23.25 KiB` [`Small24K`](src/fec/detail/fec_highrate256.inl#L11-L132)) retaining local alternate survivors & reliability margins + weakest-margin single/pair/triple whole-frame substitution Chase with 128-entry 128-bit fingerprint deduplication | [`PartitionGeometry`](src/fec/fec_wire_rc2.hpp#L986-L1042), [`try_multi_subblock_chase`](src/fec/api.cpp#L929-L1041), [`decode_multi_subblocks`](src/fec/api.cpp#L1044-L1316) |

### Core trellis and list-decoder innovations

1. **`O(N)` Exact-Zero-Disagreement Clean Greedy & Budget-Guarded Fano (1963) Shortcut:**
   - Before initializing any trellis workspace, [`try_clean_greedy_zt_strict`](src/fec/detail/fec_tu_body.inl#L1257-L1336) (and [`try_greedy_direct_u8`](src/fec/detail/fec_fast_u8.inl#L534-L637)) runs an `O(N)` direct shift-register reconstruction across all single-block Zero-Tail rates (`k = 2 .. 1,022`, including `HighRate256` above `R = 7/8`), inferring punctured legs deterministically from adjacent surviving parity equations and testing zero-tail closure, zero LLR disagreement on all non-erased wire bits, and all `r` inner CRC equations. Because path metrics are non-negative, a cost-0 trajectory whose unpunctured coordinates determine a unique codeword is provably unique maximum-likelihood (ML). Passing `BOBCAT_FLAG_GREEDY_ONLY` exposes this standalone fast path inside an `8,192 B` single-block scratch contract (`32,768 B` for `n ≤ 96` and `n > 1,024`) (`4,352 B` [`CleanGreedyOnlyScratch`](src/fec/detail/fec_tu_body.inl#L1238-L1241)) so two-stage receivers can clear clean frames in sub-microsecond L1 cache before allocating list-decoder scratch.
   - When a frame has high average reliability (`sum_mag ≥ 72 · n`, i.e., `mean |Q4| ≥ 72`) and `remaining_calls ≥ 2`, [`try_fano_1963_fast`](src/fec/detail/fec_fast_u8.inl#L640-L860) (invoked inside [`build_graph_only`](src/fec/detail/fec_fast_u8.inl#L3789-L3876) and [`C2L1WorkspaceT`](src/fec/detail/fec_fast_u8.inl#L3983-L4523)) runs a bounded-step sequential Fano (1963) tree walk to clear sparse bit errors without paying forward-backward trellis construction.

2. **Arena-Overlaid (`≤ 512 KiB` L2) Multi-Slice Biased-`int8_t` Exact Half-Gap Builder & 64-Bucket Detour Graph:**
   - [`C1WorkspaceT`](src/fec/detail/fec_fast_u8.inl#L2544-L2624) occupies `518,784 B` (within the `524,288 B` L2 contract) by overlaying a single `438,272 B` (`428 KiB`) arena across trellis construction, post-build syndrome DP tables, and `256 × k` bytes of packed 1-bit survivor decisions.
   - Unsigned prefix metrics `α ∈ [0, 254]` (`254` = saturated infinity) are XOR-biased by `0x80` into signed `int8_t` `[-128, +127]` so 16/32/64-lane SIMD signed saturating subtraction (`vpsubsb`, `vqsubq_s8`, `i8x16.sub_sat`) computes exact unsigned branch differences in a single byte instruction without widening to 16 bits ([`fec_fast_u8.inl#L867-L1782`](src/fec/detail/fec_fast_u8.inl#L867-L1782), forward butterfly [`#L1784-L1873`](src/fec/detail/fec_fast_u8.inl#L1784-L1873)). Exploiting the branch-metric parity invariant at each trellis merge, the signed competitor difference is divided by two without precision loss into a 1-byte `int8_t` half-gap (`1,024 B/tick` at `v = 11`, `4×` smaller than `int16_t` pair deltas).
   - [`build_windowed_halfgap_t`](src/fec/detail/fec_fast_u8.inl#L3224-L3384) partitions the forward pass across up to `MaxAnchors = 15` saved state checkpoints and replays windowed half-gap slices backward, retiring spent gap rows into `256 B/tick` packed decision rows at the top of the arena with zero overlap across all `467,792+` `(n, k)` shapes up to `k = 1,023` (calls with caller-pinned `known_mask` bits or `rows < v` use the 2-level midpoint-checkpointed [`build_ckpt_t`](src/fec/detail/fec_fast_u8.inl#L3388-L3619)).
   - Merges whose losing branch falls within the admission radius emit 8-byte [`Event64`](src/fec/detail/fec_fast_u8.inl#L2041-L2060) detour nodes (`Cap ≤ 8,703`, packing 14-bit successor event IDs, 7-bit inner-CRC syndrome differential, and a 6-bit retention bucket). Whenever occupancy reaches `15/16 · Cap`, [`fold_halfgap_events`](src/fec/detail/fec_fast_u8.inl#L2643-L2730) compacts the graph in place via a 64-bucket radix histogram (`folds < 64`) that preserves chronological tie order, remaps live DAG edges monotonically in one pass, and tightens the admission threshold.

3. **Projected `32/64/128`-Syndrome Min-Plus Lower-Bound Korf (1985) `IDA*` & Early-Reconvergent Traceback:**
   - Because the inner `r`-bit CRC (`r ≤ 7`) rejects `1 − 2⁻ʳ` of unconstrained trellis paths, enumerating raw Sesia–Caire–Viterbi list detours wastes search budget on CRC-invalid words. [`GraphSearchT::prepare`](src/fec/detail/fec_fast_u8.inl#L2126-L2369) computes an exact backward min-plus dynamic-programming table `lower[e][s]` over `SynDim ∈ {32, 64, 128}` projected CRC syndromes (`SynDim = 128` tracks all `2⁷` syndromes exactly; [`select_search_kind`](src/fec/detail/fec_fast_u8.inl#L3647-L3675) chooses the widest table that fits below `decision_row` in the `428 KiB` arena). Each DP row update vectorizes `j ⊕ x` across 16/32/64 byte lanes by splitting `x` into a 64-bit lane-group permutation and an in-lane nibble XOR byte shuffle (`pshufb` / `vqtbl1q_u8` / `i8x16.swizzle`) followed by saturating byte addition and unsigned minimum.
   - [`GraphSearchT::walk`](src/fec/detail/fec_fast_u8.inl#L2372-L2413) runs Korf (1985) iterative-deepening `A*` (`IDA*`) on an explicit `VisitFrame` stack (`0` recursion, `0` floating-point instructions), pruning every branch where `accumulated_cost + lower[next][required_syndrome] > threshold` so only inner-CRC-valid codewords are enumerated in non-decreasing metric bands.
   - [`ensure_base_ready`](src/fec/detail/fec_fast_u8.inl#L3621-L3644) materializes the ML survivor message `u_base` and state trajectory `st_base[0..k]` once. For each `IDA*` deviation path, [`walk_prepared_t`](src/fec/detail/fec_fast_u8.inl#L3753-L3765) starts at the first diverging tick `path[0]` from `st_base[path[0]]` and stops as soon as all path deviations are applied and `st == st_base[i]` reconverges with the base trajectory (`O(detour length)` instead of `O(k)` per candidate, `0` `%zmm` or ARM64 `Q`-register hot-loop spills, bit-exact across all 6 ISAs).

4. **`≤ 32 KiB` L1 Griewank-Checkpointed Solver, `-DBOBCAT_SLIM_ZT=ON`, and Unclipped `int16_t` Regimes:**
   - Setting `BOBCAT_FLAG_LOW_RAM_32K` or compiling with `-DBOBCAT_SLIM_ZT=ON` (`208.3 KiB` raw / `52.8 KiB` Brotli-11 freestanding WASM SIMD128 `-Oz` binary) switches single-block Zero-Tail decoding to [`C2L1WorkspaceT`](src/fec/detail/fec_fast_u8.inl#L3983-L4523) (`31,744 B ≤ 32,768 B` L1, preceded by [`Quick32_1024` / `FixedL1_1024`](src/fec/detail/fec_fixed_1024.inl) on `(1024, 512)` and [`tree_trellis::Quick32`](src/fec/detail/fec_treetrellis.inl) on `v = 11` shapes). It union-overlays `FanoScratch`, `BuildL1`, and `CandidatesL1` at byte offset `10,560`, packs 6-byte [`Event48`](src/fec/detail/fec_fast_u8.inl#L2064-L2084) nodes (`Cap = 511`, 9-bit ID + 7-bit syndrome), schedules optimal `Depth = 4` binomial Griewank prefix checkpoints ([`GriewankSplitsU8`](src/fec/detail/fec_fast_u8.inl#L3948-L3960), [`checkpoint.inl`](src/fec/detail/checkpoint.inl#L1-L19)), and recovers up to 64 candidates in a single replay pass via narrow `U8`/64-bit bit-sliced toggle masks ([`TraceL1::recover`](src/fec/detail/fec_fast_u8.inl#L4298-L4350)).
   - Dedicated unclipped `int16_t` trellis engines eliminate byte-metric clipping on high-SNR / deep-search shapes at `BALANCED` and `DEEP`: [`p7.inl`](src/fec/detail/p7.inl#L1-L53) + [`p7_paged.inl`](src/fec/detail/p7_paged.inl#L1-L120) (recomputing 8-tick strips and writing 8 rows of 1-bit decisions directly into each spent 8-bit forward snapshot row for `(512, 256)`) and [`multirate.inl`](src/fec/detail/multirate.inl#L1-L265) + [`scheduled64.inl`](src/fec/detail/scheduled64.inl#L1-L128) (for `n ≤ 128`).
   - Cold boundary and cycled low-rate solvers are isolated into `noinline` helpers so bit-FEC kernel translation units stay within a `5,456 B` (`-O3`) / `5,520 B` (`-O2`) per-function stack frame (`11,488 B` repository-wide maximum, verified via `-fstack-usage` below `12,288 B`).

5. **Fail-Closed Progressive 4-Tier Escalation & 128-Entry Candidate Deduplication:**
   - [`compute_max_effort_stage_caps`](src/fec/detail/fec_tu_body.inl#L115-L143) and the L2 escalation scheduler ([`fec_tu_body.inl#L1699-L1830`](src/fec/detail/fec_tu_body.inl#L1699-L1830)) treat `opts->effort` as a ceiling (`ULTRA_FAST → FAST → BALANCED → DEEP`), running a cheap probe where beneficial and building at most **one** target-effort L2 detour graph whose prepared event DAG is shared across progressively wider `IDA*` walks (`diag.effort_used` reports the stage that accepted).
   - [`BlockJudge`](src/fec/detail/fec_tu_body.inl#L177-L439) caches 128-bit fingerprints across all 128 slots in `prior_fp0`/`prior_fp1`, guaranteeing zero duplicate `verify_cb` calls across clean probes and progressive escalation stages, and stages candidates purely in workspace memory: if every candidate up to `max_verify_calls` is rejected, decoding returns `BOBCAT_ERR_REJECTED_UNVERIFIED` (or `BOBCAT_ERR_BUDGET_EXHAUSTED` when `max_verify_calls` is reached) with `msg_out` completely untouched.

### Layer-2 soft-algebra primitives, `Sip40` framing, and companion `libbobcat_soft_decision`

- **Layer-2 Q4 Soft-Algebra & Optical Conditioning (`libbobcat`, [`api.cpp#L1720-L2003`](src/fec/api.cpp#L1720-L2003), [`fec_layer2_kernels.inl`](src/fec/detail/fec_layer2_kernels.inl#L1-L1874)):**
  - **Exact integer Jacobian box-plus (`bobcat_boxplus_q4_i8`, `bobcat_boxplus_q4_array`, [`fec_layer2_kernels.inl#L201-L279`](src/fec/detail/fec_layer2_kernels.inl#L201-L279)):** Zero-table `Q4` check-node algebra `sign(a)·sign(b)·min(|a|,|b|) + J(|a+b|) − J(|a−b|)` using a 5-threshold piecewise-constant `J` correction (`64` pairs/vector on AVX-512BW, bit-exact across 6 ISAs).
  - **Partner-known XOR soft combining (`bobcat_combine_xor_q4`, [`fec_layer2_kernels.inl#L281-L316`](src/fec/detail/fec_layer2_kernels.inl#L281-L316)):** Combines `rx_target` with an already-decoded fountain/relay XOR partner `rx_xor` via `rx_target + (−1)^partner · rx_xor` using a `±60` extrinsic cap to bound burst-glare propagation before `[-127, +127]` `Q4` clamping.
  - **1D & Spatial `2×2`-Quad Optical Glare Conditioners (`bobcat_glare_filter_q4`, [`fec_layer2_kernels.inl#L11-L199`](src/fec/detail/fec_layer2_kernels.inl#L11-L229); `bobcat_glare_filter_quads224_q4`, [`fec_layer2_kernels.inl#L319-L1874`](src/fec/detail/fec_layer2_kernels.inl#L349-L1874)):** `glare_filter_q4` maps raw `Q3` optical samples + saturation masks through a Huber/Tukey biweight attenuator into `Q4` LLRs; `glare_filter_quads224_q4` conditions `56` `2×2`-differential optical quads (`224` channel bits) using `14×8` Batcher (1968) odd-even merge sort order statistics, a Box–Tiao (1968) two-component Gaussian/Cauchy Bayesian mixture LUT, `2×2`-quad halo pedestal subtraction and steep-slope blanking, and symmetric `Q5 → Q4` compression (`0` floats, `0` hardware divisions, 6-ISA bit-exact).
  - **`Sip40` Authenticated Whitening (`bobcat_sip40_seal`, `bobcat_sip40_open`, [`api.cpp#L403-L548`](src/fec/api.cpp#L403-L548), [`#L1805-L2003`](src/fec/api.cpp#L1805-L2003)):** Appends a 40-bit `SipHash-2-4` tag keyed by `"AG4M"` over `(n_bits, k_bits, frame_id, payload)` and XOR-whitens all `k_bits` with an `"AG4W"` counter stream, breaking systematic all-zero codewords and enforcing a `2⁻⁴⁰` false-accept floor (`payload_out == NULL` verifies candidates in place inside `verify_cb`).
- **Companion `libbobcat_soft_decision` (`BOBCAT_SOFT_DECISION_1.0`, [`include/bobcat/soft_decision.h`](include/bobcat/soft_decision.h), [`docs/SOFT_DECISION.md`](docs/SOFT_DECISION.md)):**
  - **Unified Outward-Rounded Bayesian VTC / `H0` Gate ([`posterior.cpp#L277-L507`](src/soft_decision/verify/posterior.cpp#L277-L507)):** Every standard decoder scores candidate codewords in exact `Q8` log-likelihood units against the original input readings and requires [`evaluate_candidates`](src/soft_decision/verify/posterior.cpp#L277-L505) to certify both (1) posterior log-odds `≥ odds_bits` over all competing codewords (bounding unvisited words conservatively via `rival_hi`) and (2) conditional sign-symmetry Neyman–Pearson rejection of pure noise (`H0`), incorporating codebook size, independent sync observations ([`stream_score_reference_q8`](src/soft_decision/verify/posterior.cpp#L146-L216)), and multi-alignment `looks`.
  - **Nine Vectorized Decoder Subsystems (`48` kernel slots across `9` tables, [`code_math.md`](code_math.md#3-where-is-each-operation-implemented)):**
    1. **RS-1B ([`rs1b/engine.cpp`](src/soft_decision/rs1b/engine.cpp), [`rs1b/soft.cpp`](src/soft_decision/rs1b/soft.cpp)):** `GF(2⁸)` Reed–Solomon over `0x11d` / `0x187` / CCSDS dual basis via `GFNI` linear basis isomorphism (`0x11b`), 64-word cache-aligned matrix transpose, Cantor-basis additive FFT evaluation, 64-hypothesis GMD + Chase soft list decoding, and `1..192`-bit `GF(2)` bit-erasure Gaussian elimination for `RS(155, 125)`.
    2. **Golay, Short BCH & QR Headers ([`golay/turyn.cpp`](src/soft_decision/golay/turyn.cpp), [`golay/syndrome.cpp`](src/soft_decision/golay/syndrome.cpp)):** 512-family Turyn `3×8` Walsh-Hadamard ML correlation (`(24, 12)` / `(23, 12)`), exact syndrome trellises (POCSAG, P25, D-STAR), and dual-copy QR format/version ML.
    3. **Viterbi, Circular WAVA & FM0/Miller MLSE ([`viterbi/engine.cpp`](src/soft_decision/viterbi/engine.cpp), [`ccsds_rs.cpp`](src/soft_decision/viterbi/ccsds_rs.cpp)):** Narrow-metric (`u8`/`u16`/`s16`) SIMD ACS for `K = 7` and `K = 9`, 2-pass fixed-point early-exit wrap-around Viterbi (WAVA), merge-delta list-CRC / concatenated CCSDS RS rescue, and 2/4-state line-coding MLSE.
    4. **Arbitrary-Generator OSD ([`osd/engine.cpp`](src/soft_decision/osd/engine.cpp)):** Most-reliable independent pivot RREF (`k ≤ 128`) + transposed 4-bit-grouped 64-proposal SIMD LUT scorer with provable unvisited-order cost lower bounds.
    5. **22-Profile LDPC BP + OSD Rescue ([`ldpc/engine.cpp`](src/soft_decision/ldpc/engine.cpp)):** Tournament-minimum scaled min-sum belief propagation (`7/8` damping) + post-BP OSD rescue (including 77-pivot folded-CRC FT8 mode).
    6. **BHF1 HF HARQ ([`vara_hf/engine.cpp`](src/soft_decision/vara_hf/engine.cpp)):** Pilot-median QRN burst blanking, cyclic-lifted multi-redundancy-version LLR combining, and independent-payload authenticated ACK verification.
    7. **Turbo Product Codes ([`tpc/engine.cpp`](src/soft_decision/tpc/engine.cpp)):** `128×128` and `256×256` eBCH row/column damped Pyndiah Chase iteration with arena-rewound Q8 rival bounding inside `1 MiB` scratch.
    8. **QR Model 2 Grids ([`qr_model2/engine.cpp`](src/soft_decision/qr_model2/engine.cpp)):** Version 1–40 module de-masking, format-aware block de-interleaving, and symbol-wide joint multi-block posterior gating.
    9. **Wireless Framing Adapters ([`wireless/engine.cpp`](src/soft_decision/wireless/engine.cpp)):** End-to-end soft decoders for ADS-B Mode S, BLE Coded PHY, EPC Gen2 RFID, P25, M17, and CCSDS frames.

> [!TIP]
> Readers familiar with the architecture above can stop here or jump straight to [`math.md`](math.md), [`code_math.md`](code_math.md), or [`simd_details.md`](simd_details.md); the sections below walk through concrete numerical examples step by step.

---

## Choose your own frame size

With [`libbobcat`](docs/USAGE.md), start with the number of message bits and the number of available wire positions. The encoder has no profile negotiation or implicit packet header. The receiver supplies the same lengths and a verifier.

### A six-bit message in thirteen positions

Encode `n = 13` and `k = 6` with message byte `35` in hex. Its chronological bits are `1 0 1 0 1 1`. The compiled [encoder](src/fec/api.cpp#L1663-L1686) produces **`e5 15`**, whose chronological bits are `1 0 1 0 0 1 1 1 1 0 1 0 1`. The top three bits of the last byte are padding.

The sender builds seven independent binary checks. Row reduction identifies the seven parity positions, and the six nonpivot positions carry the message. The stride is nine modulo thirteen. Reading the low six bits of the first wire byte would therefore give the wrong answer.

For a clean hard slice, [short decoding](src/fec/detail/fec_short32_ml.inl#L1-L17) can test the check equations immediately. Six free bits also permit a complete 64-word search. Larger short codes use a reliable basis and Box-and-Match. The receiver still needs a way to tell the right message from other valid words.

### A punctured 512-bit frame

Take `n = 512` and `k = 384`. Memory 11 leaves 117 spare positions after reserving the tail. The preliminary check count is six. That gives 401 ticks and 290 deletions from a two-leg encoder, inside the middle band of the high-rate CRC rule.

The extra check brings the total to seven. The register now consumes **384 + 7 + 11 = 402** bits. Of the 804 possible outputs, the encoder drops 292. It drops one on each of the first 24 and last 21 ticks, and distributes 247 more over the 357 middle ticks.

The remaining 512 outputs go to positions `317 × j mod 512`. The receiver gathers them in that order. A deleted leg contributes zero evidence. The [wire formulas](docs/math/08-general-bit-fec-and-list-search.md#zero-tail-wire-format) also cover smaller memory, other rates and repeated outputs.

A strong frame can pass a direct check before the graph is needed. On the main list path, [`build_graph_only`](src/fec/detail/fec_fast_u8.inl#L3789-L3876) records alternatives at trellis merges and [`walk_prepared`](src/fec/detail/fec_fast_u8.inl#L3768-L3786) follows affordable paths with the required syndrome. A higher effort ceiling permits more search. The application sees a message only after acceptance.

### A 2,049-bit frame

With `k = 1000`, the three blocks carry 333, 333 and 334 bits. Each sends 683 bits. The outer placement uses stride 1,267 modulo 2,049, after each block's own permutation. The split can fall inside a byte.

The [frame search](src/fec/api.cpp#L931-L1043) stages the best local choices. It can substitute alternate messages from the least certain blocks and retry the whole-frame verifier. No individual piece is published while the rest are undecided.

### Optional Sip40 framing

The [framing helpers](src/fec/api.cpp#L1805-L2003) use two 16-byte keys and a 32-bit frame identifier. For k message bits, pack k − 40 payload bits and clear unused high bits before computing the tag. Append the low 40 bits of the result, least significant bit first, and whiten the complete message. This applies even when the payload ends in the middle of a byte.

For interoperability, the [tag prefix](src/fec/api.cpp#L472-L548) is 20 bytes initialized to zero. All multibyte integers below are little-endian.

| Byte offsets | Value |
| --- | --- |
| 0–3 | ASCII `AG4M` |
| 4–5 | Hex `10 04` |
| 8, 9 | Bits 16–23 of n and k respectively |
| 10–11 | Low 16 bits of n |
| 12, 15 | Low and next byte of k respectively |
| 16–19 | Frame ID |

SipHash-2-4 processes that prefix and the padded payload. [Whitening](src/fec/api.cpp#L403-L470) uses `AG4W`, the low 16 bits each of n and k, the frame ID and a zero-based word counter. Encode counters below 256 in one byte, larger ones in four bytes. XOR each successive eight-byte result into the message and clear the final padding.

The [C99 example](docs/USAGE.md#c99-quick-start) uses a null output pointer to check candidates first. Open the accepted frame again to recover the payload.

## Decoding a standard format

The remaining examples use [`libbobcat_soft_decision`](docs/SOFT_DECISION.md). Here chronological packed bits start at the high end of a byte. Log-likelihoods are in base-two units and soft acceptance is built in.

You send the three bytes `00 18 eb`. The receiver reads `00 00 0b`. Should it change **three** bits or **five**?

**Change five if those five readings were weak and the other three were strong.** Here is a real M17 Golay word where counting errors alone gives the wrong message.

## 1. Which bits would you change?

Encode the 12-bit message `001` in hexadecimal. Bobcat takes it left-aligned in two bytes, `00 10`. The [M17 encoder](src/soft_decision/golay/turyn.cpp) adds 12 check bits.

```text
Sent       00000000 00011000 11101011    00 18 eb
Received   00000000 00000000 00001011    00 00 0b
Difference 00000000 00011000 11100000    00 18 e0
```

The all-zero word is also legal. Only **three** ones separate the received word from zero.

The hard decoder corrects those three bits and returns `00 00`. It has no way to know we sent `00 10`.

Now keep one signed reading per bit. A positive number favors zero, a negative number favors one, and a larger magnitude means stronger evidence. Number the positions from zero, starting at the left.

| Positions | Sent | Readings | Receiver's hard bits |
| --- | --- | --- | --- |
| 11, 12, 16, 17, 18 | `11111` | `+1 +1 +1 +1 +1` | `00000` |
| 20, 22, 23 | `111` | `−64 −64 −64` | `111` |
| Other 16 | All zero | `+64` each | All zero |

To **score** a possible word, add the magnitudes only where it disagrees with the receiver. The lower cost wins.

| Candidate | Which readings must be wrong? | Cost |
| --- | --- | ---: |
| `00 00 00` | Three strong ones | 64 + 64 + 64 = **192** |
| `00 18 eb` | Five weak zeros | 1 + 1 + 1 + 1 + 1 = **5** |

Could a third word do better?

Two distinct extended Golay words differ in at least eight positions. Even if a rival changes all five weak bits, it must change at least three strong bits too. The sent word wins among **all 4,096 messages**.

### Will Bobcat deliver the winner?

**With these 24 readings alone, no.** A decoder can find the nearest word even in pure noise. Bobcat also asks whether the receiver saw enough evidence of a signal.

Use signed 8-bit inputs, the default verification policy with `odds_bits = 6`, and the readings above. In this example the receiver also observed 16 known sync bits, each with a sign-adjusted reading of `+64`.

| Reference observations supplied | Soft result | Output |
| --- | --- | --- |
| None | `BOBCAT_ERR_REJECTED_UNVERIFIED` | Unchanged |
| All 16 | `BOBCAT_OK`, five corrected bits | `00 10` |

The [C++ example](README.md) runs this case. The [C example](docs/USAGE.md) shows how to keep the buffers and inspect a rejection.

In a receiver, measure the sync bits independently. Never fill a missing reference with invented readings.

<details>
<summary>Why do the reported scores say 160 and 6,144?</summary>

An 8-bit reading uses eight units per bit of log-likelihood. Internally Bobcat uses 256.

Multiply each score above by 32 to get `best_metric = 160` and `second_metric = 6144`. The difference is 23⅜ bits of evidence between these two possibilities.

The verifier also counts the other 4,094 words and the no-signal possibility. With the 16 sync readings, `verify.log_post_ratio` is `1430294`. Divide by 65,536 to get a lower bound of about 21.82 bits of log-odds.

</details>

[Confidence](#2-what-does-one-reading-mean) · [Short codes](#3-how-can-bobcat-search-all-the-messages) · [Reed–Solomon](#4-how-do-you-correct-a-whole-byte) · [OSD](#5-which-bits-can-determine-an-entire-word) · [Trellises](#6-what-if-the-encoder-has-memory) · [LDPC and HARQ](#7-can-checks-help-each-other) · [Product codes](#8-why-decode-both-rows-and-columns) · [QR grids](#9-how-does-a-qr-grid-become-bytes)

## 2. What does one reading mean?

A **log-likelihood ratio** (LLR) compares how well a zero and a one explain the same observation. Bobcat uses base two.

An LLR of +3 means the observation is eight times as likely under zero. An LLR of −3 favors one by the same factor. Zero gives neither bit an advantage.

| Evidence | 8-bit input (Q3) | 16-bit input (Q8) |
| --- | ---: | ---: |
| 8 to 1 for zero | +24 | +768 |
| Erasure | 0 | 0 |
| 2 to 1 for one | −8 | −256 |

Independent likelihoods multiply, so their logs add. That is why the opening example can score a word with additions.

Check the sign, scale and bit order at the receiver boundary. A decoder cannot tell that the demodulator marked its least reliable bits as certain.

### What does a check prove?

A **syndrome** records the results of the parity checks. A zero syndrome means the bits fit the code.

A cyclic redundancy check (CRC) can narrow the choices further. As the zero word showed, membership alone cannot identify the message.

Bobcat re-encodes a proposed message and scores it in transmission order. To deliver a soft result, Bobcat requires a clear winner that passes the profile checks and answers two questions about the evidence.

### Could noise explain this?

Under the default model, given the magnitudes, the nonzero noise signs must be independent fair coins. A matching sign can contribute at most one bit against noise.

Choosing among 4,096 equiprobable words costs 12 bits, so 24 Golay signs give at most 12 bits. The default minimum is 20.

### Could another answer explain this?

Bobcat compares the winner against the combined weight of other messages and no signal. A short list must account for possibilities outside it. A loose bound can cost a good frame.

A **look** is another opportunity to accept, such as testing another frame alignment. Four looks add two bits to the noise threshold. Comparing 4,096 messages inside one Golay decision already pays the codebook cost.

See [verification](docs/math/01-verification-and-vtc.md) for the assumptions and [usage](docs/USAGE.md) for the required counts.

## 3. How can Bobcat search all the messages?

For a QR format strip there are only 32 possibilities. Bobcat can encode every five-bit value and score all 15 positions. A QR version strip has 18 positions and 34 legal values, versions 7 through 40.

A QR symbol carries **two copies** of each applicable strip. Suppose the readings for one position are +3 and −1 in the same units.

Choosing zero costs 1. Choosing one costs 3. Adding the readings gives +2, which preserves the difference.

Use `copies = 2` to keep both observations for verification. The two signs tell the noise test something that the sum alone loses. Both copies contribute to a **single header decision**.

<details>
<summary>What if I have several frames from a camera?</summary>

Align the same positions in successive frames. `bobcat_llr_accumulate` adds weighted 8-bit readings into a signed 16-bit array. A nonzero byte in the optional glare mask skips that reading.

`bobcat_llr_finalize_i8` scales the whole array down if its largest magnitude exceeds 127.

This makes one combined observation per position. Saturation, rescaling and correlated glare can change the confidence model. Do not count a combined observation and its source frames as independent evidence.

</details>

### What about the 4,096 Golay words?

Split the word into three particular groups of eight positions. The Turyn construction groups legal words into 512 families.

Within a family each of the three groups can be complemented independently. That gives 512 × 2 × 2 × 2 = 4,096 words.

Suppose a group has total magnitude 20. If one pattern costs 3, its complement costs 17.

Bobcat can choose the cheaper orientation in each group and add the three costs. It reuses group scores across families and still accounts for the other orientations when it verifies the winner.

### What about two million paging messages?

POCSAG has 21 information bits. After reading part of a word, keep track of the parity still owed.

Two prefixes that owe the same parity have the same legal endings. For finding the cheapest word it suffices to keep the cheaper prefix.

The resulting graph is a **trellis**. A second calculation can sum the weights of alternatives that lost the minimum-cost comparison. The [short-code chapter](docs/math/03-short-block-and-osd.md) covers the ten profiles, the optional POCSAG Chase search and the separate sync check.

## 4. How do you correct a whole byte?

A Reed–Solomon (RS) code counts broken **symbols**. In Bobcat's RS-1B codec one symbol is one byte. A byte with all eight bits wrong costs the same hard correction effort as a byte with one bit wrong.

Try RS(5,3) with `polynomial = 0x11d`, `fcr = 0`, `prim = 1` and polynomial basis. These are actual encoder bytes, written in hex.

| Position | 0 | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- | --- |
| Sent | `01` | `02` | `03` | `04` | `04` |
| Received | `01` | `02` | **`07`** | `04` | `04` |
| First check weights | `01` | `01` | `01` | `01` | `01` |
| Second check weights | `10` | `08` | `04` | `02` | `01` |

Both checks give zero on the sent word. On the received word the first check gives the **size** of a single error.

```text
01 ⊕ 02 ⊕ 07 ⊕ 04 ⊕ 04 = 04
```

The second check doubles a byte once for each step to the left. Its result is the same error multiplied by the weight of its position.

```text
10·01 ⊕ 08·02 ⊕ 04·07 ⊕ 02·04 ⊕ 01·04
= 10  ⊕ 10    ⊕ 1c    ⊕ 08    ⊕ 04    = 10
```

Which weight turns `04` into `10`? Two doublings give the weight `04` at position 2. Undo the error with `07 ⊕ 04 = 03`.

<details>
<summary>What if doubling spills out of the byte?</summary>

These bytes are elements of the finite field GF(2⁸). Addition and subtraction both use XOR.

For this field, double by shifting left and XORing with `0x11d` if the high bit spills out. For example, `0x80` doubles to `0x100 ⊕ 0x11d = 0x1d`.

The polynomial, basis and check weights must match the sender. Using the correct message length with the wrong field can change every parity byte. The [RS chapter](docs/math/02-rs1b-and-qr-headers.md) gives the QR, Data Matrix, Cimbar and CCSDS choices.

</details>

### When does it help to mark a byte missing?

An unknown error needs a location and a value. An **erasure** comes with its location.

With 30 parity bytes, RS(155,125) can correct any 15 unknown errors, 30 erasures, or 10 unknown errors plus 10 erasures. In general, 2 × errors outside the erasures + erasures must fit in the parity count for guaranteed recovery.

Suppose there are 16 errors. Marking two actual errors leaves 14 unknown and two erased, exactly 30.

Marking two good bytes leaves all 16 errors and adds two erasures. This is why the receiver needs a useful confidence ranking.

### How does soft RS use the readings?

Bobcat first makes a hard byte from each group of eight signs. In analytic mode the ordinary soft search can finish after one algebraic decode if it can bound the evidence for every rival. Otherwise it tries a fixed set of 64 hypotheses.

- **Generalized minimum distance (GMD)** successively treats the least reliable bytes as erased. A byte's weakest bit determines its rank.
- **Chase** changes selected weak bits before asking the algebraic decoder to correct the rest. Different trials often return the same word. Bobcat scores distinct survivors against the measurements, keeping caller-declared erasures at zero weight.
- **Bit erasures** are a separate option for Cimbar RS(155,125). Glare hiding one bit in each of 40 bytes exceeds the 30-byte erasure budget. Bobcat can instead solve for the 40 bits using 240 binary parity equations.

The bit solver accepts masks with 1–192 unknown bits and requires a consistent, unique solution. It cannot promise to correct errors in the bits you marked known. A solved system still has to pass verification.

## 5. Which bits can determine an entire word?

Suppose the sender takes two bits `x` and `y` and sends `x, y, x ⊕ y, x ⊕ y`. The last two readings may be the strongest. Knowing both still only tells you whether `x` and `y` differ.

**Ordered statistics decoding** (OSD) picks the strongest set of independent positions. These are the pivots. Setting the pivot bits determines every other bit, which gives the decoder a short way to try complete words.

Use readings `+8, +7, −6, −5` in log-likelihood bits. Positions 0 and 1 are independent and strongest. Both say zero.

| Pivots | Complete word | Disagreement cost |
| --- | --- | ---: |
| `00` | `0000` | 6 + 5 = 11 |
| `10` | `1011` | 8 |
| `01` | `0111` | **7** |

Changing either pivot is an order-one search. Could changing both help? It would already cost 8 + 7 = 15 before scoring the last two positions.

We can stop looking for a cheaper word. The [four-bit example](docs/math/03-short-block-and-osd.md) gives the packed generator and the actual decoder result.

On QR version 1 at level H, there are 72 pivots. Order two tries at most 1 + 72 + 72 × 71 / 2 = **2,629** words.

Higher orders can rescue more errors but cost more. Unless the decoder proves that every unvisited word costs more, the best word on the list is only a list winner.

## 6. What if the encoder has memory?

A convolutional encoder combines each new bit with a few recent bits to produce two outputs. With a constraint length of four, the last three bits give eight possible **states**. A **trellis** draws the possible transitions, one column per input bit.

Send one bit followed by three zeros to clear the encoder. For the generator masks `0x03` and `0x0d`, Bobcat gives exactly two possible transmissions.

| Message | First three pairs | Last pair | Packed byte |
| --- | --- | --- | --- |
| `1` | `11 10 01` | `01` | `e5` |
| `0` | `00 00 00` | `00` | `00` |

Take readings `+1 +1 / +1 −1 / +1 +1 / +6 −2` in bits of log-likelihood. The first three pairs cost 2 + 2 + 1 = 5 for the first route and 0 + 1 + 0 = 1 for the second.

The final readings favor `01`. Should we choose the first route just because the last pair fits perfectly?

| Route to the same state | Cost so far | Bits | Added cost | Total |
| --- | ---: | --- | ---: | ---: |
| First | 5 | `01` | 0 | 5 |
| Second | 1 | `00` | 2 | **3** |

**Choose the second route.** Once the two paths reach the same state their possible futures are identical.

The Viterbi algorithm keeps a winning predecessor at each merge. At the end it follows the saved choices backward to read the message. The [trellis chapter](docs/math/04-viterbi-wava-and-mlse.md) gives the exact decoder inputs and verification result.

When the sender skips a coded bit (**puncturing**), either value costs zero at that position. If a CRC rules out the best path, a **list** decoder can use saved differences at merges to find the next cheapest paths.

The M17 link setup frame uses a CRC. Concatenated CCSDS instead passes whole candidate frames through an outer RS decoder.

### What if the start is unknown?

Sending zero bits at the end forces the encoder into a known state but costs airtime. **Tail biting** starts the encoder with the last few data bits already loaded. A legal path must return to the same state it started in.

Bobcat's wrap-around Viterbi algorithm (WAVA) starts every state at cost zero. It uses the costs at the end of a pass to start the next.

Over four logical passes it collects paths that close, re-encodes them and checks for cheaper or tied alternatives. If it cannot verify one, it withholds the frame.

### What if the observations are signal levels?

In FM0 the level changes at every bit boundary. A zero changes it again halfway through.

Starting at level zero, the bits `0, 1` produce the half-level pairs `10, 11`. Misreading the end of the first pair could affect the next decision.

**Maximum-likelihood sequence estimation** (MLSE) scores complete level sequences. FM0 needs the previous level, giving two states. Miller also needs the previous bit, giving four.

Feed Bobcat two readings per bit after timing recovery and, for Miller, subcarrier removal.

[Generator masks, puncturing and line rules](docs/math/04-viterbi-wava-and-mlse.md)

## 7. Can checks help each other?

Suppose three bits must obey `a ⊕ b ⊕ c = 0`. Each bit also belongs to other checks. Their current scores are `+10, −8, +2` in the decoder's working units.

The first two look like `0, 1`. That suggests `c = 1`.

How strongly? If either of the first two bits is wrong, the advice reverses.

**Min-sum** uses the weaker magnitude, 8, then reduces it a little to avoid overconfidence. With a factor of 7/8, the check sends −7 to `c`.

| Bit | Before | Advice from the other two | After |
| --- | ---: | ---: | ---: |
| `a` | +10 | −1 | +9 |
| `b` | −8 | +1 | −7 |
| `c` | +2 | −7 | **−5** |

The next check sees the new sign of `c`. When the first check gets another turn, it subtracts its own old advice before computing new messages. Otherwise it would be counting itself as a witness.

This is **belief propagation** (BP) on a low-density parity-check (LDPC) code. Each check touches few bits, so each update is cheap.

Cycles in the graph let messages return by other routes. More iterations do not guarantee a better answer.

### What if BP gets stuck?

For FT8, Bobcat can use the final totals to pick independent positions for an OSD search. The candidate still has to explain the **original** 174 readings. The decoder's guesses add no new observations.

The 77 user bits determine 14 CRC bits. You can search among 91 pivots and test the CRC, or fold the CRC into the generator and search among 77.

Bobcat's folded mode accepts only its supported Type 1 messages. There is no extra credit for passing a CRC that the generator guaranteed.

### What if the sender can try again?

**Hybrid automatic repeat request** (HARQ) saves the information in a failed transmission. A repeated reading of −7 outweighs the first +2 for a combined score of −5. A *new* parity bit can help even more by adding a check on several uncertain bits.

In Bobcat's BHF1 HF format, take a 48-bit payload. The header and CRC bring it to 128 bits. Start at rate 7/8.

| Transmission | Systematic bits sent | Parity bits sent | Total |
| --- | ---: | ---: | ---: |
| First | All 128 | First 19 | 147 |
| Next redundancy version | First 32 again | 24 new | 56 |
| Next redundancy version | Second 32 again | 85 new | 117 |

Both sides keep the same message, session and sequence. Each round needs its own measured sync evidence.

A successful `bobcat_vara_hf_combine` stores observations. A separate `bobcat_vara_hf_decode` may still decline to deliver anything.

For an acknowledgment, `bobcat_vara_hf_ack` checks the verified decode against a trusted payload supplied independently. Echoing the decoder's own answer would defeat that check.

<details>
<summary>What if a burst of noise hits every tone at once?</summary>

`bobcat_vara_hf_qrn` estimates noise from the median absolute pilot error in each symbol. It limits the influence of large tone samples and blanks the whole symbol when the estimated variance exceeds 20.25 times nominal. The receiver gets zeros for those readings, so they count as erasures.

</details>

The [LDPC and HF chapter](docs/math/05-ldpc-and-harq.md) lists all 22 LDPC profiles, the retransmission rules and the separate ADS-B, BLE and RFID frame checks.

## 8. Why decode both rows and columns?

Take a square of bits. Each row can correct two errors, and so can each column. Flip three adjacent bits in the first row.

```text
             Columns
             0 1 2 3 4
Row 0        × × × · ·
Row 1        · · · · ·
Row 2        · · · · ·
```

The row sees three errors. Each affected column sees only **one**. The column decoders can fix all three.

A solid 3 × 3 patch is harder. No affected row or column starts within its two-error radius.

Bobcat's **turbo product codes** (TPC) use 128 × 128 or 256 × 256 bits. The encoder puts data in the upper left, adds parity on the right of each data row, then adds parity below every column, including the parity columns.

### What does a soft row tell a column?

Suppose the best row found costs 5 and has a zero at position 9. The cheapest rival with a one there costs 17. The **gap of 12** favors zero.

The input at position 9 already contributed +4 to that gap. Subtract it to get +8 from the rest of the row. On the first pass Bobcat sends just a quarter of that, **+2**, to the column.

This damping limits how quickly a bit can gain confidence by hearing its own opinion repeated.

Bobcat searches each line by changing combinations of the three or four weakest bits and correcting up to two more algebraically. It can miss the best line.

After either direction it can propose a complete square. Verification scores the square against the original readings.

<details>
<summary>Can I reproduce the three-error example?</summary>

Use `BOBCAT_TPC_128X128` with default settings. Encode 1,597 bytes starting with `96` in hex and otherwise zero.

XOR the first coded byte with `e0`. The hard decoder reports three corrections and restores the original data.

For the soft call give the first three received bits magnitude 1 and the others 96 as signed 8-bit readings. Use the default policy.

The decoder reports 2 half-iterations, 4,097 trials and a best Q8 cost of 96. That cost is 3 weak disagreements × 32.

</details>

[Component fields, correction equations and soft updates](docs/math/07-tpc-and-qr-model2.md)

## 9. How does a QR grid become bytes?

A camera has located and straightened a 37 × 37 QR symbol. You have one reading per square, called a **module**, in row order. What goes into the RS decoder?

1. **Find the size.** Each QR Model 2 version adds four modules per side. Starting at 21 for version 1, a side of 37 means version 5.
2. **Read the format.** Score both copies to recover the error-correction level and mask. Suppose the level is Q.
3. **Follow the data path.** From the bottom right, read pairs of columns upward, then downward, moving left and skipping reserved modules. Wherever the mask inverts a bit, reverse the sign of the reading.
4. **Separate the blocks.** Discard seven trailing remainder bits to get the 134 interleaved codewords. Keep the eight readings for each byte together.

For version 5-Q there are four RS blocks. Two carry 15 data bytes and two carry 16. All four have 18 parity bytes.

| Interleaved byte indices, starting at zero | Contents |
| --- | --- |
| 0–3 | First data byte of A, B, C, D |
| 4–59 | Second through fifteenth data bytes, four at a time |
| 60–61 | Sixteenth data byte of C and D |
| 62–133 | Eighteen rounds of four parity bytes |

Decode each block at its real length. Concatenate A, B, C and D without parity to recover **62 data bytes**.

These include the QR segment headers and padding. The caller interprets them as text or binary segments.

**A single rejected block withholds all 62 bytes.** Even when every block passes individually, the bound on the chance of *any* error must pass for the symbol as a whole.

If you already have unmasked, interleaved readings, skip the grid and supply 134 × 8 = 1,072 LLRs with a known format. The [QR chapter](docs/math/07-tpc-and-qr-model2.md#7-when-do-the-bytes-become-visible) follows this symbol through three bad modules and explains why Bobcat reports two corrections.

---

[Companion API](docs/SOFT_DECISION.md) · [See how SIMD speeds this up](simd_details.md) · [Check the equations](math.md) · [Back to Bobcat](README.md)
