# Bobcat 2.0.0 for Python

Use `bobcat` to send any number of bits through a noisy link. Use `bobcat.soft_decision` when a standard determines which bits to send. The distribution name is `purrfec-bobcat`.

## Build from this checkout

Run from the repository root in an activated CPython 3.9+ environment with Python development headers, CMake 3.22+, a C compiler and a C++20 compiler.

```sh
python3 -m pip install ./bindings/python
```

For local development, build the extension in place and run the tests from `bindings/python`. Setting `BOBCAT_LIB_PATH` to an absolute path to the core shared library also enables the standalone ctypes tests.

```sh
cd bindings/python
python3 -m pip install setuptools wheel pytest
python3 -B setup.py build_ext --inplace
python3 -B -m pytest -q
python3 -B demo.py
```

## Send a checked packet

A 128-bit message holds 11 bytes of application data and a five-byte Sip40 tag. This loopback uses fixed test keys, one erased sample and a reusable plan. The candidate check happens inside decoding. Open the recovered message to extract the payload.

```python
from array import array
import bobcat

n, k = 256, 128
keys = (7, bytes(range(16)), bytes(range(16, 32)))
payload = b"Hello radio"
plan = bobcat.FecPlan(n, k)
assert plan.info.wire_fingerprint_u64 == bobcat.wire_fingerprint(n, k)
framed = bobcat.sip40_seal(n, k, *keys, payload)
wire = plan.encode(framed)
q4 = array("b", (-24 if wire[i >> 3] & (1 << (i & 7)) else 24
                 for i in range(n)))
q4[11] = 0
received, diag = plan.decode_soft(q4, sip40=keys)
assert diag.verified
assert bobcat.sip40_open(n, k, *keys, received) == payload

q8 = array("h", (16 * v for v in q4))
out = bytearray(bobcat.packed_bytes(k))
scratch = bobcat.new_scratch(n, k)
report = bobcat.FecDiag()
plan.decode_soft_q8_into(q8, scratch, out, report, sip40=keys)
assert report.verified and out == framed
```

Pack low bit first. A positive reading favors zero, a negative reading favors one and zero is unknown. Q4 uses 8 times the natural log odds. Q8 uses 128 times the natural log odds. Use the original high-resolution readings when available.

| Need | Python entry point |
| --- | --- |
| Single frame | `encode`, `decode_soft`, `decode_soft_q8`, `decode_hard` |
| Fixed dimensions | `FecPlan(n, k)`, its `info` property and the methods above for soft input |
| Reuse buffers | `encode_into` and the `decode_*_into` functions with writable output and independent scratch per worker |
| Inspect status directly | `try_decode_soft_into`, `try_decode_soft_q8_into` or `try_decode_hard_into` and `Status.OK` |
| Custom packet check | `verify_cb(candidate_bytes, k_bits) -> bool` in place of `sip40` |
| Reuse a keyed check | `Sip40Verifier(frame_id, mac_key, whiten_key)` |
| Known message positions | Supply both `known_mask` and `known_bits` as packed message-length buffers |

`Effort.DEEP` and 64 checks are the defaults. `DecodeFlag.LOW_RAM_32K` limits scratch and `DecodeFlag.GREEDY_ONLY` checks a hard decision. The default coded decode requires a verifier. `DecodeFlag.ALLOW_UNVERIFIED` explicitly permits a candidate without one.

On rejection the destination stays intact. Raising calls distinguish `BobcatRejectedError`, `BobcatUncorrectableError` and `BobcatBudgetExhaustedError`. Invalid buffers can raise even with a `try_` function. Python callbacks enter the interpreter and can allocate.

The [bit guide](../../docs/USAGE.md) covers `boxplus_q4_array`, `combine_xor_q4` and the glare filters. For a standalone shared library, put this directory on `PYTHONPATH`, set `BOBCAT_LIB_PATH` and import `FecPlan` from [bobcat_ctypes](bobcat_ctypes.py). Its `decode_unverified` and `decode_unverified_q8` allocate per call. Verify the estimate before delivery.

## Correct a Reed–Solomon word

```python
import bobcat.soft_decision as sd

with sd.Context() as ctx:
    rs = sd.Rs1b(ctx, n=5, k=3)
    wire = bytearray(rs.encode(bytes([1, 2, 3])))
    wire[2] ^= 4
    corrected, report = rs.decode(wire)
    assert corrected == bytes.fromhex("01 02 03 04 04")
    assert report.corrected == 1
    with rs.compile_plan() as plan, plan.new_workspace() as ws:
        result = bytearray(plan.decoded_bytes)
        plan.decode_into(wire, ws, result, sd.HardResult())
        assert result == corrected
```

RS returns the entire word including parity. Hard correction alone gives no posterior confidence measure. For soft decoding, chronological bits start at the high bit. Pass signed base-two Q3 with `llr_width=8` or Q8 with the default width 16. Use `ref_width` for independent reference samples.

For `rs.compile_plan(batch=words)` supply one report per word. A custom `sd.VerifyPolicy(looks=words)` must cover the batch and any additional acceptance opportunities. Check `plan.min_looks`. For competing windows on one short word use `GolayShort.decode_batch`.

Read `ws.soft_diag()` or `ws.hard_diag()` immediately after rejection. The [standards guide](../../docs/SOFT_DECISION.md) explains the acceptance tests and the [Python API](bobcat/soft_decision.py) lists the supported codecs.
