# purrfec-bobcat · Safe Rust API for Bobcat 2.0.0

Add the package to your application and import it as `purrfec_bobcat`. This example selects the bit API alone. Omit `default-features = false` to include the optional standards codecs.

```toml
[dependencies]
purrfec-bobcat = { version = "2.0.0", default-features = false }
```

## Recover a 12-bit message

The example sends two packed bytes in a 24-bit frame and erases one reading. A loopback check compares with the original bytes. Use a packet check at a real receiver.

```rust
use purrfec_bobcat::{DecodeOpts, FecPlan, FecScratch, Result};

fn main() -> Result<()> {
    let plan = FecPlan::new(24, 12)?;
    let message = [0x65, 0x0b];
    let mut wire = [0u8; 3];
    plan.encode(&message, &mut wire)?;
    let mut channel = [0i16; 24];
    for (i, sample) in channel.iter_mut().enumerate() {
        let bit = (wire[i >> 3] >> (i & 7)) & 1;
        *sample = if bit == 0 { 384 } else { -384 };
    }
    channel[7] = 0;
    let opts = DecodeOpts::new().low_ram_32k();
    let mut scratch = FecScratch::l1_32k()?;
    let mut out = [0u8; 2];
    let diag = plan.decode_soft_q8_with(
        &channel, &opts,
        |candidate, bits| bits == 12 && candidate == message,
        &mut scratch, &mut out,
    )?;
    assert!(diag.is_verified());
    assert_eq!(out, message);
    Ok(())
}
```

`FecPlan::new` and `FecScratch` allocate aligned storage. Keep them for repeated calls. Query `plan.info()?` for the engine, wire ID, fingerprint and three scratch sizes. Use `wire_fingerprint(n, k)` to compare configured shapes.

| Input | Packet verifier closure | Keyed or explicit options |
| --- | --- | --- |
| `&[i8]` Q4 | `decode_soft_with` | `decode_soft` |
| `&[i16]` Q8 | `decode_soft_q8_with` | `decode_soft_q8` |
| `&[u8]` hard input | `decode_hard_with` | `decode_hard` |

The soft calls are available as plan methods and free functions. The hard calls take dimensions directly. Packed arrays start at the low bit and use `packed_bytes(bits)` bytes. Q4 uses 8 times the natural log odds of zero and Q8 uses 128. Zero marks an erasure.

## Control delivery

`DecodeOpts::new()` selects DEEP and up to 64 candidate checks. Use `with_effort`, `with_max_verify_calls` and `with_known_bits(mask, bits)` to bound work and pin message positions. An error leaves the caller’s output unchanged. `FecDiag` reports `verify_calls()`, `effort_used()` and `isa_used()`.

| Decoder setting | Matching storage |
| --- | --- |
| Default | `FecScratch::l2_512k()?` |
| `low_ram_32k()` | `FecScratch::l1_32k()?` |
| `greedy_only()` | `FecScratch::greedy_8k()?` |
| Exact size | `FecScratch::for_params(n, k, effort, flags)?` |

Choose either a verifier closure or `with_sip40(Sip40Params::new(n, id, &mac, &whiten))`. With Sip40, reserve 40 message bits for the tag. Call `sip40_seal` before encoding and `sip40_open` after successful decode. Keep keys alive while the options borrow them. `allow_unverified()` explicitly permits an unchecked estimate. Inspect `is_unverified_best()` before using it.

The [channel helpers](../../../docs/USAGE.md#channel-and-framing-helpers) include `boxplus_q4_array`, `combine_xor_q4` and both glare filters.

## Decode a standard format

With the `soft-decision` feature use `purrfec_bobcat::soft_decision`. Create a `Context`, choose a `PlanSpec` such as `PlanSpec::rs1b(&params, words)` and call `Plan::new(&ctx, &spec)`. Allocate `plan.new_workspace()?` per worker. Follow the [standards conventions](../../../docs/SOFT_DECISION.md) for high-bit-first observations, verification policy and output sizes.

The [workspace guide](../README.md) covers building and testing both feature sets.
