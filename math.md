# Bobcat 2.0.0 · How soft decoding works

Suppose the receiver reads `+12, −2, +9` for a word with even parity. The signs say `010`, which fails the check. Changing the middle bit costs 2. Changing either neighbor costs at least 9. The best explanation is `000`. Whether to deliver it is a separate decision.

[Dispatch by frame size](docs/DISPATCH_TABLE.md) · [Derivations](math_details.md) · [Code map](code_math.md) · [Worked examples](codec_details.md)

## One API, several codes

Choose the number of transmitted bits $`n`$ and information bits $`k`$, with $`1\le k\le n\le65{,}536`$ in a full build. The redundancy is $`p=n-k`$. The [encoder](src/fec/detail/fec_encoder.inl) and decoder agree on the wire from these two integers alone. A cached plan, CPU selection or smaller receiver workspace leaves every transmitted bit unchanged.

Read the following rows from the top. The [selector](src/fec/detail/fec_wire_v2.hpp) gives the three boundary codes engine ID 0. The search descriptions assume ordinary soft decoding without pins.

| First applicable condition | Family | What the receiver computes |
| --- | --- | --- |
| $`k=n`$ | Identity | Read each sign directly |
| $`k=1`$ | Repetition | Sum all readings, choosing zero on a tie |
| $`p=1`$ | Spc | Track the best even and odd partial choices |
| $`k\le16`$ | 1 · Fwht | Score every message by a Walsh transform |
| $`n\le96`$ or $`p\lt p_{\rm alg}(n)`$ | 2 · Algebraic | Solve binary parity equations on selected coordinates |
| $`n\le640`$ or both $`k\le256`$ and $`3k\le n`$ | 3 · Trellis | Compare paths through a shift register |
| Remaining dimensions | 4 · High or Rates | Exchange information along sparse parity checks |

The exclusive algebraic thresholds are **41, 65, 80, 96, 112** through lengths **640, 3072, 8192, 32768, 65536**, respectively. Engine 4 uses High when $`5p\le n+4`$ through 1024, $`p\lt\lfloor n/8\rfloor`$ from 1025 through 2048, or $`16p\le n+7`$ thereafter. Rates covers the rest.

At length 1024 a payload of 512 bits gets a Rates graph. With 900 bits it gets High. With 960 bits only 64 checks remain, so the algebraic rule wins.

## What does a reading mean?

Let $`L_j=\ln(P(b_j=0)/P(b_j=1))`$. The [bit API](include/bobcat/bobcat.h) takes signed Q4 bytes in units of $`8L_j`$ or signed Q8 words in units of $`128L_j`$. Round to integers. Zero means an erasure. Packed arrays use the **least significant bit first**, so bit zero of `05` is one. Soft arrays have one entry per transmitted bit.

Use $`h_j=\mathbf1\{q_j\lt0\}`$. For independent observations on a common scale, the cost of codeword $`c`$ is the evidence against it.

```math
D(c)=\sum_{j:c_j\ne h_j}\lvert q_j\rvert,\qquad
\sum_j q_j(-1)^{c_j}=\sum_j\lvert q_j\rvert-2D(c).
```

This identity lets one decoder maximize correlation while another minimizes cost. Repeated observations of one bit can be added before comparison.

**Block-floating Q8.** Identity and repetition keep the full input precision. For the other families, ordinary Q8 search chooses one exponent from the frame peak $`M=\max_j\lvert x_j\rvert`$. At zero use $`s=4`$. For a positive peak,

```math
s=\max\{4,\min\{10,\lfloor\log_2(30720/M)\rfloor\}\},
\qquad q_j=\mathrm{clip}_{[-127,127]}
 \bigl(\mathrm{round}(x_j2^{s-8})\bigr).
```

Normalize the negative rail to −32767 before narrowing and round halves away from zero. At peak 200 the exponent is 7 and the peak becomes 100. Greedy Q8 uses exponent 8 to preserve every nonzero sign. The [converter](src/fec/detail/fec_bf_rescale.inl) uses the same exponent across all spans. Long single-parity frames can [merge local lists](simd_details.md#from-samples-to-sign-bits), and the 32 KiB Rates decoder can [convert one column at a time](code_math.md#low-memory-check-storage).

## How do the searches differ?

### Fast 2-State SPC

After enforcing known information bits, each free coordinate can keep its hard decision or pay its magnitude to change parity. For each of the two parities, merge the unchanged list with the opposite list plus this price. To find the best $`L\le64`$ results, only the $`L`$ cheapest free coordinates matter. A more expensive choice is matched or beaten by $`L`$ singletons for odd parity, or by the empty choice and $`L-1`$ pairs sharing the cheapest coordinate for even parity.

### 1 · Transform

Each transmitted bit is a binary inner product of the message with a generator column. Group readings with the same column. Repeated sum-and-difference operations give every correlation in the equation above. Fixing the high message bits lets the decoder reuse **4096 bins** even for 65,536 messages. At `(24,12)` the short parent supplies Golay columns and the transform scores the words.

### 2 · Algebraic checks

With check matrix $`H`$, a legal word satisfies $`Hc=0`$ over the binary field. Choose independent check columns as pivots. Once the other coordinates have values, solving for the pivots completes a word. Ordered-statistics decoding (OSD) concentrates work around uncertain readings. The short construction includes table parents, balanced columns and shortened or extended BCH checks. Long words use polynomial remainders with a systematic data prefix.

### 3 · Trellis

A memory of $`v`$ bits gives $`2^v`$ states. Each step adds the cost of the observed outputs and compares incoming paths. Circular paths must return to the starting state. Terminated paths start at zero and drain the register with zeros. The wire uses memory 10 or 12. Puncturing leaves some outputs unobserved, and repetition gives others several readings. The small-memory circular search can recompute survivors between checkpoints.

### 4 · Sparse checks

Rates lifts a small graph by replacing connections with cyclic shifts. High uses a sparse data matrix and a triangular parity recurrence. In both, a check combines the signs and reliabilities of **other** variables to advise each neighbor. Subtracting the old message first prevents the check from counting its own advice twice. A valid syndrome can finish an iteration. A bounded search can also propose alternatives when the first word fails verification.

## What reaches the caller?

`known_mask` and `known_bits` restrict the message. The requested effort is a ceiling from `ULTRA_FAST` through `FAST` and `BALANCED` to the default `DEEP`. The default verification budget is 64. A rejected proposal consumes a call and the shared search remembers it across effort levels. Exhaustion or rejection leaves `msg_out` untouched.

Except for uncoded identity, provide `verify_cb` or explicitly select `ALLOW_UNVERIFIED`. A parity check alone cannot distinguish two legal messages. Allocate 64-byte-aligned scratch with [`bobcat_scratch_bytes`](code_math.md#bit-fec-scratch-layout). The normal ceiling is 512 KiB, the low-memory ceiling 32 KiB and the greedy requirement 8 KiB.

## Where do the other interfaces fit?

**Layer 2** is optional. Box-plus estimates the XOR of uncertain bits. A known partner lets the receiver sign-correct an XOR observation and add it to the target. Two glare filters condition optical samples. Sip40 uses 40 of the $`k`$ bits for a tag and whitens the frame. [Framing and sample rules](code_math.md#layer-2) stay outside the classifier.

**Classical standards** use [`libbobcat_soft_decision`](docs/SOFT_DECISION.md), with chronological bits packed most significant first and base-two likelihoods. Here the soft receiver checks code membership and tests the winner against competing mass, omitted possibilities and a no-signal hypothesis. [Chapters 01–07](math_details.md) cover verification, Reed–Solomon, short codes, sequence estimation, sparse graphs, product codes and QR. The [95 Lean theorems](docs/math/06-formal-proofs-map.md) state precisely which mathematical models they cover.

[Continue to the bit-FEC derivations](docs/math/08-general-bit-fec-and-list-search.md) · [See how the lanes are arranged](simd_details.md)
