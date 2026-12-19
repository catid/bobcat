package bobcat

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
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
	ShortDmrQr16  uint32 = C.BOBCAT_SHORT_DMR_QR16

	ShortML    uint32 = C.BOBCAT_SHORT_ML
	ShortChase uint32 = C.BOBCAT_SHORT_CHASE

	TC63IgnoreFiller uint32 = C.BOBCAT_TC63_IGNORE_FILLER
)

// GolayShortParams mirrors bobcat_golay_short_params_t.
type GolayShortParams struct {
	Profile   uint32
	Algorithm uint32
	UAP       uint32
}

func (p GolayShortParams) toC() C.bobcat_golay_short_params_t {
	var raw C.bobcat_golay_short_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_golay_short_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.profile = C.uint32_t(p.Profile)
	raw.algorithm = C.uint32_t(p.Algorithm)
	raw.uap = C.uint32_t(p.UAP)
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
