package softdecision

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
	"unsafe"
)

// RS1B basis and soft-decode mode constants.
const (
	BasisPoly      uint32 = C.BOBCAT_BASIS_POLY
	BasisCCSDSDual uint32 = C.BOBCAT_BASIS_CCSDS_DUAL

	RsGmdChase    uint32 = C.BOBCAT_RS_GMD_CHASE
	RsBitErasures uint32 = C.BOBCAT_RS_BIT_ERASURES
	RsGrayChase2  uint32 = C.BOBCAT_RS_GRAY_CHASE2
)

// Rs1bParams mirrors bobcat_rs1b_params_t (28 B) for cyclic 1-byte Reed-Solomon codes.
type Rs1bParams struct {
	N          uint32
	K          uint32
	Polynomial uint32
	FCR        uint32
	Prim       uint32
	Basis      uint32
	SoftMode   uint32
}

func (p Rs1bParams) toC() C.bobcat_rs1b_params_t {
	var raw C.bobcat_rs1b_params_t
	raw.n = C.uint32_t(p.N)
	raw.k = C.uint32_t(p.K)
	raw.polynomial = C.uint32_t(p.Polynomial)
	raw.fcr = C.uint32_t(p.FCR)
	raw.prim = C.uint32_t(p.Prim)
	raw.basis = C.uint32_t(p.Basis)
	raw.soft_mode = C.uint32_t(p.SoftMode)
	return raw
}

// Rs1bWorkspaceBytes returns the required workspace size in bytes for RS1B batch operations.
func Rs1bWorkspaceBytes(p Rs1bParams, words int) (int, error) {
	if words < 1 || words > MaxWords {
		return 0, ErrInvalidArg
	}
	res := C.bobcat_go_rs1b_workspace_bytes(p.toC(), C.size_t(words))
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// Rs1bEncode systematically encodes `words` row-major messages (`words*p.K` bytes)
// into row-major codewords (`>= words*p.N` bytes).
func (c *Context) Rs1bEncode(
	p Rs1bParams,
	words int,
	messages []byte,
	ws *Workspace,
	codewords []byte,
) error {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if words < 1 || words > MaxWords || p.N == 0 || p.N > 255 || p.K == 0 || p.K >= p.N {
		return ErrInvalidArg
	}
	reqMsg := words * int(p.K)
	reqCW := words * int(p.N)
	if len(messages) != reqMsg {
		return ErrInvalidArg
	}
	if len(codewords) < reqCW {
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

	inBuf, inBytes := byteSliceForCgo(messages)
	outBuf, outBytes := byteSliceForCgo(codewords)
	err := checkStatus(C.bobcat_go_rs1b_encode(
		cst.raw, p.toC(), C.size_t(words),
		unsafe.Pointer(&inBuf[0]), inBytes, wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(messages)
	runtime.KeepAlive(codewords)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// Rs1bDecode performs hard-decision bounded-distance and erasure RS1B batch decoding.
// Accepts len(reports) >= words; on any error, `corrected` and `reports` remain unmodified.
func (c *Context) Rs1bDecode(
	p Rs1bParams,
	words int,
	received []byte,
	erased []byte,
	ws *Workspace,
	corrected []byte,
	reports []HardResult,
) error {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if words < 1 || words > MaxWords || p.N == 0 || p.N > 255 || p.K == 0 || p.K >= p.N {
		return ErrInvalidArg
	}
	reqCW := words * int(p.N)
	if len(received) != reqCW {
		return ErrInvalidArg
	}
	if len(erased) != 0 && len(erased) != reqCW {
		return ErrInvalidArg
	}
	if len(corrected) < reqCW || len(reports) < words {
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

	cRepsPtr, err := wst.ensureHardRepsLocked(words)
	if err != nil {
		return err
	}
	rxBuf, rxBytes := byteSliceForCgo(received)
	erBuf, erBytes := byteSliceForCgo(erased)
	outBuf, outBytes := byteSliceForCgo(corrected)

	err = wst.recordHardStatusLocked(C.bobcat_go_rs1b_decode(
		cst.raw, p.toC(), C.size_t(words),
		unsafe.Pointer(&rxBuf[0]), rxBytes, unsafe.Pointer(&erBuf[0]), erBytes,
		wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
		cRepsPtr, C.size_t(words),
	))
	runtime.KeepAlive(received)
	runtime.KeepAlive(erased)
	runtime.KeepAlive(corrected)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err != nil {
		return err
	}
	cRepsSlice := unsafe.Slice(cRepsPtr, words)
	for i := 0; i < words; i++ {
		reports[i] = hardResultFromC(cRepsSlice[i])
	}
	return nil
}

// Rs1bDecodeSoft performs verified soft-decision RS1B decoding (GmdChase, GrayChase2, or BitErasures).
// Accepts len(reports) >= words; on any error, `corrected` and `reports` remain unmodified.
func (c *Context) Rs1bDecodeSoft(
	p Rs1bParams,
	rx Rx,
	words int,
	erased []byte,
	ws *Workspace,
	corrected []byte,
	reports []SoftResult,
) error {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if rx.OmitPolicy {
		return ErrInvalidArg
	}
	if words < 1 || words > MaxWords || p.N == 0 || p.N > 255 || p.K == 0 || p.K >= p.N {
		return ErrInvalidArg
	}
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		return err
	}
	if dataCount == 0 {
		return ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		return err
	}
	reqCW := words * int(p.N)
	if int(dataCount) != reqCW*8 {
		return ErrInvalidArg
	}
	if len(corrected) < reqCW || len(reports) < words {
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

	cRxsPtr, err := wst.ensureRxsLocked(words)
	if err != nil {
		return err
	}
	cRepsPtr, err := wst.ensureRepsLocked(words)
	if err != nil {
		return err
	}
	erBuf, erBytes := byteSliceForCgo(erased)
	outBuf, outBytes := byteSliceForCgo(corrected)

	err = wst.recordSoftStatusLocked(C.bobcat_go_rs1b_decode_soft(
		cst.raw, p.toC(), rx.Policy.toC(),
		unsafe.Pointer(&dataBuf[0]), dataCount, dataWidth,
		unsafe.Pointer(&refBuf[0]), refCount, refWidth,
		C.size_t(words), unsafe.Pointer(&erBuf[0]), erBytes,
		wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
		cRxsPtr,
		cRepsPtr, C.size_t(words),
	))
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(erased)
	runtime.KeepAlive(corrected)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err != nil {
		return err
	}
	cRepsSlice := unsafe.Slice(cRepsPtr, words)
	for i := 0; i < words; i++ {
		reports[i] = softResultFromC(cRepsSlice[i])
	}
	return nil
}
