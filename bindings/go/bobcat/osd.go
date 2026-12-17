package bobcat

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
)

// Ordered-statistics decoder (OSD) preset profile constants.
const (
	OsdCustom  uint32 = C.BOBCAT_OSD_CUSTOM
	OsdQR1H    uint32 = C.BOBCAT_OSD_QR1H
	OsdQR2H    uint32 = C.BOBCAT_OSD_QR2H
	OsdEBCH128 uint32 = C.BOBCAT_OSD_EBCH128
	OsdIL2P15  uint32 = C.BOBCAT_OSD_IL2P15
)

// OsdParams mirrors bobcat_osd_params_t.
// For preset profiles (OsdQR1H, OsdQR2H, OsdEBCH128, OsdIL2P15), leave Generator nil.
// For OsdCustom, supply the packed binary generator matrix rows in Generator.
type OsdParams struct {
	Profile   uint32
	Order     uint32
	N         uint32
	K         uint32
	Generator []byte
}

func (p OsdParams) toCHeader() C.bobcat_osd_params_t {
	var raw C.bobcat_osd_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_osd_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.profile = C.uint32_t(p.Profile)
	raw.order = C.uint32_t(p.Order)
	raw.n = C.uint32_t(p.N)
	raw.k = C.uint32_t(p.K)
	return raw
}

// OsdWorkspaceBytes returns the workspace size in bytes required for OSD encoding/decoding.
func OsdWorkspaceBytes(p OsdParams) (int, error) {
	genPtr, genBytes := byteSliceRaw(p.Generator)
	res := C.bobcat_go_osd_workspace_bytes(p.toCHeader(), genPtr, genBytes)
	runtime.KeepAlive(p.Generator)
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// OsdEncode encodes a binary block message (packed MSB-first) into codeword.
func (c *Context) OsdEncode(
	p OsdParams,
	data []byte,
	ws *Workspace,
	codeword []byte,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if p.N == 0 || p.K == 0 || p.K > p.N {
		return ErrInvalidArg
	}
	reqData := packedBitBytes(p.K)
	reqCW := packedBitBytes(p.N)
	if len(data) < reqData || len(codeword) < reqCW {
		return ErrBufferTooSmall
	}
	if len(data) != reqData {
		return ErrInvalidArg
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

	genPtr, genBytes := byteSliceRaw(p.Generator)
	inPtr, inBytes := byteSliceRaw(data)
	outPtr, outBytes := byteSliceRaw(codeword)
	err := checkStatus(C.bobcat_go_osd_encode(
		cst.raw, p.toCHeader(), genPtr, genBytes,
		inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(p.Generator)
	runtime.KeepAlive(data)
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// OsdDecode performs verified soft-decision Ordered Statistics Decoding (orders 0..3).
func (c *Context) OsdDecode(
	p OsdParams,
	rx Rx,
	ws *Workspace,
	data []byte,
) (Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
	}
	if p.N == 0 || p.K == 0 || p.K > p.N {
		return Result{}, ErrInvalidArg
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || int(dataCount) != int(p.N) {
		return Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return Result{}, ErrInvalidArg
	}
	if len(data) < packedBitBytes(p.K) {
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

	genPtr, genBytes := byteSliceRaw(p.Generator)
	outPtr, outBytes := byteSliceRaw(data)
	res := C.bobcat_go_osd_decode(
		cst.raw, p.toCHeader(), genPtr, genBytes, rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		wst.ptr, wst.bytes, outPtr, outBytes,
	)
	runtime.KeepAlive(p.Generator)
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
