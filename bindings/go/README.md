# Bobcat Go Bindings (`BOBCAT_1.0`)

Self-contained, zero-third-party-dependency Go (`cgo`) bindings for `catid/bobcat` covering all 50 `BOBCAT_1.0` C99 exports:

- **Context & Posterior Verification:** `Context`, `Workspace`, `VerifyPolicy`, `VerifyResult`, `QuantizeInt8`, `QuantizeInt16`, `Verify`
- **Cyclic Byte RS & Optical Headers:** `Rs1b` (hard + soft GMD/Chase & bit-erasure), `QrHeader` (Format & Version soft-ML)
- **Short Block Codes:** `GolayShort` (`M17` Turyn Golay, `POCSAG`, `BT15`, `BT_HEC`, `TC63`, `P25_NID`, `DMR_QR16`)
- **Convolutional & Line Codes:** `ViterbiWava` (`K=4..9`, zero-tail, truncated, tail-biting WAVA, serial list-Viterbi, CCSDS concatenated RS), `Mlse` (`FM0`, `Miller`)
- **Binary Block Soft Decoding:** `Osd` (`eBCH(128,64)`, `QR1H`, `QR2H`, `IL2P15`, and custom generator matrices, orders `0..3`)
- **M3 HF & Wireless Surfaces:** `LdpcHf`, `VaraHf` (`VaraState`, QRN, control, incremental redundancy combining, ACK), `Adsb` (explicit dual opt-in), `Ble`, `Rfid`

## Concurrency & Memory Safety

- `Context` holds an immutable native dispatch table behind a private pointer-backed `RWMutex` owner: multiple goroutines may share one `*Context` concurrently (each with its own `*Workspace`) while `Close()` synchronizes with all in-flight cgo calls (zero TOCTOU use-after-free).
- `Workspace` owns a reusable 64-byte-aligned native scratch arena protected by a private pointer-backed `Mutex`, achieving **0 Go heap allocations per steady-state decode call** (`testing.AllocsPerRun == 0`).
- All cgo calls pass flat scalar/pointer arguments into C99 stack trampolines (`bridge.h`), passing `GOEXPERIMENT=cgocheck2` and `-race` cleanly.

## Build & Test

Requires a C++20 compiler, CMake (`>= 3.22`), and Go (`>= 1.22`).

```bash
cd bindings/go
go generate ./...                               # builds bindings/go/native/libbobcat.a via CMake
go vet ./...
go test -race -v ./...
GOEXPERIMENT=cgocheck2 go test -count=1 -v ./...
go run ./cmd/demo
```
