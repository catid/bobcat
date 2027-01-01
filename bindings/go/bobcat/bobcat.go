// Package bobcat provides safe, idiomatic, zero-hot-allocation Go bindings for
// catid/bobcat (BOBCAT_2.0 arbitrary-(n, k) Bit-FEC and Layer-2 channel helpers,
// all 26 C99 exports). For classical standards codecs (RS1B, Golay/M17, WAVA,
// MLSE, OSD, HF LDPC, VARA HF, BLE, RFID, TPC, QR Model 2), import subpackage
// github.com/catid/bobcat/bindings/go/bobcat/softdecision.
package bobcat

//go:generate bash ../build_native.sh

/*
#cgo CFLAGS: -std=c99 -I${SRCDIR}/../../../include -DBOBCAT_STATIC=1
#cgo LDFLAGS: ${SRCDIR}/../native/libbobcat.a
#include "fec_bridge.h"
*/
import "C"

import (
	"fmt"
	"runtime"
	"runtime/cgo"
	"sync"
	"unsafe"
)

// ABI and BOBCAT_2.0 protocol constants matching include/bobcat/bobcat.h.
const (
	VersionMajor        uint32 = C.BOBCAT_VERSION_MAJOR
	VersionMinor        uint32 = C.BOBCAT_VERSION_MINOR
	VersionPatch        uint32 = C.BOBCAT_VERSION_PATCH
	ABIVersionConst     uint32 = C.BOBCAT_ABI_VERSION
	WorkspaceAlignConst int    = C.BOBCAT_WORKSPACE_ALIGN
	MaxNBits            uint32 = C.BOBCAT_MAX_N_BITS
	DefaultVerifyCalls  uint32 = C.BOBCAT_DEFAULT_VERIFY_CALLS
	Sip40TagBits        uint32 = C.BOBCAT_SIP40_TAG_BITS
	Sip40KeyBytes       int    = C.BOBCAT_SIP40_KEY_BYTES

	FlagLowRAM32K       uint32 = C.BOBCAT_FLAG_LOW_RAM_32K
	FlagAllowUnverified uint32 = C.BOBCAT_FLAG_ALLOW_UNVERIFIED
	FlagGreedyOnly      uint32 = C.BOBCAT_FLAG_GREEDY_ONLY

	DiagFlagVerified       uint32 = C.BOBCAT_DIAG_FLAG_VERIFIED
	DiagFlagUnverifiedBest uint32 = C.BOBCAT_DIAG_FLAG_UNVERIFIED_BEST
	DiagFlagLowRAM32K      uint32 = C.BOBCAT_DIAG_FLAG_LOW_RAM_32K
	DiagFlagBudgetHit      uint32 = C.BOBCAT_DIAG_FLAG_BUDGET_HIT
)

// Status represents a Bobcat C99 status code (bobcat_status_t).
type Status int32

const (
	StatusOK                   Status = C.BOBCAT_OK
	StatusRejectedUnverified   Status = C.BOBCAT_ERR_REJECTED_UNVERIFIED
	StatusUncorrectable        Status = C.BOBCAT_ERR_UNCORRECTABLE
	StatusInvalidArg           Status = C.BOBCAT_ERR_INVALID_ARG
	StatusBufferTooSmall       Status = C.BOBCAT_ERR_BUFFER_TOO_SMALL
	StatusWorkspaceTooSmall    Status = C.BOBCAT_ERR_WORKSPACE_TOO_SMALL
	StatusUnalignedWorkspace   Status = C.BOBCAT_ERR_UNALIGNED_WORKSPACE
	StatusUnsupportedISA       Status = C.BOBCAT_ERR_UNSUPPORTED_ISA
	StatusExperimentalOptInReq Status = C.BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED
	StatusUnsupportedProfile   Status = C.BOBCAT_ERR_UNSUPPORTED_PROFILE
	StatusOverlap              Status = C.BOBCAT_ERR_OVERLAP
	StatusOverflow             Status = C.BOBCAT_ERR_OVERFLOW
	StatusBadState             Status = C.BOBCAT_ERR_BAD_STATE
	StatusDuplicate            Status = C.BOBCAT_ERR_DUPLICATE
	StatusNeedMore             Status = C.BOBCAT_ERR_NEED_MORE
	StatusCalibration          Status = C.BOBCAT_ERR_CALIBRATION
	StatusInternal             Status = C.BOBCAT_ERR_INTERNAL
	StatusABIMismatch          Status = C.BOBCAT_ERR_ABI_MISMATCH
	StatusBudgetExhausted      Status = C.BOBCAT_ERR_BUDGET_EXHAUSTED
)

// StatusError wraps a non-zero bobcat_status_t error code.
type StatusError struct {
	Code Status
}

func (e StatusError) Error() string {
	return fmt.Sprintf("bobcat: %s (%d)", StatusString(e.Code), e.Code)
}

// Is supports errors.Is matching against sentinel StatusError values.
func (e StatusError) Is(target error) bool {
	other, ok := target.(StatusError)
	return ok && e.Code == other.Code
}

// Sentinel errors for idiomatic errors.Is checks.
var (
	ErrRejectedUnverified   = StatusError{Code: StatusRejectedUnverified}
	ErrUncorrectable        = StatusError{Code: StatusUncorrectable}
	ErrInvalidArg           = StatusError{Code: StatusInvalidArg}
	ErrBufferTooSmall       = StatusError{Code: StatusBufferTooSmall}
	ErrWorkspaceTooSmall    = StatusError{Code: StatusWorkspaceTooSmall}
	ErrUnalignedWorkspace   = StatusError{Code: StatusUnalignedWorkspace}
	ErrUnsupportedISA       = StatusError{Code: StatusUnsupportedISA}
	ErrExperimentalOptInReq = StatusError{Code: StatusExperimentalOptInReq}
	ErrUnsupportedProfile   = StatusError{Code: StatusUnsupportedProfile}
	ErrOverlap              = StatusError{Code: StatusOverlap}
	ErrOverflow             = StatusError{Code: StatusOverflow}
	ErrBadState             = StatusError{Code: StatusBadState}
	ErrDuplicate            = StatusError{Code: StatusDuplicate}
	ErrNeedMore             = StatusError{Code: StatusNeedMore}
	ErrCalibration          = StatusError{Code: StatusCalibration}
	ErrInternal             = StatusError{Code: StatusInternal}
	ErrABIMismatch          = StatusError{Code: StatusABIMismatch}
	ErrBudgetExhausted      = StatusError{Code: StatusBudgetExhausted}
)

var preboxedNegStatusErrors = func() [128]error {
	var tbl [128]error
	for i := 1; i < len(tbl); i++ {
		tbl[i] = StatusError{Code: Status(-i)}
	}
	return tbl
}()

func checkStatus(st C.bobcat_status_t) error {
	if st == C.BOBCAT_OK {
		return nil
	}
	code := int(st)
	if code < 0 && -code < len(preboxedNegStatusErrors) {
		return preboxedNegStatusErrors[-code]
	}
	return StatusError{Code: Status(st)}
}

// ISA identifies a runtime SIMD dispatch selector.
type ISA uint32

const (
	ISAAuto        ISA = C.BOBCAT_ISA_AUTO
	ISAScalar      ISA = C.BOBCAT_ISA_SCALAR
	ISASSSE3       ISA = C.BOBCAT_ISA_SSSE3
	ISAAVX2        ISA = C.BOBCAT_ISA_AVX2
	ISAAVX2GFNI    ISA = C.BOBCAT_ISA_AVX2_GFNI
	ISAAVX512      ISA = C.BOBCAT_ISA_AVX512
	ISAAVX512GFNI  ISA = C.BOBCAT_ISA_AVX512_GFNI
	ISANEON        ISA = C.BOBCAT_ISA_NEON
	ISAWASMSIMD128 ISA = C.BOBCAT_ISA_WASM_SIMD128
)

// Effort selects a BOBCAT_2.0 soft/hard search effort tier.
type Effort uint32

const (
	EffortUltraFast Effort = C.BOBCAT_EFFORT_ULTRA_FAST
	EffortFast      Effort = C.BOBCAT_EFFORT_FAST
	EffortBalanced  Effort = C.BOBCAT_EFFORT_BALANCED
	EffortDeep      Effort = C.BOBCAT_EFFORT_DEEP
)

func toCKey16(k [Sip40KeyBytes]byte) C.bobcat_go_key16_t {
	var ck C.bobcat_go_key16_t
	for i := 0; i < Sip40KeyBytes; i++ {
		ck.b[i] = C.uint8_t(k[i])
	}
	return ck
}

var (
	dummyByte  [1]byte
	dummyInt8  [1]int8
	dummyInt16 [1]int16
)

func byteSliceForCgo(b []byte) []byte {
	if len(b) == 0 {
		return dummyByte[:]
	}
	return b
}

func int8SliceForCgo(b []int8) []int8 {
	if len(b) == 0 {
		return dummyInt8[:]
	}
	return b
}

func int16SliceForCgo(b []int16) []int16 {
	if len(b) == 0 {
		return dummyInt16[:]
	}
	return b
}

// VersionString returns the compiled BOBCAT_2.0 semantic version string ("2.0.0").
func VersionString() string {
	return C.GoString(C.bobcat_version_string())
}

// ABIVersion returns the compiled BOBCAT_ABI_VERSION constant (0x00020000).
func ABIVersion() uint32 {
	return uint32(C.bobcat_abi_version())
}

// DetectedISA returns the highest SIMD ISA supported by the host CPU in libbobcat.
func DetectedISA() ISA {
	return ISA(C.bobcat_detected_isa())
}

// ISAName returns the static name of a bobcat_isa_t selector.
func ISAName(isa ISA) string {
	return C.GoString(C.bobcat_isa_name(C.bobcat_isa_t(isa)))
}

// StatusString returns the static name of a bobcat_status_t code.
func StatusString(code Status) string {
	return C.GoString(C.bobcat_status_string(C.bobcat_status_t(code)))
}

// WorkspaceAlignment returns the required caller scratch alignment in bytes (64).
func WorkspaceAlignment() int {
	return int(C.bobcat_workspace_alignment())
}

// PackedBytes returns ceil(bits / 8) for LSB-first bit buffers.
func PackedBytes(bits uint32) int {
	return int((uint64(bits) + 7) >> 3)
}

// ParamsValid reports whether (nBits, kBits) is a legal BOBCAT_2.0 code shape.
func ParamsValid(nBits, kBits uint32) bool {
	return bool(C.bobcat_params_valid(C.uint32_t(nBits), C.uint32_t(kBits)))
}

// ScratchBytes returns the required byte count for the selected parameters.
func ScratchBytes(nBits, kBits uint32, effort Effort, flags uint32) (int, error) {
	req := C.bobcat_scratch_bytes(
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		C.bobcat_effort_t(effort),
		C.uint32_t(flags),
	)
	if req == 0 {
		return 0, ErrInvalidArg
	}
	return int(req), nil
}

type scratchState struct {
	mu     sync.Mutex
	ptr    unsafe.Pointer
	bytes  C.size_t
	closed bool
}

func (s *scratchState) freeLocked() {
	if s.ptr != nil {
		C.bobcat_go_fec_free_aligned(s.ptr)
		s.ptr = nil
		s.bytes = 0
	}
	s.closed = true
}

// Scratch holds reusable 64-byte-aligned C memory for zero-allocation steady-state decode calls.
// Give each active goroutine its own *Scratch and call Close() when finished.
type Scratch struct {
	state *scratchState
}

// NewScratch allocates a 64-byte-aligned scratch buffer of at least bytes (> 0).
func NewScratch(bytes int) (*Scratch, error) {
	if bytes <= 0 {
		return nil, ErrInvalidArg
	}
	align := WorkspaceAlignment()
	if align < WorkspaceAlignConst {
		align = WorkspaceAlignConst
	}
	ptr := C.bobcat_go_fec_alloc_aligned(C.size_t(align), C.size_t(bytes))
	if ptr == nil {
		return nil, ErrInternal
	}
	st := &scratchState{
		ptr:   ptr,
		bytes: C.size_t(bytes),
	}
	runtime.SetFinalizer(st, func(s *scratchState) {
		s.mu.Lock()
		s.freeLocked()
		s.mu.Unlock()
	})
	return &Scratch{state: st}, nil
}

// NewScratchForParams allocates a Scratch sized for (nBits, kBits, effort, flags).
func NewScratchForParams(nBits, kBits uint32, effort Effort, flags uint32) (*Scratch, error) {
	req, err := ScratchBytes(nBits, kBits, effort, flags)
	if err != nil {
		return nil, err
	}
	return NewScratch(req)
}

// NewScratchL1 allocates the 32 KiB (32,768 B) L1 scratch tier.
func NewScratchL1() (*Scratch, error) {
	return NewScratch(32768)
}

// NewScratchL2 allocates the 512 KiB (524,288 B) universal L2 scratch tier.
func NewScratchL2() (*Scratch, error) {
	return NewScratch(524288)
}

// Ensure grows the scratch buffer if minBytes > s.Len() (zero-allocation no-op when large enough).
func (s *Scratch) Ensure(minBytes int) error {
	if s == nil || s.state == nil {
		return ErrBadState
	}
	if minBytes <= 0 {
		return ErrInvalidArg
	}
	st := s.state
	st.mu.Lock()
	defer st.mu.Unlock()
	if st.closed {
		return ErrBadState
	}
	if int(st.bytes) >= minBytes {
		return nil
	}
	align := WorkspaceAlignment()
	if align < WorkspaceAlignConst {
		align = WorkspaceAlignConst
	}
	newPtr := C.bobcat_go_fec_alloc_aligned(C.size_t(align), C.size_t(minBytes))
	if newPtr == nil {
		return ErrInternal
	}
	C.bobcat_go_fec_free_aligned(st.ptr)
	st.ptr = newPtr
	st.bytes = C.size_t(minBytes)
	return nil
}

// Len returns the current scratch capacity in bytes.
func (s *Scratch) Len() int {
	if s == nil || s.state == nil {
		return 0
	}
	st := s.state
	st.mu.Lock()
	defer st.mu.Unlock()
	if st.closed {
		return 0
	}
	return int(st.bytes)
}

// Close deterministically releases the underlying 64-byte-aligned C buffer.
func (s *Scratch) Close() error {
	if s == nil || s.state == nil {
		return nil
	}
	st := s.state
	st.mu.Lock()
	st.freeLocked()
	st.mu.Unlock()
	runtime.SetFinalizer(st, nil)
	return nil
}

// Sip40Params configures zero-allocation pure-C Sip40 candidate authentication during DecodeSoft / DecodeHard.
type Sip40Params struct {
	NBits     uint32
	FrameID   uint32
	MacKey    [Sip40KeyBytes]byte
	WhitenKey [Sip40KeyBytes]byte
}

// VerifyFunc authenticates a candidate message slice (packed LSB-first, trailing unused bits zeroed).
// The caller receives its own Go copy and can keep it after the callback.
// Return true to accept the original candidate. The decoder holds the Scratch
// lock during verification, so the callback must not use that same Scratch.
type VerifyFunc func(candidate []byte, kBits uint32) bool

//export bobcatGoFecVerifyTrampoline
func bobcatGoFecVerifyTrampoline(handle C.uintptr_t, candPtr *C.uint8_t, candBytes C.size_t, kBits C.uint32_t) C.int {
	fn := cgo.Handle(handle).Value().(VerifyFunc)
	var cand []byte
	if int(candBytes) > 0 && candPtr != nil {
		cand = C.GoBytes(unsafe.Pointer(candPtr), C.int(candBytes))
	}
	if fn(cand, uint32(kBits)) {
		return 1
	}
	return 0
}

// DecodeOpts configures DecodeSoft, DecodeSoftQ8 and DecodeHard. Pass nil or NewDecodeOpts() for defaults.
type DecodeOpts struct {
	Effort         Effort
	Flags          uint32
	MaxVerifyCalls uint32
	ISA            ISA
	Sip40          *Sip40Params
	Verify         VerifyFunc
	KnownMask      []byte
	KnownBits      []byte
}

// NewDecodeOpts returns recommended defaults (EffortDeep progressive max_effort, MaxVerifyCalls=64, ISAAuto).
func NewDecodeOpts() DecodeOpts {
	return DecodeOpts{
		Effort:         EffortDeep,
		Flags:          0,
		MaxVerifyCalls: DefaultVerifyCalls,
		ISA:            ISAAuto,
	}
}

// FecDiag reports decode execution diagnostics (bobcat_diag_t).
type FecDiag struct {
	VerifyCalls       uint32
	Subblocks         uint32
	SubblocksVerified uint32
	EffortUsed        Effort
	ISAUsed           ISA
	FlagsOut          uint32
}

// Verified reports whether the output passed external authentication (or k == n identity).
func (d FecDiag) Verified() bool { return (d.FlagsOut & DiagFlagVerified) != 0 }

// UnverifiedBest reports whether an unauthenticated estimate was returned under FlagAllowUnverified.
func (d FecDiag) UnverifiedBest() bool { return (d.FlagsOut & DiagFlagUnverifiedBest) != 0 }

// LowRAM32K reports whether decoding ran inside the 32 KiB L1 scratch tier.
func (d FecDiag) LowRAM32K() bool { return (d.FlagsOut & DiagFlagLowRAM32K) != 0 }

// BudgetHit reports whether candidate search stopped because MaxVerifyCalls was exhausted.
func (d FecDiag) BudgetHit() bool { return (d.FlagsOut & DiagFlagBudgetHit) != 0 }

func diagFromC(raw C.bobcat_diag_t) FecDiag {
	return FecDiag{
		VerifyCalls:       uint32(raw.verify_calls),
		Subblocks:         uint32(raw.subblocks),
		SubblocksVerified: uint32(raw.subblocks_verified),
		EffortUsed:        Effort(raw.effort_used),
		ISAUsed:           ISA(raw.isa_used),
		FlagsOut:          uint32(raw.flags_out),
	}
}

// WireFingerprint identifies the selected code for this geometry, or zero if unavailable.
func WireFingerprint(nBits, kBits uint32) uint64 {
	return uint64(C.bobcat_wire_fingerprint(C.uint32_t(nBits), C.uint32_t(kBits)))
}

// Wire identifies the code family selected by the frame dimensions.
type Wire uint32

const (
	WireInvalid    Wire = C.BOBCAT_WIRE_INVALID
	WireIdentity   Wire = C.BOBCAT_WIRE_IDENTITY
	WireRepetition Wire = C.BOBCAT_WIRE_REPETITION
	WireSPC        Wire = C.BOBCAT_WIRE_SPC
	WireFWHT       Wire = C.BOBCAT_WIRE_FWHT
	WireAlgebraic  Wire = C.BOBCAT_WIRE_ALGEBRAIC
	WireTrellis    Wire = C.BOBCAT_WIRE_TRELLIS
	WireRates      Wire = C.BOBCAT_WIRE_RATES
	WireHigh       Wire = C.BOBCAT_WIRE_HIGH
)

// PlanInfo reports the portable wire fingerprint and local storage sizes in bytes.
type PlanInfo struct {
	WireFingerprint                                                 uint64
	NBits, KBits                                                    uint32
	WireID                                                          Wire
	EngineID                                                        uint32
	PlanBytes, ScratchBytes, ScratchBytesLowRAM, ScratchBytesGreedy uint32
}

// Info returns metadata for an initialized plan.
func (p *Plan) Info() (PlanInfo, error) {
	if p == nil || len(p.storage) == 0 {
		return PlanInfo{}, ErrBadState
	}
	var info C.bobcat_plan_info_t
	if err := checkStatus(C.bobcat_plan_info(unsafe.Pointer(&p.storage[0]), &info)); err != nil {
		return PlanInfo{}, err
	}
	return PlanInfo{
		WireFingerprint: uint64(info.wire_fingerprint_u64),
		NBits:           uint32(info.n_bits), KBits: uint32(info.k_bits),
		WireID: Wire(info.wire_id), EngineID: uint32(info.engine_id),
		PlanBytes: uint32(info.plan_bytes), ScratchBytes: uint32(info.scratch_bytes),
		ScratchBytesLowRAM: uint32(info.scratch_bytes_low_ram), ScratchBytesGreedy: uint32(info.scratch_bytes_greedy),
	}, nil
}

// Plan holds immutable, aligned Bit-FEC state. Use independent scratch per call.
type Plan struct {
	n, k    uint32
	storage []byte
}

func NewPlan(n, k uint32) (*Plan, error) {
	size := C.bobcat_plan_bytes(C.uint32_t(n), C.uint32_t(k))
	if size == 0 {
		return nil, ErrInvalidArg
	}
	buf := make([]byte, int(size)+WorkspaceAlignment()-1)
	off := -uintptr(unsafe.Pointer(&buf[0])) & uintptr(WorkspaceAlignment()-1)
	p := &Plan{n, k, buf[off:]}
	if err := checkStatus(C.bobcat_fec_plan_init(C.uint32_t(n), C.uint32_t(k), unsafe.Pointer(&p.storage[0]), size)); err != nil {
		return nil, err
	}
	return p, nil
}

func (p *Plan) Encode(msg, codeword []byte) error {
	if p == nil || len(p.storage) == 0 {
		return ErrBadState
	}
	if len(msg) < PackedBytes(p.k) || len(codeword) < PackedBytes(p.n) {
		return ErrBufferTooSmall
	}
	return checkStatus(C.bobcat_encode_with_plan(unsafe.Pointer(&p.storage[0]),
		(*C.uint8_t)(unsafe.Pointer(&msg[0])), (*C.uint8_t)(unsafe.Pointer(&codeword[0]))))
}

func (p *Plan) DecodeSoft(llr []int8, opts *DecodeOpts, scratch *Scratch, out []byte) (FecDiag, error) {
	if p == nil || len(p.storage) == 0 {
		return FecDiag{}, ErrBadState
	}
	return decodeSoft(unsafe.Pointer(&p.storage[0]), p.n, p.k, llr, opts, scratch, out)
}

// DecodeSoftQ8 decodes one signed Q8 sample per wire bit using the cached plan.
func (p *Plan) DecodeSoftQ8(llr []int16, opts *DecodeOpts, scratch *Scratch, out []byte) (FecDiag, error) {
	if p == nil || len(p.storage) == 0 {
		return FecDiag{}, ErrBadState
	}
	return decodeSoft(unsafe.Pointer(&p.storage[0]), p.n, p.k, llr, opts, scratch, out)
}

// Encode encodes kBits LSB-first message bits into nBits LSB-first codeword bits (zero heap allocations).
func Encode(nBits, kBits uint32, msg, codeword []byte) error {
	if !ParamsValid(nBits, kBits) {
		return ErrInvalidArg
	}
	if len(msg) < PackedBytes(kBits) || len(codeword) < PackedBytes(nBits) {
		return ErrBufferTooSmall
	}
	msgBuf := byteSliceForCgo(msg)
	cwBuf := byteSliceForCgo(codeword)
	st := C.bobcat_encode(
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		(*C.uint8_t)(unsafe.Pointer(&msgBuf[0])),
		(*C.uint8_t)(unsafe.Pointer(&cwBuf[0])),
	)
	runtime.KeepAlive(msg)
	runtime.KeepAlive(codeword)
	return checkStatus(st)
}

func resolveOpts(nBits, kBits uint32, opts *DecodeOpts) (
	eff Effort, flags, maxCalls uint32, isa ISA,
	verifyMode C.int, sipN, sipFID uint32, macKey, whtKey C.bobcat_go_key16_t,
	hasKnown C.int, kmBuf, kbBuf []byte, err error,
) {
	if opts == nil {
		return EffortDeep, 0, DefaultVerifyCalls, ISAAuto,
			0, 0, 0, macKey, whtKey, 0, dummyByte[:], dummyByte[:], nil
	}
	if opts.Sip40 != nil && opts.Verify != nil {
		err = ErrInvalidArg
		return
	}
	eff = opts.Effort
	flags = opts.Flags
	maxCalls = opts.MaxVerifyCalls
	isa = opts.ISA
	if opts.Sip40 != nil {
		if opts.Sip40.NBits != nBits {
			err = ErrInvalidArg
			return
		}
		verifyMode = 1
		sipN = opts.Sip40.NBits
		sipFID = opts.Sip40.FrameID
		macKey = toCKey16(opts.Sip40.MacKey)
		whtKey = toCKey16(opts.Sip40.WhitenKey)
	} else if opts.Verify != nil {
		verifyMode = 2
	}
	hasM := opts.KnownMask != nil
	hasB := opts.KnownBits != nil
	if hasM != hasB {
		err = ErrInvalidArg
		return
	}
	if hasM {
		kb := PackedBytes(kBits)
		if len(opts.KnownMask) < kb || len(opts.KnownBits) < kb {
			err = ErrBufferTooSmall
			return
		}
		hasKnown = 1
		kmBuf = byteSliceForCgo(opts.KnownMask)
		kbBuf = byteSliceForCgo(opts.KnownBits)
	} else {
		kmBuf = dummyByte[:]
		kbBuf = dummyByte[:]
	}
	return
}

// DecodeSoft decodes nBits signed Q4 (int8) LLRs into kBits LSB-first message bits.
// On any error or rejection, msgOut is never modified.
func DecodeSoft(nBits, kBits uint32, llrQ4 []int8, opts *DecodeOpts, scratch *Scratch, msgOut []byte) (FecDiag, error) {
	return decodeSoft(nil, nBits, kBits, llrQ4, opts, scratch, msgOut)
}

// DecodeSoftQ8 decodes signed int16 samples scaled by 16 relative to DecodeSoft.
func DecodeSoftQ8(nBits, kBits uint32, llrQ8 []int16, opts *DecodeOpts, scratch *Scratch, msgOut []byte) (FecDiag, error) {
	return decodeSoft(nil, nBits, kBits, llrQ8, opts, scratch, msgOut)
}

func decodeSoft[T int8 | int16](plan unsafe.Pointer, nBits, kBits uint32, samples []T, opts *DecodeOpts, scratch *Scratch, msgOut []byte) (FecDiag, error) {
	if scratch == nil || scratch.state == nil {
		return FecDiag{}, ErrBadState
	}
	if !ParamsValid(nBits, kBits) {
		return FecDiag{}, ErrInvalidArg
	}
	if len(samples) < int(nBits) || len(msgOut) < PackedBytes(kBits) {
		return FecDiag{}, ErrBufferTooSmall
	}
	eff, flags, maxCalls, isa, verifyMode, sipN, sipFID, macKey, whtKey, hasKnown, kmBuf, kbBuf, err := resolveOpts(nBits, kBits, opts)
	if err != nil {
		return FecDiag{}, err
	}

	var handle cgo.Handle
	if verifyMode == 2 {
		handle = cgo.NewHandle(opts.Verify)
		defer handle.Delete()
	}

	st := scratch.state
	st.mu.Lock()
	defer st.mu.Unlock()
	if st.closed {
		return FecDiag{}, ErrBadState
	}

	outBuf := byteSliceForCgo(msgOut)
	res := C.bobcat_go_fec_decode_soft(
		plan,
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		unsafe.Pointer(&samples[0]), C.size_t(unsafe.Sizeof(samples[0])),
		C.uint32_t(eff),
		C.uint32_t(flags),
		C.uint32_t(maxCalls),
		C.uint32_t(isa),
		verifyMode,
		C.uint32_t(sipN),
		C.uint32_t(sipFID),
		macKey,
		whtKey,
		C.uintptr_t(handle),
		hasKnown,
		(*C.uint8_t)(unsafe.Pointer(&kmBuf[0])),
		(*C.uint8_t)(unsafe.Pointer(&kbBuf[0])),
		st.ptr,
		st.bytes,
		(*C.uint8_t)(unsafe.Pointer(&outBuf[0])),
	)
	runtime.KeepAlive(samples)
	runtime.KeepAlive(msgOut)
	runtime.KeepAlive(opts)
	runtime.KeepAlive(st)
	diag := diagFromC(res.diag)
	if err := checkStatus(res.status); err != nil {
		return diag, err
	}
	return diag, nil
}

// DecodeHard decodes nBits LSB-first hard-decision codeword bits into kBits message bits.
func DecodeHard(nBits, kBits uint32, codeword []byte, opts *DecodeOpts, scratch *Scratch, msgOut []byte) (FecDiag, error) {
	if scratch == nil || scratch.state == nil {
		return FecDiag{}, ErrBadState
	}
	if !ParamsValid(nBits, kBits) {
		return FecDiag{}, ErrInvalidArg
	}
	if len(codeword) < PackedBytes(nBits) || len(msgOut) < PackedBytes(kBits) {
		return FecDiag{}, ErrBufferTooSmall
	}
	eff, flags, maxCalls, isa, verifyMode, sipN, sipFID, macKey, whtKey, hasKnown, kmBuf, kbBuf, err := resolveOpts(nBits, kBits, opts)
	if err != nil {
		return FecDiag{}, err
	}

	var handle cgo.Handle
	if verifyMode == 2 {
		handle = cgo.NewHandle(opts.Verify)
		defer handle.Delete()
	}

	st := scratch.state
	st.mu.Lock()
	defer st.mu.Unlock()
	if st.closed {
		return FecDiag{}, ErrBadState
	}

	cwBuf := byteSliceForCgo(codeword)
	outBuf := byteSliceForCgo(msgOut)
	res := C.bobcat_go_fec_decode_hard(
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		(*C.uint8_t)(unsafe.Pointer(&cwBuf[0])),
		C.uint32_t(eff),
		C.uint32_t(flags),
		C.uint32_t(maxCalls),
		C.uint32_t(isa),
		verifyMode,
		C.uint32_t(sipN),
		C.uint32_t(sipFID),
		macKey,
		whtKey,
		C.uintptr_t(handle),
		hasKnown,
		(*C.uint8_t)(unsafe.Pointer(&kmBuf[0])),
		(*C.uint8_t)(unsafe.Pointer(&kbBuf[0])),
		st.ptr,
		st.bytes,
		(*C.uint8_t)(unsafe.Pointer(&outBuf[0])),
	)
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(msgOut)
	runtime.KeepAlive(opts)
	runtime.KeepAlive(st)
	diag := diagFromC(res.diag)
	if err := checkStatus(res.status); err != nil {
		return diag, err
	}
	return diag, nil
}

// BoxplusQ4 computes the scalar Q4 check-node box-plus a [+] b.
func BoxplusQ4(a, b int8) int8 {
	return int8(C.bobcat_boxplus_q4_i8(C.int8_t(a), C.int8_t(b)))
}

// BoxplusQ4Array computes vectorized SIMD Q4 box-plus over len(a) elements.
func BoxplusQ4Array(a, b, out []int8) error {
	n := len(a)
	if len(b) < n || len(out) < n {
		return ErrBufferTooSmall
	}
	if n == 0 {
		return nil
	}
	aBuf := int8SliceForCgo(a)
	bBuf := int8SliceForCgo(b)
	oBuf := int8SliceForCgo(out)
	st := C.bobcat_boxplus_q4_array(
		(*C.int8_t)(unsafe.Pointer(&aBuf[0])),
		(*C.int8_t)(unsafe.Pointer(&bBuf[0])),
		C.size_t(n),
		(*C.int8_t)(unsafe.Pointer(&oBuf[0])),
	)
	runtime.KeepAlive(a)
	runtime.KeepAlive(b)
	runtime.KeepAlive(out)
	return checkStatus(st)
}

// CombineXorQ4 combines direct target Q4 LLRs with XOR-relay Q4 LLRs and a decoded partner codeword.
func CombineXorQ4(nBits uint32, rxTarget, rxXor []int8, partnerCodeword []byte, out []int8) error {
	if nBits == 0 || nBits > MaxNBits {
		return ErrInvalidArg
	}
	n := int(nBits)
	if len(rxTarget) < n || len(rxXor) < n || len(partnerCodeword) < PackedBytes(nBits) || len(out) < n {
		return ErrBufferTooSmall
	}
	tBuf := int8SliceForCgo(rxTarget)
	xBuf := int8SliceForCgo(rxXor)
	pBuf := byteSliceForCgo(partnerCodeword)
	oBuf := int8SliceForCgo(out)
	st := C.bobcat_combine_xor_q4(
		C.uint32_t(nBits),
		(*C.int8_t)(unsafe.Pointer(&tBuf[0])),
		(*C.int8_t)(unsafe.Pointer(&xBuf[0])),
		(*C.uint8_t)(unsafe.Pointer(&pBuf[0])),
		(*C.int8_t)(unsafe.Pointer(&oBuf[0])),
	)
	runtime.KeepAlive(rxTarget)
	runtime.KeepAlive(rxXor)
	runtime.KeepAlive(partnerCodeword)
	runtime.KeepAlive(out)
	return checkStatus(st)
}

// GlareFilterQ4 applies impulse blanking and Huber soft limiting to int16 Q3 samples (satMask may be nil).
func GlareFilterQ4(rawSamplesQ3 []int16, satMask []byte, out []int8) error {
	n := len(rawSamplesQ3)
	if len(out) < n {
		return ErrBufferTooSmall
	}
	var satPtr *C.uint8_t
	var satBuf []byte
	if satMask != nil {
		if len(satMask) < ((n + 7) >> 3) {
			return ErrBufferTooSmall
		}
		satBuf = byteSliceForCgo(satMask)
		satPtr = (*C.uint8_t)(unsafe.Pointer(&satBuf[0]))
	}
	if n == 0 {
		return nil
	}
	rBuf := int16SliceForCgo(rawSamplesQ3)
	oBuf := int8SliceForCgo(out)
	st := C.bobcat_glare_filter_q4(
		(*C.int16_t)(unsafe.Pointer(&rBuf[0])),
		satPtr,
		C.size_t(n),
		(*C.int8_t)(unsafe.Pointer(&oBuf[0])),
	)
	runtime.KeepAlive(rawSamplesQ3)
	runtime.KeepAlive(satMask)
	runtime.KeepAlive(out)
	return checkStatus(st)
}

// GlareFilterQuads224Q4 applies the spatial 2x2-quad Bayesian optical/glare filter over
// 4 <= validSymbols <= 224 (multiple of 4) Q3 int16 samples with optional LSB-first packed satLSB bits.
func GlareFilterQuads224Q4(rawQ3 []int16, satLSB []byte, validSymbols uint32, out []int8) error {
	if validSymbols < 4 || validSymbols > 224 || (validSymbols&3) != 0 {
		return ErrInvalidArg
	}
	n := int(validSymbols)
	if len(rawQ3) < n || len(out) < n {
		return ErrBufferTooSmall
	}
	var satPtr *C.uint8_t
	var satBuf []byte
	if satLSB != nil {
		if len(satLSB) < ((n + 7) >> 3) {
			return ErrBufferTooSmall
		}
		satBuf = byteSliceForCgo(satLSB)
		satPtr = (*C.uint8_t)(unsafe.Pointer(&satBuf[0]))
	}
	rBuf := int16SliceForCgo(rawQ3)
	oBuf := int8SliceForCgo(out)
	st := C.bobcat_glare_filter_quads224_q4(
		(*C.int16_t)(unsafe.Pointer(&rBuf[0])),
		satPtr,
		C.uint32_t(validSymbols),
		(*C.int8_t)(unsafe.Pointer(&oBuf[0])),
	)
	runtime.KeepAlive(rawQ3)
	runtime.KeepAlive(satLSB)
	runtime.KeepAlive(out)
	return checkStatus(st)
}

// Sip40Seal whitens (kBits - 40) payload bits and appends a 40-bit keyed SipHash-2-4 tag.
func Sip40Seal(nBits, kBits, frameID uint32, macKey, whitenKey [Sip40KeyBytes]byte, payload, framedOut []byte) error {
	if !ParamsValid(nBits, kBits) || kBits < Sip40TagBits {
		return ErrInvalidArg
	}
	pBytes := PackedBytes(kBits - Sip40TagBits)
	kBytes := PackedBytes(kBits)
	if len(payload) < pBytes || len(framedOut) < kBytes {
		return ErrBufferTooSmall
	}
	var payPtr *C.uint8_t
	payBuf := byteSliceForCgo(payload)
	if pBytes > 0 {
		payPtr = (*C.uint8_t)(unsafe.Pointer(&payBuf[0]))
	}
	outBuf := byteSliceForCgo(framedOut)
	st := C.bobcat_go_fec_sip40_seal(
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		C.uint32_t(frameID),
		toCKey16(macKey),
		toCKey16(whitenKey),
		payPtr,
		(*C.uint8_t)(unsafe.Pointer(&outBuf[0])),
	)
	runtime.KeepAlive(payload)
	runtime.KeepAlive(framedOut)
	return checkStatus(st)
}

// Sip40Open verifies the 40-bit SipHash-2-4 tag in constant time and unwhitens (kBits - 40) payload bits.
func Sip40Open(nBits, kBits, frameID uint32, macKey, whitenKey [Sip40KeyBytes]byte, framed, payloadOut []byte) error {
	if !ParamsValid(nBits, kBits) || kBits < Sip40TagBits {
		return ErrInvalidArg
	}
	pBytes := PackedBytes(kBits - Sip40TagBits)
	kBytes := PackedBytes(kBits)
	if len(framed) < kBytes || len(payloadOut) < pBytes {
		return ErrBufferTooSmall
	}
	frBuf := byteSliceForCgo(framed)
	var outPtr *C.uint8_t
	outBuf := byteSliceForCgo(payloadOut)
	if pBytes > 0 {
		outPtr = (*C.uint8_t)(unsafe.Pointer(&outBuf[0]))
	}
	st := C.bobcat_go_fec_sip40_open(
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		C.uint32_t(frameID),
		toCKey16(macKey),
		toCKey16(whitenKey),
		(*C.uint8_t)(unsafe.Pointer(&frBuf[0])),
		outPtr,
	)
	runtime.KeepAlive(framed)
	runtime.KeepAlive(payloadOut)
	return checkStatus(st)
}

// Sip40Verify checks the 40-bit SipHash-2-4 tag in constant time without writing payload bytes.
func Sip40Verify(nBits, kBits, frameID uint32, macKey, whitenKey [Sip40KeyBytes]byte, framed []byte) bool {
	if !ParamsValid(nBits, kBits) || kBits < Sip40TagBits || len(framed) < PackedBytes(kBits) {
		return false
	}
	frBuf := byteSliceForCgo(framed)
	st := C.bobcat_go_fec_sip40_open(
		C.uint32_t(nBits),
		C.uint32_t(kBits),
		C.uint32_t(frameID),
		toCKey16(macKey),
		toCKey16(whitenKey),
		(*C.uint8_t)(unsafe.Pointer(&frBuf[0])),
		nil,
	)
	runtime.KeepAlive(framed)
	return st == C.BOBCAT_OK
}
