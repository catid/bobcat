# Bobcat 2.0.0 for Go

The `bobcat` package wraps the 26 core C functions. Its `softdecision` subpackage wraps the optional 67-function standards library. Both use cgo.

## Build locally

From the repository root, use Go 1.22 or newer with cgo enabled, Bash, CMake 3.22+, a C compiler and a C++20 compiler.

```sh
cd bindings/go
go generate ./...
go run ./cmd/demo
```

[build_native.sh](build_native.sh) builds `native/libbobcat.a` and `native/libbobcat_soft_decision.a`. Generate the archives for the machine and toolchain that will link the Go program. Repeat generation when the native sources change.

## Decode with a reusable plan

Save the example outside the package directories and run it with `go run` from the module. Here the verifier knows the transmitted bytes for a loopback test. A receiver should check its packet’s CRC or tag.

```go
package main

import (
    "bytes"
    "fmt"

    "github.com/catid/bobcat/bindings/go/bobcat"
)

func main() {
    const n, k = 24, 12
    plan, err := bobcat.NewPlan(n, k)
    if err != nil { panic(err) }
    msg := []byte{0x65, 0x0b}
    wire := make([]byte, bobcat.PackedBytes(n))
    if err := plan.Encode(msg, wire); err != nil { panic(err) }

    samples := make([]int16, n)
    for i := range samples {
        samples[i] = 384
        if wire[i >> 3] & (1 << (i & 7)) != 0 { samples[i] = -384 }
    }
    samples[7] = 0
    opt := bobcat.NewDecodeOpts()
    opt.Verify = func(candidate []byte, bits uint32) bool {
        return bits == k && bytes.Equal(candidate, msg)
    }
    scratch, err := bobcat.NewScratchForParams(n, k, opt.Effort, opt.Flags)
    if err != nil { panic(err) }
    defer scratch.Close()
    out := make([]byte, bobcat.PackedBytes(k))
    diag, err := plan.DecodeSoftQ8(samples, &opt, scratch, out)
    if err != nil { panic(err) }
    fmt.Printf("%x verified=%t\n", out, diag.Verified())
}
```

Expect `650b verified=true`. `plan.Info()` returns the selected engine, wire ID, storage sizes and fingerprint. Compare its `WireFingerprint` field with `bobcat.WireFingerprint(n, k)`. Share a plan with independent scratch and output buffers for concurrent calls. The decoder holds the scratch lock during verification. Reusing or closing that scratch in the callback would deadlock.

| Channel data | Direct call | Plan method |
| --- | --- | --- |
| `[]int8` Q4, 8 × natural log odds | `bobcat.DecodeSoft` | `plan.DecodeSoft` |
| `[]int16` Q8, 128 × natural log odds | `bobcat.DecodeSoftQ8` | `plan.DecodeSoftQ8` |
| Packed low-bit-first `[]byte` | `bobcat.DecodeHard` | Use the direct function |

Positive samples favor zero and zero is an erasure. `bobcat.NewDecodeOpts()` selects DEEP, automatic dispatch and 64 checks. `FlagLowRAM32K` pairs with `NewScratchL1` and `FlagGreedyOnly` restricts work to a hard decision. Use `KnownMask` and `KnownBits` together to fix message positions.

For a keyed check, reserve 40 of the `k` bits, call `Sip40Seal` before encoding and set `opt.Sip40` to a `*bobcat.Sip40Params` with `NBits`, `FrameID`, `MacKey` and `WhitenKey`. Leave `Verify` nil in that case. Open the accepted frame with `Sip40Open`. A failed decode preserves the output slice. Check the error before reading it.

See the [bit guide](../../docs/USAGE.md) for channel helpers such as `BoxplusQ4`, `CombineXorQ4` and `GlareFilterQuads224Q4`.

## Standard formats

Import `github.com/catid/bobcat/bindings/go/bobcat/softdecision`. Start with `NewContext` and `NewVerifyPolicy`. Use `LLRInt8` for base-two Q3 and `LLRInt16` for base-two Q8. Chronological bit strings are high bit first. A hard RS result includes the parity bytes.

Use the [standards guide](../../docs/SOFT_DECISION.md) for geometry and verification limits. Keep mutable workspaces separate per goroutine. Close native resources after the last call.

```sh
go vet ./...
go test -race -count=1 ./...
GOEXPERIMENT=cgocheck2 go test -count=1 ./...
```
