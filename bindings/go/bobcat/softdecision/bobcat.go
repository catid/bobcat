// Package softdecision provides safe, idiomatic, zero-hot-allocation Go bindings for
// catid/bobcat's companion classical standards library (BOBCAT_SOFT_DECISION_1.0, all 67 C99 exports).
package softdecision

//go:generate bash ../../build_native.sh

/*
#cgo CFLAGS: -std=c99 -I${SRCDIR}/../../../../include -DBOBCAT_STATIC=1
#cgo LDFLAGS: ${SRCDIR}/../../native/libbobcat_soft_decision.a ${SRCDIR}/../../native/libbobcat.a
#include "bridge.h"
*/
import "C"

import (
	"fmt"
	"math"
	"runtime"
	"sync"
	"unsafe"
)

// ABI and protocol constants matching include/bobcat/bobcat.h.
const (
	VersionMajor         uint32 = C.BOBCAT_SD_VERSION_MAJOR
	VersionMinor         uint32 = C.BOBCAT_SD_VERSION_MINOR
	VersionPatch         uint32 = C.BOBCAT_SD_VERSION_PATCH
	ABIVersionConst      uint32 = C.BOBCAT_SD_ABI_VERSION
	WorkspaceAlignConst  int    = C.BOBCAT_WORKSPACE_ALIGN
	MaxWords             int    = C.BOBCAT_MAX_WORDS
	MaxCandidates        int    = C.BOBCAT_MAX_CANDIDATES
	MaxObservations      int    = C.BOBCAT_MAX_OBSERVATIONS
	LogZero              int64  = math.MinInt64
	NoIndex              uint32 = math.MaxUint32
	FlagExperimentalADSB uint32 = C.BOBCAT_EXPERIMENTAL_ADSB
)

// Status represents a BOBCAT_SOFT_DECISION_1.0 status code.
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

// ISA identifies a runtime SIMD dispatch selector (8 concrete ISAs + Auto).
type ISA uint32

const (
	ISAAuto       ISA = C.BOBCAT_ISA_AUTO
	ISAScalar     ISA = C.BOBCAT_ISA_SCALAR
	ISASSSE3      ISA = C.BOBCAT_ISA_SSSE3
	ISAAVX2       ISA = C.BOBCAT_ISA_AVX2
	ISAAVX2GFNI   ISA = C.BOBCAT_ISA_AVX2_GFNI
	ISAAVX512     ISA = C.BOBCAT_ISA_AVX512
	ISAAVX512GFNI ISA = C.BOBCAT_ISA_AVX512_GFNI
	ISANEON        ISA = C.BOBCAT_ISA_NEON
	ISAWASMSIMD128 ISA = C.BOBCAT_ISA_WASM_SIMD128
)

// Codec identifies a BOBCAT_SOFT_DECISION_1.0 codec family.
type Codec uint32

const (
	CodecRs1b        Codec = C.BOBCAT_CODEC_RS1B
	CodecGolayShort  Codec = C.BOBCAT_CODEC_GOLAY_SHORT
	CodecViterbiWava Codec = C.BOBCAT_CODEC_VITERBI_WAVA
	CodecMlse        Codec = C.BOBCAT_CODEC_MLSE
	CodecOsd         Codec = C.BOBCAT_CODEC_OSD
	CodecLdpcHf      Codec = C.BOBCAT_CODEC_LDPC_HF
	CodecVaraHf      Codec = C.BOBCAT_CODEC_VARA_HF
	CodecAdsb        Codec = C.BOBCAT_CODEC_ADSB
	CodecBle         Codec = C.BOBCAT_CODEC_BLE
	CodecRfid        Codec = C.BOBCAT_CODEC_RFID
	CodecTpc         Codec = C.BOBCAT_CODEC_TPC
	CodecQrModel2    Codec = C.BOBCAT_CODEC_QR_MODEL2
)

// Verification check bitmasks.
const (
	CheckSyndrome uint32 = C.BOBCAT_CHECK_SYNDROME
	CheckCRC      uint32 = C.BOBCAT_CHECK_CRC
	CheckParity   uint32 = C.BOBCAT_CHECK_PARITY
	CheckSync     uint32 = C.BOBCAT_CHECK_SYNC
	CheckSyntax   uint32 = C.BOBCAT_CHECK_SYNTAX
	CheckTrack    uint32 = C.BOBCAT_CHECK_TRACK
	CheckSession  uint32 = C.BOBCAT_CHECK_SESSION
	CheckReencode uint32 = C.BOBCAT_CHECK_REENCODE
)

// Verification result flag bitmasks.
const (
	VerifyFlagH0              uint32 = C.BOBCAT_V_H0
	VerifyFlagNPPass          uint32 = C.BOBCAT_V_NP_PASS
	VerifyFlagForneyPass      uint32 = C.BOBCAT_V_FORNEY_PASS
	VerifyFlagChecksPass      uint32 = C.BOBCAT_V_CHECKS_PASS
	VerifyFlagTailBound       uint32 = C.BOBCAT_V_TAIL_BOUND
	VerifyFlagComplete        uint32 = C.BOBCAT_V_COMPLETE
	VerifyFlagCalibrated      uint32 = C.BOBCAT_V_CALIBRATED
	VerifyFlagTie             uint32 = C.BOBCAT_V_TIE
	VerifyFlagClamped         uint32 = C.BOBCAT_V_CLAMPED
	VerifyFlagFolded          uint32 = C.BOBCAT_V_FOLDED
	VerifyFlagExperimental    uint32 = C.BOBCAT_V_EXPERIMENTAL
	VerifyFlagErasure         uint32 = C.BOBCAT_V_ERASURE
	VerifyFlagPolarityFlipped uint32 = C.BOBCAT_V_POLARITY_FLIPPED
)

// Verification noise models and tail-bound modes.
const (
	ModelSign      uint32 = C.BOBCAT_MODEL_SIGN
	ModelReference uint32 = C.BOBCAT_MODEL_REFERENCE
	TailAnalytic   uint32 = C.BOBCAT_TAIL_ANALYTIC
	TailCell       uint32 = C.BOBCAT_TAIL_CELL
)

// ResultKind describes how a decoder confirmed its output.
type ResultKind uint32

const (
	KindOriginalValid     ResultKind = C.BOBCAT_ORIGINAL_VALID
	KindAlgebraicCorrect  ResultKind = C.BOBCAT_ALGEBRAIC_CORRECTED
	KindSoftMLConfirmed   ResultKind = C.BOBCAT_SOFT_ML_CONFIRMED
	KindSoftListConfirmed ResultKind = C.BOBCAT_SOFT_LIST_CONFIRMED
	KindErasureRecovered  ResultKind = C.BOBCAT_ERASURE_RECOVERED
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

func checkedSizeToInt(n C.size_t) (int, error) {
	if uint64(n) > uint64(math.MaxInt) {
		return 0, ErrOverflow
	}
	return int(n), nil
}

var (
	dummyCgoByte   [1]byte
	dummyCgoInt8   [1]int8
	dummyCgoInt16  [1]int16
	dummyCgoUint32 [1]uint32
)

// Slice helpers return a non-empty view so callers pass &buf[0] directly inside
// the C.bobcat_go_... argument list, preserving Go's cgo slice-index pointer-check
// scoping under GOEXPERIMENT=cgocheck2 while guarding ILP32 byte-length multiplication.
func byteSliceForCgo(b []byte) ([]byte, C.size_t) {
	if len(b) == 0 {
		return dummyCgoByte[:], 0
	}
	return b, C.size_t(len(b))
}

func int16SliceForCgo(s []int16) ([]byte, C.size_t, error) {
	if len(s) == 0 {
		return dummyCgoByte[:], 0, nil
	}
	if len(s) > math.MaxInt/2 {
		return nil, 0, ErrOverflow
	}
	nBytes := len(s) * 2
	return unsafe.Slice((*byte)(unsafe.Pointer(&s[0])), nBytes), C.size_t(nBytes), nil
}

func int8SliceForCgo(s []int8) ([]byte, C.size_t) {
	if len(s) == 0 {
		return dummyCgoByte[:], 0
	}
	nBytes := len(s)
	return unsafe.Slice((*byte)(unsafe.Pointer(&s[0])), nBytes), C.size_t(nBytes)
}

func int16TypedForCgo(s []int16) ([]int16, C.size_t, error) {
	if len(s) == 0 {
		return dummyCgoInt16[:], 0, nil
	}
	if len(s) > math.MaxInt/2 {
		return nil, 0, ErrOverflow
	}
	return s, C.size_t(len(s) * 2), nil
}

func int8TypedForCgo(s []int8) ([]int8, C.size_t) {
	if len(s) == 0 {
		return dummyCgoInt8[:], 0
	}
	return s, C.size_t(len(s))
}

func uint32TypedForCgo(s []uint32) ([]uint32, C.size_t, error) {
	if len(s) == 0 {
		return dummyCgoUint32[:], 0, nil
	}
	if len(s) > math.MaxInt/4 {
		return nil, 0, ErrOverflow
	}
	return s, C.size_t(len(s) * 4), nil
}

func packedBitBytes(bits uint32) int {
	return int((uint64(bits) + 7) / 8)
}

// VersionString returns the compiled companion library semantic version string ("1.0.0").
func VersionString() string {
	return C.GoString(C.bobcat_sd_version_string())
}

// ABIVersion returns the compiled BOBCAT_SD_ABI_VERSION constant (0x00010000).
func ABIVersion() uint32 {
	return uint32(C.bobcat_sd_abi_version())
}

// StatusString returns the static name of a bobcat_status_t code.
func StatusString(code Status) string {
	return C.GoString(C.bobcat_sd_status_string(C.bobcat_status_t(code)))
}

// ISAName returns the static name of a bobcat_isa_t selector.
func ISAName(isa ISA) string {
	return C.GoString(C.bobcat_sd_isa_name(C.bobcat_isa_t(isa)))
}

// DetectedISA returns the highest SIMD ISA supported by the host CPU in libbobcat_soft_decision.
func DetectedISA() ISA {
	return ISA(C.bobcat_sd_detected_isa())
}

// WorkspaceAlignment returns the required caller workspace alignment in bytes (64).
func WorkspaceAlignment() int {
	return int(C.bobcat_sd_workspace_alignment())
}

// LLR holds signed soft log-likelihood ratios log2(P(0)/P(1)).
// Use LLRInt8 for Q3 (width 8) or LLRInt16 for Q8 (width 16).
// An empty zero LLR represents an omitted optional observation table.
type LLR struct {
	Int8  []int8
	Int16 []int16
}

// LLRInt8 constructs an 8-bit Q3 LLR view.
func LLRInt8(samples []int8) LLR { return LLR{Int8: samples} }

// LLRInt16 constructs a 16-bit Q8 LLR view.
func LLRInt16(samples []int16) LLR { return LLR{Int16: samples} }

// Len returns the number of soft LLR samples (or -1 if both Int8 and Int16 are set).
func (l LLR) Len() int {
	if len(l.Int8) > 0 && len(l.Int16) > 0 {
		return -1
	}
	if len(l.Int8) > 0 {
		return len(l.Int8)
	}
	return len(l.Int16)
}

var llrInt16MaxLen = math.MaxInt / 2

func (l LLR) sliceForCgo() (buf []byte, count C.size_t, width C.uint32_t, err error) {
	if len(l.Int8) > 0 && len(l.Int16) > 0 {
		return nil, 0, 0, ErrInvalidArg
	}
	if len(l.Int8) > 0 {
		n := len(l.Int8)
		return unsafe.Slice((*byte)(unsafe.Pointer(&l.Int8[0])), n), C.size_t(n), 8, nil
	}
	if len(l.Int16) > 0 {
		n := len(l.Int16)
		if n > llrInt16MaxLen {
			return nil, 0, 0, ErrOverflow
		}
		return unsafe.Slice((*byte)(unsafe.Pointer(&l.Int16[0])), n*2), C.size_t(n), 16, nil
	}
	return dummyCgoByte[:], 0, 0, nil
}

func (l LLR) keepAlive() {
	runtime.KeepAlive(l.Int8)
	runtime.KeepAlive(l.Int16)
}

// ChannelModel mirrors bobcat_channel_model_t (sigma^2 in Q20) for matched-filter quantization.
type ChannelModel struct {
	Sigma2Q20 uint32
}

// NewChannelModel returns the canonical 0 dB channel model (sigma^2 = 0.5 = 524,288 in Q20).
func NewChannelModel() ChannelModel {
	return ChannelModel{Sigma2Q20: 524288}
}

func (m ChannelModel) toC() C.bobcat_channel_model_t {
	var raw C.bobcat_channel_model_t
	raw.sigma2_q20 = C.uint32_t(m.Sigma2Q20)
	return raw
}

// VerifyPolicy mirrors bobcat_verify_policy_t (40 B). Start with NewVerifyPolicy().
type VerifyPolicy struct {
	Model          uint32
	TailMode       uint32
	LLRScaleQ16    uint32
	EsN0Q20        uint32
	FaBits         uint32
	OddsBits       uint32
	Looks          uint32
	RequiredChecks uint32
	CalibrationID  uint32
	LogH0H1Q16     int32
}

// NewVerifyPolicy initializes a VerifyPolicy matching bobcat_verify_policy_init defaults.
func NewVerifyPolicy() VerifyPolicy {
	var raw C.bobcat_verify_policy_t
	_ = C.bobcat_verify_policy_init(&raw)
	return VerifyPolicy{
		Model:          uint32(raw.model),
		TailMode:       uint32(raw.tail_mode),
		LLRScaleQ16:    uint32(raw.llr_scale_q16),
		EsN0Q20:        uint32(raw.es_n0_q20),
		FaBits:         uint32(raw.fa_bits),
		OddsBits:       uint32(raw.odds_bits),
		Looks:          uint32(raw.looks),
		RequiredChecks: uint32(raw.required_checks),
		CalibrationID:  uint32(raw.calibration_id),
		LogH0H1Q16:     int32(raw.log_h0_h1_q16),
	}
}

func (p VerifyPolicy) toC() C.bobcat_verify_policy_t {
	var raw C.bobcat_verify_policy_t
	raw.model = C.uint32_t(p.Model)
	raw.tail_mode = C.uint32_t(p.TailMode)
	raw.llr_scale_q16 = C.uint32_t(p.LLRScaleQ16)
	raw.es_n0_q20 = C.uint32_t(p.EsN0Q20)
	raw.fa_bits = C.uint32_t(p.FaBits)
	raw.odds_bits = C.uint32_t(p.OddsBits)
	raw.looks = C.uint32_t(p.Looks)
	raw.required_checks = C.uint32_t(p.RequiredChecks)
	raw.calibration_id = C.uint32_t(p.CalibrationID)
	raw.log_h0_h1_q16 = C.int32_t(p.LogH0H1Q16)
	return raw
}

// Rx bundles a VerifyPolicy, soft channel data LLRs, and optional reference LLRs.
// Set OmitPolicy to true ONLY on VaraHfCombine to pass a NULL policy (inheriting VaraState's pinned policy).
// All other soft decode entry points return ErrInvalidArg when OmitPolicy is true.
type Rx struct {
	Policy     VerifyPolicy
	OmitPolicy bool
	Data       LLR
	Reference  LLR
}

// Evidence mirrors bobcat_evidence_t (24 B) for standalone posterior verification.
// Zero-valued OmittedHi defaults safely to LogZero (-inf omitted mass) unless
// ExplicitOmittedZero is true or WithOmittedHi(0) is called.
type Evidence struct {
	Flags               uint32
	OmittedHi           int64
	ReferenceLo         int64
	ExplicitOmittedZero bool
}

// NewEvidence constructs an Evidence value with OmittedHi initialized to LogZero.
func NewEvidence(flags uint32, referenceLo int64) Evidence {
	return Evidence{
		Flags:       flags,
		OmittedHi:   LogZero,
		ReferenceLo: referenceLo,
	}
}

// WithOmittedHi sets an explicit Q16 log-mass upper bound for omitted candidates
// (including 0 when omitted mass equals 2^0 = 1).
func (e Evidence) WithOmittedHi(omittedHi int64) Evidence {
	e.OmittedHi = omittedHi
	e.ExplicitOmittedZero = (omittedHi == 0)
	return e
}

func (e Evidence) toC() C.bobcat_evidence_t {
	var raw C.bobcat_evidence_t
	raw.flags = C.uint32_t(e.Flags)
	om := e.OmittedHi
	if om == 0 && !e.ExplicitOmittedZero {
		om = LogZero
	}
	raw.omitted_hi = C.int64_t(om)
	raw.reference_lo = C.int64_t(e.ReferenceLo)
	return raw
}

// Candidate mirrors bobcat_candidate_t (one canonical distinct candidate per entry).
type Candidate struct {
	LogMassLo    int64
	LogMassHi    int64
	Index        uint32
	Checked      uint32
	Failed       uint32
	ResidualRank uint32
}

func (c Candidate) toC() C.bobcat_candidate_t {
	var raw C.bobcat_candidate_t
	raw.log_mass_lo = C.int64_t(c.LogMassLo)
	raw.log_mass_hi = C.int64_t(c.LogMassHi)
	raw.index = C.uint32_t(c.Index)
	raw.checked = C.uint32_t(c.Checked)
	raw.failed = C.uint32_t(c.Failed)
	raw.residual_rank = C.uint32_t(c.ResidualRank)
	return raw
}

// VerifyResult mirrors bobcat_verify_result_t (32 B).
type VerifyResult struct {
	LogPostRatio   int64
	Accepted       bool
	CandidateCount uint32
	PfaBoundLog2   int32
	Flags          uint32
	Winner         uint32
	ResidualRank   uint32
}

func verifyResultFromC(raw C.bobcat_verify_result_t) VerifyResult {
	return VerifyResult{
		LogPostRatio:   int64(raw.log_post_ratio),
		Accepted:       raw.accepted != 0,
		CandidateCount: uint32(raw.candidate_count),
		PfaBoundLog2:   int32(raw.pfa_bound_log2),
		Flags:          uint32(raw.flags),
		Winner:         uint32(raw.winner),
		ResidualRank:   uint32(raw.residual_rank),
	}
}

// HardResult mirrors bobcat_hard_result_t (20 B; carries no soft posterior claim).
type HardResult struct {
	Status           Status
	Kind             ResultKind
	Corrected        uint32
	ErasedUsed       uint32
	FailingWordIndex uint32
}

func hardResultFromC(raw C.bobcat_hard_result_t) HardResult {
	return HardResult{
		Status:           Status(raw.status),
		Kind:             ResultKind(raw.kind),
		Corrected:        uint32(raw.corrected),
		ErasedUsed:       uint32(raw.erased_used),
		FailingWordIndex: uint32(raw.failing_word_index),
	}
}

// SoftResult mirrors bobcat_soft_result_t (64 B; verified soft-decision report).
type SoftResult struct {
	Verify       VerifyResult
	BestMetric   int64
	SecondMetric int64
	Kind         ResultKind
	Corrected    uint32
	Iterations   uint32
	Trials       uint32
}

// Result is an alias for SoftResult preserving ergonomics for soft-decision decode callers.
type Result = SoftResult

func softResultFromC(raw C.bobcat_soft_result_t) SoftResult {
	return SoftResult{
		Verify:       verifyResultFromC(raw.verify),
		BestMetric:   int64(raw.best_metric),
		SecondMetric: int64(raw.second_metric),
		Kind:         ResultKind(raw.kind),
		Corrected:    uint32(raw.corrected),
		Iterations:   uint32(raw.iterations),
		Trials:       uint32(raw.trials),
	}
}

// contextState is the single private pointer-backed owner of an initialized
// bobcat_context_t. Readers take RLock() across the entire cgo call while Close()
// takes Lock(), guaranteeing concurrent safety with zero TOCTOU UAF.
type contextState struct {
	mu     sync.RWMutex
	raw    *C.bobcat_context_t
	closed bool
}

func (st *contextState) close() {
	if st == nil {
		return
	}
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if st.closed {
		return
	}
	st.closed = true
	if st.raw != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.raw))
		st.raw = nil
	}
	runtime.SetFinalizer(st, nil)
}

func (st *contextState) ensureOpenRLocked() error {
	if st.closed || st.raw == nil {
		return ErrBadState
	}
	return nil
}

// Context holds an immutable initialized BOBCAT_SOFT_DECISION_1.0 dispatch context.
type Context struct {
	state *contextState
}

// NewContext initializes a Context for the requested ISA selector and flags.
func NewContext(requested ISA, flags uint32) (*Context, error) {
	mem := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), C.sizeof_bobcat_context_t)
	if mem == nil {
		return nil, ErrInternal
	}
	raw := (*C.bobcat_context_t)(mem)
	if err := checkStatus(C.bobcat_go_context_init(
		raw, C.bobcat_isa_t(requested), C.uint32_t(flags),
	)); err != nil {
		C.bobcat_go_free_aligned(mem)
		return nil, err
	}
	st := &contextState{raw: raw}
	runtime.SetFinalizer(st, (*contextState).close)
	return &Context{state: st}, nil
}

// Close releases the native context storage. Safe to call multiple times or concurrently.
func (c *Context) Close() {
	if c == nil || c.state == nil {
		return
	}
	c.state.close()
}

// ActiveISA returns the resolved runtime ISA for this context (0 if closed/nil).
func (c *Context) ActiveISA() ISA {
	if c == nil || c.state == nil {
		return 0
	}
	st := c.state
	st.mu.RLock()
	defer st.mu.RUnlock()
	defer runtime.KeepAlive(st)
	if st.closed || st.raw == nil {
		return 0
	}
	return ISA(st.raw.active_isa)
}

// RequestedISA returns the requested ISA selector for this context (0 if closed/nil).
func (c *Context) RequestedISA() ISA {
	if c == nil || c.state == nil {
		return 0
	}
	st := c.state
	st.mu.RLock()
	defer st.mu.RUnlock()
	defer runtime.KeepAlive(st)
	if st.closed || st.raw == nil {
		return 0
	}
	return ISA(st.raw.requested_isa)
}

// Flags returns the context option flags (0 if closed/nil).
func (c *Context) Flags() uint32 {
	if c == nil || c.state == nil {
		return 0
	}
	st := c.state
	st.mu.RLock()
	defer st.mu.RUnlock()
	defer runtime.KeepAlive(st)
	if st.closed || st.raw == nil {
		return 0
	}
	return uint32(st.raw.flags)
}

// workspaceState is the single private pointer-backed owner of a reusable
// 64-byte-aligned scratch arena plus C staging arrays for zero-Go-alloc batch/verify calls.
const (
	diagKindNone uint8 = 0
	diagKindSoft uint8 = 1
	diagKindHard uint8 = 2
)

type workspaceState struct {
	mu            sync.Mutex
	ptr           unsafe.Pointer
	bytes         C.size_t
	cands         *C.bobcat_candidate_t
	rxs           *C.bobcat_rx_t
	rxsCap        int
	reps          *C.bobcat_soft_result_t
	repsCap       int
	shortLooks    *C.bobcat_short_look_t
	shortLooksCap int
	diagKind      uint8
	closed        bool
}

func (st *workspaceState) close() {
	if st == nil {
		return
	}
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if st.closed {
		return
	}
	st.closed = true
	if st.cands != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.cands))
		st.cands = nil
	}
	if st.rxs != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.rxs))
		st.rxs = nil
		st.rxsCap = 0
	}
	if st.reps != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.reps))
		st.reps = nil
		st.repsCap = 0
	}
	if st.shortLooks != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.shortLooks))
		st.shortLooks = nil
		st.shortLooksCap = 0
	}
	if st.ptr != nil {
		C.bobcat_go_free_aligned(st.ptr)
		st.ptr = nil
	}
	st.bytes = 0
	runtime.SetFinalizer(st, nil)
}

func (st *workspaceState) ensureOpenLocked() error {
	if st.closed || st.ptr == nil {
		return ErrBadState
	}
	return nil
}

func (st *workspaceState) prepareUseLocked() error {
	if st.closed || st.ptr == nil {
		return ErrBadState
	}
	st.diagKind = diagKindNone
	if st.bytes >= 8 {
		*(*uint64)(st.ptr) = 0
	}
	return nil
}

func (st *workspaceState) recordSoftStatusLocked(code C.bobcat_status_t) error {
	if code == C.BOBCAT_ERR_REJECTED_UNVERIFIED || code == C.BOBCAT_ERR_UNCORRECTABLE {
		st.diagKind = diagKindSoft
	} else {
		st.diagKind = diagKindNone
	}
	return checkStatus(code)
}

func (st *workspaceState) recordHardStatusLocked(code C.bobcat_status_t) error {
	if code == C.BOBCAT_ERR_UNCORRECTABLE {
		st.diagKind = diagKindHard
	} else {
		st.diagKind = diagKindNone
	}
	return checkStatus(code)
}

func (w *Workspace) invalidateDiag() {
	if w == nil || w.state == nil {
		return
	}
	st := w.state
	st.mu.Lock()
	st.diagKind = diagKindNone
	if !st.closed && st.ptr != nil && st.bytes >= 8 {
		*(*uint64)(st.ptr) = 0
	}
	st.mu.Unlock()
	runtime.KeepAlive(st)
}

func (st *workspaceState) ensureCandsLocked() (*C.bobcat_candidate_t, error) {
	if st.cands != nil {
		return st.cands, nil
	}
	mem := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), C.BOBCAT_MAX_CANDIDATES*C.sizeof_bobcat_candidate_t)
	if mem == nil {
		return nil, ErrInternal
	}
	st.cands = (*C.bobcat_candidate_t)(mem)
	return st.cands, nil
}

func (st *workspaceState) ensureRxsLocked(count int) (*C.bobcat_rx_t, error) {
	if st.rxs != nil && st.rxsCap >= count {
		return st.rxs, nil
	}
	capWords := MaxWords
	if count > capWords {
		capWords = count
	}
	mem := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), C.size_t(capWords)*C.sizeof_bobcat_rx_t)
	if mem == nil {
		return nil, ErrInternal
	}
	if st.rxs != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.rxs))
	}
	st.rxs = (*C.bobcat_rx_t)(mem)
	st.rxsCap = capWords
	return st.rxs, nil
}

func (st *workspaceState) ensureRepsLocked(count int) (*C.bobcat_soft_result_t, error) {
	if st.reps != nil && st.repsCap >= count {
		return st.reps, nil
	}
	capWords := MaxWords
	if count > capWords {
		capWords = count
	}
	mem := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), C.size_t(capWords)*C.sizeof_bobcat_soft_result_t)
	if mem == nil {
		return nil, ErrInternal
	}
	if st.reps != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.reps))
	}
	st.reps = (*C.bobcat_soft_result_t)(mem)
	st.repsCap = capWords
	return st.reps, nil
}

func (st *workspaceState) ensureHardRepsLocked(count int) (*C.bobcat_hard_result_t, error) {
	// sizeof(bobcat_soft_result_t) == 64 >= sizeof(bobcat_hard_result_t) == 20 and align == 64 >= 4.
	softPtr, err := st.ensureRepsLocked(count)
	if err != nil {
		return nil, err
	}
	return (*C.bobcat_hard_result_t)(unsafe.Pointer(softPtr)), nil
}

const defaultShortLooksCap = 4096
const maxShortBatchLooks = 1048576

func nativeAllocCountForTest() uint64 {
	return uint64(C.bobcat_go_native_alloc_count())
}

func (st *workspaceState) reserveShortLooksLocked(count int) error {
	if count < 1 || count > maxShortBatchLooks {
		return ErrInvalidArg
	}
	if st.shortLooks != nil && st.shortLooksCap >= count {
		return nil
	}
	mem := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), C.size_t(count)*C.sizeof_bobcat_short_look_t)
	if mem == nil {
		return ErrInternal
	}
	if st.shortLooks != nil {
		C.bobcat_go_free_aligned(unsafe.Pointer(st.shortLooks))
	}
	st.shortLooks = (*C.bobcat_short_look_t)(mem)
	st.shortLooksCap = count
	return nil
}

// Workspace owns a reusable 64-byte-aligned scratch buffer for zero-allocation
// hot-path encoding, decoding, and verification.
type Workspace struct {
	state *workspaceState
}

// NewWorkspace allocates a 64-byte-aligned scratch workspace of capacity bytes.
func NewWorkspace(bytes int) (*Workspace, error) {
	if bytes < 0 {
		return nil, ErrInvalidArg
	}
	align := C.bobcat_sd_workspace_alignment()
	allocBytes := C.size_t(bytes)
	if allocBytes < align {
		allocBytes = align
	}
	ptr := C.bobcat_go_alloc_aligned(align, allocBytes)
	if ptr == nil {
		return nil, ErrInternal
	}
	rxsMem := C.bobcat_go_alloc_aligned(align, C.BOBCAT_MAX_WORDS*C.sizeof_bobcat_rx_t)
	if rxsMem == nil {
		C.bobcat_go_free_aligned(ptr)
		return nil, ErrInternal
	}
	repsMem := C.bobcat_go_alloc_aligned(align, C.BOBCAT_MAX_WORDS*C.sizeof_bobcat_soft_result_t)
	if repsMem == nil {
		C.bobcat_go_free_aligned(rxsMem)
		C.bobcat_go_free_aligned(ptr)
		return nil, ErrInternal
	}
	candsMem := C.bobcat_go_alloc_aligned(align, C.BOBCAT_MAX_CANDIDATES*C.sizeof_bobcat_candidate_t)
	if candsMem == nil {
		C.bobcat_go_free_aligned(repsMem)
		C.bobcat_go_free_aligned(rxsMem)
		C.bobcat_go_free_aligned(ptr)
		return nil, ErrInternal
	}
	looksMem := C.bobcat_go_alloc_aligned(align, C.size_t(defaultShortLooksCap)*C.sizeof_bobcat_short_look_t)
	if looksMem == nil {
		C.bobcat_go_free_aligned(candsMem)
		C.bobcat_go_free_aligned(repsMem)
		C.bobcat_go_free_aligned(rxsMem)
		C.bobcat_go_free_aligned(ptr)
		return nil, ErrInternal
	}
	st := &workspaceState{
		ptr:           ptr,
		bytes:         C.size_t(bytes),
		cands:         (*C.bobcat_candidate_t)(candsMem),
		rxs:           (*C.bobcat_rx_t)(rxsMem),
		rxsCap:        MaxWords,
		reps:          (*C.bobcat_soft_result_t)(repsMem),
		repsCap:       MaxWords,
		shortLooks:    (*C.bobcat_short_look_t)(looksMem),
		shortLooksCap: defaultShortLooksCap,
	}
	runtime.SetFinalizer(st, (*workspaceState).close)
	return &Workspace{state: st}, nil
}

// ReserveShortLooks pre-allocates C staging capacity for ShortDecodeBatch lookReports
// larger than the default 4,096-look arena so hot-path decode calls remain strictly zero-alloc.
func (w *Workspace) ReserveShortLooks(maxLooks int) error {
	if w == nil || w.state == nil {
		return ErrBadState
	}
	st := w.state
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if err := st.ensureOpenLocked(); err != nil {
		return err
	}
	return st.reserveShortLooksLocked(maxLooks)
}

// Close releases the native aligned workspace. Safe to call repeatedly or concurrently.
func (w *Workspace) Close() {
	if w == nil || w.state == nil {
		return
	}
	w.state.close()
}

// Len returns the usable capacity of the workspace in bytes (0 if closed/nil).
func (w *Workspace) Len() int {
	if w == nil || w.state == nil {
		return 0
	}
	st := w.state
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if st.closed || st.ptr == nil {
		return 0
	}
	return int(st.bytes)
}

// Ensure grows the 64-byte-aligned workspace to at least minBytes if needed.
func (w *Workspace) Ensure(minBytes int) error {
	if w == nil || w.state == nil {
		return ErrBadState
	}
	if minBytes < 0 {
		return ErrInvalidArg
	}
	st := w.state
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if err := st.ensureOpenLocked(); err != nil {
		return err
	}
	if C.size_t(minBytes) <= st.bytes {
		return nil
	}
	align := C.bobcat_sd_workspace_alignment()
	allocBytes := C.size_t(minBytes)
	if allocBytes < align {
		allocBytes = align
	}
	ptr := C.bobcat_go_alloc_aligned(align, allocBytes)
	if ptr == nil {
		return ErrInternal
	}
	C.bobcat_go_free_aligned(st.ptr)
	st.ptr = ptr
	st.bytes = C.size_t(minBytes)
	st.diagKind = diagKindNone
	return nil
}

// SoftDiag queries post-rejection soft-decoder diagnostics staged in this workspace.
// Returns ErrBadState if the last operation succeeded (BOBCAT_OK) or staged no soft rejection.
func (w *Workspace) SoftDiag() (SoftResult, error) {
	if w == nil || w.state == nil {
		return SoftResult{}, ErrBadState
	}
	st := w.state
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if err := st.ensureOpenLocked(); err != nil {
		return SoftResult{}, err
	}
	if st.diagKind != diagKindSoft {
		return SoftResult{}, ErrBadState
	}
	res := C.bobcat_go_workspace_soft_diag(st.ptr, st.bytes)
	if err := checkStatus(res.status); err != nil {
		return SoftResult{}, err
	}
	return softResultFromC(res.result), nil
}

// HardDiag copies post-failure hard-decoder diagnostic records staged in this workspace into dst,
// returning the total count of staged records (pass nil dst to query the staged count).
func (w *Workspace) HardDiag(dst []HardResult) (int, error) {
	if w == nil || w.state == nil {
		return 0, ErrBadState
	}
	st := w.state
	st.mu.Lock()
	defer st.mu.Unlock()
	defer runtime.KeepAlive(st)
	if err := st.ensureOpenLocked(); err != nil {
		return 0, err
	}
	if st.diagKind != diagKindHard {
		return 0, ErrBadState
	}
	var cPtr *C.bobcat_hard_result_t
	var capCnt C.size_t
	stageCap := len(dst)
	if stageCap > MaxWords {
		stageCap = MaxWords
	}
	if stageCap > 0 {
		p, err := st.ensureHardRepsLocked(stageCap)
		if err != nil {
			return 0, err
		}
		cPtr = p
		capCnt = C.size_t(stageCap)
	}
	res := C.bobcat_go_workspace_hard_diag(st.ptr, st.bytes, cPtr, capCnt)
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	total, err := checkedSizeToInt(res.bytes)
	if err != nil {
		return 0, err
	}
	if stageCap > 0 && cPtr != nil {
		nCopy := total
		if nCopy > stageCap {
			nCopy = stageCap
		}
		cSlice := unsafe.Slice(cPtr, nCopy)
		for i := 0; i < nCopy; i++ {
			dst[i] = hardResultFromC(cSlice[i])
		}
	}
	return total, nil
}

// QuantizeInt8 converts signed Q12 channel observations into 8-bit Q3 LLRs using ChannelModel.
func (c *Context) QuantizeInt8(channel ChannelModel, samplesQ12 []int16, dst []int8) error {
	if c == nil || c.state == nil {
		return ErrBadState
	}
	if len(samplesQ12) == 0 || len(samplesQ12) > MaxObservations {
		return ErrInvalidArg
	}
	if len(dst) < len(samplesQ12) {
		return ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	inBuf, inBytes, err := int16TypedForCgo(samplesQ12)
	if err != nil {
		return err
	}
	outBuf, outBytes := int8SliceForCgo(dst)
	err = checkStatus(C.bobcat_go_quantize(
		cst.raw, channel.toC(),
		(*C.int16_t)(unsafe.Pointer(&inBuf[0])), inBytes, 8,
		unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(samplesQ12)
	runtime.KeepAlive(dst)
	runtime.KeepAlive(cst)
	return err
}

// QuantizeInt16 converts signed Q12 channel observations into 16-bit Q8 LLRs using ChannelModel.
func (c *Context) QuantizeInt16(channel ChannelModel, samplesQ12 []int16, dst []int16) error {
	if c == nil || c.state == nil {
		return ErrBadState
	}
	if len(samplesQ12) == 0 || len(samplesQ12) > MaxObservations {
		return ErrInvalidArg
	}
	if len(dst) < len(samplesQ12) {
		return ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	inBuf, inBytes, err := int16TypedForCgo(samplesQ12)
	if err != nil {
		return err
	}
	outBuf, outBytes, err := int16SliceForCgo(dst)
	if err != nil {
		return err
	}
	err = checkStatus(C.bobcat_go_quantize(
		cst.raw, channel.toC(),
		(*C.int16_t)(unsafe.Pointer(&inBuf[0])), inBytes, 16,
		unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(samplesQ12)
	runtime.KeepAlive(dst)
	runtime.KeepAlive(cst)
	return err
}

// VerifyWorkspaceBytes returns the workspace size in bytes required for bobcat_verify.
func VerifyWorkspaceBytes(candidateCount int) (int, error) {
	if candidateCount < 0 {
		return 0, ErrInvalidArg
	}
	res := C.bobcat_go_verify_workspace_bytes(C.size_t(candidateCount))
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// Verify evaluates calibrated posterior acceptance over distinct candidates.
func (c *Context) Verify(
	policy VerifyPolicy,
	evidence Evidence,
	candidates []Candidate,
	ws *Workspace,
) (VerifyResult, error) {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return VerifyResult{}, ErrBadState
	}
	if len(candidates) == 0 || len(candidates) > MaxCandidates {
		return VerifyResult{}, ErrInvalidArg
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		ws.invalidateDiag()
		return VerifyResult{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.prepareUseLocked(); err != nil {
		return VerifyResult{}, err
	}

	cListPtr, err := wst.ensureCandsLocked()
	if err != nil {
		return VerifyResult{}, err
	}
	cListSlice := unsafe.Slice(cListPtr, MaxCandidates)
	for i := range candidates {
		cListSlice[i] = candidates[i].toC()
	}
	res := C.bobcat_go_verify(
		cst.raw, policy.toC(), evidence.toC(), cListPtr, C.size_t(len(candidates)),
		wst.ptr, wst.bytes,
	)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return VerifyResult{}, err
	}
	return verifyResultFromC(res.result), nil
}

// LlrAccumulate performs pure-integer saturating multi-frame LLR accumulation
// into accum ([-32767, +32767]) with optional glareErasureMask (nil/empty when unused).
func (c *Context) LlrAccumulate(
	accum []int16,
	frameLLR []int8,
	glareErasureMask []byte,
	confidenceWeight uint16,
) error {
	if c == nil || c.state == nil {
		return ErrBadState
	}
	n := len(accum)
	if n == 0 || n > MaxObservations || len(frameLLR) != n {
		return ErrInvalidArg
	}
	if len(glareErasureMask) != 0 && len(glareErasureMask) != n {
		return ErrInvalidArg
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	accBuf, _, err := int16TypedForCgo(accum)
	if err != nil {
		return err
	}
	frmBuf, _ := int8TypedForCgo(frameLLR)
	mskBuf, mskBytes := byteSliceForCgo(glareErasureMask)
	err = checkStatus(C.bobcat_go_llr_accumulate(
		cst.raw,
		(*C.int16_t)(unsafe.Pointer(&accBuf[0])),
		(*C.int8_t)(unsafe.Pointer(&frmBuf[0])),
		(*C.uint8_t)(unsafe.Pointer(&mskBuf[0])), mskBytes,
		C.size_t(n), C.uint16_t(confidenceWeight),
	))
	runtime.KeepAlive(accum)
	runtime.KeepAlive(frameLLR)
	runtime.KeepAlive(glareErasureMask)
	runtime.KeepAlive(cst)
	return err
}

// LlrFinalizeInt8 performs pure-integer Q15 dynamic-range scaling from int16
// accumulator samples into symmetric int8 [-127, +127].
func (c *Context) LlrFinalizeInt8(accum []int16, outLLR []int8) error {
	if c == nil || c.state == nil {
		return ErrBadState
	}
	n := len(accum)
	if n == 0 || n > MaxObservations || len(outLLR) != n {
		return ErrInvalidArg
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	accBuf, _, err := int16TypedForCgo(accum)
	if err != nil {
		return err
	}
	outBuf, _ := int8TypedForCgo(outLLR)
	err = checkStatus(C.bobcat_go_llr_finalize_i8(
		cst.raw,
		(*C.int16_t)(unsafe.Pointer(&accBuf[0])),
		(*C.int8_t)(unsafe.Pointer(&outBuf[0])),
		C.size_t(n),
	))
	runtime.KeepAlive(accum)
	runtime.KeepAlive(outLLR)
	runtime.KeepAlive(cst)
	return err
}
