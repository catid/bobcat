# Bobcat 1.0.0 for Go

Choose a Go package by the format you receive. Both packages use cgo and provide reusable native scratch.

| Import path | Native API | Use it for |
| --- | --- | --- |
| `github.com/catid/bobcat/bindings/go/bobcat` | `BOBCAT_1.0`, 23 C99 exports | Bit frames with 1 ≤ k ≤ n ≤ 65,536, channel helpers and Sip40 |
| `github.com/catid/bobcat/bindings/go/bobcat/softdecision` | `BOBCAT_SOFT_DECISION_1.0`, 67 C99 exports | Standard formats such as Reed–Solomon, Golay, QR and HF radio |

## Building the native archives

Start at the repository root. You need Go 1.22 or newer with cgo enabled, Bash, CMake 3.22 or newer, a C compiler and a C++20 compiler.

```sh
cd bindings/go
go generate ./...
go run ./cmd/demo
```

`build_native.sh` compiles static `native/libbobcat.a` and `native/libbobcat_soft_decision.a` with full per-TU SIMD isolation (`-fno-exceptions -fno-rtti -fno-lto`).

## Quick Start

This receiver uses a 512-bit frame, a 40-bit tag and one erased reading. Use application keys outside this test. Keep the scratch open until the decode finishes.

```go
package main

import (
	"bytes"
	"fmt"

	"github.com/catid/bobcat/bindings/go/bobcat"
)

func main() {
	const nBits, kBits uint32 = 512, 256
	macKey, whtKey := [16]byte{1}, [16]byte{2} // test keys
	payload := make([]byte, 27) // 216 bits = 256 - 40-bit Sip40 tag
	copy(payload, "Hello from Bobcat")
	framed := make([]byte, bobcat.PackedBytes(kBits))
	if err := bobcat.Sip40Seal(nBits, kBits, 1, macKey, whtKey, payload, framed); err != nil {
		panic(err)
	}

	cw := make([]byte, bobcat.PackedBytes(nBits))
	if err := bobcat.Encode(nBits, kBits, framed, cw); err != nil {
		panic(err)
	}

	llr := make([]int8, nBits)
	for i := uint32(0); i < nBits; i++ {
		if ((cw[i>>3] >> (i & 7)) & 1) != 0 {
			llr[i] = -22
		} else {
			llr[i] = 22
		}
	}
	llr[7] = -llr[7]
	llr[129] = 0 // erasure

	scratch, err := bobcat.NewScratchL2()
	if err != nil {
		panic(err)
	}
	defer scratch.Close()

	opts := bobcat.NewDecodeOpts()
	opts.Sip40 = &bobcat.Sip40Params{NBits: nBits, FrameID: 1, MacKey: macKey, WhitenKey: whtKey}
	decFramed := make([]byte, bobcat.PackedBytes(kBits))
	diag, err := bobcat.DecodeSoft(nBits, kBits, llr, &opts, scratch, decFramed)
	if err != nil {
		panic(err)
	}

	decPayload := make([]byte, bobcat.PackedBytes(kBits-bobcat.Sip40TagBits))
	if err := bobcat.Sip40Open(nBits, kBits, 1, macKey, whtKey, decFramed, decPayload); err != nil {
		panic(err)
	}
	if !bytes.Equal(decPayload, payload) || !diag.Verified() {
		panic("mismatch")
	}
	fmt.Println("Decoded cleanly on ISA:", bobcat.ISAName(diag.ISAUsed))
}
```

For repeated frames call `bobcat.WireFingerprint(nBits, kBits)` to check compatibility and `bobcat.NewPlan(nBits, kBits)` to prepare the wire. Reuse `plan.Encode` and `plan.DecodeSoft` with independent scratch for concurrent decodes.

For application-defined CRC, MAC, or header checks, leave `opts.Sip40` nil and set `opts.Verify = func(candidate []byte, kBits uint32) bool { ... }`. Set `opts.Flags |= bobcat.FlagLowRAM32K` for a 32 KiB limit or `bobcat.FlagGreedyOnly` for an 8 KiB clean-link zero-disagreement pre-pass. Layer-2 channel helpers (`BoxplusQ4I8`, `BoxplusQ4Array`, `CombineXORQ4`, `GlareFilterQ4`, `GlareFilterQuads224Q4`, `Sip40Seal`, `Sip40Open`, `Sip40Verify`) are exported directly on `bobcat`. On any error or rejection, `msgOut` is guaranteed untouched.

## Running all checks

```sh
cd bindings/go
go vet ./...
go test -race -count=1 ./...
GOEXPERIMENT=cgocheck2 go test -count=1 ./...
```
