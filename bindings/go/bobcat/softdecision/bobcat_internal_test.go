package softdecision

import (
	"testing"
	"unsafe"
)

func TestAlignedStorageAndZeroAllocHotPath(t *testing.T) {
	ctx, err := NewContext(ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	if uintptr(unsafe.Pointer(ctx.state.raw))%64 != 0 {
		t.Fatalf("context raw pointer not 64-byte aligned: %p", ctx.state.raw)
	}

	ws, err := NewWorkspace(4096)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()
	if uintptr(ws.state.ptr)%64 != 0 {
		t.Fatalf("workspace pointer not 64-byte aligned: %p", ws.state.ptr)
	}

	if err := ws.Ensure(131072); err != nil {
		t.Fatal(err)
	}
	if ws.Len() != 131072 || uintptr(ws.state.ptr)%64 != 0 {
		t.Fatalf("resized workspace not 64-byte aligned: len=%d ptr=%p", ws.Len(), ws.state.ptr)
	}

	// Ensure(smaller) must be a zero-alloc no-op
	oldPtr := ws.state.ptr
	if allocs := testing.AllocsPerRun(20, func() {
		if err := ws.Ensure(65536); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 allocs on Workspace.Ensure no-op, got %v", allocs)
	}
	if ws.state.ptr != oldPtr {
		t.Fatalf("Workspace.Ensure reallocated unnecessarily")
	}

	pol := NewVerifyPolicy()
	pol.OddsBits = 8

	// 1. M17 Turyn Golay soft decode: 0 Go allocations/run
	gp := GolayShortParams{Profile: ShortM17, Algorithm: ShortML}
	gWS, err := GolayShortWorkspaceBytes(gp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(gWS); err != nil {
		t.Fatal(err)
	}
	gMsg := []byte{0xA5, 0xC0}
	gCW := make([]byte, 3)
	if err := ctx.GolayShortEncode(gp, gMsg, ws, gCW); err != nil {
		t.Fatal(err)
	}
	gLLR := make([]int16, 24)
	for i := 0; i < 24; i++ {
		if ((gCW[i>>3] >> uint(7-(i&7))) & 1) == 0 {
			gLLR[i] = 1800
		} else {
			gLLR[i] = -1800
		}
	}
	gRef := make([]int16, 64)
	for i := range gRef {
		gRef[i] = 1800
	}
	gOut := make([]byte, 2)
	gRx := Rx{Policy: pol, Data: LLRInt16(gLLR), Reference: LLRInt16(gRef)}
	if allocs := testing.AllocsPerRun(50, func() {
		if _, err := ctx.GolayShortDecodeSoft(gp, gRx, ws, gOut); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for GolayShortDecodeSoft, got %v", allocs)
	}

	// 2. RS(26,9) hard decode + Plan encode/decode/decodeSoftOne: 0 Go allocations/run
	rsP := Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: BasisPoly, SoftMode: RsGrayChase2}
	rsWS, err := Rs1bWorkspaceBytes(rsP, 1)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(rsWS); err != nil {
		t.Fatal(err)
	}
	rsMsg := []byte{1, 2, 3, 4, 5, 6, 7, 8, 9}
	rsCW := make([]byte, 26)
	if err := ctx.Rs1bEncode(rsP, 1, rsMsg, ws, rsCW); err != nil {
		t.Fatal(err)
	}
	rsOut := make([]byte, 26)
	rsReps := make([]HardResult, 1)
	if err := ctx.Rs1bDecode(rsP, 1, rsCW, nil, ws, rsOut, rsReps); err != nil {
		t.Fatal(err)
	}
	if allocs := testing.AllocsPerRun(50, func() {
		if err := ctx.Rs1bDecode(rsP, 1, rsCW, nil, ws, rsOut, rsReps); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for Rs1bDecode, got %v", allocs)
	}

	rsPlan, err := ctx.NewPlanRs1b(rsP, 1)
	if err != nil {
		t.Fatal(err)
	}
	defer rsPlan.Close()
	if err := ws.Ensure(rsPlan.Geometry().WorkspaceBytes); err != nil {
		t.Fatal(err)
	}
	rsLLR1 := make([]int16, 26*8)
	for i := range rsLLR1 {
		if ((rsCW[i>>3] >> uint(7-(i&7))) & 1) == 0 {
			rsLLR1[i] = 4096
		} else {
			rsLLR1[i] = -4096
		}
	}
	rsRx1 := Rx{Policy: pol, Data: LLRInt16(rsLLR1)}
	if allocs := testing.AllocsPerRun(50, func() {
		if err := rsPlan.Encode(rsMsg, ws, rsCW); err != nil {
			panic(err)
		}
		if err := rsPlan.Decode(rsCW, nil, ws, rsOut, rsReps); err != nil {
			panic(err)
		}
		if _, err := rsPlan.DecodeSoftOne(rsRx1, nil, ws, rsOut); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for Plan Encode/Decode/DecodeSoftOne, got %v", allocs)
	}

	rsSoftP := Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: BasisPoly, SoftMode: RsGmdChase}
	rsSoftWS64, err := Rs1bWorkspaceBytes(rsSoftP, 64)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(rsSoftWS64); err != nil {
		t.Fatal(err)
	}
	rsMsg64 := make([]byte, 64*9)
	for i := range rsMsg64 {
		rsMsg64[i] = byte(i*19 + 5)
	}
	rsCW64 := make([]byte, 64*26)
	if err := ctx.Rs1bEncode(rsSoftP, 64, rsMsg64, ws, rsCW64); err != nil {
		t.Fatal(err)
	}
	rsLLR64 := make([]int16, 64*26*8)
	for i := 0; i < len(rsLLR64); i++ {
		if ((rsCW64[i>>3] >> uint(7-(i&7))) & 1) == 0 {
			rsLLR64[i] = 4608
		} else {
			rsLLR64[i] = -4608
		}
	}
	rsPol64 := NewVerifyPolicy()
	rsPol64.OddsBits = 8
	rsPol64.Looks = 64
	rsRx64 := Rx{Policy: rsPol64, Data: LLRInt16(rsLLR64)}
	rsOut64 := make([]byte, 64*26)
	rsReps64 := make([]SoftResult, 64)
	if allocs := testing.AllocsPerRun(20, func() {
		if err := ctx.Rs1bDecodeSoft(rsSoftP, rsRx64, 64, nil, ws, rsOut64, rsReps64); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for Rs1bDecodeSoft(words=64), got %v", allocs)
	}

	// 3. eBCH(128,64) OSD-2 decode: 0 Go allocations/run
	op := OsdParams{Profile: OsdEBCH128, Order: 2, Flags: OsdFlagDminTail}
	oWS, err := OsdWorkspaceBytes(op)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(oWS); err != nil {
		t.Fatal(err)
	}
	oMsg := []byte{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF}
	oCW := make([]byte, 16)
	if err := ctx.OsdEncode(op, oMsg, ws, oCW); err != nil {
		t.Fatal(err)
	}
	oLLR := make([]int16, 128)
	for i := 0; i < 128; i++ {
		if ((oCW[i>>3] >> uint(7-(i&7))) & 1) == 0 {
			oLLR[i] = 2560
		} else {
			oLLR[i] = -2560
		}
	}
	oRef := make([]int16, 32)
	for i := range oRef {
		oRef[i] = 2560
	}
	oOut := make([]byte, 8)
	oRx := Rx{Policy: pol, Data: LLRInt16(oLLR), Reference: LLRInt16(oRef)}
	if allocs := testing.AllocsPerRun(20, func() {
		if _, err := ctx.OsdDecode(op, oRx, ws, oOut); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for OsdDecode, got %v", allocs)
	}

	// 4. K=9 Tail-Biting WAVA decode: 0 Go allocations/run
	wp := ViterbiWavaParams{
		Constraint:  9,
		DataBits:    64,
		G0:          0x1AF,
		G1:          0x11D,
		Termination: TailBiting,
		Puncture:    1,
		Period:      1,
		List:        1,
		Profile:     TrellisRaw,
	}
	wWS, err := ViterbiWavaWorkspaceBytes(wp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(wWS); err != nil {
		t.Fatal(err)
	}
	wMsg := []byte{0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE}
	wCoded := make([]byte, 16)
	if err := ctx.ViterbiWavaEncode(wp, wMsg, ws, wCoded); err != nil {
		t.Fatal(err)
	}
	wLLR := make([]int16, 128)
	for i := 0; i < 128; i++ {
		if ((wCoded[i>>3] >> uint(7-(i&7))) & 1) == 0 {
			wLLR[i] = 2400
		} else {
			wLLR[i] = -2400
		}
	}
	wOut := make([]byte, 8)
	wRx := Rx{Policy: pol, Data: LLRInt16(wLLR)}
	if allocs := testing.AllocsPerRun(20, func() {
		if _, err := ctx.ViterbiWavaDecode(wp, wRx, ws, wOut); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for ViterbiWavaDecode, got %v", allocs)
	}

	// 5. Standalone Verify: 0 Go allocations/run
	vPol := NewVerifyPolicy()
	vPol.OddsBits = 19
	vPol.Looks = 1
	vEv := Evidence{Flags: VerifyFlagComplete, OmittedHi: LogZero, ReferenceLo: 1310720}
	vCands := []Candidate{
		{LogMassLo: 0, LogMassHi: 0, Index: 0, Checked: CheckReencode},
		{LogMassLo: -1310720, LogMassHi: -1310720, Index: 1, Checked: CheckReencode},
	}
	if _, err := ctx.Verify(vPol, vEv, vCands, ws); err != nil {
		t.Fatal(err)
	}
	if allocs := testing.AllocsPerRun(50, func() {
		if _, err := ctx.Verify(vPol, vEv, vCands, ws); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for Verify, got %v", allocs)
	}

	// 6. M3-A & M3-B steady-state hot paths (LdpcHf, VaraHf QRN/Decode/Ack, Adsb, Ble, Rfid): 0 Go allocations/run
	vp := VaraHfParams{K: 128, Rate: Rate7_8, Control: ControlWAVA, Session: 0x1234, Sequence: 0x5678}
	vWS, err := VaraHfWorkspaceBytes(vp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(vWS); err != nil {
		t.Fatal(err)
	}
	qp := QrnParams{Symbols: 16, Tones: 32, Pilots: 9, FloorQ24: 65536, NominalQ24: 16777216}
	qRes := make([]int16, 144)
	qMat := make([]int16, 512)
	qVar := make([]uint32, 16)
	qLLR := make([]int16, 512)
	for i := range qMat {
		qMat[i] = 2400
	}
	if allocs := testing.AllocsPerRun(50, func() {
		if err := ctx.VaraHfQrn(qp, qRes, qMat, qVar, qLLR); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for VaraHfQrn, got %v", allocs)
	}

	rfidQP := RfidParams{Profile: RfidQuery}
	rfidLLR := make([]int16, 22)
	q22 := []byte{0x80, 0x00, 0x40}
	for i := 0; i < 22; i++ {
		if ((q22[i>>3] >> uint(7-(i&7))) & 1) != 0 {
			rfidLLR[i] = -3200
		} else {
			rfidLLR[i] = 3200
		}
	}
	rfidRef := make([]int16, 16)
	for i := range rfidRef {
		rfidRef[i] = 3200
	}
	rfidPol := NewVerifyPolicy()
	rfidPol.FaBits = 20
	rfidPol.OddsBits = 10
	rfidPol.Looks = 1
	rfidRx := Rx{Policy: rfidPol, Data: LLRInt16(rfidLLR), Reference: LLRInt16(rfidRef)}
	rfidOut := make([]byte, 3)
	if allocs := testing.AllocsPerRun(50, func() {
		if _, err := ctx.RfidDecode(rfidQP, rfidRx, ws, rfidOut); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for RfidDecode, got %v", allocs)
	}

	acc16 := make([]int16, 48)
	frm8 := make([]int8, 48)
	msk8 := make([]byte, 48)
	fin8 := make([]int8, 48)
	qrEncP := GolayShortParams{Profile: ShortQrFormat, Algorithm: ShortML, Copies: 2}
	qrEncIn := []byte{5 << 3}
	qrEncOut := make([]byte, 4)
	rfidPay := []byte{0x80, 0x00, 0x00}
	rfidEncOut := make([]byte, 3)
	ctxExp, err := NewContext(ISAAuto, FlagExperimentalADSB)
	if err != nil {
		t.Fatal(err)
	}
	defer ctxExp.Close()
	adsbP := AdsbParams{Flags: FlagExperimentalADSB, KnownAddress: NoIndex, BurstStart: NoIndex}
	adsbPay := []byte{0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC}
	adsbEncOut := make([]byte, 14)
	gBatchLLR := make([]int16, 4*24)
	copy(gBatchLLR[3*24:], gLLR)
	gBatchRx := Rx{Policy: pol, Data: LLRInt16(gBatchLLR), Reference: LLRInt16(gRef)}
	if err := ws.Ensure(gWS); err != nil {
		t.Fatal(err)
	}
	lookReps4 := make([]ShortLook, 4)
	nativeBefore := nativeAllocCountForTest()
	gRejLLR := make([]int16, 4*24)
	gRejRef := make([]int16, 16)
	gRejRx := Rx{Policy: pol, Data: LLRInt16(gRejLLR), Reference: LLRInt16(gRejRef)}
	gRejRx1 := Rx{Policy: pol, Data: LLRInt16(gRejLLR[:24]), Reference: LLRInt16(gRejRef)}
	if allocs := testing.AllocsPerRun(50, func() {
		if err := ctx.LlrAccumulate(acc16, frm8, msk8, 2); err != nil {
			panic(err)
		}
		if err := ctx.LlrFinalizeInt8(acc16, fin8); err != nil {
			panic(err)
		}
		if err := ctx.GolayShortEncode(qrEncP, qrEncIn, ws, qrEncOut); err != nil {
			panic(err)
		}
		if err := ctx.RfidEncode(rfidQP, rfidPay, ws, rfidEncOut); err != nil {
			panic(err)
		}
		if err := ctxExp.AdsbEncode(adsbP, adsbPay, ws, adsbEncOut); err != nil {
			panic(err)
		}
		if _, err := ctx.ShortDecodeBatch(gp, gBatchRx, 4, ws, gOut, nil); err != nil {
			panic(err)
		}
		if _, err := ctx.ShortDecodeBatch(gp, gBatchRx, 4, ws, gOut, lookReps4); err != nil {
			panic(err)
		}
		if _, err := ctx.ShortDecodeBatch(gp, gRejRx, 4, ws, gOut, nil); err != ErrRejectedUnverified {
			panic(err)
		}
		if _, err := ctx.ShortDecodeBatch(gp, gRejRx, 4, ws, gOut, lookReps4); err != ErrRejectedUnverified {
			panic(err)
		}
		if _, err := ctx.GolayShortDecodeSoft(gp, gRejRx1, ws, gOut); err != ErrRejectedUnverified {
			panic(err)
		}
		if _, err := ws.SoftDiag(); err != nil {
			panic(err)
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run for optical/encoder/SoftDiag hot paths, got %v", allocs)
	}
	nativeAfter := nativeAllocCountForTest()
	if nativeAfter != nativeBefore {
		t.Fatalf("expected 0 native C allocations on hot-path ShortDecodeBatch with lookReports, got delta=%d", nativeAfter-nativeBefore)
	}
}


func TestHardDiagOversizedDestinationZeroNativeAlloc(t *testing.T) {
	ctx, err := NewContext(ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	rsP := Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: BasisPoly}
	plan, err := ctx.NewPlanRs1b(rsP, 2)
	if err != nil {
		t.Fatal(err)
	}
	defer plan.Close()

	ws, err := plan.NewWorkspace()
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	msg := make([]byte, 18)
	cw := make([]byte, 52)
	if err := plan.Encode(msg, ws, cw); err != nil {
		t.Fatal(err)
	}
	bad := make([]byte, 52)
	copy(bad, cw)
	for i := 0; i < 10; i++ {
		bad[26+i] ^= 0xFF
	}
	out := make([]byte, 52)
	reps := make([]HardResult, 2)
	if err := plan.Decode(bad, nil, ws, out, reps); err != ErrUncorrectable {
		t.Fatalf("expected ErrUncorrectable, got %v", err)
	}

	oversized := make([]HardResult, MaxWords+256)
	beforeNative := nativeAllocCountForTest()
	n, err := ws.HardDiag(oversized)
	afterNative := nativeAllocCountForTest()
	if err != nil || n != 2 {
		t.Fatalf("HardDiag(oversized) failed: n=%d err=%v", n, err)
	}
	if afterNative != beforeNative {
		t.Fatalf("expected 0 native C allocations on oversized HardDiag, got delta=%d", afterNative-beforeNative)
	}
	if oversized[1].Status != StatusUncorrectable || oversized[1].FailingWordIndex != 1 {
		t.Fatalf("unexpected oversized HardDiag[1]: %+v", oversized[1])
	}
	if allocs := testing.AllocsPerRun(25, func() {
		cnt, dErr := ws.HardDiag(oversized)
		if dErr != nil || cnt != 2 {
			panic("HardDiag failed")
		}
	}); allocs != 0 {
		t.Fatalf("expected 0 Go allocs on oversized HardDiag, got %v", allocs)
	}
}
