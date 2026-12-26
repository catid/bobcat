# Bobcat with safe Rust

Add [`purrfec-bobcat`](https://crates.io/crates/purrfec-bobcat) to your dependencies. In code use `purrfec_bobcat`.

A `Context` selects the implementation. A `Plan` fixes the codec and batch size. A `Workspace` holds temporary results for a single active call.

## How do I correct one byte?

Encode `01 02 03` and flip a bit in byte two, counting from zero. A Reed–Solomon word with two parity bytes can correct one unknown byte error.

```rust
use purrfec_bobcat::{Context, HardResult, Isa, Plan, PlanSpec, Rs1bBasis, Rs1bParams};

fn main() -> purrfec_bobcat::Result<()> {
    let ctx = Context::new(Isa::Auto)?;
    let rs = Rs1bParams::new(5, 3, 0x11d, 0, 1, Rs1bBasis::Poly);
    let plan = Plan::new(&ctx, &PlanSpec::rs1b(&rs, 1))?;
    let mut ws = plan.new_workspace()?;

    let mut wire = [0; 5];
    plan.encode(&[1, 2, 3], &mut ws, &mut wire)?;
    wire[2] ^= 4;

    let mut out = [0; 5];
    let mut reports = [HardResult::default()];
    plan.decode(&wire, None, &mut ws, &mut out, &mut reports)?;
    assert_eq!(out, [1, 2, 3, 4, 4]);
    assert_eq!(reports[0].corrected(), 1);
    Ok(())
}
```

`None` means there are no erasures. The corrected slice includes the parity bytes. Keep `&out[..3]` for the message.

A `HardResult` counts corrections without making a posterior confidence claim.

## What can I learn from a rejection?

An M17 decoder sees these 24 samples. Five wrong signs have magnitude one, while the other signs have magnitude 64.

The most likely word wins by a wide margin. Without independent reference evidence this fixture still fails the no-signal check.

```rust
use purrfec_bobcat::{
    Context, GolayShortParams, Isa, LlrSlice, Plan, PlanSpec, Rx, ShortAlgorithm,
    ShortProfile, SoftResult, Status, VerifyPolicy,
};

fn main() -> purrfec_bobcat::Result<()> {
    let ctx = Context::new(Isa::Auto)?;
    let params = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let plan = Plan::new(&ctx, &PlanSpec::golay_short(&params))?;
    let mut ws = plan.new_workspace()?;
    let policy = VerifyPolicy::new()?.with_odds_bits(6);

    let mut samples = [64i8; 24];
    for i in [11, 12, 16, 17, 18] {
        samples[i] = 1;
    }
    for i in [20, 22, 23] {
        samples[i] = -64;
    }

    let rx = Rx::new(&policy, LlrSlice::I8(&samples));
    let mut out = [0xaa; 2];
    let mut report = SoftResult::default();
    let err = plan
        .decode_soft_one(&rx, None, &mut ws, &mut out, &mut report)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::RejectedUnverified));
    assert_eq!(out, [0xaa; 2]);
    let diag = ws.soft_diag()?;
    assert_eq!((diag.best_metric(), diag.second_metric()), (160, 6144));
    Ok(())
}
```

The diagnostic describes a **proposal**. Read it before reusing `ws`.

In normal receive code, handle `Some(Status::RejectedUnverified)` and `Some(Status::Uncorrectable)` as failed deliveries and propagate unexpected errors. Hard failures may leave records for `hard_diag_count` and `hard_diag`.

`LlrSlice::I8` carries Q3 and `LlrSlice::I16` carries Q8. Positive favors zero.

Use `Rx::with_reference` for independent, sign-aligned readings of known bits. The [hand calculation](../../../codec_details.md) works through the two scores and the decision.

## What can I prepare once?

| Object | Lifetime and use |
| --- | --- |
| `Context` | Immutable after creation. `Isa::Auto` chooses a supported implementation. |
| `PlanSpec<'a>` | Borrows the parameters while sizing or compiling. Keep it on the constructing thread. |
| `Plan` | Owns a snapshot. Share the plan or context across threads. |
| `Workspace` | Owns 64-byte-aligned scratch. It is `Send` and requires exclusive mutable access for decoding. Give each worker its own. |
| `Rx<'a>` | Borrows policy, samples and optional reference for the call. |
| `HardResult` or `SoftResult` | Caller-owned. Use one per word and read only after successful decode. |

`plan.geometry().decoded_bytes()` gives the output size for the entire batch. RS and ADS-B return the full corrected frame. Other families use the data size.

Use `plan.new_workspace()` to size scratch and reserve receive descriptors for a multiword RS plan.

<details>
<summary>How do the direct and planned calls differ?</summary>

* `Context::rs1b_decode_soft` and `Plan::decode_soft` take a slice of `Rx`, one per word. With a manually created workspace, call `ws.reserve_rs1b_rx()?` before the first multiword soft call to avoid a lazy allocation.
* `Context::short_decode_batch` compares several hypotheses for **one** short word. It takes one `Rx` and an optional slice of `ShortLook`. Budget the extra scratch for per-look reports.
* `PlanSpec::tpc` and `PlanSpec::qr_model2` cover TPC and fixed QR geometry. For `QrModel2Params::auto_grid()`, use `Context::qr_model2_decode_soft` directly and allow `BOBCAT_QR_MAX_WORKSPACE_BYTES` of scratch.
* Use `VaraState` for HF combining. `Rx::unpolicied_with_reference` lets `vara_hf_combine` inherit the session policy. Keep the reference measurements for every round.
* For experimental ADS-B set `BOBCAT_EXPERIMENTAL_ADSB` on both the context and parameters. Use `Plan::decode_adsb` for typed Q12 pulse sums.

</details>

The [demo](examples/demo.rs) also shows WAVA, ordered statistics decoding and standalone verification. The [workspace guide](../README.md) covers builds and linking. See the [Rust API](src/lib.rs) and [buffer guide](../../../docs/USAGE.md) for the other codec families and their input counts.
