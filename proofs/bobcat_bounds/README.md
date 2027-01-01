# Bobcat 2.0.0 proofs in Lean 4

The [M17 example](../../codec_details.md) starts with `001 → 00 18 eb`. That exact encoding appears in [statement 19](Challenge.lean#L267). [The proof](BobcatBounds/Golay.lean) also covers the other 4,095 messages.

Statement 23 explains why the 512 Turyn comparisons find the cheapest word. Whether a receiver should deliver it is a separate question.

This directory contains **95 public theorems in eleven proof modules**. The 95 declarations in [Solution.lean](Solution.lean) bind the bit-FEC and companion claims to proofs without proof holes. They cover the models and premises in [Challenge.lean](Challenge.lean). They do not certify the compiled binaries, the general bit search or a particular radio channel.

Lean checks those propositions. Use the [proof map](../../docs/math/06-formal-proofs-map.md) to see which parts of the C++ implementation require separate tests.

## How do I check the proofs?

Run these commands from `proofs/bobcat_bounds/`. The [toolchain file](lean-toolchain) selects the exact Lean compiler. The project uses the Lean distribution with no external packages.

```sh
lake build --fail-level=warning -KleanArgs=-DwarningAsError=true
lake env lean AxiomAudit.lean
lake env lean Solution.lean
lake env leanchecker BobcatBounds
lake env leanchecker Solution
lake env leanchecker AxiomAudit
```

[Lake](lakefile.toml) builds the proof library, the statements, the solution bindings and the audit by default. The last three commands replay compiled declarations.

## How do I read a theorem?

[Challenge.lean](Challenge.lean) defines the propositions. [Solution.lean](Solution.lean) supplies one direct binding per proposition. In the tables below **the number opens the statement and the name opens the proof**.

For instance, `Challenge.stmt_17_rs_decode_radius` has hypotheses about the field, code parameters and error positions. `Solution.sol_17_rs_decode_radius` uses `BobcatBounds.rs_decode_radius` directly. Read the hypotheses before applying the conclusion to a frame.

<details>
<summary>What does the build audit check?</summary>

[AxiomAudit.lean](AxiomAudit.lean) restricts the statement module's imports to `Init`, [definitions](BobcatBounds/Defs.lean) and [fixtures](BobcatBounds/Fixtures.lean). It checks the number and uniqueness of the entries, the theorem declaration kind, definitional equality of the types and a direct proof binding, allowing an argument-by-argument expansion.

The audit permits only `propext`, `Quot.sound` and `Classical.choice` as transitive foundations. It scans project declarations for custom axioms, opaque or unsafe declarations, proof holes, compiler-trust shortcuts and trivial `True` theorems.

Two auxiliary results receive their own checks, `BobcatBounds.validQ16RatLogAddScale_canonical` and `BobcatBounds.dual_check_reweighting_lb`. Neither adds to the count of 95.

The audit also requires **61 concrete witnesses**, for 09, 17, 24, 30, 31, 33–44, 46, 48, 50–52, 54–56 and 60–95. It checks that each witness shares domain definitions with its statement and actually invokes its proof. It rejects uninstantiated implications and several trivial conclusions.

A witness exercises an instance of the premises.

[comparator.json](comparator.json) lists the public names. [formalization.yaml](formalization.yaml) describes the corresponding obligations.

</details>

## Which statements cover my codec?

### How do byte fields agree?

| ID | [GF8](BobcatBounds/GF8.lean) theorem | Result |
| ---: | --- | --- |
| [01](Challenge.lean#L18) | [`BobcatBounds.gf8_moduli_irreducible`](BobcatBounds/GF8.lean#L848) | The four degree-eight field polynomials are irreducible. |
| [02](Challenge.lean#L23) | [`BobcatBounds.gf8_mul_inverse`](BobcatBounds/GF8.lean#L705) | Byte arithmetic satisfies the ring laws. For nonzero x, x²⁵⁴ is its inverse. |
| [03](Challenge.lean#L32) | [`BobcatBounds.gfni_affine_rows`](BobcatBounds/GF8.lean#L274) | The eight parity rows implement the zero-offset affine instruction and preserve XOR. |
| [04](Challenge.lean#L39) | [`BobcatBounds.gf8_forward_maps`](BobcatBounds/GF8.lean#L909) | The forward maps preserve arithmetic in the `0x11b` field. |
| [05](Challenge.lean#L54) | [`BobcatBounds.gf8_inverse_maps`](BobcatBounds/GF8.lean#L963) | The forward and inverse maps cancel in both directions. |
| [06](Challenge.lean#L60) | [`BobcatBounds.ccsds_trace_dual`](BobcatBounds/GF8.lean#L1192) | Trace coordinates agree with the CCSDS dual conversion and invert it. |
| [07](Challenge.lean#L69) | [`BobcatBounds.ccsds_dual_gfni`](BobcatBounds/GF8.lean#L1229) | Direct dual maps agree with conversion through polynomial basis. |
| [08](Challenge.lean#L78) | [`BobcatBounds.gf8_transport_groupoid`](BobcatBounds/GF8.lean#L1295) | Conversions compose. Step 11 in `0x187` maps to step 146 in `0x11d`. |

### What can Reed–Solomon recover?

| ID | [CyclicRS](BobcatBounds/CyclicRS.lean) theorem | Result |
| ---: | --- | --- |
| [09](Challenge.lean#L93) | [`BobcatBounds.rs_roots_distinct`](BobcatBounds/CyclicRS.lean#L223) | Valid RS parameters give distinct nonzero roots and distinct nonzero locators. |
| [10](Challenge.lean#L102) | [`BobcatBounds.rs_systematic_shortening`](BobcatBounds/CyclicRS.lean#L618) | Systematic encoding gives zero syndromes and commutes with leading-zero shortening. |
| [11](Challenge.lean#L115) | [`BobcatBounds.rs_modified_syndromes`](BobcatBounds/CyclicRS.lean#L1015) | Modified syndromes cancel the declared erasures. |
| [12](Challenge.lean#L131) | [`BobcatBounds.bm_prefix_minimal`](BobcatBounds/CyclicRS.lean#L2270) | Berlekamp–Massey gives a shortest recurrence at each prefix. |
| [13](Challenge.lean#L141) | [`BobcatBounds.ribm_scaled_equivalence`](BobcatBounds/CyclicRS.lean#L2496) | Inversion-free updates preserve a common nonzero scale, including the bounded 49-byte layout. |
| [14](Challenge.lean#L176) | [`BobcatBounds.bm_locator_exact`](BobcatBounds/CyclicRS.lean#L3022) | Within the mixed radius the recurrence recovers the unknown-error locator. |
| [15](Challenge.lean#L197) | [`BobcatBounds.chien_simple_roots`](BobcatBounds/CyclicRS.lean#L1349) | Reciprocal locator roots are simple and identify the selected positions. |
| [16](Challenge.lean#L210) | [`BobcatBounds.forney_magnitude_exact`](BobcatBounds/CyclicRS.lean#L1611) | Forney evaluation gives each error magnitude, including zero at a clean erasure. |
| [17](Challenge.lean#L230) | [`BobcatBounds.rs_decode_radius`](BobcatBounds/CyclicRS.lean#L3690) | Mixed recovery is unique when twice the unknown errors plus erasures fits the parity count. |
| [18](Challenge.lean#L249) | [`BobcatBounds.rs_decode_transport`](BobcatBounds/CyclicRS.lean#L4212) | Encoding and hard decoding commute with the specified `0x187` to `0x11d` transport. |

### Why does the Golay search find a minimum?

| ID | [Golay](BobcatBounds/Golay.lean) theorem | Result |
| ---: | --- | --- |
| [19](Challenge.lean#L267) | [`BobcatBounds.golay_systematic_bijection`](BobcatBounds/Golay.lean#L187) | The systematic M17 map is linear and injective and matches the specified vectors. |
| [20](Challenge.lean#L276) | [`BobcatBounds.golay_spectrum_distance`](BobcatBounds/Golay.lean#L574) | The weight distribution is 1, 759, 2,576, 759, 1 at weights 0, 8, 12, 16, 24. |
| [21](Challenge.lean#L282) | [`BobcatBounds.golay_doubly_even_self_dual`](BobcatBounds/Golay.lean#L697) | Weights are divisible by four and the code equals its dual. |
| [22](Challenge.lean#L286) | [`BobcatBounds.turyn_partition_bijective`](BobcatBounds/Golay.lean#L909) | The three Turyn indices parameterize the code and split into triples and complements. |
| [23](Challenge.lean#L304) | [`BobcatBounds.turyn_ml_optimal`](BobcatBounds/Golay.lean#L1392) | Maximum absolute correlation gives the minimum disagreement and characterizes ties. |
| [24](Challenge.lean#L322) | [`BobcatBounds.golay_bdd_exact`](BobcatBounds/Golay.lean#L1574) | An error of weight at most three is unique among such errors with its syndrome. |

### How ambiguous is Mode S?

| ID | [ADSB](BobcatBounds/ADSB.lean) theorem | Result |
| ---: | --- | --- |
| [25](Challenge.lean#L333) | [`BobcatBounds.mode_s_even_weight`](BobcatBounds/ADSB.lean#L867) | Every zero-syndrome Mode S word has even weight. |
| [26](Challenge.lean#L339) | [`BobcatBounds.mode_s_pair_injective`](BobcatBounds/ADSB.lean#L931) | One- and two-position errors have distinct nonzero syndromes. |
| [27](Challenge.lean#L348) | [`BobcatBounds.mode_s_no_weight_one_to_five`](BobcatBounds/ADSB.lean#L966) | No nonzero Mode S word has weight below six. |
| [28](Challenge.lean#L354) | [`BobcatBounds.mode_s_weight_six`](BobcatBounds/ADSB.lean#L1194) | Positions 0, 1, 34, 57, 81 and 107 give a weight-six witness. |
| [29](Challenge.lean#L360) | [`BobcatBounds.mode_s_dmin_six`](BobcatBounds/ADSB.lean#L2329) | Distance is six. There are 224 weight-six words and 2,240 colliding pairs of triples. |
| [30](Challenge.lean#L403) | [`BobcatBounds.mode_s_three_error_ambiguity`](BobcatBounds/ADSB.lean#L2403) | One hard word can lie three errors from two legal words. |

### When is the evidence sufficient?

| ID | [Verify](BobcatBounds/Verify.lean) theorem | Result |
| ---: | --- | --- |
| [31](Challenge.lean#L419) | [`BobcatBounds.llr_clamp_safe`](BobcatBounds/Verify.lean#L206) | Scaling, rounding, clamping and bounded accumulation fit the modeled integer ranges. |
| [32](Challenge.lean#L440) | [`BobcatBounds.logadd_table_encloses`](BobcatBounds/Verify.lean#L1694) | The 8,193 table entries enclose log addition. The large-gap tail is bounded separately. |
| [33](Challenge.lean#L457) | [`BobcatBounds.lse_fold_sound`](BobcatBounds/Verify.lean#L3504) | Directed log-add folds enclose the corresponding rational sums. |
| [34](Challenge.lean#L479) | [`BobcatBounds.posterior_odds_monotone`](BobcatBounds/Verify.lean#L300) | Increasing winner mass or decreasing rival mass improves the posterior bound. |
| [35](Challenge.lean#L487) | [`BobcatBounds.posterior_tail_conservative`](BobcatBounds/Verify.lean#L3727) | Upper bounds on listed, omitted and null mass give conservative odds. |
| [36](Challenge.lean#L522) | [`BobcatBounds.forney_erasure_optimal`](BobcatBounds/Verify.lean#L333) | The odds threshold minimizes the specified decision and erasure loss. |
| [37](Challenge.lean#L535) | [`BobcatBounds.np_likelihood_optimal`](BobcatBounds/Verify.lean#L3821) | The finite likelihood-ratio test maximizes power at the stated false-alarm constraint. |
| [38](Challenge.lean#L544) | [`BobcatBounds.sign_mixture_null_mean`](BobcatBounds/Verify.lean#L4037) | The likelihood mixture has null expectation at most one under the sign assumptions. |
| [39](Challenge.lean#L561) | [`BobcatBounds.np_pfa_bound_log2`](BobcatBounds/Verify.lean#L410) | A union bound covers all budgeted looks without independence between looks. |
| [40](Challenge.lean#L574) | [`BobcatBounds.joint_check_no_double_credit`](BobcatBounds/Verify.lean#L4140) | Conditioning on the same deterministic check twice adds no information. |
| [41](Challenge.lean#L596) | [`BobcatBounds.decision_cell_posterior`](BobcatBounds/Verify.lean#L1078) | Cell counts and prior bounds imply posterior bounds, including fractional log priors. |
| [42](Challenge.lean#L638) | [`BobcatBounds.verified_commit_required`](BobcatBounds/Verify.lean#L1153) | Successful modeled soft commits require an accepted, matching ticket. |

### How do the pivots constrain the search?

| ID | [OSD](BobcatBounds/OSD.lean) theorem | Result |
| ---: | --- | --- |
| [43](Challenge.lean#L665) | [`BobcatBounds.mrip_transform_invertible`](BobcatBounds/OSD.lean#L1167) | Elimination gives identity on the chosen pivots and preserves the code. |
| [44](Challenge.lean#L683) | [`BobcatBounds.mrip_weight_maximal`](BobcatBounds/OSD.lean#L1492) | Greedy independent columns maximize total reliability. |
| [45](Challenge.lean#L696) | [`BobcatBounds.osd_shell_complete`](BobcatBounds/OSD.lean#L1816) | Fixed-weight pivot shells enumerate each subset once with incremental updates. |
| [46](Challenge.lean#L708) | [`BobcatBounds.osd_ml_stop_sufficient`](BobcatBounds/OSD.lean#L1941) | A pivot-cost lower bound certifies optimality. Strict separation certifies uniqueness. |
| [47](Challenge.lean#L733) | [`BobcatBounds.ebch128_distance_22`](BobcatBounds/OSD.lean#L3016) | The 64-information-bit extended BCH code has distance 22, with a witness. |
| [48](Challenge.lean#L748) | [`BobcatBounds.restricted_erasure_exact`](BobcatBounds/OSD.lean#L3262) | Independent erased columns give uniqueness. Every Mode S window up to 24 positions is independent. |
| [65](Challenge.lean#L1654) | [`BobcatBounds.osd_byte_dp_tail_conservative`](BobcatBounds/OSD.lean#L4266) | The capped log-domain byte bound conservatively accounts for unvisited RS proposals. |

### Which trellis paths survive?

| ID | [Trellis](BobcatBounds/Trellis.lean) theorem | Result |
| ---: | --- | --- |
| [49](Challenge.lean#L773) | [`BobcatBounds.syndrome_cut_ml`](BobcatBounds/Trellis.lean#L1312) | Syndrome cuts preserve legal paths and minima, with exact branch counts for POCSAG32 and BT15. |
| [50](Challenge.lean#L798) | [`BobcatBounds.viterbi_list_partition`](BobcatBounds/Trellis.lean#L1946) | Last deviations partition alternatives and bounded frontier operations preserve order. |
| [51](Challenge.lean#L849) | [`BobcatBounds.wava_trace_closed`](BobcatBounds/Trellis.lean#L2561) | Closed survivors re-encode circularly. Under the shift condition two passes suffice. |
| [52](Challenge.lean#L916) | [`BobcatBounds.wava_fixed_point_sound`](BobcatBounds/Trellis.lean#L4005) | A post-pass competitor can disprove optimality or witness an equal-cost tie. |
| [53](Challenge.lean#L1068) | [`BobcatBounds.line_trellis_ml`](BobcatBounds/Trellis.lean#L4889) | The FM0 and Miller state recurrences find a minimum-cost level sequence. |
| [66](Challenge.lean#L1735) | [`BobcatBounds.wava_second_path_gap_ml`](BobcatBounds/Trellis.lean#L5835) | A second-path gap can certify a unique globally best circular word. |

### What survives a sweep or a repeat?

| ID | [HF](BobcatBounds/HF.lean) theorem | Result |
| ---: | --- | --- |
| [54](Challenge.lean#L1107) | [`BobcatBounds.ldpc_systematic_kernel`](BobcatBounds/HF.lean#L673) | A systematic generator spans the kernel under the matrix premises, with a TC128 instance. |
| [55](Challenge.lean#L1155) | [`BobcatBounds.minsum_layer_bounded`](BobcatBounds/HF.lean#L1482) | Layered updates use the other minima and keep messages and totals bounded. |
| [56](Challenge.lean#L1247) | [`BobcatBounds.qrn_bounded_odd_monotone`](BobcatBounds/HF.lean#L1804) | The pilot-based tone transform is odd, monotone and bounded, with exact blanking. |
| [57](Challenge.lean#L1258) | [`BobcatBounds.qc_systematic_unique`](BobcatBounds/HF.lean#L1953) | The parity recurrence gives the unique solution for a positive lift. |
| [58](Challenge.lean#L1268) | [`BobcatBounds.qc_lifts_no_four_cycles`](BobcatBounds/HF.lean#L2686) | All five lifts exclude four-cycles. The first serialized parity block gives a distance bound of four. |
| [59](Challenge.lean#L1290) | [`BobcatBounds.ir_prefix_nested`](BobcatBounds/HF.lean#L2978) | Successive parity slices cover nested prefixes and the systematic quarters partition the input. |
| [60](Challenge.lean#L1322) | [`BobcatBounds.harq_merge_likelihood`](BobcatBounds/HF.lean#L3306) | Reachable state preserves visit counts, signed sums and exact disagreement. |
| [61](Challenge.lean#L1344) | [`BobcatBounds.harq_replay_no_change`](BobcatBounds/HF.lean#L3569) | Failed combinations preserve state, including duplicate and out-of-order rounds. |

### What can reach caller memory?

| ID | [Commit](BobcatBounds/Commit.lean) theorem | Result |
| ---: | --- | --- |
| [62](Challenge.lean#L1400) | [`BobcatBounds.failure_no_store`](BobcatBounds/Commit.lean#L621) | Failure leaves modeled protected outputs unchanged. |
| [63](Challenge.lean#L1436) | [`BobcatBounds.batch_commit_atomic`](BobcatBounds/Commit.lean#L757) | The staged RS batch refines an all-or-nothing commit. |
| [64](Challenge.lean#L1598) | [`BobcatBounds.ack_reference_sound`](BobcatBounds/Commit.lean#L1251) | An emitted ACK requires a verified payload equal to the trusted reference. |

### What follows from the block geometry?

| ID | [TPC](BobcatBounds/TPC.lean) theorem | Result |
| ---: | --- | --- |
| [67](Challenge.lean#L1840) | [`BobcatBounds.ebch_t2_quadratic_locator_iff`](BobcatBounds/TPC.lean#L862) | Generator roots, trace tests and the quadratic locator characterize two-error solutions. |
| [68](Challenge.lean#L1901) | [`BobcatBounds.tpc_product_distance_36`](BobcatBounds/TPC.lean#L1599) | Line distance at least six yields product distance at least 36. |
| [69](Challenge.lean#L1941) | [`BobcatBounds.tpc_gray_syndrome_extrinsic_sound`](BobcatBounds/TPC.lean#L1922) | The 16-state Gray walk reproduces syndromes and the modeled feedback stays bounded. |
| [70](Challenge.lean#L1970) | [`BobcatBounds.tpc_dual_tail_vtc_sound`](BobcatBounds/TPC.lean#L2091) | Distance shells bound competing mass under the stated enclosure and decision premises. |
| [71](Challenge.lean#L2044) | [`BobcatBounds.qr_model2_deinterleave_bijection_atomic`](BobcatBounds/TPC.lean#L2353) | The two-group byte interleave is invertible and the modeled block commit is atomic. |

### Which unified codec properties are checked?

The [definitions](BobcatBounds/Defs.lean#L3224) model seven wire regions and the workspace query. Statement 72 compares two Lean definitions. For nonboundary shapes at `641 ≤ n ≤ 2048` with `k ≤ 256`, both definitions use region 5. The [C++ extended trellis](../../src/fec/internal.hpp) additionally requires `3k ≤ n`. For example, `(700, 250)` belongs to Lean region 5 but uses a block graph. Implementation tests cover the compiled selector and memory accesses. The cyclic argument requires a power-of-two lift. The fixed-point results use the scalar Z64 tables. The tag and stream are functions with fixed keys and headers. The last statement assumes a per-candidate probability bound.

| ID | [Unified](BobcatBounds/Unified.lean) theorem | Result |
| ---: | --- | --- |
| [72](Challenge.lean#L2093) | [`BobcatBounds.dispatch_iff`](BobcatBounds/Unified.lean#L18) | `wireRegion` and `wireFamily` agree on every valid shape in the Lean model. |
| [73](Challenge.lean#L2097) | [`BobcatBounds.index_bounded`](BobcatBounds/Unified.lean#L26) | Every valid shape has a rank below 2,147,516,416. |
| [74](Challenge.lean#L2100) | [`BobcatBounds.index_unique`](BobcatBounds/Unified.lean#L36) | Equal ranks identify the same block length and payload length. |
| [75](Challenge.lean#L2104) | [`BobcatBounds.index_onto`](BobcatBounds/Unified.lean#L56) | Every rank in the range represents a valid shape. |
| [76](Challenge.lean#L2108) | [`BobcatBounds.scratch_low`](BobcatBounds/Unified.lean#L76) | The low-memory scratch query returns a positive size at most 32 KiB. |
| [77](Challenge.lean#L2112) | [`BobcatBounds.scratch_cap`](BobcatBounds/Unified.lean#L82) | All four effort levels fit the 512 KiB scratch limit. |
| [78](Challenge.lean#L2116) | [`BobcatBounds.square_taps`](BobcatBounds/Unified.lean#L106) | Two applications of the same cyclic filter double its tap stride. |
| [79](Challenge.lean#L2120) | [`BobcatBounds.odd_period`](BobcatBounds/Unified.lean#L124) | An odd number of full-period shifts leaves the input unchanged. |
| [80](Challenge.lean#L2124) | [`BobcatBounds.odd_inverse`](BobcatBounds/Unified.lean#L138) | Repeated squaring gives an inverse on words with power-of-two period. |
| [81](Challenge.lean#L2128) | [`BobcatBounds.odd_injective`](BobcatBounds/Unified.lean#L151) | An odd filter on the modeled cyclic words has no collisions. |
| [82](Challenge.lean#L2132) | [`BobcatBounds.systematic_qc`](BobcatBounds/Unified.lean#L179) | Systematic encoding preserves the message and solves the periodic parity equation. |
| [83](Challenge.lean#L2138) | [`BobcatBounds.phi_antitone`](BobcatBounds/Unified.lean#L202) | Forward costs cannot rise as the input grows. |
| [84](Challenge.lean#L2141) | [`BobcatBounds.phi_range`](BobcatBounds/Unified.lean#L206) | The clamped forward table gives costs from zero through 2,048. |
| [85](Challenge.lean#L2144) | [`BobcatBounds.bin_order`](BobcatBounds/Unified.lean#L210) | The inverse index grows monotonically and stays below 64. |
| [86](Challenge.lean#L2147) | [`BobcatBounds.ceiling_antitone`](BobcatBounds/Unified.lean#L215) | The inverse table ceiling never rises. |
| [87](Challenge.lean#L2150) | [`BobcatBounds.inverse_order`](BobcatBounds/Unified.lean#L220) | Within one bin the cutoff correction cannot increase the output. |
| [88](Challenge.lean#L2154) | [`BobcatBounds.inverse_antitone`](BobcatBounds/Unified.lean#L235) | Across all reachable bins inverse costs cannot rise. |
| [89](Challenge.lean#L2157) | [`BobcatBounds.inverse_safe`](BobcatBounds/Unified.lean#L249) | Inverse costs stay between zero and 63 on the decoder domain. |
| [90](Challenge.lean#L2161) | [`BobcatBounds.six_costs_safe`](BobcatBounds/Unified.lean#L259) | Six forward costs and their extrinsic difference fit signed 16-bit and 32-bit arithmetic. |
| [91](Challenge.lean#L2166) | [`BobcatBounds.counter_segments`](BobcatBounds/Unified.lean#L274) | The short and extended counter suffixes decode through word 1,023. |
| [92](Challenge.lean#L2171) | [`BobcatBounds.counter_unique`](BobcatBounds/Unified.lean#L281) | Distinct bit positions have distinct counter and bit-offset pairs. |
| [93](Challenge.lean#L2175) | [`BobcatBounds.whitening_inverse`](BobcatBounds/Unified.lean#L289) | Applying the same whitening stream twice restores the input. |
| [94](Challenge.lean#L2178) | [`BobcatBounds.keyed_roundtrip`](BobcatBounds/Unified.lean#L293) | Opening a sealed payload returns it under the same tag and stream functions. |
| [95](Challenge.lean#L2182) | [`BobcatBounds.sip_union`](BobcatBounds/Unified.lean#L309) | Per-candidate event bounds imply a union bound without an independence assumption. |

[Reader’s guide](../../math.md) · [Equations](../../math_details.md) · [Bobcat](../../README.md)
