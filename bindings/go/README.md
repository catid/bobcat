# Bobcat for Go

Three bytes go in, five come out. Change the third byte from `03` to `07` and the example below prints `01 02 03 04 04 (1 corrected)`.

The last two bytes are parity. A Reed–Solomon decode returns the **whole corrected word**.

## How do I build the native part?

Use a checkout of the repository with Go 1.22 or newer, cgo enabled, Bash, CMake 3.22 or newer, and C and C++20 compilers. From the repository root, run

```sh
cd bindings/go
go generate ./...
go run ./cmd/demo
```

[Generation](build_native.sh) builds `native/libbobcat.a` from the repository sources. The [cgo package](bobcat/bobcat.go) also includes the root C header.

Run generation again after native source or compiler changes. `go build` alone skips that step.

## How do I correct the damaged byte?

Save this as `main.go` in `bindings/go` and run `go run main.go` there. The final argument to `NewPlanRs1b` is the number of words per call.

```go
package main

import (
	"fmt"

	"github.com/catid/bobcat/bindings/go/bobcat"
)

func run() error {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		return err
	}
	defer ctx.Close()

	plan, err := ctx.NewPlanRs1b(bobcat.Rs1bParams{
		N: 5, K: 3, Polynomial: 0x11d, FCR: 0, Prim: 1,
		Basis: bobcat.BasisPoly, SoftMode: bobcat.RsGmdChase,
	}, 1)
	if err != nil {
		return err
	}
	defer plan.Close()

	ws, err := plan.NewWorkspace()
	if err != nil {
		return err
	}
	defer ws.Close()

	wire := make([]byte, plan.Geometry().WireBytes)
	out := make([]byte, plan.Geometry().DecodedBytes())
	report := make([]bobcat.HardResult, plan.Batch())
	if err := plan.Encode([]byte{1, 2, 3}, ws, wire); err != nil {
		return err
	}
	wire[2] ^= 4
	if err := plan.Decode(wire, nil, ws, out, report); err != nil {
		return err
	}
	fmt.Printf("% x (%d corrected)\n", out, report[0].Corrected)
	return nil
}

func main() {
	if err := run(); err != nil {
		panic(err)
	}
}
```

The `nil` argument means there are no declared erasures. Two parity bytes can correct one unknown bad byte.

Outside that radius, a hard call can return a different valid word. See the [hand calculation](../../codec_details.md).

## What changes with soft input?

Start with `bobcat.NewVerifyPolicy()`. Build a `bobcat.Rx` with that `Policy` and `Data` from `bobcat.LLRInt8` (Q3) or `bobcat.LLRInt16` (Q8).

Each sample represents one bit. Positive favors zero, negative favors one, and zero expresses no preference.

Provide independent sign-aligned observations of known bits in `Reference` when available. The five-byte example takes **40** data samples. Keep input, output and report slices separate.

| Task | Call and buffer rule |
| --- | --- |
| One word | `plan.DecodeSoftOne(rx, aux, ws, out)` returns a `SoftResult` and an error. Pass `nil` for unused auxiliary data. |
| Multiple RS words | `plan.DecodeSoft(rx, aux, ws, out, reports)` splits one contiguous data slice by word and shares the policy and reference. Provide `plan.Batch()` reports. |
| Several possible alignments of one short word | `ctx.ShortDecodeBatch` tests competing looks. Pass `nil` or exactly one `ShortLook` per position. |
| HF retransmissions | Initialize `NewVaraState` with the session policy. Only `VaraHfCombine` accepts `Rx.OmitPolicy` to inherit it. |
| Experimental DF17 | Set `FlagExperimentalADSB` in context and parameters. `plan.DecodeAdsb` takes typed Q12 sums and returns a complete frame through its output slice. |

Check the error before reading output. Use `errors.Is` with `bobcat.ErrRejectedUnverified` or `bobcat.ErrUncorrectable` to distinguish a failed decision from a call error.

If a diagnostic was staged, call `ws.SoftDiag()` or `ws.HardDiag(dst)` before reusing the workspace. `HardDiag(nil)` queries the number of records.

## What can goroutines share?

Share a `*Context` or a compiled `*Plan`. Give each active goroutine its own `*Workspace` and output slices.

Operations on one workspace serialize, and another operation can invalidate a pending diagnostic. Close each native owner when finished.

<details>
<summary>How much memory should I prepare?</summary>

`plan.Geometry()` gives aggregate sizes for the batch. `DecodedBytes()` equals `WireBytes` for RS and ADS-B and `DataBytes` otherwise.

`plan.NewWorkspace()` sizes the aligned scratch for that plan. `ws.Ensure(n)` can grow it for a different job.

Go also allocates native staging for candidates, RS descriptors and reports, and 4,096 optional look reports. For more reports, call `ws.ReserveShortLooks(looks)` in advance and size scratch separately for the [short-block batch](../../docs/USAGE.md). Reserving reports leaves the scratch length unchanged.

The [demo](cmd/demo/main.go) covers soft RS, M17, WAVA, OSD and rejection. The [plan constructors](bobcat/plan.go) also cover MLSE, LDPC, HF, BLE, RFID, TPC and QR Model 2. See [usage](../../docs/USAGE.md) for which calls each family supports.

</details>

## How do I run the checks?

Run these from `bindings/go` after generation.

```sh
go vet ./...
go test -race -count=1 ./...
GOEXPERIMENT=cgocheck2 go test -count=1 ./...
```
