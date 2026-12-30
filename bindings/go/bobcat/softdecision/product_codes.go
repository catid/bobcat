package softdecision

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
	"unsafe"
)

// TpcProfile selects a Rectangular t=2 Extended-BCH (2D d_min = 36) Turbo Product Code profile.
type TpcProfile uint32

const (
	Tpc128x128       TpcProfile = C.BOBCAT_TPC_128X128
	Tpc128x128Crc32c TpcProfile = C.BOBCAT_TPC_128X128_CRC32C
	Tpc256x256       TpcProfile = C.BOBCAT_TPC_256X256
	Tpc256x256Crc32c TpcProfile = C.BOBCAT_TPC_256X256_CRC32C
)

// TpcParams configures Rectangular eBCH TPC operations (exports 61..64).
type TpcParams struct {
	Profile        TpcProfile
	HalfIterations uint32
	ChaseBits      uint32
	Flags          uint32
}

func (p TpcParams) toC() C.bobcat_tpc_params_t {
	var raw C.bobcat_tpc_params_t
	raw.profile = C.uint32_t(p.Profile)
	raw.half_iterations = C.uint32_t(p.HalfIterations)
	raw.chase_bits = C.uint32_t(p.ChaseBits)
	raw.flags = C.uint32_t(p.Flags)
	return raw
}

// TpcWorkspaceBytes queries the required 64-byte-aligned workspace size for TPC operations.
func TpcWorkspaceBytes(p TpcParams) (int, error) {
	res := C.bobcat_go_tpc_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return int(res.bytes), nil
}

// TpcEncode encodes a Rectangular eBCH Turbo Product Code frame (zero steady-state Go allocations).
func (c *Context) TpcEncode(p TpcParams, data []byte, ws *Workspace, codeword []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(data) == 0 || len(codeword) == 0 {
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
	err := checkStatus(C.bobcat_go_tpc_encode(
		cst.raw, p.toC(),
		unsafe.Pointer(&inBuf[0]), inBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// TpcDecode performs iterative row/column bounded-distance hard ping-pong TPC decoding.
func (c *Context) TpcDecode(p TpcParams, received []byte, ws *Workspace, data []byte) (HardResult, error) {
	ws.invalidateDiag()
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return HardResult{}, ErrBadState
	}
	if len(received) == 0 || len(data) == 0 {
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
	rxBuf, rxBytes := byteSliceForCgo(received)
	outBuf, outBytes := byteSliceForCgo(data)
	res := C.bobcat_go_tpc_decode(
		cst.raw, p.toC(),
		unsafe.Pointer(&rxBuf[0]), rxBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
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

// TpcDecodeSoft performs verified Chase-Pyndiah turbo soft-decision TPC decoding.
func (c *Context) TpcDecodeSoft(p TpcParams, rx Rx, ws *Workspace, data []byte) (SoftResult, error) {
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
	res := C.bobcat_go_tpc_decode_soft(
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

// QrEcLevel identifies an ISO/IEC 18004 QR Model 2 error correction level (L, M, Q, H).
type QrEcLevel uint32

const (
	QrEcL QrEcLevel = C.BOBCAT_QR_EC_L
	QrEcM QrEcLevel = C.BOBCAT_QR_EC_M
	QrEcQ QrEcLevel = C.BOBCAT_QR_EC_Q
	QrEcH QrEcLevel = C.BOBCAT_QR_EC_H
)

// QrInputKind selects interleaved codeword-stream LLRs or full masked module-grid LLRs.
type QrInputKind uint32

const (
	QrInputCodewordLLRs QrInputKind = C.BOBCAT_QR_INPUT_CODEWORD_LLRS
	QrInputGridLLRs     QrInputKind = C.BOBCAT_QR_INPUT_GRID_LLRS

	QrFlagAutoFormat    uint32 = C.BOBCAT_QR_FLAG_AUTO_FORMAT
	QrMaxDataBytes      int    = C.BOBCAT_QR_MAX_DATA_BYTES
	QrMaxWorkspaceBytes int    = C.BOBCAT_QR_MAX_WORKSPACE_BYTES
)

// QrModel2Params configures ISO/IEC 18004 QR Model 2 (Versions 1..40) soft RS operations (exports 65..67).
type QrModel2Params struct {
	Version     uint32
	EcLevel     QrEcLevel
	MaskPattern uint32
	InputKind   QrInputKind
	SoftMode    uint32
	Flags       uint32
}

func (p QrModel2Params) toC() C.bobcat_qr_model2_params_t {
	var raw C.bobcat_qr_model2_params_t
	raw.version = C.uint32_t(p.Version)
	raw.ec_level = C.uint32_t(p.EcLevel)
	raw.mask_pattern = C.uint32_t(p.MaskPattern)
	raw.input_kind = C.uint32_t(p.InputKind)
	raw.soft_mode = C.uint32_t(p.SoftMode)
	raw.flags = C.uint32_t(p.Flags)
	return raw
}

// QrModel2Geometry mirrors bobcat_qr_model2_geometry_t.
type QrModel2Geometry struct {
	Dimension        uint32
	TotalBlocks      uint32
	Group1Blocks     uint32
	Group2Blocks     uint32
	Group1N          uint32
	Group1K          uint32
	Group2N          uint32
	Group2K          uint32
	ParityBytes      uint32
	RemainderBits    uint32
	TotalCodewords   int
	DataBytes        int
	ExpectedLLRCount int
	WorkspaceBytes   int
}

// QrModel2GeometryFor queries exact ISO/IEC 18004 Table 9 + Table E.1 geometry and workspace bytes.
func QrModel2GeometryFor(p QrModel2Params) (QrModel2Geometry, error) {
	res := C.bobcat_go_qr_model2_geometry(p.toC())
	if err := checkStatus(res.status); err != nil {
		return QrModel2Geometry{}, err
	}
	g := res.geom
	return QrModel2Geometry{
		Dimension:        uint32(g.dimension),
		TotalBlocks:      uint32(g.total_blocks),
		Group1Blocks:     uint32(g.group1_blocks),
		Group2Blocks:     uint32(g.group2_blocks),
		Group1N:          uint32(g.group1_n),
		Group1K:          uint32(g.group1_k),
		Group2N:          uint32(g.group2_n),
		Group2K:          uint32(g.group2_k),
		ParityBytes:      uint32(g.parity_bytes),
		RemainderBits:    uint32(g.remainder_bits),
		TotalCodewords:   int(g.total_codewords),
		DataBytes:        int(g.data_bytes),
		ExpectedLLRCount: int(g.expected_llr_count),
		WorkspaceBytes:   int(g.workspace_bytes),
	}, nil
}

// QrModel2Encode encodes a QR Model 2 payload into either interleaved codewords or a masked module grid.
func (c *Context) QrModel2Encode(p QrModel2Params, data []byte, ws *Workspace, output []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(data) == 0 || len(output) == 0 {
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
	outBuf, outBytes := byteSliceForCgo(output)
	err := checkStatus(C.bobcat_go_qr_model2_encode(
		cst.raw, p.toC(),
		unsafe.Pointer(&inBuf[0]), inBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(output)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// QrModel2DecodeSoft performs verified soft-decision QR Model 2 multi-block RS decoding (atomic commit after validation).
func (c *Context) QrModel2DecodeSoft(p QrModel2Params, rx Rx, ws *Workspace, data []byte) (SoftResult, error) {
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
	res := C.bobcat_go_qr_model2_decode_soft(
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
