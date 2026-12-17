/-
  Challenge.lean
  Definition-only specification ledger for `bobcat_bounds` (Section 6.1).
  Imports `BobcatBounds.Defs` and `BobcatBounds.Fixtures` ONLY (`0` implementation imports,
  `0` custom postulates, `0` unfinished proof holes). Stores all 27 closed public theorem statements (`20/20` mandatory
  M0+M1 obligations plus `7` early-closed M2..M4 obligations) as named `Prop` definitions.
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures

namespace Challenge

open BobcatBounds

/-! ### 1. `BobcatBounds/GF8.lean` (IDs `01..08`, M1 Mandatory) -/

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

/-! ### 2. `BobcatBounds/CyclicRS.lean` (IDs `09, 10, 11` M1 + `15, 16` Early-M2) -/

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

/-! ### 3. `BobcatBounds/Golay.lean` (IDs `19..23` M1 + `24` Early-M2) -/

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

/-! ### 4. `BobcatBounds/Verify.lean` (IDs `31, 34, 36, 39` M0 + `41, 42` Early-M3) -/

def stmt_31_llr_clamp_safe : Prop :=
  ∀ (rawVal : Int) (width : Nat) (scaleQ16 : Nat),
    1 ≤ scaleQ16 → scaleQ16 ≤ kBobcatMaxLlrScaleQ16 →
    ∀ (obsCount visits : Nat),
      obsCount ≤ kBobcatMaxObservations →
      visits ≤ kBobcatMaxHarqVisits →
      ∀ (disagree : Fin obsCount → Int),
        (∀ i : Fin obsCount, 0 ≤ disagree i ∧ disagree i ≤ Int.ofNat (visits * kBobcatMaxQ8Mag)) →
        let out := normalizeOneLlrQ8 rawVal width scaleQ16
        let totalDisQ8 := (List.finRange obsCount).foldl (fun acc i => acc + disagree i) 0
        (-32767 ≤ out ∧ out ≤ 32767) ∧
        (rawVal = 0 → out = 0) ∧
        (0 ≤ rawVal → 0 ≤ out) ∧
        (rawVal ≤ 0 → out ≤ 0) ∧
        (kInt64MinVal ≤ totalDisQ8 ∧ totalDisQ8 ≤ kInt64MaxVal) ∧
        (kInt64MinVal ≤ 256 * totalDisQ8 ∧ 256 * totalDisQ8 ≤ kInt64MaxVal)

def stmt_34_posterior_odds_monotone : Prop :=
  ∀ (b W W' D D' : Nat),
    W ≤ W' → D' ≤ D →
    0 < W + D → 0 < W' + D' →
    W * (W' + D') ≤ W' * (W + D) ∧
    (acceptOddsBits b W D → acceptOddsBits b W' D') ∧
    (acceptOddsBits b W D → (1 + 2 ^ b) * D ≤ W + D)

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

def stmt_41_decision_cell_posterior : Prop :=
  ∀ (c : CellDecisionMasses)
    (Q l u_m u_w h F : Nat),
    0 < Q →
    0 < l →
    u_m + u_w < Q →
    c.pi0 ≤ 2 ^ h * c.pi1 →
    2 ^ F * c.h0Accept ≤ c.h0Total →
    l * c.h1Total ≤ Q * c.h1EventT →
    Q * c.mOmitted ≤ u_m * c.h1EventT →
    Q * c.mListedLost ≤ u_w * c.h1EventT →
    let u := u_m + u_w
    c.wrongJointScaled * (2 ^ F * (Q - u) * l) ≤
      c.correctJointScaled * (2 ^ F * u * l + 2 ^ h * Q * Q)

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

/-! ### 5. `BobcatBounds/Commit.lean` (IDs `62, 63` Early-M4 VTC Non-Mutation) -/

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
       finalSoft.protectedStoreTrace = memSoft.protectedStoreTrace)

def stmt_63_batch_commit_atomic : Prop :=
  ∀ {B : Nat} {HardValid : List (BitVec 8) → Prop}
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
           lp.report.hasTie = false)))

end Challenge
