package main

import (
	"bytes"
	"fmt"
	"log"

	"github.com/catid/bobcat/bindings/go/bobcat"
	"github.com/catid/bobcat/bindings/go/bobcat/softdecision"
)

func main() {
	fmt.Printf("Bobcat Go demo (v%s, ABI 0x%08x, detected FEC ISA=%s, align=%d B)\n",
		bobcat.VersionString(), bobcat.ABIVersion(),
		bobcat.ISAName(bobcat.DetectedISA()), bobcat.WorkspaceAlignment())

	// 1. Primary BOBCAT_1.0 (512, 256) Bit-FEC + Sip40 authentication
	{
		const nBits, kBits uint32 = 512, 256
		var macKey, whtKey [16]byte
		for i := 0; i < 16; i++ {
			macKey[i] = byte(0x21 + i)
			whtKey[i] = byte(0x91 + i)
		}
		payload := []byte("Bobcat-1.0-Go-Arbitrary-FEC") // 27 bytes = 216 bits (256 - 40)
		framed := make([]byte, bobcat.PackedBytes(kBits))
		if err := bobcat.Sip40Seal(nBits, kBits, 1001, macKey, whtKey, payload, framed); err != nil {
			log.Fatal(err)
		}
		cw := make([]byte, bobcat.PackedBytes(nBits))
		if err := bobcat.Encode(nBits, kBits, framed, cw); err != nil {
			log.Fatal(err)
		}

		llr := make([]int8, nBits)
		for i := uint32(0); i < nBits; i++ {
			if ((cw[i>>3] >> (i & 7)) & 1) != 0 {
				llr[i] = -22
			} else {
				llr[i] = 22
			}
		}
		for _, pos := range []int{3, 19, 55, 108, 177, 240, 311, 389, 444, 501} {
			llr[pos] = -llr[pos]
		}
		for _, pos := range []int{12, 88, 199, 277, 355, 490} {
			llr[pos] = 0
		}

		scratch, err := bobcat.NewScratchL2()
		if err != nil {
			log.Fatal(err)
		}
		defer scratch.Close()

		opts := bobcat.NewDecodeOpts()
		opts.Sip40 = &bobcat.Sip40Params{NBits: nBits, FrameID: 1001, MacKey: macKey, WhitenKey: whtKey}
		decFramed := make([]byte, bobcat.PackedBytes(kBits))
		diag, err := bobcat.DecodeSoft(nBits, kBits, llr, &opts, scratch, decFramed)
		if err != nil {
			log.Fatal(err)
		}
		decPayload := make([]byte, bobcat.PackedBytes(kBits-bobcat.Sip40TagBits))
		if err := bobcat.Sip40Open(nBits, kBits, 1001, macKey, whtKey, decFramed, decPayload); err != nil {
			log.Fatal(err)
		}
		if !bytes.Equal(decPayload, payload) {
			log.Fatalf("payload mismatch")
		}
		fmt.Printf("  [1/3 BOBCAT_1.0 (512,256)+Sip40] verified=%v effort=%d isa=%s calls=%d text=%q\n",
			diag.Verified(), diag.EffortUsed, bobcat.ISAName(diag.ISAUsed), diag.VerifyCalls, string(decPayload))
	}

	// 2. Multi-sub-block (2048, 1024) in 32 KiB L1 scratch + GlareFilterQ4
	{
		const nBits, kBits uint32 = 2048, 1024
		msg := make([]byte, bobcat.PackedBytes(kBits))
		for i := range msg {
			msg[i] = byte(i*29 + 7)
		}
		cw := make([]byte, bobcat.PackedBytes(nBits))
		if err := bobcat.Encode(nBits, kBits, msg, cw); err != nil {
			log.Fatal(err)
		}
		rawQ3 := make([]int16, nBits)
		for i := uint32(0); i < nBits; i++ {
			if ((cw[i>>3] >> (i & 7)) & 1) != 0 {
				rawQ3[i] = -24
			} else {
				rawQ3[i] = 24
			}
		}
		for _, pos := range []int{17, 333, 901, 1444, 1987} {
			rawQ3[pos] = 420
		}
		llr := make([]int8, nBits)
		if err := bobcat.GlareFilterQ4(rawQ3, nil, llr); err != nil {
			log.Fatal(err)
		}
		scratch, err := bobcat.NewScratchL1()
		if err != nil {
			log.Fatal(err)
		}
		defer scratch.Close()

		opts := bobcat.NewDecodeOpts()
		opts.Flags = bobcat.FlagLowRAM32K
		opts.Verify = func(cand []byte, kb uint32) bool {
			return kb == kBits && bytes.Equal(cand, msg)
		}
		out := make([]byte, bobcat.PackedBytes(kBits))
		diag, err := bobcat.DecodeSoft(nBits, kBits, llr, &opts, scratch, out)
		if err != nil || !bytes.Equal(out, msg) {
			log.Fatalf("multi-subblock decode failed: %v", err)
		}
		fmt.Printf("  [2/3 BOBCAT_1.0 (2048,1024) 32K] subblocks=%d/%d low_ram_32k=%v calls=%d\n",
			diag.SubblocksVerified, diag.Subblocks, diag.LowRAM32K(), diag.VerifyCalls)
	}

	// 3. Companion softdecision package (QR RS(26,9) hard 8-byte rescue)
	{
		ctx, err := softdecision.NewContext(softdecision.ISAAuto, 0)
		if err != nil {
			log.Fatal(err)
		}
		defer ctx.Close()

		rsPlan, err := ctx.NewPlanRs1b(softdecision.Rs1bParams{
			N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1,
			Basis: softdecision.BasisPoly, SoftMode: softdecision.RsGrayChase2,
		}, 1)
		if err != nil {
			log.Fatal(err)
		}
		defer rsPlan.Close()

		ws, err := rsPlan.NewWorkspace()
		if err != nil {
			log.Fatal(err)
		}
		defer ws.Close()

		rsMsg := []byte("BOBCAT-GO")
		rsCW := make([]byte, 26)
		if err := rsPlan.Encode(rsMsg, ws, rsCW); err != nil {
			log.Fatal(err)
		}
		for i := 0; i < 8; i++ {
			rsCW[i] ^= 0x5A
		}
		rsOut := make([]byte, 26)
		rsRep := make([]softdecision.HardResult, 1)
		if err := rsPlan.Decode(rsCW, nil, ws, rsOut, rsRep); err != nil {
			log.Fatal(err)
		}
		if !bytes.Equal(rsOut[:9], rsMsg) {
			log.Fatalf("RS(26,9) mismatch")
		}
		fmt.Printf("  [3/3 softdecision QR RS(26,9)]   ISA=%s corrected=%d bytes text=%q\n",
			softdecision.ISAName(ctx.ActiveISA()), rsRep[0].Corrected, string(rsOut[:9]))
	}
}
