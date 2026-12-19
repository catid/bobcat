# ARMv8.0-A implementation notes

These transformations use the existing NEON kernel tables. Context dispatch, wire order, the caller's scratch size and the final verification transaction are unchanged.

Apple Clang receives `-mcpu=generic` before the per-object architecture flags. This keeps features of the build machine out of both general-register code and the isolated ARMv8.0-A NEON objects. On supported ARM64 machines, `Auto` selects the NEON table. Individual entry points may still use scalar tails.

## Reed–Solomon

In the internal field with modulus `0x11b`, the residue of the eighth power of the indeterminate is `0x1b`. Two widening polynomial **byte** multiplies produce sixteen unreduced products. Unzip their low and high bytes and XOR the low bytes with the high bytes multiplied by `0x1b` using two nibble tables. These byte instructions are part of baseline ASIMD. No 64-bit polynomial multiply or cryptographic extension is required.

Reduction is linear over the binary field. For up to 32 roots the single-word syndrome loop advances four symbols at once. At root `a`, combine the products of the accumulator and three incoming bytes with `a^4`, `a^3`, `a^2` and `a`, reduce once, then XOR the fourth byte. The tail advances one byte at a time. The inversionless locator update also combines its two products before reduction. Batch lanes still hold separate codewords. Only active lanes participate in correction.

## Verification, short codes and OSD

At unit Q16 gain, signed minima clip to `-127` or `-32767`. Byte inputs widen and shift left five bits. The minimum of the original lanes detects the reserved value in any vector. The scalar tail can also set the diagnostic bit. Other gains retain the fixed-point rounding path.

The Turyn scan takes the maximum of two independent streams of packed keys. The index inside each key still resolves ties. OSD accumulates widened cost bytes directly to limit live vector temporaries.

## Layered LDPC

For checks of degree four through eight, the minimum excluding a lane is the minimum of its sibling, the opposite pair and the opposite half. This partition handles repeated minima. Inactive lanes contribute a neutral sign and the largest unsigned magnitude. Only live edges are read and written. Each sign mask is zero or minus one. The low bit of their sum gives the row parity. XOR with the current sign gives the outgoing sign. Normalization and updates retain the scalar check order.

During rescue, a 32-byte table represents a 256-bit generator row. Sixteen nonpivot indices select bytes and bit positions. Disjoint weights within each group of eight let pairwise sums reconstruct two packed bytes. Any incomplete group uses individual bit extraction.

## QRN pilot median

For nine pilots, sort three triples of widened magnitudes. Sort their minima, middles and maxima separately. The fifth order statistic is the median of the largest minimum, the median middle and the smallest maximum. Comparing against any threshold commutes with each min and max, so checking all 512 binary patterns covers arbitrary ties. Other pilot counts retain the lower median by insertion sort. When needed, integer square root starts at the highest power of four no larger than the variance.

For positive Q24 variance $`v`$, the magnitude multiplier is $`1549082005/(512v)`$. If it is at least one, every magnitude above 4096 saturates even with the minimum clipping limit of 4096, so the square root can be skipped. In `src/vara_hf/vara_kernels_neon_v80.cpp` the NEON path checks groups of four eight-lane vectors, then a final group of up to three vectors. Let $`m`$ be the smallest unsigned magnitude within a group, counting the signed minimum as 32768. When $`v \le 512m`$ and $`v \le 512 \cdot 4096`$, every clipped magnitude also meets the first inequality. Since $`1549082005 \gt 512^2 \cdot 4096`$, every output is exactly 4096 with the input sign. Blanked symbols stay zero. At the first group that fails the test, the original rounding path handles that group and the remaining tones. Symbols with partial vectors retain their original tail rules.

## Viterbi branch costs

For unpunctured pairs $`a,b`$, `src/viterbi/viterbi_kernels_neon_v80.cpp` deinterleaves four pairs and widens each signed input before negation. With $`z=\max(-a,0)+\max(-b,0)`$, selecting a one adds the corresponding signed input. Interleaved stores produce $`z,z+b,z+a,z+a+b`$ for each pair in wire order. The scalar loop handles the remaining pairs.

## VARA control WAVA

The four passes use the same nonnegative branch costs. On NEON, when all input magnitudes have a common divisor greater than one, dividing by it preserves every comparison, including ties. Final scoring uses the original Q8 observations.

Let `B` be the maximum branch cost after this scaling. From the cheapest state eight steps earlier, any of the 256 states is reachable in eight steps. Thus the spread after step eight is at most `8B`. Subtracting a common minimum leaves all survivor choices unchanged.

- Byte metrics require `24B <= 255` and an initial peak plus `16B` of at most 255. After the first sixteen steps each sixteen-step interval starts with spread at most `8B`.
- Halfword metrics require `12B <= 65535`. Subtract the incoming minimum first. The incoming spread plus `8B` must fit before the eight-step argument applies. Subsequent four-step intervals need at most `8B + 4B`.
- Both paths require nonnegative inputs and an incoming spread of at most `8B`. Otherwise the pass retains 32-bit metrics.

The last step skips subtraction so both scratch buffers have the same accumulated offset. Expand from the end of each buffer and add that offset back. Strict comparisons select the lower predecessor on ties. Origins and complete predecessor bytes are retained for every pass.

The 32-bit fallback handles eight predecessor pairs together. The branch labels at indices differing by bit one or bit two are complementary, as checked at compile time. Swapping the two halves of a four-lane cost vector supplies the complementary costs. The same strict comparison mask selects each origin and the high bit of each predecessor.

In `src/vara_hf/engine.cpp` the second pass starts with a copy of the first pass metrics in scratch otherwise used by the mutually exclusive eBCH lookup table. After unpacking, both rows use the same cost unit and include their full offsets. The decoder checks $`M_2(s)=M_1(s)+\Delta`$ for all 256 states. A common translation adds the same amount to both incoming costs at every butterfly, preserving comparisons and ties. Induction over 64 steps preserves the entire survivor table. Each pass also starts with identical origin labels. Path costs for four passes are bounded by $`512 \cdot 32767`$, within signed 32-bit range.

Only a successful check permits passes three and four to reuse the second pass origins and predecessors. A single different offset requires both remaining passes to run. All four tracebacks still count repeated trials before deduplication. Re-encoding, complete legal-set scoring and `bobcat_verify` use the original observations before any output commits.
