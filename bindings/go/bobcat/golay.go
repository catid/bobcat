package bobcat

/*
#include "bridge.h"
*/
import "C"

import (
	"math"
	"runtime"
	"unsafe"
)

// Short block profile and search algorithm constants.
const (
	ShortM17      uint32 = C.BOBCAT_SHORT_M17
	ShortPocsag31 uint32 = C.BOBCAT_SHORT_POCSAG31
	ShortPocsag32 uint32 = C.BOBCAT_SHORT_POCSAG32
	ShortBt15     uint32 = C.BOBCAT_SHORT_BT15
	ShortBtHec    uint32 = C.BOBCAT_SHORT_BT_HEC
	ShortTc63     uint32 = C.BOBCAT_SHORT_TC63
	ShortP25Nid   uint32 = C.BOBCAT_SHORT_P25_NID
	ShortDmrQr16   uint32 = C.BOBCAT_SHORT_DMR_QR16
	ShortQrFormat  uint32 = C.BOBCAT_SHORT_QR_FORMAT
	ShortQrVersion uint32 = C.BOBCAT_SHORT_QR_VERSION

	ShortML    uint32 = C.BOBCAT_SHORT_ML
	ShortChase uint32 = C.BOBCAT_SHORT_CHASE

	TC63IgnoreFiller uint32 = C.BOBCAT_TC63_IGNORE_FILLER

	ShortFlagPolarityInvariant  uint32 = C.BOBCAT_SHORT_FLAG_POLARITY_INVARIANT
	ShortFlagAntipodalHalfSpace uint32 = C.BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE

	Golay24CosetBalanced uint64 = C.BOBCAT_GOLAY24_COSET_BALANCED
)

// GolayShortParams mirrors bobcat_golay_short_params_t.
type GolayShortParams struct {
	Profile   uint32
	Algorithm uint32
	UAP       uint32
	Flags     uint32
	CosetMask uint64
}

func (p GolayShortParams) toC() C.bobcat_golay_short_params_t {
	var raw C.bobcat_golay_short_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_golay_short_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.profile = C.uint32_t(p.Profile)
	raw.algorithm = C.uint32_t(p.Algorithm)
	raw.uap = C.uint32_t(p.UAP)
	raw.flags = C.uint32_t(p.Flags)
	raw.coset_mask_lo = C.uint32_t(p.CosetMask)
	raw.coset_mask_hi = C.uint32_t(p.CosetMask >> 32)
	return raw
}

func golayShortGeometry(profile uint32) (dataBytes, obsBytes, obsBits int, ok bool) {
	switch profile {
	case ShortM17:
		return 2, 3, 24, true
	case ShortPocsag31:
		return 3, 4, 31, true
	case ShortPocsag32:
		return 3, 4, 32, true
	case ShortBt15:
		return 2, 2, 15, true
	case ShortBtHec:
		return 2, 7, 54, true
	case ShortTc63:
		return 7, 8, 64, true
	case ShortP25Nid:
		return 2, 8, 64, true
	case ShortDmrQr16:
		return 1, 2, 16, true
	case ShortQrFormat:
		return 1, 2, 15, true
	case ShortQrVersion:
		return 1, 3, 18, true
	default:
		return 0, 0, 0, false
	}
}

// GolayShortWorkspaceBytes returns the workspace size in bytes required for a short-block profile.
func GolayShortWorkspaceBytes(p GolayShortParams) (int, error) {
	res := C.bobcat_go_golay_short_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// GolayShortEncode encodes a short-block message (MSB-first packed bytes) into codeword.
func (c *Context) GolayShortEncode(
	p GolayShortParams,
	data []byte,
	ws *Workspace,
	codeword []byte,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	reqData, reqCW, _, ok := golayShortGeometry(p.Profile)
	if !ok {
		return ErrUnsupportedProfile
	}
	if len(data) != reqData {
		return ErrInvalidArg
	}
	if len(codeword) < reqCW {
		return ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return err
	}

	inPtr, inBytes := byteSliceRaw(data)
	outPtr, outBytes := byteSliceRaw(codeword)
	err := checkStatus(C.bobcat_go_golay_short_encode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// GolayShortDecode performs hard-decision algebraic short-block decoding.
func (c *Context) GolayShortDecode(
	p GolayShortParams,
	received []byte,
	ws *Workspace,
	data []byte,
) (Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
	}
	reqData, reqCW, _, ok := golayShortGeometry(p.Profile)
	if !ok {
		return Result{}, ErrUnsupportedProfile
	}
	if len(received) != reqCW {
		return Result{}, ErrInvalidArg
	}
	if len(data) < reqData {
		return Result{}, ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return Result{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return Result{}, err
	}

	inPtr, inBytes := byteSliceRaw(received)
	outPtr, outBytes := byteSliceRaw(data)
	res := C.bobcat_go_golay_short_decode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	)
	runtime.KeepAlive(received)
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return Result{}, err
	}
	return resultFromC(res.result), nil
}

// GolayShortDecodeSoft performs verified soft-decision short-block decoding (e.g. M17 Turyn ML).
func (c *Context) GolayShortDecodeSoft(
	p GolayShortParams,
	rx Rx,
	ws *Workspace,
	data []byte,
) (Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
	}
	reqData, _, reqBits, ok := golayShortGeometry(p.Profile)
	if !ok {
		return Result{}, ErrUnsupportedProfile
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || int(dataCount) != reqBits {
		return Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return Result{}, ErrInvalidArg
	}
	if len(data) < reqData {
		return Result{}, ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return Result{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return Result{}, err
	}

	outPtr, outBytes := byteSliceRaw(data)
	res := C.bobcat_go_golay_short_decode_soft(
		cst.raw, p.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		wst.ptr, wst.bytes, outPtr, outBytes,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return Result{}, err
	}
	return resultFromC(res.result), nil
}


// ShortLook mirrors bobcat_short_look_t per-hypothesis diagnostic summary.
type ShortLook struct {
	BestMetric      int64
	SecondMetric    int64
	Corrected       uint32
	PolarityFlipped uint8
}

// LLRMargin returns SecondMetric - BestMetric (clamped to MaxInt64 if SecondMetric == MaxInt64).
func (l ShortLook) LLRMargin() int64 {
	if l.SecondMetric == math.MaxInt64 {
		return math.MaxInt64
	}
	return l.SecondMetric - l.BestMetric
}

func shortLookFromC(raw C.bobcat_short_look_t) ShortLook {
	return ShortLook{
		BestMetric:      int64(raw.best_metric),
		SecondMetric:    int64(raw.second_metric),
		Corrected:       uint32(raw.corrected),
		PolarityFlipped: uint8(raw.polarity_flipped),
	}
}

// ShortBatchResult mirrors bobcat_short_batch_result_t.
type ShortBatchResult struct {
	Verify          VerifyResult
	BestMetric      int64
	SecondMetric    int64
	LLRMargin       int64
	HypothesisIndex uint32
	Kind            ResultKind
	Corrected       uint32
	EffectiveLooks  uint32
	PolarityFlipped uint8
}

// PosteriorQ returns the integer Q16 log2 posterior odds bound (Verify.LogPostRatio).
func (r ShortBatchResult) PosteriorQ() int64 {
	return r.Verify.LogPostRatio
}

func shortBatchResultFromC(raw C.bobcat_short_batch_result_t) ShortBatchResult {
	return ShortBatchResult{
		Verify:          verifyResultFromC(raw.verify),
		BestMetric:      int64(raw.best_metric),
		SecondMetric:    int64(raw.second_metric),
		LLRMargin:       int64(raw.llr_margin),
		HypothesisIndex: uint32(raw.hypothesis_index),
		Kind:            ResultKind(raw.kind),
		Corrected:       uint32(raw.corrected),
		EffectiveLooks:  uint32(raw.effective_looks),
		PolarityFlipped: uint8(raw.polarity_flipped),
	}
}

// ShortDecodeBatch performs SIMD-batched multi-hypothesis short-block soft decoding
// with Bonferroni bobcat_verify gating. Optional lookReports may be nil.
func (c *Context) ShortDecodeBatch(
	p GolayShortParams,
	rx Rx,
	looks int,
	ws *Workspace,
	data []byte,
	lookReports []ShortLook,
) (ShortBatchResult, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ShortBatchResult{}, ErrBadState
	}
	if looks < 1 || looks > maxShortBatchLooks {
		return ShortBatchResult{}, ErrInvalidArg
	}
	reqData, _, reqBits, ok := golayShortGeometry(p.Profile)
	if !ok {
		return ShortBatchResult{}, ErrUnsupportedProfile
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || uint64(dataCount) != uint64(looks)*uint64(reqBits) {
		return ShortBatchResult{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return ShortBatchResult{}, ErrInvalidArg
	}
	if len(data) < reqData {
		return ShortBatchResult{}, ErrBufferTooSmall
	}
	if lookReports != nil && len(lookReports) != looks {
		if len(lookReports) < looks {
			return ShortBatchResult{}, ErrBufferTooSmall
		}
		return ShortBatchResult{}, ErrInvalidArg
	}

	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return ShortBatchResult{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return ShortBatchResult{}, err
	}

	var cLooksPtr *C.bobcat_short_look_t
	var cLooksCnt C.size_t
	if lookReports != nil {
		if wst.shortLooks == nil || looks > wst.shortLooksCap {
			return ShortBatchResult{}, ErrWorkspaceTooSmall
		}
		cLooksPtr = wst.shortLooks
		cLooksCnt = C.size_t(looks)
	}

	outPtr, outBytes := byteSliceRaw(data)
	res := C.bobcat_go_short_decode_batch(
		cst.raw, p.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		C.size_t(looks),
		wst.ptr, wst.bytes, outPtr, outBytes,
		cLooksPtr, cLooksCnt,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return ShortBatchResult{}, err
	}
	if lookReports != nil && cLooksPtr != nil {
		cSlice := unsafe.Slice(cLooksPtr, looks)
		for i := 0; i < looks; i++ {
			lookReports[i] = shortLookFromC(cSlice[i])
		}
	}
	return shortBatchResultFromC(res.result), nil
}
