# Bobcat 2.0.0 · Decoder architecture and worked examples

[Bit-FEC dispatch](docs/DISPATCH_TABLE.md) · [Equations](math.md) · [Code map](code_math.md) · [SIMD](simd_details.md) · [Classical standards examples](#decoding-a-standard-format)

## Choosing the wire

How many bits can you send, and how many must you recover? Give [`bobcat_encode`](include/bobcat/bobcat.h) those counts as `n` and `k`. The [classifier](src/fec/detail/fec_wire_v2.hpp) makes a deterministic choice for every valid pair through the build cap. The receiver needs the same dimensions. It can choose its own processor, effort and scratch profile.

| Example `(n,k)` | Wire | What drives the choice |
| --- | --- | --- |
| `(1,1)` | Identity | Equality wins first |
| `(2,1)` | Repetition | A single payload bit takes priority over single parity |
| `(5,4)` | Spc | One parity bit |
| `(24,12)` | Fwht | Engine 1 scores all 4096 messages of a Golay parent |
| `(96,32)` | Algebraic | Engine 2 covers the remaining short dimensions through 96 |
| `(512,256)` | Trellis | Engine 3 uses a circular memory-12 register |
| `(4096,256)` | Trellis | The payload fits 256 bits and at most one third of the wire |
| `(4096,257)` | Rates | Engine 4 uses a lifted graph |
| `(6144,5952)` | High | Engine 4 uses 12 layers with 16 checks each |
| `(6144,6080)` | Algebraic | Only 64 checks remain, below the exclusive cutoff of 80 |

[`bobcat_plan_info`](src/fec/api.cpp) reports both the family and engine ID. The three boundaries share engine ID 0. Rates and High share ID 4. Long Algebraic has ID 2 even though it uses routines in the High receiver.

## Follow one byte through the bit API

Bit zero is the low bit. For `(4,2)`, the [generator columns](src/fec/detail/fec_v2_short_wire.inl) are `1,2,3,2`. In chronological order the four transmitted bits are the first message bit, the second, their XOR, then the second again.

| Input byte | Transmitted bits in time order | Packed output | Cost for `−9,+4,−7,−2` |
| --- | --- | --- | ---: |
| `00` | 0 0 0 0 | `00` | 18 |
| `01` | 1 0 1 0 | `05` | 2 |
| `02` | 0 1 1 1 | `0e` | 13 |
| `03` | 1 1 0 1 | `0b` | 11 |

The signs give `1 0 1 1`. The second and fourth readings disagree about the same bit. Their sum is +2, favoring zero. The [Walsh search](src/fec/detail/fec_v2_fwht.inl) offers `01` first. If the application rejects it and the budget allows another call, `03` is next. Pinning the second message bit to one leaves only `02` and `03`.

The check position can move. For `(5,4)` the stride is three. Logical positions 0 through 4 map to wire positions `0,3,1,4,2`. Message `05` sets positions 0 and 1 on the wire, the check is zero and the packed codeword is `03`. The [Fast 2-State SPC decoder](src/fec/detail/fec_v2_spc.inl) maintains lists for even and odd parity. It maps the selected wire positions back into message order before calling the verifier.

## How the larger searches work

**Algebraic.** Encode `01 00` at `(24,12)` in the bit API to get `01 70 c6`. Here the short algebraic builder supplies the parent for the transform. In the Algebraic family itself, the [short decoder](src/fec/detail/fec_v2_alg.inl) solves for independent weak coordinates. Longer systematic BCH words use [polynomial checks](src/fec/detail/fec_high_rate_wire.hpp). A nonzero syndrome identifies a constraint the hard slice violates. Solving the constraint produces a candidate for verification.

**Trellis.** At `(512,256)` append four checks. There are 260 ticks and two possible outputs per tick. Puncture eight second outputs to send exactly 512 bits. The decoder knows which eight positions have no observation. It must close the ring and satisfy the four checks. At `(4096,256)` the same tick count gives eight legs, a 2080-bit period and a partial repeat. [The tail rule](docs/DISPATCH_TABLE.md#state-and-output) specifies which readings add together. In 32 KiB the receiver can replay paths from checkpoints and search across two cuts.

**Rates.** At `(16384,8192)`, 64 data columns of 128 bits account for all 8192 input bits. Another 64 columns supply transmitted parity. Nine auxiliary columns participate in the graph. They do not consume wire bits. The receiver updates a group of checks by cyclically aligning their neighbors. When the initial proposal fails in 32 KiB, this shape uses `P2_16B` check packets. At exponent 4, unmasked Q8 can feed the checks [128 readings at a time](code_math.md#low-memory-check-storage). Each of 73 degree-six rows needs two header bytes per lane and three extra sign planes. At 128 lanes the packets occupy `73 × (2 × 128 + 3 × 16) = 22,192` bytes. [Other dimensions](docs/DISPATCH_TABLE.md#decoder-and-workspace) can store four-bit messages by residue class.

**High.** At `(6144,5952)` there are 372 data blocks of 16 bits. The first 67 are hubs of degree 12. The remaining 305 have degree three. The [fixed graph](src/fec/detail/fec_high_rate_wire.hpp) has no lag term. Parity is the running XOR of the data contributions read across layers. The receiver can defer a strong isolated sign error until DEEP when its syndrome identifies a bit but two weak signs could cost less.

## Delivering a candidate

[`bobcat_decode_soft` and `bobcat_decode_soft_q8`](src/fec/api.cpp) take one signed sample per wire bit. Positive favors zero. The core uses natural-log evidence scaled by 8 or 128. [Block conversion](docs/math/08-general-bit-fec-and-list-search.md#likelihood-and-quantization) retains one scale per Q8 frame in search. Packed hard input enters through `bobcat_decode_hard`.

A plan retains wire data across calls. Allocate separate 64-byte-aligned scratch for each simultaneous decode. [Query the size](code_math.md#bit-fec-scratch-layout) with the effort and flags you intend to use. Greedy needs 8 KiB and tests only the hard decision. `LOW_RAM_32K` limits scratch to 32 KiB. The default ceiling is 512 KiB. Core hot paths make zero heap allocations.

For coded data, supply a callback unless you opt into unverified delivery. A callback can reject a perfectly legal codeword. The default DEEP search permits at most 64 verifier calls, counting the whole frame. Read `verify_calls`, `effort_used` and `flags_out` from the diagnostics. A rejected frame or exhausted budget leaves the caller’s message unchanged.

### Channel helpers and Sip40 framing

Use box-plus to infer an XOR from two uncertain bits. For a **known** partner, `bobcat_combine_xor_q4` instead changes the sign of the XOR reading when that partner bit is one, adds the target and limits the peak to 60 by common scaling. The two glare filters handle individual Q3 samples or complete groups of four.

At `(224,104)`, sealing reserves 40 of the 104 input bits, leaving an eight-byte payload. Seal into 13 bytes, encode into 28, then decode using `bobcat_sip40_open` with a null payload destination as a verification check. Open the accepted frame with a destination to recover the eight bytes. The [exact byte layout](code_math.md#layer-2) also covers payloads ending inside a byte.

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

Run the [M17 C99 example](docs/SOFT_DECISION.md#m17-golay-in-c99) with the sync readings. For the rejection case, replace the reference span with `bobcat_llr_empty()` and check that both output bytes remain `0xaa`.

In a receiver, measure the sync bits independently. Never fill a missing reference with invented readings.

<details>
<summary>Why do the reported scores say 160 and 6,144?</summary>

An 8-bit reading uses eight units per bit of log-likelihood. Internally Bobcat uses 256.

Multiply each score above by 32 to get `best_metric = 160` and `second_metric = 6144`. The difference is 23⅜ bits of evidence between these two possibilities.

The verifier also counts the other 4,094 words and the no-signal possibility. With the 16 sync readings, `verify.log_post_ratio` is `1430294`. Divide by 65,536 to get a lower bound of about 21.82 bits of log-odds.

</details>

[Confidence](#2-what-does-one-reading-mean) · [Short codes](#3-how-can-bobcat-search-all-the-messages) · [Reed–Solomon](#4-how-do-you-correct-a-whole-byte) · [OSD](#5-which-bits-can-determine-an-entire-word) · [Trellises](#6-what-if-the-encoder-has-memory) · [LDPC and HARQ](#7-can-checks-help-each-other) · [Product codes](#8-why-decode-both-rows-and-columns) · [QR grids](#9-how-does-a-qr-grid-become-bytes)

## 2. What does one reading mean?

A **log-likelihood ratio** (LLR) compares how well a zero and a one explain the same observation. The standards API uses base two.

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

Bobcat checks the candidate against the code and scores its bits in transmission order. To deliver a soft result, Bobcat requires a clear winner that passes the profile checks and answers two questions about the evidence.

### Could noise explain this?

Under the default model, given the magnitudes, the nonzero noise signs must be independent fair coins. A matching sign can contribute at most one bit against noise.

Choosing among 4,096 equiprobable words costs 12 bits, so 24 Golay signs give at most 12 bits. The default minimum is 20.

### Could another answer explain this?

Bobcat compares the winner against the combined weight of other messages and no signal. A short list must account for possibilities outside it. A loose bound can cost a good frame.

A **look** is another opportunity to accept, such as testing another frame alignment. Four looks add two bits to the noise threshold. Comparing 4,096 messages inside one Golay decision already pays the codebook cost.

See [verification](docs/math/01-verification-and-vtc.md) for the assumptions and [standards policy](docs/SOFT_DECISION.md#decide-when-to-deliver) for the required counts.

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

Higher orders can rescue more errors but cost more. A visited minimum at or below the lower bound on unseen costs is globally optimal. To certify a unique optimum this way, it must beat the bound strictly and have no visited tie.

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

**Maximum-likelihood sequence estimation** (MLSE) scores complete level sequences. FM0 needs the last level, giving two states. Miller also needs the last bit, giving four.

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

The next check sees the new sign of `c`. When the first check gets another turn, it subtracts its stored advice before computing new messages. Otherwise it would be counting itself as a witness.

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
