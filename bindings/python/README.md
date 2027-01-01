# Bobcat 1.0.0 for Python

For a standalone Bit-FEC build, set `BOBCAT_LIB_PATH` to the installed shared library and add `bindings/python` to `PYTHONPATH`. Use `from bobcat_ctypes import FecPlan` for reusable Bit-FEC plans. The full Python package also exports `bobcat.FecPlan` and `bobcat.wire_fingerprint`. The plan’s `decode_unverified` allocates scratch per call and returns a candidate that the application must verify.

Use Python 3.9 or newer. Import `bobcat` for bit frames and channel helpers (`BOBCAT_1.0`, 23 C99 exports). Import `bobcat.soft_decision` for standard formats (`BOBCAT_SOFT_DECISION_1.0`, 67 C99 exports).

```sh
python3 -m pip install purrfec-bobcat
```

## Send a bit frame with a keyed check

Choose 1 ≤ k_bits ≤ n_bits ≤ 65,536 and pack bytes low bit first. Supply one signed Q4 reading per wire bit. Positive values favor zero, negative values favor one and zero marks an erasure.

The example verifies candidates with `sip40=(frame_id, mac_key, whiten_key)`. For an application check, omit `sip40` and pass a callable with signature `verify_cb(cand_bytes, k_bits) -> bool`.

```python
from array import array
import bobcat

mac_key = bytes(range(16))
whiten_key = bytes(range(16, 32))
payload = b"Hello from Bobcat"  # 136 bits -> k_bits = 176 (136 + 40-bit SipHash tag)
n_bits, k_bits = 352, 176

framed = bobcat.sip40_seal(n_bits, k_bits, 42, mac_key, whiten_key, payload)
cw = bobcat.encode(n_bits, k_bits, framed)
llr_q4 = array("b", (-24 if ((cw[i >> 3] >> (i & 7)) & 1) else 24 for i in range(n_bits)))
for flip in (11, 89, 203, 311):
    llr_q4[flip] = -(llr_q4[flip] // 3)

rec_framed, diag = bobcat.decode_soft(n_bits, k_bits, llr_q4, sip40=(42, mac_key, whiten_key))
assert diag.verified
assert bobcat.sip40_open(n_bits, k_bits, 42, mac_key, whiten_key, rec_framed) == payload
```

To reuse buffers, allocate `scratch = bobcat.new_scratch(n_bits, k_bits)`, a writable `bytearray` for the packed output and `diag = bobcat.FecDiag()`. Pass a prebuilt `bobcat.Sip40Verifier(frame_id, mac_key, whiten_key)` through `sip40` to `decode_soft_into` or `try_decode_soft_into`. A Python callback needs the GIL and can allocate. The fixed keys in the example are for tests only.

Layer-2 helpers (`boxplus_q4_i8`, `boxplus_q4_array`, `combine_xor_q4`, `glare_filter_q4`, `glare_filter_quads224_q4`, `sip40_seal`, `sip40_open`) and decode flags (`DecodeFlag.LOW_RAM_32K`, `DecodeFlag.ALLOW_UNVERIFIED`, `DecodeFlag.GREEDY_ONLY`) are exported directly on `bobcat`.

## Correct a Reed–Solomon word with `bobcat.soft_decision`

The companion provides a codec object for each supported family. Use a `Context` to select an implementation and share it across calls.

Encode `01 02 03`, change `03` to `07` and decode. The two parity bytes let this Reed–Solomon code correct one unknown byte error.

```python
import bobcat.soft_decision as sd

with sd.Context() as ctx:
    rs = sd.Rs1b(ctx, n=5, k=3)
    wire = bytearray(rs.encode(bytes([1, 2, 3])))
    wire[2] ^= 4
    corrected, report = rs.decode(wire)
    assert corrected == bytes.fromhex("01 02 03 04 04")
    assert report.corrected == 1
    print(corrected[:3].hex(" "))
```

This prints `01 02 03`. The default field polynomial is `0x11D`, with first root zero and step one.

`decode` returns all **five** bytes plus a `HardResult`. A hard correction has no posterior confidence guarantee.

## What if the receiver knows how uncertain each bit is?

Give Bobcat one signed log-likelihood ratio (LLR) per transmitted bit. A positive value favors zero, a negative value favors one and zero means no preference. A value of +8 in Q3 or +256 in Q8 represents odds of 2 to 1 for zero.

Here the default `GolayShort` profile is M17. Five weak signs are wrong. Bobcat finds a preferred message, but without independent reference evidence this fixture fails the no-signal test.

```python
from array import array
import bobcat.soft_decision as sd

with sd.Context() as ctx:
    code = sd.GolayShort(ctx, policy=sd.VerifyPolicy(odds_bits=6))
    llrs = array("b", [64] * 24)
    for i in (11, 12, 16, 17, 18):
        llrs[i] = 1
    for i in (20, 22, 23):
        llrs[i] = -64

    out = bytearray.fromhex("aa aa")
    report = sd.SoftResult()
    with code.new_workspace() as ws:
        status = code.try_decode_soft_into(llrs, ws, out, report, llr_width=8)
        assert status == sd.Status.ERR_REJECTED_UNVERIFIED
        assert out == bytes.fromhex("aa aa")
        diag = ws.soft_diag()
        assert (diag.corrected, diag.best_metric, diag.second_metric) == (5, 160, 6144)
```

`diag.corrected` describes the proposed word. The output and ordinary report remain untouched. The [worked example](../../codec_details.md) shows where 160 and 6,144 come from and why the same readings can pass with measured sync.

| Need | Use |
| --- | --- |
| New output and result objects | `encode`, `decode` or `decode_soft` where provided |
| Reuse output and report storage | The matching `*_into` method and `new_workspace()` |
| Handle ordinary rejection without an exception | A `try_*_into` method where available. Compare its integer to `Status.OK`, `Status.ERR_REJECTED_UNVERIFIED` or `Status.ERR_UNCORRECTABLE`. |
| Inspect a failed attempt | Read `ws.soft_diag()` or `ws.hard_diag()` immediately. Missing records can raise `BobcatStateError`. |

The raising methods use `BobcatRejectedError` and `BobcatUncorrectableError` for those two decode failures. Invalid arguments, buffer errors and other call failures can raise even in a `try_` method.

## How do I reuse a decoder?

For fixed parameters, compile a plan once and keep a separate workspace, writable output and report for each worker.

```python
import bobcat.soft_decision as sd

with sd.Context() as ctx:
    rs = sd.Rs1b(ctx, n=5, k=3)
    with rs.compile_plan() as plan, plan.new_workspace() as ws:
        out = bytearray(plan.decoded_bytes)
        report = sd.HardResult()
        wire = bytes.fromhex("01 02 07 04 04")
        plan.decode_into(wire, ws, out, report)
        assert out.hex() == "0102030404"
```

Convenience calls allocate Python objects and may create a temporary workspace. For a prepared loop use contiguous buffers, such as `bytearray` for output, `array("b")` for Q3 or `array("h")` for native signed Q8 samples.

The default LLR width is 16. Set `llr_width=8` and, when appropriate, `ref_width=8` for byte samples.

For a soft RS batch, use `rs.compile_plan(batch=words)` or the direct `words=` parameter. Supply a distinct report object per word for calls that take reports. With no explicit policy, Python budgets one look per word. A policy you supply to the codec, plan or call must cover the **whole batch**. For example, use `sd.VerifyPolicy(looks=64)` for 64 words, or increase `looks` for a wider search. A plan exposes the minimum as `plan.min_looks`.

Python shares one policy across words. The native API requires all policy fields to agree except `llr_scale_q16` and `es_n0_q20`, which it validates for each word. For competing alignments of **one** short codeword, use `GolayShort.decode_batch` instead.

<details>
<summary>Which object owns what?</summary>

A codec constructed from a `Context` uses that context for direct calls. A compiled `Plan` owns a native parameter snapshot.

Constructors copy a supplied verification policy. Supply an explicit per-call policy when the method supports it and the receiver needs a different budget.

A workspace owns aligned scratch. The extension releases the GIL around native decoding and serializes access to a workspace.

Avoid changing a participating array until the call finishes. After a fork, create fresh handles in the child.

</details>

## Which interface matches my data?

| Data | Python object |
| --- | --- |
| Byte codewords, short words or individual QR strips | `Rs1b`, `GolayShort`, `QrHeader` |
| Convolutional code or line-code levels | `ViterbiWava`, `Mlse` |
| Binary block, sparse graph or product code | `Osd`, `LdpcHf`, `Tpc` |
| HF control and repeated transmissions | `VaraHf` with a persistent `VaraState` |
| Radio packets | `Ble`, `Rfid`, experimental `Adsb` with both opt-ins |
| Complete QR data codewords or sampled modules | `QrModel2` with explicit geometry, or `QrModel2.auto_grid(ctx)` for a self-describing grid |

`QrModel2(ctx)` defaults to inferred version and fixed format M, mask zero. `auto_grid` infers both. For one unknown grid, 83 looks cover up to 81 RS blocks plus the format and version headers. The native decoder raises the effective count as needed. This example sets the full budget explicitly and decodes a synthetic V5-Q grid.

```python
import bobcat.soft_decision as sd

with sd.Context() as ctx:
    example = sd.QrModel2(ctx, version=5, ec_level=sd.QrEcLevel.Q)
    grid = example.encode(bytes(range(62)))
    grid_llrs = [-96 if bit else 96 for bit in grid]

    qr = sd.QrModel2.auto_grid(ctx, policy=sd.VerifyPolicy(looks=83))
    data, report = qr.decode_soft(grid_llrs, llr_width=8)
    version, level, mask = sd.qr_unpack_winner(report.verify.winner)
    assert (version, level, mask) == (5, sd.QrEcLevel.Q, 0)
    assert data == bytes(range(62))
```

For a real scan, replace `grid_llrs` with one signed Q3 reading per module in row order, without the quiet zone. Positive favors light.

Only fixed geometry supports encoding and plan creation. The returned data codewords still contain the QR bitstream framing.

## How do I run the source tests?

Use the [Bobcat checkout](https://github.com/catid/bobcat), CPython development headers, a C11 compiler, a C++20 compiler and CMake 3.22 or newer. In an activated virtual environment, run the following from the repository root.

```sh
cd bindings/python
python3 -m pip install "setuptools>=77" "packaging>=24.2" wheel pytest
python3 -B setup.py build_ext --inplace
python3 -B -m pytest -q
python3 -B demo.py
```

See the [Python methods](bobcat/soft_decision.py), [demo](demo.py) and [companion guide](../../docs/SOFT_DECISION.md) for the per-codec calls. See [PurrFEC](https://purrfec.com) for related libraries.
