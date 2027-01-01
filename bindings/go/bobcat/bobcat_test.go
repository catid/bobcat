package bobcat_test

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/catid/bobcat/bindings/go/bobcat"
)

func cwToLLR(cw []byte, nBits uint32, mag int8) []int8 {
	llr := make([]int8, nBits)
	for i := uint32(0); i < nBits; i++ {
		if ((cw[i>>3] >> (i & 7)) & 1) != 0 {
			llr[i] = -mag
		} else {
			llr[i] = mag
		}
	}
	return llr
}

func TestMetadataExportsAndBounds(t *testing.T) {
	if got := bobcat.VersionString(); got != "2.0.0" {
		t.Fatalf("VersionString = %q, want 2.0.0", got)
	}
	if got := bobcat.ABIVersion(); got != 0x00020000 {
		t.Fatalf("ABIVersion = %#x, want 0x00020000", got)
	}
	if bobcat.ABIVersionConst != 0x00020000 {
		t.Fatalf("ABIVersionConst = %#x, want 0x00020000", bobcat.ABIVersionConst)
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
	if bobcat.ISAName(det) == "" {
		t.Fatalf("empty ISAName for DetectedISA=%d", det)
	}

	exportsRaw, err := os.ReadFile(filepath.Join("..", "..", "..", "abi", "exports.txt"))
	if err != nil {
		t.Fatalf("read abi/exports.txt: %v", err)
	}
	var exports []string
	for _, line := range strings.Split(string(exportsRaw), "\n") {
		line = strings.TrimSpace(line)
		if line != "" && !strings.HasPrefix(line, "#") {
			exports = append(exports, line)
		}
	}
	if len(exports) != 26 {
		t.Fatalf("expected 26 BOBCAT_2.0 exports, got %d", len(exports))
	}

	if bobcat.ParamsValid(0, 0) || bobcat.ParamsValid(128, 0) || bobcat.ParamsValid(128, 129) || bobcat.ParamsValid(bobcat.MaxNBits+1, 64) {
		t.Fatalf("ParamsValid accepted invalid bounds")
	}
	if !bobcat.ParamsValid(1, 1) || !bobcat.ParamsValid(512, 256) || !bobcat.ParamsValid(bobcat.MaxNBits, 32768) {
		t.Fatalf("ParamsValid rejected valid bounds")
	}
	if bobcat.EffortUltraFast != 0 || bobcat.EffortFast != 1 || bobcat.EffortBalanced != 2 || bobcat.EffortDeep != 3 {
		t.Fatalf("unexpected Effort enum values")
	}
	if bobcat.NewDecodeOpts().Effort != bobcat.EffortDeep {
		t.Fatalf("NewDecodeOpts().Effort = %v, want EffortDeep", bobcat.NewDecodeOpts().Effort)
	}
	if _, err := bobcat.ScratchBytes(512, 256, bobcat.Effort(4), 0); err == nil {
		t.Fatalf("ScratchBytes accepted invalid Effort(4)")
	}
	reqL2, err := bobcat.ScratchBytes(512, 256, bobcat.EffortUltraFast, 0)
	if err != nil || reqL2 != 524288 {
		t.Fatalf("ScratchBytes L2 = (%d, %v), want 524288", reqL2, err)
	}
	reqL1, err := bobcat.ScratchBytes(512, 256, bobcat.EffortBalanced, bobcat.FlagLowRAM32K)
	if err != nil || reqL1 != 32768 {
		t.Fatalf("ScratchBytes L1 = (%d, %v), want 32768", reqL1, err)
	}
	reqGreedy, err := bobcat.ScratchBytes(512, 256, bobcat.EffortUltraFast, bobcat.FlagGreedyOnly)
	if err != nil || reqGreedy != 8192 {
		t.Fatalf("ScratchBytes FlagGreedyOnly = (%d, %v), want 8192", reqGreedy, err)
	}
}

func TestAllRegimesSip40VerifyFuncAndFailClosed(t *testing.T) {
	scratch, err := bobcat.NewScratchL2()
	if err != nil {
		t.Fatal(err)
	}
	defer scratch.Close()

	shapes := [][2]uint32{
		{1, 1},
		{17, 17},
		{31, 1},
		{31, 16},
		{64, 32},
		{96, 84},
		{256, 255},
		{256, 16},
		{512, 256},
		{1024, 960},
		{2048, 1024},
		{65536, 32768},
	}

	for _, sh := range shapes {
		n, k := sh[0], sh[1]
		kb := bobcat.PackedBytes(k)
		nb := bobcat.PackedBytes(n)
		msg := make([]byte, kb)
		for i := range msg {
			msg[i] = byte(i*41 + 9)
		}
		if (k & 7) != 0 {
			msg[kb-1] &= (1 << (k & 7)) - 1
		}
		cw := make([]byte, nb)
		if err := bobcat.Encode(n, k, msg, cw); err != nil {
			t.Fatalf("Encode(%d,%d): %v", n, k, err)
		}
		llr := cwToLLR(cw, n, 24)
		if n >= 64 && (n-k) >= 8 {
			llr[5] = -llr[5]
			llr[n/2] = 0
		} else if (n-k) == 1 && n >= 64 {
			if llr[5] > 0 {
				llr[5] = -4
			} else {
				llr[5] = 4
			}
		}

		opts := bobcat.NewDecodeOpts()
		if n == 65536 {
			opts.Flags |= bobcat.FlagLowRAM32K
		}
		if k < n {
			expected := append([]byte(nil), msg...)
			opts.Verify = func(cand []byte, kBits uint32) bool {
				return kBits == k && bytes.Equal(cand, expected)
			}
		}
		out := make([]byte, kb)
		diag, err := bobcat.DecodeSoft(n, k, llr, &opts, scratch, out)
		if err != nil {
			t.Fatalf("DecodeSoft(%d,%d): %v", n, k, err)
		}
		if !bytes.Equal(out, msg) {
			t.Fatalf("roundtrip mismatch on (%d,%d)", n, k)
		}
		if n == 65536 && (diag.Subblocks != 1 || diag.SubblocksVerified != 1) {
			t.Fatalf("unexpected subblock diag on 65536: %+v", diag)
		}
	}

	// Fail-closed non-mutation & budget exhaustion
	msg := []byte{1, 2, 3, 4, 5, 6, 7, 8}
	cw := make([]byte, 16)
	if err := bobcat.Encode(128, 64, msg, cw); err != nil {
		t.Fatal(err)
	}
	llr := cwToLLR(cw, 128, 20)
	out := []byte{0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE}
	optsNoAuth := bobcat.NewDecodeOpts()
	if _, err := bobcat.DecodeSoft(128, 64, llr, &optsNoAuth, scratch, out); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("expected ErrInvalidArg without verifier, got %v", err)
	}
	if out[0] != 0xEE {
		t.Fatalf("msgOut mutated on fail-closed rejection")
	}

	for i := 0; i < 64; i++ {
		llr[i] = 0
	}
	optsBudget := bobcat.NewDecodeOpts()
	optsBudget.Flags = bobcat.FlagLowRAM32K
	optsBudget.MaxVerifyCalls = 2
	optsBudget.Verify = func([]byte, uint32) bool { return false }
	diagB, err := bobcat.DecodeSoft(128, 64, llr, &optsBudget, scratch, out)
	if !errors.Is(err, bobcat.ErrBudgetExhausted) || !diagB.BudgetHit() || out[0] != 0xEE {
		t.Fatalf("budget exhaustion mismatch: err=%v diag=%+v out0=%x", err, diagB, out[0])
	}
}

func TestLayer2BoxplusTruthDigestAndZeroAllocHotPath(t *testing.T) {
	// Exhaustive 65,536-pair boxplus_q4 FNV-1a truth digest (0x836152349828b74b)
	a := make([]int8, 65536)
	b := make([]int8, 65536)
	out := make([]int8, 65536)
	idx := 0
	for av := -128; av < 128; av++ {
		for bv := -128; bv < 128; bv++ {
			a[idx] = int8(av)
			b[idx] = int8(bv)
			idx++
		}
	}
	if err := bobcat.BoxplusQ4Array(a, b, out); err != nil {
		t.Fatal(err)
	}
	var fnv uint64 = 14695981039346656037
	for i := 0; i < 65536; i++ {
		if out[i] != bobcat.BoxplusQ4(a[i], b[i]) {
			t.Fatalf("boxplus mismatch at %d", i)
		}
		fnv ^= uint64(uint8(out[i]))
		fnv *= 1099511628211
	}
	if fnv != 0x836152349828b74b {
		t.Fatalf("boxplus FNV-1a = %#x, want 0x836152349828b74b", fnv)
	}

	// Zero-allocation steady-state hot path (Encode + DecodeSoft with Sip40 + DecodeHard + Layer 2)
	scratch, err := bobcat.NewScratchL2()
	if err != nil {
		t.Fatal(err)
	}
	defer scratch.Close()

	var macKey, whtKey [16]byte
	for i := 0; i < 16; i++ {
		macKey[i] = byte(0x11 + i)
		whtKey[i] = byte(0x81 + i)
	}
	payload := make([]byte, 27)
	for i := range payload {
		payload[i] = byte(0xA5 ^ i)
	}
	framed := make([]byte, 32)
	cw := make([]byte, 64)
	if err := bobcat.Sip40Seal(512, 256, 77, macKey, whtKey, payload, framed); err != nil {
		t.Fatal(err)
	}
	if err := bobcat.Encode(512, 256, framed, cw); err != nil {
		t.Fatal(err)
	}
	llr := cwToLLR(cw, 512, 22)
	llr[9] = -llr[9]
	msgOut := make([]byte, 32)
	payOut := make([]byte, 27)
	rawQ3 := make([]int16, 512)
	glareOut := make([]int8, 512)
	combOut := make([]int8, 512)
	sip := bobcat.Sip40Params{NBits: 512, FrameID: 77, MacKey: macKey, WhitenKey: whtKey}
	opts := bobcat.NewDecodeOpts()
	opts.Sip40 = &sip

	allocs := testing.AllocsPerRun(50, func() {
		if err := bobcat.Sip40Seal(512, 256, 77, macKey, whtKey, payload, framed); err != nil {
			panic(err)
		}
		if err := bobcat.Encode(512, 256, framed, cw); err != nil {
			panic(err)
		}
		if _, err := bobcat.DecodeSoft(512, 256, llr, &opts, scratch, msgOut); err != nil {
			panic(err)
		}
		if _, err := bobcat.DecodeHard(512, 256, cw, &opts, scratch, msgOut); err != nil {
			panic(err)
		}
		if err := bobcat.Sip40Open(512, 256, 77, macKey, whtKey, msgOut, payOut); err != nil {
			panic(err)
		}
		if !bobcat.Sip40Verify(512, 256, 77, macKey, whtKey, msgOut) {
			panic("Sip40Verify failed")
		}
		if err := bobcat.GlareFilterQ4(rawQ3, nil, glareOut); err != nil {
			panic(err)
		}
		if err := bobcat.GlareFilterQuads224Q4(rawQ3[:224], nil, 224, glareOut[:224]); err != nil {
			panic(err)
		}
		if err := bobcat.CombineXorQ4(512, llr, llr, cw, combOut); err != nil {
			panic(err)
		}
	})
	if allocs != 0 {
		t.Fatalf("expected 0 Go allocs/run on BOBCAT_2.0 hot path, got %v", allocs)
	}
	if !bytes.Equal(payOut, payload) {
		t.Fatalf("payload mismatch")
	}
}

func TestReusablePlan(t *testing.T) {
	if bobcat.WireFingerprint(512, 256) == 0 {
		t.Fatal("missing wire fingerprint")
	}
	p, err := bobcat.NewPlan(512, 256)
	if err != nil {
		t.Fatal(err)
	}
	s, err := bobcat.NewScratchL2()
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	opts := bobcat.NewDecodeOpts()
	opts.Flags = bobcat.FlagAllowUnverified
	cw, out := make([]byte, 64), make([]byte, 32)
	for _, b := range []byte{42, 87} {
		msg := bytes.Repeat([]byte{b}, 32)
		if err := p.Encode(msg, cw); err != nil {
			t.Fatal(err)
		}
		if _, err := p.DecodeSoft(cwToLLR(cw, 512, 48), &opts, s, out); err != nil {
			t.Fatal(err)
		}
		if !bytes.Equal(msg, out) {
			t.Fatal("plan round trip failed")
		}
	}
}

func TestPlanInfoAndQ8(t *testing.T) {
	const n, k = 65536, 32769
	p, err := bobcat.NewPlan(n, k)
	if err != nil {
		t.Fatal(err)
	}
	m, err := p.Info()
	if err != nil || m.NBits != n || m.KBits != k || m.WireID != bobcat.WireRates || m.EngineID != 4 ||
		m.WireFingerprint != bobcat.WireFingerprint(n, k) || m.PlanBytes == 0 ||
		m.ScratchBytes != 524288 || m.ScratchBytesLowRAM != 32768 || m.ScratchBytesGreedy != 8192 {
		t.Fatalf("plan info %+v, err %v", m, err)
	}
	s, err := bobcat.NewScratchL1()
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	msg := bytes.Repeat([]byte{0x59}, (k+7)/8)
	msg[len(msg)-1] = 1
	out := make([]byte, len(msg))
	cw := make([]byte, n/8)
	if err := p.Encode(msg, cw); err != nil {
		t.Fatal(err)
	}
	samples := make([]int16, n)
	for i := range samples {
		if cw[i/8]&(1<<(i%8)) != 0 {
			samples[i] = -32768
		} else {
			samples[i] = 32767
		}
	}
	opts := bobcat.NewDecodeOpts()
	opts.Flags = bobcat.FlagLowRAM32K
	opts.Verify = func(candidate []byte, bits uint32) bool { return bits == k && bytes.Equal(candidate, msg) }
	for _, planned := range []bool{false, true} {
		clear(out)
		var d bobcat.FecDiag
		if planned {
			d, err = p.DecodeSoftQ8(samples, &opts, s, out)
		} else {
			d, err = bobcat.DecodeSoftQ8(n, k, samples, &opts, s, out)
		}
		if err != nil || !d.Verified() || d.VerifyCalls != 1 || !d.LowRAM32K() || !bytes.Equal(out, msg) {
			t.Fatalf("Q8 planned=%v diag=%+v err=%v", planned, d, err)
		}
	}
	if _, err = p.DecodeSoftQ8(samples[:n-1], &opts, s, out); !errors.Is(err, bobcat.ErrBufferTooSmall) || !bytes.Equal(out, msg) {
		t.Fatalf("short Q8 input err=%v", err)
	}
	var retained []byte
	opts.Verify = func(candidate []byte, bits uint32) bool {
		ok := bits == k && bytes.Equal(candidate, msg)
		retained = candidate
		candidate[0] ^= 0xff
		return ok
	}
	if _, err := p.DecodeSoftQ8(samples, &opts, s, out); err != nil || !bytes.Equal(out, msg) {
		t.Fatalf("callback mutation reached decoder output, err=%v", err)
	}
	opts.Verify = nil
	opts.Flags |= bobcat.FlagAllowUnverified
	allocs := testing.AllocsPerRun(50, func() {
		if _, err := p.DecodeSoftQ8(samples, &opts, s, out); err != nil {
			panic(err)
		}
	})
	if allocs != 0 {
		t.Fatalf("Q8 allocations per frame = %v", allocs)
	}
	if len(retained) != len(msg) || retained[0] != ^msg[0] || !bytes.Equal(retained[1:], msg[1:]) {
		t.Fatal("Go verifier candidate did not survive scratch reuse")
	}
}
