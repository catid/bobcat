/-
  BobcatBounds/Defs.lean
  Core zero-Mathlib mathematical & BOBCAT_2.0 operational definitions for:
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

/-- The four BOBCAT_2.0 `rs1b` wire representations (Section 3.2 Table). -/
inductive GF8WireRepr where
  | poly11D
  | poly12D
  | poly187
  | dual187
  deriving DecidableEq, Repr

/-! ### 3. Cyclic Reed-Solomon Polynomials, Encoding, Syndromes, Chien & Forney -/

/-- Valid BOBCAT_2.0 RS field moduli (`0x11D`, `0x12D`, `0x187`, where `0x02` has order 255). -/
def ValidRSModulus (m16 : BitVec 16) : Prop :=
  m16 = 0x11D#16 ∨ m16 = 0x12D#16 ∨ m16 = 0x187#16

/-- Valid BOBCAT_2.0 RS configuration domain (Section 3.2 & Section 6.3). -/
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

/-- Unsigned intermediate product `|v| * scaleQ16` before `rneShr16` in `normalizeOneLlrQ8`
    (`src/core/metrics.hpp:normalize_one_llr_q8`, Theorem 31 `B2-44`). -/
def normalizeOneLlrIntermProd (rawVal : Int) (width : Nat) (scaleQ16 : Nat) : Nat :=
  let v : Int :=
    if width == 8 then
      (if rawVal ≤ -128 then -127 else rawVal) * 32
    else
      (if rawVal ≤ -32768 then -32767 else rawVal)
  v.natAbs * scaleQ16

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

/-- Pinned 16-entry upward-rounded Q60 table `ceil(2^(2^-(bit+1)) * 2^60)`
    (`src/verify/calibration.cpp:113-130`, Theorem 41 `B2-23`). -/
def kPow2NegKCeilQ60 : Fin 16 → Nat
  | ⟨0, _⟩  => 1630477228166597777
  | ⟨1, _⟩  => 1371062456318104878
  | ⟨2, _⟩  => 1257269815929830109
  | ⟨3, _⟩  => 1203965700457697123
  | ⟨4, _⟩  => 1178167198179750971
  | ⟨5, _⟩  => 1165475996665667823
  | ⟨6, _⟩  => 1159181754367685998
  | ⟨7, _⟩  => 1156047391917129431
  | ⟨8, _⟩  => 1154483390303177195
  | ⟨9, _⟩  => 1153702183144312518
  | ⟨10, _⟩ => 1153311777820267003
  | ⟨11, _⟩ => 1153116624702523244
  | ⟨12, _⟩ => 1153019060527275927
  | ⟨13, _⟩ => 1152970281535252810
  | ⟨14, _⟩ => 1152945892813103189
  | ⟨15, _⟩ => 1152933698645489089
  | ⟨_ + 16, h⟩ => False.elim (by omega)

/-- Pure-integer upward-rounded Q60 enclosure of `2^(fracQ16 / 65536)` for `fracQ16 in 0..65535`
    (`src/verify/calibration.cpp:107-140`, Theorem 41 `B2-23`). -/
def exp2FracCeilQ60 (fracQ16 : Nat) : Nat :=
  let oneQ60 := 1 <<< 60
  if fracQ16 == 0 then
    oneQ60
  else
    (List.finRange 16).foldl
      (fun acc (bit : Fin 16) =>
        if ((fracQ16 >>> (15 - bit.val)) &&& 1) != 0 then
          (acc * kPow2NegKCeilQ60 bit + (oneQ60 - 1)) / oneQ60
        else
          acc)
      oneQ60

/-- Upward-rounded Q96 noise term `ceil(2^(96 + log_h0_h1_q16/65536 - F))` computed from Q60
    `exp2FracCeilQ60` and exact left/ceiling-right shifts (`src/verify/calibration.cpp:292-311`). -/
def cellNoiseTerm96 (logH0H1Q16 F : Nat) : Nat :=
  let hInt := logH0H1Q16 >>> 16
  let hFrac := logH0H1Q16 &&& 0xFFFF
  let fracQ60 := exp2FracCeilQ60 hFrac
  if F ≤ 36 + hInt then
    fracQ60 <<< ((36 + hInt) - F)
  else
    let rsh := F - (36 + hInt)
    (fracQ60 + (1 <<< rsh) - 1) / (1 <<< rsh)

/-- Exact C++ calibrated cell Forney odds acceptance gate `(num96 >> odds_bits) >= den96`
    for `log_h0_h1_q16 in [0, 32 * 65536]` (`src/verify/calibration.cpp:265-329`). -/
def cellForneyPassQ96 (lLoQ48 uHiQ48 logH0H1Q16 F b : Nat) : Bool :=
  let q48 := 1 <<< 48
  if lLoQ48 == 0 || decide (q48 < lLoQ48) || decide (q48 ≤ uHiQ48) ||
     decide (32 * 65536 < logH0H1Q16) || decide (F < 20) || decide (60 < F) then
    false
  else
    let num96 := (q48 - uHiQ48) * lLoQ48
    let den96 := uHiQ48 * lLoQ48 + cellNoiseTerm96 logH0H1Q16 F
    if num96 == 0 || den96 == 0 || decide (128 ≤ b) then
      false
    else
      decide (den96 ≤ (num96 / (1 <<< b)))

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

/-- Trusted independent reference record for `bobcat_vara_hf_ack` (`Theorem 64`). -/
structure TrustedAckReference where
  session : Nat
  sequence : Nat
  payloadBytes : List (BitVec 8)
  deriving DecidableEq, Repr

/-- Validated `bobcat_vara_hf_ack` commit transition (`Section 3.7` & `Theorem 64`):
    requires a verified soft ticket on `stagedPayload` matching `(stateSession, stateSeq)` AND
    exact bytewise equality against `trustedRef` for the same `(session, sequence)` before writing
    the 128-bit (`16`-byte) `ackCodedBytes` to protected caller storage. -/
def varaAckStep
    (initMem : CallerMemoryState VerifyOutcome)
    (stateSession stateSeq expectedProfile expectedGen : Nat)
    (stagedPayload : List (BitVec 8))
    (vr : VerifyOutcome)
    (trustedRef : Option TrustedAckReference)
    (ackCodedBytes : List (BitVec 8)) : OpStatus × CallerMemoryState VerifyOutcome :=
  let memScratched := { initMem with scratch := stagedPayload }
  match VerifiedTicket.issue? stagedPayload expectedProfile expectedGen vr, trustedRef with
  | some ticket, some ref =>
      if decide (ackCodedBytes.length = 16) &&
         decide (ref.session = stateSession) &&
         decide (ref.sequence = stateSeq) &&
         decide (stagedPayload = ref.payloadBytes) &&
         decide (ticket.stagedBytes = stagedPayload) &&
         decide (ticket.profileTag = expectedProfile) &&
         decide (ticket.generation = expectedGen) &&
         vr.accepted &&
         decide (vr.winner = some ticket.winnerIdx) &&
         !vr.hasTie &&
         vr.h0Evaluated && vr.npPass && vr.forneyPass && vr.checksPass && vr.tailBound then
        (OpStatus.ok,
         { protectedPayload := ackCodedBytes,
           protectedReport := vr,
           scratch := stagedPayload,
           protectedStoreTrace := initMem.protectedStoreTrace ++ [ackCodedBytes] })
      else
        (OpStatus.errRejectedUnverified, memScratched)
  | _, _ =>
      (OpStatus.errRejectedUnverified, memScratched)

/-! ### 7. Berlekamp-Massey, RiBM, 49-Byte Fast Layout & Hard RS Decoder (`Section 3.2` & `6.3`) -/

/-- Discrepancy `\sum_{j=0}^{L} C_j * s_{i - j}` at 0-based sample `i` (`i >= L` during recurrence). -/
def rsBmDiscrepancy (m16 : BitVec 16) (C : Poly8) (L : Nat) (s : List (BitVec 8)) (i : Nat) : BitVec 8 :=
  (List.range (L + 1)).foldl
    (fun acc j => acc ^^^ gf8Mul m16 (poly8Coeff C j) (s.getD (i - j) 0#8))
    0#8

/-- An LFSR `(C, L)` has constant term `1`, degree `<= L`, and annihilates prefix `N` (`L <= i < N`). -/
def RsLfsrGenerates (m16 : BitVec 16) (s : List (BitVec 8)) (N : Nat) (C : Poly8) (L : Nat) : Prop :=
  poly8Coeff C 0 = 1#8 ∧
  C.length ≤ L + 1 ∧
  (∀ i : Nat, L ≤ i → i < N → rsBmDiscrepancy m16 C L s i = 0#8)

/-- Scalar normalized Berlekamp-Massey state (`Section 3.2` bullet 3). -/
structure RsBmState where
  C : Poly8
  B : Poly8
  L : Nat
  m : Nat
  b : BitVec 8
  deriving DecidableEq, Repr

def rsBmInit : RsBmState :=
  { C := [1#8], B := [1#8], L := 0, m := 1, b := 1#8 }

/-- Shift ascending-degree polynomial `P` by `z^m` (`m` leading zero coefficients). -/
def poly8Shift (m : Nat) (P : Poly8) : Poly8 :=
  List.replicate m 0#8 ++ P

def rsBmStep (m16 : BitVec 16) (s : List (BitVec 8)) (i : Nat) (st : RsBmState) : RsBmState :=
  let d := rsBmDiscrepancy m16 st.C st.L s i
  if d == 0#8 then
    { st with m := st.m + 1 }
  else
    let coef := gf8Mul m16 d (gf8Inv m16 st.b)
    let cNext := poly8Add st.C (poly8Scale m16 coef (poly8Shift st.m st.B))
    if 2 * st.L ≤ i then
      { C := cNext, B := st.C, L := i + 1 - st.L, m := 1, b := d }
    else
      { st with C := cNext, m := st.m + 1 }

def rsBmPrefix (m16 : BitVec 16) (s : List (BitVec 8)) : Nat → RsBmState
  | 0 => rsBmInit
  | k + 1 => rsBmStep m16 s k (rsBmPrefix m16 s k)

def rsBmRun (m16 : BitVec 16) (s : List (BitVec 8)) : RsBmState :=
  rsBmPrefix m16 s s.length

/-- Division-free (unnormalized) Berlekamp-Massey update (`Section 3.2` bullet 3:
    `C' = b * C + d * z^m * B`, preserving nonzero common scale). -/
structure RsInvFreeBmState where
  C : Poly8
  B : Poly8
  L : Nat
  m : Nat
  b : BitVec 8
  deriving DecidableEq, Repr

def rsInvFreeBmInit : RsInvFreeBmState :=
  { C := [1#8], B := [1#8], L := 0, m := 1, b := 1#8 }

def rsInvFreeBmStep (m16 : BitVec 16) (s : List (BitVec 8)) (i : Nat) (st : RsInvFreeBmState) :
    RsInvFreeBmState :=
  let d := rsBmDiscrepancy m16 st.C st.L s i
  let cNext := poly8Add (poly8Scale m16 st.b st.C) (poly8Scale m16 d (poly8Shift st.m st.B))
  if d != 0#8 && decide (2 * st.L ≤ i) then
    { C := cNext, B := st.C, L := i + 1 - st.L, m := 1, b := d }
  else
    { st with C := cNext, m := st.m + 1 }

def rsInvFreeBmPrefix (m16 : BitVec 16) (s : List (BitVec 8)) : Nat → RsInvFreeBmState
  | 0 => rsInvFreeBmInit
  | k + 1 => rsInvFreeBmStep m16 s k (rsInvFreeBmPrefix m16 s k)

def rsInvFreeBmRun (m16 : BitVec 16) (s : List (BitVec 8)) : RsInvFreeBmState :=
  rsInvFreeBmPrefix m16 s s.length

/-- Section 3.2 49-byte active RiBM fast-layout vector (`r <= 32` evaluator/recurrence bytes `0..31`
    followed by `17` unknown-error locator bytes `32..48` storing `uf.C` for degrees `0..16`,
    prior to post-kernel `Gamma * C` convolution at `engine_common.inl:658-673`). -/
def rsFast49Pack (r : Nat) (omega cLoc : Poly8) : List (BitVec 8) :=
  (List.range 32).map (fun d => if d < r then poly8Coeff omega d else 0#8) ++
  (List.range 17).map (fun d => poly8Coeff cLoc d)

def rsFast49ExtractEval (r : Nat) (vec49 : List (BitVec 8)) : Poly8 :=
  (vec49.take 32).take r

def rsFast49ExtractLoc (degBound : Nat) (vec49 : List (BitVec 8)) : Poly8 :=
  (vec49.drop 32).take (degBound + 1)

/-- Chien reciprocal root scan across transmitted wire positions `0 <= j < n`. -/
def rsChienRoots (m16 : BitVec 16) (n prim : Nat) (lambda : Poly8) : List Nat :=
  (List.range n).filter (fun j => poly8Eval m16 lambda (gf8Inv m16 (rsWireLoc m16 n prim j)) == 0#8)

/-- Count changed wire bytes outside declared erasure set `erasures`. -/
def rsOutsideDiffCount (u v : List (BitVec 8)) (n : Nat) (erasures : List Nat) : Nat :=
  (List.range n).countP (fun j => !decide (j ∈ erasures) && (u.getD j 0#8 != v.getD j 0#8))

/-- Full Section 3.2 hard BM/Chien/Forney Reed-Solomon decoder with syndrome & radius verification. -/
def rsDecodeHard (m16 : BitVec 16) (n k fcr prim : Nat)
    (y : List (BitVec 8)) (erasures : List Nat) : Option (List (BitVec 8)) :=
  let r := n - k
  let e := erasures.length
  if (y.length == n) && decide (e ≤ r) && decide erasures.Nodup && erasures.all (fun u => decide (u < n)) then
    let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
    let bm := rsBmRun m16 modSyn
    if decide (2 * bm.L + e ≤ r) then
      let gamma := rsLocatorPoly m16 n prim erasures
      let lambda := poly8Mul m16 gamma bm.C
      let omega := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) lambda)
      let roots := rsChienRoots m16 n prim lambda
      if roots.length == bm.L + e &&
         erasures.all (fun u => decide (u ∈ roots)) &&
         roots.all (fun j =>
           poly8Eval m16 (poly8Deriv lambda) (gf8Inv m16 (rsWireLoc m16 n prim j)) != 0#8) then
        let corr := (List.range n).map (fun j =>
          if decide (j ∈ roots) then
            y.getD j 0#8 ^^^ rsForneyMagnitude m16 n fcr prim omega lambda j
          else
            y.getD j 0#8)
        if (List.range r).all (fun i => rsSyndrome m16 fcr prim corr i == 0#8) &&
           decide (2 * rsOutsideDiffCount y corr n erasures + e ≤ r) then
          some corr
        else
          none
      else
        none
    else
      none
  else
    none

/-! ### 8. Mode S / ADS-B Cyclic `[112, 88, 6]` Definitions (`Section 3.8` & `6.5`) -/

/-- Mode S degree-24 binary CRC generator `0x1fff409` (`popcount = 16`). -/
def kModeSGen : Nat := 0x1fff409

def modeSNextResidue (cur : Nat) : Nat :=
  let sh := cur <<< 1
  if Nat.testBit sh 24 then Nat.xor sh kModeSGen else sh

/-- Remainder `S(i) = x^i mod 0x1fff409` as a 24-bit `Nat`. -/
def modeSResidue : Nat → Nat
  | 0 => 1
  | i + 1 => modeSNextResidue (modeSResidue i)

/-- XOR syndrome `\bigoplus_{i \in supp} S(i)` of an exponent list `supp`. -/
def modeSSupportSyndrome (supp : List Nat) : Nat :=
  supp.foldl (fun acc i => Nat.xor acc (modeSResidue i)) 0

/-- Canonical strictly ascending `k`-element support inside `{0..111}`. -/
def IsModeSSupport (k : Nat) (supp : List Nat) : Prop :=
  supp.length = k ∧ supp.Pairwise (· < ·) ∧ (∀ i ∈ supp, i < 112)

/-- 112-bit Mode S polynomial syndrome `\bigoplus_{i=0}^{111} w_i S(i)` (`BitVec 112` bit `i` = `x^i`). -/
def modeSWord112Syndrome (w : BitVec 112) : Nat :=
  (List.range 112).foldl
    (fun acc i => if w.getLsbD i then Nat.xor acc (modeSResidue i) else acc)
    0

def modeSSupportToWord112 (supp : List Nat) : BitVec 112 :=
  supp.foldl (fun acc i => acc ^^^ ((1#112) <<< i)) 0#112

abbrev popcount112 (v : BitVec 112) : Nat :=
  bitVecPopcount v

def hammingDist112 (u v : BitVec 112) : Nat :=
  bitVecPopcount (u ^^^ v)

/-! ### 9. Outward `logadd`, LSE Fold, NP Optimality & Sign Mixture (`Section 3.1` & `6.6`) -/

/-- Balanced binary tree of `Nat` constants for `O(log N)` kernel table lookups. -/
inductive NatTree where
  | leaf (v : Nat)
  | node (l r : NatTree)
  deriving DecidableEq, Repr

def natTreeGetAt : Nat → NatTree → Nat → Nat
  | 0, NatTree.leaf v, _ => v
  | d + 1, NatTree.node l r, idx =>
      if Nat.testBit idx d then natTreeGetAt d r idx else natTreeGetAt d l idx
  | _, _, _ => 0

/-- Outward upper `logadd_hi_q16` (`src/verify/posterior.cpp:36-52`), `none` = `BOBCAT_LOG_ZERO`. -/
def logaddHiWith (ceilTable : Nat → Nat) (a b : Option Int) : Option Int :=
  match a, b with
  | none, y => y
  | x, none => x
  | some x, some y =>
      let hi := if y ≤ x then x else y
      let lo := if y ≤ x then y else x
      let gap := (hi - lo).toNat
      let jFloor := gap / 256
      let corr : Int := if jFloor ≤ 8192 then Int.ofNat (ceilTable jFloor) else 1
      some (hi + corr)

/-- Outward lower `logadd_lo_q16` (`src/verify/posterior.cpp:54-70`), `none` = `BOBCAT_LOG_ZERO`. -/
def logaddLoWith (floorTable : Nat → Nat) (a b : Option Int) : Option Int :=
  match a, b with
  | none, y => y
  | x, none => x
  | some x, some y =>
      let hi := if y ≤ x then x else y
      let lo := if y ≤ x then y else x
      let gap := (hi - lo).toNat
      let jCeil := (gap + 255) / 256
      let corr : Int := if jCeil ≤ 8192 then Int.ofNat (floorTable jCeil) else 0
      some (hi + corr)

def lseFoldHiWith (ceilTable : Nat → Nat) (xs : List (Option Int)) : Option Int :=
  xs.foldl (logaddHiWith ceilTable) none

def lseFoldLoWith (floorTable : Nat → Nat) (xs : List (Option Int)) : Option Int :=
  xs.foldl (logaddLoWith floorTable) none

/-- Positive rational Q16 base-2 scale `num q / den q > 0` (`0` collapse to zero at negative `q`). -/
structure Q16RatScale where
  num : Int → Nat
  den : Int → Nat
  num_pos : ∀ q : Int, 0 < num q
  den_pos : ∀ q : Int, 0 < den q

def q16RatLe (s : Q16RatScale) (q1 q2 : Int) : Prop :=
  s.num q1 * s.den q2 ≤ s.num q2 * s.den q1

def q16RatAddLe (s : Q16RatScale) (a b c : Int) : Prop :=
  (s.num a * s.den b + s.num b * s.den a) * s.den c ≤ s.num c * (s.den a * s.den b)

def q16RatLeAdd (s : Q16RatScale) (c a b : Int) : Prop :=
  s.num c * (s.den a * s.den b) ≤ (s.num a * s.den b + s.num b * s.den a) * s.den c

/-- Monotone positive rational Q16 base-2 scale compatible with outward `floorTable`/`ceilTable`
    bounds and integer octave shifts (`Section 3.1`). -/
def ValidQ16RatLogAddScaleWith (floorTable ceilTable : Nat → Nat) (s : Q16RatScale) : Prop :=
  (∀ q1 q2 : Int, q1 ≤ q2 → q16RatLe s q1 q2) ∧
  (∀ hi lo : Int, lo ≤ hi →
    let gap := (hi - lo).toNat
    let jFloor := gap / 256
    let corrHi : Int := if jFloor ≤ 8192 then Int.ofNat (ceilTable jFloor) else 1
    q16RatAddLe s hi lo (hi + corrHi)) ∧
  (∀ hi lo : Int, lo ≤ hi →
    let gap := (hi - lo).toNat
    let jCeil := (gap + 255) / 256
    let corrLo : Int := if jCeil ≤ 8192 then Int.ofNat (floorTable jCeil) else 0
    q16RatLeAdd s (hi + corrLo) hi lo) ∧
  (∀ (b : Nat) (q : Int),
    2 ^ b * s.num q * s.den (q + Int.ofNat b * 65536) ≤
      s.num (q + Int.ofNat b * 65536) * s.den q)

/-- Cleared-denominator enclosure of a nonnegative integer mass `w : Nat` (in units of
    `1 / unitDen`, `0 < unitDen`) by Q16 log bounds `(lo, hi)` under positive rational scale `s`. -/
def q16RatMassEnclosed (s : Q16RatScale) (unitDen : Nat) (w : Nat) (lo hi : Option Int) : Prop :=
  0 < unitDen ∧
  (match lo with
   | none => True
   | some q => s.num q * unitDen ≤ w * s.den q) ∧
  (match hi with
   | none => w = 0
   | some q => w * s.den q ≤ s.num q * unitDen)

/-- Neyman-Pearson likelihood-ratio test `cNum * p0(w) <= cDen * p1(w)` (`Theorem 37`). -/
def npLrTest {N : Nat} (p0 p1 : Fin N → Nat) (cNum cDen : Nat) (ω : Fin N) : Bool :=
  decide (cNum * p0 ω ≤ cDen * p1 ω)

def npTestMass {N : Nat} (p : Fin N → Nat) (test : Fin N → Bool) : Nat :=
  sumFinNat (fun ω => if test ω then p ω else 0)

/-- Fair-sign single-bit likelihood-ratio numerator `2 * qAgr` on agreement and `2 * pDis` on
    disagreement, relative to denominator `qAgr + pDis` (`Section 3.1` & `Theorem 38`). -/
def signBitLrNum (pDis qAgr : Nat) (obsSign tmplBit : Bool) : Nat :=
  if obsSign == tmplBit then 2 * qAgr else 2 * pDis

def signWordLrNum {n : Nat} (pDis qAgr : Fin n → Nat) (obsSign tmpl : BitVec n) : Nat :=
  (List.finRange n).foldl
    (fun acc i => acc * signBitLrNum (pDis i) (qAgr i) (obsSign.getLsbD i.val) (tmpl.getLsbD i.val))
    1

def signWordLrDen {n : Nat} (pDis qAgr : Fin n → Nat) : Nat :=
  (List.finRange n).foldl (fun acc i => acc * (qAgr i + pDis i)) 1

/-- Deterministic membership check conditioning (`Theorem 40`). -/
def condCheckOnce {M : Nat} (mass : Fin M → Nat) (chk : Fin M → Bool) (c : Fin M) : Nat :=
  if chk c then mass c else 0

/-! ### 10. Binary Matrices, MRIP, OSD Gray Shells & `eBCH(128,64)` (`Section 3.5` & `6.7`) -/

abbrev BinMat (r c : Nat) := Fin r → Fin c → Bool

def binMatId (k : Nat) : BinMat k k :=
  fun i j => i.val == j.val

def binDot {m : Nat} (u v : Fin m → Bool) : Bool :=
  (List.finRange m).foldl (fun acc t => xor acc (u t && v t)) false

def binMatMul {a b c : Nat} (A : BinMat a b) (B : BinMat b c) : BinMat a c :=
  fun i j => binDot (fun t => A i t) (fun t => B t j)

def binVecMatMul {r c : Nat} (u : Fin r → Bool) (G : BinMat r c) : Fin c → Bool :=
  fun j => binDot u (fun i => G i j)

def binMatVecMul {r c : Nat} (H : BinMat r c) (x : Fin c → Bool) : Fin r → Bool :=
  fun i => binDot (fun j => H i j) x

/-- Swap rows `r1` and `r2` in `M : BinMat k c`. -/
def binSwapRows {k c : Nat} (r1 r2 : Fin k) (M : BinMat k c) : BinMat k c :=
  fun i j =>
    if i == r1 then M r2 j
    else if i == r2 then M r1 j
    else M i j

/-- Swap columns `c1` and `c2` in `M : BinMat r k`. -/
def binSwapCols {r k : Nat} (c1 c2 : Fin k) (M : BinMat r k) : BinMat r k :=
  fun i j =>
    if j == c1 then M i c2
    else if j == c2 then M i c1
    else M i j

/-- Eliminate `pivCol` from all rows `i != pivRow` in `G` by XORing row `pivRow`. -/
def binElimRowsG {k n : Nat} (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) : BinMat k n :=
  fun i j =>
    if i != pivRow && G i pivCol then xor (G i j) (G pivRow j) else G i j

/-- Matching left-multiplier row update on `U : BinMat k k` using `G`'s column `pivCol`. -/
def binElimRowsU {k n : Nat} (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) (U : BinMat k k) :
    BinMat k k :=
  fun i j =>
    if i != pivRow && G i pivCol then xor (U i j) (U pivRow j) else U i j

/-- Matching inverse column update on `Uinv : BinMat k k` (`U * Uinv = I_k`). -/
def binElimColsUinv {k n : Nat} (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) (Uinv : BinMat k k) :
    BinMat k k :=
  fun i j =>
    if j == pivRow then
      (List.finRange k).foldl
        (fun acc t => if t != pivRow && G t pivCol then xor acc (Uinv i t) else acc)
        (Uinv i pivRow)
    else
      Uinv i j

/-- Find first row `p >= r` (`p : Fin k`) where `G p col = true`. -/
def mripFindPivotRow {k n : Nat} (G : BinMat k n) (r : Nat) (col : Fin n) : Option (Fin k) :=
  (List.finRange k).find? (fun p => decide (r ≤ p.val) && G p col)

/-- Greedy MRIP elimination loop across reliability-ordered candidate columns `cols`
    starting at pivot index `r` (`0 <= r <= k`). Returns `(curG, U, Uinv, selectedCols)` when
    `k - r` independent columns are found. -/
def mripLoop {k n : Nat} (r : Nat) :
    List (Fin n) → BinMat k n → BinMat k k → BinMat k k → List (Fin n) →
      Option (BinMat k n × BinMat k k × BinMat k k × List (Fin n))
  | cols, curG, U, Uinv, acc =>
      if hDone : k ≤ r then
        some (curG, U, Uinv, acc.reverse)
      else
        match cols with
        | [] => none
        | col :: rest =>
            match mripFindPivotRow curG r col with
            | none => mripLoop r rest curG U Uinv acc
            | some p =>
                let rFin : Fin k := ⟨r, Nat.lt_of_not_le hDone⟩
                let gSw := binSwapRows rFin p curG
                let uSw := binSwapRows rFin p U
                let uiSw := binSwapCols rFin p Uinv
                let gElim := binElimRowsG rFin col gSw
                let uElim := binElimRowsU rFin col gSw uSw
                let uiElim := binElimColsUinv rFin col gSw uiSw
                mripLoop (r + 1) rest gElim uElim uiElim (col :: acc)
termination_by cols => cols.length

def mripTransform {k n : Nat} (G : BinMat k n) (colOrder : List (Fin n)) :
    Option (BinMat k n × BinMat k k × BinMat k k × List (Fin n)) :=
  mripLoop 0 colOrder G (binMatId k) (binMatId k) []

/-- Fixed-weight reflected Gray-code recursion (`Section 3.5`:
    `G(m, w) = G(m-1, w)` with bit `m-1 = false`, followed by `(G(m-1, w-1)).reverse` with `true`). -/
def osdGrayLists : Nat → Nat → List (List Bool)
  | 0, 0 => [[]]
  | 0, _ + 1 => []
  | m + 1, 0 => [List.replicate (m + 1) false]
  | m + 1, w + 1 =>
      (osdGrayLists m (w + 1)).map (fun bs => bs ++ [false]) ++
      (osdGrayLists m w).reverse.map (fun bs => bs ++ [true])

def boolListWeight (bs : List Bool) : Nat :=
  bs.countP (· == true)

def boolListXor : List Bool → List Bool → List Bool
  | a :: as, b :: bs => xor a b :: boolListXor as bs
  | _, _ => []

/-- Weighted channel LLR disagreement on a general `n`-bit codeword `w : Fin n → Bool`. -/
def llrDisagreeVec {n : Nat} (llrs : Fin n → Int) (w : Fin n → Bool) : Int :=
  (List.finRange n).foldl (fun acc i => acc + llrBitDisagree (llrs i) (w i)) 0

/-- Hard slice on `llrs i` (`Section 3.1`: positive or zero slices to `0`/`false`, negative to `1`/`true`). -/
def llrHardBit (ell : Int) : Bool :=
  decide (ell < 0)

/-- `GF(2^7)` multiplication modulo primitive `0x89` (`x^7 + x^3 + 1`) for `eBCH(128,64)`. -/
def gf7MulX (x : BitVec 7) : BitVec 7 :=
  (x <<< 1) ^^^ (bvBitMask x 6 7 &&& 0x09#7)

def gf7IterMulX : Nat → BitVec 7 → BitVec 7
  | 0, x => x
  | k + 1, x => gf7MulX (gf7IterMulX k x)

def gf7MulAux (a b : BitVec 7) : Nat → BitVec 7
  | 0 => 0#7
  | k + 1 => gf7MulAux a b k ^^^ (bvBitMask b k 7 &&& gf7IterMulX k a)

def gf7Mul (a b : BitVec 7) : BitVec 7 :=
  gf7MulAux a b 7

def gf7Pow (x : BitVec 7) : Nat → BitVec 7
  | 0 => 1#7
  | e + 1 => gf7Mul x (gf7Pow x e)

/-- Top-down binary Euclidean remainder of 127-bit `p` modulo degree-63 `g` (`0xa1ab815bc7ec8025`). -/
def polyMod127By63Aux (g127 : BitVec 127) : Nat → BitVec 127 → BitVec 127
  | 0, p => p
  | k + 1, p =>
      let bit := 63 + k
      let pNext := p ^^^ (bvBitMask p bit 127 &&& (g127 <<< k))
      polyMod127By63Aux g127 k pNext

def kEbch128Gen64 : BitVec 64 := 0xa1ab815bc7ec8025#64

def ebch128Cyc127 (m : BitVec 64) : BitVec 127 :=
  let shifted : BitVec 127 := (m.zeroExtend 127) <<< 63
  let g127 : BitVec 127 := kEbch128Gen64.zeroExtend 127
  let rem : BitVec 127 := (polyMod127By63Aux g127 64 shifted) &&& ((1#127 <<< 63) - 1#127)
  shifted ^^^ rem

def ebch128Encode (m : BitVec 64) : BitVec 128 :=
  let c127 := ebch128Cyc127 m
  let oddPar : Bool := bitVecPopcount c127 % 2 == 1
  (c127.zeroExtend 128 <<< 1) ||| (if oddPar then 1#128 else 0#128)

/-! ### 11. Syndrome-Cut Trellis, Viterbi List, WAVA & Line Trellis (`Section 3.3, 3.4` & `6.8`) -/

/-- Insert a `Nat` bitvector into a descending echelon basis over `GF(2)`. -/
def gf2BasisInsert (x : Nat) : List Nat → List Nat
  | [] => if x == 0 then [] else [x]
  | b :: bs =>
      if x == 0 then b :: bs
      else
        let xRed := if (Nat.xor x b) < x then Nat.xor x b else x
        if xRed == 0 then b :: bs
        else if b < xRed then xRed :: b :: bs
        else b :: gf2BasisInsert xRed bs

def gf2BasisOfCols (cols : List Nat) : List Nat :=
  cols.foldl (fun basis c => gf2BasisInsert c basis) []

def gf2RankCols (cols : List Nat) : Nat :=
  (gf2BasisOfCols cols).length

def gf2ReduceByBasis (x : Nat) (basis : List Nat) : Nat :=
  basis.foldl (fun cur b => if (Nat.xor cur b) < cur then Nat.xor cur b else cur) x

def gf2InSpan (cols : List Nat) (s : Nat) : Bool :=
  gf2ReduceByBasis s (gf2BasisOfCols cols) == 0

/-- Inclusive-rank cut sum `\sum_{i=0}^{n-1} 2^{rank(prefix_{i+1}) + rank(suffix_i) - rank(all)}`
    of a reduced intersection-of-spans syndrome trellis (`Section 3.3`, renamed per `B2-28`). -/
def syndromeCutInclusiveRankSum (cols : List Nat) : Nat :=
  let rTot := gf2RankCols cols
  (List.range cols.length).foldl
    (fun acc i =>
      let a := gf2RankCols (cols.take (i + 1))
      let b := gf2RankCols (cols.drop i)
      acc + (1 <<< (a + b - rTot)))
    0

/-- Actual executed reduced-trellis branch count
    `\sum_{i=0}^{n-1} 2^{rank(prefix_i) + 1 + rank(suffix_{i+1}) - rank(all)}`
    (`src/golay/syndrome.cpp:302-339`, `BT15 = 316`, `POCSAG32 = 21,756`, `B2-28`). -/
def syndromeCutExecutedBranches (cols : List Nat) : Nat :=
  let rTot := gf2RankCols cols
  (List.range cols.length).foldl
    (fun acc i =>
      let a := gf2RankCols (cols.take i)
      let b := gf2RankCols (cols.drop (i + 1))
      acc + (1 <<< (a + 1 + b - rTot)))
    0

/-- Enumerate all `2^m` binary bitlists of exact length `m`. -/
def allBoolLists : Nat → List (List Bool)
  | 0 => [[]]
  | m + 1 =>
      (allBoolLists m).map (false :: ·) ++
      (allBoolLists m).map (true :: ·)

/-- Valid path through the intersection-of-spans reduced syndrome trellis from `0` to `0`. -/
def syndromeCutPathCheck : List Nat → List Nat → Nat → List Bool → Bool
  | _, [], cur, [] => cur == 0
  | pref, h :: suff, cur, b :: bs =>
      let inCut := gf2InSpan pref cur && gf2InSpan (h :: suff) cur
      let nxt := if b then Nat.xor cur h else cur
      inCut && syndromeCutPathCheck (h :: pref) suff nxt bs
  | _, _, _, _ => false

/-- Direct full-word syndrome `\bigoplus_{i} b_i * h_i` of `bits` against `cols`. -/
def directColsSyndrome : List Nat → List Bool → Nat
  | h :: hs, b :: bs => Nat.xor (if b then h else 0) (directColsSyndrome hs bs)
  | _, _ => 0

/-- Convolutional shift-register state transition `((state << 1) + b) mod 2^(K - 1)`. -/
def convNextState (K : Nat) (state : Nat) (b : Bool) : Nat :=
  ((state <<< 1) + (if b then 1 else 0)) % (1 <<< (K - 1))

def convRunStates (K : Nat) (st : Nat) : List Bool → Nat
  | [] => st
  | b :: bs => convRunStates K (convNextState K st b) bs

/-- Tail-biting initial state formed by shifting the last `K - 1` chronological bits from `0`. -/
def tailBitingInitState (K : Nat) (bits : List Bool) : Nat :=
  convRunStates K 0 (bits.drop (bits.length - (K - 1)))

/-- FM0 half-symbol transition (`Section 3.4`: `a = l xor 1`, `d = a xor (1 - b)`, next state `d`). -/
def fm0Step (prevLevel : Bool) (b : Bool) : (Bool × Bool) × Bool :=
  let a := !prevLevel
  let d := xor a (!b)
  ((a, d), d)

def fm0Encode (l0 : Bool) : List Bool → List (Bool × Bool)
  | [] => []
  | b :: bs =>
      let (pair, l1) := fm0Step l0 b
      pair :: fm0Encode l1 bs

def fm0DecodeHalfPairs (l0 : Bool) : List (Bool × Bool) → Option (List Bool)
  | [] => some []
  | (a, d) :: rest =>
      if a == !l0 then
        let b := !(xor a d)
        match fm0DecodeHalfPairs d rest with
        | some bs => some (b :: bs)
        | none => none
      else
        none

/-- Miller half-symbol transition (`Section 3.4`:
    `a = l xor ((1 - p) * (1 - b))`, `d = a xor b`, next state `(d, b)`). -/
def millerStep (prevLevel prevBit : Bool) (b : Bool) : (Bool × Bool) × (Bool × Bool) :=
  let a := xor prevLevel ((!prevBit) && (!b))
  let d := xor a b
  ((a, d), (d, b))

def millerEncode (l0 p0 : Bool) : List Bool → List (Bool × Bool)
  | [] => []
  | b :: bs =>
      let (pair, (l1, p1)) := millerStep l0 p0 b
      pair :: millerEncode l1 p1 bs

def millerDecodeHalfPairs (l0 p0 : Bool) : List (Bool × Bool) → Option (List Bool)
  | [] => some []
  | (a, d) :: rest =>
      let b := xor a d
      if a == xor l0 ((!p0) && (!b)) then
        match millerDecodeHalfPairs d b rest with
        | some bs => some (b :: bs)
        | none => none
      else
        none

/-- Weighted LLR disagreement over a sequence of half-symbol pairs `(a_t, d_t)`. -/
def halfSymbolDisagree : List (Int × Int) → List (Bool × Bool) → Int
  | (la, ld) :: lrest, (a, d) :: prest =>
      llrBitDisagree la a + llrBitDisagree ld d + halfSymbolDisagree lrest prest
  | _, _ => 0

/-! ### 12. HF LDPC, Layered Min-Sum, QRN, VARA QC-LDPC & HARQ (`Section 3.6, 3.7` & `6.9`) -/

structure LdpcParentSpec where
  graphId : Nat
  n : Nat
  k : Nat
  u : Nat
  hEdges : Nat
  scaleNum : Nat
  scaleDen : Nat
  maxOrder : Nat
  deriving DecidableEq, Repr

structure LdpcFreeDvSpec where
  profileId : Nat
  parentId : Nat
  u : Nat
  sentSys : Nat
  fixedOnes : Nat
  wireN : Nat
  deriving DecidableEq, Repr

/-- Shortening projection for FreeDV modes `17..22`: appends `fixedOnes` `true` bits to `sysPrefix`
    of length `sentSys`, computes parent parity `parityFn (sysPrefix ++ replicate fixedOnes true)`,
    and transmits `(sysPrefix, parity)` (`Section 3.6`). -/
def freeDvProjectEncode (fixedOnes : Nat) (parityFn : List Bool → List Bool) (sysPrefix : List Bool) :
    List Bool × List Bool :=
  let fullSys := sysPrefix ++ List.replicate fixedOnes true
  (sysPrefix, parityFn fullSys)

/-- Receiver fixed-ones restoration for FreeDV modes `17..22`: inserts `fixedOnes` `true` bits
    between received `rxSys` and `rxParity` to reconstruct the full parent `(sys, parity)` word. -/
def freeDvRestoreOnes (fixedOnes : Nat) (rxSys rxParity : List Bool) : List Bool × List Bool :=
  (rxSys ++ List.replicate fixedOnes true, rxParity)

/-- Initial active error remainder `err_rem[j]` around reference codeword `cHat` (`Section 3.6`):
    `|llrs[j]|` where `cHat[j] != llrHardBit(llrs[j])`, and `0` elsewhere. -/
def ldpcDualInitErr {n : Nat} (llrs : Fin n → Int) (cHat : Fin n → Bool) : Fin n → Nat :=
  fun j => if cHat j != llrHardBit (llrs j) then (llrs j).natAbs else 0

/-- Initial clean agreement remainder `clean_rem[j]` around reference codeword `cHat` (`Section 3.6`):
    `|llrs[j]|` where `cHat[j] == llrHardBit(llrs[j])`, and `0` elsewhere. -/
def ldpcDualInitClean {n : Nat} (llrs : Fin n → Int) (cHat : Fin n → Bool) : Fin n → Nat :=
  fun j => if cHat j == llrHardBit (llrs j) then (llrs j).natAbs else 0

/-- Dual parity-check reweighting lower-bound potential (`Section 3.6`, Rank 1 + 17b):
    `dualFloor + \sum_j ((1 - d_j) * errRem_j + d_j * cleanRem_j)`. -/
def ldpcDualPotential {n : Nat} (dualFloor : Nat) (errRem cleanRem : Fin n → Nat)
    (d : Fin n → Bool) : Nat :=
  dualFloor +
  sumFinNat (fun j => (if d j then 0 else errRem j) + (if d j then cleanRem j else 0))

/-- Subtract `α` from the active error coordinate `e` in `S` (`Section 3.6`). -/
def ldpcDualStepErr {n : Nat} (e : Fin n) (α : Nat) (errRem : Fin n → Nat) : Fin n → Nat :=
  fun j => if j == e then errRem j - α else errRem j

/-- Subtract `α` from `cleanRem[v]` across all `v ∈ S \ {e}` (`Section 3.6`). -/
def ldpcDualStepClean {n : Nat} (S : Fin n → Bool) (e : Fin n) (α : Nat)
    (cleanRem : Fin n → Nat) : Fin n → Nat :=
  fun j => if S j && (j != e) then cleanRem j - α else cleanRem j

/-- Sign of an extrinsic in layered normalized min-sum (`Section 3.6`: `0` has positive sign `false`). -/
def minSumNegSign (x : Int) : Bool :=
  decide (x < 0)

/-- Explicit minimum magnitude excluding `skipIdx`, scaled by `floor(scaleNum * minOther / scaleDen)`
    and signed by the XOR of signs of all `j != skipIdx` (`Section 3.6`). -/
def minSumExplicitEdge {d : Nat} (scaleNum scaleDen : Nat) (extrinsics : Fin d → Int) (skipIdx : Fin d) :
    Int :=
  let others := (List.finRange d).filter (fun j => j != skipIdx)
  match others with
  | [] => 0
  | j0 :: js =>
      let minOther := js.foldl (fun best j => min best (extrinsics j).natAbs) (extrinsics j0).natAbs
      let signOther := (j0 :: js).foldl (fun s j => xor s (minSumNegSign (extrinsics j))) false
      let mag := (scaleNum * minOther) / scaleDen
      if mag == 0 then 0 else if signOther then -Int.ofNat mag else Int.ofNat mag

/-- Single-pass `(min1, idx1, min2, totalSign)` two-minimum scan with multiplicity (`Section 3.6`). -/
def minSumTwoMinEdge {d : Nat} (scaleNum scaleDen : Nat) (extrinsics : Fin d → Int) (edge : Fin d) :
    Int :=
  if h : 2 ≤ d then
    let i0 : Fin d := ⟨0, by omega⟩
    let i1 : Fin d := ⟨1, by omega⟩
    let m0 := (extrinsics i0).natAbs
    let m1 := (extrinsics i1).natAbs
    let init : Nat × Fin d × Nat :=
      if m0 ≤ m1 then (m0, i0, m1) else (m1, i1, m0)
    let (min1, idx1, min2) :=
      ((List.finRange d).drop 2).foldl
        (fun (a1, id1, a2) j =>
          let mj := (extrinsics j).natAbs
          if mj < a1 then (mj, j, a1)
          else if mj < a2 then (a1, id1, mj)
          else (a1, id1, a2))
        init
    let totSign := (List.finRange d).foldl (fun s j => xor s (minSumNegSign (extrinsics j))) false
    let minOther := if edge == idx1 then min2 else min1
    let signOther := xor totSign (minSumNegSign (extrinsics edge))
    let mag := (scaleNum * minOther) / scaleDen
    if mag == 0 then 0 else if signOther then -Int.ofNat mag else Int.ofNat mag
  else
    0

/-- General exact round-to-nearest ties-to-even `RNE(num / den)` for `den > 0` (`Section 3.7`). -/
def rneDivNat (num den : Nat) : Nat :=
  if den == 0 then 0
  else
    let q := num / den
    let r := num % den
    if 2 * r > den then q + 1
    else if 2 * r < den then q
    else if q % 2 == 1 then q + 1
    else q

def clampSymInt (bound : Nat) (y : Int) : Int :=
  let b := Int.ofNat bound
  if y < -b then -b else if b < y then b else y

/-- Production layered normalized min-sum edge update (`src/ldpc/kernels_common.hpp:101-128`):
    clamps each incoming unclamped variable-to-check difference `diffs j` to `[-127, 127]`
    solely for the two-minimum/sign scan (`clampSymInt 127`), leaving the variable accumulator
    `diffs j` unclamped. -/
def minSumClampedLayerEdge {d : Nat} (scaleNum scaleDen : Nat)
    (diffs : Fin d → Int) (edge : Fin d) : Int :=
  minSumTwoMinEdge scaleNum scaleDen (fun j => clampSymInt 127 (diffs j)) edge

/-- Valid initial channel/pinned variable-total domain in `BOBCAT_2.0`
    (`src/ldpc/kernels_common.hpp:41-70`): either an active wire bit normalized to `[-127, 127]`
    or a shortened fixed-one variable pinned at `-16384`. -/
def ValidLdpcChannelPin (chLlr : Int) : Prop :=
  chLlr = -16384 ∨ (-127 ≤ chLlr ∧ chLlr ≤ 127)

/-- Finite-sample unbiased Gaussian folded-normal order-statistic Q20 variance scale
    `kQrnPilotScaleQ20[P]` (`src/vara_hf/engine.cpp:2533-2542`), defaulting to asymptotic
    `2304885` outside `5..64`. -/
def qrnPilotScaleQ20 (pilots : Nat) : Nat :=
  match pilots with
  | 5 => 1702465
  | 6 => 2467092
  | 7 => 1828004
  | 8 => 2422233
  | 9 => 1910338
  | 10 => 2396537
  | 11 => 1968461
  | 12 => 2379967
  | 13 => 2011671
  | 14 => 2368423
  | 15 => 2045050
  | 16 => 2359932
  | 17 => 2071610
  | 18 => 2353430
  | 19 => 2093246
  | 20 => 2348294
  | 21 => 2111210
  | 22 => 2344136
  | 23 => 2126363
  | 24 => 2340702
  | 25 => 2139318
  | 26 => 2337818
  | 27 => 2150520
  | 28 => 2335363
  | 29 => 2160303
  | 30 => 2333248
  | 31 => 2168919
  | 32 => 2331406
  | 33 => 2176567
  | 34 => 2329789
  | 35 => 2183400
  | 36 => 2328357
  | 37 => 2189542
  | 38 => 2327080
  | 39 => 2195093
  | 40 => 2325935
  | 41 => 2200135
  | 42 => 2324903
  | 43 => 2204733
  | 44 => 2323966
  | 45 => 2208945
  | 46 => 2323113
  | 47 => 2212817
  | 48 => 2322333
  | 49 => 2216389
  | 50 => 2321617
  | 51 => 2219694
  | 52 => 2320958
  | 53 => 2222761
  | 54 => 2320348
  | 55 => 2225614
  | 56 => 2319783
  | 57 => 2228276
  | 58 => 2319258
  | 59 => 2230766
  | 60 => 2318768
  | 61 => 2233098
  | 62 => 2318311
  | 63 => 2235288
  | 64 => 2317883
  | _ => 2304885

/-- QRN symbol variance `v = min(2^32 - 1, max(vFloor, RNE(qrnPilotScaleQ20(P) * r^2 / 2^20)))` (`Section 3.7`). -/
def qrnVarianceFromMedian (pilots vFloor rMed : Nat) : Nat :=
  let est := rneDivNat (qrnPilotScaleQ20 pilots * rMed * rMed) 1048576
  min 4294967295 (max vFloor est)

/-- QRN tone LLR transform for pilot count `pilots`, pilot median `rMed`, `vFloor`, and `vNom` (`Section 3.7`). -/
def qrnToneLlr (pilots vFloor vNom rMed : Nat) (y : Int) : Int :=
  let v := qrnVarianceFromMedian pilots vFloor rMed
  if 4 * v > 81 * vNom then
    0
  else
    let a := 4096 + 3 * Nat.sqrt v
    let yClip := clampSymInt a y
    if yClip == 0 then
      0
    else
      let mag := yClip.natAbs
      let scaled := min 4096 (rneDivNat (mag * 1549082005) (512 * v))
      if scaled == 0 then 0
      else if yClip < 0 then -Int.ofNat scaled else Int.ofNat scaled

/-- VARA QC-LDPC systematic block offsets by group `floor(r / 8)` (`Section 3.7`). -/
def varaSysOffsets (grp : Nat) : Nat × Nat × Nat :=
  if grp == 0 then (0, 1, 3)
  else if grp == 1 then (0, 2, 5)
  else (0, 3, 7)

/-- XOR of the three shifted systematic coordinates in VARA QC-LDPC row `(r, t)`. -/
def varaSysRowXor (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u : Fin 8 → Nat → Bool) (r : Fin 24) (t : Nat) : Bool :=
  let (d0, d1, d2) := varaSysOffsets (r.val / 8)
  let (s0, s1, s2) := shifts r
  let b0 : Fin 8 := ⟨(r.val + d0) % 8, Nat.mod_lt _ (by decide)⟩
  let b1 : Fin 8 := ⟨(r.val + d1) % 8, Nat.mod_lt _ (by decide)⟩
  let b2 : Fin 8 := ⟨(r.val + d2) % 8, Nat.mod_lt _ (by decide)⟩
  xor (xor (u b0 ((t + s0) % Z)) (u b1 ((t + s1) % Z))) (u b2 ((t + s2) % Z))

/-- Lower-bidiagonal parity recurrence `p_{r, t} = p_{r-1, t} xor sysRowXor(r, t)` (`Section 3.7`). -/
def varaEncodeParityAux (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u : Fin 8 → Nat → Bool) : Nat → Nat → Bool
  | 0, t => varaSysRowXor shifts Z u ⟨0, by decide⟩ (t % Z)
  | r + 1, t =>
      if h : r + 1 < 24 then
        xor (varaEncodeParityAux shifts Z u r (t % Z))
            (varaSysRowXor shifts Z u ⟨r + 1, h⟩ (t % Z))
      else
        false

def varaEncodeParity (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u : Fin 8 → Nat → Bool) (r : Fin 24) (t : Nat) : Bool :=
  varaEncodeParityAux shifts Z u r.val (t % Z)

/-- Check syndrome bit at block row `r`, circulant offset `t` (`Section 3.7`). -/
def varaCheckSyndrome (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u : Fin 8 → Nat → Bool) (p : Fin 24 → Nat → Bool) (r : Fin 24) (t : Nat) : Bool :=
  let tMod := t % Z
  let prevP :=
    match r.val with
    | 0 => false
    | rPrev + 1 =>
        if h : rPrev < 24 then p ⟨rPrev, h⟩ tMod else false
  xor (xor prevP (p r tMod)) (varaSysRowXor shifts Z u r tMod)

/-- Cumulative distinct parity prefix lengths `D = [ceil(k/7), ceil(k/3), k, 2k, 3k]` (`Section 3.7`). -/
def varaParityLenD (k : Nat) : Fin 5 → Nat
  | ⟨0, _⟩ => (k + 6) / 7
  | ⟨1, _⟩ => (k + 2) / 3
  | ⟨2, _⟩ => k
  | ⟨3, _⟩ => 2 * k
  | ⟨4, _⟩ => 3 * k

/-- Half-open systematic bit interval `[lo, hi)` transmitted in RV `rv` (`0..4`). -/
def varaRvSysInterval (k rv : Nat) : Nat × Nat :=
  if rv == 0 then (0, k)
  else ((rv - 1) * (k / 4), rv * (k / 4))

/-- Half-open parity stream interval `[lo, hi)` transmitted in RV `rv` starting at rate `q`. -/
def varaRvParityInterval (k q rv : Nat) : Nat × Nat :=
  if rv == 0 then
    if h : q < 5 then (0, varaParityLenD k ⟨q, h⟩) else (0, 0)
  else
    if h : q + rv < 5 then
      (varaParityLenD k ⟨q + rv - 1, by omega⟩, varaParityLenD k ⟨q + rv, h⟩)
    else
      (0, 0)

/-- Supported VARA QC-LDPC systematic block sizes `k in {128, 256, 512, 1024, 2048}`
    (`src/vara_hf/engine.cpp:70-79`). -/
def varaValidK (k : Nat) : Bool :=
  k == 128 || k == 256 || k == 512 || k == 1024 || k == 2048

/-- Exact RV mother-codeword coordinate schedule `m_coords[0 .. exp_tx_bits - 1]`
    (systematic slice followed by parity slice `k + [p_start, p_end)`,
    `src/vara_hf/engine.cpp:89-95, 3327-3329, 3375-3403`, `B2-26`). -/
def varaRvExpectedCoords (k rate rv : Nat) : List Nat :=
  let (sLo, sHi) := varaRvSysInterval k rv
  let (pLo, pHi) := varaRvParityInterval k rate rv
  ((List.range (sHi - sLo)).map (fun i => sLo + i)) ++
  ((List.range (pHi - pLo)).map (fun i => k + pLo + i))

/-- Persistent HARQ combining state (`Section 3.7` & `src/vara_hf/engine.cpp:2685-2709`). -/
structure HarqCombineState (motherLen : Nat) where
  session : Nat
  sequence : Nat
  k : Nat
  rate : Nat
  looksBudget : Nat
  lastRound : Option (Nat × Nat)  -- `(rv, repeat)`
  seenMask : Nat                  -- `1 <<< (rv * 4 + rep)` bitmask (`engine.cpp:3310, 3439`)
  sumQ8 : Fin motherLen → Int
  visits : Fin motherLen → Nat
  totalAbsQ8 : Int
  normOffsetQ16 : Int

structure HarqRoundInput (motherLen : Nat) where
  kind : Nat       -- `0 = DATA, 1 = NAK, 2 = ACK`
  rv : Nat
  rep : Nat
  session : Nat
  sequence : Nat
  k : Nat
  rate : Nat
  looks : Nat
  obs : List (Fin motherLen × Int)
  roundNormQ16 : Int

inductive HarqStatus where
  | ok
  | errDuplicate
  | errBadState
  | errInvalidArg
  | errCalibration
  deriving DecidableEq, Repr

/-- Legal next `(rv, repeat)` predicate with `seen_mask` pair tracking
    (`src/vara_hf/engine.cpp:3306-3325`, `B2-27` / `BOB-09`):
    checks `rv <= 4 - q && rep <= 3` (`errInvalidArg`), initial `(0, 0)` (`errBadState`),
    `(seenMask & (1 <<< (rv * 4 + rep))) != 0` (`errDuplicate`), and adjacent
    `(lastRv, lastRep + 1)` or `(lastRv + 1, 0)` progression (`errBadState`). -/
def harqNextRoundStatus (q : Nat) (last : Option (Nat × Nat)) (seenMask : Nat) (rv rep : Nat) :
    HarqStatus :=
  if !(decide (rv ≤ 4 - q) && decide (rep ≤ 3)) then
    HarqStatus.errInvalidArg
  else
    let pairBit := 1 <<< (rv * 4 + rep)
    match last with
    | none =>
        if rv == 0 && rep == 0 then HarqStatus.ok else HarqStatus.errBadState
    | some (lastRv, lastRep) =>
        if (seenMask &&& pairBit) != 0 then
          HarqStatus.errDuplicate
        else if (rv == lastRv && rep == lastRep + 1) || (rv == lastRv + 1 && rep == 0) then
          HarqStatus.ok
        else
          HarqStatus.errBadState

/-- Validate-before-write HARQ `combine` step mirroring production guard order and status codes
    (`src/vara_hf/engine.cpp:3297-3442`, `B2-26`, `B2-27`, `BOB-09`). -/
def harqCombineStep {motherLen : Nat}
    (st : HarqCombineState motherLen)
    (inp : HarqRoundInput motherLen) : HarqStatus × HarqCombineState motherLen :=
  if inp.kind != 0 then
    (HarqStatus.errInvalidArg, st)
  else if !(inp.session == st.session &&
            inp.sequence == st.sequence &&
            inp.k == st.k &&
            inp.rate == st.rate &&
            decide (motherLen = 4 * st.k) &&
            varaValidK st.k &&
            decide (st.rate ≤ 4)) then
    (HarqStatus.errBadState, st)
  else
    match harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep with
    | HarqStatus.ok =>
        if (inp.obs.map (fun p => p.1.val)) != varaRvExpectedCoords st.k st.rate inp.rv then
          (HarqStatus.errInvalidArg, st)
        else if !(decide (((if st.k == 128 then 8 else 4) * (5 - st.rate)) ≤ st.looksBudget) &&
                  inp.looks == st.looksBudget) then
          (HarqStatus.errCalibration, st)
        else if !inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767)) then
          (HarqStatus.errInvalidArg, st)
        else if !inp.obs.all (fun (idx, _) =>
                   decide (st.visits idx + 1 ≤ (if idx.val < st.k then 8 else 4))) then
          (HarqStatus.errBadState, st)
        else
          let pairBit := 1 <<< (inp.rv * 4 + inp.rep)
          let newSum : Fin motherLen → Int := fun idx =>
            inp.obs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) (st.sumQ8 idx)
          let newVis : Fin motherLen → Nat := fun idx =>
            inp.obs.foldl (fun acc (j, _) => if j == idx then acc + 1 else acc) (st.visits idx)
          let addAbs : Int :=
            inp.obs.foldl (fun acc (_, x) => acc + Int.ofNat x.natAbs) 0
          (HarqStatus.ok,
           { st with
             lastRound := some (inp.rv, inp.rep),
             seenMask := st.seenMask ||| pairBit,
             sumQ8 := newSum,
             visits := newVis,
             totalAbsQ8 := st.totalAbsQ8 + addAbs,
             normOffsetQ16 := st.normOffsetQ16 + inp.roundNormQ16 })
    | errSt => (errSt, st)

/-- General two-step public operation execution (`Section 2.4`):
    Step 1 validates & stages inside `scratch` only (`0` protected stores);
    Step 2 commits to `protectedPayload`/`protectedReport` strictly when Step 1 returns `some`. -/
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

/-- Stage all `B` lanes before the single commit step. If every lane `i : Fin B` succeeds,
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

/-- Single-use stateful VTC commit token mirroring `bobcat::VerifiedTicket`
    (`staged_ptr_`, `staged_bytes_`, `winner_`, `profile_tag_`, `generation_`,
    `issued_`, `consumed_`) in `src/core/commit.hpp:43-50` and `src/core/commit.cpp:15-89`.
    Nullable buffer pointers (`const void *` / `void *`) are modeled as `Option Nat`
    (`none` = `nullptr`, `some addr` = non-null buffer address `addr`). -/
structure VerifiedTicketSlot where
  stagedPtr : Option Nat := none
  stagedByteLen : Nat := 0
  winnerIdx : Nat := 0
  profileTag : Nat := 0
  generation : Nat := 0
  issued : Bool := false
  consumed : Bool := false
  deriving DecidableEq, Repr

/-- Token issuance predicate and constructor mirroring `VerifiedTicket::issue`
    (`src/core/commit.cpp:15-43`): enforces `vr.accepted == 1`, `vr.winner != NO_INDEX`,
    `vr.winner < vr.candidate_count`, `(vr.flags & BOBCAT_V_TIE) == 0`,
    all five mandatory verification flags (`H0, NP, Forney, Checks, TailBound`),
    `vr.log_post_ratio != BOBCAT_LOG_ZERO`, and `!(exact_bytes > 0 && staged_bytes == nullptr)`
    at issuance. Resets to an unissued default slot `{}` on failure. -/
def VerifiedTicketSlot.issue
    (stagedPtr : Option Nat)
    (exactBytes : Nat)
    (profileTag generation : Nat)
    (vr : VerifyOutcome) : Bool × VerifiedTicketSlot :=
  match vr.winner, vr.logPostRatio with
  | some w, some _ =>
      if vr.accepted &&
         decide (w < vr.candidateCount) &&
         (!vr.hasTie) &&
         vr.h0Evaluated &&
         vr.npPass &&
         vr.forneyPass &&
         vr.checksPass &&
         vr.tailBound &&
         !(decide (0 < exactBytes) && stagedPtr.isNone) then
        (true,
         { stagedPtr := stagedPtr,
           stagedByteLen := exactBytes,
           winnerIdx := w,
           profileTag := profileTag,
           generation := generation,
           issued := true,
           consumed := false })
      else
        (false, {})
  | _, _ => (false, {})

/-- Read-only commit-time validation mirroring `VerifiedTicket::validate_soft`
    (`src/core/commit.cpp:45-67`). Verifies active unconsumed state (`issued && !consumed`),
    non-null destination report pointer, non-null destination payload pointer with sufficient
    capacity when `exactBytes > 0`, staged pointer / byte-length / profile-cookie /
    generation-epoch identity, and staged-report header consistency (`accepted`,
    `winner = some winnerIdx`, `!hasTie`, mandatory flags) — without re-checking issuance-only
    `winner < candidateCount` or `logPostRatio != BOBCAT_LOG_ZERO`. -/
def VerifiedTicketSlot.validateSoft
    (slot : VerifiedTicketSlot)
    (dstPayloadPtr : Option Nat)
    (dstBufLen : Nat)
    (expectedStagedPtr : Option Nat)
    (exactBytes : Nat)
    (expectedProfile expectedGen : Nat)
    (stagedRep : VerifyOutcome)
    (dstReportPtr : Option Nat) : OpStatus :=
  if slot.issued &&
     (!slot.consumed) &&
     dstReportPtr.isSome &&
     !(decide (0 < exactBytes) && (dstPayloadPtr.isNone || decide (dstBufLen < exactBytes))) &&
     decide (slot.stagedPtr = expectedStagedPtr) &&
     decide (slot.stagedByteLen = exactBytes) &&
     decide (slot.profileTag = expectedProfile) &&
     decide (slot.generation = expectedGen) &&
     stagedRep.accepted &&
     decide (stagedRep.winner = some slot.winnerIdx) &&
     (!stagedRep.hasTie) &&
     stagedRep.h0Evaluated &&
     stagedRep.npPass &&
     stagedRep.forneyPass &&
     stagedRep.checksPass &&
     stagedRep.tailBound then
    OpStatus.ok
  else
    OpStatus.errInternal

/-- Single-word consume-and-store step mirroring `VerifiedTicket::commit_soft`
    (`src/core/commit.cpp:69-89`): runs `validateSoft`, marks `consumed := true`,
    writes the `exactBytes` staged prefix into `dstBuf`, and writes `stagedRep`. -/
def VerifiedTicketSlot.commitSoft
    (slot : VerifiedTicketSlot)
    (dstPayloadPtr : Option Nat)
    (dstBuf : List (BitVec 8))
    (dstReportPtr : Option Nat)
    (dstRep : VerifyOutcome)
    (expectedStagedPtr : Option Nat)
    (stagedBytesAtPtr : List (BitVec 8))
    (exactBytes : Nat)
    (expectedProfile expectedGen : Nat)
    (stagedRep : VerifyOutcome) :
    OpStatus × VerifiedTicketSlot × List (BitVec 8) × VerifyOutcome :=
  let vst := slot.validateSoft
    dstPayloadPtr dstBuf.length expectedStagedPtr exactBytes
    expectedProfile expectedGen stagedRep dstReportPtr
  if vst == OpStatus.ok then
    (OpStatus.ok,
     { slot with consumed := true },
     writeDeclaredPrefix dstBuf (stagedBytesAtPtr.take exactBytes),
     stagedRep)
  else
    (vst, slot, dstBuf, dstRep)

/-- Per-lane caller & arena-scratch pointer layout for `B`-word RS1B soft batch execution
    (`src/rs1b/soft.cpp:1365-1417, 1455-1505`). -/
structure BatchBufferLayout (B : Nat) where
  dstPayloadPtr : Fin B → Option Nat
  dstReportPtr : Fin B → Option Nat
  stagedPtr : Fin B → Option Nat

/-- Pre-issuance batch output/report non-null, capacity, and pairwise non-overlap predicate
    (`src/rs1b/soft.cpp:1365-1417`, `check_no_writable_overlaps`). -/
def rs1bBatchBuffersValid {B : Nat}
    (layout : BatchBufferLayout B) (init : BatchCallerState B) (exactBytes : Nat) : Bool :=
  (List.finRange B).all (fun i =>
    (layout.dstReportPtr i).isSome &&
    (List.finRange B).all (fun j =>
      if i == j then true else layout.dstReportPtr i != layout.dstReportPtr j) &&
    (if 0 < exactBytes then
       (layout.dstPayloadPtr i).isSome &&
       (layout.stagedPtr i).isSome &&
       decide (exactBytes ≤ (init.outputs i).length) &&
       (List.finRange B).all (fun j =>
         (layout.dstPayloadPtr i != layout.stagedPtr j) &&
         (if i == j then true else layout.dstPayloadPtr i != layout.dstPayloadPtr j))
     else
       true))

/-- Per-word candidate outcome entering batch token issuance (`src/rs1b/soft.cpp:855, 1275, 1462-1468`). -/
structure Rs1bRawWord where
  decodeStatus : OpStatus
  stagedCw : List (BitVec 8)
  verifyRes : VerifyOutcome
  deriving DecidableEq, Repr

/-- Per-word staged RS1B soft decode output in scratch (`status, stagedCw, stagedRep, ticketSlot`). -/
structure Rs1bStagedWord where
  status : OpStatus
  stagedCw : List (BitVec 8)
  stagedRep : VerifyOutcome
  ticketSlot : VerifiedTicketSlot
  deriving DecidableEq, Repr

/-- Step 1 (`src/rs1b/soft.cpp:1456-1472`): sequentially check per-word staged decode status
    before touching any caller output or report buffer. -/
def rs1bCheckDecodeLoop {B : Nat} (words : Fin B → Rs1bStagedWord) :
    List (Fin B) → OpStatus
  | [] => OpStatus.ok
  | w :: ws =>
      if (words w).status != OpStatus.ok then
        (words w).status
      else
        rs1bCheckDecodeLoop words ws

/-- Batch buffer validation and per-lane commit-token issuance stage
    (`src/rs1b/soft.cpp:1365-1417, 1455-1473` and `VerifiedTicket::issue` in
    `src/core/commit.cpp:15-43`). Enforces non-null/distinct output & report buffers and full
    `VerifyOutcome` acceptance predicates at token issuance (`gen_w = w.val + 1`). -/
def rs1bPrepareBatchCommits {B : Nat}
    (layout : BatchBufferLayout B)
    (init : BatchCallerState B)
    (exactBytes profileTag : Nat)
    (rawWords : Fin B → Rs1bRawWord) :
    OpStatus × (Fin B → Rs1bStagedWord) :=
  if !rs1bBatchBuffersValid layout init exactBytes then
    (OpStatus.errInvalidArg,
     fun w =>
       let rw := rawWords w
       { status := OpStatus.errInvalidArg,
         stagedCw := rw.stagedCw,
         stagedRep := rw.verifyRes,
         ticketSlot := {} })
  else
    let stagedWords : Fin B → Rs1bStagedWord := fun w =>
      let rw := rawWords w
      if rw.decodeStatus != OpStatus.ok then
        { status := rw.decodeStatus,
          stagedCw := rw.stagedCw,
          stagedRep := rw.verifyRes,
          ticketSlot := {} }
      else if rw.stagedCw.length != exactBytes then
        { status := OpStatus.errInternal,
          stagedCw := rw.stagedCw,
          stagedRep := rw.verifyRes,
          ticketSlot := {} }
      else
        let (issuedOk, slot) :=
          VerifiedTicketSlot.issue (layout.stagedPtr w) exactBytes profileTag (w.val + 1) rw.verifyRes
        if issuedOk then
          { status := OpStatus.ok,
            stagedCw := rw.stagedCw,
            stagedRep := rw.verifyRes,
            ticketSlot := slot }
        else
          { status := OpStatus.errRejectedUnverified,
            stagedCw := rw.stagedCw,
            stagedRep := rw.verifyRes,
            ticketSlot := {} }
    (rs1bCheckDecodeLoop stagedWords (List.finRange B), stagedWords)

/-- Step 2 (`src/rs1b/soft.cpp:1477-1490`): sequentially pre-validate all `B` tickets via
    `VerifiedTicketSlot.validateSoft` (`gen_w = w.val + 1`) verifying pointer, byte-length,
    profile-cookie, and generation-epoch identity before the first caller store. -/
def rs1bPreValidateLoop {B : Nat}
    (layout : BatchBufferLayout B)
    (init : BatchCallerState B)
    (exactBytes profileTag : Nat)
    (words : Fin B → Rs1bStagedWord) :
    List (Fin B) → OpStatus
  | [] => OpStatus.ok
  | w :: ws =>
      let sw := words w
      let vst := sw.ticketSlot.validateSoft
        (layout.dstPayloadPtr w) (init.outputs w).length
        (layout.stagedPtr w) exactBytes profileTag (w.val + 1)
        sw.stagedRep (layout.dstReportPtr w)
      if vst != OpStatus.ok then
        vst
      else
        rs1bPreValidateLoop layout init exactBytes profileTag words ws

/-- Step 3 (`src/rs1b/soft.cpp:1491-1505`): sequential word-by-word `commitSoft` store loop,
    mutating `(tickets w, state.outputs w, state.reports w)` one word at a time and aborting
    immediately if `commitSoft` returns non-`ok`. -/
def rs1bCommitSoftLoop {B : Nat}
    (layout : BatchBufferLayout B)
    (exactBytes profileTag : Nat)
    (words : Fin B → Rs1bStagedWord) :
    List (Fin B) → (Fin B → VerifiedTicketSlot) → BatchCallerState B →
      OpStatus × (Fin B → VerifiedTicketSlot) × BatchCallerState B
  | [], tickets, st => (OpStatus.ok, tickets, st)
  | w :: ws, tickets, st =>
      let sw := words w
      let (cst, slot', out', rep') :=
        (tickets w).commitSoft
          (layout.dstPayloadPtr w) (st.outputs w)
          (layout.dstReportPtr w) (st.reports w)
          (layout.stagedPtr w) sw.stagedCw
          exactBytes profileTag (w.val + 1) sw.stagedRep
      if cst != OpStatus.ok then
        (cst, tickets, st)
      else
        let tickets' : Fin B → VerifiedTicketSlot :=
          fun j => if j == w then slot' else tickets j
        let st' : BatchCallerState B :=
          { st with
            outputs := fun j => if j == w then out' else st.outputs j,
            reports := fun j => if j == w then rep' else st.reports j }
        rs1bCommitSoftLoop layout exactBytes profileTag words ws tickets' st'

/-- Full 3-step RS1B multi-word staged soft-decode validation & commit transaction
    (`src/rs1b/soft.cpp:1456-1505`). -/
def rs1bSoftBatchExec {B : Nat}
    (layout : BatchBufferLayout B)
    (init : BatchCallerState B)
    (newScratch : List (BitVec 8))
    (exactBytes profileTag : Nat)
    (words : Fin B → Rs1bStagedWord) :
    OpStatus × (Fin B → VerifiedTicketSlot) × BatchCallerState B :=
  let initTickets : Fin B → VerifiedTicketSlot := fun w => (words w).ticketSlot
  let afterScratch : BatchCallerState B := { init with scratch := newScratch }
  let dst := rs1bCheckDecodeLoop words (List.finRange B)
  if dst != OpStatus.ok then
    (dst, initTickets, afterScratch)
  else
    let vst := rs1bPreValidateLoop layout afterScratch exactBytes profileTag words (List.finRange B)
    if vst != OpStatus.ok then
      (vst, initTickets, afterScratch)
    else
      rs1bCommitSoftLoop layout exactBytes profileTag words (List.finRange B) initTickets afterScratch

/-! ### 13. Combinatorial, OSD Basis, Acyclic/Circular Trellis DP & Systematic Kernel Primitives -/

/-- Binomial coefficient `\binom{n}{k}` in zero-Mathlib Lean 4 core. -/
def natChoose : Nat → Nat → Nat
  | _, 0 => 1
  | 0, _ + 1 => 0
  | n + 1, k + 1 => natChoose n k + natChoose n (k + 1)

/-- Sum of `Int`-valued weights over `Fin n`. -/
def sumFinInt {n : Nat} (f : Fin n → Int) : Int :=
  (List.finRange n).foldl (fun acc i => acc + f i) 0

/-- Matrix transpose over `GF(2)`. -/
def binMatTranspose {r c : Nat} (M : BinMat r c) : BinMat c r :=
  fun i j => M j i

/-- `GF(2)` linear independence of `m` selected columns of `M : BinMat r c`. -/
def binColsIndep {r c m : Nat} (M : BinMat r c) (cols : Fin m → Fin c) : Prop :=
  ∀ coeff : Fin m → Bool,
    (∀ i : Fin r, binDot (fun j => M i (cols j)) coeff = false) →
    ∀ j : Fin m, coeff j = false

/-- Pointwise `GF(2)` XOR sum of an arbitrary finite list of rows of `H : BinMat m n`
    (`src/ldpc/engine.cpp:483-634`). -/
def binRowListXor {m n : Nat} (H : BinMat m n) (rows : List (Fin m)) : Fin n → Bool :=
  fun j => rows.foldl (fun acc r => xor acc (H r j)) false

/-- Deterministic binary-input trellis terminal state after driving `bits` from `s0`. -/
def trellisEndState {S : Nat} (nextSt : Fin S → Bool → Fin S) (s0 : Fin S) : List Bool → Fin S
  | [] => s0
  | b :: bs => trellisEndState nextSt (nextSt s0 b) bs

/-- Cumulative branch cost along a binary-input trellis starting at time `t` and state `s0`. -/
def trellisPathCost {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) : Nat → Fin S → List Bool → Int
  | _, _, [] => 0
  | t, s0, b :: bs =>
      branchCost t s0 b + trellisPathCost nextSt branchCost (t + 1) (nextSt s0 b) bs

/-- Deterministic minimum-cost selector preserving the left argument on ties (`ca <= cb`). -/
def optMinOriginPath {Orig : Type}
    (a b : Option (Int × Orig × List Bool)) : Option (Int × Orig × List Bool) :=
  match a, b with
  | none, y => y
  | x, none => x
  | some (ca, oa, pa), some (cb, ob, pb) =>
      if ca ≤ cb then some (ca, oa, pa) else some (cb, ob, pb)

/-- One forward Add-Compare-Select (ACS) step tracking `(cost, originState, survivorBits)`. -/
def trellisAcsStep {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (t : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool)) :
    Fin S → Option (Int × Fin S × List Bool) :=
  fun dst =>
    (List.finRange S).foldl
      (fun best src =>
        let tryBit (b : Bool) : Option (Int × Fin S × List Bool) :=
          if nextSt src b == dst then
            match dp src with
            | none => none
            | some (cPrev, orig, pPrev) =>
                some (cPrev + branchCost t src b, orig, pPrev ++ [b])
          else
            none
        optMinOriginPath (optMinOriginPath best (tryBit false)) (tryBit true))
      none

/-- Multi-step forward ACS recurrence across `steps` trellis sections starting at time `t`. -/
def trellisAcsRun {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    Nat → Nat → (Fin S → Option (Int × Fin S × List Bool)) →
      (Fin S → Option (Int × Fin S × List Bool))
  | _, 0, dp => dp
  | t, steps + 1, dp =>
      trellisAcsRun nextSt branchCost (t + 1) steps (trellisAcsStep nextSt branchCost t dp)

/-- Last-deviation subspace representation `(baseBits, freePrefixLen)`:
    all length-`T` bitstrings agreeing with `baseBits` on indices `i >= freePrefixLen`. -/
def inLastDevSubspace (baseBits : List Bool) (freePrefixLen : Nat) (cand : List Bool) : Prop :=
  cand.length = baseBits.length ∧
  ∀ i : Nat, freePrefixLen ≤ i → i < baseBits.length → cand.getD i false = baseBits.getD i false

/-- Flip bit `idx` of a `List Bool`, leaving all other positions unchanged. -/
def flipBoolListAt (bs : List Bool) (idx : Nat) : List Bool :=
  (List.range bs.length).map (fun i => if i == idx then !(bs.getD i false) else bs.getD i false)

/-- Child subspaces generated by splitting `(baseBits, freePrefixLen)` at every possible last
    deviation `d < freePrefixLen` (`Section 3.4` & `Theorem 50`). -/
def lastDevChildren (baseBits : List Bool) (freePrefixLen : Nat) : List (List Bool × Nat) :=
  (List.range freePrefixLen).map (fun d => (flipBoolListAt baseBits d, d))

/-- Insert `item` into `xs` before the first element `x` with `cost item < cost x`
    (abstracting bounded nondecreasing `cost` priority-queue ordering; production C++ refines
    equal-cost ties deterministically by `(descending split_t, ascending alt_pred, ascending parent_ord)`
    at `src/viterbi/engine.cpp:864-904`, `B2-40`). -/
def listFrontierInsertAux {α : Type} (cost : α → Int) (item : α) : List α → List α
  | [] => [item]
  | x :: xs =>
      if cost item < cost x then
        item :: x :: xs
      else
        x :: listFrontierInsertAux cost item xs

/-- Bounded-capacity sorted frontier insertion (`src/viterbi/engine.cpp:frontier_insert`):
    inserts `item` in nondecreasing `cost` order and retains at most `cap` cheapest entries. -/
def listFrontierInsert {α : Type} (cost : α → Int) (cap : Nat) (item : α)
    (frontier : List α) : List α :=
  (listFrontierInsertAux cost item frontier).take cap

/-- Fold `listFrontierInsert` across a batch of candidate frontier entries. -/
def listFrontierInsertMany {α : Type} (cost : α → Int) (cap : Nat)
    (frontier : List α) (items : List α) : List α :=
  items.foldl (fun acc it => listFrontierInsert cost cap it acc) frontier

/-- One pop-and-split iteration of serial list-Viterbi (`src/viterbi/engine.cpp:946-1015`):
    pops the minimum-cost head `cur` of `frontier`, appends `cur` to `popped`, and inserts
    all deviation children `expand cur` into the bounded sorted frontier. -/
def listFrontierPopStep {α : Type} (cost : α → Int) (cap : Nat)
    (expand : α → List α) (popped frontier : List α) : List α × List α :=
  match frontier with
  | [] => (popped, [])
  | cur :: rest =>
      (popped ++ [cur], listFrontierInsertMany cost cap rest (expand cur))

/-- Sorted/capacity invariant maintained across serial list-Viterbi frontier steps (`Theorem 50`). -/
def ListFrontierInv {α : Type} (cost : α → Int) (cap : Nat)
    (popped frontier : List α) : Prop :=
  frontier.length ≤ cap ∧
  popped.Pairwise (fun p1 p2 => cost p1 ≤ cost p2) ∧
  frontier.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) ∧
  (∀ p ∈ popped, ∀ node ∈ frontier, cost p ≤ cost node)

/-- Tie-aware minimum-cost selector (`P2-02`, `src/viterbi/kernels_common.hpp:302`):
    tracks `(cost, originState, survivorBits, hasTie)`. Keeps the left survivor on `ca <= cb`,
    propagates any upstream `hasTie` along a strictly winning branch, and raises `hasTie = true`
    whenever two competing candidates have equal metric `ca = cb`. -/
def optMinOriginPathTie {Orig : Type}
    (a b : Option (Int × Orig × List Bool × Bool)) :
    Option (Int × Orig × List Bool × Bool) :=
  match a, b with
  | none, y => y
  | x, none => x
  | some (ca, oa, pa, ta), some (cb, ob, pb, tb) =>
      if ca < cb then
        some (ca, oa, pa, ta)
      else if cb < ca then
        some (cb, ob, pb, tb)
      else
        some (ca, oa, pa, true)

/-- Forget the `hasTie` flag of a tie-aware ACS entry, projecting onto `(cost, orig, path)`. -/
def dropAcsTie {Orig : Type} :
    Option (Int × Orig × List Bool × Bool) → Option (Int × Orig × List Bool)
  | none => none
  | some (c, o, p, _) => some (c, o, p)

/-- One forward tie-aware ACS step tracking `(cost, originState, survivorBits, hasTie)`. -/
def trellisAcsStepTie {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (t : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Bool)) :
    Fin S → Option (Int × Fin S × List Bool × Bool) :=
  fun dst =>
    (List.finRange S).foldl
      (fun best src =>
        let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Bool) :=
          if nextSt src b == dst then
            match dp src with
            | none => none
            | some (cPrev, orig, pPrev, tiePrev) =>
                some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
          else
            none
        optMinOriginPathTie (optMinOriginPathTie best (tryBit false)) (tryBit true))
      none

/-- Multi-step tie-aware forward ACS recurrence across `steps` sections starting at time `t`. -/
def trellisAcsRunTie {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    Nat → Nat → (Fin S → Option (Int × Fin S × List Bool × Bool)) →
      (Fin S → Option (Int × Fin S × List Bool × Bool))
  | _, 0, dp => dp
  | t, steps + 1, dp =>
      trellisAcsRunTie nextSt branchCost (t + 1) steps (trellisAcsStepTie nextSt branchCost t dp)

/-- Single-source tie-aware `T`-step forward ACS table initialized solely at `sStart` with cost `0`
    (`src/viterbi/engine.cpp:2297-2300, 2332-2335`). -/
def trellisSingleSourceRunTie {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) (sStart : Fin S) :
    Fin S → Option (Int × Fin S × List Bool × Bool) :=
  trellisAcsRunTie nextSt branchCost 0 T
    (fun s => if s == sStart then some (0, s, [], false) else none)

/-- Unconstrained Pass-0 tie-aware `T`-step forward ACS table initialized at `0` on all states
    (`src/viterbi/kernels_common.hpp:216-260`). -/
def wavaPass0UnconstrainedTie {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) :
    Fin S → Option (Int × Fin S × List Bool × Bool) :=
  trellisAcsRunTie nextSt branchCost 0 T (fun s => some (0, s, [], false))

/-- Production circular WAVA pass count (`iterations_done = 4u` in `src/viterbi/engine.cpp:2121`,
    `pass < 4u` in `src/viterbi/kernels_common.hpp:220, 406` and `src/viterbi/engine.cpp:2161`). -/
def kWavaMaxPasses : Nat := 4

/-- One `T`-step circular WAVA pass starting from potential vector `pot : Fin S -> Int` with fresh
    per-pass origin tracking (`cur[s] = s` in `scalar_wava_closed_origins`,
    `src/viterbi/kernels_common.hpp:220-254, 406-430`). -/
def wavaPassRunTie {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) (pot : Fin S → Int) :
    Fin S → Option (Int × Fin S × List Bool × Bool) :=
  trellisAcsRunTie nextSt branchCost 0 T (fun s => some (pot s, s, [], false))

/-- Extract the terminal per-state metric vector `cur[s]` at the end of a `T`-step WAVA pass
    to carry forward into the next unwrapped pass (`src/viterbi/kernels_common.hpp:250-261`). -/
def wavaExtractPot {S : Nat} (prevPot : Fin S → Int)
    (dpPass : Fin S → Option (Int × Fin S × List Bool × Bool)) : Fin S → Int :=
  fun s =>
    match dpPass s with
    | some (c, _, _, _) => c
    | none => prevPot s

/-- Per-pass closed-origin flag (`closed_flags[pass * S + s]` in `scalar_wava_closed_origins`,
    `src/viterbi/kernels_common.hpp:428` and `src/viterbi/engine.cpp:2163-2177`). -/
def wavaStateClosed {S : Nat}
    (dpPass : Fin S → Option (Int × Fin S × List Bool × Bool)) (s : Fin S) : Bool :=
  match dpPass s with
  | some (_, orig, _, _) => orig == s
  | none => false

/-- Unconditional `numPasses`-pass unwrapped circular WAVA runner without early exit
    (`src/viterbi/kernels_common.hpp:202-269, 397-431` and `src/viterbi/engine.cpp:2121-2255`),
    returning `(passesExecuted, totalStepsExecuted, passTables, finalPot)`. -/
def wavaUnwrappedPasses {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) :
    Nat → (Fin S → Int) →
      Nat × Nat × List (Fin S → Option (Int × Fin S × List Bool × Bool)) × (Fin S → Int)
  | 0, pot => (0, 0, [], pot)
  | rem + 1, pot =>
      let dpPass := wavaPassRunTie nextSt branchCost T pot
      let nextPot := wavaExtractPot pot dpPass
      let (pRest, sRest, tablesRest, finalPot) :=
        wavaUnwrappedPasses nextSt branchCost T rem nextPot
      (1 + pRest, T + sRest, dpPass :: tablesRest, finalPot)

/-- 4-pass (`kWavaMaxPasses = 4`, `4 * T` sections) unwrapped circular WAVA logical reference
    (`src/viterbi/engine.cpp:2121, 2134-2165`; AVX-512 adds a 2-pass normalized-potential
    fixed-point early-exit shortcut modeled by `wavaRun2PassShortcut` below, `B2-41`). -/
def wavaRun4Passes {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) (initPot : Fin S → Int) :
    Nat × Nat × List (Fin S → Option (Int × Fin S × List Bool × Bool)) × (Fin S → Int) :=
  wavaUnwrappedPasses nextSt branchCost T kWavaMaxPasses initPot

/-- AVX-512 2-pass fixed-point early-exit WAVA runner (`src/viterbi/avx512_common.hpp:1033-1047`,
    `B2-41`): exits after `2` passes (`2 * T` steps) when Pass 2's extracted potential differs from
    Pass 1's by a uniform scalar shift across all reachable states, and otherwise runs all `4`
    passes (`4 * T` steps). -/
def wavaRun2PassShortcut {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) (initPot : Fin S → Int) :
    Nat × Nat × (Fin S → Option (Int × Fin S × List Bool × Bool)) :=
  let dp1 := wavaPassRunTie nextSt branchCost T initPot
  let pot1 := wavaExtractPot initPot dp1
  let dp2 := wavaPassRunTie nextSt branchCost T pot1
  let pot2 := wavaExtractPot pot1 dp2
  let converged : Bool :=
    match List.finRange S with
    | [] => true
    | s0 :: rest =>
        let mu := pot2 s0 - pot1 s0
        (List.finRange S).all (fun s => (dp2 s).isSome) &&
        rest.all (fun s => decide (pot2 s == pot1 s + mu))
  if converged then
    (2, 2 * T, dp2)
  else
    let dp3 := wavaPassRunTie nextSt branchCost T pot2
    let pot3 := wavaExtractPot pot2 dp3
    let dp4 := wavaPassRunTie nextSt branchCost T pot3
    (4, 4 * T, dp4)

/-- Shift-register trellis transition on `Fin (2 ^ m)` (`m = K - 1`, `S = 2 ^ m` states),
    matching `convNextState (m + 1)` (`src/viterbi/kernels_common.hpp:138-139`). -/
def convNextFin (m : Nat) (st : Fin (2 ^ m)) (b : Bool) : Fin (2 ^ m) :=
  ⟨(2 * st.val + (if b then 1 else 0)) % (2 ^ m), Nat.mod_lt _ (Nat.two_pow_pos m)⟩

/-- Chronological input bit entering shift-register state `s` (`s & 1u`, `src/viterbi/engine.cpp:794`). -/
def convStateBit {S : Nat} (s : Fin S) : Bool :=
  s.val % 2 == 1

/-- Shift-register predecessor state `trellis_pred_state(0u, 2^m, s, winBit)`
    (`src/viterbi/engine.cpp:779-780`, `src/viterbi/kernels_common.hpp:138-139`):
    `p0 = s >> 1` when `winBit = false`, `p1 = (s >> 1) + 2^(m - 1)` when `winBit = true` (`1 <= m`). -/
def convPredFin (m : Nat) (s : Fin (2 ^ m)) (winBit : Bool) : Fin (2 ^ m) :=
  if hPos : 1 ≤ m then
    let half := 2 ^ (m - 1)
    have hPow : 2 ^ m = 2 * half := by
      have hm : m = (m - 1) + 1 := (Nat.sub_add_cancel hPos).symm
      rw [hm, Nat.pow_succ]
      omega
    have hDivLt : s.val / 2 < half := by
      have hs : s.val < 2 * half := hPow ▸ s.isLt
      omega
    if winBit then
      ⟨s.val / 2 + half, by omega⟩
    else
      ⟨s.val / 2, by omega⟩
  else
    s

/-- One forward section of native 2-bit winner/tie ACS (`scalar_conv_acs_forward`,
    `src/viterbi/kernels_common.hpp:137-162`): evaluates incoming predecessors `p0 = s >> 1`
    and `p1 = (s >> 1) + 2^(m - 1)` for bit `b = s & 1`, storing only the per-state accumulated
    metric (`none` = `kInfMetric`) and 2-bit decision `(winBit, edgeTieBit)`
    (`bit 0`: `c0 > c1`; `bit 1`: `c0 == c1` when both predecessors are finite). -/
def convNativeAcsStepWin (m : Nat)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (t : Nat)
    (curMetric : Fin (2 ^ m) → Option Int) :
    (Fin (2 ^ m) → Option Int) × (Fin (2 ^ m) → Bool × Bool) :=
  let stepState (s : Fin (2 ^ m)) : Option Int × (Bool × Bool) :=
    let b := convStateBit s
    let p0 := convPredFin m s false
    let p1 := convPredFin m s true
    let c0? : Option Int :=
      match curMetric p0 with
      | none => none
      | some u0 => some (u0 + branchCost t p0 b)
    let c1? : Option Int :=
      match curMetric p1 with
      | none => none
      | some u1 => some (u1 + branchCost t p1 b)
    match c0?, c1? with
    | none, none => (none, (false, false))
    | some c0, none => (some c0, (false, false))
    | none, some c1 => (some c1, (true, false))
    | some c0, some c1 =>
        if c1 < c0 then
          (some c1, (true, false))
        else if c0 < c1 then
          (some c0, (false, false))
        else
          (some c0, (false, true))
  (fun s => (stepState s).1, fun s => (stepState s).2)

/-- Multi-step native forward ACS run (`t .. t + steps - 1`) recording `(endMetric, winRows)`
    without forward path or tie-flag propagation in the metric array
    (`src/viterbi/kernels_common.hpp:127-199`). -/
def convNativeAcsRunWin (m : Nat)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int) :
    Nat → Nat → (Fin (2 ^ m) → Option Int) →
      (Fin (2 ^ m) → Option Int) × List (Fin (2 ^ m) → Bool × Bool)
  | _, 0, curMetric => (curMetric, [])
  | t, steps + 1, curMetric =>
      let (nxtMetric, wRow) := convNativeAcsStepWin m branchCost t curMetric
      let (endMetric, restRows) := convNativeAcsRunWin m branchCost (t + 1) steps nxtMetric
      (endMetric, wRow :: restRows)

/-- Native single-source `T`-step forward ACS producing `(endMetric, single_win)`
    initialized solely at `sStart` with cost `0` (`src/viterbi/engine.cpp:2316-2318, 2345-2347`). -/
def convNativeForwardWin (m : Nat)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (T : Nat) (sStart : Fin (2 ^ m)) :
    (Fin (2 ^ m) → Option Int) × List (Fin (2 ^ m) → Bool × Bool) :=
  convNativeAcsRunWin m branchCost 0 T (fun s => if s == sStart then some 0 else none)

/-- Backward survivor traceback scanning 2-bit `(winBit, edgeTieBit)` rows from `t = T` down to `1`
    (`src/viterbi/engine.cpp:2323-2332`), reconstructing `(originState, survivorBits, hasTieAlongPath)`
    where `hasTieAlongPath` is `true` iff any visited survivor state had `(wb & 2u) != 0u`. -/
def convNativeTracebackRev (m : Nat) :
    List (Fin (2 ^ m) → Bool × Bool) → Fin (2 ^ m) → List Bool → Bool →
      Fin (2 ^ m) × List Bool × Bool
  | [], curS, accBits, accTie => (curS, accBits, accTie)
  | row :: olderRows, curS, accBits, accTie =>
      let (winBit, edgeTie) := row curS
      let prevS := convPredFin m curS winBit
      convNativeTracebackRev m olderRows prevS (convStateBit curS :: accBits) (accTie || edgeTie)

/-- Full backward survivor traceback over `winRows` from terminal state `dst`
    (`src/viterbi/engine.cpp:2323-2332`). -/
def convNativeTraceback (m : Nat)
    (winRows : List (Fin (2 ^ m) → Bool × Bool)) (dst : Fin (2 ^ m)) :
    Fin (2 ^ m) × List Bool × Bool :=
  convNativeTracebackRev m winRows.reverse dst [] false

/-- Native circular WAVA tie detector (`src/viterbi/engine.cpp:2322-2355`, corresponding to
    `preprune_tie`):
    1. Runs single-source native forward ACS + backward survivor traceback from `topSEnd`,
       flagging a tie iff `closedTop = topDis && tieTb` (`(wb & 2u) != 0u`); when
       `closedTop < topDis`, production clears `circular_ml_certified` without raising
       `preprune_tie` (`src/viterbi/engine.cpp:2320-2322`, modeled separately by
       `wavaPostPassCertified` below);
    2. Otherwise checks every `sOther != topSEnd` with `pass0Norm + pass1End sOther <= topDis`
       via single-source native forward ACS, flagging a tie whenever `closedO <= topDis`. -/
def wavaDetectCircularTie (m : Nat)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (T : Nat) (pass0Norm topDis : Int) (pass1End : Fin (2 ^ m) → Int)
    (topSEnd : Fin (2 ^ m)) : Bool :=
  let (endTop, winTop) := convNativeForwardWin m branchCost T topSEnd
  let (_, _, tieTb) := convNativeTraceback m winTop topSEnd
  let sameStateTie : Bool :=
    match endTop topSEnd with
    | some cTop => decide (cTop = topDis) && tieTb
    | none => false
  if sameStateTie then
    true
  else
    (List.finRange (2 ^ m)).any (fun sOther =>
      if sOther == topSEnd then
        false
      else if decide (pass0Norm + pass1End sOther ≤ topDis) then
        let (endO, _) := convNativeForwardWin m branchCost T sOther
        match endO sOther with
        | some cO => decide (cO = topDis)
        | none => false
      else
        false)

/-- Native post-pass circular ML certification flag (`src/viterbi/engine.cpp:2386-2428`,
    corresponding to `circular_ml_certified`, `B2-05` / `B2-42`): drops certification when either
    `closed_top < top_dis` (`sameStateSubopt`), any eligible `s_other != top_s_end` has
    `closed_o < top_dis` (`otherStateSubopt`), or `wavaDetectCircularTie` raises `preprune_tie`. -/
def wavaPostPassCertified (m : Nat)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (T : Nat) (pass0Norm topDis : Int) (pass1End : Fin (2 ^ m) → Int)
    (topSEnd : Fin (2 ^ m)) (initCertified : Bool) : Bool :=
  let (endTop, _) := convNativeForwardWin m branchCost T topSEnd
  let sameStateSubopt : Bool :=
    match endTop topSEnd with
    | some cTop => decide (cTop < topDis)
    | none => false
  let otherStateSubopt : Bool :=
    (List.finRange (2 ^ m)).any (fun sOther =>
      if sOther == topSEnd then
        false
      else if decide (pass0Norm + pass1End sOther ≤ topDis) then
        let (endO, _) := convNativeForwardWin m branchCost T sOther
        match endO sOther with
        | some cO => decide (cO < topDis)
        | none => false
      else
        false)
  initCertified && !sameStateSubopt && !otherStateSubopt &&
    !wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd

/-- Apply circular WAVA `BOBCAT_V_TIE` (`preprune_tie`) evidence gate to a verification outcome
    (`src/viterbi/engine.cpp:2420, 2431-2440`): raising `prepruneTie = true` sets `hasTie = true`
    (`BOBCAT_V_TIE`) and forces `accepted = false`. -/
def wavaApplyTieGate (prepruneTie : Bool) (vr : VerifyOutcome) : VerifyOutcome :=
  if prepruneTie then
    { vr with accepted := false, hasTie := true }
  else
    vr

/-- Number of systematic pivot disagreements between `u : Fin k → Bool` and the channel hard slice
    on `piv : Fin k → Fin n` (`Theorem 46`). -/
def osdPivotDiffCount {k n : Nat} (llrs : Fin n → Int) (piv : Fin k → Fin n)
    (u : Fin k → Bool) : Nat :=
  ((List.finRange k).filter (fun m => u m != llrHardBit (llrs (piv m)))).length

/-- Sum of the `q + 1` smallest systematic pivot LLR magnitudes (`q + 1 <= k`, `Theorem 46`). -/
def osdStopThreshold {k n : Nat} (llrs : Fin n → Int) (piv : Fin k → Fin n)
    (q : Nat) (hqk : q + 1 ≤ k) : Int :=
  sumFinInt (fun s : Fin (q + 1) =>
    Int.ofNat (llrs (piv ⟨s.val, Nat.lt_of_lt_of_le s.isLt hqk⟩)).natAbs)

/-- The 9 cyclotomic coset leaders modulo 127 generating the 63 roots of `eBCH(128, 64)` (`Theorem 47`). -/
def ebch128CosetLeaders : List Nat := [1, 3, 5, 7, 9, 11, 13, 15, 19]

/-- Size-7 Frobenius cyclotomic coset `{c * 2^t mod 127 : 0 <= t < 7}` (`Theorem 47`). -/
def ebch128Coset (c : Nat) : List Nat :=
  (List.range 7).map (fun t => (c * (1 <<< t)) % 127)

/-- 63-element cyclotomic root set of `kEbch128Gen64` over `GF(2^7)` (`0x89`, `Theorem 47`). -/
def ebch128Cyclotomic63 : List Nat :=
  ebch128CosetLeaders.flatMap ebch128Coset

def bvEval7Aux {w : Nat} (v : BitVec w) (z : BitVec 7) : Nat → BitVec 7
  | 0 => 0#7
  | m + 1 => bvEval7Aux v z m ^^^ (if v.getLsbD m then gf7Pow z m else 0#7)

/-- Polynomial evaluation `\bigoplus_{i=0}^{w-1} v_i * z^i` of `v : BitVec w` at `z : BitVec 7` (`Theorem 47`). -/
def bvEval7 {w : Nat} (v : BitVec w) (z : BitVec 7) : BitVec 7 :=
  bvEval7Aux v z w

/-- `inColSpan cols s`: `s` is a `GF(2)` linear combination of `cols` (`Theorem 49`). -/
def inColSpan (cols : List Nat) (s : Nat) : Prop :=
  ∃ bits : List Bool, bits.length = cols.length ∧ directColsSyndrome cols bits = s

/-- Direct enumeration count of valid reduced-trellis transitions `(s, b)` at section `i`,
    where `s` ranges over the `2^{rank(prefix_i)}` distinct reachable prefix syndromes
    (uniquely parameterized by `gf2BasisOfCols (cols.take i)`) and `b in {false, true}` lands in
    `span(suffix_{i+1})` (`B2-28`). -/
def syndromeCutValidBranchesAt (cols : List Nat) (i : Nat) : Nat :=
  let bp := gf2BasisOfCols (cols.take i)
  let h := cols.getD i 0
  let suff := cols.drop (i + 1)
  ((allBoolLists bp.length).flatMap (fun u =>
    let s := directColsSyndrome bp u
    [false, true].filter (fun b => gf2InSpan suff (if b then Nat.xor s h else s)))).length

/-- Invariant satisfied by `dp` after `steps` forward ACS sections from `initActive` (`Theorem 50`). -/
def AcyclicDpValid {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initActive : Fin S → Option Int)
    (t0 steps : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool)) : Prop :=
  ∀ dst : Fin S,
    (dp dst = none →
      ∀ (s0 : Fin S) (v0 : Int) (bits : List Bool),
        initActive s0 = some v0 → bits.length = steps →
        trellisEndState nextSt s0 bits ≠ dst) ∧
    (∀ (cBest : Int) (orig : Fin S) (pBest : List Bool),
      dp dst = some (cBest, orig, pBest) →
      (∃ v0 : Int,
        initActive orig = some v0 ∧
        pBest.length = steps ∧
        trellisEndState nextSt orig pBest = dst ∧
        cBest = v0 + trellisPathCost nextSt branchCost t0 orig pBest) ∧
      (∀ (s0 : Fin S) (v0 : Int) (bits : List Bool),
        initActive s0 = some v0 → bits.length = steps →
        trellisEndState nextSt s0 bits = dst →
        cBest ≤ v0 + trellisPathCost nextSt branchCost t0 s0 bits))

/-- 2-state FM0 trellis transition on `Fin 2` (`0 -> false`, `1 -> true`, `Theorem 53`). -/
def fm0NextFin (st : Fin 2) (b : Bool) : Fin 2 :=
  let (_, l1) := fm0Step (st.val == 1) b
  if l1 then ⟨1, by decide⟩ else ⟨0, by decide⟩

def fm0BranchCost (llrs : List (Int × Int)) (t : Nat) (st : Fin 2) (b : Bool) : Int :=
  let (la, ld) := llrs.getD t (0, 0)
  let ((a, d), _) := fm0Step (st.val == 1) b
  llrBitDisagree la a + llrBitDisagree ld d

/-- 4-state Miller trellis transition on `Fin 4` (`2 * l + p`, `Theorem 53`). -/
def millerNextFin (st : Fin 4) (b : Bool) : Fin 4 :=
  let l0 := st.val / 2 == 1
  let p0 := st.val % 2 == 1
  let (_, (l1, p1)) := millerStep l0 p0 b
  ⟨(if l1 then 2 else 0) + (if p1 then 1 else 0), by cases l1 <;> cases p1 <;> decide⟩

def millerBranchCost (llrs : List (Int × Int)) (t : Nat) (st : Fin 4) (b : Bool) : Int :=
  let l0 := st.val / 2 == 1
  let p0 := st.val % 2 == 1
  let (la, ld) := llrs.getD t (0, 0)
  let ((a, d), _) := millerStep l0 p0 b
  llrBitDisagree la a + llrBitDisagree ld d

/-- Select the minimum-cost terminal survivor across all `S` states of a forward ACS table (`Theorem 53`). -/
def trellisBestTerminal {S : Nat}
    (dp : Fin S → Option (Int × Fin S × List Bool)) : Option (Int × Fin S × List Bool) :=
  (List.finRange S).foldl (fun best s => optMinOriginPath best (dp s)) none

/-- Wire-permuted systematic parity-check matrix `[H_sys | H_par] * P^{-1}` (`Theorem 54`). -/
def sysPermutedH {k m : Nat} (H_sys : BinMat m k) (H_par : BinMat m m)
    (permInv : Fin (k + m) → Fin (k + m)) : BinMat m (k + m) :=
  fun r j =>
    let p := permInv j
    if h : p.val < k then H_sys r ⟨p.val, h⟩
    else H_par r ⟨p.val - k, by omega⟩

/-- Wire-permuted systematic generator matrix `[I_k | (H_par_inv * H_sys)^T] * P^{-1}` (`Theorem 54`). -/
def sysPermutedG {k m : Nat} (H_sys : BinMat m k) (H_par_inv : BinMat m m)
    (permInv : Fin (k + m) → Fin (k + m)) : BinMat k (k + m) :=
  fun i j =>
    let p := permInv j
    if h : p.val < k then i.val == p.val
    else (binMatMul H_par_inv H_sys) ⟨p.val - k, by omega⟩ i

/-- Pack a 64-bit row MSB-first (`col 0` at bit `63`, `col 63` at bit `0`, `Section 3.6`). -/
def packRow64Msb (row : Fin 64 → Bool) : BitVec 64 :=
  (List.finRange 64).foldl
    (fun acc c => if row c then acc ||| (1#64 <<< (63 - c.val)) else acc)
    0#64

/-- Bipartite Tanner check-to-variable incidence of lifted VARA QC-LDPC (`24*Z` checks, `32*Z`
    variables: `0..8*Z-1` systematic blocks `0..7`, `8*Z..32*Z-1` parity blocks `0..23`, `Theorem 58`). -/
def varaCheckIncidence (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (r : Fin 24) (t : Fin Z) (v : Fin (32 * Z)) : Bool :=
  let blk := v.val / Z
  let off := v.val % Z
  if blk < 8 then
    let (d0, d1, d2) := varaSysOffsets (r.val / 8)
    let (s0, s1, s2) := shifts r
    ((blk == (r.val + d0) % 8) && (off == (t.val + s0) % Z)) ||
    ((blk == (r.val + d1) % 8) && (off == (t.val + s1) % Z)) ||
    ((blk == (r.val + d2) % 8) && (off == (t.val + s2) % Z))
  else
    let pBlk := blk - 8
    ((pBlk == r.val) && (off == t.val)) ||
    (decide (0 < r.val) && (pBlk + 1 == r.val) && (off == t.val))

/-- Systematic unit message with a single `true` bit at block `b`, circulant index `idx` (`Theorem 58`). -/
def varaSysUnit (b : Fin 8) (idx : Nat) : Fin 8 → Nat → Bool :=
  fun b' idx' => (b' == b) && (idx' == idx)

/-- Hamming weight of a single `Z`-bit circulant block `0..Z-1` (`Theorem 58`). -/
def varaBlockWeight (Z : Nat) (f : Nat → Bool) : Nat :=
  ((List.range Z).filter f).length

/-- Total systematic Hamming weight across all 8 circulant blocks `0..Z-1` (`Theorem 58`). -/
def varaSysWeight (Z : Nat) (u : Fin 8 → Nat → Bool) : Nat :=
  (List.finRange 8).foldl (fun acc b => acc + varaBlockWeight Z (u b)) 0

/-- Fresh placement-initialized HARQ combining state (`Section 3.7` bullet 1 & `Theorem 60`). -/
def harqZeroState (motherLen session sequence k rate looksBudget : Nat) :
    HarqCombineState motherLen :=
  { session := session,
    sequence := sequence,
    k := k,
    rate := rate,
    looksBudget := looksBudget,
    lastRound := none,
    seenMask := 0,
    sumQ8 := fun _ => 0,
    visits := fun _ => 0,
    totalAbsQ8 := 0,
    normOffsetQ16 := 0 }

/-- Reachable HARQ combining state along a trace of accepted `harqCombineStep` rounds
    with `motherLen = 4 * k` and supported `varaValidK k` (`Theorem 60`, `B2-26`). -/
inductive HarqReachable {motherLen : Nat} (session sequence k rate looksBudget : Nat) :
    HarqCombineState motherLen → List (Fin motherLen × Int) → List Int → Prop where
  | init :
      motherLen = 4 * k →
      varaValidK k = true →
      rate ≤ 4 →
      ((if k == 128 then 8 else 4) * (5 - rate)) ≤ looksBudget →
      HarqReachable session sequence k rate looksBudget
        (harqZeroState motherLen session sequence k rate looksBudget) [] []
  | step {st st' : HarqCombineState motherLen}
      {allObs : List (Fin motherLen × Int)} {allNorms : List Int}
      (inp : HarqRoundInput motherLen) :
      HarqReachable session sequence k rate looksBudget st allObs allNorms →
      harqCombineStep st inp = (HarqStatus.ok, st') →
      HarqReachable session sequence k rate looksBudget st'
        (allObs ++ inp.obs) (allNorms ++ [inp.roundNormQ16])

/-! ### 14. RS Wire-Byte OSD Capped Q16 DP & WAVA Second-Path Gap Primitives (`Theorems 65..66`) -/

def optNatMin : Option Nat → Option Nat → Option Nat
  | none, y => y
  | x, none => x
  | some a, some b => some (min a b)

def osdByteBitIdx {nBytes : Nat} (b : Fin nBytes) (r : Fin 8) : Fin (8 * nBytes) :=
  ⟨8 * b.val + r.val, by have hb := b.isLt; have hr := r.isLt; omega⟩

def osdColByteIdx {nBytes : Nat} (col : Fin (8 * nBytes)) : Fin nBytes :=
  ⟨col.val >>> 3, by
    have hc := col.isLt
    have hShr : col.val >>> 3 = col.val / 8 := Nat.shiftRight_eq_div_pow col.val 3
    omega⟩

def osdColBitInByte {nBytes : Nat} (col : Fin (8 * nBytes)) : Fin 8 :=
  ⟨col.val % 8, Nat.mod_lt col.val (by decide)⟩

def osdIsPivotCol {k n : Nat} (piv : Fin k → Fin n) (col : Fin n) : Bool :=
  (List.finRange k).any (fun m => piv m == col)

def osdPivotDisagree {k n : Nat} (llrs : Fin n → Int) (piv : Fin k → Fin n)
    (w : Fin n → Bool) : Int :=
  ((List.finRange n).filter (fun col => osdIsPivotCol piv col)).foldl
    (fun acc col => acc + llrBitDisagree (llrs col) (w col)) 0

def osdNonPivotDisagree {k n : Nat} (llrs : Fin n → Int) (piv : Fin k → Fin n)
    (w : Fin n → Bool) : Int :=
  ((List.finRange n).filter (fun col => !osdIsPivotCol piv col)).foldl
    (fun acc col => acc + llrBitDisagree (llrs col) (w col)) 0

def osdByteDiffers {nBytes : Nat} (u v : Fin (8 * nBytes) → Bool) (b : Fin nBytes) : Bool :=
  (List.finRange 8).any (fun r => u (osdByteBitIdx b r) != v (osdByteBitIdx b r))

def osdByteHammingDist {nBytes : Nat} (u v : Fin (8 * nBytes) → Bool) : Nat :=
  ((List.finRange nBytes).filter (fun b => osdByteDiffers u v b)).length

def osdByteDirty {nBytes : Nat} (llrs : Fin (8 * nBytes) → Int)
    (cStar : Fin (8 * nBytes) → Bool) (b : Fin nBytes) : Bool :=
  osdByteDiffers cStar (fun col => llrHardBit (llrs col)) b

def osdDirtyByteCount {nBytes : Nat} (llrs : Fin (8 * nBytes) → Int)
    (cStar : Fin (8 * nBytes) → Bool) : Nat :=
  ((List.finRange nBytes).filter (fun b => osdByteDirty llrs cStar b)).length

def osdDirtyBitCount {n : Nat} (llrs : Fin n → Int) (cStar : Fin n → Bool) : Nat :=
  ((List.finRange n).filter (fun col => cStar col != llrHardBit (llrs col))).length

def osdByteMinNonPiv {k nBytes : Nat} (llrs : Fin (8 * nBytes) → Int)
    (piv : Fin k → Fin (8 * nBytes)) (b : Fin nBytes) : Option Nat :=
  (List.finRange 8).foldl
    (fun acc r =>
      let col := osdByteBitIdx b r
      if osdIsPivotCol piv col then acc
      else optNatMin acc (some (llrs col).natAbs))
    none

def osdInsertNat (x : Nat) : List Nat → List Nat
  | [] => [x]
  | y :: ys => if x ≤ y then x :: y :: ys else y :: osdInsertNat x ys

def osdSortNat : List Nat → List Nat
  | [] => []
  | x :: xs => osdInsertNat x (osdSortNat xs)

def osdCleanByteMinima {k nBytes : Nat} (llrs : Fin (8 * nBytes) → Int)
    (piv : Fin k → Fin (8 * nBytes)) (cStar : Fin (8 * nBytes) → Bool) : List Nat :=
  osdSortNat
    ((List.finRange nBytes).filterMap (fun b =>
      if osdByteDirty llrs cStar b then none
      else osdByteMinNonPiv llrs piv b))

def osdCleanNonPivBitMinima {k n : Nat} (llrs : Fin n → Int)
    (piv : Fin k → Fin n) (cStar : Fin n → Bool) : List Nat :=
  osdSortNat
    ((List.finRange n).filterMap (fun col =>
      if (cStar col != llrHardBit (llrs col)) || osdIsPivotCol piv col then none
      else some (llrs col).natAbs))

def osdPrefixSumNat (xs : List Nat) (req : Nat) : Nat :=
  (xs.take req).foldl (· + ·) 0

def q16RatStepEncloses (s : Q16RatScale) (factorDen factorNum : Nat) (stepQ16 : Int) : Prop :=
  0 < factorDen ∧
  ∀ q : Int,
    (s.num q * factorNum) * s.den (q + stepQ16) ≤
      s.num (q + stepQ16) * (s.den q * factorDen)

def osdMassDpInit (w : Nat) : Nat :=
  if w == 0 then 1 else 0

def osdMassDpStep (cap stepDen a : Nat) (mass : Nat → Nat) (w : Nat) : Nat :=
  if w == 0 then
    mass 0 * stepDen
  else if w < cap then
    mass w * stepDen + mass (w - 1) * a
  else if w == cap then
    (mass cap * stepDen + mass cap * a) + mass (cap - 1) * a
  else
    0

def osdMassDpRun (cap stepDen : Nat) : List Nat → (Nat → Nat) → (Nat → Nat)
  | [], mass => mass
  | a :: rest, mass => osdMassDpRun cap stepDen rest (osdMassDpStep cap stepDen a mass)

def osdLogDpInit (w : Nat) : Option Int :=
  if w == 0 then some 0 else none

def osdLogDpStepHiWith (ceilTable : Nat → Nat) (cap : Nat) (stepQ16 : Int)
    (dp : Nat → Option Int) (w : Nat) : Option Int :=
  if w == 0 then
    dp 0
  else if w < cap then
    logaddHiWith ceilTable (dp w) (Option.map (· + stepQ16) (dp (w - 1)))
  else if w == cap then
    logaddHiWith ceilTable
      (logaddHiWith ceilTable (dp cap) (Option.map (· + stepQ16) (dp cap)))
      (Option.map (· + stepQ16) (dp (cap - 1)))
  else
    none

def osdLogDpRunHiWith (ceilTable : Nat → Nat) (cap : Nat) :
    List Int → (Nat → Option Int) → (Nat → Option Int)
  | [], dp => dp
  | stepQ16 :: rest, dp =>
      osdLogDpRunHiWith ceilTable cap rest (osdLogDpStepHiWith ceilTable cap stepQ16 dp)

def osdByteTailShellIndices (q cap : Nat) : List Nat :=
  (List.range (cap + 1 - (q + 1))).map (fun off => q + 1 + off)

def osdByteTailFoldHiWith (ceilTable : Nat → Nat) (q cap dRem nAvail : Nat)
    (extraStepQ16 : Nat → Int) (dp : Nat → Option Int) : Option Int :=
  lseFoldHiWith ceilTable
    ((osdByteTailShellIndices q cap).map (fun w =>
      let req := dRem - w
      if w < cap && decide (nAvail < req) then
        none
      else
        Option.map (· + extraStepQ16 req) (dp w)))

def osdClampToStockHi (candHi stockHi : Option Int) : Option Int :=
  match candHi, stockHi with
  | none, _ => none
  | x, none => x
  | some u, some st => some (min u st)

def osdClampToStockFallbackHi (candHi : Option Int) (stockHi : Int) : Int :=
  match candHi with
  | none => stockHi
  | some u => min u stockHi

def optMinOriginPathGap {Orig : Type}
    (a b : Option (Int × Orig × List Bool × Option Nat)) :
    Option (Int × Orig × List Bool × Option Nat) :=
  match a, b with
  | none, y => y
  | x, none => x
  | some (ca, oa, pa, ga), some (cb, ob, pb, gb) =>
      if ca ≤ cb then
        some (ca, oa, pa, optNatMin ga (some (cb - ca).toNat))
      else
        some (cb, ob, pb, optNatMin gb (some (ca - cb).toNat))

def gapEntryToTie {Orig : Type} :
    Option (Int × Orig × List Bool × Option Nat) → Option (Int × Orig × List Bool × Bool)
  | none => none
  | some (c, o, p, gOpt) => some (c, o, p, gOpt == some 0)

def dropAcsGap {Orig : Type} :
    Option (Int × Orig × List Bool × Option Nat) → Option (Int × Orig × List Bool)
  | none => none
  | some (c, o, p, _) => some (c, o, p)

def trellisAcsStepGap {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (t : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Option Nat)) :
    Fin S → Option (Int × Fin S × List Bool × Option Nat) :=
  fun dst =>
    (List.finRange S).foldl
      (fun best src =>
        let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Option Nat) :=
          if nextSt src b == dst then
            match dp src with
            | none => none
            | some (cPrev, orig, pPrev, gapPrev) =>
                some (cPrev + branchCost t src b, orig, pPrev ++ [b], gapPrev)
          else
            none
        optMinOriginPathGap (optMinOriginPathGap best (tryBit false)) (tryBit true))
      none

def trellisAcsRunGap {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    Nat → Nat → (Fin S → Option (Int × Fin S × List Bool × Option Nat)) →
      (Fin S → Option (Int × Fin S × List Bool × Option Nat))
  | _, 0, dp => dp
  | t, steps + 1, dp =>
      trellisAcsRunGap nextSt branchCost (t + 1) steps (trellisAcsStepGap nextSt branchCost t dp)

def wavaPassRunGap {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) (pot : Fin S → Int) :
    Fin S → Option (Int × Fin S × List Bool × Option Nat) :=
  trellisAcsRunGap nextSt branchCost 0 T (fun s => some (pot s, s, [], none))

def trellisSingleSourceRunGap {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat) (sStart : Fin S) :
    Fin S → Option (Int × Fin S × List Bool × Option Nat) :=
  trellisAcsRunGap nextSt branchCost 0 T
    (fun s => if s == sStart then some (0, s, [], none) else none)

def wavaDiagLbMax : Option Int → Option Int → Option Int
  | none, _ => none
  | _, none => none
  | some a, some b => some (max a b)

def wavaDiagLbExceeds (cStar : Int) : Option Int → Bool
  | none => true
  | some lb => decide (cStar < lb)

def wavaDiagLbAtLeast (cStar : Int) : Option Int → Bool
  | none => true
  | some lb => decide (cStar ≤ lb)

def wavaStateDiagLbGap {S : Nat} (pot : Fin S → Int)
    (dp : Fin S → Option (Int × Fin S × List Bool × Option Nat))
    (u : Fin S) : Option Int :=
  match dp u with
  | none => none
  | some (cBest, orig, _, gapOpt) =>
      if orig == u then
        some (cBest - pot u)
      else
        match gapOpt with
        | some g => some (cBest - pot u + Int.ofNat g)
        | none => none

def wavaMultiPassDiagLbGap {S : Nat} (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) (T : Nat)
    (pot0 : Fin S → Int) (morePots : List (Fin S → Int)) (u : Fin S) : Option Int :=
  morePots.foldl
    (fun acc pot =>
      wavaDiagLbMax acc (wavaStateDiagLbGap pot (wavaPassRunGap nextSt branchCost T pot) u))
    (wavaStateDiagLbGap pot0 (wavaPassRunGap nextSt branchCost T pot0) u)

def wavaSameStateUniqueGap {S : Nat}
    (dpStar : Fin S → Option (Int × Fin S × List Bool × Option Nat))
    (potStar : Fin S → Int) (sStar : Fin S) (pStar : List Bool) (cStar : Int) : Bool :=
  match dpStar sStar with
  | some (cBest, orig, pBest, some g) =>
      (orig == sStar) && (pBest == pStar) &&
        decide (cBest - potStar sStar = cStar) && decide (0 < g)
  | _ => false

def wavaGapCertifiesUniqueCircularMl {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (potStar : Fin S → Int)
    (pot0 : Fin S → Int) (morePots : List (Fin S → Int))
    (sStar : Fin S) (pStar : List Bool) (cStar : Int) : Bool :=
  let dpStar := wavaPassRunGap nextSt branchCost T potStar
  let lbEnv := wavaMultiPassDiagLbGap nextSt branchCost T pot0 morePots
  wavaSameStateUniqueGap dpStar potStar sStar pStar cStar &&
    (List.finRange S).all (fun u =>
      if u == sStar then true else wavaDiagLbExceeds cStar (lbEnv u))


/-! ### 15. `BOBCAT_2.0` Turbo Product Code (`eBCH` Chase-Pyndiah) & QR Model 2 Multi-Block Primitives (`Theorems 67..71`) -/

/-- Degree-14 binary BCH generator `g(x) = 0x4377` of `eBCH(128, 113, 6)` over `GF(2^7)` (`0x89`). -/
def kEbch128T2Gen15 : BitVec 15 := 0x4377#15

/-- Degree-16 binary BCH generator `g(x) = 0x16F63` of `eBCH(256, 239, 6)` over `GF(2^8)` (`0x11D`). -/
def kEbch256T2Gen17 : BitVec 17 := 0x16F63#17

def bvEval8Aux (m16 : BitVec 16) {w : Nat} (v : BitVec w) (z : BitVec 8) : Nat → BitVec 8
  | 0 => 0#8
  | m + 1 => bvEval8Aux m16 v z m ^^^ (if v.getLsbD m then gf8Pow m16 z m else 0#8)

/-- Polynomial evaluation `\bigoplus_{i=0}^{w-1} v_i * z^i` of `v : BitVec w` at `z : BitVec 8`
    over `GF(2^8)` modulus `m16` (`Theorem 67`). -/
def bvEval8 (m16 : BitVec 16) {w : Nat} (v : BitVec w) (z : BitVec 8) : BitVec 8 :=
  bvEval8Aux m16 v z w

/-- Multiplicative inverse `x^126` in `GF(2^7)` modulo `0x89` (`0 |-> 0`). -/
def gf7Inv (x : BitVec 7) : BitVec 7 :=
  if x == 0#7 then 0#7 else gf7Pow x 126

/-- Absolute field trace `\bigoplus_{k=0}^{6} x^{2^k}` in `GF(2^7)` (`0x89`). -/
def gf7TraceElem (x : BitVec 7) : BitVec 7 :=
  (List.range 7).foldl (fun acc k => acc ^^^ gf7Pow x (1 <<< k)) 0#7

def gf7Trace (x : BitVec 7) : Bool :=
  gf7TraceElem x != 0#7

/-- Boolean absolute field trace `\bigoplus_{k=0}^{7} x^{2^k} != 0` in `GF(2^8)` (`0x11D`). -/
def gf8Trace11D (x : BitVec 8) : Bool :=
  gf8TraceByte 0x11D#16 x != 0#8

/-- Canonical `z_0 = 0` Artin-Schreier basis images solving `z^2 ^ z = (2^k & ~1)` over `GF(2^7)` (`0x89`). -/
def kGf7ArtinBasis : Fin 7 → BitVec 7
  | ⟨0, _⟩ => 0x00#7
  | ⟨1, _⟩ => 0x10#7
  | ⟨2, _⟩ => 0x12#7
  | ⟨3, _⟩ => 0x66#7
  | ⟨4, _⟩ => 0x16#7
  | ⟨5, _⟩ => 0x28#7
  | ⟨6, _⟩ => 0x6e#7
  | ⟨_ + 7, h⟩ => False.elim (by omega)

/-- Canonical `z_0 = 0` Artin-Schreier basis images solving `z^2 ^ z = (2^k & ~0x20)` over `GF(2^8)` (`0x11D`). -/
def kGf8ArtinBasis11D : Fin 8 → BitVec 8
  | ⟨0, _⟩ => 0xd6#8
  | ⟨1, _⟩ => 0xe8#8
  | ⟨2, _⟩ => 0xea#8
  | ⟨3, _⟩ => 0x2c#8
  | ⟨4, _⟩ => 0xee#8
  | ⟨5, _⟩ => 0x00#8
  | ⟨6, _⟩ => 0x24#8
  | ⟨7, _⟩ => 0x50#8
  | ⟨_ + 8, h⟩ => False.elim (by omega)

/-- Canonical `z_0 = 0` Artin-Schreier linear root operator over `GF(2^7)` (`0x89`). -/
def gf7ArtinRootZ0 (c : BitVec 7) : BitVec 7 :=
  (List.finRange 7).foldl
    (fun acc k => if c.getLsbD k.val then acc ^^^ kGf7ArtinBasis k else acc)
    0#7

/-- Combined canonical `z_0 = 0` Artin-Schreier root + trace linear map `c |-> (z, Tr(c))` over `GF(2^7)` (`0x89`). -/
def gf7ArtinTraceMap (c : BitVec 7) : BitVec 7 × Bool :=
  (gf7ArtinRootZ0 c, c.getLsbD 0)

/-- Canonical `z_0 = 0` Artin-Schreier linear root operator over `GF(2^8)` (`0x11D`). -/
def gf8ArtinRootZ0_11D (c : BitVec 8) : BitVec 8 :=
  (List.finRange 8).foldl
    (fun acc k => if c.getLsbD k.val then acc ^^^ kGf8ArtinBasis11D k else acc)
    0#8

/-- Combined canonical `z_0 = 0` Artin-Schreier root + trace linear map `c |-> (z, Tr(c))` over `GF(2^8)` (`0x11D`). -/
def gf8ArtinTraceMap11D (c : BitVec 8) : BitVec 8 × Bool :=
  (gf8ArtinRootZ0_11D c, c.getLsbD 5)

def ebchDisc7 (s1 s3 : BitVec 7) : BitVec 7 :=
  gf7Pow s1 3 ^^^ s3

def ebchNormC7 (s1 s3 : BitVec 7) : BitVec 7 :=
  gf7Mul (ebchDisc7 s1 s3) (gf7Inv (gf7Pow s1 3))

def ebchQuadEval7 (s1 s3 x : BitVec 7) : BitVec 7 :=
  gf7Mul x x ^^^ gf7Mul s1 x ^^^ gf7Mul (ebchDisc7 s1 s3) (gf7Inv s1)

def ebchIsT1Syn7 (pAll : Bool) (s1 s3 : BitVec 7) : Bool :=
  pAll && (s1 != 0#7) && (ebchDisc7 s1 s3 == 0#7)

def ebchIsT2Syn7 (pAll : Bool) (s1 s3 : BitVec 7) : Bool :=
  (!pAll) && (s1 != 0#7) && (ebchDisc7 s1 s3 != 0#7) && !(gf7Trace (ebchNormC7 s1 s3))

def ebchDisc8 (s1 s3 : BitVec 8) : BitVec 8 :=
  gf8Pow 0x11D#16 s1 3 ^^^ s3

def ebchNormC8 (s1 s3 : BitVec 8) : BitVec 8 :=
  gf8Mul 0x11D#16 (ebchDisc8 s1 s3) (gf8Inv 0x11D#16 (gf8Pow 0x11D#16 s1 3))

def ebchQuadEval8 (s1 s3 x : BitVec 8) : BitVec 8 :=
  gf8Mul 0x11D#16 x x ^^^ gf8Mul 0x11D#16 s1 x ^^^ gf8Mul 0x11D#16 (ebchDisc8 s1 s3) (gf8Inv 0x11D#16 s1)

def ebchIsT1Syn8 (pAll : Bool) (s1 s3 : BitVec 8) : Bool :=
  pAll && (s1 != 0#8) && (ebchDisc8 s1 s3 == 0#8)

def ebchIsT2Syn8 (pAll : Bool) (s1 s3 : BitVec 8) : Bool :=
  (!pAll) && (s1 != 0#8) && (ebchDisc8 s1 s3 != 0#8) && !(gf8Trace11D (ebchNormC8 s1 s3))

/-- Hamming weight of a 1D binary vector `v : Fin n -> Bool`. -/
def tpcVecWeight {n : Nat} (v : Fin n → Bool) : Nat :=
  ((List.finRange n).filter (fun i => v i)).length

def tpcVecXor {n : Nat} (u v : Fin n → Bool) : Fin n → Bool :=
  fun i => xor (u i) (v i)

/-- Total Hamming weight of a 2D binary array `W : Fin nc -> Fin nr -> Bool`. -/
def tpcArrayWeight {nc nr : Nat} (W : Fin nc → Fin nr → Bool) : Nat :=
  sumFinNat (fun i => tpcVecWeight (W i))

def tpcArrayXor {nc nr : Nat} (A B : Fin nc → Fin nr → Bool) : Fin nc → Fin nr → Bool :=
  fun i j => xor (A i j) (B i j)

def tpcArrayDist {nc nr : Nat} (A B : Fin nc → Fin nr → Bool) : Nat :=
  tpcArrayWeight (tpcArrayXor A B)

/-- Distinct `GF(2^7)` field locators for `eBCH(128, 113, 6)` (`0..126 |-> alpha^j`, `127 |-> 0`). -/
def ebch128Loc (j : Fin 128) : BitVec 7 :=
  if j.val < 127 then gf7Pow 0x02#7 j.val else 0#7

def ebch128Loc3 (j : Fin 128) : BitVec 7 :=
  gf7Pow (ebch128Loc j) 3

/-- Distinct `GF(2^8)` (`0x11D`) field locators for `eBCH(256, 239, 6)` (`0..254 |-> alpha^j`, `255 |-> 0`). -/
def ebch256Loc (j : Fin 256) : BitVec 8 :=
  if j.val < 255 then gf8Pow 0x11D#16 0x02#8 j.val else 0#8

def ebch256Loc3 (j : Fin 256) : BitVec 8 :=
  gf8Pow 0x11D#16 (ebch256Loc j) 3

/-- Full `(S_1, S_3, parity)` syndrome evaluation over `n`-bit component word `word` (`Theorems 68..69`). -/
def ebchSyndrome {n w : Nat} (loc loc3 : Fin n → BitVec w) (word : Fin n → Bool) :
    BitVec w × BitVec w × Bool :=
  ((List.finRange n).foldl (fun acc j => if word j then acc ^^^ loc j else acc) 0#w,
   (List.finRange n).foldl (fun acc j => if word j then acc ^^^ loc3 j else acc) 0#w,
   (List.finRange n).foldl (fun acc j => if word j then xor acc true else acc) false)

/-- `eBCH(128, 113, 6)` parity-check membership (`S_1 = 0`, `S_3 = 0`, overall even parity). -/
def ebch128T2Codeword (word : Fin 128 → Bool) : Prop :=
  ebchSyndrome ebch128Loc ebch128Loc3 word = (0#7, 0#7, false)

/-- `eBCH(256, 239, 6)` parity-check membership (`S_1 = 0`, `S_3 = 0`, overall even parity). -/
def ebch256T2Codeword (word : Fin 256 → Bool) : Prop :=
  ebchSyndrome ebch256Loc ebch256Loc3 word = (0#8, 0#8, false)

/-- 4-bit reflected Gray code `g(s) = s ^^^ (s >>> 1)` for `s : Fin 16` (`Theorem 69`). -/
def tpcGray4 (s : Fin 16) : BitVec 4 :=
  BitVec.ofNat 4 (s.val ^^^ (s.val >>> 1))

/-- Unique bit index `0..3` (`ctz(step + 1)`) flipped from `tpcGray4 step` to `tpcGray4 (step + 1)`. -/
def tpcGrayStepBit (step : Fin 15) : Fin 4 :=
  let v := step.val + 1
  if v % 2 == 1 then ⟨0, by decide⟩
  else if v % 4 == 2 then ⟨1, by decide⟩
  else if v % 8 == 4 then ⟨2, by decide⟩
  else ⟨3, by decide⟩

/-- Flip a single bit at coordinate `p : Fin n` of `word : Fin n -> Bool`. -/
def tpcFlipBitAt {n : Nat} (word : Fin n → Bool) (p : Fin n) : Fin n → Bool :=
  fun j => if j == p then !(word j) else word j

/-- Apply a 4-bit Chase test pattern `mask` across 4 least-reliable coordinates `lrp : Fin 4 -> Fin n`. -/
def tpcApplyChaseMask4 {n : Nat} (base : Fin n → Bool) (lrp : Fin 4 → Fin n) (mask : BitVec 4) :
    Fin n → Bool :=
  (List.finRange 4).foldl
    (fun w b => if mask.getLsbD b.val then tpcFlipBitAt w (lrp b) else w)
    base

/-- One incremental syndrome update `(S_1 ^^^ a_p, S_3 ^^^ a3_p, par ^^^ true)` at coordinate `p`. -/
def ebchSyndromeStep {n w : Nat} (loc loc3 : Fin n → BitVec w)
    (syn : BitVec w × BitVec w × Bool) (p : Fin n) : BitVec w × BitVec w × Bool :=
  (syn.1 ^^^ loc p, syn.2.1 ^^^ loc3 p, xor syn.2.2 true)

/-- 16-state incremental Gray-walk syndrome sequence starting from `ebchSyndrome loc loc3 base` (`s = 0..15`). -/
def tpcGrayWalkSyndrome {n w : Nat} (loc loc3 : Fin n → BitVec w)
    (base : Fin n → Bool) (lrp : Fin 4 → Fin n) : Nat → BitVec w × BitVec w × Bool
  | 0 => ebchSyndrome loc loc3 base
  | s + 1 =>
      if h : s < 15 then
        ebchSyndromeStep loc loc3 (tpcGrayWalkSyndrome loc loc3 base lrp s) (lrp (tpcGrayStepBit ⟨s, h⟩))
      else
        tpcGrayWalkSyndrome loc loc3 base lrp s

/-- Symmetric/interval integer clamp `clamp(x, lo, hi) = max(lo, min(hi, x))`. -/
def tpcClampInt (x lo hi : Int) : Int :=
  max lo (min hi x)

/-- Clamped two-polarity integer Pyndiah extrinsic `clamp(((mComp - mWin) * alphaQ3) / 8 - lIn, -eMax, eMax)`
    (`Theorem 69`). -/
def tpcPyndiahExtrinsic (mComp mWin alphaQ3 lIn : Int) (eMax : Nat) : Int :=
  let eMaxI := Int.ofNat eMax
  tpcClampInt (((mComp - mWin) * alphaQ3) / 8 - lIn) (-eMaxI) eMaxI

/-- Clamped two-polarity integer Pyndiah extrinsic under C99/C++ truncated division `Int.tdiv · 8`. -/
def tpcPyndiahExtrinsicTdiv (mComp mWin alphaQ3 lIn : Int) (eMax : Nat) : Int :=
  let eMaxI := Int.ofNat eMax
  tpcClampInt (Int.tdiv ((mComp - mWin) * alphaQ3) 8 - lIn) (-eMaxI) eMaxI

/-- Total competing likelihood mass over all ambient words `j != w` satisfying `pred j = true` (`Theorem 70`). -/
def tpcCompetingMass {M : Nat} (candMass : Fin M → Nat) (w : Fin M) (pred : Fin M → Bool) : Nat :=
  ((List.finRange M).filter (fun j => (j != w) && pred j)).foldl (fun acc j => acc + candMass j) 0

/-- ISO/IEC 18004 Section 8.6 QR Model 2 codeword-stream interleaving from unpadded per-block
    codewords `(G1 : Fin g1 -> Fin (k1 + ec) -> UInt8, G2 : Fin g2 -> Fin (k2 + ec) -> UInt8)`
    into the flat stream `Fin (g1 * (k1 + ec) + g2 * (k2 + ec)) -> UInt8` (`Theorem 71`). -/
def qrModel2Interleave (g1 k1 g2 k2 ec : Nat)
    (blocks : (Fin g1 → Fin (k1 + ec) → UInt8) × (Fin g2 → Fin (k2 + ec) → UInt8))
    (idx : Fin (g1 * (k1 + ec) + g2 * (k2 + ec))) : UInt8 :=
  let (G1, G2) := blocks
  let B := g1 + g2
  let dataTot := g1 * k1 + g2 * k2
  let i := idx.val
  if 0 < B then
    if i < k1 * B then
      let col := i / B
      let rem := i % B
      if hr1 : rem < g1 then
        if hc1 : col < k1 + ec then G1 ⟨rem, hr1⟩ ⟨col, hc1⟩ else 0
      else
        if hr2 : rem - g1 < g2 then
          if hc2 : col < k2 + ec then G2 ⟨rem - g1, hr2⟩ ⟨col, hc2⟩ else 0
        else 0
    else if i < dataTot then
      let b2 := i - k1 * B
      if hb2 : b2 < g2 then
        if hk1 : k1 < k2 + ec then G2 ⟨b2, hb2⟩ ⟨k1, hk1⟩ else 0
      else 0
    else
      let ecOff := i - dataTot
      let eCol := ecOff / B
      let rem := ecOff % B
      if hr1 : rem < g1 then
        if he1 : k1 + eCol < k1 + ec then G1 ⟨rem, hr1⟩ ⟨k1 + eCol, he1⟩ else 0
      else
        if hr2 : rem - g1 < g2 then
          if he2 : k2 + eCol < k2 + ec then G2 ⟨rem - g1, hr2⟩ ⟨k2 + eCol, he2⟩ else 0
        else 0
  else 0

/-- ISO/IEC 18004 Section 8.6 QR Model 2 codeword-stream de-interleaving from flat stream
    `Fin (g1 * (k1 + ec) + g2 * (k2 + ec)) -> UInt8` back into unpadded per-block codewords
    `(G1, G2)` (`Theorem 71`). -/
def qrModel2Deinterleave (g1 k1 g2 k2 ec : Nat)
    (stream : Fin (g1 * (k1 + ec) + g2 * (k2 + ec)) → UInt8) :
    (Fin g1 → Fin (k1 + ec) → UInt8) × (Fin g2 → Fin (k2 + ec) → UInt8) :=
  let B := g1 + g2
  let dataTot := g1 * k1 + g2 * k2
  let tot := g1 * (k1 + ec) + g2 * (k2 + ec)
  let G1 : Fin g1 → Fin (k1 + ec) → UInt8 := fun b1 c1 =>
    let pos :=
      if c1.val < k1 then
        c1.val * B + b1.val
      else
        dataTot + (c1.val - k1) * B + b1.val
    if hPos : pos < tot then stream ⟨pos, hPos⟩ else 0
  let G2 : Fin g2 → Fin (k2 + ec) → UInt8 := fun b2 c2 =>
    let pos :=
      if c2.val < k1 then
        c2.val * B + g1 + b2.val
      else if c2.val < k2 then
        k1 * B + (c2.val - k1) * g2 + b2.val
      else
        dataTot + (c2.val - k2) * B + g1 + b2.val
    if hPos : pos < tot then stream ⟨pos, hPos⟩ else 0
  (G1, G2)

/-- Staged per-block decoded QR Model 2 payload + single-use `VerifiedTicketSlot` (`Theorem 71`). -/
structure QrStagedBlock where
  dataBytes : List UInt8
  report : VerifyOutcome
  ticketSlot : VerifiedTicketSlot
  dstReportPtr : Option Nat

def qrBlockTicketValid (expectedDataLen profileTag blockIdx : Nat) (blk : QrStagedBlock) : Bool :=
  decide (blk.dataBytes.length = expectedDataLen) &&
  (blk.ticketSlot.validateSoft
     (some 1) expectedDataLen (some (blockIdx + 1))
     expectedDataLen profileTag (blockIdx + 1)
     blk.report blk.dstReportPtr == OpStatus.ok)

/-- Two-step atomic QR Model 2 multi-block commit (`g1` Group-1 blocks of `k1` data bytes +
    `g2` Group-2 blocks of `k2` data bytes): validates `looks >= g1 + g2` and `List.all` of all
    `g1 + g2` block `VerifiedTicketSlot` checks before committing the concatenated `g1 * k1 + g2 * k2`
    data bytes, leaving `callerOut` and ticket slots untouched if any check fails (`Theorem 71`). -/
def qrModel2AtomicCommit
    (g1 k1 g2 k2 looks profileTag : Nat)
    (g1Blocks : List QrStagedBlock)
    (g2Blocks : List QrStagedBlock)
    (callerOut : List UInt8) :
    OpStatus × List UInt8 × List VerifiedTicketSlot :=
  let allBlocks := g1Blocks ++ g2Blocks
  let indexedChecks : List (Nat × Nat × QrStagedBlock) :=
    ((List.range g1Blocks.length).zip g1Blocks).map (fun (i, b) => (i, k1, b)) ++
    ((List.range g2Blocks.length).zip g2Blocks).map (fun (i, b) => (g1 + i, k2, b))
  if !(decide (g1Blocks.length = g1) &&
       decide (g2Blocks.length = g2) &&
       decide (g1 + g2 ≤ looks)) then
    (OpStatus.errInvalidArg, callerOut, allBlocks.map QrStagedBlock.ticketSlot)
  else if !indexedChecks.all (fun (idx, kExp, blk) => qrBlockTicketValid kExp profileTag idx blk) then
    (OpStatus.errRejectedUnverified, callerOut, allBlocks.map QrStagedBlock.ticketSlot)
  else
    let committed := allBlocks.flatMap QrStagedBlock.dataBytes
    let consumedSlots := allBlocks.map (fun b => { b.ticketSlot with consumed := true })
    (OpStatus.ok, committed, consumedSlots)


/-! ### Unified codec, full build. Dispatch tags follow the wire fingerprint branches.
    Rank is zero based. Native profile state sizes exclude the staged message/history. -/

def shapeOK (n k : Nat) := 1 ≤ k ∧ k ≤ n ∧ n ≤ 65536

def wireFamily (n k : Nat) : Nat :=
  if k = n then 0 else if k = 1 then 1 else if k+1 = n then 2
  else if n ≤ 96 then 3 else if n ≤ 640 then 4
  else if n ≤ 2048 ∧ k ≤ 256 then 5 else 6

def wireRegion (n k f : Nat) : Prop :=
  (k = n ∧ f = 0) ∨ (k < n ∧ k = 1 ∧ f = 1) ∨
  (1 < k ∧ k+1 = n ∧ f = 2) ∨
  (1 < k ∧ k+1 < n ∧ ((n ≤ 96 ∧ f = 3) ∨ (96 < n ∧ n ≤ 640 ∧ f = 4) ∨
   (640 < n ∧ n ≤ 2048 ∧ k ≤ 256 ∧ f = 5) ∨
   (640 < n ∧ (2048 < n ∨ 256 < k) ∧ f = 6)))

def totalShapes (n : Nat) := n * (n+1) / 2
def shapeIndex (n k : Nat) := totalShapes (n-1) + (k-1)

def nativeBytes (regular deep block effort : Nat) :=
  (if effort = 3 then deep else regular) + (effort+3)*block

def scratchRequest (n k effort : Nat) (low greedy : Bool) : Nat :=
  if greedy ∨ k = 1 ∨ k = n ∨ k+1 = n then 8192
  else if low ∨ n ≤ 96 then 32768
  else if n = 16384 ∧ k = 8192 then nativeBytes 86272 170496 1024 effort
  else if n = 32768 ∧ k = 16384 then nativeBytes 172544 340992 2048 effort
  else if n = 65536 ∧ k = 32768 then nativeBytes 345088 458112 4096 effort
  else 524288

/-- Periodic binary streams represent elements of the cyclic polynomial quotient.
    Tap repetition cancels. A stride of two evaluates the squared polynomial. -/
def cyclicWord (z : Nat) (x : Nat → Bool) := ∀ i, x (i+z) = x i

def cyclicMul (s : Nat) (x : Nat → Bool) : List Nat → Nat → Bool
  | [], _ => false
  | a :: as, i => x (i + s*a) ^^ cyclicMul s x as i

def cyclicSolve (p : List Nat) (x : Nat → Bool) : Nat → Nat → Nat → Bool
  | 0, _ => x
  | m+1, s => cyclicMul s (cyclicSolve p x m (2*s)) p

def qcEncode (p : List Nat) (m : Nat) (rhs msg : Nat → Bool) :=
  (msg, cyclicSolve p rhs m 1)

def bitPattern (i : Nat) : Bool := i % 4 == 1

/-! The tables shared by half_z64 and rate. -/
def z64Phi : List Nat := [
    2048, 1420, 1067, 863, 720, 612, 525, 455, 395, 345, 302, 265, 232, 204, 180, 158,
    139,  123,  108,  96,  84,  74,  66,  58,  51,  45,  40,  35,  31,  27,  24,  21,
    19,   17,   15,   13,  11,  10,  9,   8,   7,   6,   5,   5,   4,   4,   3,   3,
    3,    2,    2,    2,   2,   1,   1,   1,   1,   1,   1,   1,   1,   0,   0,   0
]
def z64Hi : List Nat := [
    63, 55, 50, 47, 44, 43, 41, 40, 39, 38, 37, 36, 36, 35, 33, 31, 30, 29, 28, 27, 26, 25,
    24, 24, 23, 22, 20, 19, 18, 17, 16, 15, 14, 13, 13, 12, 12, 11, 11, 10, 10, 10, 9,  8,
    7,  6,  5,  5,  4,  4,  3,  3,  2,  2,  2,  2,  1,  1,  1,  1,  1,  1,  1,  1
]
def z64Cut : List Nat := [
    32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767,
    14,    18,    23,    26,    30,    33,    38,    43,    32767, 32767, 55,    62,    70,
    90,    102,   116,   131,   149,   169,   32767, 32767, 218,   32767, 248,   32767, 283,
    32767, 32767, 323,   370,   424,   489,   567,   32767, 663,   32767, 787,   32767, 955,
    32767, 32767, 32767, 1214,  32767, 32767, 32767, 32767, 32767, 32767, 32767, 1775
]

def phiQ (a : Nat) := z64Phi[min 63 a]?.getD 0
def binQ (t : Nat) := min (min t 63) (min (10+t/4) (min (21+t/16) (37+t/64)))
def topQ (t : Nat) := z64Hi[binQ t]?.getD 0
def invQ (t : Nat) := topQ t - if z64Cut[binQ t]?.getD 0 ≤ t then 1 else 0

/-- Length and little-endian counter suffix after the 12-byte AG4W prefix. -/
def counterW (w : Nat) : List Nat :=
  if w < 256 then [w] else [w%256, (w/256)%256, (w/65536)%256, w/16777216]

def decodeW (bs : List Nat) : Nat :=
  bs[0]?.getD 0 + 256 * bs[1]?.getD 0 + 65536 * bs[2]?.getD 0 + 16777216 * bs[3]?.getD 0

/-- The two fixed headers and keys are captured by the supplied functions.
    BitVec discards unused high padding bits. -/
def whiteningMask (k : Nat) (stream : List Nat → BitVec 64) : BitVec k :=
  BitVec.ofBoolListLE ((List.range k).map fun i =>
    (stream (counterW (i/64))).getLsbD (i%64)) |>.setWidth k

def whitenK (k : Nat) (stream : List Nat → BitVec 64) (x : BitVec k) :=
  x ^^^ whiteningMask k stream

def sealK {b : Nat} (mac : BitVec b → BitVec 40) (stream : List Nat → BitVec 64)
    (payload : BitVec b) := whitenK (40+b) stream (mac payload ++ payload)

def openK {b : Nat} (mac : BitVec b → BitVec 40) (stream : List Nat → BitVec 64)
    (wire : BitVec (40+b)) : Option (BitVec b) :=
  let x := whitenK (40+b) stream wire
  let payload := x.extractLsb' 0 b
  if x.extractLsb' b 40 = mac payload then some payload else none

/-- Counts over a finite uniform sample list. Repetitions can model integer weights.
    The individual per-candidate rate is a hypothesis, independent of the union argument. -/
def falseCount (samples : List Nat) (events : List (Nat → Bool)) :=
  (samples.filter fun x => events.any fun e => e x).length

def demoStream (counter : List Nat) : BitVec 64 := BitVec.ofNat 64 (decodeW counter + 5)
def demoEvent (n : Nat) : Bool := n == 7
end BobcatBounds
