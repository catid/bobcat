package bobcat_test

import (
	"bytes"
	"errors"
	"runtime"
	"sync"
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
	if got := bobcat.VersionString(); got != "1.0.0" {
		t.Fatalf("VersionString = %q, want 1.0.0", got)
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
	if det < bobcat.ISAScalar || det > bobcat.ISANEON {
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
	if pol.LLRScaleQ16 != 65536 || pol.Sigma2Q20 != 524288 || pol.EsN0Q20 != 1048576 || pol.FaBits != 20 {
		t.Fatalf("unexpected default VerifyPolicy: %+v", pol)
	}
	q12In := []int16{0, 256, 4096, -4096, 32767, -32768}
	expW8 := []int8{0, 3, 46, -46, 127, -127}
	expW16 := []int16{0, 92, 1477, -1477, 11818, -11819}

	gotW8 := make([]int8, len(q12In))
	if err := ctx.QuantizeInt8(pol, q12In, gotW8); err != nil {
		t.Fatal(err)
	}
	for i := range expW8 {
		if gotW8[i] != expW8[i] {
			t.Fatalf("QuantizeInt8[%d] = %d, want %d", i, gotW8[i], expW8[i])
		}
	}

	gotW16 := make([]int16, len(q12In))
	if err := ctx.QuantizeInt16(pol, q12In, gotW16); err != nil {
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
	reps := make([]bobcat.Result, 4)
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

	// QR Format header (value 0 -> masked 15-bit codeword 0x5412, 2 copies)
	qp := bobcat.QrHeaderParams{Profile: bobcat.QrFormat, Copies: 2}
	qWS, err := bobcat.QrHeaderWorkspaceBytes(qp)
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
	val, qRep, err := ctx.QrHeaderDecodeSoft(qp, bobcat.Rx{Policy: pol, Data: bobcat.LLRInt16(qLLR)}, ws)
	if err != nil {
		t.Fatal(err)
	}
	if val != 0 || !qRep.Verify.Accepted {
		t.Fatalf("QrHeaderDecodeSoft got val=%d rep=%+v", val, qRep)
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
	if err := ctx.QuantizeInt16(pol, []int16{100, 200, 300}, make([]int16, 2)); !errors.Is(err, bobcat.ErrBufferTooSmall) {
		t.Fatalf("expected ErrBufferTooSmall on truncated QuantizeInt16, got %v", err)
	}

	// Zero-value handles fail closed without panicking
	var zeroCtx bobcat.Context
	var zeroWS bobcat.Workspace
	var zeroVara bobcat.VaraState
	zeroCtx.Close()
	zeroWS.Close()
	zeroVara.Close()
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

	// VARA HF deferred
	vp := bobcat.VaraHfParams{K: 128, Rate: bobcat.Rate1_2, Control: bobcat.ControlWAVA}
	if _, err := bobcat.VaraHfWorkspaceBytes(vp); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("VaraHfWorkspaceBytes got %v", err)
	}
	if _, err := bobcat.VaraHfStateBytes(vp); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("VaraHfStateBytes got %v", err)
	}
	if _, err := bobcat.NewVaraState(ctx, vp); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("NewVaraState got %v", err)
	}
	if err := ctx.VaraHfQrn(bobcat.QrnParams{}, make([]int16, 8), make([]int16, 8), make([]uint32, 8), make([]int16, 8)); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("VaraHfQrn got %v", err)
	}
	if err := ctx.VaraHfControlEncode(vp, bobcat.Round{}, ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("VaraHfControlEncode got %v", err)
	}
	if _, _, err := ctx.VaraHfControlDecode(vp, rx, ws); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("VaraHfControlDecode got %v", err)
	}
	if err := ctx.VaraHfEncode(vp, bobcat.Round{}, make([]byte, 16), ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("VaraHfEncode got %v", err)
	}

	// ADS-B requires explicit opt-in on BOTH Context and AdsbParams
	if _, err := ctx.AdsbDecode(bobcat.AdsbParams{}, rx, make([]int16, 16), ws, out); !errors.Is(err, bobcat.ErrExperimentalOptInReq) {
		t.Fatalf("AdsbDecode without opt-in got %v, want ErrExperimentalOptInReq", err)
	}
	ctxExp, err := bobcat.NewContext(bobcat.ISAAuto, bobcat.FlagExperimentalADSB)
	if err != nil {
		t.Fatal(err)
	}
	defer ctxExp.Close()
	if _, err := ctxExp.AdsbDecode(bobcat.AdsbParams{Flags: bobcat.FlagExperimentalADSB}, rx, make([]int16, 16), ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("AdsbDecode with dual opt-in got %v, want ErrUnsupportedProfile", err)
	}

	// BLE & RFID deferred
	if _, err := bobcat.BleWorkspaceBytes(bobcat.BleParams{Spreading: 8}); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("BleWorkspaceBytes got %v", err)
	}
	if err := ctx.BleEncode(bobcat.BleParams{Spreading: 8}, make([]byte, 8), ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("BleEncode got %v", err)
	}
	if _, err := ctx.BleDecode(bobcat.BleParams{Spreading: 8}, rx, ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("BleDecode got %v", err)
	}
	if _, err := bobcat.RfidWorkspaceBytes(bobcat.RfidParams{Profile: bobcat.RfidEPC}); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("RfidWorkspaceBytes got %v", err)
	}
	if _, err := ctx.RfidDecode(bobcat.RfidParams{Profile: bobcat.RfidEPC}, rx, ws, out); !errors.Is(err, bobcat.ErrUnsupportedProfile) {
		t.Fatalf("RfidDecode got %v", err)
	}
	if !allBytesEqual(out, 0xCC) {
		t.Fatalf("VTC violation on deferred wireless APIs")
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
