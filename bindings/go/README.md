# Bobcat Go Bindings (`BOBCAT_2.0`)

Self-contained, zero-third-party-dependency Go (`cgo`) bindings for `catid/bobcat` covering all 67 `BOBCAT_2.0` C99 exports across 31 public record structures, two opaque handles, and nine ISA selectors (`ISAAuto` plus eight concrete backends; sign convention `+LLR => bit 0`, `-LLR => bit 1`):

- **Context, Precompiled Plans, Diagnostics & Posterior Verification:** `Context`, `Plan` (`NewPlanRs1b`, `NewPlanGolayShort`, `NewPlanViterbiWava`, `NewPlanMlse`, `NewPlanOsd`, `NewPlanLdpcHf`, `NewPlanVaraHf`, `NewPlanAdsb`, `NewPlanBle`, `NewPlanRfid`, `NewPlanTpc`, `NewPlanQrModel2`), `Geometry`, `Workspace` (`SoftDiag`, `HardDiag`, `ReserveShortLooks`), `ChannelModel`, `VerifyPolicy`, `VerifyResult`, `HardResult`, `SoftResult`, `QuantizeInt8`, `QuantizeInt16`, `LlrAccumulate`, `LlrFinalizeInt8`, `Verify`
- **Cyclic Byte Reed-Solomon:** `Rs1b` (hard bounded-distance/erasure returning `[]HardResult` + soft `RsGmdChase`, `RsGrayChase2`, and `RsBitErasures` returning `[]SoftResult`)
- **Short Block Codes & Optical QR Headers:** `GolayShort` (all 10 profiles: `M17` Turyn Golay, `POCSAG31/32`, `BT15`, `BT_HEC`, `TC63` with `ShortFlagTC63IgnoreFiller`, `P25_NID`, `DMR_QR16`, and `QR_FORMAT` / `QR_VERSION` with `Copies` in `{1, 2}`; single-frame + multi-look `ShortDecodeBatch`)
- **Convolutional & Line Codes:** `ViterbiWava` (`K` in `{4, 5, 7, 9}`: zero-tail, truncated, and `List=1` tail-biting WAVA incl. `K=9`, serial list-Viterbi on `K in {4, 5, 7}`, `TrellisM17LSF` with `K=5, DataBits=240`, and unified unpunctured `K=7` `TrellisCCSDSRS` concatenated RS with `Interleave` in `1..5`), `Mlse` (`FM0`, `Miller`)
- **Binary Block Soft Decoding:** `Osd` (`eBCH(128,64)`, `QR1H`, `QR2H`, `IL2P15` with optional `N=0, K=0` preset inference, custom generator matrices, orders `0..3`, and `OsdFlagDminTail` distance-certified omitted-tail tightening)
- **HF & Wireless Surfaces:** `LdpcHf`, `VaraHf` (`NewVaraState(ctx, params, policy)`, QRN, control, incremental-redundancy combining with `Rx.OmitPolicy`, ACK), `Adsb` (`Encode` + `Decode`, explicit dual opt-in), `Ble` (`Encode` + `Decode`), `Rfid` (`Encode` + `Decode`), `Tpc` (`TpcEncode`, `TpcDecode`, `TpcDecodeSoft`), and `QrModel2` (`QrModel2GeometryFor`, `QrModel2Encode`, `QrModel2DecodeSoft`)

## Quick Start

```go
package main

import (
	"fmt"
	"log"

	"github.com/catid/bobcat/bindings/go/bobcat"
)

func main() {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		log.Fatal(err)
	}
	defer ctx.Close()

	plan, err := ctx.NewPlanOsd(bobcat.OsdParams{
		Profile: bobcat.OsdEBCH128,
		Order:   2,
		Flags:   bobcat.OsdFlagDminTail,
	})
	if err != nil {
		log.Fatal(err)
	}
	defer plan.Close()

	ws, err := plan.NewWorkspace()
	if err != nil {
		log.Fatal(err)
	}
	defer ws.Close()

	fmt.Printf("Plan ready: %d -> %d bits (ISA=%s)\n",
		plan.Geometry().DataBits, plan.Geometry().WireBits, bobcat.ISAName(ctx.ActiveISA()))
}
```

## Concurrency & Memory Safety

- `Context` and `Plan` hold immutable native dispatch/plan tables behind private pointer-backed `RWMutex` owners: multiple goroutines may share one `*Context` and `*Plan` concurrently (each with its own `*Workspace`) while `Close()` synchronizes with all in-flight cgo calls (zero TOCTOU use-after-free and zero recursive `RLock` deadlock).
- `Workspace` owns a reusable 64-byte-aligned native scratch arena (plus pre-allocated `MaxCandidates`, `MaxWords` RS1B batch, and 4,096-look `ShortDecodeBatch` staging extendable upfront via `ReserveShortLooks`) protected by a private pointer-backed `Mutex`, achieving **0 Go heap allocations and 0 native heap allocations per prepared steady-state encode/decode/verify call** (`testing.AllocsPerRun == 0`).
- All cgo calls pass direct `&slice[0]` element addresses into C99 stack trampolines (`bridge.h`), passing `GOEXPERIMENT=cgocheck2` and `-race` cleanly even for slices backed by embedded arrays inside pointer-bearing Go structs.

## Build & Test

Requires a C++20 compiler, CMake (`>= 3.22`), and Go (`>= 1.22`).

```bash
cd bindings/go
go generate ./...                               # builds bindings/go/native/libbobcat.a via CMake
go vet ./...
go test -race -count=1 -v ./...
GOEXPERIMENT=cgocheck2 go test -count=1 -v ./...
go run ./cmd/demo
```
