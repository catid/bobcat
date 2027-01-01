# Bobcat 1.0.0 · Decoder architecture and worked examples

## Choosing the wire

| Dimensions in bits | Transmitted code |
| --- | --- |
| Any length with `k = 1`, `k = n − 1` or `k = n` | Repetition, single parity or identity |
| Through 96 | Simplex, balanced checks, systematic submatrices or binary BCH |
| 97 through 640 | Tail-biting convolutional code with a dimension-dependent puncture pattern |
| 641 through 2,048 with `k ≤ 256` and `3k ≤ n` | Extended tail-biting convolutional code with four or eight outputs |
| 641 through 2,048 with `k > 256` or `3k > n` | Quasi-cyclic checks or a short-parity algebraic code |
| 2,049 through 65,536 with `2 ≤ k ≤ 160` | Folded linear code through 16 bits, then a terminated memory-10 trellis |
| 2,049 through 65,536 with larger dimensions | Quasi-cyclic checks or short-parity codes |

The [encoder](src/fec/detail/fec_encoder.inl) selects the route once per word. For the two shortest dimensions that coincide, a one-bit identity and a one-bit repetition are equivalent. The [receiver](src/fec/api.cpp) uses the same dimensions and keeps verification state local to one call. See [the implementation index](CODE_MANIFEST.md) for source locations and test coverage.

### Layer-2 soft-algebra primitives, `Sip40` framing, and companion `libbobcat_soft_decision`

- **Layer-2 Q4 Soft-Algebra & Optical Conditioning (`libbobcat`, [`api.cpp#L1312-L1590`](src/fec/api.cpp#L1312-L1590), [`fec_layer2_kernels.inl`](src/fec/detail/fec_layer2_kernels.inl#L1-L1932)):**
  - **Exact integer Jacobian box-plus (`bobcat_boxplus_q4_i8`, `bobcat_boxplus_q4_array`, [`fec_layer2_kernels.inl#L200-L325`](src/fec/detail/fec_layer2_kernels.inl#L200-L325)):** The [scalar rule](src/fec/internal.hpp#L112-L142) subtracts a correction from the smaller magnitude and applies the sign of the product. For example, `(8, 8)` gives `3` and `(-8, 8)` gives `-3`. The 128-bit shuffle implementation uses six 16-byte rows. The minimal AirGap build uses the same scalar rule without those rows.
  - **Partner-known XOR soft combining (`bobcat_combine_xor_q4`, [`fec_layer2_kernels.inl#L327-L362`](src/fec/detail/fec_layer2_kernels.inl#L327-L362)):** For each bit, add the XOR observation to the target observation when the known partner bit is zero and subtract it when the bit is one. If the largest absolute sum exceeds 60, rescale the entire array to a peak of 60, rounding each result to the nearest integer.
  - **Optical glare filters.** [`bobcat_glare_filter_q4`](src/fec/detail/fec_layer2_kernels.inl#L10-L198) converts Q3 samples and a saturation mask into Q4 readings. [`bobcat_glare_filter_quads224_q4`](src/fec/detail/fec_layer2_kernels.inl#L365-L1930) accepts 1 to 56 complete 2×2 quads. For shorter inputs it repeats the samples and saturation flags cyclically to fill 224 positions, then returns only the requested readings.
  - **`Sip40` Authenticated Whitening (`bobcat_sip40_seal`, `bobcat_sip40_open`, [`api.cpp#L491-L636`](src/fec/api.cpp#L491-L636), [`#L1397-L1590`](src/fec/api.cpp#L1397-L1590)):** The encoder appends a 40-bit `SipHash-2-4` tag using the `AG4M` prefix, then XORs all `k_bits` with the `AG4W` counter stream. Pass `payload_out == NULL` to verify a frame without copying the payload. Otherwise the output may overlap the frame in either direction. A rejected frame leaves the output unchanged.
- **Companion `libbobcat_soft_decision` (`BOBCAT_SOFT_DECISION_1.0`, [`include/bobcat/soft_decision.h`](include/bobcat/soft_decision.h), [`docs/SOFT_DECISION.md`](docs/SOFT_DECISION.md)):**
  - **Unified Outward-Rounded Bayesian VTC / `H0` Gate ([`posterior.cpp#L286-L514`](src/soft_decision/verify/posterior.cpp#L286-L514)):** Every standard decoder scores candidate codewords in exact `Q8` log-likelihood units against the original input readings and requires [`evaluate_candidates`](src/soft_decision/verify/posterior.cpp#L286-L514) to certify both (1) posterior log-odds `≥ odds_bits` over all competing codewords (bounding unvisited words conservatively via `rival_hi`) and (2) conditional sign-symmetry Neyman–Pearson rejection of pure noise (`H0`), incorporating codebook size, independent sync observations ([`stream_score_reference_q8`](src/soft_decision/verify/posterior.cpp#L155-L225)), and multi-alignment `looks`.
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

Encode `n = 13` and `k = 6` with message byte `35` in hex. Its chronological bits are `1 0 1 0 1 1`. The compiled [encoder](src/fec/api.cpp#L1261-L1278) produces **`f5 08`**, whose chronological bits are `1 0 1 0 1 1 1 1 0 0 0 1 0`. The top three bits of the last byte are padding.

For these dimensions the [generator](src/fec/fec_short_wire.hpp#L882-L933) is systematic. The low six bits carry the message. The set bits at positions 0, 2, 4 and 5 select four [parity rows](src/fec/fec_short_wire.hpp#L960-L975). In hexadecimal their XOR is `2e ^ 65 ^ 1a ^ 72 = 23`. Packing those seven parity bits above the message gives `(0x23 << 6) | 0x35 = 0x08f5`.

For a clean hard slice, [short decoding](src/fec/detail/fec_short32_ml.inl#L1706-L1750) can test the check equations immediately. Six free bits also permit a complete 64-word search. Larger short codes use a reliable basis and Box-and-Match. The receiver still needs a way to tell the right message from other valid words.

### A punctured 512-bit frame

For `(512, 256)`, four additional input bits constrain a 260-step circular path. Two output legs would produce 520 bits. The puncture accumulator removes eight outputs. A coprime stride places the remaining 512 bits on the wire.

### A 2,049-bit frame

For `(2049, 1024)`, the encoder sends the message and 1,025 parity bits. The decoder maps the observations to a lifted graph, fixes shortened message positions and assigns zero reliability to the punctured positions.

### Optional Sip40 framing

The [framing helpers](src/fec/api.cpp#L1397-L1590) use two 16-byte keys and a 32-bit frame identifier. For k message bits, pack k − 40 payload bits and clear unused high bits before computing the tag. Append the low 40 bits of the result, least significant bit first, and whiten the complete message. This applies even when the payload ends in the middle of a byte.

For interoperability, the [tag prefix](src/fec/api.cpp#L560-L636) is 20 bytes initialized to zero. All multibyte integers below are little-endian.

| Byte offsets | Value |
| --- | --- |
| 0–3 | ASCII `AG4M` |
| 4–5 | Hex `10 04` |
| 8, 9 | Bits 16–23 of n and k respectively |
| 10–11 | Low 16 bits of n |
| 12, 15 | Low and next byte of k respectively |
| 16–19 | Frame ID |

SipHash-2-4 processes that prefix and the padded payload. [Whitening](src/fec/api.cpp#L491-L558) uses `AG4W`, the low 16 bits each of n and k, the frame ID and a zero-based word counter. Encode counters below 256 in one byte, larger ones in four bytes. XOR each successive eight-byte result into the message and clear the final padding.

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

The next check sees the new sign of `c`. When the first check gets another turn, it subtracts its previous advice before computing new messages. Otherwise it would be counting itself as a witness.

This is **belief propagation** (BP) on a low-density parity-check (LDPC) code. Each check touches few bits, so each update is cheap.

Loops in the graph let messages return by other routes. More iterations do not guarantee a better answer.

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
