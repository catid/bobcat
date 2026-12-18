# ARM64 kernel implementation notes

The [mathematical specification](math_details.md) defines the wire formats and acceptance rules. These implementation details explain how the ARMv8.0-A kernels preserve them. The public API, scratch sizes and 64-byte alignment contract stay the same.

## Dispatch and arithmetic

On Apple ARM64, `Auto` selects `NEON`. The library sets a generic CPU before applying the per-object architecture flags because Darwin Clang can otherwise retain instructions from its default Apple CPU. Core and Scalar use general registers. Each SIMD module owns a separate translation unit. A NEON entry can still use scalar code for tails or irregular work such as a non-dyadic division.

- **LLR ingest.** At unit Q16 scale, multiplication and rounding return the input magnitude exactly. The [NEON normalizer](src/verify/kernels/neon_v80.inl) clamps the reserved minimum before widening Q3 samples and shifting by five. A minimum reduction detects clamping in any lane. The scalar tail can also set the flag.
- **Reed–Solomon.** The [RS kernel](src/rs1b/rs1b_kernels_neon_v80.cpp) forms sixteen independent polynomial byte products using the two halves of the input vectors. Unzipping separates the low and high bytes of each product. In the internal field modulo `0x11B`, $`x^8 = x^4+x^3+x+1`$. The low byte is XORed with the high byte multiplied by `0x1B` using the existing two nibble tables. This uses the byte form of polynomial multiply in base AdvSIMD. The wire basis conversions are unchanged.
- **Convolutional codes.** The [Viterbi kernel](src/viterbi/viterbi_kernels_neon_v80.cpp) deinterleaves four pairs of signed LLRs and widens before negation. For each pair $`a,b`$, let $`z=\max(-a,0)+\max(-b,0)`$. The four costs in wire order are $`z,z+b,z+a,z+a+b`$. Interleaved stores preserve that order.
- **Layered min-sum.** The [LDPC sweep](src/ldpc/ldpc_kernels_neon_v80.cpp) gathers six or seven edges into eight lanes. Unused lanes have positive sign and maximum unsigned magnitude. For each destination, the minimum over the other lanes is the minimum of its partner, the opposite pair and the opposite half. Equal minima therefore survive exclusion of one contributor. All reads precede updates to the row, and the next row sees the updated totals.

## QRN scaling

For nine pilots, the [variance estimator](src/vara_hf/engine.cpp) sorts three triples of absolute residuals. Sorting each of the three columns would leave only three possible middle elements, the largest low, the middle median and the smallest high. Their median gives the fifth order statistic. The estimator keeps its original integer rounding and blanking rules.

If the scale factor is at least one, every magnitude above 4096 saturates before the winsorization limit matters. The NEON kernel also checks whether the smallest magnitude times 512 is at least the variance in Q24 units. This is sufficient for saturation because the numerator multiplier 1549082005 exceeds the product of 512, 512 and 4096. The shortcut requires the same inequality at the clipping limit and a whole number of vectors. All other blocks use the ordinary rounding path.

## VARA HF control

The [NEON butterfly](src/vara_hf/vara_kernels_neon_v80.cpp) processes eight predecessor pairs together. Two compile-time checks establish the complementary branch permutations. A strict comparison selects the upper predecessor only when its metric is smaller. The packed mask selects both the origin byte and the high bit of the predecessor byte.

The [control decoder](src/vara_hf/engine.cpp) saves the 256 input metrics of pass two in scratch shared with the mutually exclusive eBCH decoder. If every pass-two output differs from its input by the same constant, adding that constant translates both incoming costs at each butterfly equally. Induction over the 64 steps preserves every comparison, including ties. Each pass starts with the same origin labels, so passes three and four have the same predecessor and origin arrays. Four passes cost at most $`512 \cdot 32767`$ per path, within signed 32-bit range.

The decoder reuses those arrays only after checking all 256 differences. It still traces each of the four passes, counts repeated trials, removes duplicate proposals, re-encodes and scores the complete legal set, and calls `bobcat_verify` before committing. A single differing offset requires fresh transitions on the remaining passes.
