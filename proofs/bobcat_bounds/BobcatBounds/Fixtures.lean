/-
  BobcatBounds/Fixtures.lean
  Pinned BOBCAT_1.0 wire, GFNI, Reed-Solomon, M17 Extended Golay, Turyn & verifier constants
  synchronized directly against `include/bobcat/bobcat.h`, `src/core/metrics.hpp`, and Section 3.
-/

import BobcatBounds.Defs

namespace BobcatBounds

/-! ### 1. GF(2^8) Moduli & Direct GFNI 64-Bit Matrix Literals (Section 3.2) -/

def kMod11B : BitVec 16 := 0x011B#16
def kMod11D : BitVec 16 := 0x011D#16
def kMod12D : BitVec 16 := 0x012D#16
def kMod187 : BitVec 16 := 0x0187#16

def kGf8AllModuli : List (BitVec 16) := [kMod11B, kMod11D, kMod12D, kMod187]

/-- Direct `VGF2P8AFFINEQB` 64-bit identity literal `0x0102040810204080`. -/
def kGfniIdentity : BitVec 64 := 0x0102040810204080#64

/-- Polynomial `0x11D` <-> AES `0x11B` (self-inverse, maps `0x02` -> `0x03`). -/
def kGfni11DTo11B : BitVec 64 := 0xffaacc88f0a0c080#64
def kGfni11BTo11D : BitVec 64 := 0xffaacc88f0a0c080#64
def kRoot11DIn11B : BitVec 8  := 0x03#8

/-- Polynomial `0x12D` <-> AES `0x11B` (maps `0x02` -> `0x09`). -/
def kGfni12DTo11B : BitVec 64 := 0xef18a8fa08980cf0#64
def kGfni11BTo12D : BitVec 64 := 0x4b98501012368622#64
def kRoot12DIn11B : BitVec 8  := 0x09#8

/-- Polynomial `0x187` <-> AES `0x11B` (maps `0x02` -> `0x27`). -/
def kGfni187To11B : BitVec 64 := 0x9f829abc34466cb8#64
def kGfni11BTo187 : BitVec 64 := 0x8dfe88e4e27a56fc#64
def kRoot187In11B : BitVec 8  := 0x27#8

/-- CCSDS Berlekamp Dual <-> Conventional `0x187` (`gen_ccsds_tal.c`). -/
def kGfni187ConvToDual : BitVec 64 := 0xc75bf2ef0d6b69fe#64
def kGfni187DualToConv : BitVec 64 := 0x9460b3371c3edd9b#64
def kCcsdsDualOne      : BitVec 8  := 0x7b#8
def kCcsdsDualAlpha    : BitVec 8  := 0xaf#8

/-- Direct single-instruction CCSDS Berlekamp Dual <-> AES `0x11B`. -/
def kGfniDualTo11B : BitVec 64 := 0xf7fbd03d910e678e#64
def kGfni11BToDual : BitVec 64 := 0x5123cccfe1bb45a0#64

/-- Direct transport `0x187` conventional -> `0x11D` (`0x02 -> 0x34 = 0x02^106` in `0x11D`). -/
def kGfni187To11D : BitVec 64 := 0x9dc0f204a6fed4b8#64

/-- Tal conventional-unit basis images `[7b, af, 99, fa, 86, ec, ef, 8d]`. -/
def kCcsdsTalUnitCols : Fin 8 → BitVec 8
  | ⟨0, _⟩ => 0x7b#8
  | ⟨1, _⟩ => 0xaf#8
  | ⟨2, _⟩ => 0x99#8
  | ⟨3, _⟩ => 0xfa#8
  | ⟨4, _⟩ => 0x86#8
  | ⟨5, _⟩ => 0xec#8
  | ⟨6, _⟩ => 0xef#8
  | ⟨7, _⟩ => 0x8d#8

def reprToAesMatrix : GF8WireRepr → BitVec 64
  | .poly11D => kGfni11DTo11B
  | .poly12D => kGfni12DTo11B
  | .poly187 => kGfni187To11B
  | .dual187 => kGfniDualTo11B

def reprFromAesMatrix : GF8WireRepr → BitVec 64
  | .poly11D => kGfni11BTo11D
  | .poly12D => kGfni11BTo12D
  | .poly187 => kGfni11BTo187
  | .dual187 => kGfni11BToDual

def reprForward (s : GF8WireRepr) (x : BitVec 8) : BitVec 8 :=
  gfniQwordLane (reprToAesMatrix s) 0#8 x

def reprInverse (s : GF8WireRepr) (x : BitVec 8) : BitVec 8 :=
  gfniQwordLane (reprFromAesMatrix s) 0#8 x

def ccsdsConvToDual (x : BitVec 8) : BitVec 8 :=
  gfniQwordLane kGfni187ConvToDual 0#8 x

def ccsdsDualToConv (u : BitVec 8) : BitVec 8 :=
  gfniQwordLane kGfni187DualToConv 0#8 u

def ccsdsDualMul (u v : BitVec 8) : BitVec 8 :=
  ccsdsConvToDual (gf8Mul kMod187 (ccsdsDualToConv u) (ccsdsDualToConv v))

def reprUnit : GF8WireRepr → BitVec 8
  | .poly11D => 0x01#8
  | .poly12D => 0x01#8
  | .poly187 => 0x01#8
  | .dual187 => kCcsdsDualOne

def reprMul : GF8WireRepr → BitVec 8 → BitVec 8 → BitVec 8
  | .poly11D => gf8Mul kMod11D
  | .poly12D => gf8Mul kMod12D
  | .poly187 => gf8Mul kMod187
  | .dual187 => ccsdsDualMul

def gf8Transport (s t : GF8WireRepr) (x : BitVec 8) : BitVec 8 :=
  reprInverse t (reprForward s x)

/-! ### 2. M17 Extended Golay `(24,12)` & Turyn Fixtures (Section 3.3) -/

/-- Pinned low-12 parity rows for unit inputs `1 <<< j` (`j = 0..11`) in Section 3.3 (`libm17`). -/
def kM17PinnedParityRow : Fin 12 → BitVec 12
  | ⟨0, _⟩  => 0x8eb#12
  | ⟨1, _⟩  => 0x93e#12
  | ⟨2, _⟩  => 0xa97#12
  | ⟨3, _⟩  => 0xdc6#12
  | ⟨4, _⟩  => 0x367#12
  | ⟨5, _⟩  => 0x6cd#12
  | ⟨6, _⟩  => 0xd99#12
  | ⟨7, _⟩  => 0x3da#12
  | ⟨8, _⟩  => 0x7b4#12
  | ⟨9, _⟩  => 0xf68#12
  | ⟨10, _⟩ => 0x63b#12
  | ⟨11, _⟩ => 0xc75#12

/-- Expected weight enumerator on all 4096 M17 Extended Golay `(24,12)` codewords. -/
def kGolayExpectedWeightCount (w : Nat) : Nat :=
  if w == 0 then 1
  else if w == 8 then 759
  else if w == 12 then 2576
  else if w == 16 then 759
  else if w == 24 then 1
  else 0

/-- Turyn octet bit-deposit coordinate maps `A0`, `A1`, `A2` (LSB index `0..23`, Section 3.3). -/
def kTurynA0 : Fin 8 → Nat
  | ⟨0, _⟩ => 0  | ⟨1, _⟩ => 1  | ⟨2, _⟩ => 3  | ⟨3, _⟩ => 5
  | ⟨4, _⟩ => 6  | ⟨5, _⟩ => 7  | ⟨6, _⟩ => 11 | ⟨7, _⟩ => 12

def kTurynA1 : Fin 8 → Nat
  | ⟨0, _⟩ => 2  | ⟨1, _⟩ => 9  | ⟨2, _⟩ => 19 | ⟨3, _⟩ => 16
  | ⟨4, _⟩ => 8  | ⟨5, _⟩ => 4  | ⟨6, _⟩ => 14 | ⟨7, _⟩ => 13

def kTurynA2 : Fin 8 → Nat
  | ⟨0, _⟩ => 10 | ⟨1, _⟩ => 17 | ⟨2, _⟩ => 20 | ⟨3, _⟩ => 21
  | ⟨4, _⟩ => 15 | ⟨5, _⟩ => 23 | ⟨6, _⟩ => 22 | ⟨7, _⟩ => 18

/-- Four `H`-subcode generators `[1b, 2d, 4e, 87]` (whose XOR sum is `0xff`). -/
def kTurynHGen : Fin 4 → BitVec 8
  | ⟨0, _⟩ => 0x1b#8
  | ⟨1, _⟩ => 0x2d#8
  | ⟨2, _⟩ => 0x4e#8
  | ⟨3, _⟩ => 0x87#8

/-- Four `T`-subcode generators `[1e, 2b, 47, 8d]` (whose XOR sum is `0xff`). -/
def kTurynTGen : Fin 4 → BitVec 8
  | ⟨0, _⟩ => 0x1e#8
  | ⟨1, _⟩ => 0x2b#8
  | ⟨2, _⟩ => 0x47#8
  | ⟨3, _⟩ => 0x8d#8

def turynSpan4 (gens : Fin 4 → BitVec 8) (idx : BitVec 4) : BitVec 8 :=
  (if idx.getLsbD 0 then gens ⟨0, by decide⟩ else 0#8) ^^^
  (if idx.getLsbD 1 then gens ⟨1, by decide⟩ else 0#8) ^^^
  (if idx.getLsbD 2 then gens ⟨2, by decide⟩ else 0#8) ^^^
  (if idx.getLsbD 3 then gens ⟨3, by decide⟩ else 0#8)

/-- Quotient representative in `H / {00, ff}` or `T / {00, ff}` spanned by the first 3 generators. -/
def turynSpan3 (gens : Fin 4 → BitVec 8) (idx : BitVec 3) : BitVec 8 :=
  (if idx.getLsbD 0 then gens ⟨0, by decide⟩ else 0#8) ^^^
  (if idx.getLsbD 1 then gens ⟨1, by decide⟩ else 0#8) ^^^
  (if idx.getLsbD 2 then gens ⟨2, by decide⟩ else 0#8)

def turynH (idx : BitVec 4) : BitVec 8 := turynSpan4 kTurynHGen idx
def turynT (idx : BitVec 4) : BitVec 8 := turynSpan4 kTurynTGen idx
def turynH3 (idx : BitVec 3) : BitVec 8 := turynSpan3 kTurynHGen idx
def turynT3 (idx : BitVec 3) : BitVec 8 := turynSpan3 kTurynTGen idx

/-- Deposit `(x, y, z)` onto `(A0, A1, A2)` inside `BitVec 24`. -/
def turynDepositOctets (x y z : BitVec 8) : BitVec 24 :=
  depositOctet kTurynA0 x ^^^ depositOctet kTurynA1 y ^^^ depositOctet kTurynA2 z

/-- Full `T x H x H` (`16 x 16 x 16 = 4096`) Turyn codeword map `(t + a, t + b, t + a + b)`. -/
def turynMap (tIdx aIdx bIdx : BitVec 4) : BitVec 24 :=
  let t := turynT tIdx
  let a := turynH aIdx
  let b := turynH bIdx
  turynDepositOctets (t ^^^ a) (t ^^^ b) (t ^^^ a ^^^ b)

/-- Quotient + 3 independent output-octet complement controls `(u0, u1, u2) : Bool^3` (`512 x 8`). -/
def turynComplementWord (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool) : BitVec 24 :=
  let t := turynT3 t3
  let a := turynH3 a3
  let b := turynH3 b3
  let x := (t ^^^ a) ^^^ (if u0 then 0xff#8 else 0#8)
  let y := (t ^^^ b) ^^^ (if u1 then 0xff#8 else 0#8)
  let z := (t ^^^ a ^^^ b) ^^^ (if u2 then 0xff#8 else 0#8)
  turynDepositOctets x y z

/-- Complement-reduced 512-triple absolute-correlation score:
    `|corr(A0, t+a)| + |corr(A1, t+b)| + |corr(A2, t+a+b)|`. -/
def turynTripleAbsCorr (llrs : Fin 24 → Int) (t3 a3 b3 : BitVec 3) : Int :=
  let t := turynT3 t3
  let a := turynH3 a3
  let b := turynH3 b3
  let s0 := octetSignedCorr llrs kTurynA0 (t ^^^ a)
  let s1 := octetSignedCorr llrs kTurynA1 (t ^^^ b)
  let s2 := octetSignedCorr llrs kTurynA2 (t ^^^ a ^^^ b)
  Int.ofNat s0.natAbs + Int.ofNat s1.natAbs + Int.ofNat s2.natAbs

/-- Sum of absolute LLR magnitudes `\sum_{i=0}^{23} |llrs i|`. -/
def llrTotalAbs24 (llrs : Fin 24 → Int) : Int :=
  (List.finRange 24).foldl (fun acc i => acc + Int.ofNat (llrs i).natAbs) 0

/-- All 512 quotient triples `(t3, a3, b3) \in (BitVec 3)^3`. -/
def allTurynTriples512 : List (BitVec 3 × BitVec 3 × BitVec 3) :=
  (List.range 8).flatMap fun ti =>
    (List.range 8).flatMap fun ai =>
      (List.range 8).map fun bi =>
        (BitVec.ofNat 3 ti, BitVec.ofNat 3 ai, BitVec.ofNat 3 bi)

/-- Maximum 512-triple absolute correlation over `allTurynTriples512`. -/
def turynMaxAbsCorr512 (llrs : Fin 24 → Int) : Int :=
  allTurynTriples512.foldl
    (fun best (t3, a3, b3) => max best (turynTripleAbsCorr llrs t3 a3 b3))
    0

/-- Exact weight count over `[0..4095]` using `bitVecPopcount (m17GolayEncode ...)`. -/
def golayWeightCount4096 (w : Nat) : Nat :=
  (List.range 4096).countP (fun k => bitVecPopcount (m17GolayEncode (BitVec.ofNat 12 k)) == w)

/-- Pack/unpack `(tIdx, aIdx, bIdx) : (BitVec 4)^3` into a 12-bit coordinate vector. -/
def packTuryn12 (tIdx aIdx bIdx : BitVec 4) : BitVec 12 :=
  (tIdx.zeroExtend 12) ||| ((aIdx.zeroExtend 12) <<< 4) ||| ((bIdx.zeroExtend 12) <<< 8)

def unpackTuryn12 (u : BitVec 12) : BitVec 4 × BitVec 4 × BitVec 4 :=
  (u.truncate 4, u.extractLsb' 4 4, u.extractLsb' 8 4)

def turynMap12 (u : BitVec 12) : BitVec 24 :=
  let (t, a, b) := unpackTuryn12 u
  turynMap t a b

/-- Map a Turyn triple `(t, a, b)` directly to its M17 systematic message `BitVec 12`. -/
def turynToM17Msg (tIdx aIdx bIdx : BitVec 4) : BitVec 12 :=
  (turynMap tIdx aIdx bIdx).extractLsb' 12 12

/-- Explicit branchless `12x12` inverse linear map from M17 `12`-bit message to packed `(t, a, b)`. -/
def kM17ToTurynBasisCol : Nat → BitVec 12
  | 0  => 0xf0f#12 | 1  => 0x4bf#12 | 2  => 0x660#12 | 3  => 0x607#12
  | 4  => 0x110#12 | 5  => 0x303#12 | 6  => 0xebd#12 | 7  => 0x330#12
  | 8  => 0x231#12 | 9  => 0x514#12 | 10 => 0x466#12 | _  => 0x705#12

def m17MsgToTuryn12 (m : BitVec 12) : BitVec 12 :=
  (bvBitMask m 0  12 &&& kM17ToTurynBasisCol 0)  ^^^
  (bvBitMask m 1  12 &&& kM17ToTurynBasisCol 1)  ^^^
  (bvBitMask m 2  12 &&& kM17ToTurynBasisCol 2)  ^^^
  (bvBitMask m 3  12 &&& kM17ToTurynBasisCol 3)  ^^^
  (bvBitMask m 4  12 &&& kM17ToTurynBasisCol 4)  ^^^
  (bvBitMask m 5  12 &&& kM17ToTurynBasisCol 5)  ^^^
  (bvBitMask m 6  12 &&& kM17ToTurynBasisCol 6)  ^^^
  (bvBitMask m 7  12 &&& kM17ToTurynBasisCol 7)  ^^^
  (bvBitMask m 8  12 &&& kM17ToTurynBasisCol 8)  ^^^
  (bvBitMask m 9  12 &&& kM17ToTurynBasisCol 9)  ^^^
  (bvBitMask m 10 12 &&& kM17ToTurynBasisCol 10) ^^^
  (bvBitMask m 11 12 &&& kM17ToTurynBasisCol 11)

def m17MsgToTuryn (m : BitVec 12) : BitVec 4 × BitVec 4 × BitVec 4 :=
  unpackTuryn12 (m17MsgToTuryn12 m)

/-- Pack a 3-bit quotient index and 1 complement bit (`c = true` XORs all four generators `= 0xff`). -/
def packQuotComplement (q3 : BitVec 3) (comp : Bool) : BitVec 4 :=
  if comp then (q3.zeroExtend 4) ^^^ 0xF#4 else q3.zeroExtend 4

/-! ### 3. `bobcat_verify` Normative Limits (`bobcat.h` & Section 3.1) -/

def kBobcatMaxObservations : Nat := 32768
def kBobcatMaxLlrScaleQ16  : Nat := 262144
def kBobcatMaxQ8Mag        : Nat := 32767
def kBobcatMaxHarqVisits   : Nat := 8
def kInt64MaxVal           : Int := 9223372036854775807  -- 2^63 - 1
def kInt64MinVal           : Int := -9223372036854775808 -- -2^63

end BobcatBounds
