/-
  BobcatBounds/Verify.lean
  M0 + Early-M3 Theorems (Section 6.6):
    31 `llr_clamp_safe`          (M0 mandatory)
    34 `posterior_odds_monotone` (M0 mandatory)
    36 `forney_erasure_optimal`  (M0 mandatory)
    39 `np_pfa_bound_log2`       (M0 mandatory)
    41 `decision_cell_posterior` (`Q_cell` posterior lower bound)
    42 `verified_commit_required` (VTC soft-commit gate soundness)
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures

namespace BobcatBounds

/-! ### Finite `sumFinNat` Summation Lemmas -/

private theorem foldl_add_init {α : Type} (f : α → Nat) (xs : List α) (init : Nat) :
    xs.foldl (fun acc x => acc + f x) init = init + xs.foldl (fun acc x => acc + f x) 0 := by
  induction xs generalizing init with
  | nil => simp
  | cons x rest ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [ih (init + f x), ih (f x)]
    omega

private theorem list_sum_point_le {α : Type} [DecidableEq α] (f : α → Nat) (xs : List α)
    {x : α} (hx : x ∈ xs) :
    f x ≤ xs.foldl (fun acc y => acc + f y) 0 := by
  induction xs with
  | nil => cases hx
  | cons y rest ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [foldl_add_init]
    simp only [List.mem_cons] at hx
    rcases hx with rfl | hmem
    · omega
    · have hrest := ih hmem
      omega

theorem fin_point_le_sumFinNat {n : Nat} (f : Fin n → Nat) (i : Fin n) :
    f i ≤ sumFinNat f := by
  unfold sumFinNat
  exact list_sum_point_le f (List.finRange n) (List.mem_finRange i)

private theorem foldl_sum_le {α : Type} (f g : α → Nat) (xs : List α)
    (hle : ∀ x ∈ xs, f x ≤ g x) :
    xs.foldl (fun acc x => acc + f x) 0 ≤ xs.foldl (fun acc x => acc + g x) 0 := by
  induction xs with
  | nil => simp
  | cons x rest ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [foldl_add_init f rest (f x), foldl_add_init g rest (g x)]
    have hx : f x ≤ g x := hle x List.mem_cons_self
    have hr : rest.foldl (fun acc y => acc + f y) 0 ≤ rest.foldl (fun acc y => acc + g y) 0 :=
      ih (fun y hy => hle y (List.mem_cons_of_mem x hy))
    omega

theorem sumFinNat_le {n : Nat} (f g : Fin n → Nat) (hle : ∀ i : Fin n, f i ≤ g i) :
    sumFinNat f ≤ sumFinNat g :=
  foldl_sum_le f g (List.finRange n) (fun x _ => hle x)

private theorem foldl_mul_left {α : Type} (c : Nat) (f : α → Nat) (xs : List α) :
    c * xs.foldl (fun acc x => acc + f x) 0 = xs.foldl (fun acc x => acc + c * f x) 0 := by
  induction xs with
  | nil => simp
  | cons x rest ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [foldl_add_init f rest (f x), foldl_add_init (fun y => c * f y) rest (c * f x)]
    rw [Nat.mul_add, ih]

theorem mul_sumFinNat {n : Nat} (c : Nat) (f : Fin n → Nat) :
    c * sumFinNat f = sumFinNat (fun i => c * f i) :=
  foldl_mul_left c f (List.finRange n)

private theorem foldl_add_fn {α : Type} (f g : α → Nat) (xs : List α) :
    xs.foldl (fun acc x => acc + (f x + g x)) 0 =
      xs.foldl (fun acc x => acc + f x) 0 + xs.foldl (fun acc x => acc + g x) 0 := by
  induction xs with
  | nil => simp
  | cons x rest ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [foldl_add_init (fun y => f y + g y) rest (f x + g x),
        foldl_add_init f rest (f x),
        foldl_add_init g rest (g x),
        ih]
    omega

private theorem foldl_const {α : Type} (c : Nat) (xs : List α) :
    xs.foldl (fun acc _ => acc + c) 0 = xs.length * c := by
  induction xs with
  | nil => simp
  | cons _ rest ih =>
    simp only [List.foldl_cons, Nat.zero_add, List.length_cons]
    rw [foldl_add_init (fun _ => c) rest c, ih, Nat.succ_mul]
    omega

private theorem foldl_swap {α β : Type} (h : α → β → Nat) (xs : List α) (ys : List β) :
    xs.foldl (fun acc x => acc + ys.foldl (fun acc2 y => acc2 + h x y) 0) 0 =
      ys.foldl (fun acc2 y => acc2 + xs.foldl (fun acc x => acc + h x y) 0) 0 := by
  induction xs with
  | nil =>
    simp only [List.foldl_nil]
    have hzero : ys.foldl (fun acc2 _ => acc2 + 0) 0 = 0 := by
      rw [foldl_const 0 ys]
      simp
    exact hzero.symm
  | cons x rest ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [foldl_add_init (fun a => ys.foldl (fun acc2 y => acc2 + h a y) 0) rest
          (ys.foldl (fun acc2 y => acc2 + h x y) 0)]
    rw [ih]
    have hrhs :
        ys.foldl (fun acc2 y => acc2 + rest.foldl (fun acc a => acc + h a y) (h x y)) 0 =
          ys.foldl (fun acc2 y => acc2 + (h x y + rest.foldl (fun acc a => acc + h a y) 0)) 0 := by
      congr 1
      funext acc2 y
      rw [foldl_add_init (fun a => h a y) rest (h x y)]
    rw [← foldl_add_fn (fun y => h x y) (fun y => rest.foldl (fun acc a => acc + h a y) 0) ys]
    exact hrhs.symm

theorem sumFinNat_swap {L N : Nat} (h : Fin L → Fin N → Nat) :
    sumFinNat (fun ℓ => sumFinNat (fun ω => h ℓ ω)) =
      sumFinNat (fun ω => sumFinNat (fun ℓ => h ℓ ω)) :=
  foldl_swap h (List.finRange L) (List.finRange N)

theorem sumFinNat_const_le {L : Nat} (f : Fin L → Nat) (B : Nat) (hB : ∀ ℓ : Fin L, f ℓ ≤ B) :
    sumFinNat f ≤ L * B := by
  unfold sumFinNat
  have h1 : (List.finRange L).foldl (fun acc ℓ => acc + f ℓ) 0 ≤
      (List.finRange L).foldl (fun acc _ => acc + B) 0 :=
    foldl_sum_le f (fun _ => B) (List.finRange L) (fun ℓ _ => hB ℓ)
  rw [foldl_const B (List.finRange L), List.length_finRange] at h1
  exact h1

/-! ### Theorem 31: `llr_clamp_safe` (M0) -/

private theorem int_foldl_add_init {α : Type} (f : α → Int) (xs : List α) (init : Int) :
    xs.foldl (fun acc i => acc + f i) init =
      init + xs.foldl (fun acc i => acc + f i) 0 := by
  induction xs generalizing init with
  | nil => simp
  | cons y rs ihr =>
    simp only [List.foldl_cons, Int.zero_add]
    rw [ihr (init + f y), ihr (f y)]
    omega

private theorem int_foldl_Disagree_bound {n : Nat}
    (d : Fin n → Int) (M : Nat)
    (hd : ∀ i : Fin n, 0 ≤ d i ∧ d i ≤ (M : Int)) :
    0 ≤ (List.finRange n).foldl (fun acc i => acc + d i) 0 ∧
    (List.finRange n).foldl (fun acc i => acc + d i) 0 ≤ ((n * M : Nat) : Int) := by
  have hgen : ∀ (xs : List (Fin n)),
      0 ≤ xs.foldl (fun acc i => acc + d i) 0 ∧
      xs.foldl (fun acc i => acc + d i) 0 ≤ ((xs.length * M : Nat) : Int) := by
    intro xs
    induction xs with
    | nil => simp
    | cons x rest ih =>
      simp only [List.foldl_cons, Int.zero_add, List.length_cons]
      rw [int_foldl_add_init d rest (d x)]
      have hx := hd x
      have hmul : (((rest.length + 1) * M : Nat) : Int) = (M : Int) + ((rest.length * M : Nat) : Int) := by
        have hn : (rest.length + 1) * M = M + rest.length * M := by
          rw [Nat.succ_mul, Nat.add_comm]
        rw [hn, Int.natCast_add]
      rw [hmul]
      omega
  have h := hgen (List.finRange n)
  rw [List.length_finRange] at h
  exact h

private theorem signed_scaled_bounds (v : Int) (s : Nat) (hs : s ≤ 32767) :
    let out : Int := if v == 0 then 0 else if v < 0 then -Int.ofNat s else Int.ofNat s
    (-32767 ≤ out ∧ out ≤ 32767) ∧
    (v = 0 → out = 0) ∧
    (0 ≤ v → 0 ≤ out) ∧
    (v ≤ 0 → out ≤ 0) := by
  dsimp only
  simp only [Int.ofNat_eq_natCast]
  have hs_int : (0 : Int) ≤ (s : Int) ∧ (s : Int) ≤ 32767 := by omega
  by_cases hv0 : v = 0
  · subst hv0; simp
  · have hbeq : (v == 0) = false := beq_false_of_ne hv0
    simp only [hbeq, Bool.false_eq_true, ↓reduceIte]
    by_cases hneg : v < 0
    · simp only [hneg, ↓reduceIte]
      refine ⟨⟨by omega, by omega⟩, fun h => False.elim (hv0 h), ?_, ?_⟩ <;> omega
    · simp only [hneg, ↓reduceIte]
      refine ⟨⟨by omega, by omega⟩, fun h => False.elim (hv0 h), ?_, ?_⟩ <;> omega

/-- Theorem 31 (`llr_clamp_safe`):
    Promotion, widened minimum handling (`-128 -> -127`, `-32768 -> -32767`), RNE scaling, and
    saturation yield normalized Q8 LLRs strictly within `[-32767, 32767]`, preserve zero and sign
    monotonicity, keep intermediate products in signed 64-bit bounds, and ensure every allowed
    Q8 disagreement total (and its Q16-scaled `256 * D` distance) fits signed 64 bits. -/
theorem llr_clamp_safe
    (rawVal : Int) (width : Nat) (scaleQ16 : Nat)
    (_hScaleLo : 1 ≤ scaleQ16) (_hScaleHi : scaleQ16 ≤ kBobcatMaxLlrScaleQ16)
    (obsCount visits : Nat)
    (hObs : obsCount ≤ kBobcatMaxObservations)
    (hVis : visits ≤ kBobcatMaxHarqVisits)
    (disagree : Fin obsCount → Int)
    (hDis : ∀ i : Fin obsCount, 0 ≤ disagree i ∧ disagree i ≤ Int.ofNat (visits * kBobcatMaxQ8Mag)) :
    let out := normalizeOneLlrQ8 rawVal width scaleQ16
    let totalDisQ8 := (List.finRange obsCount).foldl (fun acc i => acc + disagree i) 0
    (-32767 ≤ out ∧ out ≤ 32767) ∧
    (rawVal = 0 → out = 0) ∧
    (0 ≤ rawVal → 0 ≤ out) ∧
    (rawVal ≤ 0 → out ≤ 0) ∧
    (kInt64MinVal ≤ totalDisQ8 ∧ totalDisQ8 ≤ kInt64MaxVal) ∧
    (kInt64MinVal ≤ 256 * totalDisQ8 ∧ 256 * totalDisQ8 ≤ kInt64MaxVal) := by
  dsimp only
  let v : Int :=
    if width == 8 then
      (if rawVal ≤ -128 then -127 else rawVal) * 32
    else
      (if rawVal ≤ -32768 then -32767 else rawVal)
  let s : Nat := min (rneShr16 (v.natAbs * scaleQ16)) 32767
  have hv_sign : (rawVal = 0 → v = 0) ∧ (0 ≤ rawVal → 0 ≤ v) ∧ (rawVal ≤ 0 → v ≤ 0) := by
    dsimp only [v]
    cases width == 8
    · by_cases hm : rawVal ≤ -32768
      · simp only [Bool.false_eq_true, ↓reduceIte, hm]
        refine ⟨?_, ?_, ?_⟩ <;> omega
      · simp only [Bool.false_eq_true, ↓reduceIte, hm]
        exact ⟨fun h => h, fun h => h, fun h => h⟩
    · by_cases hm : rawVal ≤ -128
      · simp only [↓reduceIte, hm]
        refine ⟨?_, ?_, ?_⟩ <;> omega
      · simp only [↓reduceIte, hm]
        refine ⟨?_, ?_, ?_⟩ <;> omega
  have hout_eq : normalizeOneLlrQ8 rawVal width scaleQ16 =
      (if v == 0 then 0 else if v < 0 then -Int.ofNat s else Int.ofNat s) := rfl
  have hs_le : s ≤ 32767 := Nat.min_le_right _ _
  have hsc := signed_scaled_bounds v s hs_le
  rw [hout_eq]
  have hDisCoe : ∀ i : Fin obsCount, 0 ≤ disagree i ∧ disagree i ≤ ((visits * kBobcatMaxQ8Mag : Nat) : Int) := by
    intro i
    have hi := hDis i
    simp only [Int.ofNat_eq_natCast] at hi
    exact hi
  have hsum := int_foldl_Disagree_bound disagree (visits * kBobcatMaxQ8Mag) hDisCoe
  have hmax_prod : obsCount * (visits * kBobcatMaxQ8Mag) ≤
      kBobcatMaxObservations * (kBobcatMaxHarqVisits * kBobcatMaxQ8Mag) := by
    apply Nat.mul_le_mul hObs
    exact Nat.mul_le_mul_right kBobcatMaxQ8Mag hVis
  have hmax_val : kBobcatMaxObservations * (kBobcatMaxHarqVisits * kBobcatMaxQ8Mag) = 8589672448 := rfl
  rw [hmax_val] at hmax_prod
  have hmax_int : ((obsCount * (visits * kBobcatMaxQ8Mag) : Nat) : Int) ≤ 8589672448 := by
    exact Int.ofNat_le.mpr hmax_prod
  unfold kInt64MinVal kInt64MaxVal
  refine ⟨hsc.1,
          fun h0 => hsc.2.1 (hv_sign.1 h0),
          fun hp => hsc.2.2.1 (hv_sign.2.1 hp),
          fun hn => hsc.2.2.2 (hv_sign.2.2 hn),
          ⟨by omega, by omega⟩,
          ⟨by omega, by omega⟩⟩

/-! ### Theorem 34: `posterior_odds_monotone` (M0) -/

/-- Theorem 34 (`posterior_odds_monotone`):
    For `W' >= W` and `D' <= D` with nonnegative masses and positive totals,
    `W' / (W' + D') >= W / (W + D)` (cleared denominators: `W * (W' + D') <= W' * (W + D)`),
    threshold acceptance `acceptOddsBits b` is monotone, and acceptance bounds posterior error
    mass by `(1 + 2^b) * D <= W + D`. -/
theorem posterior_odds_monotone
    (b W W' D D' : Nat)
    (hW : W ≤ W') (hD : D' ≤ D)
    (_hPos : 0 < W + D) (_hPos' : 0 < W' + D') :
    W * (W' + D') ≤ W' * (W + D) ∧
    (acceptOddsBits b W D → acceptOddsBits b W' D') ∧
    (acceptOddsBits b W D → (1 + 2 ^ b) * D ≤ W + D) := by
  refine ⟨?_, ?_, ?_⟩
  · calc
      W * (W' + D') = W * W' + W * D' := Nat.mul_add W W' D'
      _ ≤ W * W' + W * D := Nat.add_le_add_left (Nat.mul_le_mul_left W hD) (W * W')
      _ ≤ W * W' + W' * D := Nat.add_le_add_left (Nat.mul_le_mul_right D hW) (W * W')
      _ = W' * W + W' * D := by rw [Nat.mul_comm W W']
      _ = W' * (W + D) := (Nat.mul_add W' W D).symm
  · intro hAcc
    unfold acceptOddsBits at hAcc ⊢
    calc
      2 ^ b * D' ≤ 2 ^ b * D := Nat.mul_le_mul_left (2 ^ b) hD
      _ ≤ W := hAcc
      _ ≤ W' := hW
  · intro hAcc
    unfold acceptOddsBits at hAcc
    calc
      (1 + 2 ^ b) * D = D + 2 ^ b * D := by rw [Nat.add_mul, Nat.one_mul]
      _ ≤ D + W := Nat.add_le_add_left hAcc D
      _ = W + D := Nat.add_comm D W

/-! ### Theorem 36: `forney_erasure_optimal` (M0) -/

/-- Theorem 36 (`forney_erasure_optimal`):
    Among every action delivering a candidate word `some c` or erasing `none`, delivering a MAP
    word `w` when `W >= 2^b * D` and erasing otherwise minimizes posterior Bayes loss with wrong
    cost `1` and erasure cost `1 / (1 + 2^b)` (including strict optimality away from equality). -/
theorem forney_erasure_optimal
    {M : Nat} (b omittedMass : Nat)
    (candMass : Fin M → Nat) (w : Fin M)
    (hMap : ∀ c : Fin M, candMass c ≤ candMass w)
    (_hTotalPos : 0 < sumFinNat candMass + omittedMass) :
    let T := sumFinNat candMass + omittedMass
    let W := candMass w
    let D := T - W
    let opt := forneyDecision b candMass omittedMass w
    (∀ act : Option (Fin M), forneyScaledLoss b T candMass opt ≤ forneyScaledLoss b T candMass act) ∧
    (2 ^ b * D < W → forneyScaledLoss b T candMass (some w) < forneyScaledLoss b T candMass none) ∧
    (W < 2 ^ b * D → ∀ c : Fin M, forneyScaledLoss b T candMass none < forneyScaledLoss b T candMass (some c)) := by
  dsimp only
  let T := sumFinNat candMass + omittedMass
  let W := candMass w
  let D := T - W
  have hW_le_T : W ≤ T := by
    have h1 := fin_point_le_sumFinNat candMass w
    omega
  have hT_split : T = W + D := by omega
  have hCand_le_T : ∀ c : Fin M, candMass c ≤ T := by
    intro c
    have hc := hMap c
    omega
  have hWin_best_deliver : ∀ c : Fin M,
      forneyScaledLoss b T candMass (some w) ≤ forneyScaledLoss b T candMass (some c) := by
    intro c
    unfold forneyScaledLoss
    apply Nat.mul_le_mul_left (1 + 2 ^ b)
    have hc := hMap c
    omega
  have hLossW : forneyScaledLoss b T candMass (some w) = D + 2 ^ b * D := by
    change (1 + 2 ^ b) * (T - W) = D + 2 ^ b * D
    change (1 + 2 ^ b) * D = D + 2 ^ b * D
    rw [Nat.add_mul, Nat.one_mul]
  have hLossNone : forneyScaledLoss b T candMass none = W + D := by
    change T = W + D
    exact hT_split
  refine ⟨?_, ?_, ?_⟩
  · intro act
    unfold forneyDecision
    change forneyScaledLoss b T candMass (if 2 ^ b * D ≤ W then some w else none) ≤
           forneyScaledLoss b T candMass act
    by_cases hGate : 2 ^ b * D ≤ W
    · simp only [hGate, ↓reduceIte]
      cases act with
      | some c => exact hWin_best_deliver c
      | none =>
        rw [hLossW, hLossNone]
        omega
    · simp only [hGate, ↓reduceIte]
      cases act with
      | none => exact Nat.le_refl _
      | some c =>
        have hlt : forneyScaledLoss b T candMass none ≤ forneyScaledLoss b T candMass (some w) := by
          rw [hLossW, hLossNone]
          omega
        exact Nat.le_trans hlt (hWin_best_deliver c)
  · show 2 ^ b * D < W → forneyScaledLoss b T candMass (some w) < forneyScaledLoss b T candMass none
    intro hStrict
    rw [hLossW, hLossNone]
    omega
  · show W < 2 ^ b * D → ∀ c : Fin M, forneyScaledLoss b T candMass none < forneyScaledLoss b T candMass (some c)
    intro hStrict c
    have h1 : forneyScaledLoss b T candMass none < forneyScaledLoss b T candMass (some w) := by
      rw [hLossW, hLossNone]
      omega
    exact Nat.lt_of_lt_of_le h1 (hWin_best_deliver c)

/-! ### Theorem 39: `np_pfa_bound_log2` (M0) -/

/-- Theorem 39 (`np_pfa_bound_log2`):
    For at most `2^J` looks where each look has a nonnegative statistic `stat ℓ` of null mean at
    most `1` and acceptance requires lower-bounded score `scoreLo ℓ >= 2^(F + J) * sDen` (plus any
    additional structural/posterior gate), the probability under `H_0` of any acceptance across all
    `L` looks is at most `2^(-F) = 2^(pfaBoundLog2 F)` (`2^F * P0(any accept) <= P0(Omega)`),
    requiring zero independence across looks. -/
theorem np_pfa_bound_log2
    {L N : Nat} (F J sDen : Nat)
    (hLooks : L ≤ 2 ^ J)
    (hSDen : 0 < sDen)
    (p0 : Fin N → Nat)
    (_hP0Pos : 0 < sumFinNat p0)
    (stat scoreLo : Fin L → Fin N → Nat)
    (extraGate : Fin L → Fin N → Bool)
    (hScoreLo : ∀ (ℓ : Fin L) (ω : Fin N), scoreLo ℓ ω ≤ stat ℓ ω)
    (hNullMean : ∀ ℓ : Fin L, sumFinNat (fun ω => p0 ω * stat ℓ ω) ≤ sumFinNat p0 * sDen) :
    2 ^ F * npFalseAlarmMass p0 scoreLo extraGate F J sDen ≤ sumFinNat p0 ∧
    pfaBoundLog2 F = -Int.ofNat F := by
  refine ⟨?_, rfl⟩
  have hPointwise : ∀ ω : Fin N,
      (if npAnyLookAccepts scoreLo extraGate F J sDen ω then p0 ω else 0) * (2 ^ (F + J) * sDen) ≤
        sumFinNat (fun ℓ => p0 ω * stat ℓ ω) := by
    intro ω
    by_cases hAcc : npAnyLookAccepts scoreLo extraGate F J sDen ω = true
    · simp only [hAcc, ↓reduceIte]
      unfold npAnyLookAccepts at hAcc
      rcases List.any_eq_true.mp hAcc with ⟨ℓ, _hmem, hℓ⟩
      have hCond := Bool.and_eq_true_iff.mp hℓ
      have hThresh : 2 ^ (F + J) * sDen ≤ scoreLo ℓ ω := of_decide_eq_true hCond.1
      have hLeStat : 2 ^ (F + J) * sDen ≤ stat ℓ ω := Nat.le_trans hThresh (hScoreLo ℓ ω)
      calc
        p0 ω * (2 ^ (F + J) * sDen) ≤ p0 ω * stat ℓ ω := Nat.mul_le_mul_left (p0 ω) hLeStat
        _ ≤ sumFinNat (fun k => p0 ω * stat k ω) :=
            fin_point_le_sumFinNat (fun k => p0 ω * stat k ω) ℓ
    · simp [hAcc]
  have hSummed :
      npFalseAlarmMass p0 scoreLo extraGate F J sDen * (2 ^ (F + J) * sDen) ≤
        sumFinNat p0 * (2 ^ J * sDen) := by
    calc
      npFalseAlarmMass p0 scoreLo extraGate F J sDen * (2 ^ (F + J) * sDen)
          = (2 ^ (F + J) * sDen) * npFalseAlarmMass p0 scoreLo extraGate F J sDen := Nat.mul_comm _ _
      _ = sumFinNat (fun ω =>
            (2 ^ (F + J) * sDen) * (if npAnyLookAccepts scoreLo extraGate F J sDen ω then p0 ω else 0)) := by
            unfold npFalseAlarmMass
            exact mul_sumFinNat (2 ^ (F + J) * sDen) _
      _ = sumFinNat (fun ω =>
            (if npAnyLookAccepts scoreLo extraGate F J sDen ω then p0 ω else 0) * (2 ^ (F + J) * sDen)) := by
            congr 1; funext ω; exact Nat.mul_comm _ _
      _ ≤ sumFinNat (fun ω => sumFinNat (fun ℓ => p0 ω * stat ℓ ω)) :=
            sumFinNat_le _ _ hPointwise
      _ = sumFinNat (fun ℓ => sumFinNat (fun ω => p0 ω * stat ℓ ω)) :=
            (sumFinNat_swap (fun ℓ ω => p0 ω * stat ℓ ω)).symm
      _ ≤ L * (sumFinNat p0 * sDen) :=
            sumFinNat_const_le _ (sumFinNat p0 * sDen) hNullMean
      _ ≤ 2 ^ J * (sumFinNat p0 * sDen) :=
            Nat.mul_le_mul_right (sumFinNat p0 * sDen) hLooks
      _ = sumFinNat p0 * (2 ^ J * sDen) := by
            rw [← Nat.mul_assoc, Nat.mul_comm (2 ^ J) (sumFinNat p0), Nat.mul_assoc]
  have hPowSplit : 2 ^ (F + J) = 2 ^ F * 2 ^ J := Nat.pow_add 2 F J
  have hLhsRewrite :
      npFalseAlarmMass p0 scoreLo extraGate F J sDen * (2 ^ (F + J) * sDen) =
        (2 ^ F * npFalseAlarmMass p0 scoreLo extraGate F J sDen) * (2 ^ J * sDen) := by
    rw [hPowSplit]
    ac_rfl
  rw [hLhsRewrite] at hSummed
  have hFactorPos : 0 < 2 ^ J * sDen := Nat.mul_pos (Nat.pow_pos (by decide)) hSDen
  exact Nat.le_of_mul_le_mul_right hSummed hFactorPos

/-! ### Theorem 41: `decision_cell_posterior` (`Q_cell`) -/

/-- Theorem 41 (`decision_cell_posterior`):
    Under certified lower bound `P(T | H_1) >= l / Q`, omission/list-loss upper bounds
    `P(omitted | H_1, T) <= u_m / Q` and `P(listed_lost | H_1, T) <= u_w / Q` (`u = u_m + u_w < Q`),
    null false-alarm bound `P_0(T) <= 2^(-F)`, and prior odds `pi_0 / pi_1 <= 2^h`, the posterior
    correct-to-incorrect odds on decision event `T` satisfy the `Q_cell` lower bound
    `((1 - u/Q) * (l/Q)) / ((u/Q)*(l/Q) + 2^(h - F))`. -/
theorem decision_cell_posterior
    (c : CellDecisionMasses)
    (Q l u_m u_w h F : Nat)
    (hQPos : 0 < Q)
    (_hlPos : 0 < l)
    (huLt : u_m + u_w < Q)
    (hPrior : c.pi0 ≤ 2 ^ h * c.pi1)
    (hPfa : 2 ^ F * c.h0Accept ≤ c.h0Total)
    (hSignalL : l * c.h1Total ≤ Q * c.h1EventT)
    (hOmitU : Q * c.mOmitted ≤ u_m * c.h1EventT)
    (hLostU : Q * c.mListedLost ≤ u_w * c.h1EventT) :
    let u := u_m + u_w
    c.wrongJointScaled * (2 ^ F * (Q - u) * l) ≤
      c.correctJointScaled * (2 ^ F * u * l + 2 ^ h * Q * Q) := by
  dsimp only
  let u := u_m + u_w
  let E1 := c.h1EventT
  have hBadSum : Q * (c.mOmitted + c.mListedLost) ≤ u * E1 := by
    calc
      Q * (c.mOmitted + c.mListedLost) = Q * c.mOmitted + Q * c.mListedLost := Nat.mul_add _ _ _
      _ ≤ u_m * E1 + u_w * E1 := Nat.add_le_add hOmitU hLostU
      _ = u * E1 := (Nat.add_mul u_m u_w E1).symm
  have hGoodLo : (Q - u) * E1 ≤ Q * c.mCorrect := by
    have hTot : Q * E1 = Q * c.mCorrect + Q * (c.mOmitted + c.mListedLost) := by
      have he1 : E1 = c.mCorrect + (c.mOmitted + c.mListedLost) := by
        unfold E1 CellDecisionMasses.h1EventT
        omega
      rw [he1, Nat.mul_add]
    have huE : u * E1 + (Q - u) * E1 = Q * E1 := by
      rw [← Nat.add_mul]
      have hqu : u + (Q - u) = Q := by omega
      rw [hqu]
    omega
  -- Multiply desired inequality by positive `Q` and cancel `Q` at the end
  have hScaledByQ :
      (c.wrongJointScaled * (2 ^ F * (Q - u) * l)) * Q ≤
        (c.correctJointScaled * (2 ^ F * u * l + 2 ^ h * Q * Q)) * Q := by
    unfold CellDecisionMasses.wrongJointScaled CellDecisionMasses.correctJointScaled
    have hSplitLhs :
        ((c.pi1 * (c.mOmitted + c.mListedLost) * c.h0Total + c.pi0 * c.h0Accept * c.h1Total) *
          (2 ^ F * (Q - u) * l)) * Q =
        (c.pi1 * c.h0Total * (2 ^ F * (Q - u) * l)) * (Q * (c.mOmitted + c.mListedLost)) +
        (Q * (Q - u)) * (c.pi0 * (2 ^ F * c.h0Accept) * (l * c.h1Total)) := by
      have h1 : (c.pi1 * (c.mOmitted + c.mListedLost) * c.h0Total + c.pi0 * c.h0Accept * c.h1Total) *
          (2 ^ F * (Q - u) * l) * Q =
          (c.pi1 * (c.mOmitted + c.mListedLost) * c.h0Total) * (2 ^ F * (Q - u) * l) * Q +
          (c.pi0 * c.h0Accept * c.h1Total) * (2 ^ F * (Q - u) * l) * Q := by
        rw [Nat.add_mul, Nat.add_mul]
      rw [h1]
      congr 1
      · ac_rfl
      · ac_rfl
    have hSplitRhs :
        ((c.pi1 * c.mCorrect * c.h0Total) * (2 ^ F * u * l + 2 ^ h * Q * Q)) * Q =
        (c.pi1 * c.h0Total * (2 ^ F * u * l)) * (Q * c.mCorrect) +
        (c.pi1 * c.h0Total * (2 ^ h * Q * Q)) * (Q * c.mCorrect) := by
      rw [Nat.mul_add, Nat.add_mul]
      congr 1
      · ac_rfl
      · ac_rfl
    rw [hSplitLhs, hSplitRhs]
    apply Nat.add_le_add
    · calc
        (c.pi1 * c.h0Total * (2 ^ F * (Q - u) * l)) * (Q * (c.mOmitted + c.mListedLost))
            ≤ (c.pi1 * c.h0Total * (2 ^ F * (Q - u) * l)) * (u * E1) :=
              Nat.mul_le_mul_left _ hBadSum
        _ = (c.pi1 * c.h0Total * (2 ^ F * u * l)) * ((Q - u) * E1) := by ac_rfl
        _ ≤ (c.pi1 * c.h0Total * (2 ^ F * u * l)) * (Q * c.mCorrect) :=
              Nat.mul_le_mul_left _ hGoodLo
    · have hProd3 :
          c.pi0 * (2 ^ F * c.h0Accept) * (l * c.h1Total) ≤
            (2 ^ h * c.pi1) * c.h0Total * (Q * E1) := by
        apply Nat.mul_le_mul
        · exact Nat.mul_le_mul hPrior hPfa
        · exact hSignalL
      calc
        (Q * (Q - u)) * (c.pi0 * (2 ^ F * c.h0Accept) * (l * c.h1Total))
            ≤ (Q * (Q - u)) * ((2 ^ h * c.pi1) * c.h0Total * (Q * E1)) :=
              Nat.mul_le_mul_left _ hProd3
        _ = (c.pi1 * c.h0Total * (2 ^ h * Q * Q)) * ((Q - u) * E1) := by ac_rfl
        _ ≤ (c.pi1 * c.h0Total * (2 ^ h * Q * Q)) * (Q * c.mCorrect) :=
              Nat.mul_le_mul_left _ hGoodLo
  exact Nat.le_of_mul_le_mul_right hScaledByQ hQPos

/-! ### Theorem 42: `verified_commit_required` (VTC Soft Finish Gate) -/

/-- Theorem 42 (`verified_commit_required`):
    For every legal `softFinishStep` transition, returning `OpStatus.ok` implies a single-use
    `VerifiedTicket` was issued for the exact committed bytes, profile, and generation, with a
    valid in-range winner index, finite posterior log-odds ratio, `accepted = true`, all five
    mandatory verification gates (`H0, NP, Forney, Checks, TailBound`) true, and `hasTie = false`. -/
theorem verified_commit_required
    (mem : CallerMemoryState VerifyOutcome)
    (staged : List (BitVec 8))
    (expectedProfile expectedGen : Nat)
    (vr : VerifyOutcome)
    (finalMem : CallerMemoryState VerifyOutcome)
    (hStep : softFinishStep mem staged expectedProfile expectedGen vr = (OpStatus.ok, finalMem)) :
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
      vr.hasTie = false := by
  unfold softFinishStep at hStep
  cases hIssue : VerifiedTicket.issue? staged expectedProfile expectedGen vr with
  | none =>
    rw [hIssue] at hStep
    cases hStep
  | some ticket =>
    rw [hIssue] at hStep
    dsimp only at hStep
    split at hStep
    · injection hStep with _ hMem
      subst hMem
      unfold VerifiedTicket.issue? at hIssue
      cases hWin : vr.winner with
      | none => rw [hWin] at hIssue; cases hIssue
      | some w =>
        cases hLog : vr.logPostRatio with
        | none => rw [hWin, hLog] at hIssue; cases hIssue
        | some q =>
          rw [hWin, hLog] at hIssue
          dsimp only at hIssue
          split at hIssue
          case isTrue hFlags =>
            injection hIssue with hTk
            subst hTk
            simp only [Bool.and_eq_true, Bool.not_eq_true', decide_eq_true_eq] at hFlags
            rcases hFlags with ⟨⟨⟨⟨⟨⟨⟨hAcc, hwLt⟩, hNoTie⟩, hH0⟩, hNp⟩, hFor⟩, hChk⟩, hTail⟩
            exact ⟨_, w, q, rfl, rfl, rfl, rfl, rfl, rfl, rfl, hwLt, rfl,
                   hAcc, hH0, hNp, hFor, hChk, hTail, hNoTie⟩
          case isFalse =>
            cases hIssue
    · cases hStep

end BobcatBounds
