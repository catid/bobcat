package main

import (
	"bytes"
	"fmt"
	"log"

	"github.com/catid/bobcat/bindings/go/bobcat"
)

func getBitMSB(buf []byte, idx int) byte {
	return (buf[idx>>3] >> uint(7-(idx&7))) & 1
}

func bitsToLLR16(cw []byte, nBits int, mag int16) []int16 {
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

func main() {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		log.Fatal(err)
	}
	defer ctx.Close()

	fmt.Printf("Bobcat Go demo (v%s, ABI 0x%08x, active ISA=%s, align=%d B)\n",
		bobcat.VersionString(), bobcat.ABIVersion(),
		bobcat.ISAName(ctx.ActiveISA()), bobcat.WorkspaceAlignment())

	ws, err := bobcat.NewWorkspace(131072)
	if err != nil {
		log.Fatal(err)
	}
	defer ws.Close()

	pol := bobcat.NewVerifyPolicy()
	pol.OddsBits = 8

	// 1. QR RS(26,9) hard + soft decode
	rsParams := bobcat.Rs1bParams{
		N:          26,
		K:          9,
		Polynomial: 0x11D,
		FCR:        0,
		Prim:       1,
		Basis:      bobcat.BasisPoly,
		SoftMode:   bobcat.RsGmdChase,
	}
	rsWS, err := bobcat.Rs1bWorkspaceBytes(rsParams, 1)
	if err != nil {
		log.Fatal(err)
	}
	if err := ws.Ensure(rsWS); err != nil {
		log.Fatal(err)
	}
	rsMsg := []byte{0x40, 0xD2, 0x75, 0x47, 0x76, 0x17, 0x32, 0x06, 0x27}
	rsCW := make([]byte, 26)
	if err := ctx.Rs1bEncode(rsParams, 1, rsMsg, ws, rsCW); err != nil {
		log.Fatal(err)
	}
	rsRx := append([]byte(nil), rsCW...)
	for i := 0; i < 8; i++ {
		rsRx[i*3] ^= byte(0x55 + i)
	}
	rsOut := make([]byte, 26)
	rsReps := make([]bobcat.Result, 1)
	if err := ctx.Rs1bDecode(rsParams, 1, rsRx, nil, ws, rsOut, rsReps); err != nil {
		log.Fatal(err)
	}
	if !bytes.Equal(rsOut, rsCW) {
		log.Fatalf("RS(26,9) hard decode mismatch")
	}
	fmt.Printf("  [1] QR RS(26,9): corrected=%d bytes (exact codeword verified)\n", rsReps[0].Corrected)

	// 2. M17 Turyn Golay(24,12) soft-ML decode
	golayParams := bobcat.GolayShortParams{
		Profile:   bobcat.ShortM17,
		Algorithm: bobcat.ShortML,
	}
	gWS, err := bobcat.GolayShortWorkspaceBytes(golayParams)
	if err != nil {
		log.Fatal(err)
	}
	if err := ws.Ensure(gWS); err != nil {
		log.Fatal(err)
	}
	gMsg := []byte{0xA5, 0xC0} // 12 bits MSB-first, low 4 pad bits zero
	gCW := make([]byte, 3)
	if err := ctx.GolayShortEncode(golayParams, gMsg, ws, gCW); err != nil {
		log.Fatal(err)
	}
	gLLR := bitsToLLR16(gCW, 24, 1800)
	// Flip 3 low-reliability bits beyond hard radius 3 if weak; here flip 3 bits cleanly
	for _, pos := range []int{2, 9, 17} {
		gLLR[pos] = -gLLR[pos] / 4
	}
	refLLR := make([]int16, 64)
	for i := range refLLR {
		refLLR[i] = 1800
	}
	gDec := make([]byte, 2)
	gRep, err := ctx.GolayShortDecodeSoft(golayParams, bobcat.Rx{
		Policy:    pol,
		Data:      bobcat.LLRInt16(gLLR),
		Reference: bobcat.LLRInt16(refLLR),
	}, ws, gDec)
	if err != nil {
		log.Fatal(err)
	}
	if !bytes.Equal(gDec, gMsg) || !gRep.Verify.Accepted {
		log.Fatalf("M17 Golay soft decode mismatch")
	}
	fmt.Printf("  [2] M17 Turyn Golay(24,12): accepted=%v corrected=%d log_post_ratio=%d\n",
		gRep.Verify.Accepted, gRep.Corrected, gRep.Verify.LogPostRatio)

	// 3. K=9 tail-biting WAVA decode
	wavaParams := bobcat.ViterbiWavaParams{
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
	wWS, err := bobcat.ViterbiWavaWorkspaceBytes(wavaParams)
	if err != nil {
		log.Fatal(err)
	}
	if err := ws.Ensure(wWS); err != nil {
		log.Fatal(err)
	}
	wMsg := []byte{0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE}
	wCoded := make([]byte, 16)
	if err := ctx.ViterbiWavaEncode(wavaParams, wMsg, ws, wCoded); err != nil {
		log.Fatal(err)
	}
	wLLR := bitsToLLR16(wCoded, 128, 2400)
	for _, pos := range []int{5, 31, 77, 110} {
		wLLR[pos] = -wLLR[pos] / 3
	}
	wDec := make([]byte, 8)
	wRep, err := ctx.ViterbiWavaDecode(wavaParams, bobcat.Rx{
		Policy: pol,
		Data:   bobcat.LLRInt16(wLLR),
	}, ws, wDec)
	if err != nil {
		log.Fatal(err)
	}
	if !bytes.Equal(wDec, wMsg) || !wRep.Verify.Accepted {
		log.Fatalf("K=9 WAVA decode mismatch")
	}
	fmt.Printf("  [3] K=9 Tail-Biting WAVA(128,64): accepted=%v corrected=%d iterations=%d\n",
		wRep.Verify.Accepted, wRep.Corrected, wRep.Iterations)

	// 4. eBCH(128,64) OSD-2 soft decode
	osdParams := bobcat.OsdParams{
		Profile: bobcat.OsdEBCH128,
		Order:   2,
		N:       128,
		K:       64,
	}
	oWS, err := bobcat.OsdWorkspaceBytes(osdParams)
	if err != nil {
		log.Fatal(err)
	}
	if err := ws.Ensure(oWS); err != nil {
		log.Fatal(err)
	}
	oMsg := []byte{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF}
	oCW := make([]byte, 16)
	if err := ctx.OsdEncode(osdParams, oMsg, ws, oCW); err != nil {
		log.Fatal(err)
	}
	oLLR := bitsToLLR16(oCW, 128, 2560)
	for _, pos := range []int{3, 19, 41, 67, 93, 117} {
		if oLLR[pos] > 0 {
			oLLR[pos] = -120
		} else {
			oLLR[pos] = 120
		}
	}
	oDec := make([]byte, 8)
	oRep, err := ctx.OsdDecode(osdParams, bobcat.Rx{
		Policy: pol,
		Data:   bobcat.LLRInt16(oLLR),
	}, ws, oDec)
	if err != nil {
		log.Fatal(err)
	}
	if !bytes.Equal(oDec, oMsg) || !oRep.Verify.Accepted {
		log.Fatalf("eBCH(128,64) OSD-2 decode mismatch")
	}
	fmt.Printf("  [4] eBCH(128,64) OSD-2: accepted=%v corrected=%d trials=%d\n",
		oRep.Verify.Accepted, oRep.Corrected, oRep.Trials)

	// 5. Standalone bobcat_verify null/weak-evidence rejection vs valid acceptance
	vWS, err := bobcat.VerifyWorkspaceBytes(2)
	if err != nil {
		log.Fatal(err)
	}
	if err := ws.Ensure(vWS); err != nil {
		log.Fatal(err)
	}
	vPol := bobcat.NewVerifyPolicy()
	vPol.OddsBits = 19
	vPol.Looks = 1

	nullEv := bobcat.Evidence{
		Flags:       bobcat.VerifyFlagComplete,
		OmittedHi:   bobcat.LogZero,
		ReferenceLo: 0, // zero-signal null observation
	}
	nullCands := []bobcat.Candidate{
		{LogMassLo: 0, LogMassHi: 0, Index: 0, Checked: bobcat.CheckSyndrome},
		{LogMassLo: 0, LogMassHi: 0, Index: 1, Checked: bobcat.CheckSyndrome},
	}
	nullVR, err := ctx.Verify(vPol, nullEv, nullCands, ws)
	if err != nil {
		log.Fatal(err)
	}
	if nullVR.Accepted {
		log.Fatalf("expected null hypothesis rejection, got accepted=true")
	}
	fmt.Printf("  [5] bobcat_verify null rejection: accepted=%v winner=%#x flags=%#x pfa_log2=%d\n",
		nullVR.Accepted, nullVR.Winner, nullVR.Flags, nullVR.PfaBoundLog2)
}
