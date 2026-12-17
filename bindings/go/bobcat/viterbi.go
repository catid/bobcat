package bobcat

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
)

// Convolutional termination, trellis profile, and line-code constants.
const (
	ZeroTail   uint32 = C.BOBCAT_ZERO_TAIL
	Truncated  uint32 = C.BOBCAT_TRUNCATED
	TailBiting uint32 = C.BOBCAT_TAIL_BITING

	TrellisRaw     uint32 = C.BOBCAT_TRELLIS_RAW
	TrellisM17LSF  uint32 = C.BOBCAT_TRELLIS_M17_LSF
	TrellisCCSDSRS uint32 = C.BOBCAT_TRELLIS_CCSDS_RS

	LineFM0    uint32 = C.BOBCAT_FM0
	LineMiller uint32 = C.BOBCAT_MILLER
)

// ViterbiWavaParams mirrors bobcat_viterbi_wava_params_t.
type ViterbiWavaParams struct {
	Constraint  uint32
	DataBits    uint32
	G0          uint32
	G1          uint32
	Invert      uint32
	Termination uint32
	Puncture    uint64
	Period      uint32
	List        uint32
	Profile     uint32
	Interleave  uint32
	StartState  uint32
}

func (p ViterbiWavaParams) toC() C.bobcat_viterbi_wava_params_t {
	var raw C.bobcat_viterbi_wava_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_viterbi_wava_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.constraint = C.uint32_t(p.Constraint)
	raw.data_bits = C.uint32_t(p.DataBits)
	raw.g0 = C.uint32_t(p.G0)
	raw.g1 = C.uint32_t(p.G1)
	raw.invert = C.uint32_t(p.Invert)
	raw.termination = C.uint32_t(p.Termination)
	raw.puncture = C.uint64_t(p.Puncture)
	raw.period = C.uint32_t(p.Period)
	raw.list = C.uint32_t(p.List)
	raw.profile = C.uint32_t(p.Profile)
	raw.interleave = C.uint32_t(p.Interleave)
	raw.start_state = C.uint32_t(p.StartState)
	return raw
}

// MlseParams mirrors bobcat_mlse_params_t for FM0 and Miller sequence estimation.
type MlseParams struct {
	LineCode  uint32
	DataBits  uint32
	M         uint32
	List      uint32
	LastLevel uint32
	LastBit   uint32
}

func (p MlseParams) toC() C.bobcat_mlse_params_t {
	var raw C.bobcat_mlse_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_mlse_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.line_code = C.uint32_t(p.LineCode)
	raw.data_bits = C.uint32_t(p.DataBits)
	raw.m = C.uint32_t(p.M)
	raw.list = C.uint32_t(p.List)
	raw.last_level = C.uint32_t(p.LastLevel)
	raw.last_bit = C.uint32_t(p.LastBit)
	return raw
}

// ViterbiWavaWorkspaceBytes returns the workspace size in bytes for Viterbi/WAVA operations.
func ViterbiWavaWorkspaceBytes(p ViterbiWavaParams) (int, error) {
	res := C.bobcat_go_viterbi_wava_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// ViterbiWavaEncode encodes MSB-first packed input bytes into coded output bytes.
func (c *Context) ViterbiWavaEncode(
	p ViterbiWavaParams,
	data []byte,
	ws *Workspace,
	coded []byte,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(data) == 0 {
		return ErrInvalidArg
	}
	if len(coded) == 0 {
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
	outPtr, outBytes := byteSliceRaw(coded)
	err := checkStatus(C.bobcat_go_viterbi_wava_encode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(coded)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// ViterbiWavaDecode performs verified soft-decision Viterbi / WAVA / serial-list decoding.
func (c *Context) ViterbiWavaDecode(
	p ViterbiWavaParams,
	rx Rx,
	ws *Workspace,
	data []byte,
) (Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || dataCount == 0 {
		return Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return Result{}, ErrInvalidArg
	}
	if len(data) == 0 {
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
	res := C.bobcat_go_viterbi_wava_decode(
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

// ViterbiWavaDecodeCCSDS performs verified concatenated CCSDS Viterbi + outer RS(255,223) decoding.
func (c *Context) ViterbiWavaDecodeCCSDS(
	p ViterbiWavaParams,
	rx Rx,
	ws *Workspace,
	data []byte,
) (Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || dataCount == 0 {
		return Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return Result{}, ErrInvalidArg
	}
	if len(data) == 0 {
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
	res := C.bobcat_go_viterbi_wava_decode_ccsds(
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

// MlseWorkspaceBytes returns the workspace size in bytes required for FM0/Miller MLSE.
func MlseWorkspaceBytes(p MlseParams) (int, error) {
	res := C.bobcat_go_mlse_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// MlseDecode performs verified soft-decision MLSE decoding for FM0 and Miller line codes.
func (c *Context) MlseDecode(
	p MlseParams,
	rx Rx,
	ws *Workspace,
	data []byte,
) (Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
	}
	if p.DataBits == 0 {
		return Result{}, ErrInvalidArg
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || int(dataCount) != int(p.DataBits)*2 {
		return Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return Result{}, ErrInvalidArg
	}
	if len(data) < packedBitBytes(p.DataBits) {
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
	res := C.bobcat_go_mlse_decode(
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
