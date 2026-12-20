package bobcat

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
	"unsafe"
)

// RS1B basis, soft-decode mode, and QR optical header profile constants.
const (
	BasisPoly      uint32 = C.BOBCAT_BASIS_POLY
	BasisCCSDSDual uint32 = C.BOBCAT_BASIS_CCSDS_DUAL

	RsGmdChase    uint32 = C.BOBCAT_RS_GMD_CHASE
	RsBitErasures uint32 = C.BOBCAT_RS_BIT_ERASURES

	QrFormat  uint32 = C.BOBCAT_QR_FORMAT
	QrVersion uint32 = C.BOBCAT_QR_VERSION
)

// Rs1bParams mirrors bobcat_rs1b_params_t for cyclic 1-byte Reed-Solomon codes.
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
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_rs1b_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.n = C.uint32_t(p.N)
	raw.k = C.uint32_t(p.K)
	raw.polynomial = C.uint32_t(p.Polynomial)
	raw.fcr = C.uint32_t(p.FCR)
	raw.prim = C.uint32_t(p.Prim)
	raw.basis = C.uint32_t(p.Basis)
	raw.soft_mode = C.uint32_t(p.SoftMode)
	return raw
}

// QrHeaderParams mirrors bobcat_qr_header_params_t for QR format/version headers.
type QrHeaderParams struct {
	Profile uint32
	Copies  uint32
}

func (p QrHeaderParams) toC() C.bobcat_qr_header_params_t {
	var raw C.bobcat_qr_header_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_qr_header_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.profile = C.uint32_t(p.Profile)
	raw.copies = C.uint32_t(p.Copies)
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
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if words < 1 || words > MaxWords || p.N == 0 || p.K == 0 || p.K >= p.N {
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
	if err := wst.ensureOpenLocked(); err != nil {
		return err
	}

	msgPtr, msgBytes := byteSliceRaw(messages)
	cwPtr, cwBytes := byteSliceRaw(codewords)
	err := checkStatus(C.bobcat_go_rs1b_encode(
		cst.raw, p.toC(), C.size_t(words),
		msgPtr, msgBytes, wst.ptr, wst.bytes, cwPtr, cwBytes,
	))
	runtime.KeepAlive(messages)
	runtime.KeepAlive(codewords)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// Rs1bDecode performs hard-decision algebraic RS1B decoding over `words` row-major
// codewords. Optional `erased` may be nil/empty when no byte erasures are supplied.
// On any error, `corrected` and `reports` are left completely unmodified (atomic batch).
func (c *Context) Rs1bDecode(
	p Rs1bParams,
	words int,
	received []byte,
	erased []byte,
	ws *Workspace,
	corrected []byte,
	reports []Result,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if words < 1 || words > MaxWords || p.N == 0 || p.K == 0 || p.K >= p.N {
		return ErrInvalidArg
	}
	reqCW := words * int(p.N)
	if len(received) != reqCW {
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
	if err := wst.ensureOpenLocked(); err != nil {
		return err
	}

	cRepsPtr, err := wst.ensureRepsLocked(words)
	if err != nil {
		return err
	}
	rxPtr, rxBytes := byteSliceRaw(received)
	erPtr, erBytes := byteSliceRaw(erased)
	outPtr, outBytes := byteSliceRaw(corrected)

	err = checkStatus(C.bobcat_go_rs1b_decode(
		cst.raw, p.toC(), C.size_t(words),
		rxPtr, rxBytes, erPtr, erBytes,
		wst.ptr, wst.bytes, outPtr, outBytes,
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
		reports[i] = resultFromC(cRepsSlice[i])
	}
	return nil
}

// Rs1bDecodeSoft performs verified soft-decision RS1B decoding (GMD/Chase or bit-erasure).
// On any error, `corrected` and `reports` remain unmodified.
func (c *Context) Rs1bDecodeSoft(
	p Rs1bParams,
	rx Rx,
	words int,
	erased []byte,
	ws *Workspace,
	corrected []byte,
	reports []Result,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if words < 1 || words > MaxWords || p.N == 0 || p.K == 0 || p.K >= p.N {
		return ErrInvalidArg
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || dataCount == 0 {
		return ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return ErrInvalidArg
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
	if err := wst.ensureOpenLocked(); err != nil {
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
	erPtr, erBytes := byteSliceRaw(erased)
	outPtr, outBytes := byteSliceRaw(corrected)

	err = checkStatus(C.bobcat_go_rs1b_decode_soft(
		cst.raw, p.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		C.size_t(words), erPtr, erBytes,
		wst.ptr, wst.bytes, outPtr, outBytes,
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
		reports[i] = resultFromC(cRepsSlice[i])
	}
	return nil
}

// QrHeaderWorkspaceBytes returns the workspace size in bytes required for QR header soft decoding.
func QrHeaderWorkspaceBytes(p QrHeaderParams) (int, error) {
	res := C.bobcat_go_qr_header_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// QrHeaderDecodeSoft performs verified soft-ML decoding of QR Format (15-bit) or Version (18-bit) headers.
func (c *Context) QrHeaderDecodeSoft(
	p QrHeaderParams,
	rx Rx,
	ws *Workspace,
) (uint8, Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return 0, Result{}, ErrBadState
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || dataCount == 0 {
		return 0, Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return 0, Result{}, ErrInvalidArg
	}
	var wordBits int
	switch p.Profile {
	case QrFormat:
		wordBits = 15
	case QrVersion:
		wordBits = 18
	default:
		return 0, Result{}, ErrUnsupportedProfile
	}
	if p.Copies == 0 || int(dataCount) != int(p.Copies)*wordBits {
		return 0, Result{}, ErrInvalidArg
	}

	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return 0, Result{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return 0, Result{}, err
	}

	res := C.bobcat_go_qr_header_decode_soft(
		cst.raw, p.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		wst.ptr, wst.bytes,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return 0, Result{}, err
	}
	return uint8(res.value), resultFromC(res.result), nil
}


// QrHeaderEncode encodes a QR Format (0..31) or Version (7..40) header into MSB-first packed codeword bytes.
func (c *Context) QrHeaderEncode(
	p QrHeaderParams,
	value uint8,
	ws *Workspace,
	codeword []byte,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(codeword) == 0 {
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
	cwPtr, cwBytes := byteSliceRaw(codeword)
	err := checkStatus(C.bobcat_go_qr_header_encode(
		cst.raw, p.toC(), C.uint8_t(value), wst.ptr, wst.bytes, cwPtr, cwBytes,
	))
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}
