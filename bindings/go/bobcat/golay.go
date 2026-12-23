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

// Short block profile, search algorithm, and flag constants.
const (
	ShortM17       uint32 = C.BOBCAT_SHORT_M17
	ShortPocsag31  uint32 = C.BOBCAT_SHORT_POCSAG31
	ShortPocsag32  uint32 = C.BOBCAT_SHORT_POCSAG32
	ShortBt15      uint32 = C.BOBCAT_SHORT_BT15
	ShortBtHec     uint32 = C.BOBCAT_SHORT_BT_HEC
	ShortTc63      uint32 = C.BOBCAT_SHORT_TC63
	ShortP25Nid    uint32 = C.BOBCAT_SHORT_P25_NID
	ShortDmrQr16   uint32 = C.BOBCAT_SHORT_DMR_QR16
	ShortQrFormat  uint32 = C.BOBCAT_SHORT_QR_FORMAT
	ShortQrVersion uint32 = C.BOBCAT_SHORT_QR_VERSION

	ShortML    uint32 = C.BOBCAT_SHORT_ML
	ShortChase uint32 = C.BOBCAT_SHORT_CHASE

	ShortFlagPolarityInvariant  uint32 = C.BOBCAT_SHORT_FLAG_POLARITY_INVARIANT
	ShortFlagAntipodalHalfSpace uint32 = C.BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE
	ShortFlagTC63IgnoreFiller   uint32 = C.BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER
	TC63IgnoreFiller            uint32 = C.BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER

	Golay24CosetBalanced uint64 = C.BOBCAT_GOLAY24_COSET_BALANCED
)

// GolayShortParams mirrors bobcat_golay_short_params_t (32 B).
type GolayShortParams struct {
	Profile   uint32
	Algorithm uint32
	UAP       uint32
	Flags     uint32
	Copies    uint32
	CosetMask uint64
}

func (p GolayShortParams) toC() C.bobcat_golay_short_params_t {
	var raw C.bobcat_golay_short_params_t
	raw.profile = C.uint32_t(p.Profile)
	raw.algorithm = C.uint32_t(p.Algorithm)
	raw.uap = C.uint32_t(p.UAP)
	raw.flags = C.uint32_t(p.Flags)
	raw.copies = C.uint32_t(p.Copies)
	raw.coset_mask = C.uint64_t(p.CosetMask)
	return raw
}

func golayShortGeometry(p GolayShortParams) (dataBytes, obsBytes, obsBits int, err error) {
	copies := p.Copies
	if copies == 0 {
		copies = 1
	}
	switch p.Profile {
	case ShortM17:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 2, 3, 24, nil
	case ShortPocsag31:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 3, 4, 31, nil
	case ShortPocsag32:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 3, 4, 32, nil
	case ShortBt15:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 2, 2, 15, nil
	case ShortBtHec:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 2, 7, 54, nil
	case ShortTc63:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 7, 8, 64, nil
	case ShortP25Nid:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 2, 8, 64, nil
	case ShortDmrQr16:
		if copies != 1 {
			return 0, 0, 0, ErrInvalidArg
		}
		return 1, 2, 16, nil
	case ShortQrFormat:
		if copies != 1 && copies != 2 {
			return 0, 0, 0, ErrInvalidArg
		}
		bits := 15 * int(copies)
		return 1, (bits + 7) / 8, bits, nil
	case ShortQrVersion:
		if copies != 1 && copies != 2 {
			return 0, 0, 0, ErrInvalidArg
		}
		bits := 18 * int(copies)
		return 1, (bits + 7) / 8, bits, nil
	default:
		return 0, 0, 0, ErrUnsupportedProfile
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

// GolayShortEncode encodes a short-block or QR header message (MSB-first packed bytes) into codeword.
func (c *Context) GolayShortEncode(
	p GolayShortParams,
	data []byte,
	ws *Workspace,
	codeword []byte,
) error {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	reqData, reqCW, _, gErr := golayShortGeometry(p)
	if gErr != nil {
		return gErr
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
	if err := wst.prepareUseLocked(); err != nil {
		return err
	}

	inBuf, inBytes := byteSliceForCgo(data)
	outBuf, outBytes := byteSliceForCgo(codeword)
	err := checkStatus(C.bobcat_go_golay_short_encode(
		cst.raw, p.toC(), unsafe.Pointer(&inBuf[0]), inBytes, wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// GolayShortDecode performs hard-decision algebraic short-block decoding (returns HardResult).
func (c *Context) GolayShortDecode(
	p GolayShortParams,
	received []byte,
	ws *Workspace,
	data []byte,
) (HardResult, error) {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return HardResult{}, ErrBadState
	}
	reqData, reqCW, _, gErr := golayShortGeometry(p)
	if gErr != nil {
		return HardResult{}, gErr
	}
	if len(received) != reqCW {
		return HardResult{}, ErrInvalidArg
	}
	if len(data) < reqData {
		return HardResult{}, ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return HardResult{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.prepareUseLocked(); err != nil {
		return HardResult{}, err
	}

	inBuf, inBytes := byteSliceForCgo(received)
	outBuf, outBytes := byteSliceForCgo(data)
	res := C.bobcat_go_golay_short_decode(
		cst.raw, p.toC(), unsafe.Pointer(&inBuf[0]), inBytes, wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
	)
	runtime.KeepAlive(received)
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := wst.recordHardStatusLocked(res.status); err != nil {
		return HardResult{}, err
	}
	return hardResultFromC(res.result), nil
}

// GolayShortDecodeSoft performs verified soft-decision short-block / QR header decoding.
func (c *Context) GolayShortDecodeSoft(
	p GolayShortParams,
	rx Rx,
	ws *Workspace,
	data []byte,
) (SoftResult, error) {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return SoftResult{}, ErrBadState
	}
	if rx.OmitPolicy {
		return SoftResult{}, ErrInvalidArg
	}
	reqData, _, reqBits, gErr := golayShortGeometry(p)
	if gErr != nil {
		return SoftResult{}, gErr
	}
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		return SoftResult{}, err
	}
	if int(dataCount) != reqBits {
		return SoftResult{}, ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		return SoftResult{}, err
	}
	if len(data) < reqData {
		return SoftResult{}, ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return SoftResult{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.prepareUseLocked(); err != nil {
		return SoftResult{}, err
	}

	outBuf, outBytes := byteSliceForCgo(data)
	res := C.bobcat_go_golay_short_decode_soft(
		cst.raw, p.toC(), rx.Policy.toC(),
		unsafe.Pointer(&dataBuf[0]), dataCount, dataWidth,
		unsafe.Pointer(&refBuf[0]), refCount, refWidth,
		wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := wst.recordSoftStatusLocked(res.status); err != nil {
		return SoftResult{}, err
	}
	return softResultFromC(res.result), nil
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
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ShortBatchResult{}, ErrBadState
	}
	if rx.OmitPolicy {
		return ShortBatchResult{}, ErrInvalidArg
	}
	if looks < 1 || looks > maxShortBatchLooks {
		return ShortBatchResult{}, ErrInvalidArg
	}
	reqData, _, reqBits, gErr := golayShortGeometry(p)
	if gErr != nil {
		return ShortBatchResult{}, gErr
	}
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		return ShortBatchResult{}, err
	}
	if uint64(dataCount) != uint64(looks)*uint64(reqBits) {
		return ShortBatchResult{}, ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		return ShortBatchResult{}, err
	}
	if len(data) < reqData {
		return ShortBatchResult{}, ErrBufferTooSmall
	}
	if lookReports != nil && len(lookReports) < looks {
		return ShortBatchResult{}, ErrBufferTooSmall
	}
	if lookReports != nil && len(lookReports) != looks {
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
	if err := wst.prepareUseLocked(); err != nil {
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

	outBuf, outBytes := byteSliceForCgo(data)
	res := C.bobcat_go_short_decode_batch(
		cst.raw, p.toC(), rx.Policy.toC(),
		unsafe.Pointer(&dataBuf[0]), dataCount, dataWidth,
		unsafe.Pointer(&refBuf[0]), refCount, refWidth,
		C.size_t(looks),
		wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
		cLooksPtr, cLooksCnt,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := wst.recordSoftStatusLocked(res.status); err != nil {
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
