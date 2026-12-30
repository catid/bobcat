package softdecision

import (
	"errors"
	"testing"
)

func TestLLRSliceOverflowPropagation(t *testing.T) {
	ctx, err := NewContext(ISAAuto, 0)
	if err != nil {
		t.Fatalf("NewContext failed: %v", err)
	}
	defer ctx.Close()

	ws, err := NewWorkspace(524288)
	if err != nil {
		t.Fatalf("NewWorkspace failed: %v", err)
	}
	defer ws.Close()

	pol := NewVerifyPolicy()
	polAdsb := NewVerifyPolicy()
	polAdsb.FaBits = 24
	polAdsb.OddsBits = 10

	vParams := VaraHfParams{K: 128, Rate: Rate7_8, Control: ControlWAVA, Session: 0x1234, Sequence: 0x5678}
	polVara := NewVerifyPolicy()
	polVara.FaBits = 24
	polVara.OddsBits = 20
	polVara.Looks = 40
	vst, err := NewVaraState(ctx, vParams, polVara)
	if err != nil {
		t.Fatalf("NewVaraState failed: %v", err)
	}
	defer vst.Close()

	pl, err := ctx.NewPlanGolayShort(GolayShortParams{Profile: ShortM17, Algorithm: ShortML})
	if err != nil {
		t.Fatalf("CompilePlan failed: %v", err)
	}
	defer pl.Close()

	prevLimit := llrInt16MaxLen
	llrInt16MaxLen = 4
	defer func() { llrInt16MaxLen = prevLimit }()

	oversized := make([]int16, 8)
	okInt8 := make([]int8, 4096)
	rxDataOver := Rx{Policy: pol, Data: LLR{Int16: oversized}}
	rxRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:24]}, Reference: LLR{Int16: oversized}}
	rxEmptyData := Rx{Policy: pol}
	out := make([]byte, 512)

	// 1-2. GolayShortDecodeSoft (Data & Reference)
	if _, err := ctx.GolayShortDecodeSoft(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("GolayShortDecodeSoft data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.GolayShortDecodeSoft(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("GolayShortDecodeSoft ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.GolayShortDecodeSoft(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("GolayShortDecodeSoft empty data: got %v, want ErrInvalidArg", err)
	}

	// 3-4. ShortDecodeBatch (Data & Reference)
	if _, err := ctx.ShortDecodeBatch(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxDataOver, 1, ws, out, nil); !errors.Is(err, ErrOverflow) {
		t.Fatalf("ShortDecodeBatch data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.ShortDecodeBatch(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxRefOver, 1, ws, out, nil); !errors.Is(err, ErrOverflow) {
		t.Fatalf("ShortDecodeBatch ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.ShortDecodeBatch(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxEmptyData, 1, ws, out, nil); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("ShortDecodeBatch empty data: got %v, want ErrInvalidArg", err)
	}

	// 5-6. OsdDecode (Data & Reference)
	rxOsdRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:128]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.OsdDecode(OsdParams{Profile: OsdEBCH128, Order: 2, N: 128, K: 64}, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("OsdDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.OsdDecode(OsdParams{Profile: OsdEBCH128, Order: 2, N: 128, K: 64}, rxOsdRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("OsdDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.OsdDecode(OsdParams{Profile: OsdEBCH128, Order: 2, N: 128, K: 64}, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("OsdDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 7-8. ViterbiWavaDecode (Data & Reference)
	rxVitRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:64]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.ViterbiWavaDecode(ViterbiWavaParams{}, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("ViterbiWavaDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.ViterbiWavaDecode(ViterbiWavaParams{}, rxVitRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("ViterbiWavaDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.ViterbiWavaDecode(ViterbiWavaParams{}, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("ViterbiWavaDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 9-10. MlseDecode (Data & Reference)
	rxMlseRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:32]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.MlseDecode(MlseParams{DataBits: 16}, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("MlseDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.MlseDecode(MlseParams{DataBits: 16}, rxMlseRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("MlseDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.MlseDecode(MlseParams{DataBits: 16}, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("MlseDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 11-12. Rs1bDecodeSoft (Data & Reference)
	rsP := Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: BasisPoly, SoftMode: RsGmdChase}
	rxRsRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:26*8]}, Reference: LLR{Int16: oversized}}
	if err := ctx.Rs1bDecodeSoft(rsP, rxDataOver, 1, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Rs1bDecodeSoft data overflow: got %v, want ErrOverflow", err)
	}
	if err := ctx.Rs1bDecodeSoft(rsP, rxRsRefOver, 1, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Rs1bDecodeSoft ref overflow: got %v, want ErrOverflow", err)
	}
	if err := ctx.Rs1bDecodeSoft(rsP, rxEmptyData, 1, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("Rs1bDecodeSoft empty data: got %v, want ErrInvalidArg", err)
	}

	// 13-14. LdpcHfDecode (Data & Reference)
	rxLdpcRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:256]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.LdpcHfDecode(LdpcHfParams{Graph: LdpcDataC0, Iterations: 25}, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("LdpcHfDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.LdpcHfDecode(LdpcHfParams{Graph: LdpcDataC0, Iterations: 25}, rxLdpcRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("LdpcHfDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.LdpcHfDecode(LdpcHfParams{Graph: LdpcDataC0, Iterations: 25}, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("LdpcHfDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 15-16. VaraHfControlDecode (Data & Reference)
	rxVaraCtrlRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:128]}, Reference: LLR{Int16: oversized}}
	if _, _, err := ctx.VaraHfControlDecode(vParams, rxDataOver, ws); !errors.Is(err, ErrOverflow) {
		t.Fatalf("VaraHfControlDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, _, err := ctx.VaraHfControlDecode(vParams, rxVaraCtrlRefOver, ws); !errors.Is(err, ErrOverflow) {
		t.Fatalf("VaraHfControlDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, _, err := ctx.VaraHfControlDecode(vParams, rxEmptyData, ws); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("VaraHfControlDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 17-18. VaraHfCombine (Data & Reference)
	rxVaraCombRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:256]}, Reference: LLR{Int16: oversized}}
	if err := ctx.VaraHfCombine(vst, Round{}, rxDataOver, ws); !errors.Is(err, ErrOverflow) {
		t.Fatalf("VaraHfCombine data overflow: got %v, want ErrOverflow", err)
	}
	if err := ctx.VaraHfCombine(vst, Round{}, rxVaraCombRefOver, ws); !errors.Is(err, ErrOverflow) {
		t.Fatalf("VaraHfCombine ref overflow: got %v, want ErrOverflow", err)
	}
	if err := ctx.VaraHfCombine(vst, Round{}, rxEmptyData, ws); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("VaraHfCombine empty data: got %v, want ErrInvalidArg", err)
	}

	// 19-20. AdsbDecode (Data & Reference)
	adsbP := AdsbParams{Flags: FlagExperimentalADSB, KnownAddress: NoIndex, BurstStart: NoIndex}
	rxAdsbRefOver := Rx{Policy: polAdsb, Data: LLR{Int8: okInt8[:112]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.AdsbDecode(adsbP, rxDataOver, make([]int16, 112), ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("AdsbDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.AdsbDecode(adsbP, rxAdsbRefOver, make([]int16, 112), ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("AdsbDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.AdsbDecode(adsbP, rxEmptyData, make([]int16, 112), ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("AdsbDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 21-22. BleDecode (Data & Reference)
	bleP := BleParams{AccessAddress: 0x8E89BED6, CrcInit: 0x555555, PduBits: 64}
	rxBleRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:478]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.BleDecode(bleP, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("BleDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.BleDecode(bleP, rxBleRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("BleDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.BleDecode(bleP, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("BleDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 23-24. RfidDecode (Data & Reference)
	rxRfidRefOver := Rx{Policy: pol, Data: LLR{Int8: okInt8[:22]}, Reference: LLR{Int16: oversized}}
	if _, err := ctx.RfidDecode(RfidParams{Profile: RfidQuery}, rxDataOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("RfidDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.RfidDecode(RfidParams{Profile: RfidQuery}, rxRfidRefOver, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("RfidDecode ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.RfidDecode(RfidParams{Profile: RfidQuery}, rxEmptyData, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("RfidDecode empty data: got %v, want ErrInvalidArg", err)
	}

	// 25-26. Plan.DecodeSoftOne (Data & Reference)
	if _, err := pl.DecodeSoftOne(rxDataOver, nil, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Plan.DecodeSoftOne data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := pl.DecodeSoftOne(rxRefOver, nil, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Plan.DecodeSoftOne ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := pl.DecodeSoftOne(rxEmptyData, nil, ws, out); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("Plan.DecodeSoftOne empty data: got %v, want ErrInvalidArg", err)
	}

	// 27-28. Plan.DecodeSoft (Data & Reference)
	if err := pl.DecodeSoft(rxDataOver, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Plan.DecodeSoft data overflow: got %v, want ErrOverflow", err)
	}
	if err := pl.DecodeSoft(rxRefOver, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Plan.DecodeSoft ref overflow: got %v, want ErrOverflow", err)
	}
	if err := pl.DecodeSoft(rxEmptyData, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrInvalidArg) {
		t.Fatalf("Plan.DecodeSoft empty data: got %v, want ErrInvalidArg", err)
	}
}
