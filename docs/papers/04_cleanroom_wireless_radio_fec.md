# Clean-Room Narrow-Width Trellis Decoding, Impulse-Robust Pilot Normalization, Bayesian Verify-Then-Commit Calibration, and Tie-Safe Vectorized Wireless Radio FEC

**Author:** Christopher A. Taylor  
**Date:** 2026

> PurrFEC Open Technical Whitepaper Portfolio — Paper 4 of 4  
> Open Defensive Technical Disclosure $`\bullet`$ Certified Snapshot `2f1083bd`

**Open Defensive Disclosure Notice.** This manuscript is an open defensive technical disclosure intended for public dissemination, permanent archival, technical search, and citation by patent examiners. Its purpose is to establish publicly accessible prior art under 35 U.S.C. § 102, Article 54 of the European Patent Convention, and the applicable Patent Cooperation Treaty rules, including Rules 33 and 64 [5, 6, 7]. It describes reproducible algorithms, implementation choices, mathematical constructions, and alternative embodiments. The identifiers INV-B1 through INV-B6 provide stable references to the disclosed subject matter. The legal effect of a disclosure depends on its actual public availability, relevant dates, jurisdiction, and the subject matter of a particular claim. This document provides **no legal warranty of global patent freedom**, noninfringement, patent validity, or freedom to operate.

## Abstract

This paper discloses six cooperating techniques for deterministic forward error correction in weak-signal, multi-hypothesis, and impulse-contaminated receivers. The first combines exact common-divisor metric reduction, range-gated narrow-width accumulation, and circular trellis decoding. The second combines a nine-pilot median selection network with finite-sample variance normalization, impulse blanking, and bounded soft evidence. The third combines a conditional null-hypothesis test, outward-rounded likelihood arithmetic, calibrated posterior decisions, and transactional output commitment. The fourth provides tie-safe vectorized check-node updates and likelihood-preserving incremental redundancy. The fifth integrates short-block maximum-likelihood decoding, ordered statistics decoding, cyclic Reed–Solomon decoding, and radio-specific framing. The sixth combines covering-radius-four balanced coset whitening, antipodal half-space and polarity-invariant multi-hypothesis short-block batch decoding, a 21-level carry-save competing-look partition tree, zero-float glare-masked integer LLR stacking, and clean-room protocol encoders for QR headers, Mode S extended squitters, and UHF RFID Gen-2 `QUERY`/`EPC` frames. The open-source Bobcat C/C++ library (<https://github.com/catid/bobcat>) implements all six techniques behind a 56-function C99 interface and includes 64 closed public Lean 4 theorems in nine mathematical modules. Certified paired simulations across 19 verified public-API decoder comparisons (plus one ungated inner-kernel search comparison) show reductions of $`0.25`$ to $`5.16`$ dB in the signal-to-noise ratio required at a frame error rate of $`10^{-2}`$. Certified null-noise campaigns record zero packet accepts, zero unverified commits, and zero false acknowledgments across $`150{,}994{,}944`$ trials in 18 canonical suites, plus zero false accepts and zero caller mutations across $`12{,}000{,}000`$ multi-look decisions spanning $`2{,}310{,}000{,}000`$ raw looks ($`3{,}465{,}000{,}000`$ effective polarity looks). The paper specifies the conditions underlying these results, distinguishes mathematical guarantees from measured behavior, and provides a complete formal-theorem index.

---

**Keywords.** Forward error correction, tail-biting convolutional codes, wrap-around Viterbi algorithm, atmospheric radio noise, median selection, Bayesian verification, Neyman–Pearson detection, LDPC, HARQ, ordered statistics decoding, Golay codes, Reed–Solomon codes, SIMD, software-defined radio, Lean 4.

## 1. Introduction and Motivation

A weak-signal receiver must recover information while deciding whether a transmission was present. A decoder that always returns its nearest codeword can produce a plausible packet from noise. A receiver that searches many time offsets, frequency offsets, addresses, or retransmissions encounters additional opportunities for false acceptance. Atmospheric impulses further distort the soft evidence used to rank competing hypotheses.

These problems occur in amateur and emergency HF/VHF/UHF radio, low-power telemetry, Bluetooth Low Energy (BLE), short-packet Internet of Things (IoT) links, paging, satellite reception, aviation surveillance, and software-defined radio (SDR). Embedded receivers add constraints on memory, instruction count, integer width, electrical power, and the predictability of execution. A useful implementation must preserve wire conventions, retain meaningful reliability information through quantization, and distinguish an unsuccessful decode from a successful delivery.

The six constructions disclosed below address these requirements through a shared integer representation of soft evidence, specialized proposal engines, explicit Neyman–Pearson and Bayesian verification policies, and transactional staged output. All six techniques are implemented in the open-source Bobcat C/C++ wireless forward error-correction library (<https://github.com/catid/bobcat>, part of the PurrFEC open-source coding suite). The certified reference snapshot is the BSD-3-Clause implementation, benchmark, and documentation revision `2f1083bd56f318a52abae69bbcdb01cc23353da1` (parent `2a91d83411cc3984c82f558ac2cdcbfb1587d979`) [1], whose mathematical specification and formal proof ledger accompany this disclosure [2, 3].

### 1.1. Historical Context – Patent Encumbrances in Error-Correction Coding

Berrou, Glavieux, and Thitimajshima presented turbo codes in 1993 [8]. The associated France Telecom/TDF patent US5446747A descended from French application FR 91 05280 of April 23, 1991, was filed in the United States on April 16, 1992, and was granted on August 29, 1995 [9]. Its approximately two-decade filing-to-expiration history and the documented 3G licensing program illustrate the licensing considerations surrounding wireless coding [10]. Digital Fountain and subsequently Qualcomm developed Raptor-family fountain codes. The IETF published Raptor and RaptorQ in RFC 5053 and RFC 6330, respectively, alongside a separate intellectual property disclosure and licensing record [11, 12, 13, 14]. These records establish the existence of licensing considerations. They do not establish a uniform causal explanation for deployment decisions across satellite systems, browsers, WebRTC, Linux distributions, or independent open-source implementations.

The SIMD Reed–Solomon history illustrates the importance of preserving published algorithmic and implementation prior art. Intel's parallel table-lookup application US20040054879A1, filed July 1, 2003, claiming priority from October 29, 2001, was published March 18, 2004, and granted June 15, 2010 as US7739319B2 [15, 16]. In February 2013, Plank, Greenan, and Miller published split-nibble SIMD `PSHUFB` Galois-field multiplication techniques at USENIX FAST alongside the open-source GF-Complete library [17] (subsequently adopted in Jerasure 2.0 in January 2014). StreamScale filed application 13/341,833 on December 30, 2011 and obtained US8683296B2 on March 25, 2014 [18]. Subsequent patent assertions involved Jerasure and GF-Complete and commercial litigation including *StreamScale, Inc. v. Cloudera, Inc.* [19, 20]. Contemporary 3GPP LDPC and polar coding specifications and associated standards-essential patent declarations present additional licensing questions [21, 22]. These histories motivate detailed public documentation of clean-room radio basebands, reproducible HF/VHF and BLE implementations, prospective LoRa-class integrations, and formally specified decoding pipelines.

In response to this patent history, the author hereby releases all new methods, algorithms, wire formats, and mathematical constructions originated in this paper into the public domain as open defensive prior art. The author seeks no patent rights over any disclosed method, so that engineers, researchers, standards bodies, and independent projects may implement, adapt, and extend these techniques freely without royalties or patent-licensing barriers imposed by the author. The accompanying reference C/C++ source code and machine-checked Lean 4 formalizations are distributed under the permissive BSD-3-Clause license, and this manuscript text under Creative Commons Attribution 4.0 International (CC BY 4.0); as noted in the opening disclosure notice, defensive prior-art publication establishes public technical disclosure and does not constitute a legal opinion or warranty regarding third-party patents or freedom to operate.

## 2. Unified Clean-Room Wireless FEC Architecture and Innovation Index

The architecture separates observation ingestion, proposal generation, wire reconstruction, verification, and commitment. A proposal engine may employ a lossy internal representation if the final decision uses the prescribed evidence and accounts for omitted alternatives.

The public interface is defined in `include/bobcat/bobcat.h`. The shared and static libraries export 56 C99 functions (supplemented by two header-inline 64-bit `coset_mask` accessors) providing clean-room encoding (including the protocol encoders `bobcat_qr_header_encode`, `bobcat_adsb_encode`, and `bobcat_rfid_encode` alongside block, convolutional, LDPC, HARQ, and RS encoders), decoding (including standalone variable-length line-code MLSE), multi-frame evidence stacking, and calibrated verification. C++20 implementation units serve a pure C99 caller interface. The available selectors comprise automatic dispatch, scalar execution, SSSE3, AVX2, AVX2 with GFNI, AVX-512, AVX-512 with GFNI, and ARMv8.0-A NEON.

An initialized context can be shared for read-only execution. Concurrent calls use distinct mutable workspaces and state. Caller-provided workspace and state storage have 64-byte alignment where specified by the ABI. Writable ranges must obey the API's nonoverlap rules. The implementation places working storage in caller memory, fixed local arrays, or immutable tables, avoiding hot-path heap allocation. Chronological packed bits occupy the most significant available bit first, with unused low bits cleared.

**Table 1:** Permanent disclosure index and principal formal dependencies.
The theorem numbering is global throughout the paper.

| ID | Code family and disclosed operation | Verification and Lean 4 modules | Primary applications |
| :--- | :--- | :--- | :--- |
| INV-B1 | Convolutional, list Viterbi, WAVA, FM0 and Miller trellises | Wire rescoring and closure. Trellis 49–53, Verify 31–42 | HF/VHF control, BLE, M17, space telemetry, RFID |
| INV-B2 | Nine-pilot median, variance scaling and impulse blanking | Bounded evidence. HF 56, Verify 31 | HF QRN, emergency data radio, impulsive acoustic links |
| INV-B3 | Sign likelihoods, Q16 log-add, analytic and empirical posterior gates, verified commitment | Verify 31–42, HF 55, Commit 62–64 | FT8, FreeDV, HF data, telemetry and experimental surveillance reception |
| INV-B4 | Normalized min-sum, shuffle partitions, QC-LDPC, Chase and IR-HARQ | HF 54–55, 57–61, Commit 64 | FT8, FreeDV, robust packet radio and low-power telemetry |
| INV-B5 | Short codes, OSD, Golay, Mode S, cyclic RS and optical headers | GF8 01–08, CyclicRS 09–18, Golay 19–24, ADSB 25–30, OSD 43–48, Trellis 49, HF 54 | Paging, M17, ADS-B, BLE, CCSDS, QR and multi-mode SDR |
| INV-B6 | Covering-radius-4 coset whitening, polarity/half-space quotient batch decoding, 21-level competing-look partition folding, glare-masked integer LLR stacking, and protocol encoders | Golay 19–21, 24, ADSB 25–27, Verify 31–37, 42, Commit 62–64 | 2D optical fiducials, DC-coupled burst radio, multi-offset SDR acquisition, RFID, Mode S and QR |

**Canonical evidence.** Let $`\ell_i`$ denote a signed integer in Q8 units of binary log-likelihood. Positive values favor wire bit zero. Negative values favor one. Zero contributes no evidence. Define

```math
D_8(c)=\sum_i |\ell_i|\,{\bf 1}\{\operatorname{hard}(\ell_i)\ne c_i\},
 \qquad
 \operatorname{hard}(\ell)={\bf 1}\{\ell<0\}. \tag{1}
```

The cost in bits is $`D(c)=D_8(c)/256`$. For the corresponding antipodal representation,

```math
2D_8(c)=\sum_i|\ell_i|-\sum_i(-1)^{c_i}\ell_i. \tag{2}
```

This identity connects trellis costs, Walsh correlations, bit-image decoding, and repeated-observation combining.

**Operating boundaries.** The ABI defines limits including 32,768 observations, 64 retained verification candidates, and 4,096 words for the applicable batch interfaces. Individual profiles impose additional limits. A successful standalone `bobcat_verify` invocation means that evaluation completed. Its caller must inspect the acceptance field. Soft decoding interfaces enforce their own commitment conditions.

The `bobcat_vara_hf` subsystem specifies the open BHF1 framing and coding construction described below. Its identifier does not establish interoperability with a proprietary VARA HF modem. LoRa, additional symbol fields, and several other receiver configurations appear as prospective applications or generalizations. The paper distinguishes these extensions from the implemented profiles.

## 3. [INV-B1] Range-Gated GCD-Factored Narrow-Width WAVA and Branchless SIMD ACS Butterflies

### 3.1. The Innovation

The disclosed trellis organization combines an exact integer change of cost units, a width-selection test derived from the encoder memory, periodic subtraction of common offsets, and vectorized add–compare–select (ACS) operations. A circular decoder additionally tests closure, common metric translations, and the conditions required to certify a winning path.

**Encoder and wire convention.** For constraint length $`K`$, write $`d=K-1`$ and $`S=2^d`$. With state $`s`$, input bit $`b`$, generator masks $`g_0,g_1`$, and inversion flags $`a_i`$, define

```math
v=2s+b,\qquad
 y_i=\operatorname{parity}(v\mathbin{\&}g_i)\oplus a_i,\qquad
 s'=v\bmod S. \tag{3}
```

Mask bit zero corresponds to the new input. The two nonzero generators have collective degree $`K-1`$ and polynomial greatest common divisor one over $`\mathbb{F}_2`$. This encoder condition is distinct from the integer greatest common divisor subsequently used to scale costs.

The implemented convolutional parameter set contains $`K\in\{4,5,7,9\}`$ and data lengths from 1 through 10,240 bits, subject to profile restrictions. A puncture mask of period 1 through 64 acts on serialized outputs, starting at mask bit zero. A one retains an output. A deleted output contributes zero cost. Zero-tail operation starts at zero and appends $`d`$ forced zero bits. Truncated operation accepts a specified start state and a free end. Tail-biting starts with the last $`d`$ chronological input bits and requires at least $`d`$ input bits. The $`K=9`$ implementation uses tail-biting. Circular decoding uses list size one, while the applicable acyclic configurations admit list sizes $`1,2,4,8,16,32`$.

**Table 2:** Selected convolutional conventions. Generator masks are
hexadecimal, in emitted order.

| Profile | $`K`$ | $`(g_0,g_1)`$ | Invert | Framing |
| :--- | :--- | :--- | :--- | :--- |
| BLE Coded | 4 | `0F,0D` | 0 | Two zero-tail FEC blocks |
| M17 LSF | 5 | `19,17` | 0 | 224 payload bits, CRC-16 `0x5935`, period 61, 368 emitted bits |
| CCSDS TM | 7 | `4F,6D` | 2 | Unpunctured mother code, optional outer RS |
| Voyager DSN | 7 | `6D,4F` | 1 | Reversed generator order and corresponding inversion |
| IEEE 802.11 BCC | 7 | `6D,4F` | 0 | Rate-dependent puncturing |
| DVB-S | 7 | `4F,6D` | 0 | Rate-dependent puncturing |
| BHF1 control | 9 | `1AF,11D` | 0 | 64 input bits, 128 outputs, 256 states |

The M17 LSF period consists of fifteen repetitions of $`1101`$ followed by one retained bit, represented in low-bit-first mask order by `0x1bbbbbbbbbbbbbbb`. Its CRC initialization is `0xFFFF`. The CCSDS concatenated path admits interleaving depths one through five with dual-basis RS$`(255,223)`$ decoding. The list search treats each complete reconstructed frame as one proposal.

**Branch construction and butterflies.** Let $`a,b`$ be the two Q8 observations at a trellis step, substituting zero for a puncture. The complete branch-cost record in label order $`00,01,10,11`$ is

```math
z=\max(-a,0)+\max(-b,0),\qquad
 B_t=(z,z+b,z+a,z+a+b). \tag{4}
```

Every entry is nonnegative. The two incoming states for destination $`j`$ are $`p_0=\lfloor j/2\rfloor`$ and $`p_1=p_0+S/2`$. Evaluate

```math
c_i=M_t(p_i)+B_t[y(p_i,j\bmod 2)],\qquad
 M_{t+1}(j)=\min(c_0,c_1). \tag{5}
```

The survivor chooses $`p_1`$ precisely when $`c_1 \lt c_0`$. Equality remains available as a separate flag. A vector implementation uses addition, comparison masks, minima, and masked selection of predecessor and origin information. For the specified $`K=9`$ masks, changing either the high predecessor bit or the new input complements both output bits. A butterfly can therefore reuse complementary entries of the same four-cost record.

**Exact common-divisor factoring.** For a general circular frame, form the $`4T`$ branch entries and compute their maximum $`C`$ and smallest nonzero member $`m`$. The general engine in `src/viterbi/engine.cpp` selects the prospective target

```math
A=\begin{cases}5000,&C>5000,\\16,&C\le5000.\end{cases}
```

It attempts integer GCD reduction when $`C \gt 16`$, a nonzero member exists, and $`mA\ge C`$. During the scan a partial GCD $`g`$ can only decrease. Consequently, $`gA \lt C`$ permits early abandonment of the reduction. A successful factor divides every branch exactly.

For a positive divisor $`g`$ and a divisible nonnegative 32-bit cost $`c`$, the reciprocal-multiplication realization satisfies

```math
\left\lfloor\frac{c\lceil 2^{32}/g\rceil}{2^{32}}\right\rfloor
 =\frac{c}{g}. \tag{6}
```

At $`c=0`$ both sides equal zero; for $`0 \lt c \lt 2^{32}`$, writing $`\lceil 2^{32}/g\rceil=(2^{32}+r)/g`$ with $`0\le r\le g-1`$ places the excess $`cr/(g\cdot 2^{32})`$ above the integer $`c/g`$ inside $`[0,c/2^{32})\subseteq[0,1)`$. The identity requires an adequately wide product. Multiplication by $`g`$ restores the original metric unit when an absolute path cost is required.

The BHF1 control path separately derives a common divisor from the 128 absolute input observations for its applicable vector kernels. The branch entries are sums of these magnitudes, so the divisor remains valid. The all-zero case and a unit divisor require no division.

**Range gates and renormalization.** The following bound explains when unsigned byte and halfword accumulation preserve the exact ACS decisions.

**Lemma 3.1 (Finite-memory metric spread).** Suppose that each branch has cost in $`[0,B]`$ and that every state is reachable from every starting state in exactly $`d`$ unrestricted input steps. After these steps the difference between the largest and smallest finite minimum metrics is at most $`dB`$.

*Proof.* Choose a state having minimum initial metric $`m_0`$. For every desired destination there is a path from this particular state of cost at most $`dB`$. Its resulting metric is at most $`m_0+dB`$. Nonnegativity gives the lower bound $`m_0`$ for every resulting metric. ∎

For the shift register in (3), the last $`d`$ inputs determine the destination. The lemma applies directly to an unrestricted circular pass. Subtracting the common minimum preserves all pairwise cost differences. If the normalized spread is at most $`dB`$, a further $`j`$ steps fit an unsigned $`w`$-bit lane whenever

```math
(d+j)B\le 2^w-1. \tag{7}
```

A first interval with a different incoming spread requires its own test. Forced termination and unreachable states likewise require appropriate handling.

The following two schedules occur in different source paths.

1. The $`K=9`$ AVX-512 circular engine in `src/viterbi/avx512_common.hpp` dispatches to `uint8_t` metrics for $`B\le20`$ and to `uint16_t` metrics for $`B\le5400`$. Four-step intervals give $`12B\le240`$ and $`12B\le64800`$, respectively. The remaining cases use 32-bit metrics. The GCD target tests above and these final dispatch thresholds serve separate purposes.
2. The BHF1 NEON pass considers the incoming minimum $`m_0`$, maximum $`h`$, and spread $`R=h-m_0`$. It requires nonnegative initial metrics and $`R\le8B`$. The byte path requires $`24B\le255`$ and $`h+16B\le255`$. It processes sixteen-step intervals. The halfword path subtracts the incoming minimum and requires $`12B\le65535`$ and $`R+8B\le65535`$. It subsequently uses four-step intervals. The fallback preserves 32-bit accumulation. The final expansion restores the accumulated offset with the two metric rows in the same cost unit.

**Circular translation reuse.** Let $`\mathcal{V}`$ denote one full trellis pass, including deterministic survivor selection. For any finite metric vector $`P`$ and constant $`\delta`$,

```math
\mathcal{V}(P+\delta{\bf 1})=\mathcal{V}(P)+\delta{\bf 1}. \tag{8}
```

All predecessor comparisons remain unchanged. In the BHF1 control decoder the first and second end vectors are compared at all 256 states. If $`M_2(s)-M_1(s)=\delta`$ for every $`s`$, the second-pass predecessor and origin records can serve the subsequent logical passes. Origin labels are initialized consistently for each pass. The implementation still accounts for four logical tracebacks before deduplication. A normalized-vector equality test supports an analogous shortcut in the general circular path.

A circular proposal must trace back to its own end state. It is re-encoded and scored for one transmitted lap using (1). For BHF1 control the admissible set contains $`3\cdot4(5-q)`$ tuples for rate index $`q`$. Exact enumeration of this small set supplies verification evidence. A winning tuple must also have been proposed by the decoder.

### 3.2. Algorithmic Impact

A full pass requires $`O(T2^{K-1})`$ ACS operations. Two metric rows require $`2S`$ lane values. At $`K=9`$ this amounts to 512 bytes in byte lanes, 1,024 bytes in halfword lanes, or 2,048 bytes in 32-bit lanes. These figures describe metric storage alone.

The BHF1 control implementation additionally uses $`64\times256`$ predecessor bytes, two 256-element 32-bit metric rows, two 256-byte origin arrays, and a local $`64\times4`$ array of 32-bit branch costs. The branch array occupies 1,024 bytes. The second-pass starting vector reuses scratch reserved for the mutually exclusive eBCH path. Four unscaled control passes have the conservative upper bound $`512\cdot32767=16{,}776{,}704`$.

For the general convolutional workspace, the documented size expression is

```math
V(T,S)=\operatorname{roundup}_{64}
       (262144+16TS+128T)
       +1048576\,{\bf 1}\{\text{CCSDS RS mode}\}. \tag{9}
```

At $`T=64`$, $`S=256`$ without the outer mode this gives 532,480 bytes. This is caller workspace, separate from the isolated working-array sizes and from compiler-dependent stack usage.

The certified quality campaign gives a $`4.76`$ dB improvement for soft $`K=9`$ WAVA relative to hard circular decoding and $`1.80`$ dB for the open $`(128,64)`$ HF control comparison. The $`K=7`$ soft-input comparison yields $`1.74`$ dB. The certified warm $`K=9`$ latency is approximately $`2.293\,\mu\mathrm{s}`$ ($`2{,}292.996`$ ns) per job. The separate ISA study reports 103,189.55 ns in scalar execution and 2,505.78 ns with AVX-512 GFNI. These are complete workload comparisons. Exact GCD factoring and width changes preserve the underlying mathematical cost ordering, so the measured sensitivity gains cannot be assigned to narrowing.

### 3.3. Downstream Application(s)

The circular construction removes the flush-bit overhead for short control messages. It suits weak-signal HF packet control, compact VHF telemetry, and narrowband CubeSat or low-Earth-orbit experiments where both ends agree on the convolutional polynomial and wire framing.

The terminated construction serves M17, BLE Coded PHY, and conventional space telemetry. In a concatenated receiver, complete-frame list candidates can undergo outer RS correction, reconstruction, and verification before delivery. FM0 and Miller line trellises extend the same cost representation to passive-radio and near-field receivers.

For an MCU or SDR with constrained memory bandwidth, the width gate allows a common implementation to use a compact survivor computation on favorable frames and a wider exact path on high-dynamic-range frames. The actual workspace requirement remains a deployment consideration for small devices.

### 3.4. Proved Theorems and Machine-Checked Formalizations

The `Trellis` module contains five public theorems, IDs 49–53. ID 49 is developed with the short-code construction in Section 7. The remaining four establish the following properties.

**(Lean #50) `viterbi_list_partition`.** For any finite state transition function, integer branch-cost function, and optional initial metrics, the acyclic ACS recursion satisfies the specified dynamic-programming validity predicate. Given a base word and a free prefix ending before a fixed suffix, every admissible alternative belongs to exactly one child selected by its last deviation from the base. No child contains the base. The theorem also establishes the specified sorted-frontier properties for bounded list expansion. The argument partitions the search by the uniquely determined final differing position.

**(Lean #51) `wava_trace_closed`.** When $`d\ge1`$ and $`T\ge d`$, a closed convolutional run starts from the state determined by the final $`d`$ bits. The abstract four-pass computation performs four logical passes and $`4T`$ logical steps. Every survivor marked closed has its own starting state as origin, length $`T`$, and the same ending state. Common translation preserves the survivor and tie data.

More strongly, suppose a metric vector $`P`$ satisfies $`\mathcal{V}(P)=P+\mu{\bf 1}`$ with a survivor at every state. Every closed path then has cost at least $`\mu`$. A selected closed survivor attains $`\mu`$. For a closed path at state $`s`$, optimality gives $`P(s)+\mu\le P(s)+\operatorname{cost}(\text{path})`$. Cancellation proves the bound. Induction gives the translated potential after any remaining number of passes and preserves the closure indicators.

**(Lean #52) `wava_fixed_point_sound`.** Dropping tie information commutes with the specified ACS operation. For a reachable destination in a single-source run, the selected path has minimum cost. Its tie flag is false exactly when all distinct competitors have strictly greater cost. A true flag is equivalent to the existence of a distinct equal-cost competitor.

The theorem also formalizes sufficient circular optimality and uniqueness certificates. In particular, the unrestricted first-pass minimum is a lower bound for circular decoding. A closed survivor attaining it certifies optimality. For uniqueness, competing start states whose unrestricted bounds could reach the incumbent require the corresponding single-source exclusion tests. A deterministic predecessor preference alone cannot certify uniqueness. Four passes do not imply universal convergence to a circular optimum.

**(Lean #53) `line_trellis_ml`.** The formal line-code construction identifies legal FM0 and Miller sequences with the specified two-state and four-state paths. Minimizing the path cost therefore minimizes the corresponding observation disagreement over legal sequences.

The width inequalities, reciprocal identity, and particular SIMD schedules above are implementation-level derivations. The Lean theorems concern the specified mathematical recursions and their certificates.

### 3.5. Broad Parametric and Hardware Generalizations

For arbitrary $`K`$ and $`n`$ emitted bits per input, construct the nonnegative branch record from the retained observations, then compute $`B`$ after exact common-factor removal. A hardware controller may choose $`w\in\{4,\ldots,32\}`$ and interval $`j`$ by testing (7). A zero maximum admits a special all-tie path. A nonuniform schedule can replace $`jB`$ by the sum of successive per-step maxima. A trellis with a different reachability horizon uses that horizon in place of $`K-1`$.

For punctured, rate-compatible, interleaved, or multi-input encoders, the same construction requires a proof of the appropriate reachability and initial-spread bounds. A DSP can employ packed minima and predicated origin selection. An FPGA or ASIC can pipeline butterflies, place predecessor bits in banked memory, and reduce minima in a tree. A GPU can assign a state group to a warp and use shuffle operations with a deterministic cross-group reduction. All realizations must preserve equality information and recover the original cost unit before evidence combination.

## 4. [INV-B2] Branchless 19-Comparator Nine-Pilot QRN Median Impulse-Noise Normalization

### 4.1. The Innovation

The receiver estimates a per-symbol scale from known-pilot residuals. It applies a lower-median statistic to widened absolute residuals, a finite-sample scale correction, a variance floor, a strict blanking test, and bounded conversion of matched observations into Q8 evidence.

The implemented `bobcat_vara_hf_qrn` interface admits 1–512 symbols, 1–256 tones per symbol, a symbol–tone product at most 32,768, and $`5\le P\le64`$ pilots. The input residuals and matched samples are signed Q12 integers. Magnitude extraction widens before negation, allowing an input of $`-32768`$ to contribute magnitude 32768.

**Nine-input selection network.** Let $`x_0,\ldots,x_8`$ be the widened magnitudes. A comparator $`C(i,j)`$ replaces $`(x_i,x_j)`$ by $`(\min(x_i,x_j),\max(x_i,x_j))`$. A three-way ascending sort is $`C(i,j),C(j,k),C(i,j)`$.

The reference function `median_abs9` in `src/vara_hf/engine.cpp` expresses the calculation as seven three-way sorts on triples

```math
(0,1,2),\ (3,4,5),\ (6,7,8),\
 (0,3,6),\ (1,4,7),\ (2,5,8),\ (2,4,6),
```

returning position 4. The fourth operation only needs its largest output and the sixth only its smallest output. Eliminating the unused comparisons yields the following equivalent 19-comparator median network, disclosed explicitly for implementation and indexing.

**Table 3:** Ordered comparator schedule for nine-pilot median selection.
Each row executes in the displayed order. Independent row sorts may
execute concurrently.

| Comparators | Ordered pairs | Required result |
| :--- | :--- | :--- |
| 1–3 | $`(0,1),(1,2),(0,1)`$ | Sorted first row |
| 4–6 | $`(3,4),(4,5),(3,4)`$ | Sorted second row |
| 7–9 | $`(6,7),(7,8),(6,7)`$ | Sorted third row |
| 10–11 | $`(0,3),(3,6)`$ | Largest row minimum at 6 |
| 12–14 | $`(1,4),(4,7),(1,4)`$ | Median row middle at 4 |
| 15–16 | $`(5,8),(2,5)`$ | Smallest row maximum at 2 |
| 17–19 | $`(2,4),(4,6),(2,4)`$ | Overall median at 4 |

**Proposition 4.1 (Median selection).** The network in Table 3 returns the fifth order statistic of its nine inputs, including all cases of equality.

*Proof.* A threshold map $`x\mapsto{\bf 1}\{x\ge a\}`$ commutes with every minimum and maximum. It suffices to analyze binary inputs. After the row sorts, let the numbers of ones in the rows be $`u_1,u_2,u_3`$. The three intermediate outputs at positions $`6,4,2`$ respectively indicate that some row contains three ones, that at least two rows contain two or more ones, and that all three rows contain at least one one. At least two of these conditions hold precisely when $`u_1+u_2+u_3\ge5`$. The final three-way sort returns their majority. Applying this conclusion at every threshold proves the result. ∎

An independent enumeration of all $`2^9=512`$ binary inputs confirms the selection identity for both the seven-sort source expression and the reduced schedule. The 19 count describes the comparator network. It does not specify the number of instructions emitted by a particular compiler. The network selects a median without fully sorting its nine outputs.

**Scale and blanking.** For general $`P`$, let $`r`$ be the residual magnitude at zero-based index $`\lfloor(P-1)/2\rfloor`$ in ascending order. The non-nine-pilot implementation uses insertion ordering in a 64-element `uint32_t` local array.

Write $`Z\sim\mathcal{N}(0,1)`$ and let $`|Z|_{(k:P)}`$ denote the $`k`$th order statistic of $`P`$ independent folded-normal samples, where $`k=\lfloor(P-1)/2\rfloor+1`$. The scale table is designed around

```math
s_P=\operatorname{round}
       \left(\frac{2^{20}}{\mathbb{E}[|Z|_{(k:P)}^2]}\right). \tag{10}
```

The pinned value for nine pilots is $`s_9=1910338`$. The 60 applicable integer table entries agree between the native source and the Lean definition. The ideal continuous estimator before quantization and clamping is unbiased for the variance of independent zero-mean Gaussian residuals under the stated scale model.

For Q24 parameters $`1\le v_f\le v_n\le2^{28}`$, compute

```math
v=\min\left(2^{32}-1,\,
       \max\left(v_f,\operatorname{RNE}\left(\frac{s_Pr^2}{2^{20}}\right)\right)
       \right). \tag{11}
```

Here $`\operatorname{RNE}`$ denotes rounding to nearest with ties to even. For the product $`p=s_Pr^2`$, its nonnegative integer realization is

```math
\left\lfloor
 \frac{p+2^{19}-1+(\lfloor p/2^{20}\rfloor\bmod2)}{2^{20}}
 \right\rfloor.
```

If $`4v \gt 81v_n`$, all tone LLRs in the symbol become zero. Otherwise set

```math
A=4096+3\lfloor\sqrt v\rfloor,\qquad
 y'=\max(-A,\min(A,y)).
```

With $`C=1549082005`$, the output is

```math
f_v(y)=\operatorname{sgn}(y')\min\left(4096,\,
        \operatorname{RNE}\left(\frac{|y'|C}{512v}\right)\right). \tag{12}
```

The blanking comparison is strict. Integer products in (11) and (12) use sufficiently wide intermediates. The constant $`C`$ represents the Q30 approximation to $`1/\ln2`$ used by the receiver.

### 4.2. Algorithmic Impact

The median remains within the range of the five uncontaminated observations when as many as four of nine observations are replaced arbitrarily. A single extreme pilot therefore cannot drive the unbounded quadratic response that would arise from directly averaging squared magnitudes.

The fixed comparator schedule admits min/max vector instructions, predicated scalar selection, or a hardware compare–exchange array. The general insertion path requires $`O(P^2)`$ comparisons in the worst case and 256 bytes for its magnitude array. The nine-pilot network has a fixed comparison count. Tone processing grows linearly with the number of tones.

The native implementation avoids integer square root when $`512v\le1549082005`$. In this regime any magnitude at least 4096 already saturates at the output cap, so using 4096 as the preliminary clip level gives the same final result. The vector implementation can similarly test whether all lanes in a group will saturate before performing the more expensive scaling.

A boundary fixture has $`P=9`$, $`r=800`$, $`v_f=4096`$, and $`y=1000`$. Equation (11) gives $`v=1165978`$. At $`v_n=57580`$, $`4v=4663912\le4663980=81v_n`$, and the result is 2595. At $`v_n=57579`$, the right side becomes 4663899. The symbol is blanked and the result is zero.

For the certified 16-symbol, 32-tone, nine-pilot workload, the warm median latency is 214.333 ns, compared with 1,119.888 ns for its matched reference. The separate selector study reports 1,025.87 ns for scalar execution and 211.07 ns for AVX-512 GFNI. The archived quality curves do not isolate an atmospheric-noise sensitivity gain for the pilot transform. The claimed robustness here follows from the order statistic and bounded influence of each output.

### 4.3. Downstream Application(s)

A multitone HF receiver can estimate the local interference scale after removing known pilot values. Localized lightning impulses may then be suppressed by median normalization and the symbol blanker. FreeDV-class data receivers, emergency HF packet modems, and receivers with BHF1-style control and data framing can place the transform between matched filtering and soft decoding.

The same construction can serve experiments with acoustic modems, powerline communication, and other channels containing sporadic large-amplitude disturbances. A receiver must validate its pilot model, nominal variance, pilot placement, and residual dependence before using the resulting LLRs for calibrated acceptance.

### 4.4. Proved Theorems and Machine-Checked Formalizations

The `HF` module contains the public theorem (Lean #56) `qrn_bounded_odd_monotone`. For all natural pilot counts, variance floors, nominal variances, and median magnitudes, assuming $`v_f \gt 0`$, it establishes positivity of the formal pilot scale and, for the specified $`v`$ and $`f`$,

```math
\begin{align}
4v>81v_n &\ \Longrightarrow\ \forall y\in\mathbb{Z},\quad f(y)=0, \tag{13} \\
-4096&\le f(y)\le4096, \tag{14} \\
f(-y)&=-f(y), \tag{15} \\
y_1\le y_2&\ \Longrightarrow\ f(y_1)\le f(y_2). \tag{16}
\end{align}
```

The proof uses positivity of the denominator, monotonicity of the magnitude calculation and integer rounding, sign restoration, and the final cap. In particular, the absolute evidence contributed by one tone is at most $`4096/256=16`$ bits.

The formal theorem accepts the median magnitude as an input. Proposition 4.1 supplies the separate selection proof. The finite-sample Gaussian derivation in (10) and the empirical suitability of a channel model have distinct evidentiary requirements.

### 4.5. Broad Parametric and Hardware Generalizations

For an odd pilot count $`P=2h+1`$, a median bound of the same form survives $`h`$ arbitrary replacements. For an even count the lower or upper convention must be fixed before constructing scale tables. Selection networks, partial sorting networks, and bounded histograms can replace insertion ordering. Weighted medians, trimmed scale estimates, and median-of-means estimators provide additional designs, each requiring its own calibration.

More generally, a hardware specification can provide a scale table at precision $`q_s`$, a variance field of width $`w_v`$, and an evidence cap $`L_{\max}`$. A blanking condition $`av \gt bv_n`$ and a clip threshold $`A_0+c\lfloor\sqrt v\rfloor`$ can be implemented by integer comparisons and a fixed square-root unit. A sufficient accumulator width follows from the maximum scale, residual magnitude, and rounding increment. The resulting pipeline can use 4–32-bit internal lanes where the corresponding range proof permits them.

An FPGA may pipeline pilot selection and buffer a symbol until its scale is available. A GPU may assign a warp to a symbol. An MCU may reuse a single comparison unit and a reciprocal table. In each design, the rounding rule, minimum variance, saturation and blanking boundaries form part of the observable specification.

## 5. [INV-B3] Unified Null-Calibrated Bayesian Verification, Exact Q16 Log-Add, DATAC0 Coset Symmetry, and Verify-Then-Commit

### 5.1. The Innovation

The verification subsystem treats a decode as a decision among a null hypothesis, competing admissible transmitted words, and any omitted alternative mass. The receiver stages a proposed payload, checks both false-alarm and posterior conditions, then issues a single-use authorization for the protected output stores.

**Canonical conversion.** For signed public observations of width 8 or 16, define

```math
u_i=
 \begin{cases}
 32\max(-127,x_i),&\text{Q3 input},\\
 \max(-32767,x_i),&\text{Q8 input},
 \end{cases}
 \qquad
 \ell_i=\operatorname{sat}_{32767}\left(
 \operatorname{RNE}\left(\frac{s u_i}{65536}\right)\right), \tag{17}
```

where $`\operatorname{sat}_a(x)=\max(-a,\min(a,x))`$ and $`1\le s\le262144`$. The unit scale is $`s=65536`$. Clamp information is reported through the applicable verification flag. The conversion uses a widened product and symmetric magnitude handling.

For coherent unit-amplitude antipodal samples $`y`$ in Q12, a positive Q20 variance $`s_\sigma`$ and Q20 symbol-energy ratio $`\gamma`$ satisfy the consistency check

```math
|2s_\sigma\gamma-2^{40}|\le s_\sigma+\gamma+1.
```

The Q8 quantizer uses

```math
\ell=\operatorname{sat}_{32767}\left(
 \operatorname{RNE}\left(\frac{512y\cdot256\cdot1549082005}
 {s_\sigma 2^{30}}\right)\right).
```

The analogous Q3 conversion uses 8 in place of 256 and the cap 127.

**Conditional sign likelihood.** Let $`m_i=|\ell_i|/256`$. Conditional on the magnitudes, assume the nonzero signs are independent and fair under $`H_0`$. Under a specified word $`c`$ and $`H_1`$, assign agreement-to-disagreement odds $`2^{m_i}`$. The likelihood ratio of the observed sign has log value $`1-\log_2(1+2^{-m_i})`$ on agreement and this quantity minus $`m_i`$ on disagreement.

For a uniform prior over $`M`$ admissible transmitted words, the prior-weighted log evidence becomes

```math
A(c)=\sum_i\left[1-\log_2(1+2^{-m_i})\right]
       -D(c)-\log_2 M. \tag{18}
```

An independent known reference sequence has evidence $`R`$ calculated by the same rule with $`M=1`$. Its observations are disjoint from the coded evidence. Zero observations contribute zero.

An outer CRC constraint can be folded into the generating map or applied as a condition on the original codebook. When the folded map is a bijection onto the valid subset, both constructions have the same total mass. There is no additional independent CRC bonus.

**False-alarm gate.** Let $`L`$ be the predeclared number of looks over all hypotheses and retries sharing the decision, and $`J=\lceil\log_2L\rceil`$. With $`20\le F\le60`$ and $`1\le L\le2^{20}`$, the sign-model acceptance condition includes

```math
E=R_{\rm lo}+A_{\rm lo}(w)\ge F+J. \tag{19}
```

Subscripts denote outward lower or upper bounds on log evidence. In reference-only mode the corresponding statistic uses $`R_{\rm lo}`$ and an applicable internal calibrated cell.

**Proposition 5.1 (Conditional multi-look false-alarm and NP-gate bound).** Suppose each effective look $`j\in\{1,\dots,L_{\mathrm{eff}}\}`$ ($`L_{\mathrm{eff}}\le 2^J`$) has a nonnegative upper statistic $`Z_j`$ satisfying $`\mathbb{E}_{H_0}[Z_j]\le 1`$. If final acceptance $`A_j`$ implies $`Z_j\ge 2^{F+J}`$, then $`\Pr_{H_0}(\bigcup_j A_j)\le 2^{-F}`$. Moreover, if $`Z_j`$ pointwise dominates the preliminary lower score ($`2^{E_j}\le Z_j`$, where $`G_j=\{E_j\ge F+J\}`$ is the preliminary Neyman–Pearson gate containing $`A_j`$), then

```math
\Pr_{H_0}\Bigl(\bigcup_{j=1}^{L_{\mathrm{eff}}} A_j\Bigr)
     \le \Pr_{H_0}\Bigl(\bigcup_{j=1}^{L_{\mathrm{eff}}} G_j\Bigr)
     \le 2^{-F}.
```

*Proof.* For the sign model take $`Z_j`$ to be the full prior-weighted likelihood mixture, including the independent reference likelihood. Each normalized template likelihood has expectation one under fair conditional signs, so a mixture with total prior mass at most one has expectation at most one and pointwise dominates every individual retained prior-weighted candidate ($`2^{E_j}\le Z_j`$, matching the `scoreLo <= stat` hypothesis of `np_pfa_bound_log2` (Lean #39)). Thus $`A_j\subseteq G_j\subseteq\{Z_j\ge 2^{F+J}\}`$; Markov's inequality gives $`\Pr_{H_0}(Z_j\ge 2^{F+J})\le 2^{-(F+J)}`$, and summing over $`L_{\mathrm{eff}}\le 2^J`$ effective looks yields both bounds without assuming independence across looks. ∎

A biased or correlated sign law can invalidate the template expectation calculation. The receiver must establish the requisite null model for the actual observations and search procedure. With $`F=20`$, the conditional bound is $`2^{-20}`$. A single $`(24,12)`$ Golay transmission has at most 12 bits of prior-weighted sign evidence, so it requires additional evidence to meet this particular threshold.

**Posterior gate.** Write $`h=\log_2(\pi_0/\pi_1)`$ for the null-to-signal prior log odds, with supported values in $`[0,32]`$. Let $`U`$ upper-bound the logarithm of the total omitted alternative mass. A complete enumeration has $`U=-\infty`$. Define

```math
Q=A_{\rm lo}(w)-
 \log_2\left(2^{h-R_{\rm lo}}+
       \sum_{j\ne w}2^{A_{\rm hi}(j)}+2^U\right). \tag{20}
```

The gate requires $`Q\ge b`$, $`0\le b\le30`$, together with structural checks, a unique eligible winner, and the required evidence bounds. Under the specified model, if the exact winner mass is $`W`$ and the alternative mass is $`D_{\rm alt}`$, this implies

```math
W\ge2^bD_{\rm alt},\qquad
 \frac{D_{\rm alt}}{W+D_{\rm alt}}\le\frac{1}{1+2^b}. \tag{21}
```

The right-hand side is a posterior bound conditional on the modeled evidence.

For example, let $`F=20`$, $`L=1`$, $`h=0`$, $`R=20`$, and the two candidate log masses be $`0`$ and $`-20`$. With a complete list the denominator is $`2^{-20}+2^{-20}=2^{-19}`$. The winning log odds are exactly 19. An odds requirement of 19 passes. An odds requirement of 20 fails. Raising the look budget to two raises the null threshold to 21 and fails the first gate.

**Exact rational Q16 log-add table.** For $`0\le j\le8192`$ define

```math
f_j=65536\log_2(1+2^{-j/256}),\qquad
 L_j=\lfloor f_j\rfloor,\quad H_j=\lceil f_j\rceil. \tag{22}
```

The source contains two arrays of 8,193 unsigned 32-bit entries. Together they occupy 65,544 bytes. The initial pair is $`(65536,65536)`$, and the final pair is $`(0,1)`$. For every $`1\le j\le8192`$, $`H_j=L_j+1`$.

For finite integer logs $`a,b`$ in Q16, let $`u=\max(a,b)`$ and $`g=|a-b|`$. The directed operators are

```math
\begin{align}
a\boxplus_{\rm lo}b
 &=u+
 \begin{cases}
 L_{\lceil g/256\rceil},&\lceil g/256\rceil\le8192,\\
 0,&\text{otherwise},
 \end{cases} \tag{23} \\
a\boxplus_{\rm hi}b
 &=u+
 \begin{cases}
 H_{\lfloor g/256\rfloor},&\lfloor g/256\rfloor\le8192,\\
 1,&\text{otherwise}.
 \end{cases} \tag{24}
\end{align}
```

The signed 64-bit minimum represents log zero and acts as the identity. The residual correction is decreasing in the exact gap, which explains the opposite index directions.

The denominator fold in the analytic posterior calculation begins with the null term, visits retained rivals in increasing candidate index, and incorporates the omitted bound last. Ordered folding matters for reproducibility. Quantized outward addition need not be associative. Even an upper implementation can have local index discontinuities. For example, $`255\boxplus_{\rm hi}0=65791`$ and $`256\boxplus_{\rm hi}0=65665`$.

The source audit compares the numeric floor and ceiling sequences in `proofs/bobcat_bounds/BobcatBounds/Fixtures.lean` with those in `src/generated/logadd.inc`. All 8,193 indices agree in each array. Section 5.4 gives the exact rational enclosure statement.

**Dual-check reweighting.** For an incumbent $`\widehat c`$, represent a candidate by $`d=c'\oplus\widehat c`$. Initialize $`e_j`$ to $`|\ell_j|`$ where the incumbent disagrees with the hard observation and zero elsewhere. Let $`a_j=|\ell_j|-e_j`$. With $`B_0=0`$, introduce the potential

```math
\Phi(d)=B_0+\sum_{d_j=0}e_j+\sum_{d_j=1}a_j. \tag{25}
```

Initially $`\Phi(d)=D_8(c')`$.

Choose a support $`S`$ of a parity check or an XOR of checks such that $`\bigoplus_{j\in S}d_j=0`$. If a coordinate is fixed identically for both words it may be removed from the support. Choose $`i\in S`$ with $`e_j=0`$ at every other $`j\in S`$, and choose

```math
0\le\alpha\le e_i,\qquad
 \alpha\le a_j\quad(j\in S\setminus\{i\}).
```

Increase $`B_0`$ by $`\alpha`$, decrease $`e_i`$ by $`\alpha`$, and decrease each other $`a_j`$ on $`S`$ by $`\alpha`$. When $`d_i=0`$, the first decrease pays the increase in the floor. When $`d_i=1`$, even parity requires at least one other flipped position in $`S`$, paying the increase through its $`a_j`$. The potential cannot increase. Thus $`B_0`$ is a cumulative lower bound on disagreement throughout any sequence of valid reweightings. This bound can restrict the mass of unvisited alternatives without charging the same evidence twice.

**DATAC0 coset-invariant scoring.** The FreeDV DATAC0 configuration is profile 17, derived from parent graph 11 with $`(n,k)=(256,128)`$. Its 112 information bits and CRC-16 with polynomial `0x1021` and initialization `0xFFFF` form the parent systematic word.

A fixed CRC initialization makes the legal transmitted set an affine coset $`c_0+\mathcal{C}`$ of the homogeneous binary code, where $`\mathcal{C}`$ is obtained by differences between legal words. The source's analytic row construction and zero-initialized linear CRC syndrome calculations provide the corresponding linear difference constraints. For $`d\in\mathcal{C}`$ define

```math
\ell'_i=(-1)^{d_i}\ell_i,\qquad c'=c\oplus d.
```

Equation (2) immediately gives

```math
D_8(\ell',c')=D_8(\ell,c),\qquad
 A(\ell',c')=A(\ell,c). \tag{26}
```

The equality includes zero observations and preserves all magnitude-dependent normalization terms. A common sign-symmetric scaling and clipping rule commutes with this transformation.

This symmetry provides a way to organize calibration and test vectors without changing the score. Transfer of an empirical success probability additionally requires matching channel, search, tie, reference, and decision-event distributions.

**Empirical decision cells.** An internal calibrated cell binds the decoder configuration and operating regime. Its event $`T`$ includes the structural constraints, a unique winner, the reference and candidate requirements, a minimum null-evidence excess, and the applicable listed-rival margin. The specified margin is at least $`b+1`$ bits. Standalone `bobcat_verify` rejects externally requested cell verification.

Let $`l`$ lower-bound $`\Pr(T\mid H_1)`$ and let $`u`$ upper-bound the conditional probability of an incorrect decision within $`T`$. For $`\pi_0/\pi_1\le2^h`$ and null acceptance at most $`2^{-F}`$, the corresponding cell log-odds lower bound is

```math
Q_{\rm cell}=
 \log_2\left(\frac{(1-u)l}{ul+2^{h-F}}\right). \tag{27}
```

The implementation rounds conservatively in its fixed-point calculation. This is a bound on the specified decision event under the calibrated model.

The registry in `data/calibration.json` and generated `src/generated/cell_bounds.inc` contains 161 cells. There are 148 records with 3,000,000 trials and 13 with 18,000,000 trials, totaling 678,000,000 recorded $`H_1`$ trials. The generator `tools/gen_cells.py` uses outward Q48 Clopper–Pearson bounds with a Bonferroni allocation $`0.001/(2\cdot161)`$ [29]. These counts supersede the 153-cell, 534-million-trial description in the accompanying verification chapter for the purpose of reproducing this snapshot.

One concrete DATAC0 record, `0x37310079`, specifies 16 iterations, order zero, no CRC folding, $`F=20`$, $`b=8`$, $`L=2`$, unit Q16 scale, 32 reference bits, a minimum NP excess of 16384 Q16 units, and a minimum Q20 $`E_s/N_0`$ of 3807149. Its record contains 2,999,981 event occurrences in 3,000,000 trials and zero recorded incorrect decisions in that event. The stored Q48 lower and upper numerators are 281470568256001 and 1189922361. An implementation selecting a different iteration count, OSD order, or reference regime must establish eligibility for its own cell.

**Transactional verify-then-commit.** The staged payload is associated with a profile tag, generation, length, and verified outcome. A single-use ticket requires an accepted result, a winner within the candidate range, a finite posterior field, completed $`H_0`$ evaluation, passing null and posterior gates, completed structural checks, a tail bound, and absence of a tie.

The native commitment path in `src/core/commit.cpp` checks ticket activity, staging identity, exact byte count, profile, generation, destination capacity, and the associated report before performing the protected writes. A batch validates the required lanes before copying any protected result. Scratch may change during an unsuccessful operation. The transaction protects caller-visible payloads and reports.

### 5.2. Algorithmic Impact

Analytic score formation is linear in the number of observed bits per reconstructed template. The posterior fold is linear in the number of retained competitors. The Q16 correction requires a gap calculation, index selection, table access, and integer addition. The two arrays together span slightly more than 64 KiB.

The certified 64-candidate analytic verification workload reports a warm median of 208.424 ns, compared with 12,692.827 ns for the matched reference. The separate combined quantization and verification selector study reports 389.81 ns for scalar execution and 220.57 ns for AVX-512 GFNI (213.09 ns on AVX-512).

The certified null experiment records zero accepted packets, zero unverified commits across all 18 suites, and zero false acknowledgments in 3,145,728 dedicated `H0_vara_ack` attempts, totaling 150,994,944 trials. Section 9.3 describes the distribution of the trials. The conditional theorem gives a model-based false-alarm bound even when the number of observed failures is zero. A finite campaign cannot demonstrate a universally zero probability.

### 5.3. Downstream Application(s)

A weak-signal FT8 receiver can budget its time and frequency searches, check the joint LDPC and CRC constraints, and reject a plausible nearest word with insufficient evidence. A FreeDV DATAC0 receiver can use the registered operating point and the coset symmetry to construct reproducible calibration tests. An HF packet receiver can separate signal acquisition, candidate generation, and delivery to a higher protocol layer.

An aviation monitoring experiment can retain failed or ambiguous decodes for offline analysis without promoting them to operational track information. Applications involving safety-critical decisions require a separately validated system, channel model, operating procedure, and applicable certification. A successful FEC verification does not authenticate the sender.

### 5.4. Proved Theorems and Machine-Checked Formalizations

The `Verify` module contains twelve public theorems, IDs 31–42. The `Commit` module contributes three, IDs 62–64. The dual reweighting result is part of HF theorem 55 and has a separately audited auxiliary theorem, `dual_check_reweighting_lb`.

**(Lean #31) `llr_clamp_safe`.** For every allowed scale, normalized observations lie in $`[-32767,32767]`$, preserve zero and weak sign, and satisfy the specified signed 64-bit accumulation bounds. For at most 32,768 observations and eight visits, both the disagreement sum and its Q16 conversion fit in signed 64-bit arithmetic. The conservative product $`32768\cdot8\cdot32767\cdot256`$ is sufficient.

**(Lean #32) `logadd_table_encloses`.** For natural $`j,p,q`$ with $`j\le8192`$ and $`q \gt 0`$, the exact theorem includes the two implications

```math
\begin{align}
q^{256}\le2^jp^{256}
 &\ \Longrightarrow\
 2^{L_j}q^{65536}\le(q+p)^{65536}, \tag{28} \\
2^jp^{256}\le q^{256}
 &\ \Longrightarrow\
 (q+p)^{65536}\le2^{H_j}q^{65536}. \tag{29}
\end{align}
```

It further establishes the directed-gap versions using $`\lceil g/256\rceil`$ and $`\lfloor g/256\rfloor`$ and the small-tail inequality

```math
2^{32}p\le q\quad\Longrightarrow\quad
 q^{65536}\le(q+p)^{65536}<2q^{65536}.
```

The proof uses exact natural-number inequalities. The two tables' equal initial entries and one-unit separation at every positive index form part of the theorem.

**(Lean #33–35) Fold and posterior enclosure.** `lse_fold_sound` establishes a constructive nonempty rational scale witness and asserts that a list of individually enclosed nonnegative masses has its total enclosed by the directed lower and upper folds on every valid rational scale. The empty fold represents zero mass. `posterior_odds_monotone` proves that increasing winner mass and decreasing alternative mass cannot reduce posterior confidence. It also proves the cross-multiplied bound in (21).

`posterior_tail_conservative` supplies a ground witness and proves that a lower winner bound and upper null, rival and omitted bounds enclose the exact denominator in the prescribed order. The Q16 threshold implication establishes the exact integer-mass odds test and its error bound.

The auxiliary theorem `validQ16RatLogAddScale_canonical` supplies the canonical rational construction. For $`q=65536k+r`$, $`0\le r \lt 65536`$, its mantissa is a product of sixteen factors, using the pinned Q60 integer at a set bit of $`r`$ and $`2^{60}`$ at an unset bit, scaled by $`2^k/2^{960}`$. The relevant property is the proved rational enclosure and octave relation. The pinned constants are normative for that witness. A separate exact nearest-integer test of the comment describing the Q60 factors fails at zero-based indices 6, 8, 9, 12 and 14. This discrepancy does not change the table parity or the proved rational-scale validity. It precludes identifying every pinned factor with a correctly rounded transcendental root.

**(Lean #36–40) Statistical decision properties.** `forney_erasure_optimal` proves that, for a maximal candidate mass, the specified decision minimizes the scaled loss among the listed decisions and erasure. The strict comparisons on either side of $`W=2^bD_{\rm alt}`$ establish the preferred action. `np_likelihood_optimal` proves the finite likelihood-ratio test's power optimality among tests whose null mass does not exceed its own [27, 28].

`sign_mixture_null_mean` sums the exact rational template likelihood numerator over all binary sign vectors. Each normalized template has mean one, and a prior of total mass at most one gives a mixture mean at most one. `np_pfa_bound_log2` establishes the integer-mass union bound of Proposition 5.1 for a dominating statistic and arbitrary additional gates. `joint_check_no_double_credit` proves idempotence of a validity condition and equality of conditioned and bijectively folded winner and rival masses.

**(Lean #41) `decision_cell_posterior`.** Let $`Q_0 \gt 0`$ be the integer probability denominator, $`l_0 \gt 0`$ the event lower numerator, and $`u_0=u_m+u_w \lt Q_0`$ the omitted and listed-loss upper numerators. Given the formal prior, null, event, and conditional-loss hypotheses, the exact conclusion is

```math
W_{\rm wrong}2^F(Q_0-u_0)l_0
 \le W_{\rm correct}
       \left(2^Fu_0l_0+2^hQ_0^2\right), \tag{30}
```

where the joint masses use the theorem's common scaling. Equation (27) is its normalized form. The formal result assumes the bounds supplied to it. The process that estimates those bounds from channel trials is an additional statistical step.

**(Lean #42), (Lean #62–64) Commitment properties.** `verified_commit_required` proves that successful soft completion implies a valid ticket and every mandatory gate, a defined posterior, and the staged payload and report. `failure_no_store` establishes preservation of protected memory and its store trace on the modeled failure paths, including the ticket and batch refinements. `batch_commit_atomic` establishes rejection of an invalid batch without protected lane changes and the specified complete prefix writes and reports on success. The model expresses sequential transactional behavior. It makes no assertion of a single machine instruction or crash-persistent atomicity.

`ack_reference_sound` assumes that a matching trusted reference contains the sender's true payload. Successful ACK output then implies a corresponding verified ticket, matching session and sequence, payload equality, and a 16-byte encoded acknowledgment store. The trusted-reference premise is essential.

### 5.5. Broad Parametric and Hardware Generalizations

The same decision architecture admits other sign models when the per-look statistic retains a justified conditional expectation bound. Colored-noise demappers may use independent reference observations or an explicitly calibrated joint likelihood. Nonuniform message priors may replace $`1/M`$, provided their total mass is bounded and their selection is accounted for in the null analysis.

For $`q`$ fractional log bits, table spacing $`2^{-p}`$ bits, and a maximum tabulated gap $`G`$, construct directed arrays with $`G2^p+1`$ entries when this quantity is integral. Prove the respective cross-multiplied integer inequalities and a tail bound before replacing the Q16 construction. Coarser tables reduce memory and generally increase interval width. A hierarchical table or a polynomial bound requires a new directed-rounding argument.

Tickets can be implemented using generation-tagged descriptors, double-buffered DMA destinations, FPGA validity registers, or exclusive software staging. A multi-core implementation requires an explicit synchronization protocol for publication. Independent Hamming, BCH, CRC, LDPC, convolutional and RS engines may share a verifier when their wire reconstructions, prior counts, and omitted mass bounds satisfy the common contract.

## 6. [INV-B4] Short-Degree Tie-Safe LDPC Min-Sum SIMD Shuffle Partitions and Incremental Redundancy / Chase HARQ

### 6.1. The Innovation

The first component computes the minimum magnitude excluding each check-node edge through disjoint SIMD lane groups. The second preserves the likelihood of individual observations while combining repeated and incremental transmissions of a systematic quasi-cyclic mother code.

**Layered normalized min-sum.** Let $`T_v`$ be the current variable total and $`e_{cv}`$ the outgoing message previously stored at check $`c`$. For a row, form

```math
x_v=T_v-e_{cv},\qquad
 a_v=\min(127,|x_v|),\qquad
 s_v={\bf 1}\{x_v<0\}. \tag{31}
```

The outgoing calculation is

```math
\begin{align}
m_v&=\min_{u\in\mathcal{N}(c)\setminus\{v\}}a_u, \tag{32} \\
e'_{cv}&=(-1)^{\bigoplus_{u\ne v}s_u}
        \left\lfloor\frac{\nu m_v}{8}\right\rfloor,
 \qquad \nu\in\{6,7\}, \tag{33} \\
T'_v&=x_v+e'_{cv}. \tag{34}
\end{align}
```

The total update retains the unclipped difference. The CCSDS TC128/256/512 normalization is $`6/8`$, and the other documented families use $`7/8`$. The ordinary channel initialization uses the rounded Q8-to-Q3 conversion followed by the 127 cap. Fixed-one shortening positions have the strong negative pin $`-16384`$.

**Eight-lane partition.** The ARMv8.0-A NEON short-check specialization covers degrees four through eight. Place active magnitudes in lanes $`0,\ldots,d_c-1`$. Assign 65535 to inactive unsigned magnitude lanes and zero to their sign contributions. For each active lane $`i`$, define

```math
\begin{align}
P_1(i)&=\{i\oplus1\}, \\
P_2(i)&=\{i\oplus2,i\oplus3\}, \\
P_4(i)&=\{i\oplus4,i\oplus5,i\oplus6,i\oplus7\}. \tag{35}
\end{align}
```

These are disjoint and cover the seven lanes other than $`i`$. Consequently

```math
m_i=\min\left(
 a_{i\oplus1},
 \min_{j\in P_2(i)}a_j,
 \min_{j\in P_4(i)}a_j\right). \tag{36}
```

The construction can use reversal within 32-bit groups for siblings, a pair reduction followed by reversal within 64-bit groups for the opposite pair, and a four-lane half exchange for the opposite half. A reduction of signs and exclusion of the current sign gives the required output parity.

**Proposition 6.1 (Tie-safe exclusion).** Equation (36) returns the exact minimum of the other active magnitudes for every assignment of magnitudes, including repeated minima.

*Proof.* XOR by a fixed lane index permutes the eight lane labels. The sets in (35) are the images of the disjoint sets $`\{1\}`$, $`\{2,3\}`$, and $`\{4,5,6,7\}`$. Their union excludes only the current lane. Inactive lanes carry an element greater than every active magnitude. Repeated minima therefore survive whenever at least one occurrence remains outside the excluded lane. ∎

For example, with active magnitudes $`(3,3,7,11)`$ the excluded minimum at each position is 3. An algorithm using the smallest *distinct* second value would set an erroneous minimum on the selected first occurrence. A conventional two-minimum implementation is correct when it retains multiplicity.

The generated adjacency records for the 16 parent graphs have distinct variable columns within each row. The row update therefore writes distinct variable locations after gathering its input totals. The layered schedule retains dependencies between successive rows. The exclusion identity establishes within-row symmetry. It does not make every ordering of different check rows equivalent.

**Graph families.** The LDPC interface comprises 16 parent specifications and six FreeDV projections. The parents include FT8, MSK144 variants, FST4/FST4W, CCSDS TC128, TC256 and TC512, and the HRA and Codec2 families. The projections include DATAC0, DATAC1, DATAC3, DATAC4, DATAC13, and the 2020 configuration.

FT8 uses an $`(174,91)`$ parent graph, 83 checks and 522 edges. Row degrees are six or seven. Its 77 information bits have a CRC-14 using `0x2757`, zero initialization and the specified five padding zeros. The all-zero message is rejected. The optional folded construction composes the CRC generator with the LDPC generator to obtain 77 generating rows for the supported message subset.

The normal iteration range is 1–32, with default 25. When enabled, OSD rescue can use the final posterior magnitudes to prioritize independent columns. It evaluates candidates on the original canonical channel evidence. The rescue configuration reserves at least two looks. The order-three restricted search on applicable profiles includes the $`\binom{32}{3}=4960`$ triples of the 32 weakest pivots. TC128 also permits complete order-three search.

**Open BHF1 mother code.** Let $`k\in\{128,256,512,1024,2048\}`$ and $`Z=k/8`$. The 48-bit header is serialized most significant bit first with fields of widths

```math
2,\ 2,\ 16,\ 16,\ 3,\ 3,\ 3,\ 3
```

for version $`01`$, kind, session, sequence, lift, rate, redundancy version, and repeat number. A control word appends CRC-16 `0x1021` with initialization `0xFFFF` and is encoded by the $`K=9`$ circular code or the eBCH$`(128,64)`$ control code. The mother systematic data block contains the data header with redundancy and repeat fields zero, $`k-80`$ payload bits, and the CRC-32C polynomial `0x1EDC6F41`.

Index eight systematic blocks by $`u_{i,t}`$ and 24 parity blocks by $`p_{r,t}`$. Set $`p_{-1,t}=0`$ and compute

```math
p_{r,t}=p_{r-1,t}\oplus
    \bigoplus_{j=0}^{2}
       u_{(r+d_j)\bmod8,\,(t+s_{r,j})\bmod Z}. \tag{37}
```

Use offsets $`(0,1,3)`$ for rows 0–7, $`(0,2,5)`$ for rows 8–15, and $`(0,3,7)`$ for rows 16–23. The following shift triples reproduce `kQcShifts` in `src/vara_hf/engine.cpp`.

**Table 4:** BHF1 quasi-cyclic shift triples before reduction modulo $`Z`$.

| $`r`$ | $`s_0`$ | $`s_1`$ | $`s_2`$ | $`r`$ | $`s_0`$ | $`s_1`$ | $`s_2`$ | $`r`$ | $`s_0`$ | $`s_1`$ | $`s_2`$ |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 0 | 206 | 194 | 102 | 8 | 206 | 48 | 171 | 16 | 153 | 207 | 28 |
| 1 | 204 | 88 | 135 | 9 | 11 | 145 | 250 | 17 | 165 | 167 | 192 |
| 2 | 171 | 253 | 96 | 10 | 99 | 176 | 120 | 18 | 64 | 216 | 102 |
| 3 | 12 | 111 | 152 | 11 | 72 | 80 | 59 | 19 | 97 | 27 | 104 |
| 4 | 246 | 163 | 90 | 12 | 185 | 108 | 149 | 20 | 89 | 71 | 247 |
| 5 | 132 | 126 | 161 | 13 | 216 | 26 | 6 | 21 | 174 | 168 | 100 |
| 6 | 82 | 124 | 145 | 14 | 74 | 252 | 28 | 22 | 128 | 122 | 192 |
| 7 | 125 | 27 | 146 | 15 | 226 | 111 | 217 | 23 | 155 | 237 | 172 |

The parity serialization order is

```math
7,3,5,1,6,2,4,0,8,9,\ldots,23.
```

The cumulative parity lengths are

```math
D=\left(\left\lceil k/7\right\rceil,
          \left\lceil k/3\right\rceil,k,2k,3k\right). \tag{38}
```

For rate index $`q\in\{0,\ldots,4\}`$, redundancy version zero sends all systematic bits and the serialized parity interval $`[0,D_q)`$. For $`1\le j\le4-q`$, version $`j`$ sends systematic interval $`[(j-1)k/4,jk/4)`$ and parity interval $`[D_{q+j-1},D_{q+j})`$.

**Table 5:** Pinned parity-prefix lengths and mother dimensions.

| $`k`$ | $`Z`$ | $`D_0`$ | $`D_1`$ | $`D_2`$ | $`D_3`$ | $`D_4`$ |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 128 | 16 | 19 | 43 | 128 | 256 | 384 |
| 256 | 32 | 37 | 86 | 256 | 512 | 768 |
| 512 | 64 | 74 | 171 | 512 | 1024 | 1536 |
| 1024 | 128 | 147 | 342 | 1024 | 2048 | 3072 |
| 2048 | 256 | 293 | 683 | 2048 | 4096 | 6144 |

**Combining and replay.** A session begins at $`(\mathrm{rv},\mathrm{rep})=(0,0)`$. A legal successor increments the repeat within the current version, up to repeat three, or increments the version by one and sets the repeat to zero. The controller checks the session, sequence, rate, lift, look budget, observation coordinates, and transition before updating persistent state. The prescribed policy floors include $`F\ge24`$, $`b\ge20`$ and

```math
L\ge
 \begin{cases}8(5-q),&k=128,\\4(5-q),&k>128.\end{cases}
```

Let $`\mathcal{O}`$ contain all accepted individual observations $`(j,\ell)`$ at mother coordinates $`j`$. Store

```math
S_j=\sum_{(i,\ell)\in\mathcal{O},\,i=j}\ell,\qquad
 A_{\rm abs}=\sum_{(j,\ell)\in\mathcal{O}}|\ell|.
```

Accumulate the per-observation normalizer terms separately. The exact sufficient-statistic identity is

```math
2D_8(c)=A_{\rm abs}-\sum_j(-1)^{c_j}S_j. \tag{39}
```

The normalizer and absolute-sum term retain evidence lost by replacing all observations at a coordinate with the magnitude of their net sum. For example, equal and opposite observations give $`S_j=0`$ while their combined absolute magnitude remains positive.

### 6.2. Algorithmic Impact

A check of degree $`d_c`$ requires $`O(d_c)`$ scalar work using two minima with multiplicity. The short vector path produces all excluded minima through fixed shuffle and reduction operations on eight lanes. The numerical output is independent of which equal minimum a scalar selection would have chosen.

The maximum variable degree in the checked parent adjacency records is 54. Since each message belongs to $`[-127,127]`$, an ordinary variable total is bounded in absolute value by $`127+54\cdot127=6985`$. With the fixed-one pin, the combined enclosing range becomes

```math
-23242\le x_v,T'_v\le6985. \tag{40}
```

Signed 16-bit total storage therefore suffices for these graphs. The message storage itself can use signed bytes.

Each systematic position participates in at most eight observation visits under the HARQ schedule, and each parity position in at most four. Hence $`|S_j|\le8\cdot32767=262136`$. The implementation uses 32-bit sums. Its persistent storage size is $`512+32k`$ bytes, including 16,896 bytes at $`k=512`$ and 66,048 bytes at $`k=2048`$.

The certified FT8 25-sweep workload has warm median latency $`1.492\,\mu\mathrm{s}`$ ($`1{,}492.094`$ ns). FT8 with order-two rescue measures $`2.067\,\mu\mathrm{s}`$ ($`2{,}066.822`$ ns). DATAC0 order two measures $`2.864\,\mu\mathrm{s}`$ ($`2{,}864.467`$ ns), and the two-version $`k=512`$ HARQ workload measures $`53.432\,\mu\mathrm{s}`$ ($`53{,}431.917`$ ns). In the paired sensitivity campaign, FT8 BP plus order-three rescue improves the fitted 1% FER crossing by 0.60 dB relative to BP-25. The corresponding FreeDV DATAC0 order-two comparison gives 1.14 dB. These values describe the stated decoder configurations.

### 6.3. Downstream Application(s)

FT8 and related weak-signal receivers can apply layered decoding repeatedly across candidate time-frequency cells. The specified within-check behavior is particularly useful at low precision, where equal magnitudes occur frequently. FreeDV receivers can restore shortened positions, apply the parent graph, and evaluate outer constraints on the projected wire frame.

An open packet-radio link can send a high-rate initial BHF1 packet, repeat a version when additional energy is needed, or transmit new parity intervals after unsuccessful decoding. The same receiver architecture can serve a bespoke BLE-adjacent sensor protocol or a LoRa-class low-power packet experiment with a negotiated outer HARQ scheme. Such a use requires a corresponding transmitter and framing agreement. The architecture supplies no implied change to the standard BLE or LoRa physical layer.

### 6.4. Proved Theorems and Machine-Checked Formalizations

Seven public `HF` theorems directly concern the LDPC and HARQ construction. The eighth, ID 56, concerns pilot normalization.

**(Lean #54) `ldpc_systematic_kernel`.** For a binary parity-check partition $`H=[H_s\mid H_p]`$ with a two-sided inverse for $`H_p`$ and mutually inverse coordinate permutations, the systematic generator has independent systematic columns, the check has independent parity columns, $`GH^\top=0`$, the encoder is injective, and its image equals $`\ker H`$. The proof solves the parity equations and transports the result through the coordinate permutation.

The theorem additionally checks the parent ID list $`1,\ldots,16`$, parameter inequalities, both TC128 inverse products, its pinned generator-row fixture, and the TC128 kernel equality. It verifies the six projection IDs 17–22, their parent dimension relations, and the generic restore/project equivalence for fixed-one shortening. The generic inverse assumptions remain explicit for other graph instances.

**(Lean #55) `minsum_layer_bounded`.** For degree at least two, the two-minimum update equals explicit exclusion of the current edge, including ties. For a positive scale denominator and numerator no larger than the denominator, the clipped message lies in $`[-127,127]`$. When every difference already belongs to that interval, the clipped and corresponding unclipped calculations agree. Replacing an edge preserves

```math
T'_v=\ell_{\rm ch}+\sum_c e'_{cv}.
```

The theorem proves the degree-16 and degree-54 bounds, and a signed 16-bit enclosure through degree 129 under its specified channel-pin hypotheses. It also proves the parity and potential properties of (25), including the masked XOR-of-checks case. Proposition 6.1 supplies the lane-partition refinement for the disclosed eight-lane implementation.

**(Lean #57) `qc_systematic_unique`.** For any specified 24 shift triples, the parity recurrence in (37) satisfies the modeled checks. When $`Z \gt 0`$, any other parity array satisfying the same checks agrees at every valid coordinate. Induction on the row index proves uniqueness.

**(Lean #58) `qc_lifts_no_four_cycles`.** For each of the five pinned lifts, two distinct check nodes cannot share two distinct variable neighbors. The first transmitted parity block, row 7, has weight-three responses to all systematic unit vectors, and these responses are pairwise distinct. The theorem establishes

```math
\operatorname{wt}(u)>0\quad\Longrightarrow\quad
 \operatorname{wt}(u)+\operatorname{wt}(p_7)\ge4. \tag{41}
```

For systematic weight one the parity response has weight three. For weight two, distinct weight-three columns have a nonzero even-weight sum. For weight three, an odd number of odd-weight columns has odd total parity. Higher systematic weights already meet the bound. Since $`D_0\ge Z`$, the first version includes this complete parity block.

**(Lean #59) `ir_prefix_nested`.** The parity-row permutation is an involution and a bijection. The five prefix lengths equal the pinned table, increase strictly, and terminate at $`3k`$. For every allowed rate, the parity intervals are nonempty, contiguous, disjoint, and exhaust the mother parity. The four systematic quarter intervals similarly partition the systematic coordinates.

**(Lean #60) `harq_merge_likelihood`.** For every reachable state in the formal combining system, the coordinate visit counts and sums equal the folds of the accepted observation list. The absolute total and normalization offset equal their respective list folds. The theorem proves the eight/four visit caps, the signed bound 262136, and identity (39) for every mother-word candidate.

**(Lean #61) `harq_replay_no_change`.** A non-successful combine step preserves the original state. The specified invalid session, sequence, length, rate, budget, duplicate coordinate and round conditions imply rejection. Replay, regression, an invalid initial round, or a skipped transition cannot mutate the state. The acknowledgment property is separately established by the conditional theorem 64 described in Section 5.4.

### 6.5. Broad Parametric and Hardware Generalizations

For a vector width $`W=2^a`$, replace the three groups in (35) by

```math
P_{2^j}(i)=
 \{i\oplus t:2^j\le t<2^{j+1}\},\quad 0\le j<a.
```

These groups partition all other lanes. Larger checks can use blockwise minima and an exclusive reduction across blocks. Inactive lanes require a neutral magnitude and even sign contribution.

A normalized min-sum realization can replace $`\nu/8`$ by a rational $`\alpha\in[0,1]`$. An offset realization can use $`\max(m_i-\beta,0)`$ for $`\beta\ge0`$, or a combined normalized-offset rule. These extensions retain an analogous magnitude enclosure if the output never exceeds the original minimum. Their decoding statistics require independent validation. The pinned short-check kernel uses the normalized rule in (33).

Flooding, layered, residual-priority, or graph-colored scheduling can be implemented when dependency handling is specified. Simultaneous rows require disjoint variable ownership or an explicit merging protocol. FPGA and ASIC designs can bank messages by the lifted circulant index. GPU designs can use per-check warp reductions and synchronize between dependent layers.

For arbitrary systematic lifts, define a parity permutation and increasing cumulative puncture lengths. Check the lifted incidence relations before transferring a cycle-length or minimum-distance claim. HARQ designs with additional repeats, narrower sums, or different quarter partitions must rederive visit caps, accumulator width, and the total look budget.

## 7. [INV-B5] Unified Clean-Room Short-Block, OSD, Golay, TC128, POCSAG, ADS-B, and RS1B Decoding

### 7.1. The Innovation

The short-block architecture reuses the canonical evidence and commitment contract across algebraic correction, exact short-code search, syndrome trellises, ordered statistics decoding (OSD), and field-transported Reed–Solomon engines. Wire reconstruction precedes the final soft decision. Hard bounded-distance interfaces retain their explicit algebraic acceptance boundaries.

**Cyclic and extended profiles.** For a binary generator polynomial $`g`$ of degree $`r`$, write

```math
\operatorname{cyc}(m,g)=
 x^rm(x)+\operatorname{rem}(x^rm(x),g(x)).
```

The transmitted integer representation lists high-degree bits first. The operator $`\operatorname{ext}`$ appends the even-parity extension as the least significant bit.

**Table 6:** Short-block wire constructions in the reference implementation.

| Profile | $`k\to n`$ | Polynomial | Additional construction and decoding |
| :--- | :--- | :--- | :--- |
| M17 Golay | $`12\to24`$ | `0xC75` | Cyclic 23-bit core and even extension, radius three, Turyn soft ML |
| POCSAG31 | $`21\to31`$ | `0x769` | Radius two, natural-order syndrome trellis |
| POCSAG32 | $`21\to32`$ | `0x769` | Even extension, radius two, permuted syndrome trellis |
| BT15 | $`10\to15`$ | `0x35` | Radius one, reduced trellis |
| BT HEC | $`10\to54`$ | `0xA7` | UAP-seeded eight-bit HEC and triple repetition |
| TC63 | $`56\to64`$ | `0xC5` | Seven inverted checks and filler, radius one |
| P25 NID | $`16\to64`$ | `0xCD930BDD3B2B` | Legal DUID subset and DUID-dependent parity, radius eleven |
| DMR QR16 | $`7\to16`$ | `0x139` | Even extension, radius two, 128-word soft search |

The P25 legal DUID values are $`0,3,5,7,10,12,15`$, yielding $`7\cdot2^{12}=28672`$ permitted words. The additional parity flag is one at DUID 5 or 10. POCSAG soft paging uses the first 32 aligned reference observations for sync word `0x7CD215D8` and allows at most two hard disagreements. The extended M17 encoder maps message one to `0x0018EB`.

The underlying cyclic Golay $`(23,12)`$ construction has minimum distance seven by enumeration of its generated nonzero words. The exposed M17 profile uses the extended $`(24,12,8)`$ code. The 23-bit core is useful for specifying the extension and for prospective punctured variants.

**Turyn decomposition and soft Golay decoding.** In integer bit positions, with wire position $`23-i`$ corresponding to integer bit $`i`$, use

```math
\begin{aligned}
A_0&=(0,1,3,5,6,7,11,12),\\
 A_1&=(2,9,19,16,8,4,14,13),\\
 A_2&=(10,17,20,21,15,23,22,18).
\end{aligned}
```

Let $`H`$ and $`T`$ be the binary spans of the byte bases

```math
\begin{aligned}
H&=\operatorname{span}_{\mathbb{F}_2}\{\texttt{0x1B},\texttt{0x2D},\texttt{0x4E},\texttt{0x87}\},\\
 T&=\operatorname{span}_{\mathbb{F}_2}\{\texttt{0x1E},\texttt{0x2B},\texttt{0x47},\texttt{0x8D}\}.
\end{aligned}
```

Every M17 word has the unique octet representation

```math
(t\oplus a,\ t\oplus b,\ t\oplus a\oplus b),
          \qquad t\in T,\quad a,b\in H. \tag{42}
```

Both spaces contain `0xFF`. Modding out the all-ones vector leaves eight representatives in each space. Complementing the three octets independently realizes the three discarded binary degrees of freedom. If the octet complement controls are $`u_0,u_1,u_2`$, the corresponding complement controls for $`t,a,b`$ are

```math
u_0\oplus u_1\oplus u_2,\qquad
 u_1\oplus u_2,\qquad u_0\oplus u_2.
```

For an octet vector $`v`$, define the signed correlation $`S_r(v)=\sum_{j=0}^7(-1)^{v_j}\ell_{23-A_r[j]}`$. For each of the $`8^3=512`$ quotient triples, the best independent complements give the sum of three absolute correlations. Thus

```math
\begin{align}
2D_{8,\min}
 &=\sum_i|\ell_i|-\max_{\bar t,\bar a,\bar b}
 \bigl(
 |S_0(\bar t\oplus\bar a)|
 +|S_1(\bar t\oplus\bar b)| \\
&\hspace{40mm}
 +|S_2(\bar t\oplus\bar a\oplus\bar b)|
 \bigr). \tag{43}
\end{align}
```

The correlations can be formed with eight length-eight Walsh transforms for each of the three octets. A zero correlation leaves both complement choices available for the tie analysis.

**Reduced syndrome trellises.** Let $`h_i`$ be the parity-check column for wire coordinate $`i`$. At cut $`i`$ retain precisely the syndromes in

```math
\mathcal{S}_i=
 \operatorname{span}(h_0,\ldots,h_{i-1})\cap
 \operatorname{span}(h_i,\ldots,h_{n-1}). \tag{44}
```

Starting at zero, the transition labeled $`b`$ sends syndrome $`s`$ to $`s\oplus bh_i`$. A path survives only when its next syndrome lies in the next cut. The final syndrome is zero. Min-sum recursion produces a minimum-cost admissible word. A corresponding sum-product recursion can enclose the full partition mass.

For POCSAG31, set $`h_i=x^{30-i}\bmod\texttt{0x769}`$. For POCSAG32 use the 31 columns $`2h_i+1`$ and the final column 1. For BT15 the columns are $`x^{14-i}\bmod\texttt{0x35}`$. The zero-based column permutations in `tools/gen_short_codes.py` are

```math
\begin{aligned}
\pi_{\rm P32}={}&(7,31,16,30,26,11,18,28,3,17,12,2,24,23,8,13,\\
                 &21,5,10,20,27,15,25,9,4,1,22,29,19,14,6,0),\\
 \pi_{\rm BT15}={}&(13,14,5,0,10,1,8,7,11,6,12,9,3,2,4).
\end{aligned}
```

Apply the permutations to both observations and columns, then invert the permutation for the reconstructed word. TC63 uses its natural order and groups 128 syndrome labels into sixteen groups of eight for low-bit XOR shuffles.

A second useful implementation distinction concerns the count of trellis operations. Let $`r`$ be the full column rank and set

```math
p_i=\operatorname{rank}(h_0,\ldots,h_{i-1}),\qquad
 q_i=\operatorname{rank}(h_i,\ldots,h_{n-1}).
```

The Lean definition `syndromeCutSectionEdges` evaluates

```math
E_{\rm Lean}=\sum_{i=0}^{n-1}2^{p_{i+1}+q_i-r}. \tag{45}
```

An explicit count of admissible bit-labeled transitions instead gives

```math
E_{\rm bit}=\sum_{i=0}^{n-1}2^{1+p_i+q_{i+1}-r}. \tag{46}
```

To derive (46), consider the kernel of $`(s,b,t)\mapsto s+bh_i+t`$ over the prefix span, a single bit, and the suffix span after coordinate $`i`$. The domain has dimension $`p_i+1+q_{i+1}`$ and its image has rank $`r`$. Each kernel member is one admissible labeled transition.

**Table 7:** Reproducible distinction between the formal section statistic
and explicit transition counts for the generated permutations.

| Profile | $`E_{\rm Lean}`$ | $`E_{\rm bit}`$ | Difference |
| :--- | :--- | :--- | :--- |
| POCSAG32 | 14,972 | 21,756 | 6,784 |
| BT15 | 220 | 316 | 96 |

The source prose uses the first column as an edge count. Equations (45) and (46) state exactly which quantity is machine-checked and which counts both bit labels explicitly.

**Ordered statistics decoding.** For a full-row-rank $`G\in\mathbb{F}_2^{k\times n}`$, the custom interface admits $`1\le k \lt n\le512`$, $`k\le128`$. Scan columns in nonincreasing reliability order, retaining linearly independent pivots. Row reduction produces an invertible transformation $`U`$ and

```math
G'=UG,\qquad G'[:,I]=I_k,\qquad m=vU. \tag{47}
```

Here $`v`$ is the assignment of pivot bits and $`m`$ the original message. The most reliable independent positions (MRIP) maximize the total reliability among column bases.

Form the hard pivot assignment $`v_0`$ and enumerate $`v=v_0\oplus e`$ in increasing shells $`\operatorname{wt}(e)=j`$. The complete order-$`q`$ count is

```math
N(k,q)=\sum_{j=0}^q\binom{k}{j}. \tag{48}
```

A reflected fixed-weight Gray enumeration allows a candidate update by XORing the generator rows corresponding to the changed pivots. The scoring remains on the original wire observations. The ordinary supported orders are zero through three, with the applicable order-two restriction for larger dimensions, including $`k \gt 101`$.

The built-in profiles include QR1H $`(208,72)`$, the binary image of RS$`(26,9)`$, QR2H $`(352,128)`$ from RS$`(44,16)`$, IL2P15 $`(120,104)`$ from RS$`(15,13)`$, and eBCH$`(128,64)`$. The eBCH construction uses the $`\mathbb{F}_{2^7}`$ modulus `0x89`, roots with exponents 1 through 20, a degree-63 generator `0xA1AB815BC7EC8025`, and an overall parity extension.

Let the pivot observation magnitudes in increasing order be $`a_1,\ldots,a_k`$. After complete shells through $`q \lt k`$, every unvisited word has cost at least

```math
B_q=\sum_{i=1}^{q+1}a_i. \tag{49}
```

This follows from the identity pivot submatrix in (47). If the best observed admissible word has cost at most $`B_q`$, it is globally minimum cost. Strict inequality and a unique visited winner certify global uniqueness. The omitted mass can be bounded using the number of unvisited words and the same cost floor. A truncated search with incomplete shells must separately cover the unvisited portion of the current shell.

**TC128.** The CCSDS TC128 parity-check matrix has four block rows and eight block columns of size 16. In the following array a dash denotes a zero block, an integer denotes the corresponding circulant shift, and a sum denotes an XOR of two shifted identity matrices.

```math
\begin{array}{c|cccccccc}
 &0&1&2&3&4&5&6&7\\ \hline
0&0+7&2&14&6&-&0&13&0\\
1&6&0+15&0&1&0&-&0&7\\
2&4&1&0+15&14&11&0&-&3\\
3&0&1&9&0+13&14&1&0&-
\end{array}
```

A shift $`s`$ selects within-block coordinate $`(t+s)\bmod16`$. Writing $`H=[H_s\mid H_p]`$, systematic encoding solves $`H_pp=H_su`$ over $`\mathbb{F}_2`$. The first parity row of the resulting systematic generator, packed most significant bit first, is `0x0e69166bef4c0bc2`. This fixture distinguishes TC128 from the different eBCH$`(128,64)`$ construction.

**Mode S surveillance words.** The Mode S $`(112,88)`$ linear code uses the degree-24 generator `0x1FFF409`. The receiver computes one syndrome column per wire coordinate. A single error or a pair can be localized by its syndrome when the stated bounded-distance assumptions apply.

In polynomial exponent coordinates ($`\sum_{i\in S} x^i\bmod g_{\mathrm{ModeS}}(x)`$), the zero-based exponent support

```math
S_{\mathrm{exp}}=\{0,1,34,57,81,107\} \tag{50}
```

has zero syndrome and weight six; because serialized 112-bit Mode S frames place degree-$`i_{\mathrm{exp}}`$ at MSB-first wire bit index $`i_{\mathrm{wire}}=111-i_{\mathrm{exp}}`$, (50) corresponds to sorted MSB-first wire bit positions $`S_{\mathrm{wire}}=\{4,30,54,77,110,111\}`$. Dividing $`S_{\mathrm{exp}}`$ into the two exponent triples $`\{0,1,34\}`$ and $`\{57,81,107\}`$ gives equal 24-bit syndrome $`\texttt{0x383603}`$ (wire triples $`\{77,110,111\}`$ and $`\{4,30,54\}`$). Taking either triple as a received word places it at Hamming distance three from both zero and the weight-six codeword, so no decoder can guarantee correction of every three-error pattern.

The reference ADS-B repair mode is explicitly experimental and opt-in. It restricts the applicable DF17 and DF18/CF0 syntax, uses stronger policy floors including $`F=24`$ and $`b=10`$, and supports restricted search using weak coordinates or contiguous erasure windows. The implementation's contiguous search range is 1–16 positions. The algebraic independence result extends to 24. The experimental repair and track-related restrictions warrant separate consideration in any receiver evaluation.

**RS1B field transport.** The implemented RS1B engine operates on one-byte symbols. It supports conventional polynomial bases modulo `0x11D`, `0x12D`, and `0x187`, together with the CCSDS dual basis for `0x187`. An internal multiplication representation uses `0x11B`. In the CCSDS polynomial field, for $`\alpha=\texttt{0x02}`$, the dual byte has bit $`j`$ given by

```math
b_j=\operatorname{Tr}_{\mathbb{F}_{2^8}/\mathbb{F}_2}
       \left(x\alpha^{117(7-j)}\right),\qquad 0\le j<8. \tag{51}
```

For a packed matrix $`M`$, output bit $`i`$ is the parity of the input byte AND the byte extracted at shift $`56-8i`$. The source's forward and reverse affine matrices have zero additive constant.

**Table 8:** Exact field transport constants from
`src/rs1b/field.cpp`. All entries are hexadecimal.

| Wire representation | To `11B` | From `11B` | Image of polynomial $`\alpha`$ |
| :--- | :--- | :--- | :--- |
| `11D` polynomial | `ffaacc88f0a0c080` | `ffaacc88f0a0c080` | `03` |
| `12D` polynomial | `ef18a8fa08980cf0` | `4b98501012368622` | `09` |
| `187` polynomial | `9f829abc34466cb8` | `8dfe88e4e27a56fc` | `27` |
| `187` dual | `f7fbd03d910e678e` | `5123cccfe1bb45a0` | `27` |

The packed identity matrix is `0x0102040810204080`. With $`\phi_s`$ the forward map for wire representation $`s`$, transport from $`s`$ to $`t`$ is $`\phi_t^{-1}\phi_s`$. It preserves addition, multiplication, and the representation-specific unit.

The non-GFNI arithmetic includes the composite tower

```math
K_4=\mathbb{F}_2[t]/(t^4+t+1),\qquad
 K_8=K_4[u]/(u^2+u+t^3). \tag{52}
```

The native `0x11B` Cantor subspace tables use the ordered basis

```math
\texttt{0x01},\texttt{0xBC},\texttt{0x5C},\texttt{0x0C},
 \texttt{0xAE},\texttt{0x5A},\texttt{0x0E},\texttt{0x84}.
```

For an index $`i`$, XOR the basis bytes selected by the bits of $`i`$ to form $`\omega_i`$. The corresponding subspace evaluation iterates $`x\mapsto x^2+x`$. This gives a reproducible basis for the native Cantor and Lin–Chung–Han-style evaluation tables [41, 42].

**Cyclic Reed–Solomon decoding.** For $`n\le255`$, redundancy $`r=n-k`$, and $`\gcd(\mathrm{prim},255)=1`$, define

```math
\beta=\alpha^{\mathrm{prim}},\quad
 X_j=\beta^{n-1-j},\quad
 \rho_i=\beta^{\mathrm{fcr}+i},\quad
 S_i=\sum_{j=0}^{n-1}y_jX_j^{\mathrm{fcr}+i}. \tag{53}
```

Systematic encoding divides the shifted message polynomial by $`\prod_{i=0}^{r-1}(x-\rho_i)`$ and appends its remainder. A leading zero shortening prefix leaves the parity unchanged.

For a set of $`e`$ erasures form

```math
\Gamma(z)=\prod_{j\in E}(1-X_jz),\qquad
 S(z)=\sum_{i=0}^{r-1}S_iz^i.
```

Multiply by $`\Gamma`$, truncate modulo $`z^r`$, and discard the first $`e`$ coefficients. The remaining modified sequence cancels the declared-erasure contributions. Berlekamp–Massey produces the unknown-error locator $`C(z)`$. With

```math
\Lambda(z)=\Gamma(z)C(z),\qquad
 \Omega(z)=S(z)\Lambda(z)\bmod z^r,
```

evaluate the Chien roots and recover the error magnitudes as

```math
\Delta_j=X_j^{1-\mathrm{fcr}}\,
          \frac{\Omega(X_j^{-1})}{\Lambda'(X_j^{-1})}. \tag{54}
```

The characteristic-two sign convention is implicit. A shared nonzero scaling of $`\Lambda`$ and $`\Omega`$ cancels in (54). This permits inversion-free recurrence updates. For the specified fast packing with $`r\le32`$ and locator degree at most 16, the evaluator and locator fit a 49-byte record.

With $`t`$ errors outside the erasure set, unique correction is guaranteed under

```math
2t+e\le r. \tag{55}
```

The CCSDS transport to `0x11D` maps polynomial `0x02` in `0x187` to `0x34`, which equals $`\texttt{0x02}^{106}`$ in the destination field. Consequently the CCSDS root step 11 becomes $`11\cdot106\bmod255=146`$. The ability to transport field elements does not permit retaining an arbitrary incompatible root step.

**Soft Reed–Solomon search and optical headers.** The 64-lane GMD/Chase schedule uses the following divisions.

1. Lanes 0–15 add $`\lfloor i\min(30,r-e)/15\rfloor`$ of the least reliable available symbols to the erasure set.
2. Lanes 16–47 apply the 32 reflected Gray subsets of the weakest bit of each of the five weakest available distinct symbols.
3. Lanes 48–63 erase $`\min(4,r-e)`$ additional weak symbols and apply the sixteen Gray subsets on the next four available symbols.

Sparse syndrome deltas allow the hypotheses to share an initial syndrome calculation. Recovered words are deduplicated, checked, and scored against the transmitted bit representation. The separate binary erasure procedure can solve a restricted linear system on erasures. The documented RS$`(155,125)`$ glare configuration has a $`240\times1240`$ binary check image, allows up to 192 erased bits, and retains at least 48 residual check dimensions under its independence requirements.

QR format decoding enumerates the 32 five-bit values using polynomial `0x537` and mask `0x5412`. QR version decoding enumerates the 34 values from 7 through 40 using polynomial `0x1F25`. Two observed copies can be scored jointly. The BLE Coded interface supports spreading parameters $`S=2`$ and $`S=8`$, reconstructing the complete chip sequence for scoring. Its specified length is $`296+S(n_{\rm PDU}+27)`$ chips when $`n_{\rm PDU}`$ is the PDU length in bits.

### 7.2. Algorithmic Impact

The Turyn construction replaces a direct correlation scan of 4,096 full words by 512 quotient triples and their reusable octet correlations. The exact hard Golay radius-three decoder has

```math
\sum_{i=0}^{3}\binom{24}{i}=2325
```

distinct correctable error patterns.

The OSD enumeration through order two costs 2,081 patterns for $`k=64`$, 2,629 for $`k=72`$, 5,461 for $`k=104`$, and 8,257 for $`k=128`$. The complete third-order counts for $`k=64`$ and $`k=72`$ are 43,745 and 62,269, respectively, from (48). The latter is obtained as $`1+72+2556+59640=62269`$. This arithmetic illustrates the importance of evaluating the binomial expression directly when comparing implementation documentation.

The certified eBCH order-two and order-three medians are approximately $`12.854\,\mu\mathrm{s}`$ ($`12{,}853.500`$ ns) and $`67.859\,\mu\mathrm{s}`$ ($`67{,}858.625`$ ns). The M17 analytic Golay public workload measures $`1.452\,\mu\mathrm{s}`$ ($`1{,}452.433`$ ns, with the ungated inner Turyn search kernel `K_golay_turyn_ml` at 20.838 ns). The QR RS$`(44,28)`$ hard batch of 64 measures approximately 24.131 ns per word, while its soft 64-lane GMD-Chase workload measures $`2.792\,\mu\mathrm{s}`$ ($`2{,}792.494`$ ns). QR format two-copy ML processing measures 410.229 ns. The opt-in ADS-B workload measures $`4.979\,\mu\mathrm{s}`$ ($`4{,}979.108`$ ns).

The certified paired quality data give gains of 4.42 dB for QR 1-H bit OSD-2, 3.34 dB for QR format two-copy ML, 3.22 dB for opt-in ADS-B DF17 soft repair (with known 24-bit address and confirmed-track fixture), 2.66 dB for eBCH order three, 1.90 dB for M17 Golay public Neyman–Pearson decoding against matched-$`H_0`$ hard $`t=3`$ (1.25 dB at 16:1 posterior odds against ungated hard $`t=3`$, and 1.97 dB for the ungated search-only kernel), 1.19 dB for TC128 order three, 0.71 dB for the QR RS GMD/Chase search, and 0.36 dB for POCSAG soft ML. The explicit baselines appear in Table 10.

### 7.3. Downstream Application(s)

M17 and related digital voice systems can use exact short-block soft decoding for compact control information. POCSAG reception benefits from joint synchronization and codeword checks in paging and emergency notification receivers. BLE and other short-packet radios can exploit complete legal-header enumeration when the message space is small.

Space telemetry receivers can combine convolutional decoding, TC128 or related LDPC decoding, and the appropriate CCSDS dual-basis RS engine. A single SDR can therefore support heterogeneous short-block formats while retaining explicit wire conventions.

Mode S syndrome and erasure analysis supports experimental aviation reception and offline measurement of repair ambiguity. QR headers, binary RS images, and optical glare erasures extend the same architecture to camera-based data links. Prospective LoRa-class implementations may use an agreed outer short code or header construction without assuming a native LoRa decoder in this release.

### 7.4. Proved Theorems and Machine-Checked Formalizations

The principal modules are `GF8` with eight public theorems, `CyclicRS` with ten, `Golay` with six, `ADSB` with six, and `OSD` with six. The shared Trellis theorem 49 and HF theorem 54 supply the syndrome-cut and systematic LDPC properties.

**(Lean #01–08) Field arithmetic and transport.** `gf8_moduli_irreducible` excludes the specified binary polynomial factorizations for `0x11B`, `0x11D`, `0x12D`, and `0x187`. `gf8_mul_inverse` proves associative, commutative and distributive multiplication with unit and $`x x^{254}=1`$ for $`x\ne0`$. `gfni_affine_rows` establishes the parity-row semantics and linearity of the zero-offset transformation. `gf8_forward_maps` and `gf8_inverse_maps` establish the pinned multiplication-preserving forward maps and two-sided inverse identities.

`ccsds_trace_dual` proves (51), the pinned unit columns, and both dual-conversion round trips. `ccsds_dual_gfni` proves the direct dual transport and multiplication equality. `gf8_transport_groupoid` establishes preservation of addition, unit, and multiplication, as well as identity, inverse and composition of transports. It includes the numerical root-step conversion used above.

**(Lean #09–18) Reed–Solomon correctness.** `rs_roots_distinct` establishes nonzero distinct positions and generator roots under valid parameters. `rs_systematic_shortening` proves systematic message recovery, zero syndromes and leading-zero commutation. `rs_modified_syndromes` identifies every remaining modified syndrome with its unknown-error sum. `bm_prefix_minimal` proves minimal generating recurrence length on every prefix and a nonzero discrepancy scale.

`ribm_scaled_equivalence` proves agreement of the normalized and inversion-free recurrence lengths and shifts, a nonzero common polynomial scale, and the 49-byte extraction constraints. `bm_locator_exact` recovers the unknown-error locator under the mixed radius. `chien_simple_roots` proves exact reciprocal-root membership and nonvanishing derivatives. `forney_magnitude_exact` recovers all active magnitudes, including zero-magnitude clean erasures, for any permitted nonzero common scale.

`rs_decode_radius` proves that the formal hard decoder returns the original word and that any competing syndrome-zero word satisfying (55) is identical to it. `rs_decode_transport` proves encoder and hard-decoder commutation between `0x187` with step 11 and `0x11D` with step 146 in both directions, including the optional failure result.

**(Lean #19–24) Extended Golay code.** `golay_systematic_bijection` proves linearity, extraction of the message from the high twelve bits, injectivity, and the pinned parity rows. `golay_spectrum_distance` proves the complete enumerator

```math
1+759z^8+2576z^{12}+759z^{16}+z^{24} \tag{56}
```

and minimum distance eight. `golay_doubly_even_self_dual` proves that all weights are multiples of four and that orthogonality to the code is equivalent to membership.

`turyn_partition_bijective` proves the coordinate bijection and independent complement construction. `turyn_ml_optimal` proves (43), attainment of the minimum, and the equivalence between optimality and the maximum quotient score with appropriate complement signs. `golay_bdd_exact` proves uniqueness of syndrome leaders of weight at most three and recovery of both codeword and message.

**(Lean #25–30) Mode S.** `mode_s_even_weight` establishes even weight for every zero-syndrome word. `mode_s_pair_injective` distinguishes all 112 singletons and $`\binom{112}{2}=6216`$ pairs by nonzero syndromes. `mode_s_no_weight_one_to_five` excludes nonzero codewords of weights one through five. `mode_s_weight_six` verifies the polynomial exponent support $`S_{\mathrm{exp}}`$ in (50) ($`i_{\mathrm{wire}}=111-i_{\mathrm{exp}}`$).

`mode_s_dmin_six` proves exact minimum distance six, 224 weight-six supports, 2,240 unordered collisions between distinct triple supports, and 4,465 colliding triples occupying 2,230 colliding syndromes. The full triple population therefore occupies

```math
227920-4465+2230=225685
```

distinct syndromes. `mode_s_three_error_ambiguity` constructs a received word at distance three from two different zero-syndrome codewords and proves the impossibility of universal radius-three correction.

**(Lean #43–49) OSD and syndrome cuts.** `mrip_transform_invertible` proves successful elimination when the supplied column order contains a basis and establishes the inverse transformations and pivot identity. `mrip_weight_maximal` proves the greedy basis has maximum total weight among available independent bases. `osd_shell_complete` proves the binomial shell cardinality, absence of duplicates, exact membership, and the linear row-XOR update identity. `osd_ml_stop_sufficient` proves the unseen lower bound and the non-strict and strict optimality implications under the specified sorted-pivot and visited-shell hypotheses.

`ebch128_distance_22` proves the degree and root properties of the pinned generator, injectivity, linearity, even parity, a nonzero lower weight bound of 22, and an attaining witness. The pinned witness codeword is `008000000000005040090154300cb42b`. `restricted_erasure_exact` proves uniqueness of a consistent restricted solve with independent erased columns, the residual pivot result under its row-transformation hypotheses, and Mode S independence for every contiguous window of width at most 24.

Finally, `syndrome_cut_ml` proves that the reduced syndrome-path predicate accepts precisely the equal-length words with zero direct column syndrome. It proves existence of a minimum for any integer cost function on that finite set, correctness of its span test and basis independence, and the two exact values of (45).

### 7.5. Broad Parametric and Hardware Generalizations

For a binary linear code of arbitrary length, a column permutation can be optimized using the maximum cut dimension, the sum of state counts, or the explicit bit-transition count in (46). Each objective defines a different hardware tradeoff. A code with an affine syndrome target can translate the corresponding suffix constraint. Codes admitting complementary subspaces may exploit independent complement signs in the manner of (43) after proving the required bijection.

OSD extends to larger dimensions and higher orders by increasing the pivot-storage and enumeration budgets. An FPGA can distribute candidate row XORs across several score accumulators. An MCU can use a compact serial Gray traversal. A GPU can batch independent frames or candidate groups. A safe early stop must bound every unvisited admissible region.

The RS1B arithmetic in this snapshot is specifically over $`\mathbb{F}_{2^8}`$. A prospective eleven-bit-symbol extension would choose an irreducible polynomial of degree eleven, field coordinates, generator roots, and a primitive element of order $`2^{11}-1=2047`$. It would then instantiate systematic encoding, locator arithmetic, the mixed-radius argument, and any appropriate basis transport over $`\mathbb{F}_{2^{11}}`$. The degree-eight byte matrices in Table 8 cannot serve directly as eleven-dimensional transport matrices. Likewise the quadratic-over-quartic tower in (52) is specific to degree eight. An eleven-dimensional binary subspace evaluation scheme requires its own basis, tables, and verification. No implemented or Lean-certified $`\mathbb{F}_{2^{11}}`$ RS1B profile is claimed here.

## 8. [INV-B6] Covering-Radius-4 Balanced Coset Whitening, Polarity-Invariant and Antipodal Half-Space Multi-Hypothesis Batch Decoding, Balanced 21-Level Competing-Look Partition Folding, and Glare-Masked Multi-Frame Integer LLR Combining

### 8.1. The Innovation

Receivers operating over bursty radio packets or two-dimensional camera fiducials frequently confront five coupled impairments: (i) blank all-zero or all-one codewords that lose clock or contrast lock, (ii) unknown global polarity inversion ($`\pm\ell`$) from $`180^\circ`$ carrier phase ambiguity, differential discriminator inversion, or light-on-dark versus dark-on-light contrast reversal, (iii) hundreds to hundreds of thousands of spatial or time-frequency candidate looks per acquisition sweep, (iv) localized specular glare or burst erasures across multi-frame exposure stacks, and (v) asymmetric transmitter/receiver code paths when protocol encoders are omitted from the verification library. **INV-B6** resolves all five within the deterministic fixed-point Verify-Then-Commit architecture.

**1. Covering-radius-4 balanced coset whitening (`coset_mask`).** Every short-block profile in `bobcat_golay_short_params_t` carries a chronological 64-bit mask split into 32-bit fields (`coset_mask_lo`, `coset_mask_hi`) to preserve 4-byte C99 struct alignment. For a code $`\mathcal{C}\subseteq\mathbb{F}_2^n`$ ($`n\le 64`$) and mask $`u=(u_0,\dots,u_{n-1})\in\mathbb{F}_2^n`$ with $`u_i=\lfloor M_c/2^i\rfloor\bmod 2`$ for $`M_c`$ (`coset_mask`), the transmitted wire word for message $`m`$ is $`w(m)=\operatorname{enc}_{\mathcal{C}}(m)\oplus u`$, where coordinate $`i`$ addresses bit $`7-(i\bmod 8)`$ of byte $`\lfloor i/8\rfloor`$. On reception, translating the affine coset $`\mathcal{C}\oplus u`$ back to $`\mathcal{C}`$ requires zero branchy table modification: flipping sign $`\tilde{\ell}_i=(-1)^{u_i}\ell_i`$ converts correlation and disagreement scores identically while hard decoding XORs $`u`$ before bounded-distance decoding and re-applies $`u`$ during wire re-encoding.

For the M17 extended Golay $`(24,12,8)`$ code $`\mathcal{G}_{24}`$, the minimum distance $`d_{\min}=8`$ and all-ones membership $`\mathbf{1}\in\mathcal{G}_{24}`$ imply that every weight-4 vector $`u\in\mathbb{F}_2^{24}`$ attains the exact maximum covering radius $`\rho(\mathcal{G}_{24})=4`$ of the Golay code, shifting all 4,096 transmitted coset words strictly away from both $`\mathbf{0}`$ and $`\mathbf{1}`$. The header defines the bit-reversal-palindromic weight-4 preset `BOBCAT_GOLAY24_COSET_BALANCED`:

```math
M_c=\texttt{0x00208104},
 \qquad
 \operatorname{supp}(u)=\{2,8,15,21\}, \tag{57}
```

which maps the all-zero message to weight 4, bounds every transmitted coset word to Hamming weight $`w\in[4,20]`$ (with only six words at each extreme), and caps the maximum contiguous run of identical bits across all 4,096 words to at most 14. Furthermore, because the coset $`u+\mathcal{G}_{24}`$ is invariant under replacing $`u`$ by $`u'=u\oplus c_0`$ for any $`c_0\in\mathcal{G}_{24}`$, callers requiring a DC-centered idle codeword for $`m=0`$ can select a weight-12 coset representative in the identical covering-radius-4 coset—for example, caller-supplied chronological mask $`\texttt{0x00B4B554}`$ (wire word $`\texttt{0x002AAD2D}=\texttt{0x00208104}\oplus\operatorname{enc}_{\mathrm{M17}}(\texttt{0x0A2})`$, which transmits a 12-one/12-zero pattern of maximum run length 2 at $`m=0`$, or independent weight-12 covering-radius-4 masks such as $`\texttt{0x00DC591A}`$)—retaining the exact same $`[4,20]`$ coset weight spectrum and $`\le 14`$ global run-length bound.

**2. Class A antipodal half-space quotient and Class B polarity-invariant search.** Let $`\mathbf{1}=(1,\dots,1)\in\mathbb{F}_2^n`$. Under global sign inversion $`\ell\mapsto -\ell`$, wire correlations negate and disagreement costs map via $`D_8(-\ell,c)=D_8(\ell,c\oplus\mathbf{1})`$ for every coordinate with $`\ell_i\ne 0`$. After un-applying `coset_mask`, the ten implemented short-block profiles partition into two exact structural classes (`is_antipodal_short_profile`):

1. *Class A (complement-closed, $`\mathcal{C}\oplus\mathbf{1}=\mathcal{C}`$; four profiles):* The three systematic linear codes containing $`\mathbf{1}`$—`BOBCAT_SHORT_M17` ($`\mathcal{G}_{24}`$, generator $`\texttt{0xC75}`$ with even parity), `BOBCAT_SHORT_POCSAG31` ($`(31,21)`$ BCH, generator $`\texttt{0x769}`$, all-ones remainder $`\texttt{0x00}`$), and `BOBCAT_SHORT_POCSAG32` (even-extended $`(32,21)`$ BCH, generator $`\texttt{0x769}`$), where $`\operatorname{enc}(\overline{m})=\overline{\operatorname{enc}(m)}`$—together with the ISO-masked `BOBCAT_SHORT_QR_FORMAT` coset (whose underlying $`(15,5)`$ BCH generator $`\texttt{0x537}`$ has all-ones remainder $`\texttt{0x00}`$, so $`\texttt{0x7FFF}`$ is a valid unmasked codeword and $`(c\oplus\texttt{0x5412})\oplus\mathbf{1}=(c\oplus\mathbf{1})\oplus\texttt{0x5412}`$ stays inside the masked format codebook). Class A supports two distinct operating modes: (a) *strict half-space without polarity invariance* (`BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE` set and `BOBCAT_SHORT_FLAG_POLARITY_INVARIANT` clear), which restricts admissible proposals to the canonical $`\mathrm{MSB}=0`$ message half-space $`\mathcal{C}_0`$ of exact size $`M/2`$ and subtracts $`65{,}536`$ Q16 units ($`1`$ bit) from both `prior_lo_q16` and `prior_hi_q16` ($`P_{\mathrm{lo,eff}}=P_{\mathrm{lo}}-65536`$) with look multiplier 1 ($`L_{\mathrm{eff}}=\max(L_{\mathrm{pol}},L)`$); and (b) *polarity-invariant Class A search* (`POLARITY_INVARIANT` set, optionally paired with `ANTIPODAL_HALF_SPACE`), which invokes a single polarity proposal pass (executing a full $`M`$-word maximum-likelihood search under `BOBCAT_SHORT_ML`, or a restricted Chase proposal pass with analytic omitted-mass accounting when `BOBCAT_SHORT_CHASE` is selected on `POCSAG31` or `POCSAG32`) while retaining the full $`M`$-word prior ($`P_{\mathrm{lo,eff}}=P_{\mathrm{lo}}`$, polarity null factor $`\alpha=1`$) and enforcing the Bonferroni look budget $`L_{\mathrm{eff}}=\max(L_{\mathrm{pol}},2L)`$ (`effective_looks`)—whenever the winning codeword lies in the complemented half $`\mathcal{C}_1=\mathcal{C}\setminus\mathcal{C}_0`$ (message $`\mathrm{MSB}=1`$), the decoder canonicalizes the payload and wire image to $`\overline{m}\in\mathcal{C}_0`$, sets `polarity_flipped = 1`, and raises `BOBCAT_V_POLARITY_FLIPPED` (`4096u`) in the verification flags.
2. *Class B (non-complement-closed, $`\mathcal{C}\oplus\mathbf{1}\ne\mathcal{C}`$; six profiles):* The remaining six profiles—`BOBCAT_SHORT_BT15` ($`(15,10)`$ generator $`\texttt{0x35}`$, where $`\mathbf{1}`$ leaves nonzero remainder $`\texttt{0x13}`$), `BOBCAT_SHORT_BT_HEC` (UAP-seeded 54-bit frame), `BOBCAT_SHORT_TC63` (64-bit CCSDS codeblock with inverted parity and trailing filler bit), `BOBCAT_SHORT_P25_NID` (64-bit BCH restricted to seven legal 4-bit DUIDs), `BOBCAT_SHORT_DMR_QR16` (even-extended $`(16,7)`$ generator $`\texttt{0x139}`$, whose 15-bit cyclic core leaves nonzero all-ones remainder $`\texttt{0xD2}`$), and `BOBCAT_SHORT_QR_VERSION` ($`(18,6)`$ generator $`\texttt{0x1F25}`$ restricted to $`7\le v\le 40`$, $`M=34`$)—are not closed under bitwise complementation. All six reject `ANTIPODAL_HALF_SPACE` fail-closed with `BOBCAT_ERR_INVALID_ARG`. Under `POLARITY_INVARIANT`, Class B evaluates dual $`+\ell`$ and $`-\ell`$ proposals under look budget $`L_{\mathrm{eff}}=\max(L_{\mathrm{pol}},2L)`$ and Class B null-prior multiplier $`\alpha=2`$ (corresponding to the joint $`1/(2M)`$ hypothesis space), updates the cross-polarity runner-up disagreement

```math
d_2=\min\bigl(d_{\mathrm{win},2},\,d_{\mathrm{lose},1}\bigr), \tag{58}
```

pins the winning polarity's best candidate at index 0 (raising `BOBCAT_V_TIE` on an exact best-disagreement tie between $`+\ell`$ and $`-\ell`$), merges both polarities' retained candidate lists in descending `log_mass_hi` (then `log_mass_lo`) up to the 64-candidate retention cap, and folds only each polarity's unretained omitted tail plus any merged candidates overflowing index 63 into `omitted_hi` (retaining `BOBCAT_V_COMPLETE` whenever both lists are complete and their combined candidate count does not exceed 64).

**3. Streaming multi-hypothesis `bobcat_short_decode_batch` and 21-level balanced partition folding.** Given $`1\le L\le 1{,}048{,}576`$ candidate windows (requiring $`L_{\min}\le 1{,}048{,}576`$ for $`L_{\min}=2^{\mathbf{1}\{\mathrm{pol}\}}L`$ and rejecting empirical `BOBCAT_TAIL_CELL` policies fail-closed whenever $`L \gt 1`$), `bobcat_short_decode_batch` scores `rx.reference` once (applying the same `policy.llr_scale_q16` factor to both reference and data ingest) and streams the $`L\cdot n`$ data observations through a compact 256-look chunk buffer (`kChunkLooks = 256`, sized for L1 data-cache locality) inside the caller-supplied disposable scratch `workspace`, eliminating $`O(Ln)`$ working LLR allocation. On `M17`, every non-strict-half configuration executes the `turyn_batch_scan` dispatch entry across each chunk (using SIMD implementations on vector targets and a portable scalar kernel in `golay_kernels_scalar.cpp`, whereas strict half-space without polarity invariance dispatches through the generic per-look half-space proposer) to locate the highest-score admissible look $`\ell^\star`$.

When $`L \gt 1`$ and reference checks pass, the batch engine executes two mathematically exact steps before calling the internal candidate evaluator (`evaluate_single_look_soft` $`\to`$ `verify::evaluate_candidates`):

1. *Exact Neyman–Pearson pre-check short-circuit:* Using the winning look's lower score $`S_{\mathrm{lo}}(\ell^\star)`$, reference lower bound $`R_{\mathrm{lo}}`$, and effective lower prior $`P_{\mathrm{lo,eff}}`$ ($`P_{\mathrm{lo}}-65536`$ in Class A strict half-space mode, and $`P_{\mathrm{lo}}`$ otherwise), the engine forms

```math
E_{\mathrm{NP}}(\ell^\star)=
 \begin{cases}
  R_{\mathrm{lo}}+S_{\mathrm{lo}}(\ell^\star)-P_{\mathrm{lo,eff}}, & \text{sign-likelihood model},\\
  R_{\mathrm{lo}}, & \text{reference-only model},
 \end{cases} \tag{59}
```

for `BOBCAT_MODEL_SIGN` and the internal `BOBCAT_MODEL_REFERENCE` conditional branch, respectively (note that valid public multi-look $`L \gt 1`$ short-batch calls always execute the `BOBCAT_MODEL_SIGN` branch at this revision, because `BOBCAT_MODEL_REFERENCE` requires `BOBCAT_TAIL_CELL`, `BOBCAT_TAIL_CELL` is rejected whenever $`L \gt 1`$, and all 21 shipped `golay_short` calibration entries specify `BOBCAT_MODEL_SIGN`), and compares $`E_{\mathrm{NP}}(\ell^\star)`$ against the whole-bit Bonferroni threshold $`(F+\lceil\log_2 L_{\mathrm{eff}}\rceil)\cdot 2^{16}`$ where $`F`$ denotes `fa_bits`. Whenever $`\ell^\star`$ is inadmissible or fails this inequality, the second pass over the $`L-1`$ competing windows is skipped and `evaluate_single_look_soft` evaluates $`\ell^\star`$ directly to produce the deterministic rejection result.
2. *21-level binary carry-save competing-look partition tree (`comp_tree[21]`):* When the NP pre-check passes, each competing look $`\ell\ne\ell^\star`$ yields an outward-rounded Q16 upper bound $`Z_{\mathrm{hi}}(\ell)`$ on its total codebook likelihood mass (including analytic omitted-tail mass under `BOBCAT_SHORT_CHASE`) together with the leading retained-proposal upper mass $`M_{\mathrm{hi}}(\ell)`$ (which equals the maximum upper mass over the entire admissible ML codebook—including $`\mathcal{C}_0`$ when strict half-space mode applies—under `BOBCAT_SHORT_ML`, whereas excluded Chase codewords are enclosed in $`Z_{\mathrm{hi}}(\ell)`$ rather than $`M_{\mathrm{hi}}(\ell)`$). Rather than folding $`Z_{\mathrm{hi}}(\ell)`$ sequentially into a single scalar—which accumulates $`O(L)`$ sequential `logadd_hi_q16` bucket-quantization and ceiling roundings—the engine inserts each non-sentinel $`Z_{\mathrm{hi}}(\ell)`$ into a 21-slot carry-save array $`T_0,\dots,T_{20}`$ (`comp_tree[0..20]`) tracked by occupancy bitmask $`m_{\mathrm{tree}}`$ (`comp_tree_mask`):

```math
\begin{aligned}
  \text{while } \bigl((m_{\mathrm{tree}}\gg r)\bmod 2\bigr)=1:\quad
  &a\leftarrow\operatorname{LSE}_{\mathrm{hi}}(T_r,a),\\
  &m_{\mathrm{tree}}\leftarrow m_{\mathrm{tree}}-2^r,\quad r\leftarrow r+1,
 \end{aligned} \tag{60}
```

where $`\operatorname{LSE}_{\mathrm{hi}}`$ denotes `logadd_hi_q16` (24), stores $`T_r\leftarrow a`$ with bit $`r`$ set, and finally sweeps $`r=0,\dots,20`$ in ascending slot order into $`Z_{\mathrm{comp,hi}}`$ (`comp_total_mass_hi`, initialized to the additive identity `BOBCAT_LOG_ZERO`). Inside `evaluate_candidates`, let $`\alpha=2`$ for Class B `POLARITY_INVARIANT` and $`\alpha=1`$ otherwise: the Forney denominator shifts its null log-mass by the outward-rounded fractional Q16 integer ceiling

```math
\Delta_{\mathrm{null,q16}}=\bigl\lceil 65536\log_2(\alpha L)\bigr\rceil \tag{61}
```

(`ceil_log2_u64_q16`, e.g., $`459{,}488`$ Q16 units $`\approx 7.01123`$ bits at $`L=129,\alpha=1`$, distinct from the whole-bit ceiling $`\lceil\log_2 L_{\mathrm{eff}}\rceil`$ in the NP threshold) while folding $`Z_{\mathrm{comp,hi}}`$ into `omitted_hi` (and raising `BOBCAT_V_TIE` if the competing retained-proposal peak $`\max_{\ell\ne\ell^\star}M_{\mathrm{hi}}(\ell)`$ reaches the winner's lower mass, while total competing mass $`Z_{\mathrm{comp,hi}}`$ governs the posterior-odds enclosure) before issuing the single-use `VerifiedTicket` and committing to the protected caller output buffers (`data`, `report`, and optional `look_reports`).

**4. Zero-float glare-masked integer LLR stacking (`bobcat_llr_accumulate`, `bobcat_llr_finalize_i8`).** To stack $`T`$ repeated exposures of length $`1\le N\le 32{,}768`$ without floating-point divergence or glare corruption, `bobcat_llr_accumulate` updates a 16-bit signed accumulator $`a\in[-32767,32767]^N`$ from frame $`f^{(t)}\in[-128,127]^N`$, optional byte mask $`g^{(t)}\in\{0,\dots,255\}^N`$, and confidence weight $`w^{(t)}\in[0,65535]`$ via

```math
a_i^{(t)}=\operatorname{sat}_{[-32767,32767]}\!\Bigl(
  a_i^{(t-1)}+\mathbf{1}\{g_i^{(t)}=0\}\,w^{(t)}\max\bigl(-127,f_i^{(t)}\bigr)
 \Bigr), \tag{62}
```

clamping the asymmetric two's-complement minimum $`-128\mapsto -127`$ on every frame and treating $`w^{(t)}=0`$ or $`g_i^{(t)}\ne 0`$ as zero added evidence. After stacking, `bobcat_llr_finalize_i8` forms $`\tilde{a}_i=\max(-32767,a_i)`$ and the global peak magnitude $`M=\max_{0\le i \lt N}|\tilde{a}_i|`$. When $`M\le 127`$, it emits $`o_i=\tilde{a}_i`$ directly; when $`M \gt 127`$, it computes the internal Q15 round-half-up rescaling multiplier

```math
\mu=\left\lfloor\frac{127\cdot 2^{15}+\lfloor M/2\rfloor}{M}\right\rfloor,
 \qquad
 \mathrm{sc}_i=\min\!\Bigl(127,\;\bigl(|\tilde{a}_i|\,\mu+2^{14}\bigr)\gg 15\Bigr),
 \qquad
 o_i=\operatorname{sgn}(\tilde{a}_i)\,\mathrm{sc}_i, \tag{63}
```

producing bit-identical signed, peak-normalized 8-bit integer vectors $`o\in[-127,127]^N`$ (`int8_t`) across Scalar, SSSE3, AVX2, AVX2+GFNI, AVX-512, AVX-512+GFNI, and ARMv8.0-A NEON. When $`o`$ is passed to a Bobcat decoder via `bobcat_llr_t` with `width = 8`, the ingest layer interprets 8-bit inputs in Q3 log-likelihood units ($`1\text{ bit}=8`$, whereas `width = 16` inputs are Q8, $`1\text{ bit}=256`$) scaled by `policy.llr_scale_q16`; because short-code decoding applies the same `policy.llr_scale_q16` factor to both `rx.reference` and data LLR ingest, whenever $`M \gt 127`$ triggers peak attenuation by $`\approx 127/M`$ callers using `BOBCAT_MODEL_SIGN` calibrate `llr_scale_q16` (and scale any accompanying reference observations consistently) so rescaled magnitudes never overstate true channel log-likelihood ratios.

**5. Clean-room protocol encoders (`qr_header`, `adsb`, `rfid`).** Three deterministic workspace-staged encoders add clean-room transmit synthesis for the QR header, Mode S extended-squitter, and UHF RFID Gen-2 profiles alongside the library's existing block, convolutional, LDPC, HARQ, and RS encoders (whereas standalone variable-length `bobcat_mlse_decode` over $`1\ldots 2{,}048`$ bits remains a decoder-only primitive, and `golden.csv`'s twelve fixture sets comprise eleven codec families plus the `verify_quantize_posterior` verification suite):

- `bobcat_qr_header_encode`: Encodes 1 or 2 packed MSB-first copies of ISO/IEC 18004 format information ($`0\le a\le 31`$, 15-bit systematic $`\operatorname{cyc}(a,\texttt{0x537})\oplus\texttt{0x5412}`$) or version information ($`7\le v\le 40`$, 18-bit systematic $`\operatorname{cyc}(v,\texttt{0x1F25})`$).
- `bobcat_adsb_encode`: Validates explicit dual opt-in (`BOBCAT_EXPERIMENTAL_ADSB` on both context and parameters) and Downlink Format syntax (`DF17`, or `DF18` with `CF=0`), encoding an 11-byte (88-bit) payload into a 14-byte (112-bit) Mode S extended squitter by appending the 24-bit systematic CRC-24 remainder under generator $`\texttt{0x1FFF409}`$ (low-24-bit representation $`\texttt{0xFFF409}`$).
- `bobcat_rfid_encode`: Encodes either a 22-bit UHF RFID Gen-2 `QUERY` command (validating the 4-bit `1000` prefix and clean low padding bits before appending the 5-bit preset-`0x09` CRC-5 under $`x^5+x^3+1`$) or a 14-byte (112-bit) `EPC` payload (appending the bitwise-inverted preset-`0xFFFF` 16-bit CRC under $`\texttt{0x1021}`$ to form a 128-bit PC/EPC/CRC frame, validating the `FM0` or `Miller` $`M\in\{2,4,8\}`$ parameter, and committing exactly 32 packed bytes representing $`128\times 2=256`$ chronological half-symbol baseband levels; the encoder emits neither a trailing end-of-signaling dummy-1 symbol nor a sampled subcarrier waveform, so any preamble, pilot tone, or end-of-signaling delimiter is supplied separately by caller air-interface framing).

### 8.2. Algorithmic Impact

Because `logadd_hi_q16` indexes its 8,193-entry ceiling table in buckets of $`256`$ Q16 units ($`j=\lfloor|a-b|/256\rfloor`$) and derivative magnitude $`|(d/dt)\log_2(1+2^{-t})|\le 1/2`$, each merge incurs up to $`255/2+1=128.5`$ Q16 units ($`\le 129`$ integer Q16 units) of outward overestimation. Sequential folding of $`L-1`$ competing looks therefore has an $`O(L)`$ worst-case rounding ceiling (up to $`129(L-2)\approx 1.35\times 10^8`$ Q16 units, exceeding $`2{,}000`$ bits at $`L=2^{20}`$). By contrast, the 21-level binary carry-save tree (60) with ascending final slot sweep limits the effective merge depth of $`Z_{\mathrm{comp,hi}}`$ to $`\lfloor\log_2(L-1)\rfloor+1\le 20`$ merges across all $`2\le L\le 2^{20}`$ ($`\le 21`$ merges including the final fold into `omitted_hi`), bounding additional tree-merge rounding above the exact log-sum-exp of the incoming summaries to at most $`129\times 20=2{,}580`$ Q16 units ($`\lt 0.0394`$ bits, and $`\le 2{,}709`$ Q16 units $`\lt 0.0414`$ bits after folding into `omitted_hi`) while the 21-slot `comp_tree[21]` array itself occupies $`21\times 8=168`$ bytes alongside a 4-byte occupancy mask (`comp_tree_mask`) and scalar loop locals. Simultaneously, streaming 256-look chunks keeps working LLR memory $`O(n)`$ rather than $`O(Ln)`$, and under any null law satisfying the pointwise score-domination hypothesis ($`2^{E_{\mathrm{NP}}(j)/2^{16}}\le Z_j`$, $`\mathbb{E}_{H_0}[Z_j]\le 1`$) of Proposition 5.1 (such as the fair conditional sign-mixture model), the theoretical probability that a pure-noise sweep crosses the Neyman–Pearson pre-check (59) is at most $`2^{-F}`$ ($`\le 2^{-20} \lt 10^{-6}`$ at $`F\ge 20`$), skipping the second competing-look pass with null probability at least $`1-2^{-F}`$.

On the pinned single-core AMD Ryzen Threadripper 9980X (`AVX512_GFNI`, `CPU 16`) benchmark in `test_golay_optical_batch --smoke --bench`:

- `bobcat_short_decode_batch` on `M17` $`\mathcal{G}_{24}`$ with `coset_mask`$`{}=\texttt{0x00208104}`$, `POLARITY_INVARIANT | ANTIPODAL_HALF_SPACE`, Q3 inputs, $`F=24`$ (`fa_bits`), and $`b=8`$ (`odds_bits`) (full Turyn scan, balanced competing-look partition fold, internal verification, and VTC commit) completes in $`138.52\,\mu\mathrm{s}`$ at $`L=129`$ ($`258`$ effective polarity looks, $`1.074\,\mu\mathrm{s}`$ per raw look) and $`295.64\,\mu\mathrm{s}`$ at $`L=256`$ ($`512`$ effective polarity looks, $`1.155\,\mu\mathrm{s}`$ per raw look).
- `bobcat_llr_accumulate` and `bobcat_llr_finalize_i8` across 8-frame bursts with $`12.5\%`$ glare-masked coordinates measure $`131.4`$ ns (unsaturated $`w=4`$) / $`133.9`$ ns (saturated $`w=64`$) per accumulate call and $`111.4`$ ns per finalize call at $`N=3{,}096`$, and $`240.4`$ ns / $`237.9`$ ns per accumulate call and $`177.8`$ ns per finalize call at $`N=6{,}144`$.

### 8.3. Downstream Application(s)

In a proposed camera-based 2D optical fiducial and barcode deployment, a receiver scans hundreds of candidate bounding boxes per video frame under unknown contrast polarity (printed dark-on-light versus emissive or inverted light-on-dark tags) and localized specular reflections using an initial 256-look-chunked scan followed by conditional competing-look partition folding. Balanced covering-radius-4 coset whitening prevents blank fiducial interiors at message zero, while glare-masked multi-frame integer LLR accumulation and `POLARITY_INVARIANT | ANTIPODAL_HALF_SPACE` batch verification operate without floating-point instructions. Achieving the conditional $`2^{-F}`$ multi-look false-alarm bound in such an imaging pipeline requires: (i) a calibrated post-stacking null LLR scale (accounting for any $`M \gt 127`$ peak normalization), (ii) a predeclared look budget covering all evaluated spatial boxes and polarities, and (iii) independent, polarity-aligned reference observations (`rx.reference`) supplying the required excess evidence beyond the codeword's parity margin—for example, an `M17` $`(24,12)`$ word alone contributes at most $`24-12=12`$ bits of prior-weighted `MODEL_SIGN` evidence, so meeting a $`24+\lceil\log_2 258\rceil=33`$-bit NP threshold across $`L=129`$ polarity-invariant looks requires at least $`21`$ bits of held-out reference evidence (such as known fiducial border or timing modules).

In packet radio and SDR front ends, DC-coupled FSK discriminators, BPSK Costas loops without differential pre-coding, and inverted audio cables introduce global $`\pm\ell`$ sign ambiguity, while burst sync search sweeps tens to thousands of time-frequency hypotheses per slot. `bobcat_short_decode_batch` gates the entire acquisition grid as a single Bonferroni-calibrated transaction while reporting `polarity_flipped` directly to downstream payload framing so the subsequent bulk packet can be inverted coherently. The three protocol encoders (`bobcat_qr_header_encode`, `bobcat_adsb_encode`, `bobcat_rfid_encode`) further allow closed-loop hardware-in-the-loop synthesis and self-contained conformance testing for QR format/version headers, Mode S extended squitters, and UHF RFID Gen-2 `QUERY` and 128-bit `EPC` frames.

### 8.4. Proved Theorems and Machine-Checked Formalizations

The mathematical guarantees of **INV-B6** build on the closed Lean 4 theorems of `BobcatBounds` together with three self-contained structural propositions.

**Proposition 8.1 (Covering-radius-4 coset distance, symmetric weight spectrum, and LLR sign isometry).** Let $`\mathcal{G}_{24}\subset\mathbb{F}_2^{24}`$ denote the M17 extended Golay $`(24,12,8)`$ code certified by `golay_spectrum_distance` (Lean #20) and `golay_doubly_even_self_dual` (Lean #21). Then for every $`u\in\mathbb{F}_2^{24}`$ of Hamming weight $`\operatorname{wt}(u)=4`$ (including $`\texttt{0x00208104}`$) and every coset-equivalent vector $`u'=u\oplus c_0`$ with $`c_0\in\mathcal{G}_{24}`$ (including the weight-12 representative $`\texttt{0x00B4B554}`$):

1. $`d(u',\mathcal{G}_{24})=4`$, and every word $`w\in u'+\mathcal{G}_{24}`$ has even Hamming weight satisfying $`4\le\operatorname{wt}(w)\le 20`$;
2. the coset weight enumerator is identically

```math
W_{u'+\mathcal{G}_{24}}(z)=
 6z^4+64z^6+360z^8+960z^{10}+1316z^{12}+960z^{14}+360z^{16}+64z^{18}+6z^{20}; \tag{64}
```

3. for any $`\ell\in\mathbb{Z}^{24}`$ and sign-flipped vector $`\tilde{\ell}_i=(-1)^{u'_i}\ell_i`$, $`D_8(\ell,c\oplus u')=D_8(\tilde{\ell},c)`$ for all $`c\in\mathcal{G}_{24}`$.

*Proof.* By (Lean #20) and (Lean #21), $`\mathcal{G}_{24}`$ is self-dual ($`\mathcal{G}_{24}^\perp=\mathcal{G}_{24}`$) with weight enumerator $`1+759z^8+2576z^{12}+759z^{16}+z^{24}`$, so every nonzero $`c\in\mathcal{G}_{24}`$ has $`\operatorname{wt}(c)\in\{8,12,16,24\}`$ and $`\mathbf{1}\in\mathcal{G}_{24}`$. Since $`u'\equiv u\pmod{\mathcal{G}_{24}}`$, $`u'+\mathcal{G}_{24}=u+\mathcal{G}_{24}`$. For any $`c\in\mathcal{G}_{24}`$, $`\operatorname{wt}(u\oplus c)=\operatorname{wt}(u)+\operatorname{wt}(c)-2\operatorname{wt}(u\wedge c)\equiv 0\pmod 2`$. If $`\operatorname{wt}(u\oplus c)\le 3`$, the triangle inequality would give $`\operatorname{wt}(c)\le\operatorname{wt}(u)+\operatorname{wt}(u\oplus c)\le 7`$, forcing $`c=0`$ and hence $`\operatorname{wt}(u\oplus c)=\operatorname{wt}(u)=4`$, a contradiction; complementing via $`\mathbf{1}\in\mathcal{G}_{24}`$ yields $`\operatorname{wt}(u\oplus c\oplus\mathbf{1})=24-\operatorname{wt}(u\oplus c)\le 20`$, proving $`4\le\operatorname{wt}(w)\le 20`$ and complement symmetry $`A_{24-w}=A_w`$ for the coset counts $`A_w=|\{w'\in u+\mathcal{G}_{24}:\operatorname{wt}(w')=w\}|`$ (with $`A_0=A_2=A_{22}=A_{24}=0`$ and $`A_{2k+1}=0`$).

Any two distinct weight-8 codewords (octads) $`c_1\ne c_2`$ satisfy $`\operatorname{wt}(c_1\oplus c_2)=16-2\operatorname{wt}(c_1\wedge c_2)\ge 8`$, so $`\operatorname{wt}(c_1\wedge c_2)\le 4`$; hence every 5-subset of $`\{0,\dots,23\}`$ lies in at most one octad. Because $`759\binom{8}{5}=42{,}504=\binom{24}{5}`$, every 5-subset lies in a unique octad [34]. Each of the $`24-4=20`$ coordinates outside $`S=\operatorname{supp}(u)`$ extends $`S`$ to a 5-subset lying in a unique octad, and each octad containing $`S`$ covers $`8-4=4`$ coordinates outside $`S`$, so exactly $`\lambda_4=\binom{20}{1}/\binom{4}{1}=5`$ octads contain $`S`$. Thus $`A_4=1+5=6`$ ($`u`$ itself plus $`u\oplus c`$ for those five octads), and $`A_{20}=A_4=6`$. Furthermore, because the dual code $`\mathcal{G}_{24}^\perp=\mathcal{G}_{24}`$ has minimum weight 8, every projection of $`\mathcal{G}_{24}`$—and hence of its coset $`u+\mathcal{G}_{24}`$—onto $`j\le 7`$ coordinates is uniform over $`\mathbb{F}_2^j`$, giving the Pless factorial-moment identities [34]

```math
\sum_{w=4}^{20}A_w\binom{w}{j}=4096\binom{24}{j}2^{-j},
 \qquad 0\le j\le 7.
```

Under $`A_{24-w}=A_w`$ and $`A_4=A_{20}=6`$, the four even moments $`j\in\{0,2,4,6\}`$ form a nonsingular $`4\times 4`$ linear system (determinant $`4096`$, equivalent to Vandermonde interpolation in the four distinct squared deviations $`(w-12)^2\in\{36,16,4,0\}`$ for $`w\in\{6,8,10,12\}`$), uniquely determining $`(A_6,A_8,A_{10},A_{12})=(64,360,960,1316)`$ and establishing (64). Finally, $`\mathbf{1}\{\operatorname{hard}(\ell_i)\ne c_i\oplus u'_i\}=\mathbf{1}\{\operatorname{hard}((-1)^{u'_i}\ell_i)\ne c_i\}`$ for all $`\ell_i\ne 0`$ (and $`|\ell_i|=0`$ contributes zero on both sides), establishing $`D_8(\ell,c\oplus u')=D_8(\tilde{\ell},c)`$. ∎

**Proposition 8.2 (Carry-save Q16 partition enclosure, bounded merge error, and NP pre-check equivalence).** Let $`Z(\ell)=\sum_{c\in\mathcal{C}}2^{A(\ell,c)} \gt 0`$ denote the exact prior-weighted likelihood mass of look $`\ell\in\{0,\dots,L-1\}`$ for $`2\le L\le 2^{20}`$, suppose each competing summary ($`\ell\ne\ell^\star`$) is a finite Q16 integer satisfying $`Z_{\mathrm{hi}}(\ell)\ge 65536\log_2 Z(\ell)`$, and define the exact real log-sum-exp of the incoming competing summaries by

```math
\mathcal{L}_{\mathrm{comp}}(Z_{\mathrm{hi}})=
 65536\log_2\!\left(\sum_{\ell\ne\ell^\star}2^{Z_{\mathrm{hi}}(\ell)/65536}\right).
```

Then:

1. the carry-save accumulator (60) followed by the ascending slot sweep $`r=0,\dots,20`$ terminates with an integer $`Z_{\mathrm{comp,hi}}`$ (`comp_total_mass_hi`) satisfying both the sound outward enclosure and the additional tree-merge rounding bound

```math
65536\log_2\!\left(\sum_{\ell\ne\ell^\star}Z(\ell)\right)
 \le \mathcal{L}_{\mathrm{comp}}(Z_{\mathrm{hi}})
 \le Z_{\mathrm{comp,hi}}
 \le \mathcal{L}_{\mathrm{comp}}(Z_{\mathrm{hi}})
     +129\bigl(\lfloor\log_2(L-1)\rfloor+1\bigr), \tag{65}
```

where $`129(\lfloor\log_2(L-1)\rfloor+1)\le 2{,}580`$ Q16 units ($`\lt 0.0394`$ bits across $`L\le 2^{20}`$, and at most $`2{,}709`$ Q16 units $`\lt 0.0414`$ bits after one additional `logadd_hi_q16` fold into $`\ell^\star`$'s `omitted_hi`);
2. under the pointwise score-domination hypotheses of Proposition 5.1 ($`2^{E_{\mathrm{NP}}(j)/2^{16}}\le Z_j`$, $`\mathbb{E}_{H_0}[Z_j]\le 1`$, $`L_{\mathrm{eff}}\le 2^J`$), `np_pfa_bound_log2` (Lean #39) bounds both total null false-alarm probability and the preliminary NP-gate pass probability by $`2^{-F}`$, and skipping the competing-look pass whenever $`\ell^\star`$ is inadmissible or $`E_{\mathrm{NP}}(\ell^\star) \lt (F+\lceil\log_2 L_{\mathrm{eff}}\rceil)\cdot 2^{16}`$ yields the identical rejection decision as evaluating all competing looks while leaving protected caller outputs (`data`, `report`, and `look_reports`) untouched.

*Proof.* Although quantized $`\operatorname{LSE}_{\mathrm{hi}}`$ is not componentwise monotone (Section 5), the exact real operator $`\mathcal{L}(x,y)=65536\log_2(2^{x/65536}+2^{y/65536})`$ is associative, commutative, strictly increasing in both arguments, and $`1`$-Lipschitz in $`\ell_\infty`$: for $`0\le x'-x\le\varepsilon_1`$ and $`0\le y'-y\le\varepsilon_2`$, convexity/mean-value with $`\partial_x\mathcal{L}\in(0,1)`$ and $`\partial_y\mathcal{L}=1-\partial_x\mathcal{L}`$ implies $`0\le\mathcal{L}(x',y')-\mathcal{L}(x,y)\le\max(\varepsilon_1,\varepsilon_2)`$. For finite integers $`a,b`$ with $`u=\max(a,b)`$, $`g=|a-b|`$, and $`\psi(t)=65536\log_2(1+2^{-t/65536})`$, `logadd_table_encloses` (Lean #32) and `lse_fold_sound` (Lean #33) certify $`H_j=\lceil\psi(256j)\rceil\in[\psi(256j),\psi(256j)+1)`$ for $`j=\lfloor g/256\rfloor\le 8192`$. Since $`\psi`$ is decreasing with $`|\psi'(t)|=(1+2^{t/65536})^{-1}\le 1/2`$ and $`0\le g-256j\le 255`$,

```math
\psi(g)\le\psi(256j)\le H_j<\psi(256j)+1\le\psi(g)+\frac{255}{2}+1=\psi(g)+128.5,
```

while for $`j \gt 8192`$ ($`g\ge 2{,}097{,}408`$), $`0 \lt \psi(g) \lt 1`$, so the fallback correction $`+1`$ satisfies $`\psi(g) \lt 1 \lt \psi(g)+1`$. Hence every two-operand call satisfies $`\mathcal{L}(a,b)\le\operatorname{LSE}_{\mathrm{hi}}(a,b)\le\mathcal{L}(a,b)+129`$, while an identity-sentinel operand (`BOBCAT_LOG_ZERO`) returns the other operand with zero added error.

Let $`N=L-1\in[1,2^{20}-1]`$ have set bit positions $`0\le r_0 \lt r_1 \lt \dots \lt r_{k-1}\le 19`$. After binary carry-save insertion, each occupied slot $`r_m`$ holds the root $`T_{r_m}`$ of a complete binary merge tree of exact height $`r_m`$ over a disjoint subset $`S_{r_m}`$ of $`2^{r_m}`$ competing leaves; induction on $`r_m`$ using the $`\ell_\infty`$ $`1`$-Lipschitz property of $`\mathcal{L}`$ gives $`\mathcal{L}(S_{r_m})\le T_{r_m}\le\mathcal{L}(S_{r_m})+129\,r_m`$. In the ascending final sweep, $`m=0`$ copies $`T_{r_0}`$ against `BOBCAT_LOG_ZERO` with zero merge ($`e_0=r_0`$), and each subsequent slot $`1\le m \lt k`$ merges an accumulator of depth bound $`e_{m-1}`$ with $`T_{r_m}`$ of depth $`r_m`$, giving $`e_m=\max(e_{m-1},r_m)+1`$. Because $`r_0 \lt r_1 \lt \dots \lt r_{k-1}`$ are strictly increasing integers, induction gives $`e_m=r_m+1`$ for all $`m\ge 1`$, so terminal merge depth is $`r_0\le 19`$ when $`k=1`$ and $`r_{k-1}+1=\lfloor\log_2 N\rfloor+1\le 20`$ when $`k\ge 2`$, proving (65).

For part (2), (Lean #39) establishes the $`2^{-F}`$ null false-alarm bound when $`L_{\mathrm{eff}}\le 2^J`$ ($`J=\lceil\log_2 L_{\mathrm{eff}}\rceil`$). In the C++ implementation, `evaluate_candidates` tests $`R_{\mathrm{lo}}+A_{\mathrm{lo}}(0)\ge(F+J)\cdot 2^{16}`$ in `BOBCAT_MODEL_SIGN` (where $`A_{\mathrm{lo}}(0)`$ is `win.log_mass_lo` $`=S_{\mathrm{lo}}(\ell^\star)-P_{\mathrm{lo,eff}}`$) (and $`R_{\mathrm{lo}}\ge(F+J)\cdot 2^{16}`$ on the internal `BOBCAT_MODEL_REFERENCE` branch, which valid public $`L \gt 1`$ short-batch calls cannot enter)—identical to (59) and independent of $`Z_{\mathrm{comp,hi}}`$, $`M_{\mathrm{hi}}(\ell)`$, and `omitted_hi`. When (59) fails, skipping the competing-look pass and invoking `evaluate_single_look_soft` on $`\ell^\star`$ still leaves `BOBCAT_V_NP_PASS` clear and issues no `VerifiedTicket`; by `verified_commit_required` (Lean #42) and `failure_no_store` (Lean #62) (together with gating the writes to `report` and `look_reports` strictly after `ticket.commit_soft` succeeds), only disposable scratch `workspace` is used and all protected caller outputs remain byte-identical. ∎

**Proposition 8.3 (Exact peak preservation, weak sign agreement, and zero threshold of `bobcat_llr_finalize_i8`).** For every vector $`a\in[-32768,32767]^N`$ ($`N\ge 1`$) with clamped entries $`\tilde{a}_i=\max(-32767,a_i)`$ and fixed peak $`M=\max_{0\le i \lt N}|\tilde{a}_i|\in[128,32767]`$ determining the common Q15 multiplier $`\mu`$ in (63), the finalized output $`o\in\mathbb{Z}^N`$ satisfies:

1. $`o_i\in[-127,127]`$ for all $`i`$ (never emitting $`-128`$);
2. $`o_i=0\iff|\tilde{a}_i|\,\mu \lt 2^{14}`$, weak sign preservation $`\tilde{a}_i\cdot o_i\ge 0`$ holds for all $`i`$, and strict sign agreement $`\operatorname{sgn}(o_i)=\operatorname{sgn}(\tilde{a}_i)`$ holds whenever $`o_i\ne 0`$;
3. for fixed $`M`$ (and hence fixed $`\mu`$), $`\tilde{a}_i\mapsto o_i`$ is monotonically nondecreasing; and
4. every peak coordinate $`|\tilde{a}_i|=M`$ maps identically to $`|o_i|=127`$ without saturation clipping.

*Proof.* From $`\mu=\lfloor(127\cdot 2^{15}+\lfloor M/2\rfloor)/M\rfloor`$, integer division bounds give $`127\cdot 2^{15}-\lceil M/2\rceil+1\le M\mu\le 127\cdot 2^{15}+\lfloor M/2\rfloor`$. Because $`128\le M\le 2^{15}-1`$, $`\lceil M/2\rceil\le 2^{14}`$ and $`\lfloor M/2\rfloor\le 2^{14}-1`$. Adding $`2^{14}`$ yields

```math
127\cdot 2^{15}+1\le M\mu+2^{14}\le 127\cdot 2^{15}+2^{15}-1<128\cdot 2^{15},
```

so $`\mathrm{sc}_i=\lfloor(M\mu+2^{14})/2^{15}\rfloor=127`$ identically for every $`M\in[128,32767]`$ when $`|\tilde{a}_i|=M`$. Because $`\mu\ge 127 \gt 0`$, $`u\mapsto\min(127,\lfloor(u\mu+2^{14})/2^{15}\rfloor)`$ is nondecreasing on $`u\ge 0`$, takes values in $`[0,127]`$, and vanishes if and only if $`u\mu+2^{14} \lt 2^{15}`$, i.e., $`u\mu \lt 2^{14}`$ (for instance, $`a=(1,32767)`$ gives $`\mu=127`$ and $`o=(0,127)`$). Multiplying by $`\operatorname{sgn}(\tilde{a}_i)\in\{-1,0,+1\}`$ preserves nondecreasing order across negative, zero, and positive $`\tilde{a}_i`$ for fixed $`\mu`$, ensures $`\tilde{a}_i\cdot o_i=|\tilde{a}_i|\,\mathrm{sc}_i\ge 0`$ with $`\operatorname{sgn}(o_i)=\operatorname{sgn}(\tilde{a}_i)`$ whenever $`\mathrm{sc}_i \gt 0`$, and confines $`o_i`$ to $`[-127,127]`$. ∎

### 8.5. Broad Parametric and Hardware Generalizations

Covering-radius coset whitening generalizes to any binary linear short code $`\mathcal{C}\subset\mathbb{F}_2^n`$ (including Reed–Muller, BCH, and quadratic residue headers) as follows: selecting $`u\notin\mathcal{C}`$ with $`d(u,\mathcal{C})\ge r`$ guarantees the lower transmitted weight bound $`\operatorname{wt}(w)\ge r`$ across $`u+\mathcal{C}`$, while simultaneously bounding the upper transmitted weight by $`\operatorname{wt}(w)\le n-r`$ holds if and only if $`d(u\oplus\mathbf{1},\mathcal{C})\ge r`$—a condition satisfied automatically whenever $`\mathcal{C}`$ is complement-closed ($`\mathbf{1}\in\mathcal{C}`$), and enforced as an explicit dual-distance constraint $`d(u,\mathcal{C})\ge r`$, $`d(u\oplus\mathbf{1},\mathcal{C})\ge r`$ when $`\mathbf{1}\notin\mathcal{C}`$ (excluding degenerate cases such as the odd-weight coset of the $`[3,2]`$ even-parity code, which contains $`\mathbf{1}`$). Whenever the chosen coset $`u+\mathcal{C}`$ contains a word of target balanced weight $`w_0`$ (such as $`\lfloor n/2\rfloor`$), choosing that coset representative $`u'=u\oplus c_0`$ ($`c_0\in\mathcal{C}`$) centers the idle ($`m=0`$) wire pattern at weight $`w_0`$ without altering the coset spectrum. Antipodal quotient decoding likewise generalizes from $`\mathbb{Z}_2`$ BPSK/contrast inversion to $`\mathbb{Z}_4`$ QPSK $`90^\circ`$ phase ambiguity whenever the underlying Gray-mapped binary image is invariant under the corresponding two-bit coordinate permutation plus coset mask, quotienting the codebook by 4 and reporting a 2-bit phase rotation index.

The carry-save Q16 reduction tree (60) extends to wide SIMD or GPU reductions over 2D/3D acquisition grids (joint time, frequency, Doppler, and spatial bounding-box sweeps): any reduction network of rounded binary `logadd_hi_q16` merges bounds additional outward-rounded fixed-point merge error above the incoming summary log-sum-exp to at most $`129\,D`$ Q16 units, where $`D`$ is the longest input-to-root path measured in rounded binary merges ($`D=K`$ for a balanced binary tree over $`2^K`$ hypotheses, whereas an independently implemented higher-radix multi-input primitive requires its own local rounding enclosure). Finally, glare-masked integer LLR stacking (62)–(63) generalizes to 32-bit Q16 accumulators for deep weak-signal integration ($`T \gt 256`$ frames), per-pixel or per-subcarrier inverse-variance weights $`w_i^{(t)}`$, and multi-antenna maximal-ratio LLR combining on integer-only DSPs and microcontrollers.

## 9. Complete 64-Theorem Zero-Mathlib Lean 4 Formalization Inventory and Empirical Performance Summary

### 9.1. Formal specification, proof bindings, and audit invariants

The formal project under `proofs/bobcat_bounds/` pins `leanprover/lean4:v4.35.0-rc2`. Its mathematical development uses Lean's standard foundations with no Mathlib dependency. The public ledger contains exactly 64 closed theorem entries in nine mathematical proof modules. Auxiliary lemmas and semantic witnesses are additional declarations and are excluded from this count.

For an ID $`i`$ and a printed name $`n`$, the public theorem is `BobcatBounds.`$`n`$, the independent specification is `Challenge.stmt_`$`i`$`_`$`n`$, and the binding is `Solution.sol_`$`i`$`_`$`n`$. IDs use two digits, including a leading zero for IDs 01–09. The line column of the following ledger gives the beginning of the exact proposition in `proofs/bobcat_bounds/Challenge.lean` at the pinned revision. The proposition summaries retain the major hypotheses and conclusions developed in Sections 3–8.

**Table 9:** Public module partition and reconciliation of the theorem count.

| Module | IDs | Count | Principal subject |
| :--- | :--- | :--- | :--- |
| `GF8` | 01–08 | 8 | Byte fields and transport |
| `CyclicRS` | 09–18 | 10 | Cyclic RS decoding |
| `Golay` | 19–24 | 6 | Extended Golay and Turyn search |
| `ADSB` | 25–30 | 6 | Mode S geometry |
| `Verify` | 31–42 | 12 | Evidence and decisions |
| `OSD` | 43–48 | 6 | Independent pivots and restricted solves |
| `Trellis` | 49–53 | 5 | Trellis search and circular certificates |
| `HF` | 54–61 | 8 | LDPC, QRN and HARQ |
| `Commit` | 62–64 | 3 | Protected output semantics |
| Total | 01–64 | 64 | Nine proof modules |

The audit in `AxiomAudit.lean` enforces six groups of checks.

1. **Specification isolation.** The challenge ledger imports the shared definitions and fixtures, with the standard initialization dependency. It imports no implementation proof module.
2. **Ledger integrity.** The 64 advertised names must identify unique genuine theorem declarations with conclusions passing the audit's non-vacuity conditions.
3. **Definitional equality.** The public theorem types are checked against the values of the corresponding challenge propositions using Lean's definitional equality operation. The solution bindings have the matching types and directly invoke the named proved results.
4. **Foundational dependencies.** The transitive axiom collection is restricted to the allowed standard set $`\{\texttt{propext},\texttt{Quot.sound},\texttt{Classical.choice}\}`$. The audited results introduce no additional axioms.
5. **Project declaration inspection.** The audit examines the project modules, including the definitions, fixtures, challenge, solution, aggregate module, proof modules and audit itself. The inspection covers 15 project modules and rejects the prohibited declarations, proof holes, vacuous results and compiler-trust reductions, including `Lean.ofReduceBool` and `Lean.trustCompiler`.
6. **Auxiliary exports and ground witnesses.** The audit checks the canonical rational scale and dual reweighting auxiliaries and 30 ground witness theorems. The witness test excludes the specified uninstantiated quantifiers, implications, trivial conclusions, and reflexive equalities or inequalities. It also checks invocation of the associated public theorem.

The 30 ground-witness IDs are

```math
\begin{gathered}
 09,\ 17,\ 24,\ 30,\ 31,\ 33,\ 34,\ 35,\ 36,\ 37,\ 38,\ 39,\ 40,\ 41,\ 42,\\
 43,\ 44,\ 46,\ 48,\ 50,\ 51,\ 52,\ 54,\ 55,\ 56,\ 60,\ 61,\ 62,\ 63,\ 64.
 \end{gathered}
```

These witnesses provide concrete checks of selected theorem applications. They do not establish every environmental premise for every deployment.

### 9.2. Complete public theorem ledger

**GF8 and CyclicRS, IDs 01–18.**

| ID | Public theorem name | Line | Principal proposition |
| :--- | :--- | :--- | :--- |
| 01 | `gf8_moduli_irreducible` | 18 | The four pinned degree-eight moduli admit none of the specified nontrivial factors. |
| 02 | `gf8_mul_inverse` | 23 | Field multiplication laws and the nonzero inverse $`x^{254}`$. |
| 03 | `gfni_affine_rows` | 32 | Packed zero-offset affine lanes equal parity rows and are binary-linear. |
| 04 | `gf8_forward_maps` | 39 | Three polynomial transports preserve the unit, generator image and multiplication. |
| 05 | `gf8_inverse_maps` | 54 | Both representation round trips and the packed identity map hold. |
| 06 | `ccsds_trace_dual` | 60 | Trace coordinates, pinned columns and the two inverse conversions agree. |
| 07 | `ccsds_dual_gfni` | 69 | Direct dual transport equals conventional conversion followed by field transport. |
| 08 | `gf8_transport_groupoid` | 78 | Representation transports compose, invert and preserve field operations, including step $`11\mapsto146`$. |
| 09 | `rs_roots_distinct` | 93 | Valid positions and roots are nonzero and pairwise distinct. |
| 10 | `rs_systematic_shortening` | 102 | Encoding preserves the message, has zero syndromes and commutes with leading zeros. |
| 11 | `rs_modified_syndromes` | 115 | The erasure-modified sequence of length $`r-e`$ equals its unknown-error sum. |
| 12 | `bm_prefix_minimal` | 131 | Each normalized BM prefix gives a minimal generating recurrence and nonzero scale. |
| 13 | `ribm_scaled_equivalence` | 141 | Inversion-free recurrence and evaluator share a nonzero scale. The bounded 49-byte packing extracts correctly. |
| 14 | `bm_locator_exact` | 169 | Within the mixed radius the unknown-error locator and degree are exact. |
| 15 | `chien_simple_roots` | 190 | Reciprocal roots identify the active positions and have nonzero derivatives. |
| 16 | `forney_magnitude_exact` | 203 | The scaled evaluator and derivative recover each active magnitude. |
| 17 | `rs_decode_radius` | 223 | Hard decoding recovers the unique codeword under $`2t+e\le r`$. |
| 18 | `rs_decode_transport` | 242 | Encoding and hard decoding commute with the specified forward and inverse transports. |

**Golay and ADSB, IDs 19–30.**

| ID | Public theorem name | Line | Principal proposition |
| :--- | :--- | :--- | :--- |
| 19 | `golay_systematic_bijection` | 260 | Linear systematic encoder, injection and pinned parity rows. |
| 20 | `golay_spectrum_distance` | 269 | Exact 4,096-word enumerator and distance eight. |
| 21 | `golay_doubly_even_self_dual` | 275 | Weights divisible by four and membership equivalent to orthogonality. |
| 22 | `turyn_partition_bijective` | 279 | Message and Turyn coordinates are inverse, with independent octet complements. |
| 23 | `turyn_ml_optimal` | 297 | The 512-triple absolute-correlation search attains the exact minimum disagreement. |
| 24 | `golay_bdd_exact` | 315 | Weight-at-most-three leaders are unique and recover the message. |
| 25 | `mode_s_even_weight` | 326 | Every zero-syndrome Mode S word has even weight. |
| 26 | `mode_s_pair_injective` | 332 | All one- and two-bit supports have distinct nonzero syndromes. |
| 27 | `mode_s_no_weight_one_to_five` | 341 | No nonzero zero-syndrome word has weight below six. |
| 28 | `mode_s_weight_six` | 347 | The pinned six-exponent polynomial support ($`i_{\mathrm{wire}}=111-i_{\mathrm{exp}}`$: wire bits $`4,30,54,77,110,111`$) has weight six and zero syndrome. |
| 29 | `mode_s_dmin_six` | 353 | Distance six, 224 minimum words, 2,240 triple collisions and 225,685 occupied residues. |
| 30 | `mode_s_three_error_ambiguity` | 396 | Two codewords share an observation at distance three, ruling out universal correction. |

**Verify, IDs 31–42.**

| ID | Public theorem name | Line | Principal proposition |
| :--- | :--- | :--- | :--- |
| 31 | `llr_clamp_safe` | 412 | Symmetric Q8 range, sign, zero and signed 64-bit accumulation bounds. |
| 32 | `logadd_table_encloses` | 429 | Exact integer-power inequalities for every table index, directed gap and far tail. |
| 33 | `lse_fold_sound` | 446 | Existence of a valid rational witness and preservation of total-mass enclosure under folding. |
| 34 | `posterior_odds_monotone` | 468 | Winner increases and denominator decreases preserve the odds threshold and error bound. |
| 35 | `posterior_tail_conservative` | 476 | Upper null, rival and omitted masses give a conservative posterior decision. |
| 36 | `forney_erasure_optimal` | 511 | A maximal candidate and the odds threshold minimize the specified erasure loss. |
| 37 | `np_likelihood_optimal` | 524 | The finite likelihood-ratio test maximizes alternative mass at its null budget. |
| 38 | `sign_mixture_null_mean` | 533 | Exact template mean one and subprobability-mixture mean at most one. |
| 39 | `np_pfa_bound_log2` | 550 | The multi-look false-acceptance mass is at most $`2^{-F}`$ of total null mass. |
| 40 | `joint_check_no_double_credit` | 563 | Conditioning twice is idempotent. Bijective CRC folding preserves the mass split. |
| 41 | `decision_cell_posterior` | 585 | The calibrated event and loss premises imply the cross-multiplied posterior bound. |
| 42 | `verified_commit_required` | 600 | Successful soft completion implies a fully eligible verified ticket and staged output. |

**OSD and Trellis, IDs 43–53.**

| ID | Public theorem name | Line | Principal proposition |
| :--- | :--- | :--- | :--- |
| 43 | `mrip_transform_invertible` | 627 | Basis availability implies elimination success, two-sided inverse and identity pivots. |
| 44 | `mrip_weight_maximal` | 645 | Greedy independent selection in descending weight order maximizes basis weight. |
| 45 | `osd_shell_complete` | 658 | Exact shell cardinality and membership, uniqueness and row-XOR linearity. |
| 46 | `osd_ml_stop_sufficient` | 670 | The sorted-pivot bound suffices for global ML and the strict uniqueness conclusion. |
| 47 | `ebch128_distance_22` | 695 | Generator roots, injectivity, parity, weight lower bound and an attaining weight-22 witness. |
| 48 | `restricted_erasure_exact` | 710 | Independent restricted systems are unique when consistent. Residual pivots and Mode S windows satisfy the stated properties. |
| 49 | `syndrome_cut_ml` | 735 | Cut-path equivalence, minimum existence, span and basis properties, and section statistics 14,972 and 220. |
| 50 | `viterbi_list_partition` | 753 | Acyclic ACS validity, exhaustive disjoint last-deviation partition and frontier invariants. |
| 51 | `wava_trace_closed` | 804 | Circular initialization, four-pass closure, common translation and periodic-potential bound. |
| 52 | `wava_fixed_point_sound` | 857 | Tie erasure consistency, single-source optimality and tie equivalence, circular certificates. |
| 53 | `line_trellis_ml` | 1009 | Legal line sequences correspond to the specified trellis paths and their ML costs. |

**HF and Commit, IDs 54–64.**

| ID | Public theorem name | Line | Principal proposition |
| :--- | :--- | :--- | :--- |
| 54 | `ldpc_systematic_kernel` | 1048 | Generic systematic kernel equality, TC128 inverse and generator fixture, and FreeDV projection relations. |
| 55 | `minsum_layer_bounded` | 1096 | Tie-safe exclusion, bounded messages and totals, and valid dual-check lower-bound updates. |
| 56 | `qrn_bounded_odd_monotone` | 1188 | Positive scale, blanking implication and bounded odd monotone tone conversion. |
| 57 | `qc_systematic_unique` | 1199 | The QC recurrence satisfies every check and uniquely fixes parity for a positive lift. |
| 58 | `qc_lifts_no_four_cycles` | 1209 | Five lifts have no four-cycles and satisfy the first-block weight and distance properties. |
| 59 | `ir_prefix_nested` | 1231 | Parity permutation, pinned lengths and contiguous systematic and parity partitions. |
| 60 | `harq_merge_likelihood` | 1263 | Reachable-state sums, visits, normalizers, integer bounds and exact repeated-observation disagreement. |
| 61 | `harq_replay_no_change` | 1283 | Rejected or replayed rounds preserve state and invalid transitions fail. |
| 62 | `failure_no_store` | 1308 | Failure preserves the specified protected output, report, trace, ticket and batch state. |
| 63 | `batch_commit_atomic` | 1344 | All-lane validation, ticket eligibility and exact successful prefix writes with preserved suffixes. |
| 64 | `ack_reference_sound` | 1506 | Under a true matching reference, ACK commitment implies verified payload equality and the specified 16-byte store. |

### 9.3. Empirical performance summary

The numerical evidence comes from the certified 9980X verification bundle (`quality.csv`, `latency.csv`, `alarms.csv`, `isa_scaling.csv`, and `golden.csv`, recorded from build `98ad90ce488b` and archived in `results/` at revision `2f1083bd`) together with the multi-hypothesis short-block certification harness (`tests/golay/optical_batch.cpp`, executable target `test_golay_optical_batch --cert`), the out-of-tree open-source competitor shootout (`results/oss_competitors.csv`, `c8f1606de4b0`), and their benchmark specification at revision `2f1083bd` [4].

**Sensitivity methodology.** The 514 rows in `quality.csv` evaluate 19 verified public-API decoder comparisons plus one ungated search-only inner-kernel comparison (`P_golay_m17_search`, which invokes raw Turyn search without `bobcat_verify`) over seeded coherent AWGN frames with 4,500 frames per SNR step. A failed frame is either a rejection or an incorrect output. The reconstruction uses the smoothed proportion

```math
\widehat p_i=
 \frac{N_{{\rm rejected},i}+N_{{\rm wrong},i}+1/2}{N_i+1}. \tag{66}
```

Apply weighted nonincreasing isotonic regression over the ordered SNR points. For adjacent fitted values bracketing $`10^{-2}`$, interpolate linearly in $`\log_{10}\widehat p`$. The quoted gain is the unrounded reference crossing minus the unrounded Bobcat crossing, rounded to two decimal places.

**Table 10:** Reconstructed 1% FER crossings from the certified quality CSV
(19 verified public-API comparisons plus one search-only kernel row
marked $`^*`$). All numerical columns are in dB.

| Matched workload | Bobcat | Reference | Gain |
| :--- | :--- | :--- | :--- |
| RFID Gen2 EPC list 16 versus pair slicing | 7.36 | 12.53 | 5.16 |
| $`K=9`$ WAVA $`(128,64)`$ versus hard circular | 2.89 | 7.65 | 4.76 |
| QR 1-H $`(208,72)`$ bit OSD-2 versus byte RS | 3.44 | 7.86 | 4.42 |
| BLE Coded $`S=2`$ list 16 versus hard | 7.12 | 10.55 | 3.43 |
| QR format $`(30,5)`$, two-copy ML versus hard | 4.60 | 7.95 | 3.34 |
| ADS-B DF17 opt-in soft repair versus hard CRC-24 | 6.21 | 9.43 | 3.22 |
| QR version $`(36,6)`$, two-copy ML versus hard | 4.15 | 7.12 | 2.97 |
| eBCH$`(128,64)`$ OSD-3 versus radius-ten BDD | 2.31 | 4.97 | 2.66 |
| FM0, 128 bits, MLSE versus pair slicing | 9.65 | 11.86 | 2.21 |
| M17 Golay $`(24,12)`$ Turyn search versus hard $`t=3^*`$ | 3.10 | 5.07 | 1.97 |
| M17 Golay $`(24,12)`$ public NP versus matched-$`H_0`$ hard $`t=3`$ | 3.15 | 5.05 | 1.90 |
| Open HF control $`(128,64)`$ WAVA versus hard | 2.16 | 3.96 | 1.80 |
| $`K=7`$, 144 bits, soft versus hard-input | 3.63 | 5.37 | 1.74 |
| M17 Golay $`(24,12)`$ 16:1-odds versus ungated hard $`t=3`$ | 3.92 | 5.17 | 1.25 |
| CCSDS TC128 OSD-3 versus BP-25 | 3.01 | 4.20 | 1.19 |
| FreeDV DATAC0 OSD-2 versus BP-25 | 3.13 | 4.28 | 1.14 |
| QR RS$`(44,28)`$ 64-lane GMD/Chase versus hard $`t=8`$ | 5.48 | 6.19 | 0.71 |
| FT8 $`(174,91)`$ BP and OSD-3 versus BP-25 | 2.69 | 3.29 | 0.60 |
| POCSAG $`(32,21)`$ soft ML versus hard $`t=2`$ | 5.66 | 6.02 | 0.36 |
| MSK144 $`(128,80)`$ BP and OSD-2 versus BP-25 | 3.58 | 3.83 | 0.25 |

Each pair uses its harness framing and reference observations; for example, the offline ADS-B DF17 fixture supplies a known 24-bit address and confirmed-track flag, the open HF control fixture supplies post-acquisition reference entries, and the search-only row `P_golay_m17_search` ($`^*`$) measures raw inner-kernel separation without `bobcat_verify`. These observations affect the decision gates. The table therefore supports comparisons within the displayed pairs. It does not establish a common over-the-air link budget across all profiles or a confidence interval for each fitted crossing.

**Latency and selector scaling.** The certified `latency.csv` contains 870 measurement rows across 33 cells (31 verified public-API workloads plus two inner search-kernel benchmarks, `K_golay_turyn_ml` and `K_osd_qr1h_ord2`) and the corresponding reference measurements where available. The documented platform is an AMD Ryzen Threadripper 9980X, GCC 13.3.0 with `-O3`, pinned CPU 16, automatic dispatch selecting AVX-512 GFNI, per-call timestamp-counter tail tracking, and warm cache conditions. For each cell the median is formed from the 15 block values $`\mathrm{ns}/\mathrm{jobs}`$.

**Table 11:** Selected warm median service times from the certified latency
campaign (inner search-kernel rows marked $`^*`$). Units are nanoseconds
per job.

| Workload | Bobcat | Matched reference |
| :--- | :--- | :--- |
| Quantize 128 (`Q12 -> Q8`) | 16.293 | 116.166 |
| Verification, 64 candidates (analytic) | 208.424 | 12692.827 |
| Circular $`K=9`$, 64 data bits, 4-pass WAVA | 2292.996 | 155866.354 |
| Convolutional $`K=7`$, 1,024 data bits | 7638.419 | 150155.556 |
| HF QRN, $`16\times32`$ tones, nine pilots | 214.333 | 1119.888 |
| FT8 BP-25 | 1492.094 | 9747.694 |
| FT8 with OSD-2 | 2066.822 | – |
| DATAC0 with OSD-2 | 2864.467 | – |
| TC128 with OSD-3 | 1267.875 | – |
| BHF1 HARQ, $`k=512`$, two versions | 53431.917 | – |
| M17 Golay analytic soft decoding | 1452.433 | 233280.425 |
| M17 Golay Turyn ML kernel$`^*`$ | 20.838 | 230176.183 |
| eBCH$`(128,64)`$ OSD-2 | 12853.500 | 568944.458 |
| eBCH$`(128,64)`$ OSD-3 | 67858.625 | – |
| QR 1-H $`(208,72)`$ bit OSD-2 kernel$`^*`$ | 10138.440 | 47548.583 |
| QR RS$`(44,28)`$ hard, batch 64, per word | 24.131 | 3251.753 |
| QR RS$`(44,28)`$ soft 64-lane GMD-Chase | 2792.494 | 197960.146 |
| QR format $`(30,5)`$ two-copy ML | 410.229 | 3921.442 |
| BLE Coded $`S=2`$, list eight | 3618.512 | – |
| Experimental ADS-B DF17 | 4979.108 | – |

Dashes indicate comparisons omitted from the certified harness. All 33 of 33 latency cells, 20 of 20 quality pairs, 18 of 18 canonical $`H_0`$ null-noise suites, and 84 of 84 cross-ISA golden rows pass `scripts/verify_perf_gates.py` with zero hot-path heap allocations.

A distinct 60-row selector campaign in `isa_scaling.csv` compares six execution selectors across ten workloads.

**Table 12:** Selected ISA-scaling medians in nanoseconds per job from the
certified selector campaign.

| Workload | Scalar | AVX-512 GFNI |
| :--- | :--- | :--- |
| Quantization and 64-candidate verification | 389.81 | 220.57 |
| QR RS$`(44,28)`$ hard, batch 64, per word | 2344.88 | 24.31 |
| $`K=9`$ circular decoding | 103189.55 | 2505.78 |
| HF QRN, $`16\times32`$ | 1025.87 | 211.07 |
| M17 Golay cell-gated Turyn ML | 1505.45 | 369.27 |
| FT8 BP-25 | 2780.09 | 1477.80 |
| eBCH$`(128,64)`$ OSD-2 | 28988.08 | 13425.73 |
| BHF1 two-version HARQ | 273881.99 | 53536.12 |

The separate `results/oss_competitors.csv` campaign uses CPU 40. Its recorded $`K=9`$ comparison gives 6,830.3 ns for Bobcat and 8,042.2 ns for the libcorrect SSE4.1 workload, with both accepting the 64-frame bank. Different verification and interface contracts limit the interpretation of such comparisons. The archived x86 measurements provide no direct ARM latency result.

**Null campaign and conformance.** The 18 rows of `alarms.csv` comprise sixteen suites with 3,145,728 trials and two suites with 50,331,648 trials. Thus

```math
16(3145728)+2(50331648)=150994944.
```

The recorded packet acceptance, unverified commitment, and dedicated `H0_vara_ack` false-ACK counts are all zero across all suites. The campaign includes Gaussian null samples, impulsive tests, data DC bias with unbiased references, and mixed post-trigger reference fixtures. The documented split contains 95,944,704 zero-mean reference exposures and 55,050,240 post-trigger constant-reference exposures. The latter exercise null data after a simulated acquisition event.

Complementing the 18 canonical `alarms.csv` suites, `test_golay_optical_batch --cert` certifies multi-hypothesis `M17` `bobcat_short_decode_batch` (`BOBCAT_SHORT_ML`, 21-level balanced competing-look partition folding, Bonferroni `effective_looks` Neyman–Pearson gating at `fa_bits`$`{}=24`$, `odds_bits`$`{}=6`$, zero-mean Gaussian Q3 observations at $`\sigma=\sqrt{0.5}`$ paired with 128 independent zero-mean Gaussian Q3 reference observations) across $`12{,}000{,}000`$ independent multi-look null-noise decisions ($`3{,}000{,}000`$ decisions per cell, $`2{,}310{,}000{,}000`$ raw hypothesis looks and $`3{,}465{,}000{,}000`$ effective polarity looks), recording zero false accepts and zero caller mutations across all four cells (Table 13, one-sided 95% Clopper–Pearson empirical false-accept ceiling $`1-0.05^{1/3{,}000{,}000}=9.986\times 10^{-7} \lt 10^{-6}`$ per cell).

**Table 13:** Multi-hypothesis short-block null-noise ($`H_0`$) certification
from `test_golay_optical_batch --cert` (`fa_bits`$`{}=24`$,
`odds_bits`$`{}=6`$, Gaussian Q3 $`\sigma=\sqrt{0.5}`$ with 128 Q3
reference observations).

| Cell | Coset and polarity flags | Decisions | Looks (eff.) | Full-tensor digest | Accepts | Mut. |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `batch_L129_plain` | `coset`$`{}=0`$, `flags`$`{}=0`$ | 3,000,000 | 129 (129) | `8ce382984e8f5c96` | 0 | 0 |
| `batch_L129_pol_inv` | $`\texttt{0x208104}`$, `POL_INV`, `HALF` | 3,000,000 | 129 (258) | `27793ab41c0abc31` | 0 | 0 |
| `batch_L256_plain` | `coset`$`{}=0`$, `flags`$`{}=0`$ | 3,000,000 | 256 (256) | `e47025d57ff6b26f` | 0 | 0 |
| `batch_L256_pol_inv` | $`\texttt{0x208104}`$, `POL_INV`, `HALF` | 3,000,000 | 256 (512) | `c5ef45986053155e` | 0 | 0 |

On `x86-64`, the 84-row `golden.csv` artifact represents twelve profile fixture sets across seven `x86-64`-exercised selectors including automatic dispatch; its aggregate 43,008 `x86-64` cases report zero bit mismatches, zero stores on error, and zero hot-path allocations. Separately on `aarch64`, `test_cross_isa` verifies bit-exact equivalence across `Auto`, `Scalar`, and baseline `ARMv8.0-A NEON`.

**Reproduction boundary.** The source inspection for this disclosure reconciled the named theorems with the challenge and solution ledgers, checked the Lean source units using the existing compiled imports, and compared both full Q16 arrays. The statistical crossing and selected latency aggregations were reconstructed from the committed CSVs. The existing Lean imports were used without a clean rebuild. No new radio campaign or processor benchmark was performed for this manuscript. The formal results establish properties of the specified Lean models. A full end-to-end refinement proof from the C++ and intrinsics through a production compiler and target processor lies outside the stated proof inventory.

## 10. Prior Art Positioning, Academic Citations, and Attribution

The disclosed constructions build on established coding and statistical theory. Viterbi's dynamic programming algorithm and the tail-biting work of Shao, Lin and Fossorier provide the trellis foundations [23, 24]. The specific subject matter of INV-B1 includes the integer-factor selection test, width dispatch, finite-memory range model, distinct renormalization schedules, translation reuse, closure checks and original-unit verification.

Comparison networks and compact median selection have an extensive literature [25, 26]. INV-B2 records the ordered nine-input schedule together with the calibrated squared-median scale, bounded integer transform, strict blanking inequality and vector saturation shortcuts. This disclosure makes no claim of first discovery of a nine-input median network.

The statistical foundations of INV-B3 include the likelihood-ratio principle, erasure decisions, binomial confidence bounds and exact finite arithmetic [27, 28, 29]. The disclosed combination includes the declared look budget, sign-mixture bound, omitted alternative accounting, complete Q16 fixture parity, dual-potential reweighting, calibrated affine-code scoring, and the staged commitment requirement.

MacKay's sparse-graph constructions and Chen–Fossorier normalized decoding provide relevant LDPC context [30, 31]. Repeated-transmission combining has a long history, including Chase's code-combining work [32]. INV-B4 identifies the specific exclusive-minimum shuffle partition, signed accumulation bounds, 24 pinned shift triples, parity permutation, five-lift prefix schedule and replay-safe combining state.

The error-correction lineage of INV-B5 includes Golay's codes, the BCH constructions, Reed–Solomon polynomial codes, Massey's shift-register synthesis, and the ordered-reliability search of Fossorier and Lin [33, 36, 37, 38, 39, 40]. Cantor's finite-field methods and the polynomial basis of Lin, Chung and Han provide relevant transform context [41, 42]. The manuscript supplies concrete coordinate permutations, field matrices, quotient signs, erasure restrictions and shared verification rules so these combinations can be independently reconstructed.

Coset-leader weight distributions and the Steiner $`S(5,8,24)`$ octad design of the extended binary Golay code, together with Bonferroni family-wise multiple-testing calibration, belong to classical coding and detection theory [33, 34, 35, 27, 28, 29]. INV-B6 specifies the concrete chronological MSB-first covering-radius-four coset masks ($`\texttt{0x00208104}`$ and caller-selected DC-centered weight-twelve coset representatives such as $`\texttt{0x00B4B554}`$), the four-profile Class A complement-closed half-space and polarity quotient versus six-profile Class B merged-list dual-polarity search, the 256-look streaming chunk schedule with exact Neyman–Pearson pre-check short-circuiting, the 21-level binary carry-save Q16 competing-look partition tree with fractional Q16 null-prior shift, the zero-float glare-masked Q15 round-half-up peak-normalized 8-bit LLR combiner, and the clean-room `qr_header`, `adsb`, and `rfid` protocol encoders within the 56-function C99 surface.

FT8 framing and operating context are attributed to the WSJT-X work of Franke, Somerville and Taylor [43]. FreeDV and Codec2 context is attributed to David Rowe and the respective contributors [44]. POCSAG and Mode S applications should be interpreted with the relevant paging and surveillance specifications [45, 46]. The SIMD table-lookup literature and subsequent erasure-coding patent and litigation records are cited strictly from published sources [15, 16, 17, 18, 19, 20].

The permanent innovation identifiers organize the disclosed combinations, their derivations, and the parameterized embodiments. The historical patent references and standards citations are supplied for technical search and provenance. No conclusion concerning priority, infringement, essentiality, or enforceability of an individual claim follows solely from the ordering of these references.

## References

1. C. A. Taylor, *Bobcat: Wireless and Short-Block Forward Error Correction*, BSD-3-Clause source distribution, [revision 2f1083bd](https://github.com/catid/bobcat/tree/2f1083bd56f318a52abae69bbcdb01cc23353da1) (parent `2a91d834`). Primary artifacts include `README.md`, `include/bobcat/bobcat.h`, `src/bobcat.map`, and the `src/` implementation tree.
2. C. A. Taylor, *Bobcat Mathematical Specification and Implementation Notes*, revision 2f1083bd. [Mathematical overview](https://github.com/catid/bobcat/blob/2f1083bd/math.md), [detailed index](https://github.com/catid/bobcat/blob/2f1083bd/math_details.md), [source-level arithmetic](https://github.com/catid/bobcat/blob/2f1083bd/code_math.md), and [mathematical chapters 01–06](https://github.com/catid/bobcat/tree/2f1083bd/docs/math).
3. C. A. Taylor, *BobcatBounds: Zero-Mathlib Lean 4 Proof Suite*, revision 2f1083bd. [Proof inventory](https://github.com/catid/bobcat/blob/2f1083bd/proofs/bobcat_bounds/README.md), [independent proposition ledger](https://github.com/catid/bobcat/blob/2f1083bd/proofs/bobcat_bounds/Challenge.lean), [solution bindings](https://github.com/catid/bobcat/blob/2f1083bd/proofs/bobcat_bounds/Solution.lean), and [axiom and witness audit](https://github.com/catid/bobcat/blob/2f1083bd/proofs/bobcat_bounds/AxiomAudit.lean).
4. C. A. Taylor, *Bobcat Benchmarks and Reproducibility Artifacts*, [benchmark description](https://github.com/catid/bobcat/blob/2f1083bd/BENCHMARKS.md) (revision 2f1083bd) and certified 9980X verification artifacts in `results/`. The numerical source files are `quality.csv`, `latency.csv`, `alarms.csv`, `golden.csv`, `isa_scaling.csv`, and `oss_competitors.csv`, together with `tests/golay/optical_batch.cpp`.
5. United States Code, [Title 35, § 102](https://uscode.house.gov/us/usc/119-124/t35/s102/), Conditions for patentability and novelty.
6. European Patent Office, [European Patent Convention, Article 54](https://www.epo.org/en/legal/epc/2020/a54.html), Novelty.
7. World Intellectual Property Organization, Regulations under the Patent Cooperation Treaty, [Rule 33, Relevant Prior Art](https://www.wipo.int/en/web/pct-system/texts/rules/r33), and [Rule 64, Prior Art for International Preliminary Examination](https://www.wipo.int/en/web/pct-system/texts/rules/r64).
8. C. Berrou, A. Glavieux, and P. Thitimajshima, "Near Shannon limit error-correcting coding and decoding: Turbo-codes (1)," *Proceedings of the IEEE International Conference on Communications*, Geneva, 1993, vol. 2, pp. 1064–1070.
9. C. Berrou, "Error-correction coding method with at least two systematic convolutional codings in parallel, corresponding iterative decoding method, decoding module and decoder," [US5446747A](https://patents.google.com/patent/US5446747A/en), U.S. filing April 16, 1992, grant August 29, 1995.
10. Qualcomm, [Qualcomm enters France Telecom's turbo codes licensing program for 3G](https://www.qualcomm.com/news/releases/2003/11/qualcomm-enters-france-telecoms-turbo-codes-licensing-program-3g), corporate announcement, 2003.
11. M. Luby, A. Shokrollahi, M. Watson, and T. Stockhammer, [Raptor Forward Error Correction Scheme for Object Delivery](https://www.rfc-editor.org/info/rfc5053), IETF RFC 5053, October 2007.
12. M. Luby, A. Shokrollahi, M. Watson, T. Stockhammer, and L. Minder, [RaptorQ Forward Error Correction Scheme for Object Delivery](https://www.rfc-editor.org/info/rfc6330), IETF RFC 6330, August 2011.
13. Qualcomm, [Qualcomm unveils RaptorQ product for enhanced digital content delivery](https://www.qualcomm.com/news/releases/2010/10/qualcomm-unveils-raptorq-product-enhanced-digital-content-delivery), corporate announcement, October 2010.
14. Internet Engineering Task Force, [Intellectual property rights disclosure 2554](https://datatracker.ietf.org/ipr/2554/), Qualcomm disclosure concerning RFC 6330 (RaptorQ) and the stated licensing conditions.
15. W. Macy, E. Debes, Y.-K. Chen, and M. Yeung, "Method and apparatus for parallel table lookup using SIMD instructions," [US20040054879A1](https://patents.google.com/patent/US20040054879A1/en), application 10/612,592, filed July 1, 2003, published March 18, 2004.
16. W. Macy, E. Debes, Y.-K. Chen, and M. Yeung, "Method and apparatus for parallel table lookup using SIMD instructions," [US7739319B2](https://patents.google.com/patent/US7739319B2/en), granted June 15, 2010.
17. J. S. Plank, K. M. Greenan, and E. L. Miller, "Screaming fast Galois field arithmetic using Intel SIMD instructions," [*11th USENIX Conference on File and Storage Technologies (FAST '13)*](https://www.usenix.org/conference/fast13/technical-sessions/presentation/plank_james_simd), February 2013, pp. 299–306.
18. StreamScale, Inc., [U.S. Patent 8,683,296 B2](https://patents.google.com/patent/US8683296B2/en), application 13/341,833, filed December 30, 2011, granted March 25, 2014.
19. J. S. Plank and collaborators, [GF-Complete technical report and software distribution notice](https://web.eecs.utk.edu/~jplank/plank/papers/CS-13-716.html), University of Tennessee, Technical Report CS-13-716.
20. *StreamScale, Inc. v. Cloudera, Inc.*, U.S. District Court for the Western District of Texas, case 6:21-cv-00198-ADA, [filed litigation document 44](https://insight.rpxcorp.com/litigation_documents/14260429).
21. 3GPP and ETSI, [TS 38.212, NR multiplexing and channel coding](https://www.etsi.org/deliver/etsi_ts/138200_138299/138212/16.15.00_60/ts_138212v161500p.pdf), ETSI TS 138 212, version 16.15.0.
22. European Telecommunications Standards Institute, [Intellectual property rights policy and declaration resources](https://www.etsi.org/resources/intellectual-property-rights/).
23. A. J. Viterbi, "Error bounds for convolutional codes and an asymptotically optimum decoding algorithm," *IEEE Transactions on Information Theory*, vol. 13, no. 2, pp. 260–269, 1967. [DOI 10.1109/TIT.1967.1054010](https://doi.org/10.1109/TIT.1967.1054010).
24. R. Y. Shao, S. Lin, and M. P. C. Fossorier, "Two decoding algorithms for tailbiting codes," *IEEE Transactions on Communications*, vol. 51, no. 10, pp. 1658–1665, 2003. [DOI 10.1109/TCOMM.2003.818084](https://doi.org/10.1109/TCOMM.2003.818084).
25. D. E. Knuth, *The Art of Computer Programming*, vol. 3, *Sorting and Searching*, second edition, Addison-Wesley, 1998, Section 5.3.4.
26. A. W. Paeth, "Median finding on a $`3\times3`$ grid," in A. S. Glassner, ed., *Graphics Gems*, Academic Press, 1990. See also the [archived 1997 median-selection discussion](https://groups.google.com/g/sci.image.processing/c/cACgmWNZYZA).
27. J. Neyman and E. S. Pearson, "On the problem of the most efficient tests of statistical hypotheses," *Philosophical Transactions of the Royal Society of London, Series A*, vol. 231, pp. 289–337, 1933.
28. G. D. Forney, Jr., "Exponential error bounds for erasure, list, and decision feedback schemes," *IEEE Transactions on Information Theory*, vol. 14, no. 2, pp. 206–220, 1968. [DOI 10.1109/TIT.1968.1054129](https://doi.org/10.1109/TIT.1968.1054129).
29. C. J. Clopper and E. S. Pearson, "The use of confidence or fiducial limits illustrated in the case of the binomial," *Biometrika*, vol. 26, no. 4, pp. 404–413, 1934. [DOI 10.1093/biomet/26.4.404](https://doi.org/10.1093/biomet/26.4.404).
30. D. J. C. MacKay, "Good error-correcting codes based on very sparse matrices," *IEEE Transactions on Information Theory*, vol. 45, no. 2, pp. 399–431, 1999. [DOI 10.1109/18.748992](https://doi.org/10.1109/18.748992).
31. J. Chen and M. P. C. Fossorier, "Near optimum universal belief propagation based decoding of low-density parity check codes," *IEEE Transactions on Communications*, vol. 50, no. 3, pp. 406–414, 2002. [DOI 10.1109/26.990903](https://doi.org/10.1109/26.990903).
32. D. Chase, "Code combining—a maximum-likelihood decoding approach for combining an arbitrary number of noisy packets," *IEEE Transactions on Communications*, vol. 33, no. 5, pp. 385–393, 1985. [DOI 10.1109/TCOM.1985.1096314](https://doi.org/10.1109/TCOM.1985.1096314).
33. M. J. E. Golay, "Notes on digital coding," *Proceedings of the IRE*, vol. 37, no. 6, p. 657, 1949.
34. F. J. MacWilliams and N. J. A. Sloane, *The Theory of Error-Correcting Codes*, North-Holland, Amsterdam, 1977, Chs. 5 and 20.
35. C. E. Bonferroni, "Teoria statistica delle classi e calcolo delle probabilità," *Pubblicazioni del R. Istituto Superiore di Scienze Economiche e Commerciali di Firenze*, vol. 8, pp. 3–62, 1936; see also S. Holm, "A simple sequentially rejective multiple test procedure," *Scandinavian Journal of Statistics*, vol. 6, no. 2, pp. 65–70, 1979.
36. A. Hocquenghem, "Codes correcteurs d'erreurs," *Chiffres*, vol. 2, pp. 147–156, 1959.
37. R. C. Bose and D. K. Ray-Chaudhuri, "On a class of error correcting binary group codes," *Information and Control*, vol. 3, no. 1, pp. 68–79, 1960.
38. I. S. Reed and G. Solomon, "Polynomial codes over certain finite fields," *Journal of the Society for Industrial and Applied Mathematics*, vol. 8, no. 2, pp. 300–304, 1960. [DOI 10.1137/0108018](https://doi.org/10.1137/0108018).
39. J. L. Massey, "Shift-register synthesis and BCH decoding," *IEEE Transactions on Information Theory*, vol. 15, no. 1, pp. 122–127, 1969.
40. M. P. C. Fossorier and S. Lin, "Soft-decision decoding of linear block codes based on ordered statistics," *IEEE Transactions on Information Theory*, vol. 41, no. 5, pp. 1379–1396, 1995. [DOI 10.1109/18.412683](https://doi.org/10.1109/18.412683).
41. D. G. Cantor, "On arithmetical algorithms over finite fields," *Journal of Combinatorial Theory, Series A*, vol. 50, pp. 285–300, 1989.
42. S.-J. Lin, W.-H. Chung, and Y. S. Han, [Novel polynomial basis and its application to Reed–Solomon erasure codes](https://arxiv.org/abs/1404.3458), arXiv:1404.3458, 2014.
43. S. Franke, B. Somerville, and J. Taylor, [The FT4 and FT8 communication protocols](https://wsjt.sourceforge.io/FT4_FT8_QEX.pdf), *QEX*, July/August 2020.
44. D. Rowe and the FreeDV and Codec2 contributors, [FreeDV specification](https://freedv.org/freedv-specification/), digital voice and data modem documentation.
45. International Telecommunication Union, *Codes and formats for radio paging*, Recommendation ITU-R M.584-2, 1997.
46. RTCA, *Minimum Operational Performance Standards for 1090 MHz Extended Squitter Automatic Dependent Surveillance–Broadcast (ADS-B) and Traffic Information Services–Broadcast (TIS-B)*, DO-260B, 2009.
