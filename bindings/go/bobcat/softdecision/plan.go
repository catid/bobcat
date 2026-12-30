package softdecision

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
	"sync"
	"unsafe"
)

// Geometry mirrors bobcat_geometry_t compiled codec frame and workspace metadata.
type Geometry struct {
	Codec           Codec
	MinLooks        uint32
	MandatoryChecks uint32
	MaxBatch        uint32
	DataBits        int
	WireBits        int
	DataBytes       int
	WireBytes       int
	WorkspaceBytes  int
	PlanBytes       int
}

// DecodedBytes returns the expected output byte count for Plan.Decode / Plan.DecodeSoft
// (WireBytes for CodecRs1b and CodecAdsb, DataBytes for all other codecs).
func (g Geometry) DecodedBytes() int {
	if g.Codec == CodecRs1b || g.Codec == CodecAdsb {
		return g.WireBytes
	}
	return g.DataBytes
}

func geometryFromC(raw C.bobcat_geometry_t) Geometry {
	return Geometry{
		Codec:           Codec(raw.codec),
		MinLooks:        uint32(raw.min_looks),
		MandatoryChecks: uint32(raw.mandatory_checks),
		MaxBatch:        uint32(raw.max_batch),
		DataBits:        int(raw.data_bits),
		WireBits:        int(raw.wire_bits),
		DataBytes:       int(raw.data_bytes),
		WireBytes:       int(raw.wire_bytes),
		WorkspaceBytes:  int(raw.workspace_bytes),
		PlanBytes:       int(raw.plan_bytes),
	}
}

type planState struct {
	mu      sync.RWMutex
	storage unsafe.Pointer
	handle  *C.bobcat_plan_t
	geom    Geometry
	batch   int
	closed  bool
}

func (st *planState) close() {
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
	if st.storage != nil {
		C.bobcat_go_free_aligned(st.storage)
		st.storage = nil
	}
	st.handle = nil
	runtime.SetFinalizer(st, nil)
}

func (st *planState) ensureOpenRLocked() error {
	if st.closed || st.storage == nil || st.handle == nil {
		return ErrBadState
	}
	return nil
}

// Plan holds an immutable precompiled BOBCAT_SOFT_DECISION_1.0 codec plan (exports 10..15).
// A single *Plan may be shared safely across concurrent goroutines (each using its own *Workspace).
type Plan struct {
	state *planState
}

func initPlanGeneric(ctx *Context, codec uint32, batch int, paramsPtr unsafe.Pointer) (*Plan, error) {
	if ctx == nil || ctx.state == nil {
		return nil, ErrBadState
	}
	if batch < 1 {
		return nil, ErrInvalidArg
	}
	cst := ctx.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return nil, err
	}
	szRes := C.bobcat_go_plan_storage_bytes(C.uint32_t(codec), C.size_t(batch), paramsPtr)
	if err := checkStatus(szRes.status); err != nil {
		return nil, err
	}
	storage := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), szRes.bytes)
	if storage == nil {
		return nil, ErrInternal
	}
	var handle *C.bobcat_plan_t
	var cGeom C.bobcat_geometry_t
	if err := checkStatus(C.bobcat_go_plan_init(
		cst.raw, C.uint32_t(codec), C.size_t(batch), paramsPtr,
		storage, szRes.bytes, &handle, &cGeom,
	)); err != nil {
		C.bobcat_go_free_aligned(storage)
		return nil, err
	}
	st := &planState{
		storage: storage,
		handle:  handle,
		geom:    geometryFromC(cGeom),
		batch:   batch,
	}
	runtime.SetFinalizer(st, (*planState).close)
	return &Plan{state: st}, nil
}

// NewPlanRs1b compiles an immutable RS1B plan for `words` batch codewords.
func (c *Context) NewPlanRs1b(p Rs1bParams, words int) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_RS1B, words, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanGolayShort compiles an immutable short-block / QR header plan.
func (c *Context) NewPlanGolayShort(p GolayShortParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_GOLAY_SHORT, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanViterbiWava compiles an immutable Viterbi / WAVA / CCSDS-RS plan.
func (c *Context) NewPlanViterbiWava(p ViterbiWavaParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_VITERBI_WAVA, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanMlse compiles an immutable FM0 / Miller MLSE plan.
func (c *Context) NewPlanMlse(p MlseParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_MLSE, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanOsd compiles an immutable OSD plan (deep-copying any custom generator matrix).
func (c *Context) NewPlanOsd(p OsdParams) (*Plan, error) {
	if c == nil || c.state == nil {
		return nil, ErrBadState
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return nil, err
	}
	genBuf, genBytes := byteSliceForCgo(p.Generator)
	szRes := C.bobcat_go_plan_osd_storage_bytes(p.toCHeader(), unsafe.Pointer(&genBuf[0]), genBytes)
	if err := checkStatus(szRes.status); err != nil {
		runtime.KeepAlive(p.Generator)
		return nil, err
	}
	storage := C.bobcat_go_alloc_aligned(C.bobcat_sd_workspace_alignment(), szRes.bytes)
	if storage == nil {
		return nil, ErrInternal
	}
	var handle *C.bobcat_plan_t
	var cGeom C.bobcat_geometry_t
	err := checkStatus(C.bobcat_go_plan_osd_init(
		cst.raw, p.toCHeader(), unsafe.Pointer(&genBuf[0]), genBytes,
		storage, szRes.bytes, &handle, &cGeom,
	))
	runtime.KeepAlive(p.Generator)
	if err != nil {
		C.bobcat_go_free_aligned(storage)
		return nil, err
	}
	st := &planState{
		storage: storage,
		handle:  handle,
		geom:    geometryFromC(cGeom),
		batch:   1,
	}
	runtime.SetFinalizer(st, (*planState).close)
	return &Plan{state: st}, nil
}

// NewPlanLdpcHf compiles an immutable HF LDPC plan.
func (c *Context) NewPlanLdpcHf(p LdpcHfParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_LDPC_HF, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanVaraHf compiles an immutable VARA-HF geometry plan.
func (c *Context) NewPlanVaraHf(p VaraHfParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_VARA_HF, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanAdsb compiles an immutable experimental ADS-B plan.
func (c *Context) NewPlanAdsb(p AdsbParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_ADSB, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanBle compiles an immutable BLE Coded PHY plan.
func (c *Context) NewPlanBle(p BleParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_BLE, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanRfid compiles an immutable UHF RFID Gen2 plan.
func (c *Context) NewPlanRfid(p RfidParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_RFID, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanTpc compiles an immutable Rectangular eBCH Turbo Product Code plan.
func (c *Context) NewPlanTpc(p TpcParams) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_TPC, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// NewPlanQrModel2 compiles an immutable QR Model 2 multi-block soft RS plan.
func (c *Context) NewPlanQrModel2(p QrModel2Params) (*Plan, error) {
	raw := p.toC()
	pl, err := initPlanGeneric(c, C.BOBCAT_CODEC_QR_MODEL2, 1, unsafe.Pointer(&raw))
	runtime.KeepAlive(&raw)
	return pl, err
}

// Close releases the native plan storage. Safe to call repeatedly or concurrently.
func (p *Plan) Close() {
	if p == nil || p.state == nil {
		return
	}
	p.state.close()
}

// Geometry returns the compiled codec geometry (zero value if closed/nil).
func (p *Plan) Geometry() Geometry {
	if p == nil || p.state == nil {
		return Geometry{}
	}
	st := p.state
	st.mu.RLock()
	defer st.mu.RUnlock()
	defer runtime.KeepAlive(st)
	if st.closed {
		return Geometry{}
	}
	return st.geom
}

// Batch returns the configured batch word count (0 if closed/nil).
func (p *Plan) Batch() int {
	if p == nil || p.state == nil {
		return 0
	}
	st := p.state
	st.mu.RLock()
	defer st.mu.RUnlock()
	defer runtime.KeepAlive(st)
	if st.closed {
		return 0
	}
	return st.batch
}

// NewWorkspace allocates a Workspace sized for this plan.
func (p *Plan) NewWorkspace() (*Workspace, error) {
	if p == nil || p.state == nil {
		return nil, ErrBadState
	}
	st := p.state
	st.mu.RLock()
	defer st.mu.RUnlock()
	defer runtime.KeepAlive(st)
	if err := st.ensureOpenRLocked(); err != nil {
		return nil, err
	}
	return NewWorkspace(st.geom.WorkspaceBytes)
}

// Encode encodes data into coded using zero steady-state allocations.
func (p *Plan) Encode(data []byte, ws *Workspace, coded []byte) error {
	if p == nil || p.state == nil || ws == nil || ws.state == nil {
		ws.invalidateDiag()
		return ErrBadState
	}
	pst := p.state
	pst.mu.RLock()
	defer pst.mu.RUnlock()
	defer runtime.KeepAlive(pst)
	if err := pst.ensureOpenRLocked(); err != nil {
		ws.invalidateDiag()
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
	err := checkStatus(C.bobcat_go_plan_encode(
		pst.handle,
		unsafe.Pointer(&inBuf[0]), inBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(coded)
	runtime.KeepAlive(pst)
	runtime.KeepAlive(wst)
	return err
}

// Decode performs hard bounded-distance / erasure decoding via bobcat_plan_decode.
func (p *Plan) Decode(
	received []byte,
	erased []byte,
	ws *Workspace,
	decoded []byte,
	reports []HardResult,
) error {
	if p == nil || p.state == nil || ws == nil || ws.state == nil {
		ws.invalidateDiag()
		return ErrBadState
	}
	pst := p.state
	pst.mu.RLock()
	defer pst.mu.RUnlock()
	defer runtime.KeepAlive(pst)
	if err := pst.ensureOpenRLocked(); err != nil {
		ws.invalidateDiag()
		return err
	}
	if len(reports) < pst.batch {
		ws.invalidateDiag()
		return ErrBufferTooSmall
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.prepareUseLocked(); err != nil {
		return err
	}
	cRepsPtr, err := wst.ensureHardRepsLocked(pst.batch)
	if err != nil {
		return err
	}
	rxBuf, rxBytes := byteSliceForCgo(received)
	erBuf, erBytes := byteSliceForCgo(erased)
	outBuf, outBytes := byteSliceForCgo(decoded)
	err = wst.recordHardStatusLocked(C.bobcat_go_plan_decode(
		pst.handle,
		unsafe.Pointer(&rxBuf[0]), rxBytes,
		unsafe.Pointer(&erBuf[0]), erBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
		cRepsPtr, C.size_t(pst.batch),
	))
	runtime.KeepAlive(received)
	runtime.KeepAlive(erased)
	runtime.KeepAlive(decoded)
	runtime.KeepAlive(pst)
	runtime.KeepAlive(wst)
	if err != nil {
		return err
	}
	cSlice := unsafe.Slice(cRepsPtr, pst.batch)
	for i := 0; i < pst.batch; i++ {
		reports[i] = hardResultFromC(cSlice[i])
	}
	return nil
}

// decodeSoftOneLocked executes single-frame soft decoding while the caller ALREADY holds pst.mu.RLock().
// Never re-locks pst.mu.RLock(), avoiding RWMutex deadlock when Close() is waiting for Lock().
func (pst *planState) decodeSoftOneLocked(
	rx Rx,
	auxBuf []byte,
	auxBytes C.size_t,
	ws *Workspace,
	decoded []byte,
) (SoftResult, error) {
	if rx.OmitPolicy {
		ws.invalidateDiag()
		return SoftResult{}, ErrInvalidArg
	}
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		ws.invalidateDiag()
		return SoftResult{}, err
	}
	if dataCount == 0 {
		ws.invalidateDiag()
		return SoftResult{}, ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		ws.invalidateDiag()
		return SoftResult{}, err
	}
	if pst.batch != 1 {
		ws.invalidateDiag()
		return SoftResult{}, ErrInvalidArg
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.prepareUseLocked(); err != nil {
		return SoftResult{}, err
	}
	outBuf, outBytes := byteSliceForCgo(decoded)
	res := C.bobcat_go_plan_decode_soft_one(
		pst.handle, rx.Policy.toC(),
		unsafe.Pointer(&dataBuf[0]), dataCount, dataWidth,
		unsafe.Pointer(&refBuf[0]), refCount, refWidth,
		unsafe.Pointer(&auxBuf[0]), auxBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(auxBuf)
	runtime.KeepAlive(decoded)
	runtime.KeepAlive(pst)
	runtime.KeepAlive(wst)
	if err := wst.recordSoftStatusLocked(res.status); err != nil {
		return SoftResult{}, err
	}
	return softResultFromC(res.result), nil
}

// DecodeSoftOne performs zero-allocation single-frame soft decoding via bobcat_plan_decode_soft.
func (p *Plan) DecodeSoftOne(
	rx Rx,
	aux []byte,
	ws *Workspace,
	decoded []byte,
) (SoftResult, error) {
	if p == nil || p.state == nil || ws == nil || ws.state == nil {
		ws.invalidateDiag()
		return SoftResult{}, ErrBadState
	}
	pst := p.state
	pst.mu.RLock()
	defer pst.mu.RUnlock()
	defer runtime.KeepAlive(pst)
	if err := pst.ensureOpenRLocked(); err != nil {
		ws.invalidateDiag()
		return SoftResult{}, err
	}
	auxBuf, auxBytes := byteSliceForCgo(aux)
	rep, err := pst.decodeSoftOneLocked(rx, auxBuf, auxBytes, ws, decoded)
	runtime.KeepAlive(aux)
	return rep, err
}

// DecodeAdsb performs zero-allocation compiled ADS-B soft decoding with typed sumsQ12 pulse sums.
// Returns ErrInvalidArg if the plan was not compiled for CodecAdsb.
func (p *Plan) DecodeAdsb(
	rx Rx,
	sumsQ12 []int16,
	ws *Workspace,
	frame []byte,
) (SoftResult, error) {
	if p == nil || p.state == nil || ws == nil || ws.state == nil {
		ws.invalidateDiag()
		return SoftResult{}, ErrBadState
	}
	pst := p.state
	pst.mu.RLock()
	defer pst.mu.RUnlock()
	defer runtime.KeepAlive(pst)
	if err := pst.ensureOpenRLocked(); err != nil {
		ws.invalidateDiag()
		return SoftResult{}, err
	}
	if pst.geom.Codec != CodecAdsb {
		ws.invalidateDiag()
		return SoftResult{}, ErrInvalidArg
	}
	sumsBuf, sumsBytes, err := int16SliceForCgo(sumsQ12)
	if err != nil {
		ws.invalidateDiag()
		return SoftResult{}, err
	}
	rep, err := pst.decodeSoftOneLocked(rx, sumsBuf, sumsBytes, ws, frame)
	runtime.KeepAlive(sumsQ12)
	return rep, err
}

// DecodeSoft performs zero-allocation batch or single-frame soft decoding via bobcat_plan_decode_soft.
func (p *Plan) DecodeSoft(
	rx Rx,
	aux []byte,
	ws *Workspace,
	decoded []byte,
	reports []SoftResult,
) error {
	if p == nil || p.state == nil || ws == nil || ws.state == nil {
		ws.invalidateDiag()
		return ErrBadState
	}
	if rx.OmitPolicy {
		ws.invalidateDiag()
		return ErrInvalidArg
	}
	dataBuf, dataCount, dataWidth, err := rx.Data.sliceForCgo()
	if err != nil {
		ws.invalidateDiag()
		return err
	}
	if dataCount == 0 {
		ws.invalidateDiag()
		return ErrInvalidArg
	}
	refBuf, refCount, refWidth, err := rx.Reference.sliceForCgo()
	if err != nil {
		ws.invalidateDiag()
		return err
	}
	pst := p.state
	pst.mu.RLock()
	defer pst.mu.RUnlock()
	defer runtime.KeepAlive(pst)
	if err := pst.ensureOpenRLocked(); err != nil {
		ws.invalidateDiag()
		return err
	}
	if len(reports) < pst.batch {
		ws.invalidateDiag()
		return ErrBufferTooSmall
	}
	if pst.batch == 1 {
		auxBuf, auxBytes := byteSliceForCgo(aux)
		rep, err := pst.decodeSoftOneLocked(rx, auxBuf, auxBytes, ws, decoded)
		runtime.KeepAlive(aux)
		if err != nil {
			return err
		}
		reports[0] = rep
		return nil
	}
	if int(dataCount) != pst.geom.WireBits {
		ws.invalidateDiag()
		return ErrInvalidArg
	}
	wordBits := pst.geom.WireBits / pst.batch
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.prepareUseLocked(); err != nil {
		return err
	}
	cRxsPtr, err := wst.ensureRxsLocked(pst.batch)
	if err != nil {
		return err
	}
	cRepsPtr, err := wst.ensureRepsLocked(pst.batch)
	if err != nil {
		return err
	}
	auxBuf, auxBytes := byteSliceForCgo(aux)
	outBuf, outBytes := byteSliceForCgo(decoded)
	err = wst.recordSoftStatusLocked(C.bobcat_go_plan_decode_soft_batch(
		pst.handle, C.size_t(wordBits), rx.Policy.toC(),
		unsafe.Pointer(&dataBuf[0]), dataWidth,
		unsafe.Pointer(&refBuf[0]), refCount, refWidth,
		C.size_t(pst.batch),
		unsafe.Pointer(&auxBuf[0]), auxBytes,
		wst.ptr, wst.bytes,
		unsafe.Pointer(&outBuf[0]), outBytes,
		cRxsPtr, cRepsPtr, C.size_t(pst.batch),
	))
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(aux)
	runtime.KeepAlive(decoded)
	runtime.KeepAlive(pst)
	runtime.KeepAlive(wst)
	if err != nil {
		return err
	}
	cSlice := unsafe.Slice(cRepsPtr, pst.batch)
	for i := 0; i < pst.batch; i++ {
		reports[i] = softResultFromC(cSlice[i])
	}
	return nil
}
