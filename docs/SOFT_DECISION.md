# Bobcat 2.0.0 · Decoding standard formats

Choose `libbobcat_soft_decision` when the transmitter or printed symbol already fixes the format. A pager receiver can pass POCSAG readings and a QR reader can pass a sampled grid. If you control the wire and only know the bit lengths, use the [general bit API](USAGE.md).

This optional library builds by default. Both libraries share [Bobcat 2.0.0, ABI `0x00020000`, SOVERSION 2 and ELF version `BOBCAT_2.0`](USAGE.md#build-and-link). Link `bobcat::bobcat_soft_decision` or `bobcat::bobcat_soft_decision_shared` from the [CMake package](USAGE.md#build-and-link). The [C99 header](../include/bobcat/soft_decision.h) declares [67 exported functions](../abi/soft_decision_exports.txt). The [C++20 wrapper](../include/bobcat/soft_decision.hpp) lives in `bobcat::soft_decision`.

## Choose a decoder

A hard decoder takes decisions, such as received bytes, and can correct errors within the code’s limits. A soft decoder takes signed confidence readings. It can use weak observations to identify a better candidate and withhold output when evidence is insufficient.

| Received format | C functions after `bobcat_` | What determines the layout |
| --- | --- | --- |
| Byte Reed–Solomon | `rs1b_*` | Field polynomial, roots and byte counts. Hard errors and erasures or soft GMD and Chase, 1–4,096 words. |
| Short blocks | `golay_short_*`, `short_decode_batch` | M17, POCSAG, P25, DMR, Bluetooth, TC63 or QR strips. Search multiple alignments with the batch call. |
| Convolutional codes | `viterbi_wava_*` | Constraint length 4, 5, 7 or 9. Tail biting requires a closed path and list size one. K = 9 requires tail biting. |
| Line codes | `mlse_*` | Two half-symbols per bit for FM0 or Miller. Decode only. |
| Binary linear blocks | `osd_*` | Preset or custom generator matrix for ordered-statistics decoding. |
| HF LDPC | `ldpc_hf_*` | FT8, MSK144, TC128, DATAC0 or HRA graph. Optional OSD after belief propagation. |
| HF sessions | `vara_hf_*` | Control, data, pilot estimates, redundancy versions and repeats. |
| BLE Coded PHY | `ble_*` | S = 2 or 8, channel and PDU fields. Includes whitening and CRC-24. |
| UHF RFID | `rfid_*` | EPC Gen2 FM0 or Miller response, or PIE Query. |
| Experimental ADS-B | `adsb_*` | DF17 or DF18 with CF = 0. Enable `BOBCAT_EXPERIMENTAL_ADSB` in context and parameters. Observe track and reference checks. |
| Product codes | `tpc_*` | 128 × 128 or 256 × 256 with optional CRC-32C. |
| QR Model 2 | `qr_model2_*` | Versions 1–40 at L, M, Q or H. Provide grid or unmasked codeword readings. Use the direct API for automatic grid recovery. |

## Set up a decoder

1. Initialize a context with `bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0)`. This helper passes the shared `BOBCAT_ABI_VERSION` value of `0x00020000` to `bobcat_context_init_abi`. Inspect `ctx.active_isa` with `bobcat_sd_isa_name`.
2. Start codec parameters with `{0}` and set the required wire fields. Zero effort fields select profile defaults. For one-off work use the family workspace query and direct calls.
3. For a fixed configuration build a `bobcat_plan_spec_t` with a `bobcat_plan_for_*` helper. Query `bobcat_plan_storage_bytes` and call `bobcat_plan_init` on 64-byte-aligned storage. Keep it at a fixed address. Use `bobcat_fec_plan_init` for the separate general bit API.
4. Read `bobcat_plan_geometry`. Allocate `workspace_bytes` at 64-byte alignment per worker. Check `wire_bits`, `wire_bytes`, `min_looks` and `mandatory_checks`. `bobcat_decoded_bytes(&g)` includes parity for RS and all 14 bytes for ADS-B.
5. Call `bobcat_plan_encode`, `bobcat_plan_decode` or `bobcat_plan_decode_soft` for supported operations. Keep writable ranges disjoint. Immutable plans and contexts can be shared across threads. Give each decoder its own output, report and workspace.

In C++ use `Context::create`, `Plan<>::init`, `plan.geometry()` and `Workspace<>::view()`. The default plan and workspace capacities are 16 KiB and 512 KiB. Check the queries before choosing template sizes. `PlanView` and `WorkspaceView` borrow storage and must expire before it is reused.

## Pack observations

Chronological bit strings start at mask `0x80`, with low padding bits clear. Byte symbols, grids and half-symbols follow their profile. `bobcat_ro_t` and `bobcat_rw_t` count **bytes**. Likelihood spans count **samples**. Use `bobcat_llr_empty()` for absent observations.

| Constructor | Scale | Range |
| --- | --- | --- |
| `bobcat_llr_i8` | Q3, 8 × log₂(P(0)/P(1)) | ±127 |
| `bobcat_llr_i16` | Q8, 256 × log₂(P(0)/P(1)) | ±32,767 |

Both widths favor zero for positive readings and use zero for erasure. The minimum integer clamps to the negative endpoint. The general bit API uses low-bit-first packing and natural logarithms, so convert data before crossing APIs.

`bobcat_rx_t.data` carries the channel observations. `reference` carries **independent** known observations with signs adjusted so a match is positive. A single word and each reference span allow up to 65,536 samples. Supply only reference evidence actually observed by the receiver.

`bobcat_quantize` takes Q12 matched-filter samples and Q20 variance. For repeated observations use `bobcat_llr_accumulate` with the confidence weight and erasure mask, followed by `bobcat_llr_finalize_i8`.

## Decide when to deliver

Use `bobcat_verify_policy_init` or C++ `default_verify_policy()`. Defaults include the sign model, analytic tail, unit scale, re-encoding, `fa_bits = 20`, `odds_bits = 0` and `looks = 1`. A zero-filled policy is invalid.

A soft decoder checks that the proposed word matches the code. The `BOBCAT_CHECK_REENCODE` flag can also be established by zero syndromes on clean RS words or a zero CRC residue for ADS-B and RFID Query. The Neyman–Pearson check tests evidence against no signal. The posterior calculation accounts for that hypothesis, competing messages and omitted probability mass. Forney’s erasure rule withholds delivery when the odds are insufficient. See the [verification model](math/01-verification-and-vtc.md).

Count all opportunities to accept in one decision. These minimums apply even when decoding finishes early.

| Operation | Policy |
| --- | --- |
| Soft RS batch | At least one look per word. Provide one result per word. |
| HF LDPC with OSD | At least two looks |
| Short codes | Use the larger of the policy count and the number of windows times the number of polarities. A single window with both signs costs two looks. Maximum 1,048,576. |
| HF control | One look for WAVA or two for eBCH. Require `fa_bits ≥ 24` and `odds_bits ≥ 20`. |
| HF data | Same thresholds. At least `(k == 128 ? 8 : 4) × (5 − rate)` looks. |
| Experimental ADS-B | At least 16 reference samples, `fa_bits ≥ 24` and `odds_bits ≥ 10` |
| Fixed QR plan | Follow `min_looks` for the selected geometry. |

For `bobcat_short_decode_batch` concatenate `looks × obs_bits` data readings. Omit per-window reports with a null pointer and zero count. To collect them, add `looks × sizeof(bobcat_short_look_t)` bytes rounded up to 64 to the base workspace and supply exactly one report per window.

**Decoder success** means the output and report are ready. A hard report describes correction and erasures. A soft report includes verification, metrics and work performed. Rejection or failure preserves output and result buffers. Query `bobcat_workspace_soft_diag` or `bobcat_workspace_hard_diag` before reusing workspace. Use `bobcat_sd_status_string` for the status text.

**Standalone verification** uses `bobcat_verify_workspace_bytes` and `bobcat_verify` for 1–64 candidates. Supply ordered indices, nonincreasing Q16 log-mass bounds, performed and failed checks, reference evidence and omitted mass. Claim completeness only for a complete list. The cell tail mode is reserved for registered codec paths. `BOBCAT_OK` here means evaluation finished. Check `out.accepted` before using `out.winner`.

## M17 Golay in C99

Save as `m17_demo.c`. The 12 message bits in `00 10` produce `00 18 eb`. This synthetic fixture has five weak incorrect signs and 16 independent sync observations. The program checks both the wire bytes and recovered message.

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
cc -std=c99 -Wall -Wextra -Werror -Iinclude m17_demo.c \
  build/libbobcat_soft_decision_static.a -lstdc++ -lm -o build/m17_demo
./build/m17_demo
```

Expect five corrections. Remove the sync evidence with `bobcat_llr_empty()` to exercise rejection. The [worked example](../codec_details.md) follows the competing words through the decision.

## Combine HF rounds

Query `bobcat_vara_hf_state_bytes` separately from `bobcat_vara_hf_workspace_bytes`. Initialize stationary state with `bobcat_vara_hf_init`, or use `HfSession` in C++.

1. Estimate noise from pilot residuals with `bobcat_vara_hf_qrn`. Supply independent reference readings for each round.
2. Start `bobcat_vara_hf_combine` at `(rv, repeat) = (0, 0)`. Increment the repeat or advance one redundancy version and reset the repeat to zero. Duplicate or out-of-order requests leave state unchanged.
3. Call `bobcat_vara_hf_decode` on accumulated state. A rejected decode retains the successful combine.
4. Request `bobcat_vara_hf_ack` with an independently trusted payload. The bytes must agree before the ACK is written.

The same library is available through [Python](../bindings/python/README.md), [Go](../bindings/go/README.md) and [Rust](../bindings/rust/bobcat/README.md).
