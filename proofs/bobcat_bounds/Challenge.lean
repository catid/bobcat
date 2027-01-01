/-
  Challenge.lean
  Definition-only specification ledger for `bobcat_bounds` (Section 6.1, BOBCAT_2.0 95/95 Closure).
  Imports `BobcatBounds.Defs` and `BobcatBounds.Fixtures` ONLY (`0` implementation imports,
  `0` custom postulates, `0` unfinished proof holes). Stores all 95 closed public theorem
  statements (`01..95` across all 11 proof modules) as named `Prop` definitions.
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures

namespace Challenge

open BobcatBounds

/-! ### 1. `BobcatBounds/GF8.lean` (IDs `01..08`) -/

def stmt_01_gf8_moduli_irreducible : Prop :=
  ∀ m16 ∈ kGf8AllModuli,
    (∀ a b : BitVec 8, a ≠ 0#8 → b ≠ 0#8 → clmul8 a b ≠ m16) ∧
    (∀ d : BitVec 8, 2 ≤ d.toNat → d.toNat < 32 → ∀ q : BitVec 8, clmul8 d q ≠ m16)

def stmt_02_gf8_mul_inverse : Prop :=
  ∀ m16 ∈ kGf8AllModuli,
    (∀ a b c : BitVec 8, gf8Mul m16 (gf8Mul m16 a b) c = gf8Mul m16 a (gf8Mul m16 b c)) ∧
    (∀ a b : BitVec 8, gf8Mul m16 a b = gf8Mul m16 b a) ∧
    (∀ a b c : BitVec 8, gf8Mul m16 a (b ^^^ c) = gf8Mul m16 a b ^^^ gf8Mul m16 a c) ∧
    (∀ a : BitVec 8, gf8Mul m16 1#8 a = a ∧ gf8Mul m16 a 1#8 = a) ∧
    (∀ x : BitVec 8, x ≠ 0#8 →
      gf8Inv m16 x = gf8Pow m16 x 254 ∧ gf8Mul m16 x (gf8Pow m16 x 254) = 1#8)

def stmt_03_gfni_affine_rows : Prop :=
  ∀ (M : BitVec 64) (x y : BitVec 8),
    gfniQwordLane M 0#8 x = gfniParityRows M x ∧
    (∀ i : Fin 8, (gfniQwordLane M 0#8 x).getLsbD i.val = byteParity (x &&& gfniSection32Row M i.val)) ∧
    gfniQwordLane M 0#8 (x ^^^ y) = gfniQwordLane M 0#8 x ^^^ gfniQwordLane M 0#8 y ∧
    gfniQwordLane M 0#8 0#8 = 0#8

def stmt_04_gf8_forward_maps : Prop :=
  ∀ (x y : BitVec 8),
    (gfniQwordLane kGfni11DTo11B 0#8 0x01#8 = 0x01#8 ∧
     gfniQwordLane kGfni11DTo11B 0#8 0x02#8 = kRoot11DIn11B ∧
     gfniQwordLane kGfni11DTo11B 0#8 (gf8Mul kMod11D x y) =
       gf8Mul kMod11B (gfniQwordLane kGfni11DTo11B 0#8 x) (gfniQwordLane kGfni11DTo11B 0#8 y)) ∧
    (gfniQwordLane kGfni12DTo11B 0#8 0x01#8 = 0x01#8 ∧
     gfniQwordLane kGfni12DTo11B 0#8 0x02#8 = kRoot12DIn11B ∧
     gfniQwordLane kGfni12DTo11B 0#8 (gf8Mul kMod12D x y) =
       gf8Mul kMod11B (gfniQwordLane kGfni12DTo11B 0#8 x) (gfniQwordLane kGfni12DTo11B 0#8 y)) ∧
    (gfniQwordLane kGfni187To11B 0#8 0x01#8 = 0x01#8 ∧
     gfniQwordLane kGfni187To11B 0#8 0x02#8 = kRoot187In11B ∧
     gfniQwordLane kGfni187To11B 0#8 (gf8Mul kMod187 x y) =
       gf8Mul kMod11B (gfniQwordLane kGfni187To11B 0#8 x) (gfniQwordLane kGfni187To11B 0#8 y))

def stmt_05_gf8_inverse_maps : Prop :=
  ∀ (s : GF8WireRepr) (x : BitVec 8),
    reprInverse s (reprForward s x) = x ∧
    reprForward s (reprInverse s x) = x ∧
    gfniQwordLane kGfniIdentity 0#8 x = x

def stmt_06_ccsds_trace_dual : Prop :=
  ∀ (x : BitVec 8),
    (∀ j : Fin 8,
      gf8TraceByte kMod187 (gf8Mul kMod187 x (gf8Pow kMod187 0x02#8 (117 * (7 - j.val)))) =
        (if (ccsdsConvToDual x).getLsbD j.val then 1#8 else 0#8)) ∧
    (∀ j : Fin 8, ccsdsConvToDual (bvBasis 8 j.val) = kCcsdsTalUnitCols j) ∧
    ccsdsDualToConv (ccsdsConvToDual x) = x ∧
    ccsdsConvToDual (ccsdsDualToConv x) = x

def stmt_07_ccsds_dual_gfni : Prop :=
  ∀ (u v : BitVec 8),
    reprForward .dual187 u = reprForward .poly187 (ccsdsDualToConv u) ∧
    reprInverse .dual187 u = ccsdsConvToDual (reprInverse .poly187 u) ∧
    reprForward .dual187 kCcsdsDualOne = 0x01#8 ∧
    reprForward .dual187 kCcsdsDualAlpha = kRoot187In11B ∧
    reprForward .dual187 (ccsdsDualMul u v) =
      gf8Mul kMod11B (reprForward .dual187 u) (reprForward .dual187 v)

def stmt_08_gf8_transport_groupoid : Prop :=
  ∀ (s t u : GF8WireRepr) (x y : BitVec 8),
    gf8Transport s t (x ^^^ y) = gf8Transport s t x ^^^ gf8Transport s t y ∧
    gf8Transport s t (reprUnit s) = reprUnit t ∧
    gf8Transport s t (reprMul s x y) = reprMul t (gf8Transport s t x) (gf8Transport s t y) ∧
    gf8Transport t s (gf8Transport s t x) = x ∧
    gf8Transport s s x = x ∧
    gf8Transport t u (gf8Transport s t x) = gf8Transport s u x ∧
    gf8Transport .poly187 .poly11D x = gfniQwordLane kGfni187To11D 0#8 x ∧
    gf8Transport .poly187 .poly11D 0x02#8 = 0x34#8 ∧
    gf8Pow kMod11D 0x02#8 106 = 0x34#8 ∧
    gf8Transport .poly187 .poly11D (rsBeta kMod187 11) = rsBeta kMod11D 146

/-! ### 2. `BobcatBounds/CyclicRS.lean` (IDs `09..18`) -/

def stmt_09_rs_roots_distinct : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    (∀ j, j < n → rsWireLoc m16 n prim j ≠ 0#8) ∧
    (∀ j1, j1 < n → ∀ j2, j2 < n → j1 ≠ j2 → rsWireLoc m16 n prim j1 ≠ rsWireLoc m16 n prim j2) ∧
    (∀ i, i < n - k → rsGenRoot m16 fcr prim i ≠ 0#8) ∧
    (∀ i1, i1 < n - k → ∀ i2, i2 < n - k → i1 ≠ i2 →
      rsGenRoot m16 fcr prim i1 ≠ rsGenRoot m16 fcr prim i2)

def stmt_10_rs_systematic_shortening : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    ∀ (msg : List (BitVec 8)) (pad : Nat),
      let r := n - k
      let cw := rsEncode m16 fcr prim r msg
      cw.length = msg.length + r ∧
      cw.take msg.length = msg ∧
      (∀ i, i < r → rsSyndrome m16 fcr prim cw i = 0#8) ∧
      rsParityDesc m16 fcr prim r (List.replicate pad 0#8 ++ msg) = rsParityDesc m16 fcr prim r msg ∧
      rsEncode m16 fcr prim r (List.replicate pad 0#8 ++ msg) = List.replicate pad 0#8 ++ cw ∧
      (rsEncode m16 fcr prim r (List.replicate pad 0#8 ++ msg)).drop pad = cw

def stmt_11_rs_modified_syndromes : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    ∀ (cw err : List (BitVec 8)),
      cw.length = n →
      err.length = n →
      (∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8) →
      ∀ (erasures : List Nat),
        erasures.length ≤ n - k →
        let r := n - k
        let e := erasures.length
        let y := List.zipWith (· ^^^ ·) cw err
        let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
        modSyn.length = r - e ∧
        (∀ i, i < r - e → modSyn.getD i 0#8 = rsUnknownErrorSum m16 n fcr prim err erasures i)

def stmt_12_bm_prefix_minimal : Prop :=
  ∀ {m16 : BitVec 16},
    ValidRSModulus m16 →
    ∀ (s : List (BitVec 8)) (k : Nat),
      let st := rsBmPrefix m16 s k
      st.L ≤ k ∧
      st.b ≠ 0#8 ∧
      RsLfsrGenerates m16 s k st.C st.L ∧
      (∀ (C' : Poly8) (L' : Nat), RsLfsrGenerates m16 s k C' L' → st.L ≤ L')

def stmt_13_ribm_scaled_equivalence : Prop :=
  ∀ {m16 : BitVec 16},
    ValidRSModulus m16 →
    ∀ (n fcr prim r : Nat)
      (y : List (BitVec 8))
      (erasures : List Nat)
      (s : List (BitVec 8)) (k : Nat),
      let st := rsBmPrefix m16 s k
      let uf := rsInvFreeBmPrefix m16 s k
      let scale := poly8Coeff uf.C 0
      let gamma := rsLocatorPoly m16 n prim erasures
      let S := rsSyndromePoly m16 fcr prim r y
      let lambdaNorm := poly8Mul m16 gamma st.C
      let lambdaUf := poly8Mul m16 gamma uf.C
      let omegaNorm := poly8ModZr r (poly8Mul m16 S lambdaNorm)
      let omegaUf := poly8ModZr r (poly8Mul m16 S lambdaUf)
      scale ≠ 0#8 ∧
      uf.L = st.L ∧
      uf.m = st.m ∧
      (∀ d : Nat, poly8Coeff uf.C d = gf8Mul m16 scale (poly8Coeff st.C d)) ∧
      (∀ d : Nat, poly8Coeff lambdaUf d = gf8Mul m16 scale (poly8Coeff lambdaNorm d)) ∧
      omegaUf = poly8Scale m16 scale omegaNorm ∧
      rsChienRoots m16 n prim lambdaUf = rsChienRoots m16 n prim lambdaNorm ∧
      (∀ degBound : Nat, r ≤ 32 → uf.L ≤ degBound → degBound ≤ 16 →
        let vec49 := rsFast49Pack r omegaUf uf.C
        let cFast := rsFast49ExtractLoc degBound vec49
        let lambdaPost := poly8Mul m16 gamma cFast
        vec49.length = 49 ∧
        rsFast49ExtractEval r vec49 = omegaUf ∧
        cFast = poly8ModZr (degBound + 1) uf.C ∧
        cFast = poly8Scale m16 scale (poly8ModZr (degBound + 1) st.C) ∧
        (∀ d : Nat, poly8Coeff lambdaPost d = gf8Mul m16 scale (poly8Coeff lambdaNorm d)) ∧
        (∀ z : BitVec 8, poly8Eval m16 lambdaPost z = gf8Mul m16 scale (poly8Eval m16 lambdaNorm z)) ∧
        rsChienRoots m16 n prim lambdaPost = rsChienRoots m16 n prim lambdaNorm)

def stmt_14_bm_locator_exact : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    ∀ (cw err : List (BitVec 8)),
      cw.length = n →
      err.length = n →
      (∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8) →
      ∀ (erasures : List Nat),
        (∀ u ∈ erasures, u < n) →
        ∀ (errLocs : List Nat),
          errLocs.Nodup →
          (∀ u ∈ errLocs, u < n ∧ u ∉ erasures ∧ err.getD u 0#8 ≠ 0#8) →
          (∀ j, j < n → j ∉ erasures → err.getD j 0#8 ≠ 0#8 → j ∈ errLocs) →
          2 * errLocs.length + erasures.length ≤ n - k →
          let r := n - k
          let y := List.zipWith (· ^^^ ·) cw err
          let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
          let bm := rsBmRun m16 modSyn
          bm.L = errLocs.length ∧
          bm.C = rsLocatorPoly m16 n prim errLocs

def stmt_15_chien_simple_roots : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    ∀ (activeLocs : List Nat),
      activeLocs.Nodup →
      (∀ u ∈ activeLocs, u < n) →
      ∀ (scale : BitVec 8), scale ≠ 0#8 →
        let lambda := poly8Scale m16 scale (rsLocatorPoly m16 n prim activeLocs)
        (∀ j, j < n →
          (poly8Eval m16 lambda (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8 ↔ j ∈ activeLocs)) ∧
        (∀ j, j ∈ activeLocs →
          poly8Eval m16 (poly8Deriv lambda) (gf8Inv m16 (rsWireLoc m16 n prim j)) ≠ 0#8)

def stmt_16_forney_magnitude_exact : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    ∀ (cw err : List (BitVec 8)),
      cw.length = n →
      err.length = n →
      (∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8) →
      ∀ (activeLocs : List Nat),
        activeLocs.Nodup →
        (∀ u ∈ activeLocs, u < n) →
        activeLocs.length ≤ n - k →
        (∀ idx, idx < n → idx ∉ activeLocs → err.getD idx 0#8 = 0#8) →
        ∀ (scale : BitVec 8), scale ≠ 0#8 →
          let r := n - k
          let y := List.zipWith (· ^^^ ·) cw err
          let lambda := poly8Scale m16 scale (rsLocatorPoly m16 n prim activeLocs)
          let omega := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) lambda)
          ∀ j, j ∈ activeLocs →
            rsForneyMagnitude m16 n fcr prim omega lambda j = err.getD j 0#8

def stmt_17_rs_decode_radius : Prop :=
  ∀ {m16 : BitVec 16} {n k fcr prim : Nat},
    ValidRSParams m16 n k fcr prim →
    ∀ (cw err : List (BitVec 8)),
      cw.length = n →
      err.length = n →
      (∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8) →
      ∀ (erasures : List Nat),
        erasures.Nodup →
        (∀ u ∈ erasures, u < n) →
        2 * rsOutsideDiffCount (List.zipWith (· ^^^ ·) cw err) cw n erasures + erasures.length ≤ n - k →
        let y := List.zipWith (· ^^^ ·) cw err
        rsDecodeHard m16 n k fcr prim y erasures = some cw ∧
        (∀ cw' : List (BitVec 8),
          cw'.length = n →
          (∀ i, i < n - k → rsSyndrome m16 fcr prim cw' i = 0#8) →
          2 * rsOutsideDiffCount y cw' n erasures + erasures.length ≤ n - k →
          cw' = cw)

def stmt_18_rs_decode_transport : Prop :=
  ∀ (n k fcr : Nat)
    (msg y : List (BitVec 8))
    (erasures : List Nat),
    let phi := gf8Transport .poly187 .poly11D
    let phiInv := gf8Transport .poly11D .poly187
    let r := n - k
    phi (rsBeta kMod187 11) = rsBeta kMod11D 146 ∧
    phi (rsBeta kMod187 11) ≠ rsBeta kMod11D 1 ∧
    (rsEncode kMod187 fcr 11 r msg).map phi = rsEncode kMod11D fcr 146 r (msg.map phi) ∧
    (rsEncode kMod11D fcr 146 r (msg.map phi)).map phiInv = rsEncode kMod187 fcr 11 r msg ∧
    rsDecodeHard kMod11D n k fcr 146 (y.map phi) erasures =
      (rsDecodeHard kMod187 n k fcr 11 y erasures).map (List.map phi) ∧
    (rsDecodeHard kMod11D n k fcr 146 (y.map phi) erasures).map (List.map phiInv) =
      rsDecodeHard kMod187 n k fcr 11 y erasures

/-! ### 3. `BobcatBounds/Golay.lean` (IDs `19..24`) -/

def stmt_19_golay_systematic_bijection : Prop :=
  ∀ (m m1 m2 : BitVec 12),
    m17GolayEncode 0#12 = 0#24 ∧
    m17GolayEncode (m1 ^^^ m2) = m17GolayEncode m1 ^^^ m17GolayEncode m2 ∧
    (m17GolayEncode m).extractLsb' 12 12 = m ∧
    (m17GolayEncode m1 = m17GolayEncode m2 → m1 = m2) ∧
    m17GolayEncode 0x001#12 = 0x0018eb#24 ∧
    (∀ j : Fin 12, (m17GolayEncode (bvBasis 12 j.val)).truncate 12 = kM17PinnedParityRow j)

def stmt_20_golay_spectrum_distance : Prop :=
  (∀ w : Nat, golayWeightCount4096 w = kGolayExpectedWeightCount w) ∧
  (∀ m : BitVec 12, m ≠ 0#12 → 8 ≤ bitVecPopcount (m17GolayEncode m)) ∧
  (∀ m1 m2 : BitVec 12, m1 ≠ m2 → 8 ≤ hammingDist24 (m17GolayEncode m1) (m17GolayEncode m2)) ∧
  bitVecPopcount (m17GolayEncode 0x001#12) = 8

def stmt_21_golay_doubly_even_self_dual : Prop :=
  (∀ m : BitVec 12, bitVecPopcount (m17GolayEncode m) % 4 = 0) ∧
  (∀ v : BitVec 24, IsOrthogonalToM17 v ↔ IsM17Codeword v)

def stmt_22_turyn_partition_bijective : Prop :=
  (∀ tIdx aIdx bIdx : BitVec 4,
    m17GolayEncode (turynToM17Msg tIdx aIdx bIdx) = turynMap tIdx aIdx bIdx ∧
    m17MsgToTuryn (turynToM17Msg tIdx aIdx bIdx) = (tIdx, aIdx, bIdx)) ∧
  (∀ m : BitVec 12,
    let (tIdx, aIdx, bIdx) := m17MsgToTuryn m
    turynToM17Msg tIdx aIdx bIdx = m ∧
    turynMap tIdx aIdx bIdx = m17GolayEncode m) ∧
  (∀ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
    let ct := xor (xor u0 u1) u2
    let ca := xor u1 u2
    let cb := xor u0 u2
    turynComplementWord t3 a3 b3 u0 u1 u2 =
      turynMap (packQuotComplement t3 ct) (packQuotComplement a3 ca) (packQuotComplement b3 cb)) ∧
  (∀ tIdx aIdx bIdx : BitVec 4,
    ∃ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
      turynComplementWord t3 a3 b3 u0 u1 u2 = turynMap tIdx aIdx bIdx)

def stmt_23_turyn_ml_optimal : Prop :=
  ∀ (llrs : Fin 24 → Int),
    (∀ m : BitVec 12,
      llrTotalAbs24 llrs - turynMaxAbsCorr512 llrs ≤ 2 * llrDisagree24 llrs (m17GolayEncode m)) ∧
    (∃ mStar : BitVec 12,
      2 * llrDisagree24 llrs (m17GolayEncode mStar) = llrTotalAbs24 llrs - turynMaxAbsCorr512 llrs ∧
      ∀ m : BitVec 12, llrDisagree24 llrs (m17GolayEncode mStar) ≤ llrDisagree24 llrs (m17GolayEncode m)) ∧
    (∀ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
      let w := turynComplementWord t3 a3 b3 u0 u1 u2
      let s0 := octetSignedCorr llrs kTurynA0 (turynT3 t3 ^^^ turynH3 a3)
      let s1 := octetSignedCorr llrs kTurynA1 (turynT3 t3 ^^^ turynH3 b3)
      let s2 := octetSignedCorr llrs kTurynA2 (turynT3 t3 ^^^ turynH3 a3 ^^^ turynH3 b3)
      (∀ m : BitVec 12, llrDisagree24 llrs w ≤ llrDisagree24 llrs (m17GolayEncode m)) ↔
        (turynTripleAbsCorr llrs t3 a3 b3 = turynMaxAbsCorr512 llrs ∧
         (if u0 then -s0 else s0) = Int.ofNat s0.natAbs ∧
         (if u1 then -s1 else s1) = Int.ofNat s1.natAbs ∧
         (if u2 then -s2 else s2) = Int.ofNat s2.natAbs))

def stmt_24_golay_bdd_exact : Prop :=
  ∀ (m : BitVec 12) (e e' : BitVec 24),
    bitVecPopcount e ≤ 3 → bitVecPopcount e' ≤ 3 →
    (m17Syndrome e' = m17Syndrome e → e' = e) ∧
    m17Syndrome (m17GolayEncode m ^^^ e) = m17Syndrome e ∧
    (m17Syndrome e' = m17Syndrome (m17GolayEncode m ^^^ e) →
      (m17GolayEncode m ^^^ e) ^^^ e' = m17GolayEncode m ∧
      (((m17GolayEncode m ^^^ e) ^^^ e').extractLsb' 12 12) = m)

/-! ### 4. `BobcatBounds/ADSB.lean` (IDs `25..30`) -/

def stmt_25_mode_s_even_weight : Prop :=
  (∀ supp : List Nat, modeSSupportSyndrome supp = 0 → supp.length % 2 = 0) ∧
  (∀ k ∈ ([1, 3, 5] : List Nat), ∀ supp : List Nat,
    IsModeSSupport k supp → modeSSupportSyndrome supp ≠ 0) ∧
  (∀ w : BitVec 112, modeSWord112Syndrome w = 0 → bitVecPopcount w % 2 = 0)

def stmt_26_mode_s_pair_injective : Prop :=
  (∀ i : Nat, i < 112 → modeSResidue i ≠ 0) ∧
  (∀ i j : Nat, i < 112 → j < 112 → modeSResidue i = modeSResidue j → i = j) ∧
  (∀ i j : Nat, i < j → j < 112 → (modeSResidue i ^^^ modeSResidue j) ≠ 0) ∧
  (∀ i1 j1 i2 j2 : Nat,
    i1 < j1 → j1 < 112 → i2 < j2 → j2 < 112 →
    (modeSResidue i1 ^^^ modeSResidue j1) = (modeSResidue i2 ^^^ modeSResidue j2) →
    i1 = i2 ∧ j1 = j2)

def stmt_27_mode_s_no_weight_one_to_five : Prop :=
  (∀ k : Nat, 1 ≤ k → k ≤ 5 → ∀ supp : List Nat,
    IsModeSSupport k supp → modeSSupportSyndrome supp ≠ 0) ∧
  (∀ w : BitVec 112, 1 ≤ bitVecPopcount w → bitVecPopcount w ≤ 5 →
    modeSWord112Syndrome w ≠ 0)

def stmt_28_mode_s_weight_six : Prop :=
  IsModeSSupport 6 kModeSWitness6 ∧
  modeSSupportSyndrome kModeSWitness6 = 0 ∧
  bitVecPopcount (modeSSupportToWord112 kModeSWitness6) = 6 ∧
  modeSWord112Syndrome (modeSSupportToWord112 kModeSWitness6) = 0

def stmt_29_mode_s_dmin_six : Prop :=
  (∀ w : BitVec 112, w ≠ 0#112 → modeSWord112Syndrome w = 0 → 6 ≤ bitVecPopcount w) ∧
  (∀ c1 c2 : BitVec 112, c1 ≠ c2 →
    modeSWord112Syndrome c1 = 0 → modeSWord112Syndrome c2 = 0 →
    6 ≤ hammingDist112 c1 c2) ∧
  (bitVecPopcount (modeSSupportToWord112 kModeSWitness6) = 6 ∧
   modeSWord112Syndrome (modeSSupportToWord112 kModeSWitness6) = 0) ∧
  (∃ words224 : List (List Nat),
    words224.length = 224 ∧
    words224.Nodup ∧
    ∀ supp : List Nat,
      supp ∈ words224 ↔ (IsModeSSupport 6 supp ∧ modeSSupportSyndrome supp = 0)) ∧
  (∃ collisions2240 : List (List Nat × List Nat),
    collisions2240.length = 2240 ∧
    collisions2240.Nodup ∧
    ∀ t1 t2 : List Nat,
      (t1, t2) ∈ collisions2240 ↔
        (IsModeSSupport 3 t1 ∧ IsModeSSupport 3 t2 ∧
         t1.headD 0 < t2.headD 0 ∧
         modeSSupportSyndrome t1 = modeSSupportSyndrome t2)) ∧
  (natChoose 112 3 = 227920 ∧
   ∃ (collidingTriples : List (List Nat)) (collidingSyndromes : List Nat),
     collidingTriples.length = 4465 ∧
     collidingTriples.Nodup ∧
     collidingSyndromes.length = 2230 ∧
     collidingSyndromes.Nodup ∧
     227920 - collidingTriples.length + collidingSyndromes.length = 225685 ∧
     (∀ t : List Nat,
       t ∈ collidingTriples ↔
         (IsModeSSupport 3 t ∧
          ∃ t' : List Nat, IsModeSSupport 3 t' ∧ t' ≠ t ∧
            modeSSupportSyndrome t' = modeSSupportSyndrome t)) ∧
     (∀ v : Nat,
       v ∈ collidingSyndromes ↔
         (∃ t ∈ collidingTriples, modeSSupportSyndrome t = v)) ∧
     (∀ t : List Nat,
       IsModeSSupport 3 t → t ∉ collidingTriples →
       modeSSupportSyndrome t ∉ collidingSyndromes) ∧
     (∀ t1 t2 : List Nat,
       IsModeSSupport 3 t1 → IsModeSSupport 3 t2 →
       t1 ∉ collidingTriples →
       modeSSupportSyndrome t1 = modeSSupportSyndrome t2 → t1 = t2))

def stmt_30_mode_s_three_error_ambiguity : Prop :=
  let c0 : BitVec 112 := 0#112
  let c1 : BitVec 112 := modeSSupportToWord112 kModeSWitness6
  let rx : BitVec 112 := modeSSupportToWord112 kModeSHalfA
  c0 ≠ c1 ∧
  modeSWord112Syndrome c0 = 0 ∧
  modeSWord112Syndrome c1 = 0 ∧
  hammingDist112 rx c0 = 3 ∧
  hammingDist112 rx c1 = 3 ∧
  (∀ dec : BitVec 112 → Option (BitVec 112), ¬ (dec rx = some c0 ∧ dec rx = some c1)) ∧
  (∀ dec : BitVec 112 → Option (BitVec 112),
    (∀ c e : BitVec 112, modeSWord112Syndrome c = 0 → popcount112 e ≤ 3 → dec (c ^^^ e) = some c) →
    False)

/-! ### 5. `BobcatBounds/Verify.lean` (IDs `31..42`) -/

def stmt_31_llr_clamp_safe : Prop :=
  ∀ (rawVal : Int) (width : Nat) (scaleQ16 : Nat),
    ((width = 8 ∧ -128 ≤ rawVal ∧ rawVal ≤ 127) ∨
     (width = 16 ∧ -32768 ≤ rawVal ∧ rawVal ≤ 32767)) →
    1 ≤ scaleQ16 → scaleQ16 ≤ kBobcatMaxLlrScaleQ16 →
    ∀ (obsCount visits : Nat),
      obsCount ≤ kBobcatMaxObservations →
      visits ≤ kBobcatMaxHarqVisits →
      ∀ (disagree : Fin obsCount → Int),
        (∀ i : Fin obsCount, 0 ≤ disagree i ∧ disagree i ≤ Int.ofNat (visits * kBobcatMaxQ8Mag)) →
        let out := normalizeOneLlrQ8 rawVal width scaleQ16
        let prod := normalizeOneLlrIntermProd rawVal width scaleQ16
        let totalDisQ8 := (List.finRange obsCount).foldl (fun acc i => acc + disagree i) 0
        (-32767 ≤ out ∧ out ≤ 32767) ∧
        (rawVal = 0 → out = 0) ∧
        (0 ≤ rawVal → 0 ≤ out) ∧
        (rawVal ≤ 0 → out ≤ 0) ∧
        (Int.ofNat prod ≤ kInt64MaxVal ∧ Int.ofNat (prod + 32768) ≤ kInt64MaxVal) ∧
        (kInt64MinVal ≤ totalDisQ8 ∧ totalDisQ8 ≤ kInt64MaxVal) ∧
        (kInt64MinVal ≤ 256 * totalDisQ8 ∧ 256 * totalDisQ8 ≤ kInt64MaxVal)

def stmt_32_logadd_table_encloses : Prop :=
  kLogAddFloorQ16 0 = 65536 ∧
  kLogAddCeilQ16 0 = 65536 ∧
  (∀ j : Nat, 1 ≤ j → j ≤ 8192 → kLogAddCeilQ16 j = kLogAddFloorQ16 j + 1) ∧
  (∀ (j p q : Nat), j ≤ 8192 → 0 < q →
    (q ^ 256 ≤ 2 ^ j * p ^ 256 →
      2 ^ (kLogAddFloorQ16 j) * q ^ 65536 ≤ (q + p) ^ 65536) ∧
    (2 ^ j * p ^ 256 ≤ q ^ 256 →
      (q + p) ^ 65536 ≤ 2 ^ (kLogAddCeilQ16 j) * q ^ 65536)) ∧
  (∀ (gap p q : Nat), 0 < q →
    (((gap + 255) / 256 ≤ 8192 ∧ q ^ 65536 ≤ 2 ^ gap * p ^ 65536) →
      2 ^ (kLogAddFloorQ16 ((gap + 255) / 256)) * q ^ 65536 ≤ (q + p) ^ 65536) ∧
    ((gap / 256 ≤ 8192 ∧ 2 ^ gap * p ^ 65536 ≤ q ^ 65536) →
      (q + p) ^ 65536 ≤ 2 ^ (kLogAddCeilQ16 (gap / 256)) * q ^ 65536)) ∧
  (∀ (p q : Nat), 0 < q → 2 ^ 32 * p ≤ q →
    q ^ 65536 ≤ (q + p) ^ 65536 ∧ (q + p) ^ 65536 < 2 * q ^ 65536)

def stmt_33_lse_fold_sound : Prop :=
  (∃ (s : Q16RatScale) (unitDen w1 w2 : Nat),
    ValidQ16RatLogAddScale s ∧
    0 < w1 ∧ 0 < w2 ∧
    q16RatMassEnclosed s unitDen w1 (some 0) (some 0) ∧
    q16RatMassEnclosed s unitDen w2 (some 0) (some 0) ∧
    q16RatMassEnclosed s unitDen (w1 + w2)
      (lseFoldLoWith kLogAddFloorQ16 [some 0, some 0])
      (lseFoldHiWith kLogAddCeilQ16 [some 0, some 0])) ∧
  (∀ (s : Q16RatScale),
    ValidQ16RatLogAddScale s →
    ∀ (unitDen : Nat),
      0 < unitDen →
      ∀ (items : List (Nat × Option Int × Option Int)),
        (∀ item ∈ items, q16RatMassEnclosed s unitDen item.1 item.2.1 item.2.2) →
        let totalWeight := items.foldl (fun acc item => acc + item.1) 0
        let foldLo := lseFoldLoWith kLogAddFloorQ16 (items.map (fun item => item.2.1))
        let foldHi := lseFoldHiWith kLogAddCeilQ16 (items.map (fun item => item.2.2))
        q16RatMassEnclosed s unitDen totalWeight foldLo foldHi ∧
        lseFoldLoWith kLogAddFloorQ16 [] = none ∧
        lseFoldHiWith kLogAddCeilQ16 [] = none)

def stmt_34_posterior_odds_monotone : Prop :=
  ∀ (b W W' D D' : Nat),
    W ≤ W' → D' ≤ D →
    0 < W + D → 0 < W' + D' →
    W * (W' + D') ≤ W' * (W + D) ∧
    (acceptOddsBits b W D → acceptOddsBits b W' D') ∧
    (acceptOddsBits b W D → (1 + 2 ^ b) * D ≤ W + D)

def stmt_35_posterior_tail_conservative : Prop :=
  (∃ (s : Q16RatScale) (acc : Int),
    ValidQ16RatLogAddScale s ∧
    s.num 0 = s.den 0 ∧
    lseFoldHiWith kLogAddCeilQ16 [some 0, some 0, none] = some acc ∧
    Int.ofNat 1 * 65536 ≤ (131072 : Int) - acc ∧
    2 * s.den acc ≤ s.num acc * 1 ∧
    acceptOddsBits 1 4 2) ∧
  (∀ {L : Nat}
    (s : Q16RatScale),
    ValidQ16RatLogAddScale s →
    ∀ (unitDen b nullMass omittedMass : Nat)
      (candMass : Fin L → Nat)
      (w : Fin L),
      0 < unitDen →
      0 < nullMass + sumFinNat candMass + omittedMass →
      ∀ (winLo nullHi : Int)
        (rivalHi : Fin L → Option Int)
        (omittedHi : Option Int),
        s.num winLo * unitDen ≤ candMass w * s.den winLo →
        nullMass * s.den nullHi ≤ s.num nullHi * unitDen →
        (∀ j : Fin L, j ≠ w → q16RatMassEnclosed s unitDen (candMass j) none (rivalHi j)) →
        q16RatMassEnclosed s unitDen omittedMass none omittedHi →
        let rivals := (List.finRange L).filter (· != w)
        let D_exact := nullMass + rivals.foldl (fun acc j => acc + candMass j) 0 + omittedMass
        let denomHiList : List (Option Int) := (some nullHi) :: (rivals.map rivalHi ++ [omittedHi])
        ∃ acc : Int,
          lseFoldHiWith kLogAddCeilQ16 denomHiList = some acc ∧
          D_exact * s.den acc ≤ s.num acc * unitDen ∧
          (s.num winLo * s.den acc) * (candMass w + D_exact) ≤
            candMass w * (s.num winLo * s.den acc + s.num acc * s.den winLo) ∧
          (Int.ofNat b * 65536 ≤ winLo - acc →
            acceptOddsBits b (candMass w) D_exact ∧
            (1 + 2 ^ b) * D_exact ≤ candMass w + D_exact))

def stmt_36_forney_erasure_optimal : Prop :=
  ∀ {M : Nat} (b omittedMass : Nat)
    (candMass : Fin M → Nat) (w : Fin M),
    (∀ c : Fin M, candMass c ≤ candMass w) →
    0 < sumFinNat candMass + omittedMass →
    let T := sumFinNat candMass + omittedMass
    let W := candMass w
    let D := T - W
    let opt := forneyDecision b candMass omittedMass w
    (∀ act : Option (Fin M), forneyScaledLoss b T candMass opt ≤ forneyScaledLoss b T candMass act) ∧
    (2 ^ b * D < W → forneyScaledLoss b T candMass (some w) < forneyScaledLoss b T candMass none) ∧
    (W < 2 ^ b * D → ∀ c : Fin M, forneyScaledLoss b T candMass none < forneyScaledLoss b T candMass (some c))

def stmt_37_np_likelihood_optimal : Prop :=
  ∀ {N : Nat}
    (p0 p1 : Fin N → Nat)
    (cNum cDen : Nat),
    0 < cDen →
    ∀ (altTest : Fin N → Bool),
      npTestMass p0 altTest ≤ npTestMass p0 (npLrTest p0 p1 cNum cDen) →
      npTestMass p1 altTest ≤ npTestMass p1 (npLrTest p0 p1 cNum cDen)

def stmt_38_sign_mixture_null_mean : Prop :=
  ∀ {n M : Nat}
    (pDis qAgr : Fin n → Nat),
    (∀ i : Fin n, 0 < qAgr i + pDis i) →
    ∀ (tmpl : Fin M → BitVec n)
      (prior : Fin M → Nat)
      (priorDen : Nat),
      sumFinNat prior ≤ priorDen →
      let wordDen := signWordLrDen pDis qAgr
      (∀ c : BitVec n,
        sumFinNat (fun ω : Fin (2 ^ n) => signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) c) =
          2 ^ n * wordDen) ∧
      sumFinNat (fun ω : Fin (2 ^ n) =>
        sumFinNat (fun m : Fin M =>
          prior m * signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) (tmpl m))) ≤
        2 ^ n * (priorDen * wordDen)

def stmt_39_np_pfa_bound_log2 : Prop :=
  ∀ {L N : Nat} (F J sDen : Nat),
    L ≤ 2 ^ J →
    0 < sDen →
    ∀ (p0 : Fin N → Nat),
      0 < sumFinNat p0 →
      ∀ (stat scoreLo : Fin L → Fin N → Nat)
        (extraGate : Fin L → Fin N → Bool),
        (∀ (ℓ : Fin L) (ω : Fin N), scoreLo ℓ ω ≤ stat ℓ ω) →
        (∀ ℓ : Fin L, sumFinNat (fun ω => p0 ω * stat ℓ ω) ≤ sumFinNat p0 * sDen) →
        2 ^ F * npFalseAlarmMass p0 scoreLo extraGate F J sDen ≤ sumFinNat p0 ∧
        pfaBoundLog2 F = -Int.ofNat F

def stmt_40_joint_check_no_double_credit : Prop :=
  ∀ {U K : Nat}
    (mass : Fin K → Nat)
    (crcValid : Fin K → Bool)
    (foldCrc : Fin U → Fin K),
    (∀ u1 u2 : Fin U, foldCrc u1 = foldCrc u2 → u1 = u2) →
    (∀ u : Fin U, crcValid (foldCrc u) = true) →
    (∀ x : Fin K, crcValid x = true → ∃ u : Fin U, foldCrc u = x) →
    ∀ (w : Fin U),
      (∀ x : Fin K,
        condCheckOnce (condCheckOnce mass crcValid) crcValid x = condCheckOnce mass crcValid x) ∧
      sumFinNat (condCheckOnce (condCheckOnce mass crcValid) crcValid) =
        sumFinNat (condCheckOnce mass crcValid) ∧
      sumFinNat (fun u : Fin U => mass (foldCrc u)) =
        sumFinNat (condCheckOnce mass crcValid) ∧
      sumFinNat (condCheckOnce (fun _ : Fin K => 1) crcValid) = U ∧
      (let W_folded := mass (foldCrc w)
       let D_folded := sumFinNat (fun u : Fin U => mass (foldCrc u)) - W_folded
       let W_cond := condCheckOnce mass crcValid (foldCrc w)
       let D_cond := sumFinNat (condCheckOnce mass crcValid) - W_cond
       W_folded = W_cond ∧ D_folded = D_cond)

def stmt_41_decision_cell_posterior : Prop :=
  (∀ (c : CellDecisionMasses)
     (Q l u_m u_w pNum pDen F : Nat),
    0 < Q →
    0 < l →
    u_m + u_w < Q →
    0 < pDen →
    pDen * c.pi0 ≤ pNum * c.pi1 →
    2 ^ F * c.h0Accept ≤ c.h0Total →
    l * c.h1Total ≤ Q * c.h1EventT →
    Q * c.mOmitted ≤ u_m * c.h1EventT →
    Q * c.mListedLost ≤ u_w * c.h1EventT →
    let u := u_m + u_w
    c.wrongJointScaled * (2 ^ F * pDen * (Q - u) * l) ≤
      c.correctJointScaled * (2 ^ F * pDen * u * l + pNum * Q * Q)) ∧
  (∀ bit : Fin 16,
    (kPow2NegKCeilQ60 bit - 1) ^ (2 ^ (bit.val + 1)) < 2 * (2 ^ 60) ^ (2 ^ (bit.val + 1)) ∧
    2 * (2 ^ 60) ^ (2 ^ (bit.val + 1)) ≤ (kPow2NegKCeilQ60 bit) ^ (2 ^ (bit.val + 1))) ∧
  (∀ (c : CellDecisionMasses)
     (lLoQ48 u_m u_w uHiQ48 logH0H1Q16 F b : Nat),
    1 ≤ lLoQ48 →
    lLoQ48 ≤ 2 ^ 48 →
    u_m + u_w ≤ uHiQ48 →
    uHiQ48 < 2 ^ 48 →
    logH0H1Q16 ≤ 32 * 65536 →
    20 ≤ F →
    F ≤ 60 →
    c.pi0 ^ 65536 ≤ 2 ^ logH0H1Q16 * c.pi1 ^ 65536 →
    2 ^ F * c.h0Accept ≤ c.h0Total →
    lLoQ48 * c.h1Total ≤ 2 ^ 48 * c.h1EventT →
    2 ^ 48 * c.mOmitted ≤ u_m * c.h1EventT →
    2 ^ 48 * c.mListedLost ≤ u_w * c.h1EventT →
    let hInt := logH0H1Q16 >>> 16
    let hFrac := logH0H1Q16 &&& 0xFFFF
    let fracQ60 := exp2FracCeilQ60 hFrac
    let num96 := (2 ^ 48 - uHiQ48) * lLoQ48
    let den96 := uHiQ48 * lLoQ48 + cellNoiseTerm96 logH0H1Q16 F
    2 ^ 60 * c.pi0 ≤ (2 ^ hInt * fracQ60) * c.pi1 ∧
    c.wrongJointScaled * num96 ≤ c.correctJointScaled * den96 ∧
    (cellForneyPassQ96 lLoQ48 uHiQ48 logH0H1Q16 F b = true →
      2 ^ b * c.wrongJointScaled ≤ c.correctJointScaled))

def stmt_42_verified_commit_required : Prop :=
  ∀ (mem : CallerMemoryState VerifyOutcome)
    (staged : List (BitVec 8))
    (expectedProfile expectedGen : Nat)
    (vr : VerifyOutcome)
    (finalMem : CallerMemoryState VerifyOutcome),
    softFinishStep mem staged expectedProfile expectedGen vr = (OpStatus.ok, finalMem) →
    ∃ (ticket : VerifiedTicket) (w : Nat) (qRatio : Int),
      VerifiedTicket.issue? staged expectedProfile expectedGen vr = some ticket ∧
      finalMem.protectedPayload = staged ∧
      finalMem.protectedReport = vr ∧
      ticket.stagedBytes = staged ∧
      ticket.profileTag = expectedProfile ∧
      ticket.generation = expectedGen ∧
      vr.winner = some w ∧
      w < vr.candidateCount ∧
      vr.logPostRatio = some qRatio ∧
      vr.accepted = true ∧
      vr.h0Evaluated = true ∧
      vr.npPass = true ∧
      vr.forneyPass = true ∧
      vr.checksPass = true ∧
      vr.tailBound = true ∧
      vr.hasTie = false

/-! ### 6. `BobcatBounds/OSD.lean` (IDs `43..48`) -/

def stmt_43_mrip_transform_invertible : Prop :=
  ∀ {k n : Nat}
    (G : BinMat k n) (colOrder : List (Fin n)),
    ((∃ basis : Fin k → Fin n, binColsIndep G basis ∧ ∀ a : Fin k, basis a ∈ colOrder) →
      ∃ G' U Uinv sel, mripTransform G colOrder = some (G', U, Uinv, sel)) ∧
    (∀ G' U Uinv sel,
      mripTransform G colOrder = some (G', U, Uinv, sel) →
      ∃ hLen : sel.length = k,
        let selFn : Fin k → Fin n := fun m => sel[m.val]'(by rw [hLen]; exact m.isLt)
        binMatMul U G = G' ∧
        binMatMul U Uinv = binMatId k ∧
        binMatMul Uinv U = binMatId k ∧
        (∀ i m : Fin k, G' i (selFn m) = binMatId k i m) ∧
        binColsIndep G selFn ∧
        (∀ w : Fin n → Bool,
          (∃ u : Fin k → Bool, w = binVecMatMul u G) ↔
          (∃ v : Fin k → Bool, w = binVecMatMul v G')))

def stmt_44_mrip_weight_maximal : Prop :=
  ∀ {k n : Nat}
    (G : BinMat k n) (colOrder : List (Fin n)) (w : Fin n → Int),
    (∀ (i j : Fin colOrder.length), i.val ≤ j.val → w (colOrder[j]) ≤ w (colOrder[i])) →
    ∀ (G' : BinMat k n) (U Uinv : BinMat k k) (sel : List (Fin n)),
      mripTransform G colOrder = some (G', U, Uinv, sel) →
      ∀ (alt : Fin k → Fin n),
        binColsIndep G alt →
        (∀ a : Fin k, alt a ∈ colOrder) →
        ∃ hLen : sel.length = k,
          let selFn : Fin k → Fin n := fun m => sel[m.val]'(by rw [hLen]; exact m.isLt)
          sumFinInt (fun a => w (alt a)) ≤ sumFinInt (fun m => w (selFn m))

def stmt_45_osd_shell_complete : Prop :=
  ∀ (k n q : Nat) (G' : BinMat k n) (hard : Fin k → Bool),
    (osdGrayLists k q).length = natChoose k q ∧
    (osdGrayLists k q).Nodup ∧
    (∀ bs : List Bool, bs ∈ osdGrayLists k q ↔ (bs.length = k ∧ boolListWeight bs = q)) ∧
    (∀ delta : Fin k → Bool,
      binVecMatMul (fun i => xor (hard i) (delta i)) G' =
        fun j => xor (binVecMatMul hard G' j) (binVecMatMul delta G' j)) ∧
    (∀ (u : Fin k → Bool) (pivRow : Fin k) (j : Fin n),
      binVecMatMul (fun i => xor (u i) (i == pivRow)) G' j =
        xor (binVecMatMul u G' j) (G' pivRow j))

def stmt_46_osd_ml_stop_sufficient : Prop :=
  ∀ {k n : Nat}
    (G' : BinMat k n) (llrs : Fin n → Int) (piv : Fin k → Fin n),
    (∀ m1 m2 : Fin k, piv m1 = piv m2 → m1 = m2) →
    (∀ i m : Fin k, G' i (piv m) = (i == m)) →
    (∀ m1 m2 : Fin k, m1.val ≤ m2.val →
      (llrs (piv m1)).natAbs ≤ (llrs (piv m2)).natAbs) →
    ∀ (q : Nat) (hqk : q + 1 ≤ k),
      (∀ u : Fin k → Bool,
        q + 1 ≤ osdPivotDiffCount llrs piv u →
        osdStopThreshold llrs piv q hqk ≤ llrDisagreeVec llrs (binVecMatMul u G')) ∧
      (∀ uBest : Fin k → Bool,
        (∀ u : Fin k → Bool, osdPivotDiffCount llrs piv u ≤ q →
          llrDisagreeVec llrs (binVecMatMul uBest G') ≤ llrDisagreeVec llrs (binVecMatMul u G')) →
        llrDisagreeVec llrs (binVecMatMul uBest G') ≤ osdStopThreshold llrs piv q hqk →
        ∀ u : Fin k → Bool,
          llrDisagreeVec llrs (binVecMatMul uBest G') ≤ llrDisagreeVec llrs (binVecMatMul u G')) ∧
      (∀ uBest : Fin k → Bool,
        osdPivotDiffCount llrs piv uBest ≤ q →
        (∀ u : Fin k → Bool, osdPivotDiffCount llrs piv u ≤ q → u ≠ uBest →
          llrDisagreeVec llrs (binVecMatMul uBest G') < llrDisagreeVec llrs (binVecMatMul u G')) →
        llrDisagreeVec llrs (binVecMatMul uBest G') < osdStopThreshold llrs piv q hqk →
        ∀ u : Fin k → Bool, u ≠ uBest →
          llrDisagreeVec llrs (binVecMatMul uBest G') < llrDisagreeVec llrs (binVecMatMul u G'))

def stmt_47_ebch128_distance_22 : Prop :=
  kEbch128Gen64.getLsbD 63 = true ∧
  ebch128Cyclotomic63.length = 63 ∧
  ebch128Cyclotomic63.Nodup ∧
  (∀ e : Nat, 1 ≤ e → e ≤ 20 →
    e ∈ ebch128Cyclotomic63 ∧ bvEval7 kEbch128Gen64 (gf7Pow 0x02#7 e) = 0#7) ∧
  ebch128Encode 0#64 = 0#128 ∧
  (∀ a b : BitVec 64, ebch128Encode (a ^^^ b) = ebch128Encode a ^^^ ebch128Encode b) ∧
  (∀ a b : BitVec 64, ebch128Encode a = ebch128Encode b → a = b) ∧
  (∀ m : BitVec 64, bitVecPopcount (ebch128Encode m) % 2 = 0) ∧
  (∀ m : BitVec 64, m ≠ 0#64 → 22 ≤ bitVecPopcount (ebch128Encode m)) ∧
  kEbch128WitnessMsg ≠ 0#64 ∧
  ebch128Encode kEbch128WitnessMsg = kEbch128WitnessCw ∧
  bitVecPopcount kEbch128WitnessCw = 22

def stmt_48_restricted_erasure_exact : Prop :=
  (∀ {r n e : Nat} (H : BinMat r n) (erasures : Fin e → Fin n) (rhs : Fin r → Bool),
    binColsIndep H erasures →
    (∃ x : Fin e → Bool, binMatVecMul (fun i j => H i (erasures j)) x = rhs) →
    ∃ x : Fin e → Bool,
      binMatVecMul (fun i j => H i (erasures j)) x = rhs ∧
      (∀ y : Fin e → Bool, binMatVecMul (fun i j => H i (erasures j)) y = rhs → y = x)) ∧
  (∀ {r n e rE rH : Nat} (hrEH : rE ≤ rH) (hrHr : rH ≤ r)
    (H : BinMat r n) (R : BinMat r r) (erasures : Fin e → Fin n)
    (resPiv : Fin (rH - rE) → Fin n),
    (∀ (i : Fin r) (j : Fin e), rE ≤ i.val →
      binMatMul R (fun r' j' => H r' (erasures j')) i j = false) →
    (∀ (a b : Fin (rH - rE)),
      binMatMul R H ⟨rE + a.val, by omega⟩ (resPiv b) = (a == b)) →
    let Hres : BinMat (rH - rE) n :=
      fun a col => binMatMul R H ⟨rE + a.val, by omega⟩ col
    (∀ (a : Fin (rH - rE)) (j : Fin e), Hres a (erasures j) = false) ∧
    binColsIndep Hres resPiv) ∧
  (∀ (pos w : Nat) (_hw : w ≤ 24) (hEnd : pos + w ≤ 112),
    let HmodeS : BinMat 24 112 := fun r j => (modeSResidue j.val).testBit r.val
    let winCols : Fin w → Fin 112 := fun t => ⟨pos + t.val, by omega⟩
    binColsIndep HmodeS winCols)

/-! ### 7. `BobcatBounds/Trellis.lean` (IDs `49..53`) -/

def stmt_49_syndrome_cut_ml : Prop :=
  ∀ (cols : List Nat) (costFn : List Bool → Int),
    (∀ bits : List Bool,
      syndromeCutPathCheck [] cols 0 bits = true ↔
        (bits.length = cols.length ∧ directColsSyndrome cols bits = 0)) ∧
    (∃ bestBits : List Bool,
      syndromeCutPathCheck [] cols 0 bestBits = true ∧
      (∀ bits : List Bool,
        bits.length = cols.length → directColsSyndrome cols bits = 0 →
        costFn bestBits ≤ costFn bits)) ∧
    (∀ s : Nat, gf2InSpan cols s = true ↔ inColSpan cols s) ∧
    (∀ coeff : List Bool,
      coeff.length = gf2RankCols cols →
      directColsSyndrome (gf2BasisOfCols cols) coeff = 0 →
      ∀ c ∈ coeff, c = false) ∧
    (∀ i : Nat, i < cols.length →
      syndromeCutValidBranchesAt cols i =
        2 ^ (gf2RankCols (cols.take i) + 1 + gf2RankCols (cols.drop (i + 1)) - gf2RankCols cols)) ∧
    syndromeCutExecutedBranches cols =
      (List.range cols.length).foldl (fun acc i => acc + syndromeCutValidBranchesAt cols i) 0 ∧
    syndromeCutExecutedBranches kPocsag32PermutedCols = 21756 ∧
    syndromeCutExecutedBranches kBt15PermutedCols = 316 ∧
    syndromeCutInclusiveRankSum kPocsag32PermutedCols = 14972 ∧
    syndromeCutInclusiveRankSum kBt15PermutedCols = 220

def stmt_50_viterbi_list_partition : Prop :=
  ∀ {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initActive : Fin S → Option Int)
    (t0 steps : Nat),
    let dp0 : Fin S → Option (Int × Fin S × List Bool) := fun s =>
      match initActive s with
      | some v => some (v, s, [])
      | none => none
    AcyclicDpValid nextSt branchCost initActive t0 steps
      (trellisAcsRun nextSt branchCost t0 steps dp0) ∧
    (∀ (base : List Bool) (freeLen : Nat),
      freeLen ≤ base.length →
      (∀ cand : List Bool,
        inLastDevSubspace base freeLen cand ↔
          (cand = base ∨
           ∃ ch ∈ lastDevChildren base freeLen, inLastDevSubspace ch.1 ch.2 cand)) ∧
      (∀ ch ∈ lastDevChildren base freeLen, ¬inLastDevSubspace ch.1 ch.2 base) ∧
      (∀ (i j : Nat)
         (hi : i < (lastDevChildren base freeLen).length)
         (hj : j < (lastDevChildren base freeLen).length),
        i ≠ j →
        ∀ cand : List Bool,
          inLastDevSubspace ((lastDevChildren base freeLen)[i]'hi).1
                            ((lastDevChildren base freeLen)[i]'hi).2 cand →
          ¬inLastDevSubspace ((lastDevChildren base freeLen)[j]'hj).1
                             ((lastDevChildren base freeLen)[j]'hj).2 cand)) ∧
    (∀ (Node Path : Type) (cost : Node → Int) (subspace : Node → Path → Prop)
       (pathCost : Path → Int) (cap : Nat) (expand : Node → List Node),
      (∀ (item : Node) (frontier : List Node),
        frontier.length ≤ cap →
        frontier.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) →
        let ins := listFrontierInsert cost cap item frontier
        ins.length ≤ cap ∧
        ins.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) ∧
        (∀ y ∈ ins, y = item ∨ y ∈ frontier) ∧
        (∀ kept ∈ ins, ∀ evicted ∈ (listFrontierInsertAux cost item frontier).drop cap,
          cost kept ≤ cost evicted)) ∧
      (∀ roots : List Node,
        ListFrontierInv cost cap [] (listFrontierInsertMany cost cap [] roots)) ∧
      ((∀ cur : Node, ∀ ch ∈ expand cur, cost cur ≤ cost ch) →
        ∀ (popped frontier : List Node),
          ListFrontierInv cost cap popped frontier →
          let (popped', frontier') := listFrontierPopStep cost cap expand popped frontier
          ListFrontierInv cost cap popped' frontier' ∧
          ((∀ node ∈ frontier, ∀ q : Path, subspace node q → cost node ≤ pathCost q) →
            popped.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) ∧
            ∀ p ∈ popped, ∀ (q : Path) (node : Node),
              node ∈ frontier → subspace node q → cost p ≤ pathCost q)))

def stmt_51_wava_trace_closed : Prop :=
  (∀ (K : Nat) (bits : List Bool) (s0 : Nat),
    1 ≤ K - 1 →
    K - 1 ≤ bits.length →
    convRunStates K s0 bits = s0 →
    s0 = tailBitingInitState K bits ∧
    convRunStates K (tailBitingInitState K bits) bits = tailBitingInitState K bits) ∧
  (∀ {S : Nat} (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (initPot : Fin S → Int),
    let (passes, steps, passTables, _) := wavaRun4Passes nextSt branchCost T initPot
    kWavaMaxPasses = 4 ∧
    passes = 4 ∧
    steps = 4 * T ∧
    passTables.length = 4 ∧
    (∀ dpPass ∈ passTables, ∀ (s : Fin S) (c : Int) (orig : Fin S) (bits : List Bool) (tie : Bool),
      dpPass s = some (c, orig, bits, tie) →
      wavaStateClosed dpPass s = true →
      orig = s ∧ bits.length = T ∧ trellisEndState nextSt s bits = s)) ∧
  (∀ {S : Nat} (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (pot : Fin S → Int) (shift : Int) (dst : Fin S),
    wavaPassRunTie nextSt branchCost T (fun s => pot s - shift) dst =
      match wavaPassRunTie nextSt branchCost T pot dst with
      | none => none
      | some (c, orig, bits, tie) => some (c - shift, orig, bits, tie)) ∧
  (∀ {S : Nat} (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (pot : Fin S → Int) (mu : Int),
    (∀ s : Fin S, ∃ (orig : Fin S) (bits : List Bool) (tie : Bool),
      wavaPassRunTie nextSt branchCost T pot s = some (pot s + mu, orig, bits, tie)) →
    (∀ (s0 : Fin S) (bits : List Bool),
      bits.length = T →
      trellisEndState nextSt s0 bits = s0 →
      mu ≤ trellisPathCost nextSt branchCost 0 s0 bits) ∧
    (∀ (sStar : Fin S) (pStar : List Bool) (tieStar : Bool),
      wavaPassRunTie nextSt branchCost T pot sStar = some (pot sStar + mu, sStar, pStar, tieStar) →
      pStar.length = T ∧
      trellisEndState nextSt sStar pStar = sStar ∧
      trellisPathCost nextSt branchCost 0 sStar pStar = mu) ∧
    (∀ (rem : Nat),
      let (pExec, sExec, tables, finalPot) := wavaUnwrappedPasses nextSt branchCost T rem pot
      pExec = rem ∧
      sExec = rem * T ∧
      (∀ s : Fin S, finalPot s = pot s + Int.ofNat rem * mu) ∧
      (∀ dpPass ∈ tables, ∀ dst : Fin S,
        wavaStateClosed dpPass dst = wavaStateClosed (wavaPassRunTie nextSt branchCost T pot) dst ∧
        ∃ k : Nat,
          dpPass dst =
            match wavaPassRunTie nextSt branchCost T pot dst with
            | none => none
            | some (c, orig, bits, tie) => some (c + Int.ofNat k * mu, orig, bits, tie)))) ∧
  (∀ {S : Nat} (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (initPot : Fin S → Int),
    let (pShort, sShort, dpShort) := wavaRun2PassShortcut nextSt branchCost T initPot
    let (_, _, passTables, _) := wavaRun4Passes nextSt branchCost T initPot
    ((pShort = 2 ∧ sShort = 2 * T) ∨ (pShort = 4 ∧ sShort = 4 * T)) ∧
    ∃ dp4 : Fin S → Option (Int × Fin S × List Bool × Bool),
      passTables.getLast? = some dp4 ∧
      ∃ shift : Int, ∀ dst : Fin S,
        wavaStateClosed dp4 dst = wavaStateClosed dpShort dst ∧
        dp4 dst =
          match dpShort dst with
          | none => none
          | some (c, orig, bits, tie) => some (c + shift, orig, bits, tie))

def stmt_52_wava_fixed_point_sound : Prop :=
  (∀ {S : Nat}
     (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (dp0 : Fin S → Option (Int × Fin S × List Bool × Bool)) (dst : Fin S),
    dropAcsTie (trellisAcsRunTie nextSt branchCost 0 T dp0 dst) =
      trellisAcsRun nextSt branchCost 0 T (fun s => dropAcsTie (dp0 s)) dst) ∧
  (∀ {S : Nat}
     (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (sStart dst : Fin S)
     (cBest : Int) (orig : Fin S) (pBest : List Bool) (tie : Bool),
    trellisSingleSourceRunTie nextSt branchCost T sStart dst = some (cBest, orig, pBest, tie) →
    orig = sStart ∧
    pBest.length = T ∧
    trellisEndState nextSt sStart pBest = dst ∧
    cBest = trellisPathCost nextSt branchCost 0 sStart pBest ∧
    (∀ bits : List Bool,
      bits.length = T →
      trellisEndState nextSt sStart bits = dst →
      cBest ≤ trellisPathCost nextSt branchCost 0 sStart bits) ∧
    (tie = false ↔
      ∀ bits : List Bool,
        bits.length = T →
        trellisEndState nextSt sStart bits = dst →
        bits ≠ pBest →
        cBest < trellisPathCost nextSt branchCost 0 sStart bits) ∧
    (tie = true ↔
      ∃ pTwin : List Bool,
        pTwin.length = T ∧
        trellisEndState nextSt sStart pTwin = dst ∧
        pTwin ≠ pBest ∧
        trellisPathCost nextSt branchCost 0 sStart pTwin = cBest)) ∧
  (∀ {S : Nat}
     (nextSt : Fin S → Bool → Fin S)
     (branchCost : Nat → Fin S → Bool → Int)
     (T : Nat) (pass0Norm topDis : Int) (pass1End : Fin S → Int)
     (topSEnd : Fin S) (topBits : List Bool),
    (∀ (s : Fin S) (c : Int) (orig : Fin S) (p : List Bool) (tie : Bool),
      wavaPass0UnconstrainedTie nextSt branchCost T s = some (c, orig, p, tie) →
      c = pass0Norm + pass1End s) →
    (((∀ s : Fin S, 0 ≤ pass1End s) →
      (∃ (sMin : Fin S) (cMin : Int) (pMin : List Bool) (tieMin : Bool),
        pass1End sMin = 0 ∧
        wavaPass0UnconstrainedTie nextSt branchCost T sMin =
          some (cMin, sMin, pMin, tieMin) ∧
        trellisPathCost nextSt branchCost 0 topSEnd topBits ≤
          trellisPathCost nextSt branchCost 0 sMin pMin) →
      topBits.length = T →
      trellisEndState nextSt topSEnd topBits = topSEnd →
      trellisPathCost nextSt branchCost 0 topSEnd topBits = pass0Norm ∧
      ∀ (s0 : Fin S) (bits : List Bool),
        bits.length = T →
        trellisEndState nextSt s0 bits = s0 →
        trellisPathCost nextSt branchCost 0 topSEnd topBits ≤
          trellisPathCost nextSt branchCost 0 s0 bits) ∧
     (trellisSingleSourceRunTie nextSt branchCost T topSEnd topSEnd =
        some (topDis, topSEnd, topBits, false) →
      (∀ sOther : Fin S,
        sOther ≠ topSEnd →
        (wavaPass0UnconstrainedTie nextSt branchCost T sOther = none ∨
         topDis < pass0Norm + pass1End sOther) ∨
        (trellisSingleSourceRunTie nextSt branchCost T sOther sOther = none ∨
         ∃ (cO : Int) (oO : Fin S) (pO : List Bool) (tO : Bool),
           trellisSingleSourceRunTie nextSt branchCost T sOther sOther =
             some (cO, oO, pO, tO) ∧
           topDis < cO)) →
      topBits.length = T ∧
      trellisEndState nextSt topSEnd topBits = topSEnd ∧
      trellisPathCost nextSt branchCost 0 topSEnd topBits = topDis ∧
      ∀ (s0 : Fin S) (bits : List Bool),
        bits.length = T →
        trellisEndState nextSt s0 bits = s0 →
        (s0 ≠ topSEnd ∨ bits ≠ topBits) →
        topDis < trellisPathCost nextSt branchCost 0 s0 bits) ∧
     (topBits.length = T →
      trellisEndState nextSt topSEnd topBits = topSEnd →
      trellisPathCost nextSt branchCost 0 topSEnd topBits = topDis →
      ∀ (sTwin : Fin S) (bitsTwin : List Bool),
        bitsTwin.length = T →
        trellisEndState nextSt sTwin bitsTwin = sTwin →
        (sTwin ≠ topSEnd ∨ bitsTwin ≠ topBits) →
        trellisPathCost nextSt branchCost 0 sTwin bitsTwin ≤ topDis →
        (sTwin = topSEnd ∧
          ∃ (cBest : Int) (pBest : List Bool) (tie : Bool),
            trellisSingleSourceRunTie nextSt branchCost T topSEnd topSEnd =
              some (cBest, topSEnd, pBest, tie) ∧
            (cBest < topDis ∨ (cBest = topDis ∧ tie = true))) ∨
        (sTwin ≠ topSEnd ∧
          pass0Norm + pass1End sTwin ≤ topDis ∧
          ∃ (cO : Int) (pO : List Bool) (tO : Bool),
            trellisSingleSourceRunTie nextSt branchCost T sTwin sTwin =
              some (cO, sTwin, pO, tO) ∧
            cO ≤ topDis)))) ∧
  (∀ (m : Nat)
     (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
     (T : Nat),
    1 ≤ m →
    (∀ (sStart dst : Fin (2 ^ m)),
      let (endMetric, winRows) := convNativeForwardWin m branchCost T sStart
      let (origTb, bitsTb, tieTb) := convNativeTraceback m winRows dst
      winRows.length = T ∧
      (endMetric dst = none →
        trellisSingleSourceRunTie (convNextFin m) branchCost T sStart dst = none) ∧
      (∀ cBest : Int,
        endMetric dst = some cBest →
        origTb = sStart ∧
        trellisSingleSourceRunTie (convNextFin m) branchCost T sStart dst =
          some (cBest, sStart, bitsTb, tieTb))) ∧
    (∀ (pass0Norm topDis : Int) (pass1End : Fin (2 ^ m) → Int)
       (topSEnd : Fin (2 ^ m)) (topBits : List Bool),
      m ≤ T →
      topBits.length = T →
      trellisEndState (convNextFin m) topSEnd topBits = topSEnd →
      trellisPathCost (convNextFin m) branchCost 0 topSEnd topBits = topDis →
      (∀ (s : Fin (2 ^ m)) (c : Int) (orig : Fin (2 ^ m)) (p : List Bool) (tie : Bool),
        wavaPass0UnconstrainedTie (convNextFin m) branchCost T s = some (c, orig, p, tie) →
        c = pass0Norm + pass1End s) →
      ((∀ (sTwin : Fin (2 ^ m)) (bitsTwin : List Bool),
        bitsTwin.length = T →
        trellisEndState (convNextFin m) sTwin bitsTwin = sTwin →
        (sTwin ≠ topSEnd ∨ bitsTwin ≠ topBits) →
        trellisPathCost (convNextFin m) branchCost 0 sTwin bitsTwin ≤ topDis →
        (∀ (initCert : Bool),
          wavaPostPassCertified m branchCost T pass0Norm topDis pass1End topSEnd initCert = false) ∧
        ((∀ (s0 : Fin (2 ^ m)) (bits : List Bool),
            bits.length = T →
            trellisEndState (convNextFin m) s0 bits = s0 →
            topDis ≤ trellisPathCost (convNextFin m) branchCost 0 s0 bits) →
          wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd = true)) ∧
       ((∀ (s0 : Fin (2 ^ m)) (bits : List Bool),
          bits.length = T →
          trellisEndState (convNextFin m) s0 bits = s0 →
          topDis ≤ trellisPathCost (convNextFin m) branchCost 0 s0 bits) →
        wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd = true →
        (∃ (s1 s2 : Fin (2 ^ m)) (p1 p2 : List Bool),
          p1 ≠ p2 ∧
          p1.length = T ∧
          p2.length = T ∧
          trellisEndState (convNextFin m) s1 p1 = s1 ∧
          trellisEndState (convNextFin m) s2 p2 = s2 ∧
          trellisPathCost (convNextFin m) branchCost 0 s1 p1 = topDis ∧
          trellisPathCost (convNextFin m) branchCost 0 s2 p2 = topDis) ∧
        (∀ (mem : CallerMemoryState VerifyOutcome)
           (staged : List (BitVec 8)) (prof gen : Nat) (vr : VerifyOutcome),
          let vrTie := wavaApplyTieGate
            (wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd) vr
          vrTie.hasTie = true ∧
          vrTie.accepted = false ∧
          VerifiedTicket.issue? staged prof gen vrTie = none ∧
          (softFinishStep mem staged prof gen vrTie).1 = OpStatus.errRejectedUnverified)))))

def stmt_53_line_trellis_ml : Prop :=
  (∀ (l0 : Bool) (bits : List Bool),
    fm0DecodeHalfPairs l0 (fm0Encode l0 bits) = some bits) ∧
  (∀ (l0 : Bool) (pairs : List (Bool × Bool)) (bits : List Bool),
    fm0DecodeHalfPairs l0 pairs = some bits →
    fm0Encode l0 bits = pairs ∧ pairs.length = bits.length) ∧
  (∀ (l0 p0 : Bool) (bits : List Bool),
    millerDecodeHalfPairs l0 p0 (millerEncode l0 p0 bits) = some bits) ∧
  (∀ (l0 p0 : Bool) (pairs : List (Bool × Bool)) (bits : List Bool),
    millerDecodeHalfPairs l0 p0 pairs = some bits →
    millerEncode l0 p0 bits = pairs ∧ pairs.length = bits.length) ∧
  (∀ (l0 : Bool) (llrs : List (Int × Int)),
    let st0 : Fin 2 := if l0 then ⟨1, by decide⟩ else ⟨0, by decide⟩
    let dp0 : Fin 2 → Option (Int × Fin 2 × List Bool) :=
      fun s => if s == st0 then some (0, s, []) else none
    let dpF := trellisAcsRun fm0NextFin (fm0BranchCost llrs) 0 llrs.length dp0
    ∃ (cBest : Int) (pBest : List Bool),
      trellisBestTerminal dpF = some (cBest, st0, pBest) ∧
      pBest.length = llrs.length ∧
      cBest = halfSymbolDisagree llrs (fm0Encode l0 pBest) ∧
      (∀ bits : List Bool, bits.length = llrs.length →
        halfSymbolDisagree llrs (fm0Encode l0 pBest) ≤
          halfSymbolDisagree llrs (fm0Encode l0 bits))) ∧
  (∀ (l0 p0 : Bool) (llrs : List (Int × Int)),
    let st0 : Fin 4 :=
      ⟨(if l0 then 2 else 0) + (if p0 then 1 else 0), by cases l0 <;> cases p0 <;> decide⟩
    let dp0 : Fin 4 → Option (Int × Fin 4 × List Bool) :=
      fun s => if s == st0 then some (0, s, []) else none
    let dpF := trellisAcsRun millerNextFin (millerBranchCost llrs) 0 llrs.length dp0
    ∃ (cBest : Int) (pBest : List Bool),
      trellisBestTerminal dpF = some (cBest, st0, pBest) ∧
      pBest.length = llrs.length ∧
      cBest = halfSymbolDisagree llrs (millerEncode l0 p0 pBest) ∧
      (∀ bits : List Bool, bits.length = llrs.length →
        halfSymbolDisagree llrs (millerEncode l0 p0 pBest) ≤
          halfSymbolDisagree llrs (millerEncode l0 p0 bits)))

/-! ### 8. `BobcatBounds/HF.lean` (IDs `54..61`) -/

def stmt_54_ldpc_systematic_kernel : Prop :=
  (∀ {k m : Nat}
     (H_sys : BinMat m k) (H_par H_par_inv : BinMat m m)
     (perm permInv : Fin (k + m) → Fin (k + m)),
    binMatMul H_par H_par_inv = binMatId m →
    binMatMul H_par_inv H_par = binMatId m →
    (∀ j, permInv (perm j) = j) →
    (∀ j, perm (permInv j) = j) →
    let H := sysPermutedH H_sys H_par permInv
    let G := sysPermutedG H_sys H_par_inv permInv
    binColsIndep G (fun i : Fin k => perm ⟨i.val, Nat.lt_of_lt_of_le i.isLt (Nat.le_add_right k m)⟩) ∧
    binColsIndep H (fun s : Fin m => perm ⟨k + s.val, Nat.add_lt_add_left s.isLt k⟩) ∧
    binMatMul G (binMatTranspose H) = (fun _ _ => false) ∧
    (∀ u1 u2 : Fin k → Bool, binVecMatMul u1 G = binVecMatMul u2 G → u1 = u2) ∧
    (∀ c : Fin (k + m) → Bool,
      binMatVecMul H c = (fun _ => false) ↔ ∃ u : Fin k → Bool, c = binVecMatMul u G)) ∧
  (kLdpcParentSpecs.map LdpcParentSpec.graphId = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16] ∧
   (∀ s ∈ kLdpcParentSpecs,
     1 ≤ s.graphId ∧ s.graphId ≤ 16 ∧ 0 < s.u ∧ s.u ≤ s.k ∧ s.k < s.n ∧
     0 < s.scaleNum ∧ s.scaleNum < s.scaleDen ∧ s.maxOrder ≤ 3) ∧
   binMatMul kTc128Hpar kTc128HparInv = binMatId 64 ∧
   binMatMul kTc128HparInv kTc128Hpar = binMatId 64 ∧
   packRow64Msb (fun c : Fin 64 =>
     sysPermutedG kTc128Hsys kTc128HparInv id ⟨0, by decide⟩ ⟨64 + c.val, by omega⟩) =
     0x0e69166bef4c0bc2#64 ∧
   (∀ c : Fin 128 → Bool,
     binMatVecMul (sysPermutedH kTc128Hsys kTc128Hpar id) c = (fun _ => false) ↔
       ∃ u : Fin 64 → Bool, c = binVecMatMul u (sysPermutedG kTc128Hsys kTc128HparInv id))) ∧
  (kLdpcFreeDvSpecs.map LdpcFreeDvSpec.profileId = [17, 18, 19, 20, 21, 22] ∧
   (∀ f ∈ kLdpcFreeDvSpecs,
     ∃ p ∈ kLdpcParentSpecs,
       p.graphId = f.parentId ∧ 0 < f.u ∧ f.u ≤ f.sentSys ∧
       f.sentSys + f.fixedOnes = p.k ∧ f.wireN = f.sentSys + (p.n - p.k)) ∧
   (∀ (sentSys fixedOnes : Nat) (parityFn : List Bool → List Bool) (sysPrefix : List Bool),
     sysPrefix.length = sentSys →
     let tx := freeDvProjectEncode fixedOnes parityFn sysPrefix
     let restored := freeDvRestoreOnes fixedOnes tx.1 tx.2
     restored = (sysPrefix ++ List.replicate fixedOnes true,
                 parityFn (sysPrefix ++ List.replicate fixedOnes true)) ∧
     restored.1.take sentSys = sysPrefix) ∧
   (∀ (sentSys fixedOnes : Nat) (parityFn : List Bool → List Bool) (rxSys rxPar : List Bool),
     (rxSys.length = sentSys ∧ rxPar = parityFn (rxSys ++ List.replicate fixedOnes true)) ↔
       (∃ fullSys : List Bool,
         fullSys.length = sentSys + fixedOnes ∧
         fullSys.drop sentSys = List.replicate fixedOnes true ∧
         freeDvRestoreOnes fixedOnes rxSys rxPar = (fullSys, parityFn fullSys) ∧
         freeDvProjectEncode fixedOnes parityFn (fullSys.take sentSys) = (rxSys, rxPar))))

def stmt_55_minsum_layer_bounded : Prop :=
  (∀ {d : Nat} (_hd : 2 ≤ d) (scaleNum scaleDen : Nat)
     (extrinsics : Fin d → Int) (edge : Fin d),
    minSumTwoMinEdge scaleNum scaleDen extrinsics edge =
      minSumExplicitEdge scaleNum scaleDen extrinsics edge) ∧
  (∀ {d : Nat} (_hd : 2 ≤ d) (scaleNum scaleDen : Nat)
     (diffs : Fin d → Int) (edge : Fin d),
    scaleNum ≤ scaleDen →
    0 < scaleDen →
    (-127 ≤ minSumClampedLayerEdge scaleNum scaleDen diffs edge ∧
     minSumClampedLayerEdge scaleNum scaleDen diffs edge ≤ 127) ∧
    ((∀ j : Fin d, -127 ≤ diffs j ∧ diffs j ≤ 127) →
      minSumClampedLayerEdge scaleNum scaleDen diffs edge =
        minSumTwoMinEdge scaleNum scaleDen diffs edge ∧
      -127 ≤ minSumTwoMinEdge scaleNum scaleDen diffs edge ∧
      minSumTwoMinEdge scaleNum scaleDen diffs edge ≤ 127)) ∧
  (∀ {deg : Nat} (chLlr : Int) (msgs : Fin deg → Int) (e : Fin deg) (newMsg : Int),
    (∀ j : Fin deg, -127 ≤ msgs j ∧ msgs j ≤ 127) →
    -127 ≤ newMsg ∧ newMsg ≤ 127 →
    let total := chLlr + sumFinInt msgs
    let diff := total - msgs e
    let msgs' : Fin deg → Int := fun j => if j == e then newMsg else msgs j
    let total' := diff + newMsg
    total' = chLlr + sumFinInt msgs' ∧
    chLlr - 127 * Int.ofNat deg ≤ total' ∧
    total' ≤ chLlr + 127 * Int.ofNat deg ∧
    (ValidLdpcChannelPin chLlr →
      (deg ≤ 16 → -18416 ≤ diff ∧ diff ≤ 2159 ∧ -18416 ≤ total' ∧ total' ≤ 2159) ∧
      (deg ≤ 54 → -23242 ≤ diff ∧ diff ≤ 6985 ∧ -23242 ≤ total' ∧ total' ≤ 6985) ∧
      (deg ≤ 129 → -32768 ≤ diff ∧ diff ≤ 32767 ∧ -32768 ≤ total' ∧ total' ≤ 32767)) ∧
    ((-16384 ≤ chLlr ∧ chLlr ≤ 16384) →
      (deg ≤ 16 → -18416 ≤ total' ∧ total' ≤ 18416) ∧
      (deg ≤ 129 → -32768 ≤ diff ∧ diff ≤ 32767 ∧ -32768 ≤ total' ∧ total' ≤ 32767))) ∧
  (∀ {m n : Nat}
     (H : BinMat m n)
     (llrs : Fin n → Int)
     (cHat c' : Fin n → Bool),
    let d : Fin n → Bool := fun j => xor (c' j) (cHat j)
    Int.ofNat (ldpcDualPotential 0 (ldpcDualInitErr llrs cHat) (ldpcDualInitClean llrs cHat) d) =
      llrDisagreeVec llrs c' ∧
    (∀ (c : Fin n → Bool),
      (∀ r1 r2 : Fin m,
        binDot (fun j => H r1 j) c = false →
        binDot (fun j => H r2 j) c = false →
        binDot (fun j => xor (H r1 j) (H r2 j)) c = false) ∧
      (∀ r1 r2 r3 : Fin m,
        binDot (fun j => H r1 j) c = false →
        binDot (fun j => H r2 j) c = false →
        binDot (fun j => H r3 j) c = false →
        binDot (fun j => xor (xor (H r1 j) (H r2 j)) (H r3 j)) c = false) ∧
      (∀ rows : List (Fin m),
        (∀ r ∈ rows, binDot (fun j => H r j) c = false) →
        binDot (binRowListXor H rows) c = false)) ∧
    (binMatVecMul H cHat = (fun _ => false) →
     binMatVecMul H c' = (fun _ => false) →
     (∀ r : Fin m, binDot (fun j => H r j) d = false) ∧
     (∀ r1 r2 : Fin m, binDot (fun j => xor (H r1 j) (H r2 j)) d = false) ∧
     (∀ r1 r2 r3 : Fin m, binDot (fun j => xor (xor (H r1 j) (H r2 j)) (H r3 j)) d = false) ∧
     (∀ rows : List (Fin m), binDot (binRowListXor H rows) d = false) ∧
     (∀ (S txMask : Fin n → Bool),
       binDot S d = false →
       (∀ j : Fin n, txMask j = false → c' j = cHat j) →
       binDot (fun j => S j && txMask j) d = false) ∧
     (∀ (r1 r2 r3 : Fin m) (txMask : Fin n → Bool),
       (∀ j : Fin n, txMask j = false → c' j = cHat j) →
       let S3 : Fin n → Bool :=
         fun j => xor (xor (H r1 j && txMask j) (H r2 j && txMask j)) (H r3 j && txMask j)
       binDot S3 d = false ∧
       ∀ (e : Fin n) (dualFloor α : Nat) (errRem cleanRem : Fin n → Nat),
         S3 e = true →
         (∀ v : Fin n, S3 v = true → v ≠ e → errRem v = 0) →
         α ≤ errRem e →
         (∀ v : Fin n, S3 v = true → v ≠ e → α ≤ cleanRem v) →
         Int.ofNat (ldpcDualPotential dualFloor errRem cleanRem d) ≤ llrDisagreeVec llrs c' →
         Int.ofNat (dualFloor + α) ≤ llrDisagreeVec llrs c' ∧
         Int.ofNat (ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
           (ldpcDualStepClean S3 e α cleanRem) d) ≤ llrDisagreeVec llrs c')) ∧
    (∀ (S : Fin n → Bool) (e : Fin n) (dualFloor α : Nat) (errRem cleanRem : Fin n → Nat),
      S e = true →
      binDot S d = false →
      (∀ v : Fin n, S v = true → v ≠ e → errRem v = 0) →
      α ≤ errRem e →
      (∀ v : Fin n, S v = true → v ≠ e → α ≤ cleanRem v) →
      (d e = true → ∃ v : Fin n, S v = true ∧ v ≠ e ∧ d v = true) ∧
      ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
        (ldpcDualStepClean S e α cleanRem) d ≤
        ldpcDualPotential dualFloor errRem cleanRem d ∧
      (Int.ofNat (ldpcDualPotential dualFloor errRem cleanRem d) ≤ llrDisagreeVec llrs c' →
        Int.ofNat (dualFloor + α) ≤ llrDisagreeVec llrs c' ∧
        Int.ofNat (ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
          (ldpcDualStepClean S e α cleanRem) d) ≤ llrDisagreeVec llrs c')))

def stmt_56_qrn_bounded_odd_monotone : Prop :=
  ∀ (pilots vFloor vNom rMed : Nat),
    0 < vFloor →
    let v := qrnVarianceFromMedian pilots vFloor rMed
    let f := qrnToneLlr pilots vFloor vNom rMed
    0 < qrnPilotScaleQ20 pilots ∧
    (4 * v > 81 * vNom → ∀ y : Int, f y = 0) ∧
    (∀ y : Int, -4096 ≤ f y ∧ f y ≤ 4096) ∧
    (∀ y : Int, f (-y) = -(f y)) ∧
    (∀ y1 y2 : Int, y1 ≤ y2 → f y1 ≤ f y2)

def stmt_57_qc_systematic_unique : Prop :=
  ∀ (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u : Fin 8 → Nat → Bool),
    (∀ (r : Fin 24) (t : Nat),
      varaCheckSyndrome shifts Z u (varaEncodeParity shifts Z u) r t = false) ∧
    (0 < Z →
      ∀ p' : Fin 24 → Nat → Bool,
        (∀ (r : Fin 24) (t : Nat), t < Z → varaCheckSyndrome shifts Z u p' r t = false) →
        ∀ (r : Fin 24) (t : Nat), t < Z → p' r t = varaEncodeParity shifts Z u r t)

def stmt_58_qc_lifts_no_four_cycles : Prop :=
  ∀ (i : Fin 5),
    let Z := kVaraLiftZ i
    let r7 : Fin 24 := kVaraParityRowOrder ⟨0, by decide⟩
    (∀ (r1 r2 : Fin 24) (t1 t2 : Fin Z) (vertex_1 vertex_2 : Fin (32 * Z)),
      (r1 ≠ r2 ∨ t1 ≠ t2) →
      vertex_1 ≠ vertex_2 →
      varaCheckIncidence kVaraQcShifts Z r1 t1 vertex_1 = true →
      varaCheckIncidence kVaraQcShifts Z r1 t1 vertex_2 = true →
      varaCheckIncidence kVaraQcShifts Z r2 t2 vertex_1 = true →
      varaCheckIncidence kVaraQcShifts Z r2 t2 vertex_2 = false) ∧
    (∀ (b : Fin 8) (idx : Fin Z),
      varaBlockWeight Z (varaEncodeParity kVaraQcShifts Z (varaSysUnit b idx.val) r7) = 3) ∧
    (∀ (b1 b2 : Fin 8) (idx1 idx2 : Fin Z),
      (∀ t < Z,
        varaEncodeParity kVaraQcShifts Z (varaSysUnit b1 idx1.val) r7 t =
        varaEncodeParity kVaraQcShifts Z (varaSysUnit b2 idx2.val) r7 t) →
      b1 = b2 ∧ idx1 = idx2) ∧
    (∀ u : Fin 8 → Nat → Bool,
      0 < varaSysWeight Z u →
      4 ≤ varaSysWeight Z u + varaBlockWeight Z (varaEncodeParity kVaraQcShifts Z u r7))

def stmt_59_ir_prefix_nested : Prop :=
  ((∀ r : Fin 24, kVaraParityRowOrder (kVaraParityRowOrder r) = r) ∧
   (∀ a b : Fin 24, kVaraParityRowOrder a = kVaraParityRowOrder b → a = b) ∧
   (∀ y : Fin 24, ∃ x : Fin 24, kVaraParityRowOrder x = y)) ∧
  (∀ i : Fin 5,
    let k := kVaraLiftK i
    (∀ q : Fin 5, varaParityLenD k q = kVaraPinnedParityTable i q) ∧
    (0 < varaParityLenD k ⟨0, by decide⟩ ∧
     varaParityLenD k ⟨0, by decide⟩ < varaParityLenD k ⟨1, by decide⟩ ∧
     varaParityLenD k ⟨1, by decide⟩ < varaParityLenD k ⟨2, by decide⟩ ∧
     varaParityLenD k ⟨2, by decide⟩ < varaParityLenD k ⟨3, by decide⟩ ∧
     varaParityLenD k ⟨3, by decide⟩ < varaParityLenD k ⟨4, by decide⟩ ∧
     varaParityLenD k ⟨4, by decide⟩ = 3 * k) ∧
    (∀ (q : Fin 5),
      (∀ rv : Nat, rv ≤ 4 - q.val →
        (varaRvParityInterval k q.val rv).1 < (varaRvParityInterval k q.val rv).2 ∧
        (varaRvParityInterval k q.val rv).2 ≤ 3 * k) ∧
      (varaRvParityInterval k q.val 0).1 = 0 ∧
      (varaRvParityInterval k q.val (4 - q.val)).2 = 3 * k ∧
      (∀ rv : Nat, rv < 4 - q.val →
        (varaRvParityInterval k q.val rv).2 = (varaRvParityInterval k q.val (rv + 1)).1) ∧
      (∀ rv1 rv2 : Nat, rv1 < rv2 → rv2 ≤ 4 - q.val →
        (varaRvParityInterval k q.val rv1).2 ≤ (varaRvParityInterval k q.val rv2).1)) ∧
    (varaRvSysInterval k 0 = (0, k) ∧
     (varaRvSysInterval k 1).1 = 0 ∧
     (varaRvSysInterval k 4).2 = k ∧
     (∀ rv : Nat, 1 ≤ rv → rv ≤ 4 →
       (varaRvSysInterval k rv).1 < (varaRvSysInterval k rv).2 ∧
       (varaRvSysInterval k rv).2 ≤ k) ∧
     (∀ rv : Nat, 1 ≤ rv → rv < 4 →
       (varaRvSysInterval k rv).2 = (varaRvSysInterval k (rv + 1)).1)))

def stmt_60_harq_merge_likelihood : Prop :=
  ∀ {motherLen : Nat}
    (session sequence k rate looksBudget : Nat)
    (st : HarqCombineState motherLen)
    (allObs : List (Fin motherLen × Int))
    (allNorms : List Int),
    HarqReachable session sequence k rate looksBudget st allObs allNorms →
    motherLen = 4 * k ∧
    varaValidK k = true ∧
    st.k = k ∧
    (∀ idx : Fin motherLen, st.visits idx ≤ (if idx.val < k then 8 else 4)) ∧
    (∀ idx : Fin motherLen, -262136 ≤ st.sumQ8 idx ∧ st.sumQ8 idx ≤ 262136) ∧
    (∀ idx : Fin motherLen,
      st.sumQ8 idx = allObs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) 0) ∧
    (∀ idx : Fin motherLen,
      st.visits idx = allObs.foldl (fun acc (j, _) => if j == idx then acc + 1 else acc) 0) ∧
    st.totalAbsQ8 = allObs.foldl (fun acc (_, x) => acc + Int.ofNat x.natAbs) 0 ∧
    st.normOffsetQ16 = allNorms.foldl (· + ·) 0 ∧
    (∀ cand : Fin motherLen → Bool,
      st.totalAbsQ8 - sumFinInt (fun idx => if cand idx then -(st.sumQ8 idx) else st.sumQ8 idx) =
        2 * allObs.foldl (fun acc (idx, x) => acc + llrBitDisagree x (cand idx)) 0)

def stmt_61_harq_replay_no_change : Prop :=
  ∀ {motherLen : Nat}
    (st : HarqCombineState motherLen)
    (inp : HarqRoundInput motherLen),
    ((harqCombineStep st inp).1 ≠ HarqStatus.ok → (harqCombineStep st inp).2 = st) ∧
    (inp.kind ≠ 0 → harqCombineStep st inp = (HarqStatus.errInvalidArg, st)) ∧
    (inp.kind = 0 →
      (inp.session ≠ st.session ∨ inp.sequence ≠ st.sequence ∨
       inp.k ≠ st.k ∨ inp.rate ≠ st.rate ∨
       motherLen ≠ 4 * st.k ∨ varaValidK st.k = false ∨ ¬(st.rate ≤ 4)) →
      harqCombineStep st inp = (HarqStatus.errBadState, st)) ∧
    (inp.kind = 0 →
      inp.session = st.session → inp.sequence = st.sequence →
      inp.k = st.k → inp.rate = st.rate →
      motherLen = 4 * st.k → varaValidK st.k = true → st.rate ≤ 4 →
      ¬(inp.rv ≤ 4 - st.rate ∧ inp.rep ≤ 3) →
      harqCombineStep st inp = (HarqStatus.errInvalidArg, st)) ∧
    (∀ lastRv lastRep : Nat,
      inp.kind = 0 →
      inp.session = st.session → inp.sequence = st.sequence →
      inp.k = st.k → inp.rate = st.rate →
      motherLen = 4 * st.k → varaValidK st.k = true → st.rate ≤ 4 →
      inp.rv ≤ 4 - st.rate → inp.rep ≤ 3 →
      st.lastRound = some (lastRv, lastRep) →
      ((st.seenMask &&& (1 <<< (inp.rv * 4 + inp.rep))) ≠ 0 →
        harqCombineStep st inp = (HarqStatus.errDuplicate, st)) ∧
      ((st.seenMask &&& (1 <<< (inp.rv * 4 + inp.rep))) = 0 →
        ¬((inp.rv = lastRv ∧ inp.rep = lastRep + 1) ∨ (inp.rv = lastRv + 1 ∧ inp.rep = 0)) →
        harqCombineStep st inp = (HarqStatus.errBadState, st))) ∧
    (inp.kind = 0 →
      inp.session = st.session → inp.sequence = st.sequence →
      inp.k = st.k → inp.rate = st.rate →
      motherLen = 4 * st.k → varaValidK st.k = true → st.rate ≤ 4 →
      inp.rv ≤ 4 - st.rate → inp.rep ≤ 3 →
      st.lastRound = none → (inp.rv ≠ 0 ∨ inp.rep ≠ 0) →
      harqCombineStep st inp = (HarqStatus.errBadState, st)) ∧
    (inp.kind = 0 →
      inp.session = st.session → inp.sequence = st.sequence →
      inp.k = st.k → inp.rate = st.rate →
      motherLen = 4 * st.k → varaValidK st.k = true → st.rate ≤ 4 →
      harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep = HarqStatus.ok →
      ((inp.obs.map (fun p => p.1.val) ≠ varaRvExpectedCoords st.k st.rate inp.rv →
         harqCombineStep st inp = (HarqStatus.errInvalidArg, st)) ∧
       (inp.obs.map (fun p => p.1.val) = varaRvExpectedCoords st.k st.rate inp.rv →
         (¬(((if st.k == 128 then 8 else 4) * (5 - st.rate)) ≤ st.looksBudget) ∨
          inp.looks ≠ st.looksBudget) →
         harqCombineStep st inp = (HarqStatus.errCalibration, st)) ∧
       (inp.obs.map (fun p => p.1.val) = varaRvExpectedCoords st.k st.rate inp.rv →
         ((if st.k == 128 then 8 else 4) * (5 - st.rate)) ≤ st.looksBudget →
         inp.looks = st.looksBudget →
         (∀ p ∈ inp.obs, -32767 ≤ p.2 ∧ p.2 ≤ 32767) →
         (∃ p ∈ inp.obs, ¬(st.visits p.1 + 1 ≤ (if p.1.val < st.k then 8 else 4))) →
         harqCombineStep st inp = (HarqStatus.errBadState, st))))

/-! ### 9. `BobcatBounds/Commit.lean` (IDs `62..64`) -/

def stmt_62_failure_no_store : Prop :=
  ∀ {Report : Type}
    (initMem : CallerMemoryState Report)
    (stageInScratch : List (BitVec 8) → (OpStatus × List (BitVec 8) × Option (List (BitVec 8) × Report)))
    (memSoft : CallerMemoryState VerifyOutcome)
    (staged : List (BitVec 8)) (prof gen : Nat) (vr : VerifyOutcome),
    (let (st, finalMem) := runPublicOp initMem stageInScratch
     st ≠ OpStatus.ok →
       finalMem.protectedPayload = initMem.protectedPayload ∧
       finalMem.protectedReport = initMem.protectedReport ∧
       finalMem.protectedStoreTrace = initMem.protectedStoreTrace) ∧
    (let (stSoft, finalSoft) := softFinishStep memSoft staged prof gen vr
     stSoft ≠ OpStatus.ok →
       finalSoft.protectedPayload = memSoft.protectedPayload ∧
       finalSoft.protectedReport = memSoft.protectedReport ∧
       finalSoft.protectedStoreTrace = memSoft.protectedStoreTrace) ∧
    (∀ (slot : VerifiedTicketSlot)
       (dstPayloadPtr : Option Nat) (dstBuf : List (BitVec 8))
       (dstReportPtr : Option Nat) (dstRep : VerifyOutcome)
       (expectedStagedPtr : Option Nat) (stagedBytesAtPtr : List (BitVec 8))
       (exactBytes expectedProfile expectedGen : Nat) (stagedRep : VerifyOutcome),
      let (cst, slotOut, dstBufOut, dstRepOut) :=
        slot.commitSoft dstPayloadPtr dstBuf dstReportPtr dstRep
          expectedStagedPtr stagedBytesAtPtr exactBytes expectedProfile expectedGen stagedRep
      cst ≠ OpStatus.ok →
        slotOut = slot ∧ dstBufOut = dstBuf ∧ dstRepOut = dstRep) ∧
    (∀ {B : Nat} (layout : BatchBufferLayout B)
       (initBatch : BatchCallerState B) (newScratch : List (BitVec 8))
       (exactBytes profileTag : Nat) (words : Fin B → Rs1bStagedWord),
      let (stBatch, ticketsOut, finalBatch) :=
        rs1bSoftBatchExec layout initBatch newScratch exactBytes profileTag words
      stBatch ≠ OpStatus.ok →
        (∀ j : Fin B, ticketsOut j = (words j).ticketSlot) ∧
        (∀ j : Fin B, finalBatch.outputs j = initBatch.outputs j) ∧
        (∀ j : Fin B, finalBatch.reports j = initBatch.reports j))

def stmt_63_batch_commit_atomic : Prop :=
  (∀ {B : Nat} {HardValid : List (BitVec 8) → Prop}
     (init : BatchCallerState B)
     (newScratch : List (BitVec 8))
     (stagedLanes : Fin B → Option (StagedLaneProof HardValid)),
    let (st, finalState) := runAtomicBatch init newScratch stagedLanes
    ((∃ i : Fin B, stagedLanes i = none) →
      st ≠ OpStatus.ok ∧
      (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
      (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
    (st = OpStatus.ok →
      ∀ j : Fin B, ∃ lp : StagedLaneProof HardValid,
        stagedLanes j = some lp ∧
        finalState.outputs j = writeDeclaredPrefix (init.outputs j) lp.payload ∧
        (finalState.outputs j).take lp.payload.length = lp.payload ∧
        (finalState.outputs j).drop lp.payload.length = (init.outputs j).drop lp.payload.length ∧
        finalState.reports j = lp.report ∧
        (HardValid lp.payload ∨
          (lp.report.accepted = true ∧
           lp.report.h0Evaluated = true ∧
           lp.report.npPass = true ∧
           lp.report.forneyPass = true ∧
           lp.report.checksPass = true ∧
           lp.report.tailBound = true ∧
           lp.report.hasTie = false)))) ∧
  (∀ (stagedPtr : Option Nat) (exactBytes profileTag generation : Nat) (vr : VerifyOutcome),
    ((VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr).1 = true ↔
      (vr.accepted = true ∧
       (∃ w : Nat, vr.winner = some w ∧ w < vr.candidateCount) ∧
       vr.logPostRatio.isSome = true ∧
       vr.hasTie = false ∧
       vr.h0Evaluated = true ∧
       vr.npPass = true ∧
       vr.forneyPass = true ∧
       vr.checksPass = true ∧
       vr.tailBound = true ∧
       (0 < exactBytes → stagedPtr.isSome = true))) ∧
    (∀ slot : VerifiedTicketSlot,
      VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr = (true, slot) →
      slot.issued = true ∧
      slot.consumed = false ∧
      slot.stagedPtr = stagedPtr ∧
      slot.stagedByteLen = exactBytes ∧
      slot.profileTag = profileTag ∧
      slot.generation = generation ∧
      vr.winner = some slot.winnerIdx) ∧
    (∀ slot : VerifiedTicketSlot,
      VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr = (false, slot) →
      slot.issued = false ∧ slot.consumed = false)) ∧
  (∀ (slot : VerifiedTicketSlot)
     (dstPayloadPtr : Option Nat) (dstBufLen : Nat)
     (expectedStagedPtr : Option Nat)
     (exactBytes expectedProfile expectedGen : Nat)
     (stagedRep : VerifyOutcome) (dstReportPtr : Option Nat),
    slot.validateSoft dstPayloadPtr dstBufLen expectedStagedPtr exactBytes
      expectedProfile expectedGen stagedRep dstReportPtr = OpStatus.ok ↔
    (slot.issued = true ∧
     slot.consumed = false ∧
     dstReportPtr.isSome = true ∧
     (0 < exactBytes → dstPayloadPtr.isSome = true ∧ exactBytes ≤ dstBufLen) ∧
     slot.stagedPtr = expectedStagedPtr ∧
     slot.stagedByteLen = exactBytes ∧
     slot.profileTag = expectedProfile ∧
     slot.generation = expectedGen ∧
     stagedRep.accepted = true ∧
     stagedRep.winner = some slot.winnerIdx ∧
     stagedRep.hasTie = false ∧
     stagedRep.h0Evaluated = true ∧
     stagedRep.npPass = true ∧
     stagedRep.forneyPass = true ∧
     stagedRep.checksPass = true ∧
     stagedRep.tailBound = true)) ∧
  (∀ {B : Nat}
     (layout : BatchBufferLayout B)
     (init : BatchCallerState B)
     (newScratch : List (BitVec 8))
     (exactBytes profileTag : Nat),
    (∀ (words : Fin B → Rs1bStagedWord),
      let (st, finalTickets, finalState) :=
        rs1bSoftBatchExec layout init newScratch exactBytes profileTag words
      ((∃ i : Fin B,
          (words i).status ≠ OpStatus.ok ∨
          (words i).ticketSlot.validateSoft
            (layout.dstPayloadPtr i) (init.outputs i).length
            (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
            (words i).stagedRep (layout.dstReportPtr i) ≠
            OpStatus.ok) →
        st ≠ OpStatus.ok ∧
        (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
        (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
      ((∀ i : Fin B,
          (words i).status = OpStatus.ok ∧
          (words i).ticketSlot.validateSoft
            (layout.dstPayloadPtr i) (init.outputs i).length
            (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
            (words i).stagedRep (layout.dstReportPtr i) =
            OpStatus.ok) →
        st = OpStatus.ok ∧
        (∀ j : Fin B,
          (finalTickets j).consumed = true ∧
          (finalTickets j).validateSoft
            (layout.dstPayloadPtr j) (finalState.outputs j).length
            (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
            (words j).stagedRep (layout.dstReportPtr j) ≠
            OpStatus.ok ∧
          (words j).ticketSlot.stagedPtr = layout.stagedPtr j ∧
          (words j).ticketSlot.stagedByteLen = exactBytes ∧
          (words j).ticketSlot.profileTag = profileTag ∧
          (words j).ticketSlot.generation = j.val + 1 ∧
          finalState.outputs j =
            writeDeclaredPrefix (init.outputs j) ((words j).stagedCw.take exactBytes) ∧
          finalState.reports j = (words j).stagedRep))) ∧
    (∀ (rawWords : Fin B → Rs1bRawWord) (words : Fin B → Rs1bStagedWord),
      rs1bPrepareBatchCommits layout init exactBytes profileTag rawWords = (OpStatus.ok, words) →
      (∀ i : Fin B,
        (layout.dstReportPtr i).isSome = true ∧
        (∀ j : Fin B, i ≠ j → layout.dstReportPtr i ≠ layout.dstReportPtr j) ∧
        exactBytes ≤ (init.outputs i).length ∧
        (0 < exactBytes →
          (layout.dstPayloadPtr i).isSome = true ∧
          (layout.stagedPtr i).isSome = true ∧
          ∀ j : Fin B,
            layout.dstPayloadPtr i ≠ layout.stagedPtr j ∧
            (i ≠ j → layout.dstPayloadPtr i ≠ layout.dstPayloadPtr j))) ∧
      (let (stExec, finalTickets, finalState) :=
         rs1bSoftBatchExec layout init newScratch exactBytes profileTag words
       stExec = OpStatus.ok ∧
       (∃ softLanes : Fin B → Option (StagedLaneProof (fun _ => False)),
         (∀ j : Fin B, (softLanes j).isSome = true) ∧
         runAtomicBatch init newScratch softLanes = (OpStatus.ok, finalState)) ∧
       (∀ j : Fin B,
         (finalTickets j).consumed = true ∧
         (finalTickets j).validateSoft
           (layout.dstPayloadPtr j) (finalState.outputs j).length
           (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
           (words j).stagedRep (layout.dstReportPtr j) ≠
           OpStatus.ok ∧
         (words j).stagedCw.length = exactBytes ∧
         exactBytes ≤ (init.outputs j).length ∧
         finalState.outputs j = writeDeclaredPrefix (init.outputs j) (words j).stagedCw ∧
         (finalState.outputs j).take exactBytes = (words j).stagedCw ∧
         (finalState.outputs j).drop exactBytes = (init.outputs j).drop exactBytes ∧
         finalState.reports j = (words j).stagedRep ∧
         (∃ w : Nat, (words j).stagedRep.winner = some w ∧ w < (words j).stagedRep.candidateCount) ∧
         (words j).stagedRep.logPostRatio.isSome = true ∧
         (words j).stagedRep.accepted = true ∧
         (words j).stagedRep.h0Evaluated = true ∧
         (words j).stagedRep.npPass = true ∧
         (words j).stagedRep.forneyPass = true ∧
         (words j).stagedRep.checksPass = true ∧
         (words j).stagedRep.tailBound = true ∧
         (words j).stagedRep.hasTie = false))))

/-- Trusted-reference control-flow & VTC gate specification for `bobcat_vara_hf_ack`
    (`src/vara_hf/engine.cpp:ack_entry`): `bobcat_vara_hf_ack` requires an explicit caller-supplied
    `trusted_payload` reference for `(state->session, state->sequence)`, stages soft-verified bulk
    decoding, and enforces both `VerifiedTicket` acceptance AND bytewise equality
    `stagedPayload = trustedRef.payloadBytes` before emitting the 16-byte control-encoded ACK.
    Conditionally on `trustedRef` holding the authentic `senderTruePayload` for
    `(stateSession, stateSeq)`, this certifies deterministic zero false-ACK writes in
    trusted-reference mode (receivers without an independent reference decode via
    `bobcat_vara_hf_decode` under the statistical `bobcat_verify` guarantees `35, 39, 41`). -/
def stmt_64_ack_reference_sound : Prop :=
  ∀ (initMem : CallerMemoryState VerifyOutcome)
    (stateSession stateSeq expectedProfile expectedGen : Nat)
    (stagedPayload senderTruePayload : List (BitVec 8))
    (vr : VerifyOutcome)
    (trustedRef : Option TrustedAckReference)
    (ackCodedBytes : List (BitVec 8)),
    (∀ ref : TrustedAckReference,
      trustedRef = some ref →
      ref.session = stateSession →
      ref.sequence = stateSeq →
      ref.payloadBytes = senderTruePayload) →
    let (st, finalMem) :=
      varaAckStep initMem stateSession stateSeq expectedProfile expectedGen
        stagedPayload vr trustedRef ackCodedBytes
    ((st = OpStatus.ok ∨
      finalMem.protectedStoreTrace ≠ initMem.protectedStoreTrace ∨
      finalMem.protectedPayload ≠ initMem.protectedPayload) →
      ∃ (ticket : VerifiedTicket) (ref : TrustedAckReference) (w : Nat) (qRatio : Int),
        st = OpStatus.ok ∧
        trustedRef = some ref ∧
        ref.session = stateSession ∧
        ref.sequence = stateSeq ∧
        stagedPayload = ref.payloadBytes ∧
        stagedPayload = senderTruePayload ∧
        ackCodedBytes.length = 16 ∧
        finalMem.protectedPayload = ackCodedBytes ∧
        finalMem.protectedStoreTrace = initMem.protectedStoreTrace ++ [ackCodedBytes] ∧
        VerifiedTicket.issue? stagedPayload expectedProfile expectedGen vr = some ticket ∧
        ticket.stagedBytes = stagedPayload ∧
        ticket.profileTag = expectedProfile ∧
        ticket.generation = expectedGen ∧
        vr.winner = some w ∧
        w < vr.candidateCount ∧
        vr.logPostRatio = some qRatio ∧
        vr.accepted = true ∧
        vr.h0Evaluated = true ∧
        vr.npPass = true ∧
        vr.forneyPass = true ∧
        vr.checksPass = true ∧
        vr.tailBound = true ∧
        vr.hasTie = false) ∧
    (stagedPayload ≠ senderTruePayload →
      st ≠ OpStatus.ok ∧
      finalMem.protectedPayload = initMem.protectedPayload ∧
      finalMem.protectedReport = initMem.protectedReport ∧
      finalMem.protectedStoreTrace = initMem.protectedStoreTrace)

/-! ### 10. OSD Wire-Byte Capped Q16 DP & WAVA Second-Path Gap (`IDs 65..66`) -/

/-- Specification `65` (`osd_byte_dp_tail_conservative`): RS physical wire-byte grouping
    (`byte_idx = col >> 3`, pure-pivot wire bytes `= +∞`) dominates bit-distance parameters,
    excludes impossible unvisited shells `(d_byte - h_byte) - w > n_avail`, and feeds a
    subtraction-free capped `Q16RatScale` `logaddHiWith` dynamic program (`osdLogDpRunHiWith`,
    `osdByteTailFoldHiWith`) whose `min(upper_q16, stock_hi_q16)` clamp conservatively encloses
    unvisited omitted likelihood mass for `posterior_tail_conservative`. -/
def stmt_65_osd_byte_dp_tail_conservative : Prop :=
    (∃ (s : Q16RatScale) (q2 : Int),
      ValidQ16RatLogAddScale s ∧
      s.num 0 = s.den 0 ∧
      2 ^ 64 < (List.range 3).foldl
        (fun acc w => acc + osdMassDpRun 2 1 (List.replicate 65 1) osdMassDpInit w) 0 ∧
      osdLogDpRunHiWith kLogAddCeilQ16 2 (List.replicate 65 0) osdLogDpInit 2 = some q2 ∧
      q16RatMassEnclosed s 1
        (osdMassDpRun 2 1 (List.replicate 65 1) osdMassDpInit 2)
        none (some q2)) ∧
    (∀ {k nBytes : Nat}
       (G' : BinMat k (8 * nBytes))
       (llrs : Fin (8 * nBytes) → Int)
       (piv : Fin k → Fin (8 * nBytes))
       (cStar : Fin (8 * nBytes) → Bool),
      (∀ m1 m2 : Fin k, piv m1 = piv m2 → m1 = m2) →
      (∀ i m : Fin k, G' i (piv m) = (i == m)) →
      (∀ (b : Fin nBytes) (r : Fin 8),
        osdColByteIdx (osdByteBitIdx b r) = b ∧
        osdColBitInByte (osdByteBitIdx b r) = r) ∧
      (∀ col : Fin (8 * nBytes),
        osdByteBitIdx (osdColByteIdx col) (osdColBitInByte col) = col) ∧
      (∀ b : Fin nBytes,
        osdByteMinNonPiv llrs piv b = none ↔
          ∀ r : Fin 8, osdIsPivotCol piv (osdByteBitIdx b r) = true) ∧
      osdDirtyByteCount llrs cStar ≤ osdDirtyBitCount llrs cStar ∧
      (osdCleanByteMinima llrs piv cStar).length ≤
        (osdCleanNonPivBitMinima llrs piv cStar).length ∧
      (∀ req : Nat,
        req ≤ (osdCleanByteMinima llrs piv cStar).length →
        osdPrefixSumNat (osdCleanNonPivBitMinima llrs piv cStar) req ≤
          osdPrefixSumNat (osdCleanByteMinima llrs piv cStar) req) ∧
      (∀ (u : Fin k → Bool) (dByte : Nat),
        let c := binVecMatMul u G'
        let w := osdPivotDiffCount llrs piv u
        let hByte := osdDirtyByteCount llrs cStar
        let req := (dByte - hByte) - w
        let avail := osdCleanByteMinima llrs piv cStar
        dByte ≤ osdByteHammingDist c cStar →
        req ≤ avail.length ∧
        Int.ofNat (osdPrefixSumNat avail req) ≤ osdNonPivotDisagree llrs piv c ∧
        osdPivotDisagree llrs piv c + Int.ofNat (osdPrefixSumNat avail req) ≤
          llrDisagreeVec llrs c)) ∧
    (∀ (s : Q16RatScale),
      ValidQ16RatLogAddScale s →
      s.den 0 ≤ s.num 0 →
      ∀ (q cap stepDen : Nat),
        q + 1 ≤ cap →
        0 < stepDen →
        ∀ (pivots : List (Nat × Int)),
          (∀ p ∈ pivots, q16RatStepEncloses s stepDen p.1 p.2) →
          let dpMass := osdMassDpRun cap stepDen (pivots.map Prod.fst) osdMassDpInit
          let dpLog := osdLogDpRunHiWith kLogAddCeilQ16 cap (pivots.map Prod.snd) osdLogDpInit
          let dpDen := stepDen ^ pivots.length
          (∀ w : Nat, q16RatMassEnclosed s dpDen (dpMass w) none (dpLog w)) ∧
          (∀ (dRem nAvail extraDen : Nat)
             (extraNum : Nat → Nat) (extraStepQ16 : Nat → Int)
             (shellMass : Nat → Nat),
            (∀ r : Nat, q16RatStepEncloses s extraDen (extraNum r) (extraStepQ16 r)) →
            (∀ w : Nat, q + 1 ≤ w → w < cap → nAvail < dRem - w → shellMass w = 0) →
            (∀ w : Nat, q + 1 ≤ w → w ≤ cap → shellMass w ≤ dpMass w * extraNum (dRem - w)) →
            let omittedMass :=
              (osdByteTailShellIndices q cap).foldl (fun acc w => acc + shellMass w) 0
            let tailHi := osdByteTailFoldHiWith kLogAddCeilQ16 q cap dRem nAvail extraStepQ16 dpLog
            q16RatMassEnclosed s (dpDen * extraDen) omittedMass none tailHi) ∧
          (∀ (unitDen omittedMass : Nat) (candHi : Option Int) (stockHi : Int),
            q16RatMassEnclosed s unitDen omittedMass none candHi →
            q16RatMassEnclosed s unitDen omittedMass none (some stockHi) →
            q16RatMassEnclosed s unitDen omittedMass none
              (osdClampToStockHi candHi (some stockHi)) ∧
            q16RatMassEnclosed s unitDen omittedMass none
              (some (osdClampToStockFallbackHi candHi stockHi)) ∧
            osdClampToStockFallbackHi candHi stockHi ≤ stockHi ∧
            q16RatLe s (osdClampToStockFallbackHi candHi stockHi) stockHi))

/-- Specification `66` (`wava_second_path_gap_ml`): Path-distinct `1T`-pass WAVA second-path
    gap tracking (`wavaPassRunGap`) commutes identically with `wavaPassRunTie` /
    `trellisSingleSourceRunTie`, maintains `cost(p) >= best[u] + gap[u]` with exact attainment
    across all non-winning paths `p -> u`, yields forced-start diagonal lower bounds
    `best[u] - pot[u] + gap[u]` on open survivors (`orig[u] != u`), and certifies unique
    global circular-ML codewords across all states with native tie-free `stmt_52` soundness. -/
def stmt_66_wava_second_path_gap_ml : Prop :=
    (∀ {S : Nat}
       (nextSt : Fin S → Bool → Fin S)
       (branchCost : Nat → Fin S → Bool → Int)
       (T : Nat)
       (dp0 : Fin S → Option (Int × Fin S × List Bool × Option Nat))
       (pot : Fin S → Int)
       (sStart dst : Fin S),
      gapEntryToTie (trellisAcsRunGap nextSt branchCost 0 T dp0 dst) =
        trellisAcsRunTie nextSt branchCost 0 T (fun s => gapEntryToTie (dp0 s)) dst ∧
      dropAcsGap (trellisAcsRunGap nextSt branchCost 0 T dp0 dst) =
        trellisAcsRun nextSt branchCost 0 T (fun s => dropAcsGap (dp0 s)) dst ∧
      gapEntryToTie (wavaPassRunGap nextSt branchCost T pot dst) =
        wavaPassRunTie nextSt branchCost T pot dst ∧
      gapEntryToTie (trellisSingleSourceRunGap nextSt branchCost T sStart dst) =
        trellisSingleSourceRunTie nextSt branchCost T sStart dst) ∧
    (∀ {S : Nat}
       (nextSt : Fin S → Bool → Fin S)
       (branchCost : Nat → Fin S → Bool → Int)
       (t0 steps : Nat)
       (initPot : Fin S → Option Int)
       (dst : Fin S),
      let dp := trellisAcsRunGap nextSt branchCost t0 steps
        (fun s => Option.map (fun v0 => (v0, s, [], none)) (initPot s))
      (dp dst = none →
        ∀ (s0 : Fin S) (v0 : Int) (bits : List Bool),
          initPot s0 = some v0 →
          bits.length = steps →
          trellisEndState nextSt s0 bits ≠ dst) ∧
      (∀ (cBest : Int) (winOrig : Fin S) (pBest : List Bool) (gapOpt : Option Nat),
        dp dst = some (cBest, winOrig, pBest, gapOpt) →
        (∃ vWin : Int,
          initPot winOrig = some vWin ∧
          pBest.length = steps ∧
          trellisEndState nextSt winOrig pBest = dst ∧
          cBest = vWin + trellisPathCost nextSt branchCost t0 winOrig pBest) ∧
        (∀ (s0 : Fin S) (v0 : Int) (bits : List Bool),
          initPot s0 = some v0 →
          bits.length = steps →
          trellisEndState nextSt s0 bits = dst →
          cBest ≤ v0 + trellisPathCost nextSt branchCost t0 s0 bits ∧
          ((s0 ≠ winOrig ∨ bits ≠ pBest) →
            ∃ g : Nat,
              gapOpt = some g ∧
              cBest + Int.ofNat g ≤ v0 + trellisPathCost nextSt branchCost t0 s0 bits)) ∧
        (∀ g : Nat,
          gapOpt = some g →
          ∃ (sAlt : Fin S) (vAlt : Int) (pAlt : List Bool),
            initPot sAlt = some vAlt ∧
            pAlt.length = steps ∧
            trellisEndState nextSt sAlt pAlt = dst ∧
            (sAlt ≠ winOrig ∨ pAlt ≠ pBest) ∧
            vAlt + trellisPathCost nextSt branchCost t0 sAlt pAlt = cBest + Int.ofNat g))) ∧
    (∀ {S : Nat}
       (nextSt : Fin S → Bool → Fin S)
       (branchCost : Nat → Fin S → Bool → Int)
       (T : Nat)
       (pot0 : Fin S → Int)
       (morePots : List (Fin S → Int))
       (u : Fin S)
       (bits : List Bool),
      bits.length = T →
      trellisEndState nextSt u bits = u →
      (∃ lb0 : Int,
        wavaStateDiagLbGap pot0 (wavaPassRunGap nextSt branchCost T pot0) u = some lb0 ∧
        lb0 ≤ trellisPathCost nextSt branchCost 0 u bits) ∧
      (∃ lbEnv : Int,
        wavaMultiPassDiagLbGap nextSt branchCost T pot0 morePots u = some lbEnv ∧
        lbEnv ≤ trellisPathCost nextSt branchCost 0 u bits)) ∧
    ((∀ {S : Nat}
        (nextSt : Fin S → Bool → Fin S)
        (branchCost : Nat → Fin S → Bool → Int)
        (T : Nat)
        (potStar pot0 : Fin S → Int)
        (morePots : List (Fin S → Int))
        (sStar : Fin S)
        (pStar : List Bool)
        (cStar : Int),
       wavaGapCertifiesUniqueCircularMl nextSt branchCost T potStar pot0 morePots sStar pStar cStar = true →
       pStar.length = T ∧
       trellisEndState nextSt sStar pStar = sStar ∧
       trellisPathCost nextSt branchCost 0 sStar pStar = cStar ∧
       ∀ (u : Fin S) (bits : List Bool),
         bits.length = T →
         trellisEndState nextSt u bits = u →
         (u ≠ sStar ∨ bits ≠ pStar) →
         cStar < trellisPathCost nextSt branchCost 0 u bits) ∧
     (∀ (m : Nat)
        (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
        (T : Nat)
        (potStar pot0 : Fin (2 ^ m) → Int)
        (morePots : List (Fin (2 ^ m) → Int))
        (pass0Norm : Int)
        (pass1End : Fin (2 ^ m) → Int)
        (topSEnd : Fin (2 ^ m))
        (topBits : List Bool)
        (topDis : Int),
       1 ≤ m →
       wavaGapCertifiesUniqueCircularMl (convNextFin m) branchCost T potStar pot0 morePots
         topSEnd topBits topDis = true →
       wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd = false ∧
       wavaPostPassCertified m branchCost T pass0Norm topDis pass1End topSEnd true = true))

/-! ### 11. `BOBCAT_2.0` `BobcatBounds/TPC.lean` (IDs `67..71`) -/

def stmt_67_ebch_t2_quadratic_locator_iff : Prop :=
  (bvEval7 kEbch128T2Gen15 (gf7Pow 0x02#7 1) = 0#7 ∧
   bvEval7 kEbch128T2Gen15 (gf7Pow 0x02#7 3) = 0#7 ∧
   bvEval8 0x11D#16 kEbch256T2Gen17 (gf8Pow 0x11D#16 0x02#8 1) = 0#8 ∧
   bvEval8 0x11D#16 kEbch256T2Gen17 (gf8Pow 0x11D#16 0x02#8 3) = 0#8) ∧
  ((∀ a : BitVec 7, a ≠ 0#7 → gf7Mul a (gf7Inv a) = 1#7 ∧ gf7Pow a 3 ≠ 0#7) ∧
   (∀ a : BitVec 8, a ≠ 0#8 →
     gf8Mul 0x11D#16 a (gf8Inv 0x11D#16 a) = 1#8 ∧ gf8Pow 0x11D#16 a 3 ≠ 0#8)) ∧
  ((∀ a b : BitVec 7,
     gf7ArtinTraceMap (a ^^^ b) =
       ((gf7ArtinTraceMap a).1 ^^^ (gf7ArtinTraceMap b).1,
        xor (gf7ArtinTraceMap a).2 (gf7ArtinTraceMap b).2)) ∧
   (∀ c : BitVec 7,
     (gf7ArtinTraceMap c).2 = gf7Trace c ∧
     (gf7ArtinTraceMap c).1.getLsbD 0 = false ∧
     (gf7Trace c = false →
       gf7Mul (gf7ArtinRootZ0 c) (gf7ArtinRootZ0 c) ^^^ gf7ArtinRootZ0 c = c)) ∧
   (∀ a b : BitVec 8,
     gf8ArtinTraceMap11D (a ^^^ b) =
       ((gf8ArtinTraceMap11D a).1 ^^^ (gf8ArtinTraceMap11D b).1,
        xor (gf8ArtinTraceMap11D a).2 (gf8ArtinTraceMap11D b).2)) ∧
   (∀ c : BitVec 8,
     (gf8ArtinTraceMap11D c).2 = gf8Trace11D c ∧
     (gf8ArtinTraceMap11D c).1.getLsbD 0 = false ∧
     (gf8Trace11D c = false →
       gf8Mul 0x11D#16 (gf8ArtinRootZ0_11D c) (gf8ArtinRootZ0_11D c) ^^^
         gf8ArtinRootZ0_11D c = c))) ∧
  ((∀ s1 s3 : BitVec 7, s1 ≠ 0#7 → ebchDisc7 s1 s3 ≠ 0#7 →
     (∀ z : BitVec 7,
       ebchQuadEval7 s1 s3 (gf7Mul s1 z) = 0#7 ↔ (gf7Mul z z ^^^ z = ebchNormC7 s1 s3)) ∧
     ((∃ x1 x2 : BitVec 7,
        x1 ≠ x2 ∧ ebchQuadEval7 s1 s3 x1 = 0#7 ∧ ebchQuadEval7 s1 s3 x2 = 0#7) ↔
       gf7Trace (ebchNormC7 s1 s3) = false)) ∧
   (∀ s1 s3 : BitVec 8, s1 ≠ 0#8 → ebchDisc8 s1 s3 ≠ 0#8 →
     (∀ z : BitVec 8,
       ebchQuadEval8 s1 s3 (gf8Mul 0x11D#16 s1 z) = 0#8 ↔
         (gf8Mul 0x11D#16 z z ^^^ z = ebchNormC8 s1 s3)) ∧
     ((∃ x1 x2 : BitVec 8,
        x1 ≠ x2 ∧ ebchQuadEval8 s1 s3 x1 = 0#8 ∧ ebchQuadEval8 s1 s3 x2 = 0#8) ↔
       gf8Trace11D (ebchNormC8 s1 s3) = false))) ∧
  ((∀ a : BitVec 7, a ≠ 0#7 →
     ebchIsT1Syn7 true a (gf7Pow a 3) = true ∧
     ebchIsT2Syn7 true a (gf7Pow a 3) = false) ∧
   (∀ a b : BitVec 7, a ≠ 0#7 → b ≠ 0#7 → a ≠ b →
     let s1 := a ^^^ b
     let s3 := gf7Pow a 3 ^^^ gf7Pow b 3
     ebchIsT1Syn7 false s1 s3 = false ∧
     ebchIsT2Syn7 false s1 s3 = true ∧
     ebchQuadEval7 s1 s3 a = 0#7 ∧
     ebchQuadEval7 s1 s3 b = 0#7) ∧
   (∀ a : BitVec 8, a ≠ 0#8 →
     ebchIsT1Syn8 true a (gf8Pow 0x11D#16 a 3) = true ∧
     ebchIsT2Syn8 true a (gf8Pow 0x11D#16 a 3) = false) ∧
   (∀ a b : BitVec 8, a ≠ 0#8 → b ≠ 0#8 → a ≠ b →
     let s1 := a ^^^ b
     let s3 := gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3
     ebchIsT1Syn8 false s1 s3 = false ∧
     ebchIsT2Syn8 false s1 s3 = true ∧
     ebchQuadEval8 s1 s3 a = 0#8 ∧
     ebchQuadEval8 s1 s3 b = 0#8))

def stmt_68_tpc_product_distance_36 : Prop :=
  (∀ {nc nr : Nat}
     (Cr : (Fin nr → Bool) → Prop) (Cc : (Fin nc → Bool) → Prop) (dr dc : Nat),
    (∀ v : Fin nr → Bool, Cr v → (∃ j : Fin nr, v j = true) → dr ≤ tpcVecWeight v) →
    (∀ u : Fin nc → Bool, Cc u → (∃ i : Fin nc, u i = true) → dc ≤ tpcVecWeight u) →
    (∀ W : Fin nc → Fin nr → Bool,
      (∀ i : Fin nc, Cr (W i)) →
      (∀ j : Fin nr, Cc (fun i => W i j)) →
      (∃ (i : Fin nc) (j : Fin nr), W i j = true) →
      dr * dc ≤ tpcArrayWeight W) ∧
    ((∀ u v : Fin nr → Bool, Cr u → Cr v → Cr (tpcVecXor u v)) →
     (∀ u v : Fin nc → Bool, Cc u → Cc v → Cc (tpcVecXor u v)) →
     ∀ W1 W2 : Fin nc → Fin nr → Bool,
       (∀ i : Fin nc, Cr (W1 i)) → (∀ j : Fin nr, Cc (fun i => W1 i j)) →
       (∀ i : Fin nc, Cr (W2 i)) → (∀ j : Fin nr, Cc (fun i => W2 i j)) →
       W1 ≠ W2 →
       dr * dc ≤ tpcArrayDist W1 W2)) ∧
  ((∀ u v : Fin 128 → Bool,
     ebch128T2Codeword u → ebch128T2Codeword v → ebch128T2Codeword (tpcVecXor u v)) ∧
   (∀ v : Fin 128 → Bool,
     ebch128T2Codeword v → (∃ j : Fin 128, v j = true) → 6 ≤ tpcVecWeight v) ∧
   (∀ u v : Fin 256 → Bool,
     ebch256T2Codeword u → ebch256T2Codeword v → ebch256T2Codeword (tpcVecXor u v)) ∧
   (∀ v : Fin 256 → Bool,
     ebch256T2Codeword v → (∃ j : Fin 256, v j = true) → 6 ≤ tpcVecWeight v)) ∧
  ((∀ W1 W2 : Fin 128 → Fin 128 → Bool,
     (∀ i : Fin 128, ebch128T2Codeword (W1 i)) →
     (∀ j : Fin 128, ebch128T2Codeword (fun i => W1 i j)) →
     (∀ i : Fin 128, ebch128T2Codeword (W2 i)) →
     (∀ j : Fin 128, ebch128T2Codeword (fun i => W2 i j)) →
     W1 ≠ W2 →
     36 ≤ tpcArrayDist W1 W2) ∧
   (∀ W1 W2 : Fin 256 → Fin 256 → Bool,
     (∀ i : Fin 256, ebch256T2Codeword (W1 i)) →
     (∀ j : Fin 256, ebch256T2Codeword (fun i => W1 i j)) →
     (∀ i : Fin 256, ebch256T2Codeword (W2 i)) →
     (∀ j : Fin 256, ebch256T2Codeword (fun i => W2 i j)) →
     W1 ≠ W2 →
     36 ≤ tpcArrayDist W1 W2))

def stmt_69_tpc_gray_syndrome_extrinsic_sound : Prop :=
  (tpcGray4 ⟨0, by decide⟩ = 0#4 ∧
   (∀ mask : BitVec 4, ∃ s : Fin 16, tpcGray4 s = mask) ∧
   (∀ step : Fin 15,
     tpcGray4 ⟨step.val + 1, by omega⟩ =
       tpcGray4 ⟨step.val, by omega⟩ ^^^ (1#4 <<< (tpcGrayStepBit step).val))) ∧
  ((∀ {n w : Nat} (loc loc3 : Fin n → BitVec w) (word : Fin n → Bool) (p : Fin n),
     ebchSyndrome loc loc3 (tpcFlipBitAt word p) =
       ebchSyndromeStep loc loc3 (ebchSyndrome loc loc3 word) p) ∧
   (∀ {n w : Nat} (loc loc3 : Fin n → BitVec w)
      (base : Fin n → Bool) (lrp : Fin 4 → Fin n) (s : Fin 16),
     tpcGrayWalkSyndrome loc loc3 base lrp s.val =
       ebchSyndrome loc loc3 (tpcApplyChaseMask4 base lrp (tpcGray4 s)))) ∧
  ((∀ (mComp mWin alphaQ3 lIn : Int) (eMax : Nat),
     -Int.ofNat eMax ≤ tpcPyndiahExtrinsic mComp mWin alphaQ3 lIn eMax ∧
     tpcPyndiahExtrinsic mComp mWin alphaQ3 lIn eMax ≤ Int.ofNat eMax ∧
     -Int.ofNat eMax ≤ tpcPyndiahExtrinsicTdiv mComp mWin alphaQ3 lIn eMax ∧
     tpcPyndiahExtrinsicTdiv mComp mWin alphaQ3 lIn eMax ≤ Int.ofNat eMax ∧
     (mWin ≤ mComp → 0 ≤ alphaQ3 →
       tpcPyndiahExtrinsic mComp mWin alphaQ3 lIn eMax =
         tpcPyndiahExtrinsicTdiv mComp mWin alphaQ3 lIn eMax)) ∧
   (∀ (lCh mC1 mW1 a1 l1 mC2 mW2 a2 l2 : Int) (eMax : Nat),
     -2048 ≤ lCh → lCh ≤ 2048 → eMax ≤ 4096 →
     let eRow := tpcPyndiahExtrinsicTdiv mC1 mW1 a1 l1 eMax;
     let eCol := tpcPyndiahExtrinsicTdiv mC2 mW2 a2 l2 eMax;
     (-6144 : Int) ≤ lCh + eRow ∧ lCh + eRow ≤ 6144 ∧
     (-10240 : Int) ≤ lCh + eRow + eCol ∧ lCh + eRow + eCol ≤ 10240 ∧
     (-32767 : Int) ≤ lCh + eRow + eCol ∧ lCh + eRow + eCol ≤ 32767))

def stmt_70_tpc_dual_tail_vtc_sound : Prop :=
  (∀ {nc nr M : Nat}
     (codewords : Fin M → (Fin nc → Fin nr → Bool))
     (candMass : Fin M → Nat)
     (w : Fin M)
     (inProdCode : Fin M → Bool),
    (∀ j : Fin M, j ≠ w → inProdCode j = true →
      36 ≤ tpcArrayDist (codewords w) (codewords j)) →
    let distGe36 : Fin M → Bool :=
      fun j => decide (36 ≤ tpcArrayDist (codewords w) (codewords j))
    tpcCompetingMass candMass w inProdCode ≤ tpcCompetingMass candMass w distGe36 ∧
    (∀ (s : Q16RatScale) (unitDen shellMass : Nat) (uHi : Option Int),
      tpcCompetingMass candMass w distGe36 ≤ shellMass →
      q16RatMassEnclosed s unitDen shellMass none uHi →
      q16RatMassEnclosed s unitDen (tpcCompetingMass candMass w inProdCode) none uHi)) ∧
  (∀ (s : Q16RatScale),
    ValidQ16RatLogAddScale s →
    s.den 0 ≤ s.num 0 →
    ∀ (stepDen : Nat) (pivots : List (Nat × Int)),
      0 < stepDen →
      (∀ p ∈ pivots, q16RatStepEncloses s stepDen p.1 p.2) →
      q16RatMassEnclosed s (stepDen ^ pivots.length)
        (osdMassDpRun 36 stepDen (pivots.map Prod.fst) osdMassDpInit 36)
        none
        (osdLogDpRunHiWith kLogAddCeilQ16 36 (pivots.map Prod.snd) osdLogDpInit 36)) ∧
  ((∀ {L N : Nat} (F J sDen : Nat),
     L ≤ 2 ^ J → 0 < sDen →
     ∀ (p0 : Fin N → Nat), 0 < sumFinNat p0 →
     ∀ (stat scoreLo : Fin L → Fin N → Nat) (extraGate : Fin L → Fin N → Bool),
       (∀ (ℓ : Fin L) (ω : Fin N), scoreLo ℓ ω ≤ stat ℓ ω) →
       (∀ ℓ : Fin L, sumFinNat (fun ω => p0 ω * stat ℓ ω) ≤ sumFinNat p0 * sDen) →
       2 ^ F * npFalseAlarmMass p0 scoreLo extraGate F J sDen ≤ sumFinNat p0 ∧
       pfaBoundLog2 F = -Int.ofNat F) ∧
   (∀ {nc nr M : Nat}
      (s : Q16RatScale),
     ValidQ16RatLogAddScale s →
     ∀ (codewords : Fin M → (Fin nc → Fin nr → Bool))
       (candMass : Fin M → Nat)
       (w : Fin M)
       (inProdCode : Fin M → Bool)
       (unitDen b nullMass : Nat)
       (winLo nullHi tailHi : Int),
       0 < unitDen →
       0 < nullMass + candMass w + tpcCompetingMass candMass w inProdCode →
       (∀ j : Fin M, j ≠ w → inProdCode j = true →
         36 ≤ tpcArrayDist (codewords w) (codewords j)) →
       s.num winLo * unitDen ≤ candMass w * s.den winLo →
       nullMass * s.den nullHi ≤ s.num nullHi * unitDen →
       q16RatMassEnclosed s unitDen
         (tpcCompetingMass candMass w
           (fun j => decide (36 ≤ tpcArrayDist (codewords w) (codewords j))))
         none (some tailHi) →
       let D_true := nullMass + tpcCompetingMass candMass w inProdCode
       ∃ acc : Int,
         lseFoldHiWith kLogAddCeilQ16 [some nullHi, some tailHi] = some acc ∧
         D_true * s.den acc ≤ s.num acc * unitDen ∧
         (Int.ofNat b * 65536 ≤ winLo - acc →
           acceptOddsBits b (candMass w) D_true ∧
           (1 + 2 ^ b) * D_true ≤ candMass w + D_true)) ∧
   (∀ (mem : CallerMemoryState VerifyOutcome)
      (staged : List (BitVec 8)) (expectedProfile expectedGen : Nat)
      (vr : VerifyOutcome) (finalMem : CallerMemoryState VerifyOutcome),
     softFinishStep mem staged expectedProfile expectedGen vr = (OpStatus.ok, finalMem) →
     ∃ ticket : VerifiedTicket,
       VerifiedTicket.issue? staged expectedProfile expectedGen vr = some ticket ∧
       finalMem.protectedPayload = staged ∧
       vr.accepted = true ∧
       vr.h0Evaluated = true ∧
       vr.npPass = true ∧
       vr.forneyPass = true ∧
       vr.checksPass = true ∧
       vr.tailBound = true ∧
       vr.hasTie = false))

def stmt_71_qr_model2_deinterleave_bijection_atomic : Prop :=
  (∀ (g1 k1 g2 k2 ec : Nat),
    1 ≤ g1 →
    (g2 = 0 ∨ k2 = k1 + 1) →
    (∀ (G1 : Fin g1 → Fin (k1 + ec) → UInt8)
       (G2 : Fin g2 → Fin (k2 + ec) → UInt8),
      (∀ (b1 : Fin g1) (c1 : Fin (k1 + ec)),
        (qrModel2Deinterleave g1 k1 g2 k2 ec
          (qrModel2Interleave g1 k1 g2 k2 ec (G1, G2))).1 b1 c1 = G1 b1 c1) ∧
      (∀ (b2 : Fin g2) (c2 : Fin (k2 + ec)),
        (qrModel2Deinterleave g1 k1 g2 k2 ec
          (qrModel2Interleave g1 k1 g2 k2 ec (G1, G2))).2 b2 c2 = G2 b2 c2)) ∧
    (∀ (stream : Fin (g1 * (k1 + ec) + g2 * (k2 + ec)) → UInt8)
       (idx : Fin (g1 * (k1 + ec) + g2 * (k2 + ec))),
      qrModel2Interleave g1 k1 g2 k2 ec
        (qrModel2Deinterleave g1 k1 g2 k2 ec stream) idx = stream idx)) ∧
  (∀ (g1 k1 g2 k2 looks profileTag : Nat)
     (g1Blocks g2Blocks : List QrStagedBlock)
     (callerOut : List UInt8),
    let (st, finalOut, finalSlots) :=
      qrModel2AtomicCommit g1 k1 g2 k2 looks profileTag g1Blocks g2Blocks callerOut
    let allBlocks := g1Blocks ++ g2Blocks
    let indexedChecks :=
      ((List.range g1Blocks.length).zip g1Blocks).map (fun (i, b) => (i, k1, b)) ++
      ((List.range g2Blocks.length).zip g2Blocks).map (fun (i, b) => (g1 + i, k2, b))
    (st ≠ OpStatus.ok →
      finalOut = callerOut ∧ finalSlots = allBlocks.map QrStagedBlock.ticketSlot) ∧
    (st = OpStatus.ok ↔
      (g1Blocks.length = g1 ∧
       g2Blocks.length = g2 ∧
       g1 + g2 ≤ looks ∧
       indexedChecks.all (fun (idx, kExp, blk) => qrBlockTicketValid kExp profileTag idx blk) = true)) ∧
    (st = OpStatus.ok →
      finalOut = allBlocks.flatMap QrStagedBlock.dataBytes ∧
      finalOut.length = g1 * k1 + g2 * k2 ∧
      finalSlots.length = g1 + g2 ∧
      (∀ slot ∈ finalSlots, slot.consumed = true) ∧
      (∀ blk ∈ allBlocks,
        blk.ticketSlot.issued = true ∧
        blk.ticketSlot.consumed = false ∧
        blk.ticketSlot.profileTag = profileTag ∧
        blk.report.accepted = true ∧
        blk.report.h0Evaluated = true ∧
        blk.report.npPass = true ∧
        blk.report.forneyPass = true ∧
        blk.report.checksPass = true ∧
        blk.report.tailBound = true ∧
        blk.report.hasTie = false)))

def stmt_72_dispatch_iff : Prop :=
  ∀ n k f, shapeOK n k →
    (wireRegion n k f ↔ wireFamily n k = f)

def stmt_73_index_bounded : Prop :=
  ∀ n k, shapeOK n k → shapeIndex n k < 2147516416

def stmt_74_index_unique : Prop :=
  ∀ n k m j, shapeOK n k → shapeOK m j →
    shapeIndex n k = shapeIndex m j → n = m ∧ k = j

def stmt_75_index_onto : Prop :=
  ∀ i, i < 2147516416 →
    ∃ n k, shapeOK n k ∧ shapeIndex n k = i

def stmt_76_scratch_low : Prop :=
  ∀ n k e g, 0 < scratchRequest n k e true g ∧
    scratchRequest n k e true g ≤ 32768

def stmt_77_scratch_cap : Prop :=
  ∀ n k e l g, e ≤ 3 →
    0 < scratchRequest n k e l g ∧ scratchRequest n k e l g ≤ 524288

def stmt_78_square_taps : Prop :=
  ∀ p s x i,
    cyclicMul s (cyclicMul s x p) p i = cyclicMul (2*s) x p i

def stmt_79_odd_period : Prop :=
  ∀ z x p, cyclicWord z x → List.length p % 2 = 1 →
    cyclicMul z x p = x

def stmt_80_odd_inverse : Prop :=
  ∀ m s p x, cyclicWord (2^m*s) x → List.length p % 2 = 1 →
    cyclicMul s (cyclicSolve p x m s) p = x

def stmt_81_odd_injective : Prop :=
  ∀ m s p x y, cyclicWord (2^m*s) x → cyclicWord (2^m*s) y →
    List.length p % 2 = 1 → cyclicMul s x p = cyclicMul s y p → x = y

def stmt_82_systematic_qc : Prop :=
  ∀ m p msg rhs, cyclicWord (2^m) rhs → List.length p % 2 = 1 →
    (qcEncode p m rhs msg).1 = msg ∧
    cyclicWord (2^m) (qcEncode p m rhs msg).2 ∧
    cyclicMul 1 (qcEncode p m rhs msg).2 p = rhs

def stmt_83_phi_antitone : Prop :=
  ∀ a b, a ≤ b → phiQ b ≤ phiQ a

def stmt_84_phi_range : Prop :=
  ∀ a, 0 ≤ phiQ a ∧ phiQ a ≤ 2048

def stmt_85_bin_order : Prop :=
  ∀ a b, a ≤ b → binQ a ≤ binQ b ∧ binQ b ≤ 63

def stmt_86_ceiling_antitone : Prop :=
  ∀ a b, a ≤ b → topQ b ≤ topQ a

def stmt_87_inverse_order : Prop :=
  ∀ a b, a ≤ b →
    invQ b ≤ invQ a + 1 ∧ (binQ a = binQ b → invQ b ≤ invQ a)

def stmt_88_inverse_antitone : Prop :=
  ∀ a b, a ≤ b → b ≤ 12288 → invQ b ≤ invQ a

def stmt_89_inverse_safe : Prop :=
  ∀ t, t ≤ 12288 →
    1 ≤ topQ t ∧ topQ t ≤ 63 ∧ 0 ≤ invQ t ∧ invQ t ≤ 63

def stmt_90_six_costs_safe : Prop :=
  ∀ a b c d e f,
    let t := phiQ a + phiQ b + phiQ c + phiQ d + phiQ e + phiQ f
    t ≤ 12288 ∧ t < 32768 ∧ t < 2147483648 ∧ phiQ f ≤ t ∧ invQ (t-phiQ f) ≤ 63

def stmt_91_counter_segments : Prop :=
  ∀ w, w < 1024 →
    decodeW (counterW w) = w ∧
    (counterW w).length + 12 = (if w < 256 then 13 else 16)

def stmt_92_counter_unique : Prop :=
  ∀ k i j, k ≤ 65536 → i < k → j < k →
    counterW (i/64) = counterW (j/64) → i%64 = j%64 → i = j

def stmt_93_whitening_inverse : Prop :=
  ∀ k s x, whitenK k s (whitenK k s x) = x

def stmt_94_keyed_roundtrip : Prop :=
  ∀ b (mac : BitVec b → BitVec 40) s x,
    openK mac s (sealK mac s x) = some x

def stmt_95_sip_union : Prop :=
  ∀ (xs : List Nat) (events : List (Nat → Bool)),
    (∀ e ∈ events, (xs.filter e).length * 2^40 ≤ xs.length) →
    falseCount xs events * 2^40 ≤ events.length * xs.length

end Challenge

