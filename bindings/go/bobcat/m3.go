package bobcat

/*
#include "bridge.h"
*/
import "C"

import (
	"runtime"
	"sync"
	"unsafe"
)

// HF LDPC graph profile constants.
const (
	LdpcFT8          uint32 = C.BOBCAT_LDPC_FT8
	LdpcMSK80        uint32 = C.BOBCAT_LDPC_MSK80
	LdpcMSK90        uint32 = C.BOBCAT_LDPC_MSK90
	LdpcFST101       uint32 = C.BOBCAT_LDPC_FST101
	LdpcFST74        uint32 = C.BOBCAT_LDPC_FST74
	LdpcTC128        uint32 = C.BOBCAT_LDPC_TC128
	LdpcTC256        uint32 = C.BOBCAT_LDPC_TC256
	LdpcTC512        uint32 = C.BOBCAT_LDPC_TC512
	LdpcHRA56        uint32 = C.BOBCAT_LDPC_HRA56
	LdpcHRA112       uint32 = C.BOBCAT_LDPC_HRA112
	LdpcC2_128_256   uint32 = C.BOBCAT_LDPC_C2_128_256
	LdpcC2_256_512   uint32 = C.BOBCAT_LDPC_C2_256_512
	LdpcHRAB396      uint32 = C.BOBCAT_LDPC_HRAB396
	LdpcH2064_516    uint32 = C.BOBCAT_LDPC_H2064_516
	LdpcC2_1024_2048 uint32 = C.BOBCAT_LDPC_C2_1024_2048
	LdpcC2_4096_8192 uint32 = C.BOBCAT_LDPC_C2_4096_8192
	LdpcDataC0       uint32 = C.BOBCAT_LDPC_DATAC0
	LdpcDataC1       uint32 = C.BOBCAT_LDPC_DATAC1
	LdpcDataC3       uint32 = C.BOBCAT_LDPC_DATAC3
	LdpcDataC4       uint32 = C.BOBCAT_LDPC_DATAC4
	LdpcDataC13      uint32 = C.BOBCAT_LDPC_DATAC13
	LdpcC2_2020      uint32 = C.BOBCAT_LDPC_C2_2020
)

// Open HF ARQ / VARA-HF control, rate, and round kind constants.
const (
	ControlWAVA uint32 = C.BOBCAT_CONTROL_WAVA
	ControlEBCH uint32 = C.BOBCAT_CONTROL_EBCH

	Rate7_8 uint32 = C.BOBCAT_RATE_7_8
	Rate3_4 uint32 = C.BOBCAT_RATE_3_4
	Rate1_2 uint32 = C.BOBCAT_RATE_1_2
	Rate1_3 uint32 = C.BOBCAT_RATE_1_3
	Rate1_4 uint32 = C.BOBCAT_RATE_1_4

	HFData uint32 = C.BOBCAT_HF_DATA
	HFNak  uint32 = C.BOBCAT_HF_NAK
	HFAck  uint32 = C.BOBCAT_HF_ACK
)

// RFID wireless adapter profile constants.
const (
	RfidEPC   uint32 = C.BOBCAT_RFID_EPC
	RfidQuery uint32 = C.BOBCAT_RFID_QUERY
)

// LdpcHfParams mirrors bobcat_ldpc_hf_params_t.
type LdpcHfParams struct {
	Graph      uint32
	Iterations uint32
	Order      uint32
	FoldCRC    uint32
}

func (p LdpcHfParams) toC() C.bobcat_ldpc_hf_params_t {
	var raw C.bobcat_ldpc_hf_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_ldpc_hf_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.graph = C.uint32_t(p.Graph)
	raw.iterations = C.uint32_t(p.Iterations)
	raw.order = C.uint32_t(p.Order)
	raw.fold_crc = C.uint32_t(p.FoldCRC)
	return raw
}

// VaraHfParams mirrors bobcat_vara_hf_params_t.
type VaraHfParams struct {
	K        uint32
	Rate     uint32
	Control  uint32
	Session  uint32
	Sequence uint32
}

func (p VaraHfParams) toC() C.bobcat_vara_hf_params_t {
	var raw C.bobcat_vara_hf_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_vara_hf_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.k = C.uint32_t(p.K)
	raw.rate = C.uint32_t(p.Rate)
	raw.control = C.uint32_t(p.Control)
	raw.session = C.uint32_t(p.Session)
	raw.sequence = C.uint32_t(p.Sequence)
	return raw
}

// Round mirrors bobcat_round_t.
type Round struct {
	Kind     uint32
	RV       uint32
	Repeat   uint32
	Session  uint32
	Sequence uint32
	K        uint32
	Rate     uint32
}

func (r Round) toC() C.bobcat_round_t {
	var raw C.bobcat_round_t
	raw.kind = C.uint32_t(r.Kind)
	raw.rv = C.uint32_t(r.RV)
	raw.repeat = C.uint32_t(r.Repeat)
	raw.session = C.uint32_t(r.Session)
	raw.sequence = C.uint32_t(r.Sequence)
	raw.k = C.uint32_t(r.K)
	raw.rate = C.uint32_t(r.Rate)
	return raw
}

func roundFromC(raw C.bobcat_round_t) Round {
	return Round{
		Kind:     uint32(raw.kind),
		RV:       uint32(raw.rv),
		Repeat:   uint32(raw.repeat),
		Session:  uint32(raw.session),
		Sequence: uint32(raw.sequence),
		K:        uint32(raw.k),
		Rate:     uint32(raw.rate),
	}
}

// QrnParams mirrors bobcat_qrn_params_t for impulsive HF noise scaling.
type QrnParams struct {
	Symbols    uint32
	Tones      uint32
	Pilots     uint32
	FloorQ24   uint32
	NominalQ24 uint32
}

func (p QrnParams) toC() C.bobcat_qrn_params_t {
	var raw C.bobcat_qrn_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_qrn_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.symbols = C.uint32_t(p.Symbols)
	raw.tones = C.uint32_t(p.Tones)
	raw.pilots = C.uint32_t(p.Pilots)
	raw.floor_q24 = C.uint32_t(p.FloorQ24)
	raw.nominal_q24 = C.uint32_t(p.NominalQ24)
	return raw
}

// AdsbParams mirrors bobcat_adsb_params_t. Experimental: requires FlagExperimentalADSB
// on both Context and AdsbParams.
type AdsbParams struct {
	Flags          uint32
	KnownAddress   uint32
	TrackConfirmed uint32
	BurstStart     uint32
	BurstBits      uint32
}

func (p AdsbParams) toC() C.bobcat_adsb_params_t {
	var raw C.bobcat_adsb_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_adsb_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.flags = C.uint32_t(p.Flags)
	raw.known_address = C.uint32_t(p.KnownAddress)
	raw.track_confirmed = C.uint32_t(p.TrackConfirmed)
	raw.burst_start = C.uint32_t(p.BurstStart)
	raw.burst_bits = C.uint32_t(p.BurstBits)
	return raw
}

// BleParams mirrors bobcat_ble_params_t for BLE Coded PHY S=2/S=8.
type BleParams struct {
	Spreading     uint32
	PduBits       uint32
	AccessAddress uint32
	CrcInit       uint32
	Channel       uint32
	List          uint32
}

func (p BleParams) toC() C.bobcat_ble_params_t {
	var raw C.bobcat_ble_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_ble_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.spreading = C.uint32_t(p.Spreading)
	raw.pdu_bits = C.uint32_t(p.PduBits)
	raw.access_address = C.uint32_t(p.AccessAddress)
	raw.crc_init = C.uint32_t(p.CrcInit)
	raw.channel = C.uint32_t(p.Channel)
	raw.list = C.uint32_t(p.List)
	return raw
}

// RfidParams mirrors bobcat_rfid_params_t for UHF Gen2 EPC/Query adapters.
type RfidParams struct {
	Profile uint32
	Line    MlseParams
}

func (p RfidParams) toC() C.bobcat_rfid_params_t {
	var raw C.bobcat_rfid_params_t
	raw.struct_bytes = C.uint32_t(C.sizeof_bobcat_rfid_params_t)
	raw.abi_version = C.BOBCAT_ABI_VERSION
	raw.profile = C.uint32_t(p.Profile)
	raw.line = p.Line.toC()
	return raw
}

// LdpcHfWorkspaceBytes returns the workspace size in bytes required for HF LDPC operations.
func LdpcHfWorkspaceBytes(p LdpcHfParams) (int, error) {
	res := C.bobcat_go_ldpc_hf_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// LdpcHfEncode encodes an HF LDPC payload into codeword.
func (c *Context) LdpcHfEncode(p LdpcHfParams, data []byte, ws *Workspace, codeword []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(data) == 0 {
		return ErrInvalidArg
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
	inPtr, inBytes := byteSliceRaw(data)
	outPtr, outBytes := byteSliceRaw(codeword)
	err := checkStatus(C.bobcat_go_ldpc_hf_encode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(codeword)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// LdpcHfDecode performs verified soft-decision HF LDPC decoding.
func (c *Context) LdpcHfDecode(p LdpcHfParams, rx Rx, ws *Workspace, data []byte) (Result, error) {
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
	res := C.bobcat_go_ldpc_hf_decode(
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

// VaraHfWorkspaceBytes returns the workspace size in bytes required for open HF ARQ operations.
func VaraHfWorkspaceBytes(p VaraHfParams) (int, error) {
	res := C.bobcat_go_vara_hf_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// VaraHfStateBytes returns the persistent 64-byte-aligned state size for incremental redundancy.
func VaraHfStateBytes(p VaraHfParams) (int, error) {
	res := C.bobcat_go_vara_hf_state_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// varaStateOwner is the single private pointer-backed owner of an aligned,
// immovable bobcat_vara_state_t storage arena.
type varaStateOwner struct {
	mu      sync.Mutex
	storage unsafe.Pointer
	bytes   C.size_t
	handle  *C.bobcat_vara_state_t
	closed  bool
}

func (st *varaStateOwner) close() {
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
		C.free(st.storage)
		st.storage = nil
	}
	st.handle = nil
	st.bytes = 0
	runtime.SetFinalizer(st, nil)
}

func (st *varaStateOwner) ensureOpenLocked() error {
	if st.closed || st.storage == nil || st.handle == nil {
		return ErrBadState
	}
	return nil
}

// VaraState owns immovable 64-byte-aligned HF incremental-redundancy combining state.
type VaraState struct {
	state *varaStateOwner
}

// NewVaraState allocates aligned state storage and initializes a VaraState.
func NewVaraState(ctx *Context, p VaraHfParams) (*VaraState, error) {
	if ctx == nil || ctx.state == nil {
		return nil, ErrBadState
	}
	cst := ctx.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return nil, err
	}
	cP := p.toC()
	szRes := C.bobcat_go_vara_hf_state_bytes(cP)
	if err := checkStatus(szRes.status); err != nil {
		return nil, err
	}
	storage := C.bobcat_go_alloc_aligned(C.bobcat_workspace_alignment(), szRes.bytes)
	if storage == nil {
		return nil, ErrInternal
	}
	var handle *C.bobcat_vara_state_t
	if err := checkStatus(C.bobcat_go_vara_hf_init(cst.raw, cP, storage, szRes.bytes, &handle)); err != nil {
		C.free(storage)
		return nil, err
	}
	st := &varaStateOwner{storage: storage, bytes: szRes.bytes, handle: handle}
	runtime.SetFinalizer(st, (*varaStateOwner).close)
	return &VaraState{state: st}, nil
}

// Close releases the aligned combining state storage. Safe to call repeatedly.
func (v *VaraState) Close() {
	if v == nil || v.state == nil {
		return
	}
	v.state.close()
}

// VaraHfQrn computes impulsive-noise-scaled Q8 LLRs from Q12 residuals and matched observations.
func (c *Context) VaraHfQrn(
	p QrnParams,
	residualsQ12 []int16,
	matchedQ12 []int16,
	varianceQ24 []uint32,
	llrsQ8 []int16,
) error {
	if c == nil || c.state == nil {
		return ErrBadState
	}
	if len(residualsQ12) == 0 || len(matchedQ12) == 0 {
		return ErrInvalidArg
	}
	if len(varianceQ24) == 0 || len(llrsQ8) == 0 {
		return ErrBufferTooSmall
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	resPtr, resBytes := int16SliceRaw(residualsQ12)
	matPtr, matBytes := int16SliceRaw(matchedQ12)
	varPtr, varBytes := uint32SliceRaw(varianceQ24)
	llrPtr, llrBytes := int16SliceRaw(llrsQ8)
	err := checkStatus(C.bobcat_go_vara_hf_qrn(
		cst.raw, p.toC(), resPtr, resBytes, matPtr, matBytes, varPtr, varBytes, llrPtr, llrBytes,
	))
	runtime.KeepAlive(residualsQ12)
	runtime.KeepAlive(matchedQ12)
	runtime.KeepAlive(varianceQ24)
	runtime.KeepAlive(llrsQ8)
	runtime.KeepAlive(cst)
	return err
}

// VaraHfControlEncode encodes an open HF control frame for the given round.
func (c *Context) VaraHfControlEncode(p VaraHfParams, round Round, ws *Workspace, coded []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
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
	outPtr, outBytes := byteSliceRaw(coded)
	err := checkStatus(C.bobcat_go_vara_hf_control_encode(
		cst.raw, p.toC(), round.toC(), wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(coded)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// VaraHfControlDecode decodes a verified open HF control frame.
func (c *Context) VaraHfControlDecode(p VaraHfParams, rx Rx, ws *Workspace) (Round, Result, error) {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return Round{}, Result{}, ErrBadState
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || dataCount == 0 {
		return Round{}, Result{}, ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return Round{}, Result{}, ErrInvalidArg
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return Round{}, Result{}, err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return Round{}, Result{}, err
	}
	res := C.bobcat_go_vara_hf_control_decode(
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
		return Round{}, Result{}, err
	}
	return roundFromC(res.round), resultFromC(res.result), nil
}

// VaraHfEncode encodes one incremental-redundancy transmission round.
func (c *Context) VaraHfEncode(
	p VaraHfParams,
	round Round,
	data []byte,
	ws *Workspace,
	transmitted []byte,
) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(data) == 0 {
		return ErrInvalidArg
	}
	if len(transmitted) == 0 {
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
	outPtr, outBytes := byteSliceRaw(transmitted)
	err := checkStatus(C.bobcat_go_vara_hf_encode(
		cst.raw, p.toC(), round.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(data)
	runtime.KeepAlive(transmitted)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// VaraHfCombine combines a received round transactionally into state.
func (c *Context) VaraHfCombine(state *VaraState, round Round, rx Rx, ws *Workspace) error {
	if c == nil || c.state == nil || state == nil || state.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	dataPtr, dataCount, dataWidth, err := rx.Data.raw()
	if err != nil || dataCount == 0 {
		return ErrInvalidArg
	}
	refPtr, refCount, refWidth, err := rx.Reference.raw()
	if err != nil {
		return ErrInvalidArg
	}
	cst := c.state
	cst.mu.RLock()
	defer cst.mu.RUnlock()
	defer runtime.KeepAlive(cst)
	if err := cst.ensureOpenRLocked(); err != nil {
		return err
	}
	vst := state.state
	vst.mu.Lock()
	defer vst.mu.Unlock()
	defer runtime.KeepAlive(vst)
	if err := vst.ensureOpenLocked(); err != nil {
		return err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return err
	}
	err = checkStatus(C.bobcat_go_vara_hf_combine(
		cst.raw, vst.handle, round.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		wst.ptr, wst.bytes,
	))
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(cst)
	runtime.KeepAlive(vst)
	runtime.KeepAlive(wst)
	return err
}

// VaraHfDecode attempts verified decoding of accumulated incremental-redundancy state.
func (c *Context) VaraHfDecode(state *VaraState, ws *Workspace, data []byte) (Result, error) {
	if c == nil || c.state == nil || state == nil || state.state == nil || ws == nil || ws.state == nil {
		return Result{}, ErrBadState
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
	vst := state.state
	vst.mu.Lock()
	defer vst.mu.Unlock()
	defer runtime.KeepAlive(vst)
	if err := vst.ensureOpenLocked(); err != nil {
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
	res := C.bobcat_go_vara_hf_decode(
		cst.raw, vst.handle, wst.ptr, wst.bytes, outPtr, outBytes,
	)
	runtime.KeepAlive(data)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(vst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return Result{}, err
	}
	return resultFromC(res.result), nil
}

// VaraHfAck emits a verified ACK frame tied to an independent trusted payload reference.
func (c *Context) VaraHfAck(state *VaraState, trustedPayload []byte, ws *Workspace, coded []byte) error {
	if c == nil || c.state == nil || state == nil || state.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(trustedPayload) == 0 {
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
	vst := state.state
	vst.mu.Lock()
	defer vst.mu.Unlock()
	defer runtime.KeepAlive(vst)
	if err := vst.ensureOpenLocked(); err != nil {
		return err
	}
	wst := ws.state
	wst.mu.Lock()
	defer wst.mu.Unlock()
	defer runtime.KeepAlive(wst)
	if err := wst.ensureOpenLocked(); err != nil {
		return err
	}
	inPtr, inBytes := byteSliceRaw(trustedPayload)
	outPtr, outBytes := byteSliceRaw(coded)
	err := checkStatus(C.bobcat_go_vara_hf_ack(
		cst.raw, vst.handle, inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(trustedPayload)
	runtime.KeepAlive(coded)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(vst)
	runtime.KeepAlive(wst)
	return err
}

// AdsbWorkspaceBytes returns the workspace size in bytes required for experimental ADS-B decoding.
func AdsbWorkspaceBytes(p AdsbParams) (int, error) {
	res := C.bobcat_go_adsb_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// AdsbDecode performs experimental ADS-B decoding (requires FlagExperimentalADSB on both ctx and p).
func (c *Context) AdsbDecode(
	p AdsbParams,
	rx Rx,
	sumsQ12 []int16,
	ws *Workspace,
	frame []byte,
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
	if len(sumsQ12) == 0 {
		return Result{}, ErrInvalidArg
	}
	if len(frame) == 0 {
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
	sumsPtr, sumsBytes := int16SliceRaw(sumsQ12)
	outPtr, outBytes := byteSliceRaw(frame)
	res := C.bobcat_go_adsb_decode(
		cst.raw, p.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		sumsPtr, sumsBytes,
		wst.ptr, wst.bytes, outPtr, outBytes,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(sumsQ12)
	runtime.KeepAlive(frame)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return Result{}, err
	}
	return resultFromC(res.result), nil
}

// BleWorkspaceBytes returns the workspace size in bytes required for BLE Coded PHY operations.
func BleWorkspaceBytes(p BleParams) (int, error) {
	res := C.bobcat_go_ble_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// BleEncode encodes a BLE Coded PHY PDU into spread chips.
func (c *Context) BleEncode(p BleParams, pdu []byte, ws *Workspace, chips []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(pdu) == 0 {
		return ErrInvalidArg
	}
	if len(chips) == 0 {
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
	inPtr, inBytes := byteSliceRaw(pdu)
	outPtr, outBytes := byteSliceRaw(chips)
	err := checkStatus(C.bobcat_go_ble_encode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(pdu)
	runtime.KeepAlive(chips)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// BleDecode performs verified soft-decision BLE Coded PHY decoding.
func (c *Context) BleDecode(p BleParams, rx Rx, ws *Workspace, pdu []byte) (Result, error) {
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
	if len(pdu) == 0 {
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
	outPtr, outBytes := byteSliceRaw(pdu)
	res := C.bobcat_go_ble_decode(
		cst.raw, p.toC(), rx.Policy.toC(),
		dataPtr, dataCount, dataWidth,
		refPtr, refCount, refWidth,
		wst.ptr, wst.bytes, outPtr, outBytes,
	)
	rx.Data.keepAlive()
	rx.Reference.keepAlive()
	runtime.KeepAlive(pdu)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	if err := checkStatus(res.status); err != nil {
		return Result{}, err
	}
	return resultFromC(res.result), nil
}

// RfidWorkspaceBytes returns the workspace size in bytes required for RFID Gen2 decoding.
func RfidWorkspaceBytes(p RfidParams) (int, error) {
	res := C.bobcat_go_rfid_workspace_bytes(p.toC())
	if err := checkStatus(res.status); err != nil {
		return 0, err
	}
	return checkedSizeToInt(res.bytes)
}

// RfidDecode performs verified soft-decision UHF RFID Gen2 EPC/Query decoding.
func (c *Context) RfidDecode(p RfidParams, rx Rx, ws *Workspace, data []byte) (Result, error) {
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
	res := C.bobcat_go_rfid_decode(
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


// AdsbEncode generates Mode-S CRC-24 parity onto a 4-byte (56-bit DF11 -> 7 B) or 11-byte (112-bit DF17/DF18 -> 14 B) payload.
func (c *Context) AdsbEncode(p AdsbParams, payload []byte, ws *Workspace, frame []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(payload) == 0 {
		return ErrInvalidArg
	}
	if len(frame) == 0 {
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
	inPtr, inBytes := byteSliceRaw(payload)
	outPtr, outBytes := byteSliceRaw(frame)
	err := checkStatus(C.bobcat_go_adsb_encode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(payload)
	runtime.KeepAlive(frame)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}

// RfidEncode encodes an EPC Gen2 Query (3 B -> 3 B CRC-5) or EPC (14 B -> 32 B CRC-16 + FM0/Miller half-symbols) frame.
func (c *Context) RfidEncode(p RfidParams, payload []byte, ws *Workspace, coded []byte) error {
	if c == nil || c.state == nil || ws == nil || ws.state == nil {
		return ErrBadState
	}
	if len(payload) == 0 {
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
	inPtr, inBytes := byteSliceRaw(payload)
	outPtr, outBytes := byteSliceRaw(coded)
	err := checkStatus(C.bobcat_go_rfid_encode(
		cst.raw, p.toC(), inPtr, inBytes, wst.ptr, wst.bytes, outPtr, outBytes,
	))
	runtime.KeepAlive(payload)
	runtime.KeepAlive(coded)
	runtime.KeepAlive(cst)
	runtime.KeepAlive(wst)
	return err
}
