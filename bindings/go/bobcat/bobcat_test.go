package bobcat_test

import (
	"bytes"
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"runtime"
	"sync"
	"unsafe"
	"time"
	"sync/atomic"
	"testing"

	"github.com/catid/bobcat/bindings/go/bobcat"
)

func getBitMSB(buf []byte, idx int) byte {
	return (buf[idx>>3] >> uint(7-(idx&7))) & 1
}

func encodeBitsToLLR16(cw []byte, nBits int, mag int16) []int16 {
	llrs := make([]int16, nBits)
	for i := 0; i < nBits; i++ {
		if getBitMSB(cw, i) == 0 {
			llrs[i] = mag
		} else {
			llrs[i] = -mag
		}
	}
	return llrs
}

func fillSentinel(b []byte, v byte) {
	for i := range b {
		b[i] = v
	}
}

func allBytesEqual(b []byte, v byte) bool {
	for _, x := range b {
		if x != v {
			return false
		}
	}
	return true
}

func TestVersionISAContextAndQuantizeKAT(t *testing.T) {
	if got := bobcat.VersionString(); got != "2.0.0" {
		t.Fatalf("VersionString = %q, want 2.0.0", got)
	}
	if got := bobcat.ABIVersion(); got != bobcat.ABIVersionConst {
		t.Fatalf("ABIVersion = %#x, want %#x", got, bobcat.ABIVersionConst)
	}
	if got := bobcat.WorkspaceAlignment(); got != 64 {
		t.Fatalf("WorkspaceAlignment = %d, want 64", got)
	}
	if got := bobcat.StatusString(bobcat.StatusOK); got != "BOBCAT_OK" {
		t.Fatalf("StatusString(OK) = %q", got)
	}
	if got := bobcat.ISAName(bobcat.ISAScalar); got != "Scalar" {
		t.Fatalf("ISAName(Scalar) = %q", got)
	}
	det := bobcat.DetectedISA()
	if det < bobcat.ISAScalar || det > bobcat.ISAWASMSIMD128 {
		t.Fatalf("unexpected DetectedISA = %d", det)
	}

	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()
	if ctx.ActiveISA() != det || ctx.RequestedISA() != bobcat.ISAAuto || ctx.Flags() != 0 {
		t.Fatalf("unexpected context metadata: active=%d req=%d flags=%d", ctx.ActiveISA(), ctx.RequestedISA(), ctx.Flags())
	}

	// Exact M0 quantizer KAT fixtures from tests/test_c99_abi.c
	pol := bobcat.NewVerifyPolicy()
	ch := bobcat.NewChannelModel()
	if pol.LLRScaleQ16 != 65536 || ch.Sigma2Q20 != 524288 || pol.EsN0Q20 != 0 || pol.FaBits != 20 {
		t.Fatalf("unexpected default VerifyPolicy/ChannelModel: %+v / %+v", pol, ch)
	}
	q12In := []int16{0, 256, 4096, -4096, 32767, -32768}
	expW8 := []int8{0, 3, 46, -46, 127, -127}
	expW16 := []int16{0, 92, 1477, -1477, 11818, -11819}

	gotW8 := make([]int8, len(q12In))
	if err := ctx.QuantizeInt8(ch, q12In, gotW8); err != nil {
		t.Fatal(err)
	}
	for i := range expW8 {
		if gotW8[i] != expW8[i] {
			t.Fatalf("QuantizeInt8[%d] = %d, want %d", i, gotW8[i], expW8[i])
		}
	}

	gotW16 := make([]int16, len(q12In))
	if err := ctx.QuantizeInt16(ch, q12In, gotW16); err != nil {
		t.Fatal(err)
	}
	for i := range expW16 {
		if gotW16[i] != expW16[i] {
			t.Fatalf("QuantizeInt16[%d] = %d, want %d", i, gotW16[i], expW16[i])
		}
	}
}

func TestVerifyPosteriorFixturesAndNullRejection(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	wsBytes, err := bobcat.VerifyWorkspaceBytes(2)
	if err != nil {
		t.Fatal(err)
	}
	ws, err := bobcat.NewWorkspace(wsBytes)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	pol := bobcat.NewVerifyPolicy()
	ev := bobcat.Evidence{
		Flags:       bobcat.VerifyFlagComplete,
		OmittedHi:   bobcat.LogZero,
		ReferenceLo: 1310720, // +20 bits in Q16
	}
	cands := []bobcat.Candidate{
		{
			LogMassLo: 0,
			LogMassHi: 0,
			Index:     0,
			Checked:   bobcat.CheckReencode,
		},
		{
			LogMassLo: -1310720,
			LogMassHi: -1310720,
			Index:     1,
			Checked:   bobcat.CheckReencode,
		},
	}

	// Fixture 1: odds_bits = 19, looks = 1 -> accepted
	pol.OddsBits = 19
	pol.Looks = 1
	vr, err := ctx.Verify(pol, ev, cands, ws)
	if err != nil {
		t.Fatal(err)
	}
	if !vr.Accepted || vr.Winner != 0 || vr.LogPostRatio != 1245184 || vr.PfaBoundLog2 != -20 || vr.Flags != 63 {
		t.Fatalf("Fixture 1 mismatch: %+v", vr)
	}

	// Fixture 2: odds_bits = 20 -> clears FORNEY_PASS, rejected
	pol.OddsBits = 20
	vr, err = ctx.Verify(pol, ev, cands, ws)
	if err != nil {
		t.Fatal(err)
	}
	if vr.Accepted || (vr.Flags&bobcat.VerifyFlagForneyPass) != 0 || vr.Flags != 59 {
		t.Fatalf("Fixture 2 mismatch: %+v", vr)
	}

	// Fixture 3: odds_bits = 19, looks = 2 -> clears NP_PASS, rejected
	pol.OddsBits = 19
	pol.Looks = 2
	vr, err = ctx.Verify(pol, ev, cands, ws)
	if err != nil {
		t.Fatal(err)
	}
	if vr.Accepted || (vr.Flags&bobcat.VerifyFlagNPPass) != 0 || vr.Flags != 61 {
		t.Fatalf("Fixture 3 mismatch: %+v", vr)
	}

	// Null / zero-evidence rejection
	nullEv := bobcat.Evidence{Flags: bobcat.VerifyFlagComplete, OmittedHi: bobcat.LogZero, ReferenceLo: 0}
	nullCands := []bobcat.Candidate{
		{LogMassLo: 0, LogMassHi: 0, Index: 0, Checked: pol.RequiredChecks},
		{LogMassLo: 0, LogMassHi: 0, Index: 1, Checked: pol.RequiredChecks},
	}
	pol.Looks = 1
	vr, err = ctx.Verify(pol, nullEv, nullCands, ws)
	if err != nil {
		t.Fatal(err)
	}
	if vr.Accepted {
		t.Fatalf("expected null rejection, got %+v", vr)
	}
}

func TestRs1bAndQrHeaderRoundtrip(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	// QR RS(26,9) batch hard + soft decode
	p := bobcat.Rs1bParams{
		N:          26,
		K:          9,
		Polynomial: 0x11D,
		FCR:        0,
		Prim:       1,
		Basis:      bobcat.BasisPoly,
		SoftMode:   bobcat.RsGmdChase,
	}
	wsBytes, err := bobcat.Rs1bWorkspaceBytes(p, 4)
	if err != nil {
		t.Fatal(err)
	}
	ws, err := bobcat.NewWorkspace(wsBytes)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	msgs := make([]byte, 4*9)
	for i := range msgs {
		msgs[i] = byte(0x21 + i*7)
	}
	cws := make([]byte, 4*26)
	if err := ctx.Rs1bEncode(p, 4, msgs, ws, cws); err != nil {
		t.Fatal(err)
	}

	rxBytes := append([]byte(nil), cws...)
	for w := 0; w < 4; w++ {
		for e := 0; e < 8; e++ {
			rxBytes[w*26+e*3] ^= byte(0xA0 + w + e)
		}
	}
	decOut := make([]byte, 4*26)
	reps := make([]bobcat.HardResult, 4)
	if err := ctx.Rs1bDecode(p, 4, rxBytes, nil, ws, decOut, reps); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(decOut, cws) {
		t.Fatalf("RS(26,9) batch hard decode mismatch")
	}
	for w := 0; w < 4; w++ {
		if reps[w].Corrected != 8 {
			t.Fatalf("word %d corrected = %d, want 8", w, reps[w].Corrected)
		}
	}

	// Soft-decision GMD/Chase RS(26,9) (9 weak single-bit flips across 9 bytes > hard radius 8)
	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 8
	llrs := encodeBitsToLLR16(cws[:26], 26*8, 4096)
	for e := 0; e < 9; e++ {
		bitPos := (e*2 + 1) * 8
		weak := int16(16 + e*4)
		if llrs[bitPos] > 0 {
			llrs[bitPos] = -weak
		} else {
			llrs[bitPos] = weak
		}
	}
	softOut := make([]byte, 26)
	softRep := make([]bobcat.Result, 1)
	if err := ctx.Rs1bDecodeSoft(p, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(llrs)}, 1, nil, ws, softOut, softRep); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(softOut, cws[:26]) || !softRep[0].Verify.Accepted {
		t.Fatalf("RS(26,9) soft decode mismatch: rep=%+v", softRep[0])
	}

	// QR Format header via unified GolayShort (value 0 -> masked 15-bit codeword 0x5412, 2 copies)
	qp := bobcat.GolayShortParams{Profile: bobcat.ShortQrFormat, Algorithm: bobcat.ShortML, Copies: 2}
	qWS, err := bobcat.GolayShortWorkspaceBytes(qp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(qWS); err != nil {
		t.Fatal(err)
	}
	const wbits uint32 = 0x5412
	qLLR := make([]int16, 30)
	for copyIdx := 0; copyIdx < 2; copyIdx++ {
		for b := 0; b < 15; b++ {
			bit := (wbits >> uint(14-b)) & 1
			if bit == 0 {
				qLLR[copyIdx*15+b] = 1600
			} else {
				qLLR[copyIdx*15+b] = -1600
			}
		}
	}
	qLLR[2] = -qLLR[2] / 12
	qLLR[24] = -qLLR[24] / 12
	qOut := []byte{0xFF}
	qRep, err := ctx.GolayShortDecodeSoft(qp, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(qLLR)}, ws, qOut)
	if err != nil {
		t.Fatal(err)
	}
	if qOut[0] != 0 || !qRep.Verify.Accepted {
		t.Fatalf("GolayShortDecodeSoft(ShortQrFormat,Copies=2) got out=%x rep=%+v", qOut, qRep)
	}
}

func TestGolayShortViterbiMlseAndOsdRoundtrips(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	ws, err := bobcat.NewWorkspace(131072)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 8

	// 1. M17 Turyn Golay hard + soft
	gp := bobcat.GolayShortParams{Profile: bobcat.ShortM17, Algorithm: bobcat.ShortML}
	gWS, err := bobcat.GolayShortWorkspaceBytes(gp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(gWS); err != nil {
		t.Fatal(err)
	}
	gMsg := []byte{0xB7, 0xA0}
	gCW := make([]byte, 3)
	if err := ctx.GolayShortEncode(gp, gMsg, ws, gCW); err != nil {
		t.Fatal(err)
	}
	gHardRx := append([]byte(nil), gCW...)
	gHardRx[0] ^= 0x80
	gHardRx[1] ^= 0x04
	gHardRx[2] ^= 0x01
	gHardOut := make([]byte, 2)
	gHardRep, err := ctx.GolayShortDecode(gp, gHardRx, ws, gHardOut)
	if err != nil || !bytes.Equal(gHardOut, gMsg) || gHardRep.Corrected != 3 {
		t.Fatalf("M17 hard decode failed: err=%v rep=%+v", err, gHardRep)
	}
	gLLR := encodeBitsToLLR16(gCW, 24, 1800)
	gLLR[1] = -gLLR[1] / 4
	gLLR[11] = -gLLR[11] / 4
	gLLR[20] = -gLLR[20] / 4
	refLLR := make([]int16, 64)
	for i := range refLLR {
		refLLR[i] = 1800
	}
	gSoftOut := make([]byte, 2)
	gSoftRep, err := ctx.GolayShortDecodeSoft(gp, bobcat.Rx{
		Policy:    pol,
		Data:      bobcat.LLRInt16(gLLR),
		Reference: bobcat.LLRInt16(refLLR),
	}, ws, gSoftOut)
	if err != nil || !bytes.Equal(gSoftOut, gMsg) || !gSoftRep.Verify.Accepted {
		t.Fatalf("M17 soft decode failed: err=%v rep=%+v", err, gSoftRep)
	}

	// 2. K=9 WAVA tail-biting
	wp := bobcat.ViterbiWavaParams{
		Constraint:  9,
		DataBits:    64,
		G0:          0x1AF,
		G1:          0x11D,
		Termination: bobcat.TailBiting,
		Puncture:    1,
		Period:      1,
		List:        1,
		Profile:     bobcat.TrellisRaw,
	}
	wWS, err := bobcat.ViterbiWavaWorkspaceBytes(wp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(wWS); err != nil {
		t.Fatal(err)
	}
	wMsg := []byte{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88}
	wCoded := make([]byte, 16)
	if err := ctx.ViterbiWavaEncode(wp, wMsg, ws, wCoded); err != nil {
		t.Fatal(err)
	}
	wLLR := encodeBitsToLLR16(wCoded, 128, 2400)
	wLLR[12] = -wLLR[12] / 3
	wLLR[65] = -wLLR[65] / 3
	wDec := make([]byte, 8)
	wRep, err := ctx.ViterbiWavaDecode(wp, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(wLLR)}, ws, wDec)
	if err != nil || !bytes.Equal(wDec, wMsg) || !wRep.Verify.Accepted {
		t.Fatalf("K=9 WAVA decode failed: err=%v rep=%+v", err, wRep)
	}

	// 3. FM0 MLSE 128-bit
	mp := bobcat.MlseParams{
		LineCode:  bobcat.LineFM0,
		DataBits:  128,
		M:         1,
		List:      1,
		LastLevel: 1,
		LastBit:   0,
	}
	mMsg := []byte{
		0x30, 0x00, 0xE2, 0x80, 0x11, 0x60, 0x60, 0x00,
		0x02, 0x0B, 0x5A, 0x9C, 0xD3, 0x4E, 0x71, 0x19,
	}
	mLLR := make([]int16, 256)
	level := mp.LastLevel
	for bitIdx := 0; bitIdx < 128; bitIdx++ {
		b := uint32(getBitMSB(mMsg, bitIdx))
		a := level ^ 1
		d := a ^ (1 - b)
		level = d
		if a == 0 {
			mLLR[2*bitIdx] = 3600
		} else {
			mLLR[2*bitIdx] = -3600
		}
		if d == 0 {
			mLLR[2*bitIdx+1] = 3600
		} else {
			mLLR[2*bitIdx+1] = -3600
		}
	}
	mLLR[11] = -mLLR[11] / 6
	mLLR[74] = -mLLR[74] / 6
	mWS, err := bobcat.MlseWorkspaceBytes(mp)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(mWS); err != nil {
		t.Fatal(err)
	}
	mDec := make([]byte, 16)
	mRep, err := ctx.MlseDecode(mp, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(mLLR)}, ws, mDec)
	if err != nil || !bytes.Equal(mDec, mMsg) || !mRep.Verify.Accepted {
		t.Fatalf("FM0 MLSE decode failed: err=%v rep=%+v", err, mRep)
	}

	// 4. eBCH(128,64) OSD-2
	op := bobcat.OsdParams{
		Profile: bobcat.OsdEBCH128,
		Order:   2,
		N:       128,
		K:       64,
	}
	oWS, err := bobcat.OsdWorkspaceBytes(op)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(oWS); err != nil {
		t.Fatal(err)
	}
	oMsg := []byte{0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50}
	oCW := make([]byte, 16)
	if err := ctx.OsdEncode(op, oMsg, ws, oCW); err != nil {
		t.Fatal(err)
	}
	oLLR := encodeBitsToLLR16(oCW, 128, 2560)
	for _, pos := range []int{4, 21, 55, 79, 102, 123} {
		if oLLR[pos] > 0 {
			oLLR[pos] = -120
		} else {
			oLLR[pos] = 120
		}
	}
	oDec := make([]byte, 8)
	oRep, err := ctx.OsdDecode(op, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(oLLR)}, ws, oDec)
	if err != nil || !bytes.Equal(oDec, oMsg) || !oRep.Verify.Accepted {
		t.Fatalf("eBCH(128,64) OSD-2 failed: err=%v rep=%+v", err, oRep)
	}
}

func TestVTCNonMutationTruncatedSlicesAndNegativePaths(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	ws, err := bobcat.NewWorkspace(131072)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	tinyWS, err := bobcat.NewWorkspace(64)
	if err != nil {
		t.Fatal(err)
	}
	defer tinyWS.Close()

	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 20

	// 1. VTC non-mutation: zero-signal LLRs must reject cleanly and leave output 100% untouched (0xCC).
	zeroLLR := make([]int16, 128)
	osdOut := make([]byte, 8)
	fillSentinel(osdOut, 0xCC)
	_, err = ctx.OsdDecode(
		bobcat.OsdParams{Profile: bobcat.OsdEBCH128, Order: 1, N: 128, K: 64},
		bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(zeroLLR)},
		ws, osdOut,
	)
	if !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on zero-LLR OSD, got %v", err)
	}
	if !allBytesEqual(osdOut, 0xCC) {
		t.Fatalf("VTC violation: osdOut mutated on rejected decode")
	}

	gP := bobcat.GolayShortParams{Profile: bobcat.ShortM17, Algorithm: bobcat.ShortML}
	gWSNeed, err := bobcat.GolayShortWorkspaceBytes(gP)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(gWSNeed); err != nil {
		t.Fatal(err)
	}
	golayOut := make([]byte, 2)
	fillSentinel(golayOut, 0xCC)
	strongRef := make([]int8, 64)
	for i := range strongRef {
		strongRef[i] = 127
	}
	_, err = ctx.GolayShortDecodeSoft(
		gP,
		bobcat.Rx{Policy: pol, Data: bobcat.LLRInt8(make([]int8, 24)), Reference: bobcat.LLRInt8(strongRef)},
		ws, golayOut,
	)
	if !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on zero-LLR Golay, got %v", err)
	}
	if !allBytesEqual(golayOut, 0xCC) {
		t.Fatalf("VTC violation: golayOut mutated on rejected decode")
	}

	// 2. Truncated slices fail closed with exact errors and zero output mutation.
	rsP := bobcat.Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: bobcat.BasisPoly, SoftMode: bobcat.RsGmdChase}
	rsOut := make([]byte, 26)
	fillSentinel(rsOut, 0xCC)
	if err := ctx.Rs1bEncode(rsP, 1, make([]byte, 8), ws, rsOut); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on truncated RS message, got %v", err)
	}
	if !allBytesEqual(rsOut, 0xCC) {
		t.Fatalf("rsOut mutated on truncated input")
	}
	if err := ctx.Rs1bEncode(rsP, 1, make([]byte, 9), ws, make([]byte, 25)); !errors.Is(err, bobcat.ErrBufferTooSmall) {
		t.Fatalf("expected ErrBufferTooSmall on truncated RS output, got %v", err)
	}

	// Truncated LLR slice for OSD
	if _, err := ctx.OsdDecode(
		bobcat.OsdParams{Profile: bobcat.OsdEBCH128, Order: 1, N: 128, K: 64},
		bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(make([]int16, 127))},
		ws, osdOut,
	); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on truncated OSD LLR, got %v", err)
	}

	// Ambiguous dual-width LLR rejected cleanly
	dualLLR := bobcat.LLR{Int8: make([]int8, 24), Int16: make([]int16, 24)}
	if _, err := ctx.GolayShortDecodeSoft(
		bobcat.GolayShortParams{Profile: bobcat.ShortM17, Algorithm: bobcat.ShortML},
		bobcat.Rx{Policy: pol, Data: dualLLR},
		ws, golayOut,
	); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on dual-width LLR, got %v", err)
	}

	// Undersized workspace rejected cleanly
	if _, err := ctx.OsdDecode(
		bobcat.OsdParams{Profile: bobcat.OsdEBCH128, Order: 2, N: 128, K: 64},
		bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(make([]int16, 128))},
		tinyWS, osdOut,
	); !errors.Is(err, bobcat.ErrWorkspaceTooSmall) {
		t.Fatalf("expected ErrWorkspaceTooSmall on tiny workspace, got %v", err)
	}

	// Quantize truncated destination
	if err := ctx.QuantizeInt16(bobcat.NewChannelModel(), []int16{100, 200, 300}, make([]int16, 2)); !errors.Is(err, bobcat.ErrBufferTooSmall) {
		t.Fatalf("expected ErrBufferTooSmall on truncated QuantizeInt16, got %v", err)
	}

	// Zero-value handles fail closed without panicking
	var zeroCtx bobcat.Context
	var zeroWS bobcat.Workspace
	var zeroVara bobcat.VaraState
	var zeroPlan bobcat.Plan
	zeroCtx.Close()
	zeroWS.Close()
	zeroVara.Close()
	zeroPlan.Close()
	if err := zeroCtx.Rs1bEncode(rsP, 1, make([]byte, 9), ws, rsOut); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState for zero Context, got %v", err)
	}
	if err := ctx.Rs1bEncode(rsP, 1, make([]byte, 9), &zeroWS, rsOut); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState for zero Workspace, got %v", err)
	}
}

func TestM3DeferredAPIsAndExperimentalOptIn(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	ws, err := bobcat.NewWorkspace(4096)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	pol := bobcat.NewVerifyPolicy()
	rx := bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(make([]int16, 64))}

	// M3-A HF LDPC live round-trip (FreeDV DATAC0 256-bit / 112-bit) + invalid-graph VTC check
	ldpcP := bobcat.LdpcHfParams{Graph: bobcat.LdpcDataC0, Iterations: 25, Order: 2}
	ldpcWSBytes, err := bobcat.LdpcHfWorkspaceBytes(ldpcP)
	if err != nil || ldpcWSBytes <= 0 {
		t.Fatalf("LdpcHfWorkspaceBytes got (%d, %v)", ldpcWSBytes, err)
	}
	if err := ws.Ensure(ldpcWSBytes); err != nil {
		t.Fatal(err)
	}
	ldpcMsg := make([]byte, 14)
	for i := range ldpcMsg {
		ldpcMsg[i] = byte(i)
	}
	ldpcCW := make([]byte, 32)
	if err := ctx.LdpcHfEncode(ldpcP, ldpcMsg, ws, ldpcCW); err != nil {
		t.Fatalf("LdpcHfEncode failed: %v", err)
	}
	ldpcLLRs := encodeBitsToLLR16(ldpcCW, 256, 1600)
	for _, idx := range []int{5, 22, 39, 56} {
		ldpcLLRs[idx] = -ldpcLLRs[idx] / 12
	}
	ldpcRef := make([]int16, 64)
	for i := range ldpcRef {
		ldpcRef[i] = 1024
	}
	ldpcPol := bobcat.NewVerifyPolicy()
	ldpcPol.OddsBits = 6
	ldpcPol.Looks = 2
	ldpcDec := make([]byte, 14)
	ldpcRes, err := ctx.LdpcHfDecode(ldpcP, bobcat.Rx{
		Policy:    ldpcPol,
		Data:      bobcat.LLRInt16(ldpcLLRs),
		Reference: bobcat.LLRInt16(ldpcRef),
	}, ws, ldpcDec)
	if err != nil {
		t.Fatalf("LdpcHfDecode failed: %v", err)
	}
	if !ldpcRes.Verify.Accepted || !bytes.Equal(ldpcDec, ldpcMsg) {
		t.Fatalf("LdpcHfDecode mismatch: accepted=%v got=%x want=%x", ldpcRes.Verify.Accepted, ldpcDec, ldpcMsg)
	}
	out := make([]byte, 32)
	fillSentinel(out, 0xCC)
	if _, err := ctx.LdpcHfDecode(bobcat.LdpcHfParams{Graph: 999}, rx, ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("LdpcHfDecode invalid graph got %v, want ErrUnsupportedProfile", err)
	}
	if !allBytesEqual(out, 0xCC) {
		t.Fatalf("VTC violation on rejected LDPC")
	}

	// M3-B VARA-HF live round-trip (QRN + BHF1 control + 2-RV IR-HARQ combine -> decode -> verified ACK)
	qp := bobcat.QrnParams{Symbols: 16, Tones: 32, Pilots: 9, FloorQ24: 65536, NominalQ24: 16777216}
	qrnRes := make([]int16, 16*9)
	for i := range qrnRes {
		qrnRes[i] = int16((i*173)%900 - 450)
	}
	qrnMat := make([]int16, 16*32)
	for i := range qrnMat {
		if (i & 1) != 0 {
			qrnMat[i] = -3800
		} else {
			qrnMat[i] = 3800
		}
	}
	qrnVar := make([]uint32, 16)
	qrnLLRs := make([]int16, 16*32)
	if err := ctx.VaraHfQrn(qp, qrnRes, qrnMat, qrnVar, qrnLLRs); err != nil {
		t.Fatalf("VaraHfQrn failed: %v", err)
	}
	if qrnLLRs[0] <= 0 || qrnLLRs[1] >= 0 {
		t.Fatalf("VaraHfQrn unexpected signs: %d %d", qrnLLRs[0], qrnLLRs[1])
	}

	vp := bobcat.VaraHfParams{K: 128, Rate: bobcat.Rate7_8, Control: bobcat.ControlWAVA, Session: 0x1234, Sequence: 0x5678}
	vWSBytes, err := bobcat.VaraHfWorkspaceBytes(vp)
	if err != nil || vWSBytes != 2097152 {
		t.Fatalf("VaraHfWorkspaceBytes got (%d, %v)", vWSBytes, err)
	}
	if stBytes, err := bobcat.VaraHfStateBytes(vp); err != nil || stBytes != 512+32*128 {
		t.Fatalf("VaraHfStateBytes got (%d, %v)", stBytes, err)
	}
	if err := ws.Ensure(vWSBytes); err != nil {
		t.Fatal(err)
	}
	rnd0 := bobcat.Round{Kind: bobcat.HFData, RV: 0, Repeat: 0, Session: 0x1234, Sequence: 0x5678, K: 128, Rate: bobcat.Rate7_8}
	rnd1 := bobcat.Round{Kind: bobcat.HFData, RV: 1, Repeat: 0, Session: 0x1234, Sequence: 0x5678, K: 128, Rate: bobcat.Rate7_8}
	ctrlCW := make([]byte, 16)
	if err := ctx.VaraHfControlEncode(vp, rnd0, ws, ctrlCW); err != nil {
		t.Fatalf("VaraHfControlEncode failed: %v", err)
	}
	ctrlLLRs := encodeBitsToLLR16(ctrlCW, 128, 2200)
	ctrlLLRs[13] = -ctrlLLRs[13] / 2
	ctrlLLRs[71] = -ctrlLLRs[71] / 2
	varaRef := make([]int16, 128)
	for i := range varaRef {
		varaRef[i] = 2048
	}
	ctrlPol := bobcat.NewVerifyPolicy()
	ctrlPol.FaBits = 24
	ctrlPol.OddsBits = 20
	ctrlPol.Looks = 1
	gotRnd, ctrlRep, err := ctx.VaraHfControlDecode(vp, bobcat.Rx{
		Policy:    ctrlPol,
		Data:      bobcat.LLRInt16(ctrlLLRs),
		Reference: bobcat.LLRInt16(varaRef),
	}, ws)
	if err != nil || !ctrlRep.Verify.Accepted || gotRnd != rnd0 {
		t.Fatalf("VaraHfControlDecode got (%+v, accepted=%v, err=%v), want %+v", gotRnd, ctrlRep.Verify.Accepted, err, rnd0)
	}

	varaPay := make([]byte, 6)
	rv0Tx := make([]byte, 19)
	rv1Tx := make([]byte, 7)
	if err := ctx.VaraHfEncode(vp, rnd0, varaPay, ws, rv0Tx); err != nil {
		t.Fatalf("VaraHfEncode RV0 failed: %v", err)
	}
	if err := ctx.VaraHfEncode(vp, rnd1, varaPay, ws, rv1Tx); err != nil {
		t.Fatalf("VaraHfEncode RV1 failed: %v", err)
	}
	varaPol := bobcat.NewVerifyPolicy()
	varaPol.FaBits = 24
	varaPol.OddsBits = 20
	varaPol.Looks = 40
	vState, err := bobcat.NewVaraState(ctx, vp, varaPol)
	if err != nil {
		t.Fatalf("NewVaraState failed: %v", err)
	}
	defer vState.Close()
	rv0LLRs := encodeBitsToLLR16(rv0Tx, 147, 2048)
	rv1LLRs := encodeBitsToLLR16(rv1Tx, 56, 2048)
	if err := ctx.VaraHfCombine(vState, rnd0, bobcat.Rx{Policy: varaPol, Data: bobcat.LLRInt16(rv0LLRs), Reference: bobcat.LLRInt16(varaRef)}, ws); err != nil {
		t.Fatalf("VaraHfCombine RV0 failed: %v", err)
	}
	if err := ctx.VaraHfCombine(vState, rnd1, bobcat.Rx{OmitPolicy: true, Data: bobcat.LLRInt16(rv1LLRs), Reference: bobcat.LLRInt16(varaRef)}, ws); err != nil {
		t.Fatalf("VaraHfCombine RV1 (OmitPolicy) failed: %v", err)
	}
	varaDec := []byte{0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA}
	vRep, err := ctx.VaraHfDecode(vState, ws, varaDec)
	if err != nil || !vRep.Verify.Accepted || !bytes.Equal(varaDec, varaPay) {
		t.Fatalf("VaraHfDecode got (%x, accepted=%v, err=%v)", varaDec, vRep.Verify.Accepted, err)
	}
	ackSentinel := make([]byte, 16)
	fillSentinel(ackSentinel, 0xCC)
	if err := ctx.VaraHfAck(vState, []byte{0, 0, 0, 0, 0, 1}, ws, ackSentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("VaraHfAck wrong payload got %v, want ErrRejectedUnverified", err)
	}
	if !allBytesEqual(ackSentinel, 0xCC) {
		t.Fatalf("VTC violation on rejected VaraHfAck")
	}
	ack16 := make([]byte, 16)
	if err := ctx.VaraHfAck(vState, varaPay, ws, ack16); err != nil {
		t.Fatalf("VaraHfAck failed: %v", err)
	}

	// M3-B ADS-B requires explicit opt-in on BOTH Context and AdsbParams, then recovers Mode-S DF17
	df17 := []byte{0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0, 0, 0}
	var reg uint32
	for i := 0; i < 88; i++ {
		b := uint32((df17[i>>3] >> uint(7-(i&7))) & 1)
		fb := ((reg >> 23) & 1) ^ b
		reg = ((reg << 1) & 0xFFFFFF)
		if fb != 0 {
			reg ^= 0xFFF409
		}
	}
	df17[11] = byte(reg >> 16)
	df17[12] = byte(reg >> 8)
	df17[13] = byte(reg)
	adsbLLRs := encodeBitsToLLR16(df17, 112, 3200)
	adsbLLRs[53] = -adsbLLRs[53] / 18
	adsbSums := make([]int16, 112)
	for i := range adsbSums {
		adsbSums[i] = 4096
	}
	adsbRef := make([]int16, 16)
	for i := range adsbRef {
		adsbRef[i] = 3200
	}
	adsbPol := bobcat.NewVerifyPolicy()
	adsbPol.FaBits = 24
	adsbPol.OddsBits = 10
	adsbPol.Looks = 1
	adsbRx := bobcat.Rx{Policy: adsbPol, Data: bobcat.LLRInt16(adsbLLRs), Reference: bobcat.LLRInt16(adsbRef)}
	adsbOut := make([]byte, 14)
	fillSentinel(adsbOut, 0xCC)
	if _, err := ctx.AdsbDecode(bobcat.AdsbParams{Flags: bobcat.FlagExperimentalADSB, KnownAddress: bobcat.NoIndex, BurstStart: bobcat.NoIndex}, adsbRx, adsbSums, ws, adsbOut); !errors.Is(err, bobcat.ErrExperimentalOptInReq) {
		t.Fatalf("AdsbDecode without ctx opt-in got %v, want ErrExperimentalOptInReq", err)
	}
	ctxExp, err := bobcat.NewContext(bobcat.ISAAuto, bobcat.FlagExperimentalADSB)
	if err != nil {
		t.Fatal(err)
	}
	defer ctxExp.Close()
	if _, err := ctxExp.AdsbDecode(bobcat.AdsbParams{KnownAddress: bobcat.NoIndex, BurstStart: bobcat.NoIndex}, adsbRx, adsbSums, ws, adsbOut); !errors.Is(err, bobcat.ErrExperimentalOptInReq) {
		t.Fatalf("AdsbDecode without param opt-in got %v, want ErrExperimentalOptInReq", err)
	}
	if !allBytesEqual(adsbOut, 0xCC) {
		t.Fatalf("VTC violation on rejected AdsbDecode")
	}
	adsbWS, err := bobcat.AdsbWorkspaceBytes(bobcat.AdsbParams{Flags: bobcat.FlagExperimentalADSB, KnownAddress: bobcat.NoIndex, BurstStart: bobcat.NoIndex})
	if err != nil || adsbWS <= 0 {
		t.Fatalf("AdsbWorkspaceBytes got (%d, %v)", adsbWS, err)
	}
	if err := ws.Ensure(adsbWS); err != nil {
		t.Fatal(err)
	}
	adsbRes, err := ctxExp.AdsbDecode(bobcat.AdsbParams{Flags: bobcat.FlagExperimentalADSB, KnownAddress: bobcat.NoIndex, BurstStart: bobcat.NoIndex}, adsbRx, adsbSums, ws, adsbOut)
	if err != nil || !adsbRes.Verify.Accepted || adsbRes.Corrected != 1 || !bytes.Equal(adsbOut, df17) {
		t.Fatalf("AdsbDecode got (%x, corrected=%d, err=%v)", adsbOut, adsbRes.Corrected, err)
	}

	// M3-B BLE Coded PHY S=2 live 88-bit PDU round-trip
	blePDU := []byte{0x42, 0x09, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 0x01, 0x02, 0x03}
	bleP := bobcat.BleParams{Spreading: 2, PduBits: 88, AccessAddress: 0x8e89bed6, CrcInit: 0x555555, Channel: 38, List: 32}
	bleWS, err := bobcat.BleWorkspaceBytes(bleP)
	if err != nil || bleWS <= 0 {
		t.Fatalf("BleWorkspaceBytes got (%d, %v)", bleWS, err)
	}
	if err := ws.Ensure(bleWS); err != nil {
		t.Fatal(err)
	}
	bleChips := make([]byte, 66)
	if err := ctx.BleEncode(bleP, blePDU, ws, bleChips); err != nil {
		t.Fatalf("BleEncode failed: %v", err)
	}
	bleLLRs := encodeBitsToLLR16(bleChips, 526, 1800)
	bleRef := make([]int16, 32)
	for i := range bleRef {
		bleRef[i] = 2400
	}
	blePol := bobcat.NewVerifyPolicy()
	blePol.FaBits = 20
	blePol.OddsBits = 12
	blePol.Looks = 1
	bleOut := make([]byte, 11)
	bleRes, err := ctx.BleDecode(bleP, bobcat.Rx{Policy: blePol, Data: bobcat.LLRInt16(bleLLRs), Reference: bobcat.LLRInt16(bleRef)}, ws, bleOut)
	if err != nil || !bleRes.Verify.Accepted || !bytes.Equal(bleOut, blePDU) {
		t.Fatalf("BleDecode got (%x, accepted=%v, err=%v)", bleOut, bleRes.Verify.Accepted, err)
	}

	// M3-B RFID Gen2 live 22b Query + 128b EPC FM0 round-trips
	rfidPol := bobcat.NewVerifyPolicy()
	rfidPol.FaBits = 20
	rfidPol.OddsBits = 10
	rfidPol.Looks = 1
	rfidQP := bobcat.RfidParams{Profile: bobcat.RfidQuery}
	rfidQWS, err := bobcat.RfidWorkspaceBytes(rfidQP)
	if err != nil || rfidQWS <= 0 {
		t.Fatalf("RfidWorkspaceBytes(Query) got (%d, %v)", rfidQWS, err)
	}
	if err := ws.Ensure(rfidQWS); err != nil {
		t.Fatal(err)
	}
	qLLRs := encodeBitsToLLR16([]byte{0x80, 0x00, 0x40}, 22, 3200)
	qRef := make([]int16, 16)
	for i := range qRef {
		qRef[i] = 3200
	}
	qOut := []byte{0xFF, 0xFF, 0xFF}
	qRes, err := ctx.RfidDecode(rfidQP, bobcat.Rx{Policy: rfidPol, Data: bobcat.LLRInt16(qLLRs), Reference: bobcat.LLRInt16(qRef)}, ws, qOut)
	if err != nil || !qRes.Verify.Accepted || !bytes.Equal(qOut, []byte{0x80, 0x00, 0x00}) {
		t.Fatalf("RfidDecode(Query) got (%x, accepted=%v, err=%v)", qOut, qRes.Verify.Accepted, err)
	}

	pkt16 := []byte{0x30, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0x27}
	halfFM0 := make([]byte, 32)
	var lvl byte
	for i := 0; i < 128; i++ {
		b := (pkt16[i>>3] >> uint(7-(i&7))) & 1
		a := lvl ^ 1
		d := a ^ (1 - b)
		lvl = d
		if a != 0 {
			halfFM0[(2*i)>>3] |= 1 << uint(7-((2*i)&7))
		}
		if d != 0 {
			halfFM0[(2*i+1)>>3] |= 1 << uint(7-((2*i+1)&7))
		}
	}
	rfidEP := bobcat.RfidParams{
		Profile: bobcat.RfidEPC,
		Line:    bobcat.MlseParams{LineCode: bobcat.LineFM0, DataBits: 128, M: 1, List: 16},
	}
	rfidEWS, err := bobcat.RfidWorkspaceBytes(rfidEP)
	if err != nil || rfidEWS <= 0 {
		t.Fatalf("RfidWorkspaceBytes(EPC) got (%d, %v)", rfidEWS, err)
	}
	if err := ws.Ensure(rfidEWS); err != nil {
		t.Fatal(err)
	}
	epcLLRs := encodeBitsToLLR16(halfFM0, 256, 3200)
	epcRef := make([]int16, 16)
	for i := range epcRef {
		epcRef[i] = 2800
	}
	epcOut := make([]byte, 14)
	epcRes, err := ctx.RfidDecode(rfidEP, bobcat.Rx{Policy: rfidPol, Data: bobcat.LLRInt16(epcLLRs), Reference: bobcat.LLRInt16(epcRef)}, ws, epcOut)
	if err != nil || !epcRes.Verify.Accepted || !bytes.Equal(epcOut, pkt16[:14]) {
		t.Fatalf("RfidDecode(EPC) got (%x, accepted=%v, err=%v)", epcOut, epcRes.Verify.Accepted, err)
	}
}

func TestConcurrentCloseAndValueCopySafety(t *testing.T) {
	gp := bobcat.GolayShortParams{Profile: bobcat.ShortM17, Algorithm: bobcat.ShortML}
	gWS, err := bobcat.GolayShortWorkspaceBytes(gp)
	if err != nil {
		t.Fatal(err)
	}
	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 8

	// 1. Value-copy Close() invalidates original without double-free/UAF
	ctx0, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	ws0, err := bobcat.NewWorkspace(gWS)
	if err != nil {
		t.Fatal(err)
	}
	ctxCopy := *ctx0
	wsCopy := *ws0
	ctxCopy.Close()
	ctx0.Close()
	wsCopy.Close()
	ws0.Close()
	if err := ctx0.GolayShortEncode(gp, []byte{0xA5, 0xC0}, ws0, make([]byte, 3)); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState after value-copy close, got %v", err)
	}

	// 2. Value copy outliving original pointer across GC cycles (finalizer attached to private state)
	ctxLive, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	wsLive, err := bobcat.NewWorkspace(gWS)
	if err != nil {
		t.Fatal(err)
	}
	ctxKeep := *ctxLive
	wsKeep := *wsLive
	ctxLive = nil
	wsLive = nil
	for i := 0; i < 4; i++ {
		runtime.GC()
	}
	cw := make([]byte, 3)
	if err := ctxKeep.GolayShortEncode(gp, []byte{0xA5, 0xC0}, &wsKeep, cw); err != nil {
		t.Fatalf("value copy failed after GC: %v", err)
	}
	llrs := encodeBitsToLLR16(cw, 24, 1800)
	ctxKeep.Close()
	wsKeep.Close()

	// 3. Concurrent multi-goroutine shared Context + distinct Workspaces + racing Close() & GC under -race
	for round := 0; round < 32; round++ {
		ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
		if err != nil {
			t.Fatal(err)
		}
		sharedWS, err := bobcat.NewWorkspace(gWS)
		if err != nil {
			t.Fatal(err)
		}
		var wg sync.WaitGroup
		wg.Add(5)
		for g := 0; g < 2; g++ {
			go func() {
				defer wg.Done()
				localWS, err := bobcat.NewWorkspace(gWS)
				if err != nil {
					return
				}
				defer localWS.Close()
				out := make([]byte, 2)
				for it := 0; it < 16; it++ {
					_, _ = ctx.GolayShortDecodeSoft(gp, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(llrs)}, localWS, out)
				}
			}()
		}
		go func() {
			defer wg.Done()
			out := make([]byte, 2)
			for it := 0; it < 16; it++ {
				_, _ = ctx.GolayShortDecodeSoft(gp, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(llrs)}, sharedWS, out)
			}
		}()
		go func() {
			defer wg.Done()
			sharedWS.Close()
			ctx.Close()
		}()
		go func() {
			defer wg.Done()
			runtime.GC()
			ctx.Close()
			sharedWS.Close()
		}()
		wg.Wait()
	}
}


func TestRs1bDecodeSoftMultiWordAndTC63IgnoreFiller(t *testing.T) {
	if bobcat.TC63IgnoreFiller != 4 || bobcat.ShortFlagTC63IgnoreFiller != 4 {
		t.Fatalf("TC63IgnoreFiller = %d / %d, want 4", bobcat.TC63IgnoreFiller, bobcat.ShortFlagTC63IgnoreFiller)
	}

	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	// 1. BC-P2-01: RS1B multi-word soft GMD/Chase batch decoding for words = 2 and words = 64
	p := bobcat.Rs1bParams{
		N:          26,
		K:          9,
		Polynomial: 0x11D,
		FCR:        0,
		Prim:       1,
		Basis:      bobcat.BasisPoly,
		SoftMode:   bobcat.RsGmdChase,
	}
	wsBytes64, err := bobcat.Rs1bWorkspaceBytes(p, 64)
	if err != nil {
		t.Fatal(err)
	}
	ws, err := bobcat.NewWorkspace(wsBytes64)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	for _, words := range []int{2, 64} {
		msgs := make([]byte, words*9)
		for i := range msgs {
			msgs[i] = byte((i*41 + 17) & 0xFF)
		}
		cws := make([]byte, words*26)
		if err := ctx.Rs1bEncode(p, words, msgs, ws, cws); err != nil {
			t.Fatalf("Rs1bEncode(words=%d): %v", words, err)
		}

		llrs := encodeBitsToLLR16(cws, words*26*8, 4096)
		// Inject 9 weak single-bit flips across 9 distinct bytes (> hard radius t=8) in every word
		for w := 0; w < words; w++ {
			base := w * 26 * 8
			for e := 0; e < 9; e++ {
				bitPos := base + (e*2+1)*8 + (w % 7)
				weak := int16(16 + e*4)
				if llrs[bitPos] > 0 {
					llrs[bitPos] = -weak
				} else {
					llrs[bitPos] = weak
				}
			}
		}

		pol := bobcat.NewVerifyPolicy()
		pol.OddsBits = 8
		pol.Looks = uint32(words)

		out := make([]byte, words*26)
		fillSentinel(out, 0xEE)
		reps := make([]bobcat.Result, words)
		if err := ctx.Rs1bDecodeSoft(
			p,
			bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(llrs)},
			words,
			nil,
			ws,
			out,
			reps,
		); err != nil {
			t.Fatalf("Rs1bDecodeSoft(words=%d) failed: %v", words, err)
		}
		if !bytes.Equal(out, cws) {
			t.Fatalf("Rs1bDecodeSoft(words=%d) output mismatch", words)
		}
		for w := 0; w < words; w++ {
			if !reps[w].Verify.Accepted || reps[w].Corrected != 9 {
				t.Fatalf("words=%d word=%d unexpected report: %+v", words, w, reps[w])
			}
		}
	}

	// 2. BC-P2-06: TC63 strict (Flags=0) vs ignore-filler (Flags=ShortFlagTC63IgnoreFiller) hard & soft parity
	strictP := bobcat.GolayShortParams{
		Profile:   bobcat.ShortTc63,
		Algorithm: bobcat.ShortML,
		Flags:     0,
	}
	ignoreP := bobcat.GolayShortParams{
		Profile:   bobcat.ShortTc63,
		Algorithm: bobcat.ShortML,
		Flags:     bobcat.ShortFlagTC63IgnoreFiller,
	}
	tcWS, err := bobcat.GolayShortWorkspaceBytes(strictP)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(tcWS); err != nil {
		t.Fatal(err)
	}

	tcMsg := []byte{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD}
	tcCW := make([]byte, 8)
	if err := ctx.GolayShortEncode(strictP, tcMsg, ws, tcCW); err != nil {
		t.Fatal(err)
	}
	if (tcCW[7] & 1) != 0 {
		t.Fatalf("encoded TC63 filler bit must be 0, got %#02x", tcCW[7])
	}

	// Hard decode with nonzero filler bit + 1 data bit error
	rxHard := append([]byte(nil), tcCW...)
	rxHard[0] ^= 0x80
	rxHard[7] |= 0x01

	hardSentinel := make([]byte, 7)
	fillSentinel(hardSentinel, 0xEE)
	if _, err := ctx.GolayShortDecode(strictP, rxHard, ws, hardSentinel); !errors.Is(err, bobcat.ErrUncorrectable) {
		t.Fatalf("expected ErrUncorrectable on strict TC63 nonzero filler, got %v", err)
	}
	if !allBytesEqual(hardSentinel, 0xEE) {
		t.Fatalf("strict TC63 hard failure mutated output buffer")
	}

	hardOut := make([]byte, 7)
	hardRep, err := ctx.GolayShortDecode(ignoreP, rxHard, ws, hardOut)
	if err != nil {
		t.Fatalf("TC63IgnoreFiller hard decode failed: %v", err)
	}
	if !bytes.Equal(hardOut, tcMsg) || hardRep.Corrected != 1 {
		t.Fatalf("TC63IgnoreFiller hard decode mismatch: out=%x rep=%+v", hardOut, hardRep)
	}

	// Soft decode with nonzero filler observation llrs[63] = -8000 + 32-bit reference channel
	softLLRs := encodeBitsToLLR16(tcCW, 64, 1800)
	softLLRs[63] = -8000
	refLLRs := make([]int16, 32)
	for i := range refLLRs {
		refLLRs[i] = 1800
	}
	tcPol := bobcat.NewVerifyPolicy()
	tcPol.OddsBits = 6
	tcRx := bobcat.Rx{
		Policy:    tcPol,
		Data:      bobcat.LLRInt16(softLLRs),
		Reference: bobcat.LLRInt16(refLLRs),
	}

	softSentinel := make([]byte, 7)
	fillSentinel(softSentinel, 0xDD)
	if _, err := ctx.GolayShortDecodeSoft(strictP, tcRx, ws, softSentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on strict soft TC63 nonzero filler, got %v", err)
	}
	if !allBytesEqual(softSentinel, 0xDD) {
		t.Fatalf("strict TC63 soft failure mutated output buffer")
	}

	softOut := make([]byte, 7)
	softRep, err := ctx.GolayShortDecodeSoft(ignoreP, tcRx, ws, softOut)
	if err != nil {
		t.Fatalf("TC63IgnoreFiller soft decode failed: %v", err)
	}
	if !bytes.Equal(softOut, tcMsg) || !softRep.Verify.Accepted {
		t.Fatalf("TC63IgnoreFiller soft decode mismatch: out=%x rep=%+v", softOut, softRep)
	}

	// 3. Standalone bobcat_verify singleton TAIL_CELL fail-closed guard (dynamic calibration.json lookup)
	calBytes, err := os.ReadFile(filepath.Join("..", "..", "..", "data", "calibration.json"))
	if err != nil {
		t.Fatalf("failed to read data/calibration.json: %v", err)
	}
	var calDoc struct {
		Cells []struct {
			Profile       string `json:"profile"`
			Label         string `json:"label"`
			CalibrationID uint32 `json:"calibration_id"`
			Model         uint32 `json:"model"`
			FaBits        uint32 `json:"fa_bits"`
			OddsBits      uint32 `json:"odds_bits"`
			Looks         uint32 `json:"looks"`
			MinCands      uint32 `json:"min_cands"`
			MinScaleQ16   uint32 `json:"min_llr_scale_q16"`
			MaxScaleQ16   uint32 `json:"max_llr_scale_q16"`
		} `json:"cells"`
	}
	if err := json.Unmarshal(calBytes, &calDoc); err != nil {
		t.Fatalf("failed to parse data/calibration.json: %v", err)
	}
	verWS, err := bobcat.VerifyWorkspaceBytes(2)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(verWS); err != nil {
		t.Fatal(err)
	}
	ev := bobcat.Evidence{
		Flags:       bobcat.VerifyFlagComplete,
		OmittedHi:   bobcat.LogZero,
		ReferenceLo: 40 << 16,
	}
	singleton := []bobcat.Candidate{{
		LogMassLo:    32 << 16,
		LogMassHi:    32 << 16,
		Index:        0,
		Checked:      bobcat.CheckSyndrome | bobcat.CheckReencode,
		Failed:       0,
		ResidualRank: 24,
	}}
	for _, c := range calDoc.Cells {
		name := c.Profile
		if name == "" {
			name = c.Label
		}
		if name == "RS1B_26_9_POLY_GMD_B8_L1" {
			badPol := bobcat.NewVerifyPolicy()
			badPol.TailMode = bobcat.TailCell
			badPol.CalibrationID = c.CalibrationID
			badPol.Model = c.Model
			badPol.FaBits = c.FaBits
			badPol.OddsBits = c.OddsBits
			badPol.Looks = c.Looks
			if c.MaxScaleQ16 >= c.MinScaleQ16 && c.MinScaleQ16 > 0 {
				if badPol.LLRScaleQ16 < c.MinScaleQ16 {
					badPol.LLRScaleQ16 = c.MinScaleQ16
				} else if badPol.LLRScaleQ16 > c.MaxScaleQ16 {
					badPol.LLRScaleQ16 = c.MaxScaleQ16
				}
			}
			if _, err := ctx.Verify(badPol, ev, singleton, ws); !errors.Is(err, bobcat.ErrCalibration) {
				t.Fatalf("expected ErrCalibration on mismatched decoder cell tag, got %v", err)
			}
		}
		if name == "VERIFY_SIGN_F20_B10_L1" && (c.MinCands >= 2 || c.CalibrationID != 3402200036) {
			vPol := bobcat.NewVerifyPolicy()
			vPol.TailMode = bobcat.TailCell
			vPol.CalibrationID = c.CalibrationID
			vPol.Model = c.Model
			vPol.FaBits = c.FaBits
			vPol.OddsBits = c.OddsBits
			vPol.Looks = c.Looks
			if c.MaxScaleQ16 >= c.MinScaleQ16 && c.MinScaleQ16 > 0 {
				if vPol.LLRScaleQ16 < c.MinScaleQ16 {
					vPol.LLRScaleQ16 = c.MinScaleQ16
				} else if vPol.LLRScaleQ16 > c.MaxScaleQ16 {
					vPol.LLRScaleQ16 = c.MaxScaleQ16
				}
			}
			if vr, err := ctx.Verify(vPol, ev, singleton, ws); err == nil && vr.Accepted {
				t.Fatalf("singleton count == 1 standalone TAIL_CELL must fail closed, got %+v", vr)
			}
		}
	}
}


func TestOpticalShortBatchLlrStackerAndSymmetryEncoders(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	ctxScal, err := bobcat.NewContext(bobcat.ISAScalar, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctxScal.Close()

	ctxExp, err := bobcat.NewContext(bobcat.ISAAuto, bobcat.FlagExperimentalADSB)
	if err != nil {
		t.Fatal(err)
	}
	defer ctxExp.Close()

	// 1. LLR stacker + finalizer cross-ISA bit-exactness
	n := 193
	f0 := make([]int8, n)
	glare := make([]byte, n)
	for i := 0; i < n; i++ {
		f0[i] = int8(((i * 43) % 255) - 127)
		if i%13 == 0 {
			glare[i] = 1
		}
	}
	accA := make([]int16, n)
	accS := make([]int16, n)
	if err := ctx.LlrAccumulate(accA, f0, glare, 300); err != nil {
		t.Fatal(err)
	}
	if err := ctxScal.LlrAccumulate(accS, f0, glare, 300); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < n; i++ {
		if accA[i] != accS[i] || (glare[i] != 0 && accA[i] != 0) {
			t.Fatalf("mismatch at %d: auto=%d scalar=%d glare=%d", i, accA[i], accS[i], glare[i])
		}
	}
	finA := make([]int8, n)
	finS := make([]int8, n)
	if err := ctx.LlrFinalizeInt8(accA, finA); err != nil {
		t.Fatal(err)
	}
	if err := ctxScal.LlrFinalizeInt8(accS, finS); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < n; i++ {
		if finA[i] != finS[i] {
			t.Fatalf("finalize mismatch at %d: auto=%d scalar=%d", i, finA[i], finS[i])
		}
	}

	// 2. Balanced coset + POLARITY_INVARIANT 129-look Golay(24,12) sweep
	gp := bobcat.GolayShortParams{
		Profile:   bobcat.ShortM17,
		Algorithm: bobcat.ShortML,
		Flags:     bobcat.ShortFlagPolarityInvariant | bobcat.ShortFlagAntipodalHalfSpace,
		CosetMask: bobcat.Golay24CosetBalanced,
	}
	gWS, err := bobcat.GolayShortWorkspaceBytes(gp)
	if err != nil {
		t.Fatal(err)
	}
	ws, err := bobcat.NewWorkspace(gWS)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	msg := []byte{0x17, 0xF0} // tile 383 < 2048
	cw := make([]byte, 3)
	if err := ctx.GolayShortEncode(gp, msg, ws, cw); err != nil {
		t.Fatal(err)
	}
	looks := 129
	sweep := make([]int8, looks*24)
	win := 91
	for s := 0; s < looks; s++ {
		for j := 0; j < 24; j++ {
			if s == win {
				bit := (cw[j>>3] >> uint(7-(j&7))) & 1
				v := int8(-96)
				if bit != 0 {
					v = 96 // inverted (-LLR) polarity!
				}
				if j == 3 || j == 18 {
					v = -v / 4
				}
				sweep[s*24+j] = v
			} else {
				bg := [3]byte{cw[0] ^ 0xE0, cw[1], cw[2]}
				f3 := 3 + (s % 21)
				bg[f3>>3] ^= byte(1 << uint(7-(f3&7)))
				bit := (bg[j>>3] >> uint(7-(j&7))) & 1
				if bit != 0 {
					sweep[s*24+j] = -88
				} else {
					sweep[s*24+j] = 88
				}
			}
		}
	}
	ref8 := make([]int8, 32)
	for i := range ref8 {
		ref8[i] = 96
	}
	pol := bobcat.NewVerifyPolicy()
	pol.FaBits = 24
	pol.OddsBits = 8
	pol.Looks = 1
	rx := bobcat.Rx{Policy: pol, Data: bobcat.LLRInt8(sweep), Reference: bobcat.LLRInt8(ref8)}
	out := make([]byte, 2)
	lookReps := make([]bobcat.ShortLook, looks)
	brep, err := ctx.ShortDecodeBatch(gp, rx, looks, ws, out, lookReps)
	if err != nil {
		t.Fatal(err)
	}
	if !brep.Verify.Accepted || !bytes.Equal(out, msg) || brep.HypothesisIndex != uint32(win) ||
		brep.PolarityFlipped != 1 || brep.EffectiveLooks != uint32(looks*2) || brep.LLRMargin <= 0 ||
		brep.PosteriorQ() <= 0 || lookReps[win].Corrected != 2 || lookReps[win].PolarityFlipped != 1 {
		t.Fatalf("unexpected batch result: out=%x brep=%+v look=%+v", out, brep, lookReps[win])
	}

	// 3. Unified ShortQrVersion (Copies=2), AdsbEncode, RfidEncode round-trip
	qp := bobcat.GolayShortParams{Profile: bobcat.ShortQrVersion, Algorithm: bobcat.ShortML, Copies: 2}
	qcw := make([]byte, 5)
	if err := ctx.GolayShortEncode(qp, []byte{33 << 2}, ws, qcw); err != nil {
		t.Fatal(err)
	}
	qllr := make([]int16, 36)
	for i := 0; i < 36; i++ {
		if ((qcw[i>>3] >> uint(7-(i&7))) & 1) != 0 {
			qllr[i] = -2200
		} else {
			qllr[i] = 2200
		}
	}
	ref16 := make([]int16, 32)
	for i := range ref16 {
		ref16[i] = 2200
	}
	qpol := bobcat.NewVerifyPolicy()
	qpol.FaBits = 20
	qpol.OddsBits = 6
	qOut := make([]byte, 1)
	qrep, err := ctx.GolayShortDecodeSoft(qp, bobcat.Rx{Policy: qpol, Data: bobcat.LLRInt16(qllr), Reference: bobcat.LLRInt16(ref16)}, ws, qOut)
	if err != nil || !qrep.Verify.Accepted || (qOut[0]>>2) != 33 {
		t.Fatalf("ShortQrVersion(Copies=2) roundtrip failed: out=%x rep=%+v err=%v", qOut, qrep, err)
	}

	ap := bobcat.AdsbParams{Flags: bobcat.FlagExperimentalADSB, KnownAddress: bobcat.NoIndex, BurstStart: bobcat.NoIndex}
	apay := []byte{0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC}
	afrm := make([]byte, 14)
	if err := ctxExp.AdsbEncode(ap, apay, ws, afrm); err != nil {
		t.Fatal(err)
	}
	wantDf17 := []byte{0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0x44, 0x8F, 0xA7}
	if !bytes.Equal(afrm, wantDf17) {
		t.Fatalf("AdsbEncode DF17 KAT mismatch: got %x want %x", afrm, wantDf17)
	}
	df18Pay := []byte{0x90, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC}
	df18Frm := make([]byte, 14)
	if err := ctxExp.AdsbEncode(ap, df18Pay, ws, df18Frm); err != nil {
		t.Fatal(err)
	}
	wantDf18 := []byte{0x90, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0x39, 0x83, 0x52}
	if !bytes.Equal(df18Frm, wantDf18) {
		t.Fatalf("AdsbEncode DF18 KAT mismatch: got %x want %x", df18Frm, wantDf18)
	}
	df11Out := make([]byte, 7)
	if err := ctxExp.AdsbEncode(ap, []byte{0x59, 0xAB, 0xCD, 0xEF}, ws, df11Out); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on DF11 4B payload, got %v", err)
	}

	// Short profiles 9 & 10 wire KATs, tied 2-look rejection, Class B margin 24576, Bonferroni & overflow checks
	pFmt := bobcat.GolayShortParams{Profile: bobcat.ShortQrFormat, Algorithm: bobcat.ShortML}
	cwFmt0 := make([]byte, 2)
	if err := ctx.GolayShortEncode(pFmt, []byte{0x00}, ws, cwFmt0); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(cwFmt0, []byte{0xA8, 0x24}) {
		t.Fatalf("ShortQrFormat 0 KAT mismatch: %x", cwFmt0)
	}
	cwFmt1 := make([]byte, 2)
	if err := ctx.GolayShortEncode(pFmt, []byte{1 << 3}, ws, cwFmt1); err != nil {
		t.Fatal(err)
	}
	tied2 := append(encodeBitsToLLR16(cwFmt0, 15, 4096), encodeBitsToLLR16(cwFmt1, 15, 4096)...)
	tPol := bobcat.NewVerifyPolicy()
	tPol.FaBits = 20
	tPol.OddsBits = 1
	if _, err := ctx.ShortDecodeBatch(pFmt, bobcat.Rx{Policy: tPol, Data: bobcat.LLRInt16(tied2), Reference: bobcat.LLRInt16(ref16)}, 2, ws, make([]byte, 1), nil); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on 2-look tied QR Format, got %v", err)
	}

	pVer := bobcat.GolayShortParams{Profile: bobcat.ShortQrVersion, Algorithm: bobcat.ShortML, Flags: bobcat.ShortFlagPolarityInvariant}
	cwVer7 := make([]byte, 3)
	if err := ctx.GolayShortEncode(pVer, []byte{7 << 2}, ws, cwVer7); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(cwVer7, []byte{0x1F, 0x25, 0x00}) {
		t.Fatalf("ShortQrVersion 7 KAT mismatch: %x", cwVer7)
	}
	if err := ctx.GolayShortEncode(pVer, []byte{6 << 2}, ws, cwVer7); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on QR version 6, got %v", err)
	}
	llrVer7 := encodeBitsToLLR16(cwVer7, 18, 4096)
	ref10 := make([]int16, 10)
	for i := range ref10 {
		ref10[i] = 4096
	}
	vPolHi := bobcat.NewVerifyPolicy()
	vPolHi.FaBits = 20
	vPolHi.OddsBits = 22
	if _, err := ctx.ShortDecodeBatch(pVer, bobcat.Rx{Policy: vPolHi, Data: bobcat.LLRInt16(llrVer7), Reference: bobcat.LLRInt16(ref10)}, 1, ws, make([]byte, 1), nil); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on Class B odds_bits=22, got %v", err)
	}
	vPolOk := bobcat.NewVerifyPolicy()
	vPolOk.FaBits = 20
	vPolOk.OddsBits = 21
	vOut := make([]byte, 1)
	vRep, err := ctx.ShortDecodeBatch(pVer, bobcat.Rx{Policy: vPolOk, Data: bobcat.LLRInt16(llrVer7), Reference: bobcat.LLRInt16(ref10)}, 1, ws, vOut, nil)
	if err != nil || !vRep.Verify.Accepted || vOut[0] != (7<<2) || vRep.SecondMetric != 24576 || vRep.LLRMargin != 24576 {
		t.Fatalf("unexpected QR Version 7 Class B result: out=%x rep=%+v err=%v", vOut, vRep, err)
	}

	// B P2-1 & P0-9: huge looks overflow check and >4096 lookReports ReserveShortLooks check
	if _, err := ctx.ShortDecodeBatch(pFmt, bobcat.Rx{Policy: tPol, Data: bobcat.LLRInt16(tied2)}, 1048577, ws, make([]byte, 1), nil); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on looks=1048577, got %v", err)
	}
	bigSweep := make([]int16, 4100*15)
	copy(bigSweep[:15], encodeBitsToLLR16(cwFmt0, 15, 4096))
	for s := 1; s < 4100; s++ {
		bg := [2]byte{cwFmt0[0] ^ 0xF0, cwFmt0[1]}
		copy(bigSweep[s*15:(s+1)*15], encodeBitsToLLR16(bg[:], 15, 3200))
	}
	bigLooks := make([]bobcat.ShortLook, 4100)
	if _, err := ctx.ShortDecodeBatch(pFmt, bobcat.Rx{Policy: tPol, Data: bobcat.LLRInt16(bigSweep), Reference: bobcat.LLRInt16(ref16)}, 4100, ws, make([]byte, 1), bigLooks); !errors.Is(err, bobcat.ErrWorkspaceTooSmall) {
		t.Fatalf("expected ErrWorkspaceTooSmall before ReserveShortLooks(4100), got %v", err)
	}
	if err := ws.ReserveShortLooks(4100); err != nil {
		t.Fatal(err)
	}
	bigOut := make([]byte, 1)
	if _, err := ctx.ShortDecodeBatch(pFmt, bobcat.Rx{Policy: tPol, Data: bobcat.LLRInt16(bigSweep), Reference: bobcat.LLRInt16(ref16)}, 4100, ws, bigOut, bigLooks); err != nil || bigOut[0] != 0 {
		t.Fatalf("ReserveShortLooks(4100) decode failed: out=%x err=%v", bigOut, err)
	}

	rp := bobcat.RfidParams{Profile: bobcat.RfidQuery}
	rcw := make([]byte, 3)
	if err := ctx.RfidEncode(rp, []byte{0x80, 0x00, 0x00}, ws, rcw); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(rcw, []byte{0x80, 0x00, 0x40}) {
		t.Fatalf("RfidEncode QUERY mismatch: %x", rcw)
	}

	// R2 P1-2: 1-bit Bonferroni boundary (F=20 accepts vs F=21 rejects on eff=128 -> J=7,
	// plus non-power-of-two looks=32 -> J=5 accepts vs looks=33 -> J=6 rejects at F=20)
	pM17Pol := bobcat.GolayShortParams{Profile: bobcat.ShortM17, Algorithm: bobcat.ShortML, Flags: bobcat.ShortFlagPolarityInvariant}
	cwM17 := make([]byte, 3)
	if err := ctx.GolayShortEncode(pM17Pol, []byte{0x02, 0xA0}, ws, cwM17); err != nil {
		t.Fatal(err)
	}
	winM17 := encodeBitsToLLR16(cwM17, 24, 4096)
	sweep64 := make([]int16, 64*24)
	copy(sweep64[9*24:10*24], winM17)
	ref16Hi := make([]int16, 16)
	for i := range ref16Hi {
		ref16Hi[i] = 4096
	}
	polF20 := bobcat.NewVerifyPolicy()
	polF20.FaBits = 20
	polF20.OddsBits = 4
	polF20.Looks = 1
	m17Out := make([]byte, 2)
	if rep64, err := ctx.ShortDecodeBatch(pM17Pol, bobcat.Rx{Policy: polF20, Data: bobcat.LLRInt16(sweep64), Reference: bobcat.LLRInt16(ref16Hi)}, 64, ws, m17Out, nil); err != nil || !rep64.Verify.Accepted || rep64.EffectiveLooks != 128 {
		t.Fatalf("expected F=20 eff=128 accept, got rep=%+v err=%v", rep64, err)
	}
	polF21 := polF20
	polF21.FaBits = 21
	if _, err := ctx.ShortDecodeBatch(pM17Pol, bobcat.Rx{Policy: polF21, Data: bobcat.LLRInt16(sweep64), Reference: bobcat.LLRInt16(ref16Hi)}, 64, ws, m17Out, nil); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified at F=21 eff=128, got %v", err)
	}
	pM17Plain := bobcat.GolayShortParams{Profile: bobcat.ShortM17, Algorithm: bobcat.ShortML}
	sweep33 := make([]int16, 33*24)
	copy(sweep33[5*24:6*24], winM17)
	ref14Hi := ref16Hi[:14]
	if rep32, err := ctx.ShortDecodeBatch(pM17Plain, bobcat.Rx{Policy: polF20, Data: bobcat.LLRInt16(sweep33[:32*24]), Reference: bobcat.LLRInt16(ref14Hi)}, 32, ws, m17Out, nil); err != nil || !rep32.Verify.Accepted || rep32.EffectiveLooks != 32 {
		t.Fatalf("expected looks=32 accept, got rep=%+v err=%v", rep32, err)
	}
	if _, err := ctx.ShortDecodeBatch(pM17Plain, bobcat.Rx{Policy: polF20, Data: bobcat.LLRInt16(sweep33), Reference: bobcat.LLRInt16(ref14Hi)}, 33, ws, m17Out, nil); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on non-power-of-two looks=33, got %v", err)
	}
}


func TestWave4PlanDiagGrayChase2CcsdsAndDminTail(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	// 1. Precompiled Plan RS(26,9) batch=2 + RsGrayChase2 + len(reports) > words + HardDiag & SoftDiag
	rsP := bobcat.Rs1bParams{
		N:          26,
		K:          9,
		Polynomial: 0x11D,
		FCR:        0,
		Prim:       1,
		Basis:      bobcat.BasisPoly,
		SoftMode:   bobcat.RsGrayChase2,
	}
	rsPlan, err := ctx.NewPlanRs1b(rsP, 2)
	if err != nil {
		t.Fatal(err)
	}
	defer rsPlan.Close()
	if g := rsPlan.Geometry(); g.Codec != bobcat.CodecRs1b || g.DataBytes != 18 || g.WireBytes != 52 || g.DecodedBytes() != 52 {
		t.Fatalf("unexpected RS1B Plan geometry: %+v", g)
	}
	ws, err := rsPlan.NewWorkspace()
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	msgs := make([]byte, 18)
	for i := range msgs {
		msgs[i] = byte(0x31 + i*11)
	}
	cws := make([]byte, 52)
	if err := rsPlan.Encode(msgs, ws, cws); err != nil {
		t.Fatal(err)
	}

	// len(reports) > words (B-11) leaves trailing reports[2] untouched
	hardReps := make([]bobcat.HardResult, 3)
	hardReps[2].Corrected = 777
	hardOut := make([]byte, 52)
	rxHard := append([]byte(nil), cws...)
	erMask := make([]byte, 52)
	rxHard[0] ^= 0xAA
	rxHard[3] ^= 0x55
	erMask[3] = 0xFF
	if err := ctx.Rs1bDecode(rsP, 2, rxHard, erMask, ws, hardOut, hardReps); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(hardOut, cws) || hardReps[0].ErasedUsed != 1 || hardReps[2].Corrected != 777 {
		t.Fatalf("Rs1bDecode oversized reports / ErasedUsed mismatch: %+v", hardReps)
	}
	if _, err := ws.HardDiag(nil); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected HardDiag cleared after BOBCAT_OK, got %v", err)
	}

	// Uncorrectable word 1 -> HardDiag reports FailingWordIndex == 1, then BOBCAT_OK clears it
	badHard := append([]byte(nil), cws...)
	for e := 0; e < 9; e++ {
		badHard[26+e*2] ^= byte(0x11 + e)
	}
	fillSentinel(hardOut, 0xCC)
	if err := rsPlan.Decode(badHard, nil, ws, hardOut, hardReps); !errors.Is(err, bobcat.ErrUncorrectable) {
		t.Fatalf("expected ErrUncorrectable on 9 byte errors, got %v", err)
	}
	if !allBytesEqual(hardOut, 0xCC) {
		t.Fatalf("VTC violation on failed Plan.Decode")
	}
	diagH := make([]bobcat.HardResult, 2)
	nH, err := ws.HardDiag(diagH)
	if err != nil || nH != 2 || diagH[1].Status != bobcat.StatusUncorrectable || diagH[1].FailingWordIndex != 1 {
		t.Fatalf("unexpected HardDiag: n=%d err=%v diag=%+v", nH, err, diagH)
	}
	if err := rsPlan.Decode(cws, nil, ws, hardOut, hardReps[:2]); err != nil {
		t.Fatal(err)
	}
	if _, err := ws.HardDiag(nil); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected HardDiag cleared after subsequent BOBCAT_OK, got %v", err)
	}

	// Soft Gray-Chase2 recovers 9 weak single-bit flips across 9 distinct bytes (> hard t=8)
	llrs := encodeBitsToLLR16(cws, 52*8, 4096)
	for w := 0; w < 2; w++ {
		base := w * 26 * 8
		for e := 0; e < 9; e++ {
			pos := base + (e*2+1)*8 + (e % 5)
			weak := int16(18 + e*4)
			if llrs[pos] > 0 {
				llrs[pos] = -weak
			} else {
				llrs[pos] = weak
			}
		}
	}
	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 8
	pol.Looks = 2
	softReps := make([]bobcat.SoftResult, 3)
	softReps[2].Corrected = 999
	softOut := make([]byte, 52)
	if err := rsPlan.DecodeSoft(bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(llrs)}, nil, ws, softOut, softReps); err != nil {
		t.Fatalf("Plan.DecodeSoft(RsGrayChase2) failed: %v", err)
	}
	if !bytes.Equal(softOut, cws) || !softReps[0].Verify.Accepted || !softReps[1].Verify.Accepted || softReps[2].Corrected != 999 {
		t.Fatalf("RsGrayChase2 mismatch: reps=%+v", softReps)
	}

	// 2. Plan OSD with N=0, K=0 preset inference + OsdFlagDminTail + SoftDiag lifecycle
	osdPlan, err := ctx.NewPlanOsd(bobcat.OsdParams{
		Profile: bobcat.OsdEBCH128,
		Order:   2,
		Flags:   bobcat.OsdFlagDminTail,
	})
	if err != nil {
		t.Fatal(err)
	}
	defer osdPlan.Close()
	if err := ws.Ensure(osdPlan.Geometry().WorkspaceBytes); err != nil {
		t.Fatal(err)
	}
	oMsg := []byte{0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0}
	oCW := make([]byte, 16)
	if err := osdPlan.Encode(oMsg, ws, oCW); err != nil {
		t.Fatal(err)
	}
	zero128 := make([]int16, 128)
	zeroSyncRef := make([]int16, 32)
	for i := range zeroSyncRef {
		zeroSyncRef[i] = 2560
	}
	oOut := make([]byte, 8)
	fillSentinel(oOut, 0xDD)
	pol1 := bobcat.NewVerifyPolicy()
	pol1.OddsBits = 12
	if _, err := osdPlan.DecodeSoftOne(bobcat.Rx{
		Policy:    pol1,
		Data:      bobcat.LLRInt16(zero128),
		Reference: bobcat.LLRInt16(zeroSyncRef),
	}, nil, ws, oOut); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on zero OSD LLRs, got %v", err)
	}
	if !allBytesEqual(oOut, 0xDD) {
		t.Fatalf("VTC violation on rejected Plan.DecodeSoftOne")
	}
	sDiag, err := ws.SoftDiag()
	if err != nil || sDiag.Verify.Accepted || (sDiag.Verify.Flags&bobcat.VerifyFlagH0) == 0 {
		t.Fatalf("expected rejected H0 SoftDiag, got (%+v, %v)", sDiag, err)
	}
	oLLR := encodeBitsToLLR16(oCW, 128, 2560)
	for _, pos := range []int{2, 19, 44, 71, 99, 121} {
		if oLLR[pos] > 0 {
			oLLR[pos] = -100
		} else {
			oLLR[pos] = 100
		}
	}
	// Without Reference sync observations, OsdFlagDminTail enforces BOBCAT_CHECK_SYNC and rejects cleanly
	if _, err := osdPlan.DecodeSoftOne(bobcat.Rx{Policy: pol1, Data: bobcat.LLRInt16(oLLR)}, nil, ws, oOut); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified without Reference on OsdFlagDminTail, got %v", err)
	}
	oRef := make([]int16, 32)
	for i := range oRef {
		oRef[i] = 2560
	}
	oRep, err := osdPlan.DecodeSoftOne(bobcat.Rx{Policy: pol1, Data: bobcat.LLRInt16(oLLR), Reference: bobcat.LLRInt16(oRef)}, nil, ws, oOut)
	if err != nil || !oRep.Verify.Accepted || !bytes.Equal(oOut, oMsg) {
		t.Fatalf("OsdFlagDminTail decode failed: err=%v rep=%+v", err, oRep)
	}
	if _, err := ws.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected SoftDiag cleared after BOBCAT_OK, got %v", err)
	}

	// 3. Unified TrellisCCSDSRS via Plan & ViterbiWavaDecode (interleave=1, 223 B payload -> 512 B coded)
	ccsdsP := bobcat.ViterbiWavaParams{
		Constraint:  7,
		DataBits:    2040,
		G0:          0x4F,
		G1:          0x6D,
		Invert:      2,
		Termination: bobcat.ZeroTail,
		Puncture:    1,
		Period:      1,
		List:        32,
		Profile:     bobcat.TrellisCCSDSRS,
		Interleave:  1,
	}
	ccsdsPlan, err := ctx.NewPlanViterbiWava(ccsdsP)
	if err != nil {
		t.Fatal(err)
	}
	defer ccsdsPlan.Close()
	if err := ws.Ensure(ccsdsPlan.Geometry().WorkspaceBytes); err != nil {
		t.Fatal(err)
	}
	ccsdsMsg := make([]byte, 223)
	for i := range ccsdsMsg {
		ccsdsMsg[i] = byte((i*37 + 13) & 0xFF)
	}
	ccsdsCoded := make([]byte, ccsdsPlan.Geometry().WireBytes)
	if err := ccsdsPlan.Encode(ccsdsMsg, ws, ccsdsCoded); err != nil {
		t.Fatalf("CCSDS-RS Plan.Encode failed: %v", err)
	}
	ccsdsLLR := encodeBitsToLLR16(ccsdsCoded, ccsdsPlan.Geometry().WireBits, 2400)
	ccsdsRef := make([]int16, 64)
	for i := range ccsdsRef {
		ccsdsRef[i] = 2400
	}
	ccsdsPol := bobcat.NewVerifyPolicy()
	ccsdsPol.OddsBits = 8
	ccsdsOut := make([]byte, 223)
	cRep, err := ctx.ViterbiWavaDecode(ccsdsP, bobcat.Rx{
		Policy:    ccsdsPol,
		Data:      bobcat.LLRInt16(ccsdsLLR),
		Reference: bobcat.LLRInt16(ccsdsRef),
	}, ws, ccsdsOut)
	if err != nil || !cRep.Verify.Accepted || !bytes.Equal(ccsdsOut, ccsdsMsg) {
		t.Fatalf("unified ViterbiWavaDecode(TrellisCCSDSRS) failed: err=%v rep=%+v", err, cRep)
	}
}


type cgocheckEmbeddedFrame struct {
	Next   *cgocheckEmbeddedFrame
	Tag    *int
	Msg    [64]byte
	CW     [64]byte
	Dec    [64]byte
	Mask   [64]byte
	Gen    [16]byte
	LLR16  [512]int16
	Ref16  [64]int16
	LLR8   [512]int8
	Out8   [512]int8
	VarQ24 [32]uint32
}

func TestWave4R2DminTail31v32AdsbPlanCloseRaceAndEmbeddedCgocheck(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, bobcat.FlagExperimentalADSB)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	// 1. R1-P0-01 + R1-P1-04: DMIN_TAIL 31-vs-32 nonzero post-scale reference gate & geometry metadata
	osdDminP := bobcat.OsdParams{
		Profile: bobcat.OsdEBCH128,
		Order:   2,
		Flags:   bobcat.OsdFlagDminTail,
	}
	osdStockP := bobcat.OsdParams{
		Profile: bobcat.OsdEBCH128,
		Order:   2,
	}
	dminPlan, err := ctx.NewPlanOsd(osdDminP)
	if err != nil {
		t.Fatal(err)
	}
	defer dminPlan.Close()
	dminGeom := dminPlan.Geometry()
	if dminGeom.MinLooks != 1 || (dminGeom.MandatoryChecks&bobcat.CheckSync) == 0 {
		t.Fatalf("unexpected DMIN_TAIL geometry: %+v", dminGeom)
	}

	rsBatchPlan, err := ctx.NewPlanRs1b(bobcat.Rs1bParams{
		N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1,
		Basis: bobcat.BasisPoly, SoftMode: bobcat.RsGmdChase,
	}, 3)
	if err != nil {
		t.Fatal(err)
	}
	defer rsBatchPlan.Close()
	if rsBatchPlan.Geometry().MinLooks != 3 {
		t.Fatalf("expected multi-word RS1B Plan MinLooks=3, got %d", rsBatchPlan.Geometry().MinLooks)
	}

	ws, err := dminPlan.NewWorkspace()
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()

	msg := []byte{0x5A, 0xC3, 0x19, 0xE7, 0x42, 0x8B, 0xD0, 0x6F}
	cw := make([]byte, 16)
	if err := dminPlan.Encode(msg, ws, cw); err != nil {
		t.Fatal(err)
	}
	llrs := encodeBitsToLLR16(cw, 128, 2400)
	for _, pos := range []int{2, 19, 47, 91} {
		llrs[pos] = -llrs[pos] / 8
	}
	pol := bobcat.NewVerifyPolicy()
	pol.Looks = dminGeom.MinLooks
	pol.RequiredChecks = dminGeom.MandatoryChecks
	pol.OddsBits = 8

	// 31 zeros + 1 positive reference -> MUST be rejected (direct and Plan)
	ref1 := make([]int16, 32)
	ref1[0] = 2600
	sentinel := make([]byte, 8)
	fillSentinel(sentinel, 0xEE)
	if _, err := ctx.OsdDecode(osdDminP, bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref1),
	}, ws, sentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on 1/32 nonzero ref (direct), got %v", err)
	}
	if !allBytesEqual(sentinel, 0xEE) {
		t.Fatalf("VTC destination mutated on 1/32 nonzero ref")
	}
	if _, err := dminPlan.DecodeSoftOne(bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref1),
	}, nil, ws, sentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on 1/32 nonzero ref (Plan), got %v", err)
	}

	// 31 positive + 1 zero reference -> MUST also be rejected
	ref31 := make([]int16, 32)
	for i := 0; i < 31; i++ {
		ref31[i] = 2600
	}
	if _, err := ctx.OsdDecode(osdDminP, bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref31),
	}, ws, sentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on 31/32 nonzero ref (direct), got %v", err)
	}
	if _, err := dminPlan.DecodeSoftOne(bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref31),
	}, nil, ws, sentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified on 31/32 nonzero ref (Plan), got %v", err)
	}
	if !allBytesEqual(sentinel, 0xEE) {
		t.Fatalf("VTC destination mutated on 31/32 nonzero ref")
	}

	// 32 positive references -> MUST be accepted with VerifyFlagExperimental
	ref32 := make([]int16, 32)
	for i := range ref32 {
		ref32[i] = 2600
	}
	decDmin := make([]byte, 8)
	repDmin, err := dminPlan.DecodeSoftOne(bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref32),
	}, nil, ws, decDmin)
	if err != nil || !repDmin.Verify.Accepted || !bytes.Equal(decDmin, msg) {
		t.Fatalf("32/32 nonzero ref DMIN_TAIL failed: err=%v rep=%+v", err, repDmin)
	}
	if (repDmin.Verify.Flags & bobcat.VerifyFlagExperimental) == 0 {
		t.Fatalf("expected VerifyFlagExperimental on DMIN_TAIL result, flags=%#x", repDmin.Verify.Flags)
	}
	decStock := make([]byte, 8)
	repStock, err := ctx.OsdDecode(osdStockP, bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref32),
	}, ws, decStock)
	if err != nil || !bytes.Equal(decStock, msg) || repDmin.Verify.LogPostRatio < repStock.Verify.LogPostRatio {
		t.Fatalf("stock OSD comparison failed: err=%v dmin=%d stock=%d",
			err, repDmin.Verify.LogPostRatio, repStock.Verify.LogPostRatio)
	}

	// 2. R1-P1-08: Stale SoftDiag cleared after standalone Verify and after early validation failure
	vNeed, err := bobcat.VerifyWorkspaceBytes(4)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(vNeed); err != nil {
		t.Fatal(err)
	}
	if _, err := dminPlan.DecodeSoftOne(bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref31),
	}, nil, ws, sentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatal(err)
	}
	if _, err := ws.SoftDiag(); err != nil {
		t.Fatalf("expected SoftDiag after rejection, got %v", err)
	}
	vPol := bobcat.NewVerifyPolicy()
	vPol.OddsBits = 19
	vPol.Looks = 1
	vEv := bobcat.Evidence{
		Flags:       bobcat.VerifyFlagComplete,
		OmittedHi:   bobcat.LogZero,
		ReferenceLo: 1310720,
	}
	vCands := []bobcat.Candidate{
		{LogMassLo: 0, LogMassHi: 0, Index: 0, Checked: bobcat.CheckReencode},
		{LogMassLo: -1310720, LogMassHi: -1310720, Index: 1, Checked: bobcat.CheckReencode},
	}
	vRes, err := ctx.Verify(vPol, vEv, vCands, ws)
	if err != nil || !vRes.Accepted {
		t.Fatalf("Verify failed: err=%v res=%+v", err, vRes)
	}
	if _, err := ws.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected SoftDiag cleared after standalone Verify, got %v", err)
	}

	if _, err := dminPlan.DecodeSoftOne(bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref31),
	}, nil, ws, sentinel); !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatal(err)
	}
	if _, err := ws.SoftDiag(); err != nil {
		t.Fatal(err)
	}
	if _, err := dminPlan.DecodeAdsb(bobcat.Rx{
		Policy: pol, Data: bobcat.LLRInt16(llrs), Reference: bobcat.LLRInt16(ref32),
	}, make([]int16, 112), ws, sentinel); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg on wrong-codec DecodeAdsb, got %v", err)
	}
	if _, err := ws.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected SoftDiag cleared after early validation error, got %v", err)
	}

	// 3. R1-P1-01: Compiled ADS-B Plan DecodedBytes() == 14 round-trip
	adsbP := bobcat.AdsbParams{
		Flags:        bobcat.FlagExperimentalADSB,
		KnownAddress: bobcat.NoIndex,
		BurstStart:   bobcat.NoIndex,
	}
	adsbPlan, err := ctx.NewPlanAdsb(adsbP)
	if err != nil {
		t.Fatal(err)
	}
	defer adsbPlan.Close()
	adsbGeom := adsbPlan.Geometry()
	if adsbGeom.DataBytes != 11 || adsbGeom.WireBytes != 14 || adsbGeom.DecodedBytes() != 14 {
		t.Fatalf("unexpected ADS-B plan geometry: %+v decoded=%d", adsbGeom, adsbGeom.DecodedBytes())
	}
	adsbWS, err := adsbPlan.NewWorkspace()
	if err != nil {
		t.Fatal(err)
	}
	defer adsbWS.Close()
	adsbPay := []byte{0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC}
	adsbWire := make([]byte, adsbGeom.WireBytes)
	if err := adsbPlan.Encode(adsbPay, adsbWS, adsbWire); err != nil {
		t.Fatal(err)
	}
	adsbLLR := encodeBitsToLLR16(adsbWire, 112, 3200)
	adsbSums := make([]int16, 112)
	for i := range adsbSums {
		adsbSums[i] = 3200
	}
	adsbAuxBytes := unsafe.Slice((*byte)(unsafe.Pointer(&adsbSums[0])), len(adsbSums)*2)
	adsbPol := bobcat.NewVerifyPolicy()
	adsbPol.Looks = adsbGeom.MinLooks
	adsbPol.FaBits = 24
	adsbPol.RequiredChecks = adsbGeom.MandatoryChecks
	adsbPol.OddsBits = 10
	adsbRx := bobcat.Rx{
		Policy:    adsbPol,
		Data:      bobcat.LLRInt16(adsbLLR),
		Reference: bobcat.LLRInt16(ref32),
	}
	adsbOut1 := make([]byte, adsbGeom.DecodedBytes())
	adsbRep1, err := adsbPlan.DecodeAdsb(adsbRx, adsbSums, adsbWS, adsbOut1)
	if err != nil || !adsbRep1.Verify.Accepted || !bytes.Equal(adsbOut1, adsbWire) {
		t.Fatalf("Plan.DecodeAdsb failed: err=%v rep=%+v", err, adsbRep1)
	}
	adsbOut2 := make([]byte, adsbGeom.DecodedBytes())
	adsbReps2 := make([]bobcat.SoftResult, 1)
	if err := adsbPlan.DecodeSoft(adsbRx, adsbAuxBytes, adsbWS, adsbOut2, adsbReps2); err != nil {
		t.Fatalf("Plan.DecodeSoft(ADSB) failed: %v", err)
	}
	if !adsbReps2[0].Verify.Accepted || !bytes.Equal(adsbOut2, adsbWire) {
		t.Fatalf("Plan.DecodeSoft(ADSB) output mismatch")
	}

	// 4. R1-P0-04: Concurrent batch-1 Plan.DecodeSoft + Plan.Close race test (zero deadlock)
	rxClean := bobcat.Rx{
		Policy:    pol,
		Data:      bobcat.LLRInt16(llrs),
		Reference: bobcat.LLRInt16(ref32),
	}
	var totalSucceeded atomic.Int64
	for round := 0; round < 24; round++ {
		racePlan, err := ctx.NewPlanOsd(osdDminP)
		if err != nil {
			t.Fatal(err)
		}
		var wg sync.WaitGroup
		const workers = 4
		workerWS := make([]*bobcat.Workspace, workers)
		for g := 0; g < workers; g++ {
			wsLocal, wErr := bobcat.NewWorkspace(dminGeom.WorkspaceBytes)
			if wErr != nil {
				for j := 0; j < g; j++ {
					workerWS[j].Close()
				}
				t.Fatalf("worker workspace allocation failed on round %d: %v", round, wErr)
			}
			workerWS[g] = wsLocal
		}
		ready := make(chan struct{}, workers)
		firstDone := make(chan struct{}, workers)
		start := make(chan struct{})
		cancel := make(chan struct{})
		roundTimer := time.NewTimer(10 * time.Second)
		wg.Add(workers)
		for g := 0; g < workers; g++ {
			localWS := workerWS[g]
			go func() {
				defer wg.Done()
				defer localWS.Close()
				outBuf := make([]byte, 8)
				reps := make([]bobcat.SoftResult, 1)
				ready <- struct{}{}
				select {
				case <-start:
				case <-cancel:
					return
				}
				for it := 0; it < 20; it++ {
					dErr := racePlan.DecodeSoft(rxClean, nil, localWS, outBuf, reps)
					if dErr == nil {
						totalSucceeded.Add(1)
						if it == 0 {
							select {
							case firstDone <- struct{}{}:
							default:
							}
						}
					} else if !errors.Is(dErr, bobcat.ErrBadState) {
						t.Errorf("unexpected concurrent DecodeSoft err: %v", dErr)
						return
					}
				}
			}()
		}
		for g := 0; g < workers; g++ {
			select {
			case <-ready:
			case <-roundTimer.C:
				close(cancel)
				wg.Wait()
				racePlan.Close()
				t.Fatalf("concurrent Plan.DecodeSoft worker readiness timed out on round %d", round)
			}
		}
		wg.Add(1)
		go func() {
			defer wg.Done()
			select {
			case <-firstDone:
			case <-time.After(5 * time.Second):
			}
			racePlan.Close()
		}()
		close(start)
		done := make(chan struct{})
		go func() {
			wg.Wait()
			close(done)
		}()
		select {
		case <-done:
			roundTimer.Stop()
		case <-roundTimer.C:
			t.Fatalf("concurrent Plan.DecodeSoft + Plan.Close timed out on round %d", round)
		}
	}
	if totalSucceeded.Load() == 0 {
		t.Fatalf("expected >= 1 concurrent Plan.DecodeSoft call to succeed before Close()")
	}

	// 5. R1-P1-15: Embedded arrays inside pointer-bearing Go heap struct under GOEXPERIMENT=cgocheck2
	tagVal := 42
	peer := &cgocheckEmbeddedFrame{Tag: &tagVal}
	holder := &cgocheckEmbeddedFrame{Next: peer, Tag: &tagVal}
	peer.Next = holder // cyclic unpinned Go heap pointers inside both enclosing structs!

	copy(holder.Msg[:8], msg)
	for i := range holder.Ref16 {
		holder.Ref16[i] = 2600
	}
	if err := dminPlan.Encode(holder.Msg[:8], ws, holder.CW[:16]); err != nil {
		t.Fatal(err)
	}
	for i := 0; i < 128; i++ {
		if getBitMSB(holder.CW[:16], i) == 0 {
			holder.LLR16[i] = 2600
		} else {
			holder.LLR16[i] = -2600
		}
	}
	embReps := make([]bobcat.SoftResult, 1)
	if err := dminPlan.DecodeSoft(bobcat.Rx{
		Policy:    pol,
		Data:      bobcat.LLRInt16(holder.LLR16[:128]),
		Reference: bobcat.LLRInt16(holder.Ref16[:32]),
	}, nil, ws, holder.Dec[:8], embReps); err != nil {
		t.Fatalf("embedded-array Plan.DecodeSoft failed: %v", err)
	}
	if !bytes.Equal(holder.Dec[:8], msg) {
		t.Fatalf("embedded-array Plan.DecodeSoft mismatch")
	}

	// Custom OSD generator slice backed by holder.Gen + Quantize + LlrAccumulate + VaraHfQrn
	for r := 0; r < 8; r++ {
		holder.Gen[r*2] = byte(1 << uint(7-r))
		holder.Gen[r*2+1] = byte(1 << uint(7-r))
	}
	custPlan, err := ctx.NewPlanOsd(bobcat.OsdParams{
		Profile:   bobcat.OsdCustom,
		Order:     1,
		N:         16,
		K:         8,
		Generator: holder.Gen[:16],
	})
	if err != nil {
		t.Fatalf("embedded-array custom NewPlanOsd failed: %v", err)
	}
	custPlan.Close()

	if err := ctx.QuantizeInt8(bobcat.NewChannelModel(), holder.LLR16[:32], holder.Out8[:32]); err != nil {
		t.Fatalf("embedded-array QuantizeInt8 failed: %v", err)
	}
	if err := ctx.QuantizeInt16(bobcat.NewChannelModel(), holder.LLR16[:32], holder.LLR16[64:96]); err != nil {
		t.Fatalf("embedded-array QuantizeInt16 failed: %v", err)
	}
	if err := ctx.LlrAccumulate(holder.LLR16[128:160], holder.Out8[:32], holder.Mask[:32], 2); err != nil {
		t.Fatalf("embedded-array LlrAccumulate failed: %v", err)
	}
	if err := ctx.LlrFinalizeInt8(holder.LLR16[128:160], holder.LLR8[:32]); err != nil {
		t.Fatalf("embedded-array LlrFinalizeInt8 failed: %v", err)
	}
	qrnP := bobcat.QrnParams{Symbols: 4, Tones: 8, Pilots: 5, FloorQ24: 65536, NominalQ24: 16777216}
	if err := ctx.VaraHfQrn(qrnP, holder.LLR16[:20], holder.LLR16[32:64], holder.VarQ24[:4], holder.LLR16[200:232]); err != nil {
		t.Fatalf("embedded-array VaraHfQrn failed: %v", err)
	}
	runtime.KeepAlive(holder)
	runtime.KeepAlive(peer)
}

func TestWave4R3DiagSafetyZeroWorkspaceAndRsBounds(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatal(err)
	}
	defer ctx.Close()

	ebchP := bobcat.OsdParams{Profile: bobcat.OsdEBCH128, Order: 2, N: 128, K: 64}
	ebchWSBytes, err := bobcat.OsdWorkspaceBytes(ebchP)
	if err != nil {
		t.Fatal(err)
	}
	ws, err := bobcat.NewWorkspace(ebchWSBytes)
	if err != nil {
		t.Fatal(err)
	}
	defer ws.Close()
	softMagicU64 := [1]uint64{0x4243534F46544447}
	softMagicPay := unsafe.Slice((*byte)(unsafe.Pointer(&softMagicU64[0])), 8)
	ebchCW := make([]byte, 16)
	if err := ctx.OsdEncode(ebchP, softMagicPay, ws, ebchCW); err != nil {
		t.Fatal(err)
	}
	if _, err := ws.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState after eBCH128 soft-magic encode, got %v", err)
	}
	ebchPlan, err := ctx.NewPlanOsd(ebchP)
	if err != nil {
		t.Fatal(err)
	}
	defer ebchPlan.Close()
	if err := ebchPlan.Encode(softMagicPay, ws, ebchCW); err != nil {
		t.Fatal(err)
	}
	if _, err := ws.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState after compiled eBCH128 soft-magic encode, got %v", err)
	}

	qr2hP := bobcat.OsdParams{Profile: bobcat.OsdQR2H, Order: 2, N: 352, K: 128}
	qr2hWSBytes, err := bobcat.OsdWorkspaceBytes(qr2hP)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(qr2hWSBytes); err != nil {
		t.Fatal(err)
	}
	hardMagicU64 := [2]uint64{0x4243484152444447, 1}
	hardMagicPay := unsafe.Slice((*byte)(unsafe.Pointer(&hardMagicU64[0])), 16)
	qr2hCW := make([]byte, 44)
	if err := ctx.OsdEncode(qr2hP, hardMagicPay, ws, qr2hCW); err != nil {
		t.Fatal(err)
	}
	if _, err := ws.HardDiag(nil); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState after QR2H hard-magic encode, got %v", err)
	}

	nullLLR := make([]int16, 128)
	ref32 := make([]int16, 32)
	for i := range ref32 {
		ref32[i] = 1600
	}
	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 8
	_, err = ctx.OsdDecode(ebchP, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(nullLLR), Reference: bobcat.LLRInt16(ref32)}, ws, make([]byte, 8))
	if !errors.Is(err, bobcat.ErrRejectedUnverified) {
		t.Fatalf("expected ErrRejectedUnverified staging soft diag, got %v", err)
	}
	if _, err := ws.SoftDiag(); err != nil {
		t.Fatalf("expected valid SoftDiag before invalid-handle call, got %v", err)
	}
	if _, err := ctx.VaraHfDecode(nil, ws, make([]byte, 16)); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState on nil VaraState, got %v", err)
	}
	if _, err := ws.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected stale SoftDiag cleared after nil-state VaraHfDecode, got %v", err)
	}

	rsP := bobcat.Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: bobcat.BasisPoly, SoftMode: bobcat.RsGmdChase}
	rsWSB, err := bobcat.Rs1bWorkspaceBytes(rsP, 1)
	if err != nil {
		t.Fatal(err)
	}
	if err := ws.Ensure(rsWSB); err != nil {
		t.Fatal(err)
	}
	corrupt := make([]byte, 26)
	for i := range corrupt {
		corrupt[i] = byte(i*19 + 7)
	}
	if err := ctx.Rs1bDecode(rsP, 1, corrupt, nil, ws, make([]byte, 26), make([]bobcat.HardResult, 1)); !errors.Is(err, bobcat.ErrUncorrectable) {
		t.Fatalf("expected ErrUncorrectable staging hard diag, got %v", err)
	}
	if n, err := ws.HardDiag(nil); err != nil || n != 1 {
		t.Fatalf("expected 1 staged HardDiag, got n=%d err=%v", n, err)
	}
	var nilCtx *bobcat.Context
	if err := nilCtx.Rs1bDecode(rsP, 1, corrupt, nil, ws, make([]byte, 26), make([]bobcat.HardResult, 1)); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState on nil Context, got %v", err)
	}
	if _, err := ws.HardDiag(nil); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected stale HardDiag cleared after nil-Context Rs1bDecode, got %v", err)
	}

	zeroWS, err := bobcat.NewWorkspace(0)
	if err != nil {
		t.Fatal(err)
	}
	defer zeroWS.Close()
	if _, err := zeroWS.SoftDiag(); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState for zero-cap SoftDiag, got %v", err)
	}
	if _, err := zeroWS.HardDiag(nil); !errors.Is(err, bobcat.ErrBadState) {
		t.Fatalf("expected ErrBadState for zero-cap HardDiag, got %v", err)
	}
	if err := ctx.OsdEncode(ebchP, softMagicPay, zeroWS, ebchCW); !errors.Is(err, bobcat.ErrWorkspaceTooSmall) {
		t.Fatalf("expected ErrWorkspaceTooSmall for zero-cap OsdEncode, got %v", err)
	}

	badRs := bobcat.Rs1bParams{N: 0x10000001, K: 1}
	badLLR := make([]int8, 128)
	if err := ctx.Rs1bDecodeSoft(badRs, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt8(badLLR)}, 16, nil, ws, make([]byte, 16), make([]bobcat.SoftResult, 16)); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg for p.N > 255 in Rs1bDecodeSoft, got %v", err)
	}
}
