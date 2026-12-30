package softdecision_test

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"

	bobcat "github.com/catid/bobcat/bindings/go/bobcat/softdecision"
)

func TestHeaderEnumAnd67ExportParity(t *testing.T) {
	exportsRaw, err := os.ReadFile(filepath.Join("..", "..", "..", "..", "abi", "soft_decision_exports.txt"))
	if err != nil {
		t.Fatalf("read abi/soft_decision_exports.txt: %v", err)
	}
	var exports []string
	for _, line := range strings.Split(string(exportsRaw), "\n") {
		line = strings.TrimSpace(line)
		if line != "" && !strings.HasPrefix(line, "#") {
			exports = append(exports, line)
		}
	}
	if len(exports) != 67 {
		t.Fatalf("expected 67 BOBCAT_SOFT_DECISION_1.0 exports, got %d", len(exports))
	}
	hdrRaw, err := os.ReadFile(filepath.Join("..", "..", "..", "..", "include", "bobcat", "soft_decision.h"))
	if err != nil {
		t.Fatalf("read soft_decision.h: %v", err)
	}
	hdr := string(hdrRaw)
	if !strings.Contains(hdr, "BOBCAT_CODEC_TPC          = 11u") || !strings.Contains(hdr, "BOBCAT_CODEC_QR_MODEL2    = 12u") {
		t.Fatalf("soft_decision.h missing TPC/QR_MODEL2 codec enum definitions")
	}
	if bobcat.ABIVersion() != 0x00010000 {
		t.Fatalf("ABIVersion() = 0x%08x, want 0x00010000", bobcat.ABIVersion())
	}
	if bobcat.CodecTpc != 11 || bobcat.CodecQrModel2 != 12 {
		t.Fatalf("unexpected CodecTpc=%d CodecQrModel2=%d", bobcat.CodecTpc, bobcat.CodecQrModel2)
	}
}

func TestOmitPolicyRejectedOutsideVaraCombine_RB2_8(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, bobcat.FlagExperimentalADSB)
	if err != nil {
		t.Fatalf("NewContextWithFlags: %v", err)
	}
	defer ctx.Close()

	ws, err := bobcat.NewWorkspace(1024 * 1024)
	if err != nil {
		t.Fatalf("NewWorkspace: %v", err)
	}
	defer ws.Close()

	llrs := make([]int16, 16384)
	for i := range llrs {
		llrs[i] = 1600
	}
	rxOmit := func(n int) bobcat.Rx {
		return bobcat.Rx{OmitPolicy: true, Data: bobcat.LLRInt16(llrs[:n])}
	}
	out := make([]byte, 2048)
	sreps := make([]bobcat.SoftResult, 2)
	sums := make([]int16, 112)

	if err := ctx.Rs1bDecodeSoft(bobcat.Rs1bParams{N: 15, K: 9, Polynomial: 0x11d, Prim: 1, SoftMode: bobcat.RsGmdChase}, rxOmit(120), 1, nil, ws, out[:15], sreps[:1]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("Rs1bDecodeSoft OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.GolayShortDecodeSoft(bobcat.GolayShortParams{Profile: bobcat.ShortM17}, rxOmit(24), ws, out[:2]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("GolayShortDecodeSoft OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.ShortDecodeBatch(bobcat.GolayShortParams{Profile: bobcat.ShortM17}, rxOmit(48), 2, ws, out[:2], nil); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("ShortDecodeBatch OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.ViterbiWavaDecode(bobcat.ViterbiWavaParams{}, rxOmit(76), ws, out[:4]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("ViterbiWavaDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.MlseDecode(bobcat.MlseParams{LineCode: bobcat.LineFM0, DataBits: 16, List: 4}, rxOmit(32), ws, out[:2]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("MlseDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.OsdDecode(bobcat.OsdParams{Profile: bobcat.OsdEBCH128, Order: 1, N: 128, K: 64}, rxOmit(128), ws, out[:8]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("OsdDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.LdpcHfDecode(bobcat.LdpcHfParams{Graph: bobcat.LdpcDataC0, Iterations: 25, Order: 2}, rxOmit(256), ws, out[:14]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("LdpcHfDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, _, err := ctx.VaraHfControlDecode(bobcat.VaraHfParams{K: 128, Rate: bobcat.Rate7_8}, rxOmit(72), ws); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("VaraHfControlDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.AdsbDecode(bobcat.AdsbParams{Flags: bobcat.FlagExperimentalADSB}, rxOmit(112), sums, ws, out[:14]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("AdsbDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.BleDecode(bobcat.BleParams{Spreading: 2, PduBits: 88, AccessAddress: 0x8e89bed6, CrcInit: 0x555555, Channel: 38, List: 8}, rxOmit(320), ws, out[:2]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("BleDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.RfidDecode(bobcat.RfidParams{Profile: bobcat.RfidQuery}, rxOmit(44), ws, out[:3]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("RfidDecode OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.TpcDecodeSoft(bobcat.TpcParams{Profile: bobcat.Tpc128x128}, rxOmit(16384), ws, out[:1597]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("TpcDecodeSoft OmitPolicy: got %v, want ErrInvalidArg", err)
	}
	if _, err := ctx.QrModel2DecodeSoft(bobcat.QrModel2Params{Version: 1, EcLevel: bobcat.QrEcM, InputKind: bobcat.QrInputGridLLRs}, rxOmit(21*21), ws, out[:16]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("QrModel2DecodeSoft OmitPolicy: got %v, want ErrInvalidArg", err)
	}

	pl1, err := ctx.NewPlanGolayShort(bobcat.GolayShortParams{Profile: bobcat.ShortM17})
	if err != nil {
		t.Fatalf("NewPlanGolayShort: %v", err)
	}
	defer pl1.Close()
	if _, err := pl1.DecodeSoftOne(rxOmit(24), nil, ws, out[:2]); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("Plan.DecodeSoftOne OmitPolicy: got %v, want ErrInvalidArg", err)
	}

	pl2, err := ctx.NewPlanRs1b(bobcat.Rs1bParams{N: 15, K: 9, Polynomial: 0x11d, Prim: 1, SoftMode: bobcat.RsGmdChase}, 2)
	if err != nil {
		t.Fatalf("NewPlanRs1b(2): %v", err)
	}
	defer pl2.Close()
	if err := pl2.DecodeSoft(rxOmit(240), nil, ws, out[:30], sreps); !errors.Is(err, bobcat.ErrInvalidArg) {
		t.Fatalf("Plan.DecodeSoft(batch=2) OmitPolicy: got %v, want ErrInvalidArg", err)
	}
}

func TestTpcAndQrModel2Roundtrip(t *testing.T) {
	ctx, err := bobcat.NewContext(bobcat.ISAAuto, 0)
	if err != nil {
		t.Fatalf("NewContext: %v", err)
	}
	defer ctx.Close()

	// 1. TPC 128x128+CRC32C hard, soft (3x3 stopping set), and compiled Plan roundtrip
	tp := bobcat.TpcParams{Profile: bobcat.Tpc128x128Crc32c}
	twsBytes, err := bobcat.TpcWorkspaceBytes(tp)
	if err != nil {
		t.Fatalf("TpcWorkspaceBytes: %v", err)
	}
	tws, err := bobcat.NewWorkspace(twsBytes)
	if err != nil {
		t.Fatalf("NewWorkspace(TPC): %v", err)
	}
	defer tws.Close()

	tmsg := make([]byte, 1593)
	for i := range tmsg {
		tmsg[i] = byte((i*73 + 19) & 0xff)
	}
	tmsg[1592] &= 0x80 // 12,737 bits
	tcw := make([]byte, 2048)
	if err := ctx.TpcEncode(tp, tmsg, tws, tcw); err != nil {
		t.Fatalf("TpcEncode: %v", err)
	}

	trxHard := append([]byte(nil), tcw...)
	trxHard[17] ^= 0x40
	tdec := make([]byte, 1593)
	hrep, err := ctx.TpcDecode(tp, trxHard, tws, tdec)
	if err != nil || hrep.Corrected != 1 || !bytes.Equal(tdec, tmsg) {
		t.Fatalf("TpcDecode failed: err=%v corrected=%d match=%v", err, hrep.Corrected, bytes.Equal(tdec, tmsg))
	}

	tllrs := make([]int16, 16384)
	for bit := 0; bit < 16384; bit++ {
		if ((tcw[bit>>3] >> (7 - uint(bit&7))) & 1) != 0 {
			tllrs[bit] = -2048
		} else {
			tllrs[bit] = 2048
		}
	}
	for _, r := range []int{5, 19, 44} {
		for _, c := range []int{7, 33, 91} {
			tllrs[r*128+c] = 0
		}
	}
	tpol := bobcat.NewVerifyPolicy()
	tpol.FaBits = 24
	tpol.OddsBits = 8
	tpol.Looks = 1

	clear(tdec)
	srep, err := ctx.TpcDecodeSoft(tp, bobcat.Rx{Policy: tpol, Data: bobcat.LLRInt16(tllrs)}, tws, tdec)
	if err != nil || !srep.Verify.Accepted || !bytes.Equal(tdec, tmsg) {
		t.Fatalf("TpcDecodeSoft failed: err=%v accepted=%v", err, srep.Verify.Accepted)
	}

	tpl, err := ctx.NewPlanTpc(tp)
	if err != nil {
		t.Fatalf("NewPlanTpc: %v", err)
	}
	defer tpl.Close()
	clear(tdec)
	if _, err := tpl.DecodeSoftOne(bobcat.Rx{Policy: tpol, Data: bobcat.LLRInt16(tllrs)}, nil, tws, tdec); err != nil || !bytes.Equal(tdec, tmsg) {
		t.Fatalf("Plan(TPC).DecodeSoftOne failed: %v", err)
	}

	// 2. QR-Model2 V5-Q masked grid soft decode + compiled Plan roundtrip
	qp := bobcat.QrModel2Params{
		Version:     5,
		EcLevel:     bobcat.QrEcQ,
		MaskPattern: 3,
		InputKind:   bobcat.QrInputGridLLRs,
		SoftMode:    bobcat.RsGmdChase,
	}
	qg, err := bobcat.QrModel2GeometryFor(qp)
	if err != nil {
		t.Fatalf("QrModel2GeometryFor: %v", err)
	}
	if qg.Dimension != 37 || qg.TotalBlocks != 4 || qg.DataBytes != 62 {
		t.Fatalf("unexpected V5-Q geometry: %+v", qg)
	}
	qws, err := bobcat.NewWorkspace(qg.WorkspaceBytes)
	if err != nil {
		t.Fatalf("NewWorkspace(QR): %v", err)
	}
	defer qws.Close()

	qmsg := make([]byte, 62)
	for i := range qmsg {
		qmsg[i] = byte((i*53 + 11) & 0xff)
	}
	qgrid := make([]byte, 37*37)
	if err := ctx.QrModel2Encode(qp, qmsg, qws, qgrid); err != nil {
		t.Fatalf("QrModel2Encode: %v", err)
	}
	qllrs := make([]int16, 37*37)
	for i, m := range qgrid {
		if m != 0 {
			qllrs[i] = -6400
		} else {
			qllrs[i] = 6400
		}
	}
	for r := 14; r < 18; r++ {
		for c := 14; c < 18; c++ {
			qllrs[r*37+c] = 0
		}
	}
	qpol := tpol
	qpol.Looks = qg.TotalBlocks
	qdec := make([]byte, 62)
	qrep, err := ctx.QrModel2DecodeSoft(qp, bobcat.Rx{Policy: qpol, Data: bobcat.LLRInt16(qllrs)}, qws, qdec)
	if err != nil || !qrep.Verify.Accepted || !bytes.Equal(qdec, qmsg) {
		t.Fatalf("QrModel2DecodeSoft failed: err=%v accepted=%v", err, qrep.Verify.Accepted)
	}

	qpl, err := ctx.NewPlanQrModel2(qp)
	if err != nil {
		t.Fatalf("NewPlanQrModel2: %v", err)
	}
	defer qpl.Close()
	clear(qdec)
	if _, err := qpl.DecodeSoftOne(bobcat.Rx{Policy: qpol, Data: bobcat.LLRInt16(qllrs)}, nil, qws, qdec); err != nil || !bytes.Equal(qdec, qmsg) {
		t.Fatalf("Plan(QrModel2).DecodeSoftOne failed: %v", err)
	}

	// Self-describing QR Model 2 (Version=0 + QrFlagAutoFormat) + zero-init Evidence{} safety
	autoWs, err := bobcat.NewWorkspace(bobcat.QrMaxWorkspaceBytes)
	if err != nil {
		t.Fatalf("NewWorkspace(QrMaxWorkspaceBytes): %v", err)
	}
	defer autoWs.Close()
	autoOut := make([]byte, bobcat.QrMaxDataBytes)
	autoPol := bobcat.NewVerifyPolicy()
	autoParams := bobcat.QrModel2Params{
		Version:   0,
		InputKind: bobcat.QrInputGridLLRs,
		Flags:     bobcat.QrFlagAutoFormat,
	}
	autoRep, err := ctx.QrModel2DecodeSoft(autoParams, bobcat.Rx{Policy: autoPol, Data: bobcat.LLRInt16(qllrs)}, autoWs, autoOut)
	if err != nil || !autoRep.Verify.Accepted || !bytes.Equal(autoOut[:len(qmsg)], qmsg) {
		t.Fatalf("QrModel2DecodeSoft(auto) failed: err=%v accepted=%v", err, autoRep.Verify.Accepted)
	}

	// Zero-init Evidence{Flags: VerifyFlagComplete, ReferenceLo: ...} defaults OmittedHi to LogZero
	verWsBytes, err := bobcat.VerifyWorkspaceBytes(2)
	if err != nil {
		t.Fatalf("VerifyWorkspaceBytes: %v", err)
	}
	verWs, err := bobcat.NewWorkspace(verWsBytes)
	if err != nil {
		t.Fatalf("NewWorkspace(verify): %v", err)
	}
	defer verWs.Close()
	vPol := bobcat.NewVerifyPolicy()
	vPol.OddsBits = 19
	vPol.Looks = 1
	cands := []bobcat.Candidate{
		{LogMassLo: 0, LogMassHi: 0, Index: 0, Checked: bobcat.CheckReencode},
		{LogMassLo: -1310720, LogMassHi: -1310720, Index: 1, Checked: bobcat.CheckReencode},
	}
	baseEv := bobcat.Evidence{Flags: bobcat.VerifyFlagComplete, ReferenceLo: 1310720}
	vrZero, err := ctx.Verify(vPol, baseEv, cands, verWs)
	if err != nil || !vrZero.Accepted || vrZero.Winner != 0 {
		t.Fatalf("Verify(zero-init Evidence.OmittedHi) failed: err=%v vr=%+v", err, vrZero)
	}
	vrExplicit0, err := ctx.Verify(vPol, baseEv.WithOmittedHi(0), cands, verWs)
	if err != nil || vrExplicit0.Accepted {
		t.Fatalf("Verify(WithOmittedHi(0)) should reject 1:1 omitted mass: err=%v vr=%+v", err, vrExplicit0)
	}
}
