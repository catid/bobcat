# Bobcat 1.0.0 soft-decision guide

Use the optional **`libbobcat_soft_decision`** library when your sender already speaks a particular code. For example, a paging receiver can keep a confidence value for each POCSAG bit, and a QR reader can supply a sampled grid. If both endpoints can choose the frame format (`1 <= k <= n <= 65,536` bits, caller-verified delivery with duplicate callback suppression), start with [general bit FEC](USAGE.md).

The [32 KiB option and single-call budget](USAGE.md#allocate-once) apply to general bit FEC. For a standard, query its workspace and use the acceptance rules below.

[Set up a decoder](#set-up-a-decoder) · [Codec families](#codec-families) · [Verification](#decide-when-to-deliver) · [C99 example](#m17-golay-in-c99) · [HF sessions](#combine-hf-rounds)

The [C99 header](../include/bobcat/soft_decision.h) declares [67 exports](../abi/soft_decision_exports.txt) under `BOBCAT_SOFT_DECISION_1.0`. The [C++20 header](../include/bobcat/soft_decision.hpp) uses `bobcat::soft_decision`. The [standard build](USAGE.md#build-and-link) includes both libraries. Link the companion with `-lbobcat_soft_decision` or use its static archive.

![Illustration of weak readings and the no-signal decision](charts/bobcat_soft_demo.gif)

For custom frame dimensions, use the [bit FEC guide](USAGE.md). The standards codecs select their wire layout by protocol and keep their own verification rules.

For independent Bobcat frames or symbol hypotheses for an outer RS(64,32) word, see [the optional batch and CUDA APIs](CUDA_AND_COMPANIONS.md). Those APIs have their own plans and acceptance rules.

## Set up a decoder

1. Initialize `bobcat_context_t` with `bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0)`. This inline helper passes the ABI version to `bobcat_context_init_abi`. Use `bobcat_sd_isa_name` on the active selector to log the implementation.
2. Zero-initialize the codec parameters and set the profile and wire fields. For direct calls query the family's workspace size. For repeated calls create a `bobcat_plan_spec_t` using the matching `bobcat_plan_for_*` helper.
3. Query `bobcat_plan_storage_bytes` and call `bobcat_plan_init` on 64-byte-aligned storage. The plan copies the context and any custom OSD generator. Keep the plan at a fixed address while using it.
4. Call `bobcat_plan_geometry` and allocate `workspace_bytes` per concurrent decoder. Contexts and plans can be shared. Keep scratch, mutable HF state and outputs separate.
5. Use `bobcat_plan_encode`, `bobcat_plan_decode` or `bobcat_plan_decode_soft` where the profile supports the operation. Supply one result record per decoded word. For profile-specific inputs use the direct functions in the [API index](../math_details.md#4-which-function-implements-it).

`bobcat_decoded_bytes(&geom)` sizes the output. RS returns every corrected codeword byte, including parity, and ADS-B returns the full 14-byte frame. Other plans use `data_bytes`. Always check `wire_bits`, `min_looks` and `mandatory_checks`.

In C++ use `Context::create`, `Plan<>::init`, `plan.geometry()` and `Workspace<>::view()`. `PlanView` and `WorkspaceView` borrow storage. The default 16 KiB plan and 512 KiB scratch templates have fixed capacity. Check the query for larger profiles, especially QR, and discard borrowed plan views before reinitializing their owner.

### Pack observations

| Input | Representation |
| --- | --- |
| `bobcat_ro_t`, `bobcat_rw_t` | Byte spans. For chronological bit strings put bit zero at `0x80` and clear low padding bits. |
| `bobcat_llr_i8` | Signed Q3, 8 × log₂(P(0)/P(1)), clipped to ±127 |
| `bobcat_llr_i16` | Signed Q8, 256 × log₂(P(0)/P(1)), clipped to ±32,767 |
| `bobcat_rx_t.data` | One signed sample per observation. Positive favors zero and a zero reading is an erasure. |
| `bobcat_rx_t.reference` | Independent known readings, sign-aligned so a match is positive. Use an empty span when absent. |

The ordinary data and reference limits are 65,536 samples apiece. Short batches concatenate several data windows. For `bobcat_short_decode_batch` without per-look reports, pass a null report array and zero count. The 512 KiB base workspace suffices. For reports, provide one entry per look and reserve an additional `looks × sizeof(bobcat_short_look_t)` bytes rounded up to a multiple of 64. Counts on likelihood spans measure samples, even for 16-bit readings. A missing byte span is `{NULL, 0}`.

`bobcat_quantize` converts Q12 matched-filter samples and a Q20 variance to Q3 or Q8. For repeated captures use `bobcat_llr_accumulate` with the erasure mask and confidence weight, then `bobcat_llr_finalize_i8`. Keep the [general bit API's](USAGE.md#buffers-and-readings) LSB-first bytes and natural-log readings separate.

## Codec families

The function prefixes below follow `bobcat_`. Start with the protocol's own packing rules, especially when the input is a grid, pulse pair, byte symbol or half-symbol.

| Family | Direct calls | What to supply |
| --- | --- | --- |
| [Reed–Solomon](math/02-rs1b-and-qr-headers.md) | `rs1b_*` | Field polynomial, roots, n and k in bytes. Batch 1–4,096 words. Choose hard errors/erasures or soft GMD and Chase. |
| [Short blocks](math/03-short-block-and-osd.md) | `golay_short_*`, `short_decode_batch` | M17 Golay, POCSAG, Bluetooth, TC63, P25, DMR or QR strips. Use the batch call for alignment search. |
| [Viterbi and WAVA](math/04-viterbi-wava-and-mlse.md) | `viterbi_wava_*` | K = 4, 5, 7 or 9. Tail biting requires a closed path and list size one. K = 9 requires tail biting. |
| Line codes | `mlse_*` | Two timed half-symbols per bit for FM0 or Miller. Decode only. |
| [Ordered statistics](math/03-short-block-and-osd.md) | `osd_*` | A preset or binary generator matrix. Reliability ordering selects independent positions. |
| [HF LDPC](math/05-ldpc-and-harq.md) | `ldpc_hf_*` | FT8, MSK144, TC128, DATAC0 or HRA graph. Layered belief propagation can use OSD rescue. |
| HF combining | `vara_hf_*` | Persistent state, redundancy round, pilot estimates and independent sync samples |
| Experimental ADS-B | `adsb_*` | DF17 or DF18 with CF = 0. Enable `BOBCAT_EXPERIMENTAL_ADSB` in both context and parameters. Observe track and reference checks. |
| BLE Coded PHY | `ble_*` | S = 2 or 8, channel and PDU parameters. The adapter handles whitening and CRC-24. |
| UHF RFID | `rfid_*` | EPC Gen2 FM0 or Miller responses, or a PIE Query |
| [Product codes](math/07-tpc-and-qr-model2.md) | `tpc_*` | 128 × 128 or 256 × 256, with optional CRC-32C. Hard and iterative soft decoders are available. |
| [QR Model 2](math/07-tpc-and-qr-model2.md) | `qr_model2_*` | Versions 1–40, levels L/M/Q/H. Choose grid readings or unmasked codeword readings. Use the direct call for automatic grid recovery. |

## Decide when to deliver

Initialize `bobcat_verify_policy_t` with `bobcat_verify_policy_init` or `default_verify_policy()` in C++. Defaults include the sign model, analytic tail, unit scale, re-encoding, `fa_bits = 20`, `odds_bits = 0` and `looks = 1`. A zero-filled policy is invalid.

Each soft decoder verifies the staged winner. The Neyman–Pearson test asks whether noise can explain the evidence. The Bayesian odds test includes the no-signal hypothesis, credible rivals and omitted mass. Forney's erasure rule withholds a decision when the odds are insufficient. Ties also block delivery.

Count every opportunity to accept in one decision. The [likelihood chapter](math/01-verification-and-vtc.md) explains the assumptions behind a noise bound of 2^-20 at the default threshold. Never count an observation twice or fabricate sync evidence.

| Operation | Required looks and policy |
| --- | --- |
| Soft RS batch | At least the word count |
| LDPC with OSD enabled | At least 2 even on early BP convergence |
| Short batch | Effective looks include all windows and both signs if tested, up to 1,048,576 |
| HF control | 1 for WAVA or 2 for eBCH, with `fa_bits ≥ 24` and `odds_bits ≥ 20` |
| HF data | Same thresholds and at least `(k == 128 ? 8 : 4) × (5 − rate)` looks |
| Experimental ADS-B | At least 16 reference readings, `fa_bits ≥ 24` and `odds_bits ≥ 10` |
| QR | Follow `geom.min_looks` for a fixed plan. For [one unknown grid](math/07-tpc-and-qr-model2.md), 83 looks cover up to 81 RS blocks and two headers. |

**Decoder status.** On `BOBCAT_OK`, read the decoded bytes and report. A hard report describes algebraic correction and erasures. A soft report also contains verification results, metrics, trials and iterations. On rejection or error, the decoder preserves the caller's outputs and reports. Read `bobcat_workspace_soft_diag` or `bobcat_workspace_hard_diag` before reusing scratch.

**Standalone verification.** Query `bobcat_verify_workspace_bytes` for 1–64 candidates. Supply indices in order, nonincreasing Q16 log-mass bounds, performed and failed checks, reference evidence and a bound on omitted mass. Claim completeness only for a complete list. The cell mode is reserved for registered codec paths.

For `bobcat_verify` itself, `BOBCAT_OK` means evaluation completed. **Check `out.accepted` before using `out.winner`.** Use `bobcat_sd_status_string` to describe errors and the [67-function index](../math_details.md) to find the other runtime queries.

## M17 Golay in C99

Save as `m17_demo.c`. The message `00 10` contains 12 meaningful bits. The encoder produces `00 18 eb`. Five deliberately weak decisions disagree with the wire word, and this test fixture includes 16 independent sync readings.

```c
#include <bobcat/soft_decision.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    static uint8_t plan_mem[16384 + 63];
    static uint8_t ws_mem[524288 + 63];
    uint8_t *plan_buf = plan_mem + ((64u - ((uintptr_t)plan_mem & 63u)) & 63u);
    uint8_t *ws_buf = ws_mem + ((64u - ((uintptr_t)ws_mem & 63u)) & 63u);
    size_t need = 0;
    bobcat_geometry_t g;

    bobcat_context_t ctx;
    bobcat_verify_policy_t policy;
    bobcat_golay_short_params_t p = {
        .profile = BOBCAT_SHORT_M17,
        .algorithm = BOBCAT_SHORT_ML
    };
    bobcat_plan_spec_t spec = bobcat_plan_for_golay_short(&p);
    const bobcat_plan_t *plan = NULL;

    if (bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK ||
        bobcat_verify_policy_init(&policy) != BOBCAT_OK ||
        bobcat_plan_storage_bytes(&spec, &need) != BOBCAT_OK || need > 16384 ||
        bobcat_plan_init(&ctx, &spec, (bobcat_rw_t){plan_buf, need}, &plan) != BOBCAT_OK ||
        bobcat_plan_geometry(plan, &g) != BOBCAT_OK || g.workspace_bytes > 524288 ||
        bobcat_decoded_bytes(&g) != 2 || g.wire_bytes != 3) {
        return 1;
    }

    const uint8_t msg[2] = {0x00, 0x10};
    uint8_t wire[3] = {0};
    bobcat_rw_t ws = {ws_buf, g.workspace_bytes};
    if (bobcat_plan_encode(plan, (bobcat_ro_t){msg, sizeof(msg)}, ws,
                           (bobcat_rw_t){wire, sizeof(wire)}) != BOBCAT_OK) {
        return 1;
    }

    const uint8_t expected[3] = {0x00, 0x18, 0xeb};
    if (memcmp(wire, expected, sizeof(wire))) return 1;
    const int8_t data_q3[24] = {
        64, 64, 64, 64,  64, 64,  64,  64,
        64, 64, 64,  1,   1, 64,  64,  64,
         1,  1,  1, 64, -64, 64, -64, -64
    };
    const int8_t sync_q3[16] = {
        64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64
    };
    policy.odds_bits = 6u;
    bobcat_rx_t rx = {&policy, bobcat_llr_i8(data_q3, 24u), bobcat_llr_i8(sync_q3, 16u)};

    uint8_t out[2] = {0xAA, 0xAA};
    bobcat_soft_result_t report = {0};
    if (bobcat_plan_decode_soft(plan, &rx, (bobcat_ro_t){NULL, 0u}, ws,
                                (bobcat_rw_t){out, sizeof(out)}, &report, 1u) != BOBCAT_OK ||
        memcmp(out, msg, sizeof(msg)) != 0) {
        return 1;
    }

    printf("M17 Golay delivered %02x %02x (%u corrected, isa=%s)\n",
           (unsigned)out[0], (unsigned)out[1], (unsigned)report.corrected,
           bobcat_sd_isa_name((bobcat_isa_t)ctx.active_isa));
    return 0;
}
```

```sh
cc -std=c99 -Wall -Wextra -Werror -Iinclude m17_demo.c build/libbobcat_soft_decision_static.a -lstdc++ -lm -o build/m17_demo
./build/m17_demo
```

The program reports five corrections. Follow the [word by hand](../codec_details.md#1-which-bits-would-you-change) to see why a hard decoder can choose a different message.

## Combine HF rounds

Query `bobcat_vara_hf_state_bytes` and `bobcat_vara_hf_workspace_bytes` separately. Initialize the immovable state with `bobcat_vara_hf_init`. The C++ owner is `HfSession`.

1. Use `bobcat_vara_hf_qrn` to estimate noise from pilot residuals. With nine pilots the lower median is the fifth smallest absolute residual.
2. Begin with `(rv, repeat) = (0, 0)`. Combine each round once with its own reference. Increment the repeat or advance one redundancy version and reset the repeat to zero.
3. Decode from the accumulated state. A rejected decode leaves a successful combine intact. Duplicate and out-of-order requests preserve state.
4. Request an ACK only with an independently trusted payload. `bobcat_vara_hf_ack` checks the decoded bytes against it before writing the ACK.

[Python](../bindings/python/README.md) · [Rust](../bindings/rust/README.md) · [Go](../bindings/go/README.md) · [WebAssembly loader](../bindings/wasm/bobcat.mjs) · [95 Lean statements](../proofs/bobcat_bounds/README.md)
