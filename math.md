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

| Dimensions in bits | Transmitted code |
| --- | --- |
| Any length with `k = 1`, `k = n − 1` or `k = n` | Repetition, single parity or identity |
| Through 96 | Simplex, balanced checks, systematic submatrices or binary BCH |
| 97 through 640 | Tail-biting convolutional code with a dimension-dependent puncture pattern |
| 641 through 2,048 with `k ≤ 256` and `3k ≤ n` | Extended tail-biting convolutional code with four or eight outputs |
| 641 through 2,048 with `k > 256` or `3k > n` | Quasi-cyclic checks or a short-parity algebraic code |
| 2,049 through 65,536 with `2 ≤ k ≤ 160` | Folded linear code through 16 bits, then a terminated memory-10 trellis |
| 2,049 through 65,536 with larger dimensions | Systematic quasi-cyclic parity checks or short-parity codes |

Consider a 512-bit frame carrying 256 message bits. The convolutional encoder closes the register by using the end of the input as its initial state. At 1,024 bits and 512 message bits the receiver passes reliability information between variables and sparse parity checks. At 1,792 bits and 534 message bits one lifted graph spans the frame, so each candidate contains all 534 bits. In all three cases, one successful callback releases the entire message.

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

The [decision chapter](docs/math/01-verification-and-vtc.md) explains fixed-point bounds, reference-only tests and calibration. The [95 public Lean statements](proofs/bobcat_bounds/README.md) specify exactly which mathematical claims have proofs and which assumptions the receiver supplies.

For the bit-FEC constructions, see Paper 5 ([TDCommons #14575](https://www.tdcommons.org/dpubs_series/14575)). The portfolio addendum ([TDCommons #14576](https://www.tdcommons.org/dpubs_series/14576)) covers the companion’s rectangular product codes.
