# Bobcat for Python

Install `purrfec-bobcat` and import `bobcat`. The package includes a native library and a CPython extension. It requires Python 3.9 or newer.

```sh
python3 -m pip install purrfec-bobcat
```

## Can I fix one damaged byte?

Encode `01 02 03`, change `03` to `07` and decode. The two parity bytes let this Reed–Solomon code correct one unknown byte error.

```python
import bobcat

with bobcat.Context() as ctx:
    rs = bobcat.Rs1b(ctx, n=5, k=3)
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
import bobcat

with bobcat.Context() as ctx:
    code = bobcat.GolayShort(ctx, policy=bobcat.VerifyPolicy(odds_bits=6))
    llrs = array("b", [64] * 24)
    for i in (11, 12, 16, 17, 18):
        llrs[i] = 1
    for i in (20, 22, 23):
        llrs[i] = -64

    out = bytearray.fromhex("aa aa")
    report = bobcat.SoftResult()
    with code.new_workspace() as ws:
        status = code.try_decode_soft_into(llrs, ws, out, report, llr_width=8)
        assert status == bobcat.Status.ERR_REJECTED_UNVERIFIED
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
import bobcat

with bobcat.Context() as ctx:
    rs = bobcat.Rs1b(ctx, n=5, k=3)
    with rs.compile_plan() as plan, plan.new_workspace() as ws:
        out = bytearray(plan.decoded_bytes)
        report = bobcat.HardResult()
        wire = bytes.fromhex("01 02 07 04 04")
        plan.decode_into(wire, ws, out, report)
        assert out.hex() == "0102030404"
```

Convenience calls allocate Python objects and may create a temporary workspace. For a prepared loop use contiguous buffers, such as `bytearray` for output, `array("b")` for Q3 or `array("h")` for native signed Q8 samples.

The default LLR width is 16. Set `llr_width=8` and, when appropriate, `ref_width=8` for byte samples.

<details>
<summary>Which object owns what?</summary>

A codec constructed from a `Context` uses that context for direct calls. A compiled `Plan` owns a native parameter snapshot.

Constructors copy a supplied verification policy. Supply an explicit per-call policy when the method supports it and the receiver needs a different budget.

A workspace owns aligned scratch. The extension releases the GIL around native work and serializes access to a workspace.

Avoid changing a participating array until the call finishes. After a fork, create fresh handles in the child.

For an RS batch use `rs.compile_plan(batch=words)` or the direct `words=` parameter. Supply one distinct report object per word. For competing alignments of **one** short codeword, use `GolayShort.decode_batch` instead.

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

`QrModel2(ctx)` defaults to inferred version and fixed format M, mask zero. `auto_grid` infers both. Use its direct `decode_soft` and unpack `report.verify.winner` with `bobcat.qr_unpack_winner`.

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

See the [Python methods](bobcat/codec.py), [demo](demo.py) and [buffer and policy guide](../../docs/USAGE.md) for the per-codec calls. See [PurrFEC](https://purrfec.com) for related libraries.
