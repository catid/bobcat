/-
  BobcatBounds/Defs.lean
  Core zero-Mathlib mathematical & BOBCAT_1.0 operational definitions for:
    - GF(2^8) binary polynomial arithmetic, GFNI qword affine transforms & 4-representation groupoid
    - Cyclic Reed-Solomon systematic encoding, shortening, modified syndromes, Chien & Forney
    - M17 Extended Golay (24,12), Turyn (T x H x H) octet decomposition & soft-ML correlation
    - bobcat_verify integer LLR ingest, Bayesian posterior odds, Forney erasure, Neyman-Pearson & Q_cell
    - Verify-Then-Commit (VTC) VerifiedTicket & atomic non-mutation caller store transitions
-/

namespace BobcatBounds

/-! ### 1. BitVec & Binary Polynomial Primitives (GF(2)[x] & GF(2^8)) -/

/-- Standard basis bitvector `1 <<< i` of width `w`. -/
def bvBasis (w i : Nat) : BitVec w := (1#w) <<< i

/-- Prefix bit-sum `\bigoplus_{k < m} x_k * (1 <<< k)` of `x : BitVec w`. -/
def bvPrefix (w : Nat) (x : BitVec w) : Nat → BitVec w
  | 0 => 0#w
  | k + 1 => bvPrefix w x k ^^^ (if x.getLsbD k then bvBasis w k else 0#w)

/-- Hamming weight (`popcount`) of an arbitrary-width `BitVec w`. -/
def bitVecPopcountAux {w : Nat} (v : BitVec w) : Nat → Nat
  | 0 => 0
  | k + 1 => bitVecPopcountAux v k + (if v.getLsbD k then 1 else 0)

def bitVecPopcount {w : Nat} (v : BitVec w) : Nat :=
  bitVecPopcountAux v w

/-- Exact 8-bit XOR parity of a byte (`parity(b)` in `{false, true}`). -/
def byteParity (b : BitVec 8) : Bool :=
  xor (xor (xor (b.getLsbD 0) (b.getLsbD 1)) (xor (b.getLsbD 2) (b.getLsbD 3)))
      (xor (xor (b.getLsbD 4) (b.getLsbD 5)) (xor (b.getLsbD 6) (b.getLsbD 7)))

/-- Branchless all-ones/all-zeros mask from bit `k` of `v`: `0xFF..F` if bit `k` is `1`, else `0`.
    Evaluates eagerly via Lean kernel `BitVec` primitives (`0` call-by-name `if` branching!). -/
def bvBitMask {w : Nat} (v : BitVec w) (k : Nat) (outW : Nat) : BitVec outW :=
  0#outW - (((v >>> k).zeroExtend outW) &&& 1#outW)

/-- Carryless binary polynomial multiplication `a(x) * b(x)` for 8-bit operands into 16 bits. -/
def clmul8Aux (a16 : BitVec 16) (b : BitVec 8) : Nat → BitVec 16
  | 0 => 0#16
  | k + 1 => clmul8Aux a16 b k ^^^ (bvBitMask b k 16 &&& (a16 <<< k))

def clmul8 (a b : BitVec 8) : BitVec 16 :=
  clmul8Aux (a.zeroExtend 16) b 8

/-- Top-down 8-step Euclidean polynomial reduction of `p : BitVec 16` modulo a monic degree-8
    modulus `m16 : BitVec 16` (`m16.getLsbD 8 = true`, high bits `9..15` zero). -/
def polyMod8Aux (m16 : BitVec 16) : Nat → BitVec 16 → BitVec 16
  | 0, p => p
  | k + 1, p =>
      let bit := 8 + k
      let pNext := p ^^^ (bvBitMask p bit 16 &&& (m16 <<< k))
      polyMod8Aux m16 k pNext

def polyMod8 (m16 : BitVec 16) (p : BitVec 16) : BitVec 8 :=
  (polyMod8Aux m16 8 p).truncate 8

/-- General binary polynomial degree on `Nat` bitsets (`0` at `0`, `floor(log2 p)` for `p > 0`). -/
def polyDegNatAux (p : Nat) : Nat → Nat
  | 0 => 0
  | k + 1 => if p.testBit (k + 1) then k + 1 else polyDegNatAux p k

/-- Carryless binary polynomial product over unbounded `Nat` bitsets (`GF(2)[x]`). -/
def clmulNatAux (a b : Nat) : Nat → Nat
  | 0 => 0
  | k + 1 =>
      let prev := clmulNatAux a b k
      if b.testBit k then prev ^^^ (a <<< k) else prev

def clmulNat (a b : Nat) : Nat :=
  clmulNatAux a b (b + 1)

/-- Linear shift-and-reduce multiplication by `x` in `GF(2)[x] / (x^8 + polyLow)`. -/
def gf8MulX (polyLow : BitVec 8) (x : BitVec 8) : BitVec 8 :=
  (x <<< 1) ^^^ (bvBitMask x 7 8 &&& polyLow)

def gf8IterMulX (polyLow : BitVec 8) : Nat → BitVec 8 → BitVec 8
  | 0, x => x
  | k + 1, x => gf8MulX polyLow (gf8IterMulX polyLow k x)

def gf8MulAux (polyLow : BitVec 8) (a b : BitVec 8) : Nat → BitVec 8
  | 0 => 0#8
  | k + 1 => gf8MulAux polyLow a b k ^^^ (bvBitMask b k 8 &&& gf8IterMulX polyLow k a)

def packBits8 (f : Nat → Bool) : BitVec 8 :=
  (if f 0 then 0x01#8 else 0#8) |||
  (if f 1 then 0x02#8 else 0#8) |||
  (if f 2 then 0x04#8 else 0#8) |||
  (if f 3 then 0x08#8 else 0#8) |||
  (if f 4 then 0x10#8 else 0#8) |||
  (if f 5 then 0x20#8 else 0#8) |||
  (if f 6 then 0x40#8 else 0#8) |||
  (if f 7 then 0x80#8 else 0#8)

/-- Byte multiplication in `GF(2)[x] / (m16)` for monic degree-8 modulus `m16`. -/
def gf8Mul (m16 : BitVec 16) (a b : BitVec 8) : BitVec 8 :=
  gf8MulAux (m16.truncate 8) a b 8

/-- Natural-exponent power `x^e` in `GF(2^8)` modulo `m16`. -/
def gf8Pow (m16 : BitVec 16) (x : BitVec 8) : Nat → BitVec 8
  | 0 => 1#8
  | e + 1 => gf8Mul m16 x (gf8Pow m16 x e)

/-- Fast repeated-squaring `x^254` inverse candidate in `GF(2^8)` modulo `m16`. -/
def gf8Inv (m16 : BitVec 16) (x : BitVec 8) : BitVec 8 :=
  let x2   := gf8Mul m16 x x
  let x3   := gf8Mul m16 x2 x
  let x6   := gf8Mul m16 x3 x3
  let x7   := gf8Mul m16 x6 x
  let x14  := gf8Mul m16 x7 x7
  let x15  := gf8Mul m16 x14 x
  let x30  := gf8Mul m16 x15 x15
  let x31  := gf8Mul m16 x30 x
  let x62  := gf8Mul m16 x31 x31
  let x63  := gf8Mul m16 x62 x
  let x126 := gf8Mul m16 x63 x63
  let x127 := gf8Mul m16 x126 x
  gf8Mul m16 x127 x127

/-- Absolute field trace `\mathrm{Tr}_{GF(2^8)/GF(2)}(z) = \bigoplus_{k=0}^7 z^{2^k}`. -/
def gf8IterSq (m16 : BitVec 16) : Nat → BitVec 8 → BitVec 8
  | 0, z => z
  | k + 1, z =>
      let prev := gf8IterSq m16 k z
      gf8Mul m16 prev prev

def gf8TraceByte (m16 : BitVec 16) (z : BitVec 8) : BitVec 8 :=
  (gf8IterSq m16 0 z) ^^^ (gf8IterSq m16 1 z) ^^^ (gf8IterSq m16 2 z) ^^^ (gf8IterSq m16 3 z) ^^^
  (gf8IterSq m16 4 z) ^^^ (gf8IterSq m16 5 z) ^^^ (gf8IterSq m16 6 z) ^^^ (gf8IterSq m16 7 z)

/-! ### 2. Intel GFNI Qword-Lane Affine Transform & Four Wire Representations -/

/-- Direct Intel `VGF2P8AFFINEQB` qword-lane specification:
    output bit `i` (`0..7`) XORs `imm[i]` with `\bigoplus_{k=0}^7 (x[k] && M[(7 - i)*8 + k])`. -/
def gfniQwordBit (M : BitVec 64) (imm : BitVec 8) (x : BitVec 8) (i : Nat) : Bool :=
  let base := (7 - i) * 8
  let p :=
    xor (xor (xor (x.getLsbD 0 && M.getLsbD (base + 0)) (x.getLsbD 1 && M.getLsbD (base + 1)))
             (xor (x.getLsbD 2 && M.getLsbD (base + 2)) (x.getLsbD 3 && M.getLsbD (base + 3))))
        (xor (xor (x.getLsbD 4 && M.getLsbD (base + 4)) (x.getLsbD 5 && M.getLsbD (base + 5)))
             (xor (x.getLsbD 6 && M.getLsbD (base + 6)) (x.getLsbD 7 && M.getLsbD (base + 7))))
  xor (imm.getLsbD i) p

def gfniQwordLane (M : BitVec 64) (imm : BitVec 8) (x : BitVec 8) : BitVec 8 :=
  packBits8 (gfniQwordBit M imm x)

/-- Section 3.2 row extraction: `((M >> (56 - 8*i)) & 255)`. -/
def gfniSection32Row (M : BitVec 64) (i : Nat) : BitVec 8 :=
  ((M >>> (56 - 8 * i)) &&& 0xFF#64).truncate 8

/-- Section 3.2 eight-row parity specification with zero immediate. -/
def gfniParityRows (M : BitVec 64) (x : BitVec 8) : BitVec 8 :=
  packBits8 (fun i => byteParity (x &&& gfniSection32Row M i))

/-- The four BOBCAT_1.0 `rs1b` wire representations (Section 3.2 Table). -/
inductive GF8WireRepr where
  | poly11D
  | poly12D
  | poly187
  | dual187
  deriving DecidableEq, Repr

/-! ### 3. Cyclic Reed-Solomon Polynomials, Encoding, Syndromes, Chien & Forney -/

/-- Valid BOBCAT_1.0 RS field moduli (`0x11D`, `0x12D`, `0x187`, where `0x02` has order 255). -/
def ValidRSModulus (m16 : BitVec 16) : Prop :=
  m16 = 0x11D#16 ∨ m16 = 0x12D#16 ∨ m16 = 0x187#16

/-- Valid BOBCAT_1.0 RS configuration domain (Section 3.2 & Section 6.3). -/
def ValidRSParams (m16 : BitVec 16) (n k fcr prim : Nat) : Prop :=
  ValidRSModulus m16 ∧
  1 ≤ k ∧ k < n ∧ n ≤ 255 ∧
  fcr < 255 ∧
  1 ≤ prim ∧ prim < 255 ∧ Nat.gcd prim 255 = 1

/-- Primitive root step `\beta = 0x02^{\mathrm{prim}}` in modulus `m16`. -/
def rsBeta (m16 : BitVec 16) (prim : Nat) : BitVec 8 :=
  gf8Pow m16 0x02#8 prim

/-- Wire location power `X_j = \beta^{n - 1 - j}` for wire index `0 <= j < n`. -/
def rsWireLoc (m16 : BitVec 16) (n prim j : Nat) : BitVec 8 :=
  gf8Pow m16 (rsBeta m16 prim) (n - 1 - j)

/-- Generator root `\rho_i = \beta^{\mathrm{fcr} + i}` for `0 <= i < r`. -/
def rsGenRoot (m16 : BitVec 16) (fcr prim i : Nat) : BitVec 8 :=
  gf8Pow m16 (rsBeta m16 prim) (fcr + i)

/-- Ascending-degree polynomials over `GF(2^8)`: `[c_0, c_1, ...]` represents `\sum_t c_t z^t`. -/
abbrev Poly8 := List (BitVec 8)

def poly8Coeff (p : Poly8) (d : Nat) : BitVec 8 :=
  p.getD d 0#8

def poly8Add : Poly8 → Poly8 → Poly8
  | [], q => q
  | p, [] => p
  | a :: ps, b :: qs => (a ^^^ b) :: poly8Add ps qs

def poly8Scale (m16 : BitVec 16) (c : BitVec 8) (p : Poly8) : Poly8 :=
  p.map (fun a => gf8Mul m16 c a)

def poly8Mul (m16 : BitVec 16) : Poly8 → Poly8 → Poly8
  | [], _ => []
  | a :: ps, q => poly8Add (poly8Scale m16 a q) (0#8 :: poly8Mul m16 ps q)

/-- Evaluate ascending-degree `p(z) = \sum_t c_t z^t` at `z : BitVec 8`. -/
def poly8Eval (m16 : BitVec 16) : Poly8 → BitVec 8 → BitVec 8
  | [], _ => 0#8
  | a :: ps, z => a ^^^ gf8Mul m16 z (poly8Eval m16 ps z)

/-- Truncate ascending-degree series modulo `z^r` (returning exact length `r`, padded with `0`). -/
def poly8ModZr (r : Nat) (p : Poly8) : Poly8 :=
  (List.range r).map (poly8Coeff p)

/-- Formal characteristic-2 derivative `p'(z) = \sum_{t >= 1, t odd} c_t z^{t-1}`. -/
def poly8DerivAux : Nat → Poly8 → Poly8
  | _, [] => []
  | idx, c :: cs =>
      let coeff := if idx % 2 == 1 then c else 0#8
      coeff :: poly8DerivAux (idx + 1) cs

def poly8Deriv (p : Poly8) : Poly8 :=
  match p with
  | [] => []
  | _ :: cs => poly8DerivAux 1 cs

/-- Descending-degree Horner evaluation of a wire vector `w = [w_0, ..., w_{n-1}]` at `z`. -/
def rsHorner (m16 : BitVec 16) (w : List (BitVec 8)) (z : BitVec 8) : BitVec 8 :=
  w.foldl (fun acc b => gf8Mul m16 acc z ^^^ b) 0#8

/-- Horner syndrome `S_i = \sum_{j=0}^{n-1} y_j X_j^{\mathrm{fcr} + i}` for wire vector `y`. -/
def rsSyndrome (m16 : BitVec 16) (fcr prim : Nat) (y : List (BitVec 8)) (i : Nat) : BitVec 8 :=
  let n := y.length
  (List.range n).foldl
    (fun acc j =>
      let yj := y.getD j 0#8
      let xj := rsWireLoc m16 n prim j
      acc ^^^ gf8Mul m16 yj (gf8Pow m16 xj (fcr + i)))
    0#8

/-- Descending-degree monic RS generator polynomial `g(x) = \prod_{i=0}^{r-1} (x + \beta^{\mathrm{fcr}+i})`
    of length `r + 1` with leading coefficient `g[0] = 1`. -/
def rsGenPolyDesc (m16 : BitVec 16) (fcr prim r : Nat) : List (BitVec 8) :=
  (List.range r).foldl
    (fun g i =>
      let root := rsGenRoot m16 fcr prim i
      let shifted := g ++ [0#8]
      let scaled := 0#8 :: g.map (fun c => gf8Mul m16 c root)
      List.zipWith (· ^^^ ·) shifted scaled)
    [1#8]

/-- One LFSR feedback step on length-`r` shift register `reg` with incoming symbol `sym`
    and generator tail `gTail` (the `r` coefficients of `g` after leading `1`). -/
def rsLfsrStep (m16 : BitVec 16) (gTail : List (BitVec 8)) (reg : List (BitVec 8)) (sym : BitVec 8) :
    List (BitVec 8) :=
  let fb := sym ^^^ reg.getD 0 0#8
  let shifted := (reg.drop 1) ++ [0#8]
  List.zipWith (fun rByte gByte => rByte ^^^ gf8Mul m16 fb gByte) shifted gTail

/-- Systematic division parity remainder of length `r` for wire message `msg`. -/
def rsParityDesc (m16 : BitVec 16) (fcr prim r : Nat) (msg : List (BitVec 8)) : List (BitVec 8) :=
  let gTail := (rsGenPolyDesc m16 fcr prim r).drop 1
  msg.foldl (rsLfsrStep m16 gTail) (List.replicate r 0#8)

/-- Systematic wire codeword `msg ++ parity` of length `msg.length + r`. -/
def rsEncode (m16 : BitVec 16) (fcr prim r : Nat) (msg : List (BitVec 8)) : List (BitVec 8) :=
  msg ++ rsParityDesc m16 fcr prim r msg

/-- Syndrome polynomial `S(z) = \sum_{i=0}^{r-1} S_i z^i` of length `r`. -/
def rsSyndromePoly (m16 : BitVec 16) (fcr prim r : Nat) (y : List (BitVec 8)) : Poly8 :=
  (List.range r).map (rsSyndrome m16 fcr prim y)

/-- Locator polynomial `\prod_{u \in L} (1 + X_u z)` in ascending degree. -/
def rsLocatorPoly (m16 : BitVec 16) (n prim : Nat) : List Nat → Poly8
  | [] => [1#8]
  | u :: us =>
      poly8Mul m16 [1#8, rsWireLoc m16 n prim u] (rsLocatorPoly m16 n prim us)

/-- Modified syndrome sequence after multiplying `S(z)` by `\Gamma(z)` modulo `z^r` and dropping `e = |E|`. -/
def rsModifiedSyndromes (m16 : BitVec 16) (fcr prim r : Nat) (y : List (BitVec 8)) (erasures : List Nat) :
    List (BitVec 8) :=
  let n := y.length
  let gamma := rsLocatorPoly m16 n prim erasures
  let prod := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) gamma)
  prod.drop erasures.length

/-- Sum over unknown error positions `j < n, j \notin E` of `\Delta_j X_j^{fcr + e + i} \Gamma(X_j^{-1})`
    (Theorem 11 `rs_modified_syndromes`). -/
def rsUnknownErrorSum (m16 : BitVec 16) (n fcr prim : Nat)
    (err : List (BitVec 8)) (erasures : List Nat) (i : Nat) : BitVec 8 :=
  let e := erasures.length
  let gamma := rsLocatorPoly m16 n prim erasures
  (List.range n).foldl
    (fun acc j =>
      if decide (j ∈ erasures) then acc
      else
        let dj := err.getD j 0#8
        let xj := rsWireLoc m16 n prim j
        let xjInv := gf8Inv m16 xj
        acc ^^^ gf8Mul m16 dj (gf8Mul m16 (gf8Pow m16 xj (fcr + e + i)) (poly8Eval m16 gamma xjInv)))
    0#8

/-- Section 3.2 Forney error-magnitude formula at wire index `j`:
    `\Delta_j = X_j * (X_j^{\mathrm{fcr}})^{-1} * \Omega(X_j^{-1}) * (\Lambda'(X_j^{-1}))^{-1}`. -/
def rsForneyMagnitude (m16 : BitVec 16) (n fcr prim : Nat)
    (omega lambda : Poly8) (j : Nat) : BitVec 8 :=
  let xj := rsWireLoc m16 n prim j
  let xjInv := gf8Inv m16 xj
  let xjFcrInv := gf8Inv m16 (gf8Pow m16 xj fcr)
  let num := poly8Eval m16 omega xjInv
  let den := poly8Eval m16 (poly8Deriv lambda) xjInv
  gf8Mul m16 (gf8Mul m16 xj xjFcrInv) (gf8Mul m16 num (gf8Inv m16 den))

/-! ### 4. M17 Extended Golay `(24,12)` & Turyn Soft-ML Definitions -/

/-- Top-down Euclidean remainder of 23-bit `m <<< 11` modulo degree-11 `g12` (`0xc75`). -/
def polyMod23By11Aux (g23 : BitVec 23) : Nat → BitVec 23 → BitVec 23
  | 0, p => p
  | k + 1, p =>
      let bit := 11 + k
      let pNext := p ^^^ (bvBitMask p bit 23 &&& (g23 <<< k))
      polyMod23By11Aux g23 k pNext

/-- Cyclic `(23,12)` Golay word `cyc(m, 0xc75) = (m << 11) xor rem(m << 11, 0xc75)`. -/
def m17Cyc23 (m : BitVec 12) : BitVec 23 :=
  let shifted : BitVec 23 := (m.zeroExtend 23) <<< 11
  let rem : BitVec 23 := (polyMod23By11Aux 0x000c75#23 12 shifted) &&& 0x0007ff#23
  shifted ^^^ rem

/-- Parity of all 23 bits of a `BitVec 23` (`true` when odd weight). -/
def parity23 (w : BitVec 23) : Bool :=
  bitVecPopcount w % 2 == 1

/-- Frozen M17 Extended Golay `(24,12)` encoder `ext(cyc(m, 0xc75))` (Section 3.3). -/
def m17GolayEncode (m : BitVec 12) : BitVec 24 :=
  let c23 := m17Cyc23 m
  (c23.zeroExtend 24 <<< 1) ||| (if parity23 c23 then 1#24 else 0#24)

def hammingDist24 (u v : BitVec 24) : Nat :=
  bitVecPopcount (u ^^^ v)

/-- F_2 inner product `\langle u, v \rangle \in \{false, true\}` on 24-bit words. -/
def dotF2_24 (u v : BitVec 24) : Bool :=
  bitVecPopcount (u &&& v) % 2 == 1

def IsM17Codeword (v : BitVec 24) : Prop :=
  ∃ m : BitVec 12, m17GolayEncode m = v

def IsOrthogonalToM17 (v : BitVec 24) : Prop :=
  ∀ m : BitVec 12, dotF2_24 v (m17GolayEncode m) = false

/-- Systematic parity syndrome `s(v) = parity(v_hi) ^^^ v_lo` in `BitVec 12`. -/
def m17Syndrome (v : BitVec 24) : BitVec 12 :=
  let hi : BitVec 12 := v.extractLsb' 12 12
  let lo : BitVec 12 := v.truncate 12
  ((m17GolayEncode hi).truncate 12) ^^^ lo

/-- Deposit three 8-bit octets `(x, y, z)` onto bit-index lists `(a0, a1, a2)` in `BitVec 24`. -/
def depositOctet (pos : Fin 8 → Nat) (oct : BitVec 8) : BitVec 24 :=
  (List.finRange 8).foldl
    (fun acc j => if oct.getLsbD j.val then acc ^^^ ((1#24) <<< (pos j)) else acc)
    0#24

/-- Single-bit weighted LLR disagreement cost (Section 3.1: positive LLR favors bit `0`). -/
def llrBitDisagree (ell : Int) (bit : Bool) : Int :=
  if (!bit && ell < 0) then -ell
  else if (bit && ell > 0) then ell
  else 0

/-- Full 24-bit weighted LLR disagreement cost `D(llrs, w)` in integer units. -/
def llrDisagree24 (llrs : Fin 24 → Int) (w : BitVec 24) : Int :=
  (List.finRange 24).foldl
    (fun acc i => acc + llrBitDisagree (llrs i) (w.getLsbD i.val))
    0

/-- Signed octet correlation `\sum_{j=0}^7 (-1)^{oct_j} llrs(pos j)`. -/
def octetSignedCorr (llrs : Fin 24 → Int) (pos : Fin 8 → Nat) (oct : BitVec 8) : Int :=
  (List.finRange 8).foldl
    (fun acc j =>
      let idx := pos j
      let lval := if h : idx < 24 then llrs ⟨idx, h⟩ else 0
      acc + (if oct.getLsbD j.val then -lval else lval))
    0

/-! ### 5. `bobcat_verify` Integer Ingest, Bayesian Odds, Forney, NP & `Q_cell` -/

/-- Round-to-nearest ties-to-even right shift by 16 (`src/core/metrics.hpp:rne_shr16_u64`). -/
def rneShr16 (prod : Nat) : Nat :=
  (prod + 32767 + ((prod / 65536) % 2)) / 65536

/-- Exact integer LLR normalization & clamping (`src/core/metrics.hpp:normalize_one_llr_q8`). -/
def normalizeOneLlrQ8 (rawVal : Int) (width : Nat) (scaleQ16 : Nat) : Int :=
  let v : Int :=
    if width == 8 then
      (if rawVal ≤ -128 then -127 else rawVal) * 32
    else
      (if rawVal ≤ -32768 then -32767 else rawVal)
  if v == 0 then
    0
  else
    let mag : Nat := v.natAbs
    let prod : Nat := mag * scaleQ16
    let scaled : Nat := min (rneShr16 prod) 32767
    if v < 0 then -Int.ofNat scaled else Int.ofNat scaled

/-- Sum of `Nat`-valued weights over `Fin n`. -/
def sumFinNat {n : Nat} (f : Fin n → Nat) : Nat :=
  (List.finRange n).foldl (fun acc i => acc + f i) 0

/-- Forney threshold acceptance predicate `W >= 2^b * D`. -/
def acceptOddsBits (b W D : Nat) : Prop :=
  2 ^ b * D ≤ W

/-- Denominator-cleared Bayes posterior loss (`*(1 + 2^b) * totalMass`) for wrong cost `1`
    and erasure cost `1 / (1 + 2^b)` (Section 3.1 & Theorem 36). -/
def forneyScaledLoss {M : Nat} (b totalMass : Nat) (candMass : Fin M → Nat) :
    Option (Fin M) → Nat
  | some c => (1 + 2 ^ b) * (totalMass - candMass c)
  | none   => totalMass

/-- Forney MAP-or-erase decision rule for MAP winner `w`. -/
def forneyDecision {M : Nat} (b : Nat) (candMass : Fin M → Nat) (omittedMass : Nat) (w : Fin M) :
    Option (Fin M) :=
  let totalMass := sumFinNat candMass + omittedMass
  let W := candMass w
  let D := totalMass - W
  if 2 ^ b * D ≤ W then some w else none

/-- Boolean acceptance indicator across `L` looks with lower-score threshold `2^(F + J) * sDen`
    and arbitrary per-look structural/posterior filter `extraGate` (Theorem 39). -/
def npAnyLookAccepts {L N : Nat}
    (scoreLo : Fin L → Fin N → Nat)
    (extraGate : Fin L → Fin N → Bool)
    (F J sDen : Nat) (ω : Fin N) : Bool :=
  (List.finRange L).any (fun ℓ => decide (2 ^ (F + J) * sDen ≤ scoreLo ℓ ω) && extraGate ℓ ω)

/-- Null probability mass numerator of `npAnyLookAccepts` under discrete null weights `p0`. -/
def npFalseAlarmMass {L N : Nat}
    (p0 : Fin N → Nat)
    (scoreLo : Fin L → Fin N → Nat)
    (extraGate : Fin L → Fin N → Bool)
    (F J sDen : Nat) : Nat :=
  sumFinNat (fun ω => if npAnyLookAccepts scoreLo extraGate F J sDen ω then p0 ω else 0)

/-- Signed whole-bit log2 false-alarm bound field `pfa_bound_log2 = -F` (Section 3.1). -/
def pfaBoundLog2 (F : Nat) : Int :=
  -Int.ofNat F

/-- Registered observation-cell probability decomposition for `Q_cell` (Section 3.1 & Theorem 41).
    Models unnormalized nonnegative integer probability masses with common denominator:
    - Under `H1` (prior weight `pi1 > 0`), decision event `T` partitions into disjoint masses
      `mCorrect` (true word wins), `mOmitted` (true word omitted from list), and `mListedLost`
      (true word listed but lost), out of total `H1` sample mass `h1Total > 0`.
    - Under `H0` (prior weight `pi0`), event `T` has mass `h0Accept` out of `h0Total > 0`. -/
structure CellDecisionMasses where
  pi0 : Nat
  pi1 : Nat
  h0Accept : Nat
  h0Total : Nat
  mCorrect : Nat
  mOmitted : Nat
  mListedLost : Nat
  h1Total : Nat
  h_pi1_pos : 0 < pi1
  h_h0_pos : 0 < h0Total
  h_h1_pos : 0 < h1Total

def CellDecisionMasses.h1EventT (c : CellDecisionMasses) : Nat :=
  c.mCorrect + c.mOmitted + c.mListedLost

/-- Prior-weighted correct-delivery posterior numerator on `T`: `pi1 * P(T /\ correct | H1)`
    cleared by `h0Total * h1Total`. -/
def CellDecisionMasses.correctJointScaled (c : CellDecisionMasses) : Nat :=
  c.pi1 * c.mCorrect * c.h0Total

/-- Prior-weighted incorrect-delivery posterior numerator on `T` (both `H1` wrong-winner modes
    plus `H0` false-alarm acceptance), cleared by `h0Total * h1Total`. -/
def CellDecisionMasses.wrongJointScaled (c : CellDecisionMasses) : Nat :=
  c.pi1 * (c.mOmitted + c.mListedLost) * c.h0Total + c.pi0 * c.h0Accept * c.h1Total

/-! ### 6. Verify-Then-Commit (`VTC`) Ticket & Non-Mutation State Machine (`src/core/commit.cpp`) -/

/-- Structured verification outcome record mirroring `bobcat_verify_result_t` (`bobcat.h`). -/
structure VerifyOutcome where
  logPostRatio : Option Int  -- `none` models `BOBCAT_LOG_ZERO`
  accepted : Bool
  candidateCount : Nat
  winner : Option Nat        -- `none` models `BOBCAT_NO_INDEX`
  h0Evaluated : Bool         -- `BOBCAT_V_H0`
  npPass : Bool              -- `BOBCAT_V_NP_PASS`
  forneyPass : Bool          -- `BOBCAT_V_FORNEY_PASS`
  checksPass : Bool          -- `BOBCAT_V_CHECKS_PASS`
  tailBound : Bool           -- `BOBCAT_V_TAIL_BOUND`
  hasTie : Bool              -- `BOBCAT_V_TIE`
  deriving DecidableEq, Repr

/-- Private single-use verified ticket mirroring `bobcat::VerifiedTicket` (`src/core/commit.cpp`).
    Only `VerifiedTicket.issue?` constructs a ticket when all mandatory gates pass with no tie. -/
structure VerifiedTicket where
  private mk ::
  stagedBytes : List (BitVec 8)
  winnerIdx : Nat
  profileTag : Nat
  generation : Nat
  deriving DecidableEq, Repr

def VerifiedTicket.issue?
    (staged : List (BitVec 8))
    (profileTag generation : Nat)
    (vr : VerifyOutcome) : Option VerifiedTicket :=
  match vr.winner, vr.logPostRatio with
  | some w, some _ =>
      if vr.accepted &&
         decide (w < vr.candidateCount) &&
         !vr.hasTie &&
         vr.h0Evaluated &&
         vr.npPass &&
         vr.forneyPass &&
         vr.checksPass &&
         vr.tailBound then
        some { stagedBytes := staged, winnerIdx := w, profileTag := profileTag, generation := generation }
      else
        none
  | _, _ => none

/-- Public operation status codes distinguishing `OK` from every rejection/error path. -/
inductive OpStatus where
  | ok
  | errRejectedUnverified
  | errUncorrectable
  | errInvalidArg
  | errInternal
  deriving DecidableEq, Repr

/-- Protected caller memory image (`O` in Section 2.4) separated from disposable `scratch`
    together with the trace of writes targeting protected caller ranges. -/
structure CallerMemoryState (Report : Type) where
  protectedPayload : List (BitVec 8)
  protectedReport : Report
  scratch : List (BitVec 8)
  protectedStoreTrace : List (List (BitVec 8))
  deriving DecidableEq, Repr

/-- Legal soft-finish transition mirroring `VerifiedTicket::issue` + `VerifiedTicket::commit_soft`. -/
def softFinishStep
    (mem : CallerMemoryState VerifyOutcome)
    (staged : List (BitVec 8))
    (expectedProfile expectedGen : Nat)
    (vr : VerifyOutcome) : OpStatus × CallerMemoryState VerifyOutcome :=
  let memScratched := { mem with scratch := staged }
  match VerifiedTicket.issue? staged expectedProfile expectedGen vr with
  | none =>
      (OpStatus.errRejectedUnverified, memScratched)
  | some ticket =>
      if decide (ticket.stagedBytes = staged) &&
         decide (ticket.profileTag = expectedProfile) &&
         decide (ticket.generation = expectedGen) &&
         vr.accepted &&
         decide (vr.winner = some ticket.winnerIdx) &&
         !vr.hasTie &&
         vr.h0Evaluated && vr.npPass && vr.forneyPass && vr.checksPass && vr.tailBound then
        (OpStatus.ok,
         { protectedPayload := ticket.stagedBytes,
           protectedReport := vr,
           scratch := staged,
           protectedStoreTrace := mem.protectedStoreTrace ++ [ticket.stagedBytes] })
      else
        (OpStatus.errInternal, memScratched)

/-- General two-phase public operation execution (Section 2.4):
    Phase 1 validates & stages inside `scratch` only (`0` protected stores);
    Phase 2 commits to `protectedPayload`/`protectedReport` strictly when Phase 1 returns `some`. -/
def runPublicOp {Report : Type}
    (initMem : CallerMemoryState Report)
    (stageInScratch : List (BitVec 8) → (OpStatus × List (BitVec 8) × Option (List (BitVec 8) × Report))) :
    OpStatus × CallerMemoryState Report :=
  let (st, newScratch, stagedResult) := stageInScratch initMem.scratch
  let afterStage := { initMem with scratch := newScratch }
  match st, stagedResult with
  | OpStatus.ok, some (outBytes, outRep) =>
      (OpStatus.ok,
       { afterStage with
         protectedPayload := outBytes,
         protectedReport := outRep,
         protectedStoreTrace := initMem.protectedStoreTrace ++ [outBytes] })
  | OpStatus.ok, none =>
      (OpStatus.errInternal, afterStage)
  | errStatus, _ =>
      (errStatus, afterStage)

/-- Per-lane staged candidate outcome for `B`-word batch operations (`Theorem 63`):
    either a hard-decoded prefix satisfying its radius/syndrome check, or a soft-verified ticket. -/
inductive StagedLaneProof (HardValid : List (BitVec 8) → Prop) where
  | hardChecked (payload : List (BitVec 8)) (report : VerifyOutcome) (hHard : HardValid payload)
  | softVerified (ticket : VerifiedTicket) (vr : VerifyOutcome)
      (hIssued : VerifiedTicket.issue? ticket.stagedBytes ticket.profileTag ticket.generation vr = some ticket)

def StagedLaneProof.payload {H : List (BitVec 8) → Prop} : StagedLaneProof H → List (BitVec 8)
  | .hardChecked p _ _ => p
  | .softVerified t _ _ => t.stagedBytes

def StagedLaneProof.report {H : List (BitVec 8) → Prop} : StagedLaneProof H → VerifyOutcome
  | .hardChecked _ r _ => r
  | .softVerified _ vr _ => vr

/-- Write declared prefix `src` into `dst` (preserving unused trailing capacity `dst.drop src.length`). -/
def writeDeclaredPrefix (dst src : List (BitVec 8)) : List (BitVec 8) :=
  src ++ dst.drop src.length

/-- Atomic `B`-lane batch commit state (`B` output buffers + `B` reports + disposable scratch). -/
structure BatchCallerState (B : Nat) where
  outputs : Fin B → List (BitVec 8)
  reports : Fin B → VerifyOutcome
  scratch : List (BitVec 8)

/-- Stage all `B` lanes before the single commit phase: if every lane `i : Fin B` succeeds,
    write declared prefixes and reports atomically; if any lane fails (`none`), leave all `B`
    outputs and reports unchanged (Section 2.4 & Theorem 63). -/
def runAtomicBatch {B : Nat} {HardValid : List (BitVec 8) → Prop}
    (init : BatchCallerState B)
    (newScratch : List (BitVec 8))
    (stagedLanes : Fin B → Option (StagedLaneProof HardValid)) :
    OpStatus × BatchCallerState B :=
  if (List.finRange B).all (fun i => (stagedLanes i).isSome) then
    (OpStatus.ok,
     { outputs := fun i =>
         match stagedLanes i with
         | some lp => writeDeclaredPrefix (init.outputs i) lp.payload
         | none => init.outputs i,
       reports := fun i =>
         match stagedLanes i with
         | some lp => lp.report
         | none => init.reports i,
       scratch := newScratch })
  else
    (OpStatus.errUncorrectable, { init with scratch := newScratch })

end BobcatBounds
