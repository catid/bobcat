# How do I connect Bobcat to a receiver?

A single M17 Golay message has **12 data bits**. Pass two bytes to encode it, receive three bytes on the wire, or keep 24 signed samples for a soft decode. Give the decoder two writable bytes for the recovered message.

Which length goes where depends on the profile. A [plan](#what-should-i-allocate) answers those questions once, before a packet arrives.

[Build](#how-do-i-build-and-link-it) · [C99 example](#can-i-run-a-complete-c99-receiver) · [Samples](#what-does-one-input-sample-mean) · [Policy](#how-do-i-set-the-decision-policy) · [Results](#which-results-can-i-use) · [Profiles](#which-settings-depend-on-the-codec) · [Other targets](#where-are-the-other-bindings-and-builds)

## How do I build and link it?

Use CMake 3.22 or newer and a toolchain with C99 and C++20 support. From the repository root, build both native libraries and install into a local prefix.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
  -DBOBCAT_BUILD_TESTS=ON -DBOBCAT_BUILD_SHARED=ON \
  -DBOBCAT_TEST_HOOKS=OFF -DBOBCAT_ENABLE_PGO=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix build/local
```

In a consuming project, pass the absolute install prefix in `CMAKE_PREFIX_PATH` when configuring CMake. For an existing executable target, use

```cmake
find_package(Bobcat REQUIRED)
target_link_libraries(my_receiver PRIVATE bobcat::bobcat)
```

The package name starts with a capital B and the imported targets use lowercase `bobcat::`. The static target above propagates `BOBCAT_STATIC`. Use `bobcat::bobcat_shared` for the shared library.

<details>
<summary>How do I link the C example on Linux without CMake in my application?</summary>

Save the [program below](#can-i-run-a-complete-c99-receiver) as `receiver.c` in the repository root. For the shared installation above, run

```sh
export PKG_CONFIG_PATH=build/local/lib/pkgconfig
cc -std=c99 -O2 receiver.c `pkg-config --cflags --libs bobcat` -o build/receiver
LD_LIBRARY_PATH=build/local/lib ./build/receiver
```

`bobcat.pc` selects `-lbobcat` when shared support was built. A static-only installation selects `-lbobcat_static` and defines `BOBCAT_STATIC`. To explicitly choose the archive from a dual build, compile as C and link with the C++ driver.

```sh
cc -std=c99 -O2 -DBOBCAT_STATIC -Ibuild/local/include -c receiver.c -o build/receiver.o
c++ build/receiver.o build/local/lib/libbobcat_static.a -o build/receiver-static
./build/receiver-static
```

The [C header](../include/bobcat/bobcat.h) declares 67 exported functions. `bobcat_context_init` is an inline helper that passes the header ABI identifier to `bobcat_context_init_abi`. Keep the installed header and library together.

</details>

## What should I allocate?

Start with a zero-initialized profile record and fill the required wire fields. Initialize the **verification policy** separately with `bobcat_verify_policy_init`. An all-zero policy is invalid.

| When | Call | What to keep |
| --- | --- | --- |
| Once per configuration | `bobcat_context_init` with `BOBCAT_ISA_AUTO` and flags zero | A context with a supported implementation |
| Before compiling a plan | Construct a `bobcat_plan_spec_t` and call `bobcat_plan_storage_bytes` | That many bytes aligned to 64 |
| Once per plan | `bobcat_plan_init`, then `bobcat_plan_geometry` | The original storage, returned handle and geometry |
| Once per worker | Reserve `geometry.workspace_bytes` at a 64-byte boundary | Independent disposable scratch |
| Per active call | Supply input, destination and report spans | Disjoint writable memory, one report per word |

The [plan implementation](../src/core/plan.cpp) copies the context, parameters and any custom OSD generator. Temporary input records can go away after initialization.

Keep the compiled storage at its original address. Moving its bytes invalidates the embedded handle.

Initialized contexts and plans are immutable and shareable. Use separate scratch, outputs and reports for simultaneous calls.

An HF combining session also owns persistent, aligned state. Keep that state separate from scratch and serialize changes to it.

### How large are the spans?

| Field | Unit | Example |
| --- | --- | --- |
| `data_bits`, `data_bytes` | Message bits and packed storage | 12 and 2 for M17 |
| `wire_bits`, `wire_bytes` | Transmitted positions and encoded storage | 24 and 3 for M17 |
| `bobcat_decoded_bytes(&g)` | Destination bytes | `wire_bytes` for RS and ADS-B, `data_bytes` otherwise |
| `bobcat_ro_t.bytes`, `bobcat_rw_t.bytes` | Bytes | A 16-element signed 16-bit pulse array occupies 32 bytes |
| `bobcat_llr_t.count` | Signed samples | The same 16-element length as LLRs has count 16 |
| `max_batch` | Words configured for the plan | 1 except for multiword RS |

The geometry already includes the batch. A plan for 64 RS(44,28) words takes 1,792 message bytes and produces 2,816 wire bytes. Soft decode reads **64** `bobcat_rx_t` records, each with 352 samples, and writes 2,816 corrected bytes plus 64 reports.

For QR grid mode, `wire_bytes` is one **byte per module**. Dividing `wire_bits` by eight would underallocate the buffer. For a generic caller, use the geometry fields directly.

<details>
<summary>Which plan operations exist?</summary>

| Family | Encode | Hard decode | Soft decode | Special case |
| --- | --- | --- | --- | --- |
| RS-1B | Yes | Yes | Yes | 1–4,096 words, optional erasure mask for decoding |
| Short blocks, TPC | Yes | Yes | Yes | Use the direct short-batch call for competing positions |
| Trellis, OSD, LDPC, BLE, RFID | Yes | — | Yes | A plan handles one frame |
| MLSE | — | — | Yes | Supply half-bit observations |
| HF | Yes | — | Yes | Single DATA transmission, redundancy version and repeat zero |
| ADS-B | Yes | — | Yes | Supply 112 signed Q12 sums in `aux` |
| QR Model 2 | Yes | — | Yes | Fixed geometry only |

Pass `{ NULL, 0 }` for unused byte spans and `bobcat_llr_empty()` for a missing reference. Only RS uses the hard erasure span.

For soft calls `aux` carries the RS mask or the ADS-B sums. Leave it empty otherwise.

With direct calls, query the corresponding `*_workspace_bytes` function, or the QR geometry for fixed QR. The [API index](../math_details.md#4-which-function-implements-it) lists the functions. No hidden packet buffer is allocated for you.

</details>

<details>
<summary>What do the C++20 wrappers own?</summary>

`bobcat::Plan<>` has 16 KiB of inline storage. `bobcat::Workspace<>` has 512 KiB. Keep large objects off a small thread stack.

For QR or a large TPC, use a larger `Workspace<N>` or wrap aligned external storage with `WorkspaceView`. Template capacities must be multiples of 64 bytes.

A `PlanView` borrows compiled storage. Reinitializing the owner invalidates existing views.

Use `decode_batch` or `decode_soft_batch` for multiword plans. The single-word `decode` and `decode_soft` helpers expect a batch of one.

See the [C++ example](../README.md#can-i-run-the-five-error-example) and [wrapper](../include/bobcat/bobcat.hpp).

</details>

## Can I run a complete C99 receiver?

This example checks one [M17 test vector](../codec_details.md#1-which-bits-would-you-change) under two configurations. Case A has no known reference. Case B has 16 independently observed sync bits.

Treat them as separate experiments. In production, choose the evidence and budget before decoding and count all opportunities to accept.

```text
Withheld (160 vs 6144)
Delivered 00 10 (5 corrected)
```

<details>
<summary>Complete receiver.c with plan allocation, rejection diagnostics and cleanup</summary>

The helper retains the original allocation for `free`. It performs the two allocations during setup. Each subsequent encode or decode reuses the same scratch.

```c
#include <bobcat/bobcat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bobcat_rw_t arena(size_t bytes, void **owner) {
    const size_t a = BOBCAT_WORKSPACE_ALIGN;
    bobcat_rw_t span = { NULL, 0 };
    if (bytes > SIZE_MAX - (a - 1)) return span;
    *owner = malloc(bytes + a - 1);
    if (*owner) {
        size_t offset = (a - (uintptr_t)*owner % a) % a;
        span.data = (unsigned char *)*owner + offset;
        span.bytes = bytes;
    }
    return span;
}

int main(void) {
    bobcat_context_t ctx;
    bobcat_verify_policy_t policy;
    bobcat_golay_short_params_t p = {
        .profile = BOBCAT_SHORT_M17, .algorithm = BOBCAT_SHORT_ML
    };
    bobcat_plan_spec_t spec = bobcat_plan_for_golay_short(&p);
    const bobcat_plan_t *plan = NULL;
    bobcat_geometry_t g;
    size_t plan_bytes;
    void *plan_owner = NULL, *scratch_owner = NULL;
    int result = 1;

    if (bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0) != BOBCAT_OK ||
        bobcat_verify_policy_init(&policy) != BOBCAT_OK ||
        bobcat_plan_storage_bytes(&spec, &plan_bytes) != BOBCAT_OK) return 1;

    bobcat_rw_t storage = arena(plan_bytes, &plan_owner);
    if (!storage.data ||
        bobcat_plan_init(&ctx, &spec, storage, &plan) != BOBCAT_OK ||
        bobcat_plan_geometry(plan, &g) != BOBCAT_OK) goto done;
    bobcat_rw_t ws = arena(g.workspace_bytes, &scratch_owner);
    if (!ws.data) goto done;

    const uint8_t msg[] = { 0, 0x10 };
    const uint8_t expected[] = { 0, 0x18, 0xeb };
    uint8_t wire[3];
    if (bobcat_plan_encode(plan, (bobcat_ro_t){ msg, sizeof msg }, ws,
                           (bobcat_rw_t){ wire, sizeof wire }) != BOBCAT_OK ||
        memcmp(wire, expected, sizeof wire) != 0) goto done;

    /* Fixed Q3 test observations in transmission order. */
    const int8_t data[24] = {
        64, 64, 64, 64,  64, 64,  64,  64,
        64, 64, 64,  1,   1, 64,  64,  64,
         1,  1,  1, 64, -64, 64, -64, -64
    };
    const int8_t sync[16] = {
        64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64
    };
    policy.odds_bits = 6;
    bobcat_rx_t rx = { &policy, bobcat_llr_i8(data, 24), bobcat_llr_empty() };
    bobcat_ro_t aux = { NULL, 0 };
    uint8_t out[2] = { 0xaa, 0xaa };
    bobcat_rw_t dst = { out, sizeof out };
    bobcat_soft_result_t report = {0}, diag;

    /* Case A has no reference. */
    if (bobcat_plan_decode_soft(plan, &rx, aux, ws, dst, &report, 1)
            != BOBCAT_ERR_REJECTED_UNVERIFIED ||
        out[0] != 0xaa || out[1] != 0xaa) goto done;
    if (bobcat_workspace_soft_diag((bobcat_ro_t){ ws.data, ws.bytes }, &diag)
            != BOBCAT_OK) goto done;
    printf("Withheld (%lld vs %lld)\n",
           (long long)diag.best_metric, (long long)diag.second_metric);

    /* Case B includes independent sync observations. */
    rx.reference = bobcat_llr_i8(sync, 16);
    if (bobcat_plan_decode_soft(plan, &rx, aux, ws, dst, &report, 1)
            != BOBCAT_OK || memcmp(out, msg, sizeof msg) != 0) goto done;
    printf("Delivered %02x %02x (%u corrected)\n",
           (unsigned)out[0], (unsigned)out[1], (unsigned)report.corrected);
    result = 0;

done:
    free(scratch_owner);
    free(plan_owner);
    return result;
}
```

The arrays model known test inputs. In live code populate them from the receiver. Use measured sync readings or leave the reference empty where permitted.

</details>

## What does one input sample mean?

A signed **log-likelihood ratio** (LLR) expresses the strength of the evidence for zero over one. A positive sample favors zero, a negative sample favors one, and zero gives neither an advantage. Each step of one **bit of log-likelihood** doubles the odds.

| Input | Helper | Stored value for 4 to 1 in favor of one | Usable range |
| --- | --- | ---: | ---: |
| `int8_t`, Q3 | `bobcat_llr_i8` | −16 | −127 to 127 |
| `int16_t`, Q8 | `bobcat_llr_i16` | −512 | −32,767 to 32,767 |

The most negative machine values clamp to the symmetric minima. A Q8 LLR span may start at an odd byte address. Other typed arguments still require their natural alignment.

For matched-filter amplitudes with unit-amplitude binary signaling, `bobcat_quantize` takes signed 16-bit Q12 samples, positive noise variance `sigma2_q20` and output width 8 or 16. Its input and output are **byte** spans. See [scaling and rounding](math/01-verification-and-vtc.md) before feeding an already normalized modem output into a second scaling step.

### In what order?

Pack the first transmitted bit into mask `0x80` of the first byte. Set unused low bits of the final byte to zero.

LLRs follow chronological order, one per actual observation. Never insert samples to fill byte padding. Protocol-specific encoders handle their internal bit ordering, such as BLE's low-bit-first octets.

For a single word, each data or reference span has a ceiling of 65,536 samples. Most profiles require a specific, smaller data count. The short-code alignment search accepts multiple words' worth of samples in one data span.

### What makes a good reference?

Use independent observations of **known** bits, such as sync or preamble bits. Keep the LLR for a known zero and reverse the sign for a known one. Agreement is now positive.

Do not reuse data bits, a decoded message or a stored constant as reference evidence.

A requested `BOBCAT_CHECK_SYNC` needs a nonzero sample after scaling and a nonnegative lower reference score. The same rule applies to profiles that require sync. Special cases include the following.

| Profile | Additional requirement |
| --- | --- |
| POCSAG31 and POCSAG32 | At least 32 samples. The first 32 need a nonzero reading and at most two negative signs. |
| OSD with `BOBCAT_OSD_FLAG_DMIN_TAIL` | At least 32 nonzero samples after scaling. Supported for EBCH128, QR1H and QR2H. |
| HF LDPC | [Graph IDs 1–5 and 17–21](math/05-ldpc-and-harq.md) require sync. |
| HF combining | Supply a nonzero scaled reference on **every** round. A stored round without it can prevent later delivery. |
| BLE, RFID and ADS-B | All require sync. ADS-B also requires at least 16 reference samples. |

A profile can allow an empty reference and still lack enough evidence to pass without it.

For instance, one M17 word has 24 signs and 4,096 possible messages. Under the default sign model the data can supply at most 24 − 12 = **12 bits** against noise. The default threshold is 20.

## How do I set the decision policy?

Call `bobcat_verify_policy_init` or use `bobcat::default_verify_policy()`. Pass a pointer to the policy in each `bobcat_rx_t`. Choose the required odds, checks and number of looks for your application.

| Field | Default | Meaning |
| --- | ---: | --- |
| `fa_bits` | 20 | 20–60. Budget of 2⁻²⁰ per decision at the default, conditional on the model |
| `odds_bits` | 0 | 0–30. Six requires posterior odds of at least 64 to 1 |
| `looks` | 1 | 1–1,048,576 opportunities to accept |
| `llr_scale_q16` | 65,536 | Unity. Allowed range 1–262,144 |
| `log_h0_h1_q16` | 0 | Prior log₂ odds of no signal over signal, 0–32 bits in Q16 |
| `required_checks` | `BOBCAT_CHECK_REENCODE` | Requested checks in addition to mandatory profile checks |

The analytic default uses `BOBCAT_MODEL_SIGN`, `BOBCAT_TAIL_ANALYTIC`, `calibration_id = 0` and `es_n0_q20 = 0`.

Its false-accept bound assumes independent fair signs under noise, conditional on magnitudes. Filtering, choosing positions or aligning signs using the same noise can violate the model. [Verification details](math/01-verification-and-vtc.md) explain the assumptions.

### How many looks should I declare?

A look is an opportunity to accept within one decision budget. Trying eight frame alignments costs three more bits of evidence against noise. Internal candidates scored together already contribute to the decoder's uncertainty calculation.

Start with `geometry.min_looks` for a plan. Increase the budget for additional offsets, trials or frames searched by your receiver. The library cannot infer searches made outside a call.

| Operation | Minimum for one call or session |
| --- | --- |
| RS soft batch | Number of words |
| LDPC with OSD enabled | 2, even if BP succeeds immediately |
| Short-block batch | Internally uses the larger of `policy.looks` and positions × polarities |
| QR with fixed parameters | Number of RS blocks |
| QR with automatic headers | Allow for blocks and each decoded header. 83 covers one unknown grid. |
| HF control | 1 for WAVA, 2 for extended BCH |
| HF bulk | 8 × (5 − rate) at `k = 128`, otherwise 4 × (5 − rate). Use the **enum value** of `rate`. |
| Other single decisions | 1, subject to any calibrated configuration |

HF control and bulk need `fa_bits ≥ 24` and `odds_bits ≥ 20`. For example, `BOBCAT_RATE_1_2` is **2**, so a `k = 512` bulk session needs at least 4 × 3 = **12** looks. Experimental ADS-B needs `fa_bits ≥ 24` and `odds_bits ≥ 10`.

<details>
<summary>When can I use a calibrated policy?</summary>

A `BOBCAT_TAIL_CELL` policy needs a registered nonzero calibration ID, nonzero `es_n0_q20` and a matching decoder, input configuration and policy. `BOBCAT_MODEL_REFERENCE` requires this mode. Copying an ID from a different operating point cannot establish a bound.

Use the [calibration data](../data/calibration.json) and [matching rules](math/01-verification-and-vtc.md) to check eligibility. Standalone `bobcat_verify` accepts only analytic evaluation.

</details>

## Which results can I use?

| Call and outcome | Meaning |
| --- | --- |
| Hard decode, `BOBCAT_OK` | Use the corrected bytes and `bobcat_hard_result_t`. A different valid word can lie inside the decoding radius. |
| Soft decode, `BOBCAT_OK` | Use the delivered bytes and `bobcat_soft_result_t`. The proposed message passed re-encoding, required checks, the noise test and the posterior comparison. |
| Decode, `BOBCAT_ERR_REJECTED_UNVERIFIED` | Withhold the message. A proposed answer failed verification. |
| Decode, `BOBCAT_ERR_UNCORRECTABLE` | The decoder could not supply a usable word. |
| Standalone `bobcat_verify`, `BOBCAT_OK` | Evaluation completed. Test `out.accepted` before using `out.winner`. |

On **any failed decode**, the ordinary output and report buffers keep their previous bytes. That includes a whole multiword RS batch or QR symbol.

A successful HF combine is a separate state change. A later failed decode leaves the combined observations available.

For a rejected or uncorrectable soft attempt, try `bobcat_workspace_soft_diag`. For a hard failure, `bobcat_workspace_hard_diag` can report the count with a null destination and zero capacity.

Check the diagnostic call's own status and read it immediately. A validation error can leave an older record in scratch.

<details>
<summary>How should I read the soft report?</summary>

For the [C example](#can-i-run-a-complete-c99-receiver), the rejected diagnostic has `verify.flags = 0x1d`. The delivered report has `0x1f`. The only flag that changed was `BOBCAT_V_NP_PASS`.

| Flag in `verify.flags` | What it tells you |
| --- | --- |
| `BOBCAT_V_H0` | The verifier considered no signal. This flag alone says nothing about passing. |
| `BOBCAT_V_NP_PASS` | The observation cleared the noise threshold. |
| `BOBCAT_V_FORNEY_PASS` | The odds reached the requested threshold. |
| `BOBCAT_V_CHECKS_PASS` | A proposal passed the required checks. |
| `BOBCAT_V_TAIL_BOUND` | The verifier accounted for alternatives outside the list. |
| `BOBCAT_V_TIE` | Competing admissible scores overlap. Delivery is blocked. |
| `BOBCAT_V_CLAMPED` | Some values were clipped. Check the input scale. |

Use the return status for delivery. The flags help explain it.

`verify.log_post_ratio` is a lower log₂ odds bound in Q16. Check for `BOBCAT_LOG_ZERO` before dividing by 65,536.

`verify.pfa_bound_log2` is an integer base-two exponent. A value of −20 denotes 2⁻²⁰. The two fields answer different questions.

`trials`, `iterations`, `corrected` and the metric fields have codec-specific meanings. RS correction counts refer to bytes. In the M17 example, `corrected` counts bit disagreements with the hard slice.

A missing runner-up can be represented by `INT64_MAX`. Avoid interpreting this as a measured lead.

For example, an OSD search can report `BOBCAT_SOFT_ML_CONFIRMED` with a maximum-likelihood certificate or `BOBCAT_SOFT_LIST_CONFIRMED` for a verified list winner. Both kinds must pass verification.

For the standalone verifier, supply real bounded masses, sorted candidates, reference evidence and either a complete list or an upper bound for what is missing.

`BOBCAT_LOG_ZERO` represents zero weight. An integer log-mass of zero represents weight one. See the [candidate contract](math/01-verification-and-vtc.md).

</details>

<details>
<summary>What if the call fails before it can decide?</summary>

Log `bobcat_status_string(status)`. The names below omit the `BOBCAT_ERR_` prefix.

| Status | What to check first |
| --- | --- |
| `INVALID_ARG`, `UNSUPPORTED_PROFILE` | Profile fields, exact bit and byte counts, padding and flags |
| `BUFFER_TOO_SMALL` | Destination length, report capacity and whether the decoder returns parity |
| `WORKSPACE_TOO_SMALL`, `UNALIGNED_WORKSPACE` | Scratch capacity for this call and 64-byte alignment |
| `OVERLAP` | Writable spans must be disjoint from all other arguments. Keep data and reference observations separate. |
| `OVERFLOW` | Count products and address ranges |
| `UNSUPPORTED_ISA` | Whether the requested instructions were compiled and are usable on this CPU and OS |
| `EXPERIMENTAL_OPT_IN_REQUIRED` | Both opt-ins for ADS-B |
| `CALIBRATION` | Calibration ID and exact decision settings |
| `NEED_MORE` | An HF decode or ACK needs a successful combine first. |
| `DUPLICATE` | This HF round and repeat have already been stored. |
| `BAD_STATE` | Session identity, round order or availability of the requested diagnostic |
| `ABI_MISMATCH` | Header and library ABI identifiers |
| `INTERNAL` | Keep the inputs and configuration for a reproducible report. |

See the [status declarations](../include/bobcat/bobcat.h) and [diagnostic readers](../src/core/api.cpp).

</details>

## Which settings depend on the codec?

Start with the [scalar guide](../codec_details.md) to choose a family. The notes below cover the fields most likely to affect integration.

<details>
<summary>How do I specify Reed–Solomon erasures?</summary>

Use one byte per symbol. The hard mask and ordinary soft masks use `00` for known and `ff` for erased. Pass an empty span if there are none.

For soft decoding, `soft_mode = 0` selects `BOBCAT_RS_GMD_CHASE`. `BOBCAT_RS_GRAY_CHASE2` changes the trial schedule.

The separate `BOBCAT_RS_BIT_ERASURES` soft mode requires Cimbar RS(155,125), polynomial basis, polynomial `0x11d`, `fcr = 1` and `prim = 1`.

Supply a 155-byte **bit** mask per word with 1–192 set bits. Each one marks an unknown wire bit, most significant bit first. The declared mode is validated even when constructing a plan for hard calls.

The [RS chapter](math/02-rs1b-and-qr-headers.md) lists other field conventions, including CCSDS dual basis, and explains why the erasure count alone cannot guarantee recovery.

</details>

<details>
<summary>How do I combine frames or search several positions?</summary>

For repeated observations of the **same aligned positions**, zero a signed 16-bit accumulator. Call `bobcat_llr_accumulate` with Q3 readings, a 16-bit unsigned frame weight and an optional glare mask. Any nonzero mask byte suppresses that position.

The sum saturates at ±32,767. `bobcat_llr_finalize_i8` scales the whole vector down if needed. Saturation loses information.

For **competing positions**, keep the readings separate. `bobcat_short_decode_batch` takes `looks × obs_bits` data samples and one shared reference.

It supports up to 1,048,576 positions, or 524,288 with `BOBCAT_SHORT_FLAG_POLARITY_INVARIANT`. Test counts and products before allocating.

| Per-position reports | Caller supplies | Sufficient scratch |
| --- | --- | --- |
| Omitted | Null pointer and count zero | 512 KiB |
| Requested | Exactly `looks` records | 512 KiB plus `24 × looks` bytes rounded up to a multiple of 64 |

For example, 129 reports take 3,096 bytes. Reserve 3,136 additional scratch bytes to stage them. The report count stays 129 even when both polarities give 258 effective looks.

For M17, POCSAG31, POCSAG32 and QR format, polarity invariance or the antipodal half-space flag restricts the payload's leading bit to zero. A fixed `coset_mask` counts from its low bit, so `1` flips the first wire bit. See [short-code packing](math/03-short-block-and-osd.md).

TC63 always takes 64 input positions. Set `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` to disregard its final zero filler on decode. For QR headers, `copies = 2` means two consecutive strips totaling 30 format or 36 version samples.

</details>

<details>
<summary>How do I choose a trellis or block search?</summary>

Use `period = puncture = 1` to transmit both convolutional outputs of every step. For a punctured stream, send only kept outputs.

* **[Trellis](math/04-viterbi-wava-and-mlse.md)** with raw K = 9 requires tail biting and list one. Zero `list` selects one except on `BOBCAT_TRELLIS_CCSDS_RS`, where it selects 32.
* **FM0 and Miller** take two timed half-symbol readings per bit and the preceding level. Miller also needs the preceding data bit and a subcarrier setting of 2, 4 or 8. Remove the subcarrier before MLSE.
* **[OSD presets](math/03-short-block-and-osd.md)** infer dimensions when both fields are zero. Pack each custom generator row separately with low pad bits clear. Order three is limited to at most 101 information bits.
* **[LDPC graphs](math/05-ldpc-and-harq.md)** take 1–32 iterations, with zero selecting 25. Order zero requests BP alone. Use the graph's user bit count for the data buffer and transmitted bit count for the readings.

</details>

<details>
<summary>How do I receive repeated HF frames or wireless packets?</summary>

For HF, query `bobcat_vara_hf_state_bytes`, allocate separate aligned storage and call `bobcat_vara_hf_init`. The state pins the policy. On `bobcat_vara_hf_combine`, supply an identical policy or use `rx.policy = NULL` to inherit it.

Start with DATA at `(rv, repeat) = (0, 0)`. Increment the repeat, or advance one redundancy version and reset the repeat.

`bobcat_vara_hf_decode` leaves the state available. `bobcat_vara_hf_ack` additionally needs an independently trusted payload to match.

| Packet | Supply |
| --- | --- |
| BLE Coded PHY | Whole PDU octets, spreading 2 or 8 and channel 0–39. The chip count is `296 + spreading × (pdu_bits + 27)`. |
| RFID EPC | 256 FM0 or Miller half-symbol readings. The decoder returns 14 bytes. |
| RFID Query | 22 PIE readings, zero `line` fields. It checks the hard slice and returns 17 bits on success. |
| Experimental ADS-B | Opt in with `BOBCAT_EXPERIMENTAL_ADSB` in both context and parameters. Provide 112 LLRs and **112 signed Q12 sums**. The decoded frame is 14 bytes. |

For ADS-B, use `BOBCAT_NO_INDEX` for an unknown address and for no burst start when `burst_bits = 0`. Two or more changed bits require a matching known address and confirmed track. See the [burst, pulse and track tests](math/05-ldpc-and-harq.md#6-what-do-the-wireless-adapters-accept) before enabling repair.

</details>

<details>
<summary>What is a product-code payload? What is a QR payload?</summary>

For TPC, clear the seven unused low bits of the last data byte, including with CRC-32C.

A 128 × 128 frame carries 1,597 bytes of packed input, or 1,593 with CRC. A 256 × 256 frame takes 7,141 or 7,137 bytes respectively. Soft input has 16,384 or 65,536 samples.

Set `half_iterations` to an even number from 2 to 16, or zero for eight. Set `chase_bits` to three or four, or zero for four. Reserve 512 KiB for the smaller square and 1 MiB for the larger one.

For QR Model 2, the payload is the complete sequence of **data codewords**, including mode, length and padding. For known geometry, ask `bobcat_qr_model2_geometry` for the data length, block count, expected sample count and workspace. Choose one representation.

| Input kind | What the receiver supplies |
| --- | --- |
| `BOBCAT_QR_INPUT_GRID_LLRS` | Masked modules in row order, excluding quiet zone. White favors zero and dark favors one. |
| `BOBCAT_QR_INPUT_CODEWORD_LLRS` | Unmasked interleaved codeword bits, before block deinterleaving |

Only direct grid soft decode can infer parameters. Set `version = 0` to infer the version from the square's size. For V7–V40 Bobcat also verifies the inferred version against the two version strips.

Set `BOBCAT_QR_FLAG_AUTO_FORMAT` to recover level and mask. The two controls are independent.

Allow `BOBCAT_QR_MAX_WORKSPACE_BYTES` (720,896) and `BOBCAT_QR_MAX_DATA_BYTES` (2,956) for an unknown grid. On success use `bobcat_qr_unpack_winner` and query the resolved geometry to know how many data bytes to read. See the [layout and joint decision](math/07-tpc-and-qr-model2.md).

</details>

## Where are the other bindings and builds?

* [Rust](../bindings/rust/README.md) uses `purrfec_bobcat` in source. [Go](../bindings/go/README.md) uses cgo and a generated native archive. [Python](../bindings/python/README.md) installs as `purrfec-bobcat` and imports as `bobcat`.
* [Swift Package Manager](../Package.swift) exposes the `Bobcat` product. For a CMake-built device and simulator framework, use [the XCFramework script](../scripts/build_ios_xcframework.sh) with Xcode. The Swift package and CMake build use different mechanisms for instruction-set isolation.
* [The Android script](../scripts/build_android.sh) accepts `ANDROID_NDK_HOME` and checks shared-library load alignment of at least 16 KiB. On Linux ARM64, CMake requests 64 KiB alignment when supported by the linker.

<details>
<summary>How do I build the WebAssembly modules?</summary>

Use Clang and a WASI sysroot. Point `CC` and `CXX` at the intended Clang drivers if several toolchains are installed. From the repository root run

```sh
WASI_SDK_PATH=/path/to/wasi-sdk scripts/build_wasm.sh build-wasm
node bindings/wasm/test_node.mjs build-wasm
```

[The script](../scripts/build_wasm.sh) builds `bobcat_simd128.wasm` and `bobcat_scalar.wasm` as separate modules with no host imports. Pass the selected module, bytes or a successful streaming response to [`loadBobcatWasm`](../bindings/wasm/bobcat.mjs). See the [TypeScript declarations](../bindings/wasm/bobcat.d.ts) for plans, buffers and sessions.

</details>

[Receiver example](../README.md) · [SIMD and dispatch](../simd_details.md) · [Math overview](../math.md) · [Benchmarks](../BENCHMARKS.md)
