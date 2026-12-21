package bobcat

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

	prevLimit := llrInt16MaxLen
	llrInt16MaxLen = 4
	defer func() { llrInt16MaxLen = prevLimit }()

	pol := NewVerifyPolicy()
	oversized := make([]int16, 8)
	rxDataOversized := Rx{Policy: pol, Data: LLR{Int16: oversized}}
	rxRefOversized := Rx{Policy: pol, Data: LLR{Int8: make([]int8, 24)}, Reference: LLR{Int16: oversized}}
	out := make([]byte, 64)

	if _, err := ctx.GolayShortDecodeSoft(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("GolayShortDecodeSoft data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.GolayShortDecodeSoft(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxRefOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("GolayShortDecodeSoft ref overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.ShortDecodeBatch(GolayShortParams{Profile: ShortM17, Algorithm: ShortML}, rxDataOversized, 1, ws, out, nil); !errors.Is(err, ErrOverflow) {
		t.Fatalf("ShortDecodeBatch data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.OsdDecode(OsdParams{Profile: OsdEBCH128, Order: 2, N: 128, K: 64}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("OsdDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.ViterbiWavaDecode(ViterbiWavaParams{}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("ViterbiWavaDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.MlseDecode(MlseParams{DataBits: 16}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("MlseDecode data overflow: got %v, want ErrOverflow", err)
	}
	if err := ctx.Rs1bDecodeSoft(Rs1bParams{N: 26, K: 9, Polynomial: 0x11D, FCR: 0, Prim: 1, Basis: BasisPoly, SoftMode: RsGmdChase}, rxDataOversized, 1, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Rs1bDecodeSoft data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.LdpcHfDecode(LdpcHfParams{Graph: LdpcDataC0, Iterations: 25}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("LdpcHfDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.AdsbDecode(AdsbParams{Flags: FlagExperimentalADSB, KnownAddress: NoIndex, BurstStart: NoIndex}, rxDataOversized, make([]int16, 112), ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("AdsbDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.BleDecode(BleParams{AccessAddress: 0x8E89BED6, CrcInit: 0x555555, PduBits: 64}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("BleDecode data overflow: got %v, want ErrOverflow", err)
	}
	if _, err := ctx.RfidDecode(RfidParams{Profile: RfidQuery}, rxDataOversized, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("RfidDecode data overflow: got %v, want ErrOverflow", err)
	}

	pl, err := ctx.NewPlanGolayShort(GolayShortParams{Profile: ShortM17, Algorithm: ShortML})
	if err != nil {
		t.Fatalf("CompilePlan failed: %v", err)
	}
	defer pl.Close()
	if _, err := pl.DecodeSoftOne(rxDataOversized, nil, ws, out); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Plan.DecodeSoftOne data overflow: got %v, want ErrOverflow", err)
	}
	if err := pl.DecodeSoft(rxRefOversized, nil, ws, out, make([]SoftResult, 1)); !errors.Is(err, ErrOverflow) {
		t.Fatalf("Plan.DecodeSoft ref overflow: got %v, want ErrOverflow", err)
	}
}
