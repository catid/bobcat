# Bobcat 1.0.0 in five minutes

A weak negative reading and a strong negative reading both look like a one after slicing. If a parity check fails, which one would you change? Bobcat keeps the strengths so a decoder can answer that question.

[General bit FEC](docs/math/08-general-bit-fec-and-list-search.md) · [Companion codecs](math_details.md) · [Verification](docs/math/01-verification-and-vtc.md) · [Proofs](docs/math/06-formal-proofs-map.md)

## A distance measured in evidence

For `libbobcat`, define $`L_i=\ln(P_i(0)/P_i(1))`$ and $`q_i=\mathrm{clip}(\mathrm{round}(8L_i),-127,127)`$. The API calls the signed byte format Q4. Slice $`h_i=\mathbf{1}[q_i\lt0]`$. A zero contributes no evidence.

```math
D(c)=\sum_{i:c_i\ne h_i}\lvert q_i\rvert .
```

Under independent observations and equal priors, taking the less likely bit costs the magnitude of its log-likelihood ratio. Subtracting the hard slice's common cost leaves this sum. Two disagreements of weights 1 and 2 cost less than one of weight 9.

Before clipping, rounding changes a reading by at most half a unit, or **1/16 nat**. Between two candidate words at Hamming distance $`d`$, equal positions cancel, so the error in their log-likelihood difference is at most $`d/16`$ nats. Clipping and the search kernels' additional metric limits require separate accounting.

## One API, several codes

The sender takes $`k`$ message bits and sends $`n`$ bits, packed low bit first. Both ends derive the same code from the sizes. The receiver's effort and scratch limit never appear on the wire.

| First applicable case | Wire rule and decoding idea |
| --- | --- |
| $`k=n`$ | Identity. Slice the observations and honor known message bits. |
| $`k=1`$ | Repetition. The sign of the sum selects the more likely bit. |
| $`n\le96`$ | Synthesize a short extended BCH check matrix on the fly with zero stored code tables. Use 4-octad Walsh–Hadamard / nibble-LUT exact ML and ranked list search through 32 bits, or reliability-ordered OSD and Order-4 Box-and-Match through 96 bits. |
| $`97\le n\le1024`$, one redundant bit | Even parity. For an odd hard slice, the cheapest free change restores parity. |
| Other blocks through 1,024 bits | A zero-tail convolutional code with memory at most 11, punctured or repeated to the exact length. Tight-parity two-leg blocks use backward-adjoint systematic OSD and Box-and-Match; wider redundancy uses a half-gap detour DAG and syndrome-bounded IDA*. |
| Longer frames through 65,536 bits | Split into balanced blocks (using a parity-deficit split whenever floor partitioning would make $`k_b\gt n_b`$), interleave, then verify a complete assembled message. |

### How does the short code fit?

Row reduction picks $`n-k`$ independent checks on the fly (`0` bytes of static generator catalogs) and turns them into a systematic encoder. Every message determines its parity by XOR. Known message bits move their contribution to the right-hand side, reducing the number of free choices.

The decoder tries a clean syndrome shortcut first. Through $`n=32`$, transposed nibble lookup tables and a 4-octad Walsh–Hadamard RM(2,5) decomposition evaluate exact Q4 ML and ranked top-64 lists inside `4 KiB` of workspace. For $`33\le n\le 96`$, at most 13 free bits are enumerated in Gray order, while larger searches combine reliability-ordered OSD-2/OSD-3 with Order-4 Box-and-Match inside `32 KiB`.

### How does a trellis become a list?

With memory $`v`$, each state remembers the last $`v`$ inputs. A zero start and $`v`$ zero tail bits fix both ends. The body carries the message and $`r`$ internal CRC bits, so $`T=k+r+v`$. At $`v=11`$ the two-output ODP pair is `04325` and `06747` in octal.

The base CRC length depends on the available redundancy. A middle band of the high-rate two-output puncturing schedule can add one more check bit, subject to the CRC length cap. Edge-tapered puncturing spends more of the deletion budget near the ends. The [wire derivation](docs/math/08-general-bit-fec-and-list-search.md#zero-tail-wire-format) gives the exact inequalities and multipliers.

Let $`\alpha_t(s)`$ be the cheapest prefix ending in state $`s`$, and $`b_t(s,u)`$ the cost of the emitted bits that survive puncturing. Paths sharing an endpoint have identical future choices.

```math
\alpha_{t+1}(z)=\min_{(s,u):f(s,u)=z}
       \bigl(\alpha_t(s)+b_t(s,u)\bigr).
```

Keeping only one survivor loses the next choice when a CRC or external check fails. The fast byte kernel stores one signed **half-gap** per pair of predecessor states. A backward pass reconstructs the two branch comparisons from this difference and the complementary branch costs. The signed saturation and tie rules match across instruction sets.

A recorded fork carries a nonnegative extra cost and a syndrome difference. A min-plus table on the low syndrome bits gives a lower bound on the cost of clearing the full syndrome. Banded iterative deepening (IDA*) skips unaffordable branches and emits only full-syndrome matches. Bounded graph size and visit limits make this a list search. On tight-parity two-leg blocks ($`n-k\le 20`$ for $`k\le 896`$, or $`n-k\le 34`$ for $`897\le k\le 1022`$), unit-triangular deconvolution and backward-adjoint parity extraction turn the same frozen wire into an exact systematic check matrix for on-the-fly OSD and Order-4 Box-and-Match inside `32 KiB`.

### What does the memory limit change?

For eligible blocks, `build_graph_only` prepares the target graph once. Successive `walk_prepared` calls change the search budget, while a 128-entry 128-bit candidate fingerprint table suppresses duplicate `verify_cb` submissions across clean probes and progressive escalation stages. Some shapes, including `(1024, 512)`, have dedicated Dial, half-gap `Cap = 8,703`, and `Quick32` solvers. The default ceiling is `DEEP`.

The 512 KiB mode holds windows of half-gaps and packed decisions. The 32 KiB mode saves checkpoints and replays short intervals during traceback. It can change which alternatives fit. See the [actual offsets](code_math.md#bit-fec-scratch-layout) and [SIMD implementation](simd_details.md#bit-fec-kernels).

### How do blocks share a check?

For $`S=\lceil n/1024\rceil`$, cut the coded frame at $`N_b=\lfloor bn/S\rfloor`$ and the message at $`K_b=\lfloor bk/S\rfloor`$ whenever $`K_{b+1}-K_b\le N_{b+1}-N_b`$ holds on every block, switching to the parity-deficit split $`K_b=N_b-\lfloor b(n-k)/S\rfloor`$ on high-rate shapes where independent floor cuts would overfill a block. A coprime stride permutes the coded positions. Each block supplies a local best word and possibly alternatives. A deduplicated Chase search combines selected alternatives before checking the whole message.

Every candidate must satisfy known bits. For coded frames the caller must also verify the candidate unless the receiver explicitly requests unverified results. A CRC or keyed tag belongs inside the message if the application sends it. Internal checks constrain the code and cannot substitute for the application's decision.

## What changes for a radio or optical standard?

`libbobcat_soft_decision` uses MSB-first chronological bit strings. Its signed Q3 and Q8 values represent **base-two** likelihood ratios with 8 and 256 units per bit of evidence. The appropriate search depends on the structure already present in the frame.

| Structure | How it limits the choices |
| --- | --- |
| [RS symbols](docs/math/02-rs1b-and-qr-headers.md) | Syndrome equations locate unknown errors and exploit known erasures. |
| [Golay and ordered statistics](docs/math/03-short-block-and-osd.md) | Factor a small codebook or solve for reliable independent coordinates. |
| [Viterbi and WAVA](docs/math/04-viterbi-wava-and-mlse.md) | Merge common prefixes by state and test closure on a circular trellis. |
| [LDPC and HF combining](docs/math/05-ldpc-and-harq.md) | Exchange parity messages and accumulate independent observations at shared coordinates. |
| [Product codes and QR](docs/math/07-tpc-and-qr-model2.md) | Share readings across rows and columns or deinterleave modules into RS blocks. |

## When is the best answer good enough?

A companion soft decoder re-encodes the candidate before delivery. Let $`A_w`$ be a lower bound on the winner's prior-weighted log-mass, $`R`$ a lower bound on independent reference evidence and $`J=\lceil\log_2 L\rceil`$ for $`L`$ opportunities to accept. The sign-model noise test requires $`R+A_w\ge F+J`$, where $`F`$ is `fa_bits`.

For a single alignment, let $`h`$ be the prior log-odds of noise, $`U`$ the omitted log-mass bound and $`A_j^+`$ upper bounds for credible rivals. The Forney test requires

```math
A_w-\log_2\left(2^{h-R}+\sum_{j\ne w}2^{A_j^+}+2^U\right)
\ge \mathrm{odds\_bits}.
```

If a rival and noise each have one millionth of the winner's weight, their combined weight is twice as large as either alone. Ignoring either would overstate confidence by one bit. An unresolved tie also prevents delivery.

The [decision chapter](docs/math/01-verification-and-vtc.md) explains fixed-point bounds, reference-only tests and calibration. The [71 public Lean statements](proofs/bobcat_bounds/README.md) specify exactly which mathematical claims have proofs and which assumptions the receiver supplies.
