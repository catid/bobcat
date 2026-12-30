package softdecision

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
	"unsafe"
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

// ViterbiWavaParams mirrors bobcat_viterbi_wava_params_t (56 B on LP64, 52 B on i386 ILP32).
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

// MlseParams mirrors bobcat_mlse_params_t (24 B) for FM0 and Miller sequence estimation.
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
	raw.line_code = C.uint32_t(p.LineCode)
	raw.data_bits = C.uint32_t(p.DataBits)
	raw.m = C.uint32_t(p.M)
	raw.list = C.uint32_t(p.List)
	raw.last_level = C.uint32_t(p.LastLevel)
	raw.last_bit = C.uint32_t(p.LastBit)
	return raw
}

// ViterbiWavaWorkspaceBytes returns the workspace size in bytes for Viterbi/WAVA/CCSDS-RS operations.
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
	ws.invalidateDiag()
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
	if err := wst.prepareUseLocked(); err != nil {
		return err
	}

	inBuf, inBytes := byteSliceForCgo(data)
	outBuf, outBytes := byteSliceForCgo(coded)
	err := checkStatus(C.bobcat_go_viterbi_wava_encode(
		cst.raw, p.toC(), unsafe.Pointer(&inBuf[0]), inBytes, wst.ptr, wst.bytes, unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(coded)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// ViterbiWavaDecode performs verified soft-decision Viterbi / WAVA / serial-list / CCSDS-RS decoding.
func (c *Context) ViterbiWavaDecode(
	p ViterbiWavaParams,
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
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		return SoftResult{}, err
	}
	if dataCount == 0 {
		return SoftResult{}, ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		return SoftResult{}, err
	}
	if len(data) == 0 {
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
	res := C.bobcat_go_viterbi_wava_decode(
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
) (SoftResult, error) {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return SoftResult{}, ErrBadState
	}
	if rx.OmitPolicy {
		return SoftResult{}, ErrInvalidArg
	}
	if p.DataBits == 0 {
		return SoftResult{}, ErrInvalidArg
	}
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		return SoftResult{}, err
	}
	if uint64(dataCount) != uint64(p.DataBits)*2 {
		return SoftResult{}, ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		return SoftResult{}, err
	}
	if len(data) < packedBitBytes(p.DataBits) {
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
	res := C.bobcat_go_mlse_decode(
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
