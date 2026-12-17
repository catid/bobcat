/-
  BobcatBounds/Verify.lean
  Complete `bobcat_verify` Theorem Suite (`12 / 12`, Section 6.6):
    31 `llr_clamp_safe`
    32 `logadd_table_encloses`
    33 `lse_fold_sound`
    34 `posterior_odds_monotone`
    35 `posterior_tail_conservative`
    36 `forney_erasure_optimal`
    37 `np_likelihood_optimal`
    38 `sign_mixture_null_mean`
    39 `np_pfa_bound_log2`
    40 `joint_check_no_double_credit`
    41 `decision_cell_posterior`
    42 `verified_commit_required`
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

/-! ### Theorem 32: `logadd_table_encloses` (`src/generated/logadd.inc`) -/

private def pow256Fast (x : Nat) : Nat :=
  let x2 := x * x
  let x4 := x2 * x2
  let x8 := x4 * x4
  let x16 := x8 * x8
  let x32 := x16 * x16
  let x64 := x32 * x32
  let x128 := x64 * x64
  x128 * x128

private theorem pow256Fast_eq_pow (x : Nat) : pow256Fast x = x ^ 256 := by
  unfold pow256Fast
  dsimp only
  have hsq : ∀ u : Nat, ∀ n : Nat, (u ^ n) * (u ^ n) = u ^ (n + n) := by
    intro u n
    rw [Nat.pow_add]
  have h1 : x * x = x ^ 2 := by rw [Nat.pow_succ, Nat.pow_one]
  rw [h1, hsq, hsq, hsq, hsq, hsq, hsq, hsq]

private theorem nat_pow_mono_le {a b : Nat} (h : a ≤ b) (n : Nat) : a ^ n ≤ b ^ n := by
  induction n with
  | zero => exact Nat.le_refl 1
  | succ k ih =>
    rw [Nat.pow_succ, Nat.pow_succ]
    exact Nat.mul_le_mul ih h

private theorem nat_pow_strict_mono {a b n : Nat} (hn : 0 < n) (hab : a < b) : a ^ n < b ^ n := by
  cases n with
  | zero => omega
  | succ k =>
    induction k with
    | zero => simpa using hab
    | succ m ih =>
      have hm_lt : a ^ (m + 1) < b ^ (m + 1) := ih (by omega)
      have hb_pos : 0 < b := by omega
      calc
        a ^ (m + 2) = a ^ (m + 1) * a := Nat.pow_succ a (m + 1)
        _ ≤ a ^ (m + 1) * b := Nat.mul_le_mul_left _ (Nat.le_of_lt hab)
        _ < b ^ (m + 1) * b := Nat.mul_lt_mul_of_pos_right hm_lt hb_pos
        _ = b ^ (m + 2) := (Nat.pow_succ b (m + 1)).symm

private theorem nat_le_of_pow_le_pow {a b n : Nat} (hn : 0 < n) (h : a ^ n ≤ b ^ n) : a ≤ b := by
  by_cases hab : a ≤ b
  · exact hab
  · have hba : b < a := by omega
    have hlt := nat_pow_strict_mono hn hba
    omega

private theorem one_shiftLeft_eq_pow2 (n : Nat) : (1 <<< n) = 2 ^ n := by
  rw [Nat.shiftLeft_eq, Nat.one_mul]

private theorem toNat_add_drop_eq {fl drop tot : Nat} {e : Int}
    (h0 : 0 ≤ Int.ofNat fl + e) (heq : e + Int.ofNat drop = Int.ofNat tot) :
    (Int.ofNat fl + e).toNat + drop = fl + tot := by
  simp only [Int.ofNat_eq_natCast] at *
  omega

private theorem mul_swap3 (a b c : Nat) : (a * b) * c = (b * c) * a := by ac_rfl
private theorem mul_assoc4 (a b c d : Nat) : (a * b) * (c * d) = a * ((b * c) * d) := by ac_rfl
private theorem mul_comm_left (a b c : Nat) : (a * b) * c = b * (a * c) := by ac_rfl

private theorem pow_256_64_swap (j p : Nat) :
    (p * 2 ^ 64) ^ 256 * 2 ^ j = (2 ^ j * p ^ 256) * 2 ^ (256 * 64) := by
  rw [Nat.mul_pow, ← Nat.pow_mul, Nat.mul_comm 64 256, ← mul_swap3]

private theorem pow_pow_comm (a b : Nat) : (2 ^ a) ^ b = 2 ^ (b * a) := by
  rw [← Nat.pow_mul, Nat.mul_comm]

private theorem lt_of_mul_lt_mul_right_nat {a b c : Nat} (h : a * c < b * c) : a < b := by
  by_cases hge : b ≤ a
  · have hbad := Nat.mul_le_mul_right c hge
    omega
  · omega

private theorem gap_le_mul_ceil256 (gap : Nat) : gap ≤ 256 * ((gap + 255) / 256) := by
  have hdiv := Nat.div_add_mod (gap + 255) 256
  have hmod := Nat.mod_lt (gap + 255) (by decide : 0 < 256)
  omega

private def sqLoStep64 (m : Nat) (e : Int) : Nat × Int :=
  let sq := m * m
  if (sq >>> 129) == 0 then
    (sq >>> 64, 2 * e - 64)
  else
    (sq >>> 65, 2 * e - 65)

private def sqHiStep64 (m : Nat) (e : Int) : Nat × Int :=
  let sq := m * m
  if (sq >>> 129) == 0 then
    ((sq + ((1 <<< 64) - 1)) >>> 64, 2 * e - 64)
  else
    ((sq + ((1 <<< 65) - 1)) >>> 65, 2 * e - 65)

private def iterSqLo64 : Nat → Nat → Int → Nat × Int
  | 0, m, e => (m, e)
  | k + 1, m, e =>
      let p := sqLoStep64 m e
      iterSqLo64 k p.1 p.2

private def iterSqHi64 : Nat → Nat → Int → Nat × Int
  | 0, m, e => (m, e)
  | k + 1, m, e =>
      let p := sqHiStep64 m e
      iterSqHi64 k p.1 p.2

private def checkOneRoot256 (rem : Nat) : Bool :=
  let rlo := natTreeGetAt 8 kLogAddRootLo64Tree rem
  let rhi := natTreeGetAt 8 kLogAddRootHi64Tree rem
  let target := 1 <<< (256 * 64)
  decide (((pow256Fast rlo) <<< rem) ≤ target) &&
  decide (target ≤ ((pow256Fast rhi) <<< rem))

private def checkRootsPow2 : Nat → Nat → Bool
  | 0, rem => checkOneRoot256 rem
  | d + 1, base => checkRootsPow2 d base && checkRootsPow2 d (base + (1 <<< d))

private theorem checkRootsPow2_certified : checkRootsPow2 8 0 = true :=
  @Eq.refl Bool true

private theorem checkOneRoot256_all (rem : Nat) (hrem : rem < 256) :
    checkOneRoot256 rem = true := by
  have hgen : ∀ d base j, checkRootsPow2 d base = true → base ≤ j → j < base + (1 <<< d) →
      checkOneRoot256 j = true := by
    intro d
    induction d with
    | zero =>
      intro base j h hlo hhi
      have heq : j = base := by
        have h1 : 1 <<< 0 = 1 := rfl
        omega
      subst heq; exact h
    | succ k ih =>
      intro base j h hlo hhi
      have hsplit : 1 <<< (k + 1) = (1 <<< k) + (1 <<< k) := by
        simp only [Nat.shiftLeft_eq]; rw [Nat.pow_succ]; omega
      have hand := Bool.and_eq_true_iff.mp h
      by_cases hmid : j < base + (1 <<< k)
      · exact ih base j hand.1 hlo hmid
      · exact ih (base + (1 <<< k)) j hand.2 (by omega) (by omega)
  exact hgen 8 0 rem checkRootsPow2_certified (Nat.zero_le rem) (by change rem < 256; exact hrem)

private def checkOneLogAddJ (j : Nat) : Bool :=
  if j == 0 then
    (kLogAddFloorQ16 0 == 65536) && (kLogAddCeilQ16 0 == 65536)
  else if decide (8192 < j) then
    true
  else
    let fl := kLogAddFloorQ16 j
    let cl := kLogAddCeilQ16 j
    let q := j / 256
    let rem := j % 256
    let rlo := natTreeGetAt 8 kLogAddRootLo64Tree rem
    let rhi := natTreeGetAt 8 kLogAddRootHi64Tree rem
    let m0_lo := (1 <<< 64) + (rlo >>> q)
    let (m16_lo, e16_lo) := iterSqLo64 16 m0_lo 64
    let sh_lo := Int.ofNat fl + e16_lo
    let ok_lo := decide (0 ≤ sh_lo) && decide ((1 <<< sh_lo.toNat) ≤ m16_lo)
    let m0_hi := (1 <<< 64) + ((rhi + ((1 <<< q) - 1)) >>> q)
    let (m16_hi, e16_hi) := iterSqHi64 16 m0_hi 64
    let sh_hi := Int.ofNat cl + e16_hi
    let ok_hi := decide (0 ≤ sh_hi) && decide (m16_hi ≤ (1 <<< sh_hi.toNat))
    (cl == fl + 1) && ok_lo && ok_hi

private def checkLogAddPow2 : Nat → Nat → Bool
  | 0, j => checkOneLogAddJ j
  | d + 1, base => checkLogAddPow2 d base && checkLogAddPow2 d (base + (1 <<< d))

private theorem logadd_blk_0 : checkLogAddPow2 10 0    = true := @Eq.refl Bool true
private theorem logadd_blk_1 : checkLogAddPow2 10 1024 = true := @Eq.refl Bool true
private theorem logadd_blk_2 : checkLogAddPow2 10 2048 = true := @Eq.refl Bool true
private theorem logadd_blk_3 : checkLogAddPow2 10 3072 = true := @Eq.refl Bool true
private theorem logadd_blk_4 : checkLogAddPow2 10 4096 = true := @Eq.refl Bool true
private theorem logadd_blk_5 : checkLogAddPow2 10 5120 = true := @Eq.refl Bool true
private theorem logadd_blk_6 : checkLogAddPow2 10 6144 = true := @Eq.refl Bool true
private theorem logadd_blk_7 : checkLogAddPow2 10 7168 = true := @Eq.refl Bool true
private theorem logadd_8192  : checkOneLogAddJ 8192    = true := @Eq.refl Bool true

private theorem of_checkLogAddPow2 :
    ∀ d base j, checkLogAddPow2 d base = true → base ≤ j → j < base + (1 <<< d) →
      checkOneLogAddJ j = true := by
  intro d
  induction d with
  | zero =>
    intro base j h hlo hhi
    have heq : j = base := by
      have h1 : 1 <<< 0 = 1 := rfl
      omega
    subst heq; exact h
  | succ k ih =>
    intro base j h hlo hhi
    have hsplit : 1 <<< (k + 1) = (1 <<< k) + (1 <<< k) := by
      simp only [Nat.shiftLeft_eq]; rw [Nat.pow_succ]; omega
    have hand := Bool.and_eq_true_iff.mp h
    by_cases hmid : j < base + (1 <<< k)
    · exact ih base j hand.1 hlo hmid
    · exact ih (base + (1 <<< k)) j hand.2 (by omega) (by omega)

private theorem checkOneLogAddJ_all (j : Nat) (hj : j ≤ 8192) :
    checkOneLogAddJ j = true := by
  have h10 : 1 <<< 10 = 1024 := rfl
  by_cases h0 : j < 1024
  · exact of_checkLogAddPow2 10 0 j logadd_blk_0 (Nat.zero_le j) (by omega)
  · by_cases h1 : j < 2048
    · exact of_checkLogAddPow2 10 1024 j logadd_blk_1 (by omega) (by omega)
    · by_cases h2 : j < 3072
      · exact of_checkLogAddPow2 10 2048 j logadd_blk_2 (by omega) (by omega)
      · by_cases h3 : j < 4096
        · exact of_checkLogAddPow2 10 3072 j logadd_blk_3 (by omega) (by omega)
        · by_cases h4 : j < 5120
          · exact of_checkLogAddPow2 10 4096 j logadd_blk_4 (by omega) (by omega)
          · by_cases h5 : j < 6144
            · exact of_checkLogAddPow2 10 5120 j logadd_blk_5 (by omega) (by omega)
            · by_cases h6 : j < 7168
              · exact of_checkLogAddPow2 10 6144 j logadd_blk_6 (by omega) (by omega)
              · by_cases h7 : j < 8192
                · exact of_checkLogAddPow2 10 7168 j logadd_blk_7 (by omega) (by omega)
                · have heq : j = 8192 := by omega
                  subst heq
                  exact logadd_8192

private theorem sqLoStep64_invariant (m : Nat) (e : Int) :
    ((sqLoStep64 m e).2 = 2 * e - 64 ∧ (sqLoStep64 m e).1 * (2 ^ 64) ≤ m * m) ∨
    ((sqLoStep64 m e).2 = 2 * e - 65 ∧ (sqLoStep64 m e).1 * (2 ^ 65) ≤ m * m) := by
  unfold sqLoStep64
  dsimp only
  split
  · left
    refine ⟨rfl, ?_⟩
    rw [Nat.shiftRight_eq_div_pow]
    exact Nat.div_mul_le_self (m * m) (2 ^ 64)
  · right
    refine ⟨rfl, ?_⟩
    rw [Nat.shiftRight_eq_div_pow]
    exact Nat.div_mul_le_self (m * m) (2 ^ 65)

private theorem ceil_shr_mul_ge (x s : Nat) :
    x ≤ ((x + ((1 <<< s) - 1)) >>> s) * (2 ^ s) := by
  rw [one_shiftLeft_eq_pow2, Nat.shiftRight_eq_div_pow]
  have hpos : 0 < 2 ^ s := Nat.pow_pos (by decide)
  have hdiv := Nat.div_add_mod (x + (2 ^ s - 1)) (2 ^ s)
  have hmod : (x + (2 ^ s - 1)) % (2 ^ s) < 2 ^ s := Nat.mod_lt _ hpos
  rw [Nat.mul_comm]
  omega

private theorem sqHiStep64_invariant (m : Nat) (e : Int) :
    ((sqHiStep64 m e).2 = 2 * e - 64 ∧ m * m ≤ (sqHiStep64 m e).1 * (2 ^ 64)) ∨
    ((sqHiStep64 m e).2 = 2 * e - 65 ∧ m * m ≤ (sqHiStep64 m e).1 * (2 ^ 65)) := by
  unfold sqHiStep64
  dsimp only
  split
  · left
    exact ⟨rfl, ceil_shr_mul_ge (m * m) 64⟩
  · right
    exact ⟨rfl, ceil_shr_mul_ge (m * m) 65⟩

private theorem iterSqLo64_sound (k m0 : Nat) :
    ∃ drop : Nat,
      (iterSqLo64 k m0 64).2 + Int.ofNat drop = Int.ofNat (2 ^ k * 64) ∧
      (iterSqLo64 k m0 64).1 * (2 ^ drop) ≤ m0 ^ (2 ^ k) := by
  have hgen : ∀ (steps : Nat) (m : Nat) (e : Int),
      ∃ drop : Nat,
        (iterSqLo64 steps m e).2 + Int.ofNat drop = (2 ^ steps : Nat) * e ∧
        (iterSqLo64 steps m e).1 * (2 ^ drop) ≤ m ^ (2 ^ steps) := by
    intro steps
    induction steps with
    | zero =>
      intro m e
      refine ⟨0, ?_, ?_⟩ <;> simp [iterSqLo64]
    | succ s ih =>
      intro m e
      simp only [iterSqLo64]
      rcases sqLoStep64_invariant m e with ⟨he, hm⟩ | ⟨he, hm⟩
      · rcases ih (sqLoStep64 m e).1 (sqLoStep64 m e).2 with ⟨d2, hd2_eq, hd2_le⟩
        refine ⟨2 ^ s * 64 + d2, ?_, ?_⟩
        · conv at hd2_eq => rhs; rw [he]
          simp only [Int.ofNat_eq_natCast] at hd2_eq ⊢
          rw [Nat.pow_succ]
          push_cast at hd2_eq ⊢
          rw [Int.mul_sub, ← Int.mul_assoc] at hd2_eq
          omega
        · calc
            (iterSqLo64 s (sqLoStep64 m e).1 (sqLoStep64 m e).2).1 * 2 ^ (2 ^ s * 64 + d2)
                = ((iterSqLo64 s (sqLoStep64 m e).1 (sqLoStep64 m e).2).1 * 2 ^ d2) * (2 ^ 64) ^ (2 ^ s) := by
                  rw [Nat.pow_add, Nat.mul_comm (2 ^ s) 64, Nat.pow_mul]
                  ac_rfl
            _ ≤ ((sqLoStep64 m e).1 ^ (2 ^ s)) * (2 ^ 64) ^ (2 ^ s) :=
                  Nat.mul_le_mul_right _ hd2_le
            _ = ((sqLoStep64 m e).1 * 2 ^ 64) ^ (2 ^ s) := (Nat.mul_pow _ _ _).symm
            _ ≤ (m * m) ^ (2 ^ s) := nat_pow_mono_le hm (2 ^ s)
            _ = m ^ (2 ^ (s + 1)) := by
                  have h2 : m * m = m ^ 2 := by rw [Nat.pow_succ, Nat.pow_one]
                  rw [h2, ← Nat.pow_mul, Nat.pow_succ, Nat.mul_comm 2 (2 ^ s)]
      · rcases ih (sqLoStep64 m e).1 (sqLoStep64 m e).2 with ⟨d2, hd2_eq, hd2_le⟩
        refine ⟨2 ^ s * 65 + d2, ?_, ?_⟩
        · conv at hd2_eq => rhs; rw [he]
          simp only [Int.ofNat_eq_natCast] at hd2_eq ⊢
          rw [Nat.pow_succ]
          push_cast at hd2_eq ⊢
          rw [Int.mul_sub, ← Int.mul_assoc] at hd2_eq
          omega
        · calc
            (iterSqLo64 s (sqLoStep64 m e).1 (sqLoStep64 m e).2).1 * 2 ^ (2 ^ s * 65 + d2)
                = ((iterSqLo64 s (sqLoStep64 m e).1 (sqLoStep64 m e).2).1 * 2 ^ d2) * (2 ^ 65) ^ (2 ^ s) := by
                  rw [Nat.pow_add, Nat.mul_comm (2 ^ s) 65, Nat.pow_mul]
                  ac_rfl
            _ ≤ ((sqLoStep64 m e).1 ^ (2 ^ s)) * (2 ^ 65) ^ (2 ^ s) :=
                  Nat.mul_le_mul_right _ hd2_le
            _ = ((sqLoStep64 m e).1 * 2 ^ 65) ^ (2 ^ s) := (Nat.mul_pow _ _ _).symm
            _ ≤ (m * m) ^ (2 ^ s) := nat_pow_mono_le hm (2 ^ s)
            _ = m ^ (2 ^ (s + 1)) := by
                  have h2 : m * m = m ^ 2 := by rw [Nat.pow_succ, Nat.pow_one]
                  rw [h2, ← Nat.pow_mul, Nat.pow_succ, Nat.mul_comm 2 (2 ^ s)]
  rcases hgen k m0 64 with ⟨drop, heq, hle⟩
  refine ⟨drop, ?_, hle⟩
  have hc : ((2 ^ k : Nat) : Int) * 64 = Int.ofNat (2 ^ k * 64) := by
    simp only [Int.ofNat_eq_natCast]; push_cast; rfl
  omega

private theorem iterSqHi64_sound (k m0 : Nat) :
    ∃ drop : Nat,
      (iterSqHi64 k m0 64).2 + Int.ofNat drop = Int.ofNat (2 ^ k * 64) ∧
      m0 ^ (2 ^ k) ≤ (iterSqHi64 k m0 64).1 * (2 ^ drop) := by
  have hgen : ∀ (steps : Nat) (m : Nat) (e : Int),
      ∃ drop : Nat,
        (iterSqHi64 steps m e).2 + Int.ofNat drop = (2 ^ steps : Nat) * e ∧
        m ^ (2 ^ steps) ≤ (iterSqHi64 steps m e).1 * (2 ^ drop) := by
    intro steps
    induction steps with
    | zero =>
      intro m e
      refine ⟨0, ?_, ?_⟩ <;> simp [iterSqHi64]
    | succ s ih =>
      intro m e
      simp only [iterSqHi64]
      rcases sqHiStep64_invariant m e with ⟨he, hm⟩ | ⟨he, hm⟩
      · rcases ih (sqHiStep64 m e).1 (sqHiStep64 m e).2 with ⟨d2, hd2_eq, hd2_le⟩
        refine ⟨2 ^ s * 64 + d2, ?_, ?_⟩
        · conv at hd2_eq => rhs; rw [he]
          simp only [Int.ofNat_eq_natCast] at hd2_eq ⊢
          rw [Nat.pow_succ]
          push_cast at hd2_eq ⊢
          rw [Int.mul_sub, ← Int.mul_assoc] at hd2_eq
          omega
        · calc
            m ^ (2 ^ (s + 1)) = (m * m) ^ (2 ^ s) := by
              have h2 : m * m = m ^ 2 := by rw [Nat.pow_succ, Nat.pow_one]
              rw [h2, ← Nat.pow_mul, Nat.pow_succ, Nat.mul_comm 2 (2 ^ s)]
            _ ≤ ((sqHiStep64 m e).1 * 2 ^ 64) ^ (2 ^ s) := nat_pow_mono_le hm (2 ^ s)
            _ = ((sqHiStep64 m e).1 ^ (2 ^ s)) * (2 ^ 64) ^ (2 ^ s) := Nat.mul_pow _ _ _
            _ ≤ ((iterSqHi64 s (sqHiStep64 m e).1 (sqHiStep64 m e).2).1 * 2 ^ d2) * (2 ^ 64) ^ (2 ^ s) :=
                  Nat.mul_le_mul_right _ hd2_le
            _ = (iterSqHi64 s (sqHiStep64 m e).1 (sqHiStep64 m e).2).1 * 2 ^ (2 ^ s * 64 + d2) := by
                  rw [Nat.pow_add, Nat.mul_comm (2 ^ s) 64, Nat.pow_mul]
                  ac_rfl
      · rcases ih (sqHiStep64 m e).1 (sqHiStep64 m e).2 with ⟨d2, hd2_eq, hd2_le⟩
        refine ⟨2 ^ s * 65 + d2, ?_, ?_⟩
        · conv at hd2_eq => rhs; rw [he]
          simp only [Int.ofNat_eq_natCast] at hd2_eq ⊢
          rw [Nat.pow_succ]
          push_cast at hd2_eq ⊢
          rw [Int.mul_sub, ← Int.mul_assoc] at hd2_eq
          omega
        · calc
            m ^ (2 ^ (s + 1)) = (m * m) ^ (2 ^ s) := by
              have h2 : m * m = m ^ 2 := by rw [Nat.pow_succ, Nat.pow_one]
              rw [h2, ← Nat.pow_mul, Nat.pow_succ, Nat.mul_comm 2 (2 ^ s)]
            _ ≤ ((sqHiStep64 m e).1 * 2 ^ 65) ^ (2 ^ s) := nat_pow_mono_le hm (2 ^ s)
            _ = ((sqHiStep64 m e).1 ^ (2 ^ s)) * (2 ^ 65) ^ (2 ^ s) := Nat.mul_pow _ _ _
            _ ≤ ((iterSqHi64 s (sqHiStep64 m e).1 (sqHiStep64 m e).2).1 * 2 ^ d2) * (2 ^ 65) ^ (2 ^ s) :=
                  Nat.mul_le_mul_right _ hd2_le
            _ = (iterSqHi64 s (sqHiStep64 m e).1 (sqHiStep64 m e).2).1 * 2 ^ (2 ^ s * 65 + d2) := by
                  rw [Nat.pow_add, Nat.mul_comm (2 ^ s) 65, Nat.pow_mul]
                  ac_rfl
  rcases hgen k m0 64 with ⟨drop, heq, hle⟩
  refine ⟨drop, ?_, hle⟩
  have hc : ((2 ^ k : Nat) : Int) * 64 = Int.ofNat (2 ^ k * 64) := by
    simp only [Int.ofNat_eq_natCast]; push_cast; rfl
  omega

private def checkFarTail32 : Bool :=
  let m0 := (1 <<< 64) + (1 <<< 32)
  let (m16, e16) := iterSqHi64 16 m0 64
  let sh := (1 : Int) + e16
  decide (0 ≤ sh) && decide (m16 < (1 <<< sh.toNat))

private theorem checkFarTail32_certified : checkFarTail32 = true :=
  @Eq.refl Bool true

private theorem pow_256_256 (x : Nat) : (x ^ 256) ^ 256 = x ^ 65536 := by
  have h : 256 * 256 = 65536 := rfl
  rw [← Nat.pow_mul, h]

private theorem pow_add_pow_comm (fl a b : Nat) :
    2 ^ fl * (2 ^ a) ^ b = 2 ^ (fl + b * a) := by
  rw [← Nat.pow_mul, Nat.mul_comm a b, ← Nat.pow_add]

private theorem iterSqLo_bridge (k fl q p m0 : Nat)
    (hsh0 : 0 ≤ Int.ofNat fl + (iterSqLo64 k m0 64).2)
    (hmLo : (1 <<< (Int.ofNat fl + (iterSqLo64 k m0 64).2).toNat) ≤ (iterSqLo64 k m0 64).1)
    (hm0_le : q * m0 ≤ (q + p) * 2 ^ 64) :
    2 ^ fl * q ^ (2 ^ k) ≤ (q + p) ^ (2 ^ k) := by
  rcases iterSqLo64_sound k m0 with ⟨drop, hDropEq, hDropLe⟩
  have hShEq : (Int.ofNat fl + (iterSqLo64 k m0 64).2).toNat + drop = fl + (2 ^ k) * 64 :=
    toNat_add_drop_eq hsh0 hDropEq
  have hmLo' : 2 ^ (Int.ofNat fl + (iterSqLo64 k m0 64).2).toNat ≤ (iterSqLo64 k m0 64).1 := by
    rw [← one_shiftLeft_eq_pow2]; exact hmLo
  have hM0Bound : 2 ^ fl * (2 ^ 64) ^ (2 ^ k) ≤ m0 ^ (2 ^ k) :=
    calc 2 ^ fl * (2 ^ 64) ^ (2 ^ k)
        = 2 ^ (fl + (2 ^ k) * 64) := pow_add_pow_comm fl 64 (2 ^ k)
      _ = 2 ^ ((Int.ofNat fl + (iterSqLo64 k m0 64).2).toNat + drop) := congrArg (2 ^ ·) hShEq.symm
      _ = 2 ^ (Int.ofNat fl + (iterSqLo64 k m0 64).2).toNat * 2 ^ drop := Nat.pow_add _ _ _
      _ ≤ (iterSqLo64 k m0 64).1 * 2 ^ drop := Nat.mul_le_mul_right _ hmLo'
      _ ≤ m0 ^ (2 ^ k) := hDropLe
  have hScaled : (2 ^ fl * q ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) ≤ ((q + p) ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) :=
    calc (2 ^ fl * q ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k)
        = q ^ (2 ^ k) * (2 ^ fl * (2 ^ 64) ^ (2 ^ k)) := mul_comm_left _ _ _
      _ ≤ q ^ (2 ^ k) * m0 ^ (2 ^ k) := Nat.mul_le_mul_left _ hM0Bound
      _ = (q * m0) ^ (2 ^ k) := (Nat.mul_pow q m0 (2 ^ k)).symm
      _ ≤ ((q + p) * 2 ^ 64) ^ (2 ^ k) := nat_pow_mono_le hm0_le (2 ^ k)
      _ = ((q + p) ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) := Nat.mul_pow (q + p) (2 ^ 64) (2 ^ k)
  exact Nat.le_of_mul_le_mul_right hScaled (Nat.pow_pos (Nat.pow_pos (Nat.zero_lt_succ 1)))

private theorem iterSqHi_bridge (k cl q p m0 : Nat)
    (hsh0 : 0 ≤ Int.ofNat cl + (iterSqHi64 k m0 64).2)
    (hmHi : (iterSqHi64 k m0 64).1 ≤ (1 <<< (Int.ofNat cl + (iterSqHi64 k m0 64).2).toNat))
    (hm0_ge : (q + p) * 2 ^ 64 ≤ q * m0) :
    (q + p) ^ (2 ^ k) ≤ 2 ^ cl * q ^ (2 ^ k) := by
  rcases iterSqHi64_sound k m0 with ⟨drop, hDropEq, hDropGe⟩
  have hShEq : (Int.ofNat cl + (iterSqHi64 k m0 64).2).toNat + drop = cl + (2 ^ k) * 64 :=
    toNat_add_drop_eq hsh0 hDropEq
  have hmHi' : (iterSqHi64 k m0 64).1 ≤ 2 ^ (Int.ofNat cl + (iterSqHi64 k m0 64).2).toNat := by
    rw [← one_shiftLeft_eq_pow2]; exact hmHi
  have hM0Bound : m0 ^ (2 ^ k) ≤ 2 ^ cl * (2 ^ 64) ^ (2 ^ k) :=
    calc m0 ^ (2 ^ k)
        ≤ (iterSqHi64 k m0 64).1 * 2 ^ drop := hDropGe
      _ ≤ 2 ^ (Int.ofNat cl + (iterSqHi64 k m0 64).2).toNat * 2 ^ drop := Nat.mul_le_mul_right _ hmHi'
      _ = 2 ^ ((Int.ofNat cl + (iterSqHi64 k m0 64).2).toNat + drop) := (Nat.pow_add _ _ _).symm
      _ = 2 ^ (cl + (2 ^ k) * 64) := congrArg (2 ^ ·) hShEq
      _ = 2 ^ cl * (2 ^ 64) ^ (2 ^ k) := (pow_add_pow_comm cl 64 (2 ^ k)).symm
  have hScaled : ((q + p) ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) ≤ (2 ^ cl * q ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) :=
    calc ((q + p) ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k)
        = ((q + p) * 2 ^ 64) ^ (2 ^ k) := (Nat.mul_pow (q + p) (2 ^ 64) (2 ^ k)).symm
      _ ≤ (q * m0) ^ (2 ^ k) := nat_pow_mono_le hm0_ge (2 ^ k)
      _ = q ^ (2 ^ k) * m0 ^ (2 ^ k) := Nat.mul_pow q m0 (2 ^ k)
      _ ≤ q ^ (2 ^ k) * (2 ^ cl * (2 ^ 64) ^ (2 ^ k)) := Nat.mul_le_mul_left _ hM0Bound
      _ = (2 ^ cl * q ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) := (mul_comm_left _ _ _).symm
  exact Nat.le_of_mul_le_mul_right hScaled (Nat.pow_pos (Nat.pow_pos (Nat.zero_lt_succ 1)))

private theorem iterSqFarTail_bridge (k q p m0 : Nat)
    (hqPos : 0 < q)
    (hsh0 : 0 ≤ (1 : Int) + (iterSqHi64 k m0 64).2)
    (hltM : (iterSqHi64 k m0 64).1 < (1 <<< ((1 : Int) + (iterSqHi64 k m0 64).2).toNat))
    (hm0_ge : (q + p) * 2 ^ 64 ≤ q * m0) :
    (q + p) ^ (2 ^ k) < 2 * q ^ (2 ^ k) := by
  rcases iterSqHi64_sound k m0 with ⟨drop, hDropEq, hDropGe⟩
  have hShEq : ((1 : Int) + (iterSqHi64 k m0 64).2).toNat + drop = 1 + (2 ^ k) * 64 :=
    toNat_add_drop_eq (fl := 1) hsh0 hDropEq
  have hltM' : (iterSqHi64 k m0 64).1 < 2 ^ ((1 : Int) + (iterSqHi64 k m0 64).2).toNat := by
    rw [← one_shiftLeft_eq_pow2]; exact hltM
  have hM0Lt : m0 ^ (2 ^ k) < 2 * (2 ^ 64) ^ (2 ^ k) :=
    calc m0 ^ (2 ^ k)
        ≤ (iterSqHi64 k m0 64).1 * 2 ^ drop := hDropGe
      _ < 2 ^ ((1 : Int) + (iterSqHi64 k m0 64).2).toNat * 2 ^ drop :=
            Nat.mul_lt_mul_of_pos_right hltM' (Nat.pow_pos (Nat.zero_lt_succ 1))
      _ = 2 ^ (((1 : Int) + (iterSqHi64 k m0 64).2).toNat + drop) := (Nat.pow_add _ _ _).symm
      _ = 2 ^ (1 + (2 ^ k) * 64) := congrArg (2 ^ ·) hShEq
      _ = 2 * (2 ^ 64) ^ (2 ^ k) := by
            rw [Nat.pow_add, Nat.pow_one, ← Nat.pow_mul, Nat.mul_comm 64 (2 ^ k)]
  have hqPowPos : 0 < q ^ (2 ^ k) := Nat.pow_pos hqPos
  have hScaledLt : ((q + p) ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) < (2 * q ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) :=
    calc ((q + p) ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k)
        = ((q + p) * 2 ^ 64) ^ (2 ^ k) := (Nat.mul_pow (q + p) (2 ^ 64) (2 ^ k)).symm
      _ ≤ (q * m0) ^ (2 ^ k) := nat_pow_mono_le hm0_ge (2 ^ k)
      _ = q ^ (2 ^ k) * m0 ^ (2 ^ k) := Nat.mul_pow q m0 (2 ^ k)
      _ < q ^ (2 ^ k) * (2 * (2 ^ 64) ^ (2 ^ k)) := Nat.mul_lt_mul_of_pos_left hM0Lt hqPowPos
      _ = (2 * q ^ (2 ^ k)) * (2 ^ 64) ^ (2 ^ k) := (mul_comm_left _ _ _).symm
  exact lt_of_mul_lt_mul_right_nat hScaledLt

/-- Theorem 32 (`logadd_table_encloses`):
    Every pinned `src/generated/logadd.inc` interval `[kLogAddFloorQ16 j, kLogAddCeilQ16 j]`
    (`0 <= j <= 8192`) encloses `65536 * log_2(1 + 2^(-j/256))`, outward distance-index rounding
    (`gap / 256` and `(gap + 255) / 256`) preserves upper and lower enclosure, and the far-tail
    interval `[0, 1]` strictly encloses `65536 * log_2(1 + p / q)` for all `p / q <= 2^(-32)`. -/
theorem logadd_table_encloses :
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
      q ^ 65536 ≤ (q + p) ^ 65536 ∧ (q + p) ^ 65536 < 2 * q ^ 65536) := by
  have hFl0 : kLogAddFloorQ16 0 = 65536 := rfl
  have hCl0 : kLogAddCeilQ16 0 = 65536 := rfl
  have hClEq : ∀ j : Nat, 1 ≤ j → j ≤ 8192 → kLogAddCeilQ16 j = kLogAddFloorQ16 j + 1 := by
    intro j hj1 hj2
    unfold kLogAddCeilQ16
    have hne0 : (j == 0) = false := beq_false_of_ne (by omega)
    simp [hne0, hj2]
  have hGrid : ∀ (j p q : Nat), j ≤ 8192 → 0 < q →
      (q ^ 256 ≤ 2 ^ j * p ^ 256 →
        2 ^ (kLogAddFloorQ16 j) * q ^ 65536 ≤ (q + p) ^ 65536) ∧
      (2 ^ j * p ^ 256 ≤ q ^ 256 →
        (q + p) ^ 65536 ≤ 2 ^ (kLogAddCeilQ16 j) * q ^ 65536) := by
    intro j p q hj _hqPos
    by_cases hj0 : j = 0
    · subst hj0
      rw [hFl0, hCl0]
      simp only [Nat.pow_zero, Nat.one_mul]
      constructor
      · intro hqp
        have hle : q ≤ p := nat_le_of_pow_le_pow (by decide : 0 < 256) hqp
        have h2q : 2 * q ≤ q + p := by rw [Nat.two_mul]; exact Nat.add_le_add_left hle q
        calc
          2 ^ 65536 * q ^ 65536 = (2 * q) ^ 65536 := (Nat.mul_pow 2 q 65536).symm
          _ ≤ (q + p) ^ 65536 := nat_pow_mono_le h2q 65536
      · intro hpq
        have hle : p ≤ q := nat_le_of_pow_le_pow (by decide : 0 < 256) hpq
        have hqp2 : q + p ≤ 2 * q := by rw [Nat.two_mul]; exact Nat.add_le_add_left hle q
        calc
          (q + p) ^ 65536 ≤ (2 * q) ^ 65536 := nat_pow_mono_le hqp2 65536
          _ = 2 ^ 65536 * q ^ 65536 := Nat.mul_pow 2 q 65536
    · have hjchk := checkOneLogAddJ_all j hj
      unfold checkOneLogAddJ at hjchk
      have hbeq0 : (j == 0) = false := beq_false_of_ne hj0
      have hgt : decide (8192 < j) = false := decide_eq_false (by omega)
      simp only [hbeq0, hgt, Bool.false_eq_true, ↓reduceIte, Bool.and_eq_true,
                 decide_eq_true_eq] at hjchk
      rcases hjchk with ⟨⟨_, hshLo0, hm16Lo⟩, hshHi0, hm16Hi⟩
      let qDiv := j / 256
      let rem := j % 256
      have hjSplit : j = 256 * qDiv + rem := (Nat.div_add_mod j 256).symm
      have hremLt : rem < 256 := Nat.mod_lt j (by decide)
      have hRoot := checkOneRoot256_all rem hremLt
      unfold checkOneRoot256 at hRoot
      simp only [Bool.and_eq_true, decide_eq_true_eq] at hRoot
      rcases hRoot with ⟨hRootLo, hRootHi⟩
      rw [Nat.shiftLeft_eq, one_shiftLeft_eq_pow2, pow256Fast_eq_pow] at hRootLo
      rw [one_shiftLeft_eq_pow2, Nat.shiftLeft_eq, pow256Fast_eq_pow] at hRootHi
      let rlo := natTreeGetAt 8 kLogAddRootLo64Tree rem
      let rhi := natTreeGetAt 8 kLogAddRootHi64Tree rem
      have hRlo256 : rlo ^ 256 * 2 ^ rem ≤ 2 ^ (256 * 64) := hRootLo
      have hRhi256 : 2 ^ (256 * 64) ≤ rhi ^ 256 * 2 ^ rem := hRootHi
      have hPow16 : (2 : Nat) ^ 16 = 65536 := rfl
      constructor
      · intro hLoHyp
        let rloSh := rlo >>> qDiv
        have hrloSh_le : rloSh * 2 ^ qDiv ≤ rlo := by
          dsimp only [rloSh]
          rw [Nat.shiftRight_eq_div_pow]
          exact Nat.div_mul_le_self rlo (2 ^ qDiv)
        have hPowCmp : (q * rloSh) ^ 256 ≤ (p * 2 ^ 64) ^ 256 := by
          have h1 : (q * rloSh) ^ 256 * 2 ^ j ≤ (p * 2 ^ 64) ^ 256 * 2 ^ j := by
            calc
              (q * rloSh) ^ 256 * 2 ^ j
                  = q ^ 256 * ((rloSh * 2 ^ qDiv) ^ 256 * 2 ^ rem) := by
                    rw [ hjSplit, Nat.pow_add, Nat.mul_pow, Nat.mul_comm 256 qDiv, Nat.pow_mul,
                         mul_assoc4, ← Nat.mul_pow ]
              _ ≤ q ^ 256 * (rlo ^ 256 * 2 ^ rem) :=
                    Nat.mul_le_mul_left _ (Nat.mul_le_mul_right _ (nat_pow_mono_le hrloSh_le 256))
              _ ≤ (2 ^ j * p ^ 256) * (2 ^ (256 * 64)) :=
                    Nat.mul_le_mul hLoHyp hRlo256
              _ = (p * 2 ^ 64) ^ 256 * 2 ^ j := (pow_256_64_swap j p).symm
          exact Nat.le_of_mul_le_mul_right h1 (Nat.pow_pos (by decide))
        have hLinear : q * rloSh ≤ p * 2 ^ 64 :=
          nat_le_of_pow_le_pow (by decide : 0 < 256) hPowCmp
        let m0_lo := (1 <<< 64) + rloSh
        have hm0_le : q * m0_lo ≤ (q + p) * 2 ^ 64 := by
          dsimp only [m0_lo]
          rw [one_shiftLeft_eq_pow2, Nat.mul_add, Nat.add_mul]
          exact Nat.add_le_add_left hLinear (q * 2 ^ 64)
        have hRes := iterSqLo_bridge 16 (kLogAddFloorQ16 j) q p m0_lo hshLo0 hm16Lo hm0_le
        rw [hPow16] at hRes
        exact hRes
      · intro hHiHyp
        let rhiSh := (rhi + ((1 <<< qDiv) - 1)) >>> qDiv
        have hrhiSh_ge : rhi ≤ rhiSh * 2 ^ qDiv := ceil_shr_mul_ge rhi qDiv
        have hPowCmp : (p * 2 ^ 64) ^ 256 ≤ (q * rhiSh) ^ 256 := by
          have h1 : (p * 2 ^ 64) ^ 256 * 2 ^ j ≤ (q * rhiSh) ^ 256 * 2 ^ j := by
            calc
              (p * 2 ^ 64) ^ 256 * 2 ^ j
                  = (2 ^ j * p ^ 256) * 2 ^ (256 * 64) := pow_256_64_swap j p
              _ ≤ q ^ 256 * (rhi ^ 256 * 2 ^ rem) := Nat.mul_le_mul hHiHyp hRhi256
              _ ≤ q ^ 256 * ((rhiSh * 2 ^ qDiv) ^ 256 * 2 ^ rem) :=
                    Nat.mul_le_mul_left _ (Nat.mul_le_mul_right _ (nat_pow_mono_le hrhiSh_ge 256))
              _ = (q * rhiSh) ^ 256 * 2 ^ j := by
                    symm
                    rw [ hjSplit, Nat.pow_add, Nat.mul_pow, Nat.mul_comm 256 qDiv, Nat.pow_mul,
                         mul_assoc4, ← Nat.mul_pow ]
          exact Nat.le_of_mul_le_mul_right h1 (Nat.pow_pos (by decide))
        have hLinear : p * 2 ^ 64 ≤ q * rhiSh :=
          nat_le_of_pow_le_pow (by decide : 0 < 256) hPowCmp
        let m0_hi := (1 <<< 64) + rhiSh
        have hm0_ge : (q + p) * 2 ^ 64 ≤ q * m0_hi := by
          dsimp only [m0_hi]
          rw [one_shiftLeft_eq_pow2, Nat.mul_add, Nat.add_mul]
          exact Nat.add_le_add_left hLinear (q * 2 ^ 64)
        have hRes := iterSqHi_bridge 16 (kLogAddCeilQ16 j) q p m0_hi hshHi0 hm16Hi hm0_ge
        rw [hPow16] at hRes
        exact hRes
  refine ⟨hFl0, hCl0, hClEq, hGrid, ?_, ?_⟩
  · intro gap p q hqPos
    constructor
    · rintro ⟨hCeilLe, hGapLo⟩
      let jc := (gap + 255) / 256
      have hGapLeJc : gap ≤ 256 * jc := gap_le_mul_ceil256 gap
      have hPow256 : (q ^ 256) ^ 256 ≤ (2 ^ jc * p ^ 256) ^ 256 := by
        calc
          (q ^ 256) ^ 256 = q ^ 65536 := pow_256_256 q
          _ ≤ 2 ^ gap * p ^ 65536 := hGapLo
          _ ≤ 2 ^ (256 * jc) * p ^ 65536 :=
                Nat.mul_le_mul_right _ (Nat.pow_le_pow_right (by decide) hGapLeJc)
          _ = (2 ^ jc * p ^ 256) ^ 256 := by
                rw [Nat.mul_pow, ← Nat.pow_mul, pow_256_256 p, Nat.mul_comm jc 256]
      have hRed := nat_le_of_pow_le_pow (by decide : 0 < 256) hPow256
      exact (hGrid jc p q hCeilLe hqPos).1 hRed
    · rintro ⟨hFloorLe, hGapHi⟩
      let jf := gap / 256
      have hJfLeGap : 256 * jf ≤ gap := Nat.mul_div_le gap 256
      have hPow256 : (2 ^ jf * p ^ 256) ^ 256 ≤ (q ^ 256) ^ 256 := by
        calc
          (2 ^ jf * p ^ 256) ^ 256 = 2 ^ (256 * jf) * p ^ 65536 := by
            rw [Nat.mul_pow, ← Nat.pow_mul, pow_256_256 p, Nat.mul_comm jf 256]
          _ ≤ 2 ^ gap * p ^ 65536 :=
                Nat.mul_le_mul_right _ (Nat.pow_le_pow_right (by decide) hJfLeGap)
          _ ≤ q ^ 65536 := hGapHi
          _ = (q ^ 256) ^ 256 := (pow_256_256 q).symm
      have hRed := nat_le_of_pow_le_pow (by decide : 0 < 256) hPow256
      exact (hGrid jf p q hFloorLe hqPos).2 hRed
  · intro p q hqPos hTail
    refine ⟨nat_pow_mono_le (Nat.le_add_right q p) 65536, ?_⟩
    have hft := checkFarTail32_certified
    unfold checkFarTail32 at hft
    simp only [Bool.and_eq_true, decide_eq_true_eq] at hft
    rcases hft with ⟨hsh0, hltM16⟩
    let m0 := (1 <<< 64) + (1 <<< 32)
    have hPow16 : (2 : Nat) ^ 16 = 65536 := rfl
    have hm0_ge : (q + p) * 2 ^ 64 ≤ q * m0 := by
      have h64 : (1 <<< 64 : Nat) = 2 ^ 64 := one_shiftLeft_eq_pow2 64
      have h32 : (1 <<< 32 : Nat) = 2 ^ 32 := one_shiftLeft_eq_pow2 32
      have hsplit : (2 : Nat) ^ 64 = 2 ^ 32 * 2 ^ 32 := rfl
      dsimp only [m0]
      rw [h64, h32, Nat.add_mul, Nat.mul_add, hsplit]
      have hpMul : p * (2 ^ 32 * 2 ^ 32) = (2 ^ 32 * p) * 2 ^ 32 := by ac_rfl
      rw [hpMul]
      exact Nat.add_le_add_left (Nat.mul_le_mul_right (2 ^ 32) hTail) (q * (2 ^ 32 * 2 ^ 32))
    have hRes := iterSqFarTail_bridge 16 q p m0 hqPos hsh0 hltM16 hm0_ge
    rw [hPow16] at hRes
    exact hRes

/-! ### Theorem 33: `lse_fold_sound` -/

private theorem logadd_step_encloses (exp2 : Int → Nat) (hScale : ValidQ16LogAddScale exp2)
    (w1 w2 : Nat) (lo1 hi1 lo2 hi2 : Option Int)
    (h1 : q16MassEnclosed exp2 w1 lo1 hi1)
    (h2 : q16MassEnclosed exp2 w2 lo2 hi2) :
    q16MassEnclosed exp2 (w1 + w2)
      (logaddLoWith kLogAddFloorQ16 lo1 lo2)
      (logaddHiWith kLogAddCeilQ16 hi1 hi2) := by
  unfold q16MassEnclosed at h1 h2 ⊢
  constructor
  · cases lo1 with
    | none =>
      cases lo2 with
      | none => trivial
      | some y =>
        dsimp only [logaddLoWith]
        have hy : exp2 y ≤ w2 := h2.1
        omega
    | some x =>
      cases lo2 with
      | none =>
        dsimp only [logaddLoWith]
        have hx : exp2 x ≤ w1 := h1.1
        omega
      | some y =>
        dsimp only [logaddLoWith]
        have hx : exp2 x ≤ w1 := h1.1
        have hy : exp2 y ≤ w2 := h2.1
        by_cases hyx : y ≤ x
        · simp only [hyx, ↓reduceIte]
          have hstep := hScale.2.2 x y hyx
          dsimp only at hstep
          omega
        · simp only [hyx, ↓reduceIte]
          have hxy : x ≤ y := by omega
          have hstep := hScale.2.2 y x hxy
          dsimp only at hstep
          omega
  · cases hi1 with
    | none =>
      have hw1 : w1 = 0 := h1.2
      subst hw1
      cases hi2 with
      | none =>
        dsimp only [logaddHiWith]
        have hw2 : w2 = 0 := h2.2
        omega
      | some y =>
        dsimp only [logaddHiWith]
        have hy : w2 ≤ exp2 y := h2.2
        omega
    | some x =>
      cases hi2 with
      | none =>
        dsimp only [logaddHiWith]
        have hw2 : w2 = 0 := h2.2
        have hx : w1 ≤ exp2 x := h1.2
        omega
      | some y =>
        dsimp only [logaddHiWith]
        have hx : w1 ≤ exp2 x := h1.2
        have hy : w2 ≤ exp2 y := h2.2
        by_cases hyx : y ≤ x
        · simp only [hyx, ↓reduceIte]
          have hstep := hScale.2.1 x y hyx
          dsimp only at hstep
          omega
        · simp only [hyx, ↓reduceIte]
          have hxy : x ≤ y := by omega
          have hstep := hScale.2.1 y x hxy
          dsimp only at hstep
          omega

/-- Theorem 33 (`lse_fold_sound`):
    For any finite list of enclosed nonnegative weights `(w_i, lo_i, hi_i)` (including an empty
    list, empty tail, and `none` = `BOBCAT_LOG_ZERO` zero-mass sentinels), the directed left folds
    `lseFoldLoWith kLogAddFloorQ16` and `lseFoldHiWith kLogAddCeilQ16` enclose the exact weight
    sum `\sum_i w_i`. -/
theorem lse_fold_sound
    (exp2 : Int → Nat)
    (hScale : ValidQ16LogAddScale exp2)
    (items : List (Nat × Option Int × Option Int))
    (hItems : ∀ item ∈ items, q16MassEnclosed exp2 item.1 item.2.1 item.2.2) :
    let totalWeight := items.foldl (fun acc item => acc + item.1) 0
    let foldLo := lseFoldLoWith kLogAddFloorQ16 (items.map (fun item => item.2.1))
    let foldHi := lseFoldHiWith kLogAddCeilQ16 (items.map (fun item => item.2.2))
    q16MassEnclosed exp2 totalWeight foldLo foldHi ∧
    lseFoldLoWith kLogAddFloorQ16 [] = none ∧
    lseFoldHiWith kLogAddCeilQ16 [] = none := by
  dsimp only
  refine ⟨?_, rfl, rfl⟩
  unfold lseFoldLoWith lseFoldHiWith
  have hgen : ∀ (xs : List (Nat × Option Int × Option Int))
      (accW : Nat) (accLo accHi : Option Int),
      q16MassEnclosed exp2 accW accLo accHi →
      (∀ it ∈ xs, q16MassEnclosed exp2 it.1 it.2.1 it.2.2) →
      q16MassEnclosed exp2
        (xs.foldl (fun acc item => acc + item.1) accW)
        ((xs.map (fun item => item.2.1)).foldl (logaddLoWith kLogAddFloorQ16) accLo)
        ((xs.map (fun item => item.2.2)).foldl (logaddHiWith kLogAddCeilQ16) accHi) := by
    intro xs
    induction xs with
    | nil =>
      intro accW accLo accHi hAcc _
      exact hAcc
    | cons hd tl ih =>
      intro accW accLo accHi hAcc hAll
      simp only [List.map_cons, List.foldl_cons]
      have hHd : q16MassEnclosed exp2 hd.1 hd.2.1 hd.2.2 := hAll hd List.mem_cons_self
      have hStep := logadd_step_encloses exp2 hScale accW hd.1 accLo accHi hd.2.1 hd.2.2 hAcc hHd
      exact ih (accW + hd.1)
        (logaddLoWith kLogAddFloorQ16 accLo hd.2.1)
        (logaddHiWith kLogAddCeilQ16 accHi hd.2.2)
        hStep
        (fun it hit => hAll it (List.mem_cons_of_mem hd hit))
  exact hgen items 0 none none ⟨trivial, rfl⟩ hItems

/-! ### Theorem 35: `posterior_tail_conservative` -/

private theorem logaddHi_ne_none_of_left {ceilFn : Nat → Nat} (x : Int) (ys : List (Option Int)) :
    ∃ acc : Int, ys.foldl (logaddHiWith ceilFn) (some x) = some acc := by
  induction ys generalizing x with
  | nil => exact ⟨x, rfl⟩
  | cons y rest ih =>
    simp only [List.foldl_cons]
    cases y with
    | none => exact ih x
    | some v =>
      dsimp only [logaddHiWith]
      exact ih _

private theorem finRange_split_winner {L : Nat} (candMass : Fin L → Nat) (w : Fin L) :
    sumFinNat candMass =
      candMass w + ((List.finRange L).filter (· != w)).foldl (fun acc j => acc + candMass j) 0 := by
  unfold sumFinNat
  have hgen : ∀ (xs : List (Fin L)), xs.Nodup →
      xs.foldl (fun acc j => acc + candMass j) 0 =
        (if w ∈ xs then candMass w else 0) +
        (xs.filter (· != w)).foldl (fun acc j => acc + candMass j) 0 := by
    intro xs
    induction xs with
    | nil => intro _; simp
    | cons x rest ih =>
      intro hnd
      rcases List.nodup_cons.mp hnd with ⟨hxNotIn, hndRest⟩
      simp only [List.foldl_cons, Nat.zero_add]
      rw [foldl_add_init candMass rest (candMass x), ih hndRest]
      by_cases hxw : x = w
      · subst hxw
        simp [hxNotIn]
      · have hbeq : (x != w) = true := bne_iff_ne.mpr hxw
        have hwx : w ≠ x := Ne.symm hxw
        simp only [List.filter_cons, hbeq, ↓reduceIte, List.foldl_cons, Nat.zero_add,
                   List.mem_cons, hwx, false_or]
        rw [foldl_add_init candMass (rest.filter (· != w)) (candMass x)]
        omega
  have h := hgen (List.finRange L) (List.nodup_finRange L)
  simp only [List.mem_finRange, ↓reduceIte] at h
  exact h

/-- Theorem 35 (`posterior_tail_conservative`):
    When the winner mass is lower-bounded (`exp2 winLo <= candMass w`), the null mass, every
    retained rival `j != w`, and the omitted tail mass are upper-bounded, the folded Q16
    denominator `acc` (`src/verify/posterior.cpp:375-391`) upper-bounds the exact alternative mass
    `D_exact`, the reported odds lower-bound the exact posterior odds, and acceptance
    `b * 65536 <= winLo - acc` implies `2^b * D_exact <= candMass w` and exact error mass at most
    `1 / (1 + 2^b)` (`(1 + 2^b) * D_exact <= candMass w + D_exact`). -/
theorem posterior_tail_conservative
    {L : Nat}
    (exp2 : Int → Nat)
    (hScale : ValidQ16LogAddScale exp2)
    (b : Nat)
    (hShift : ∀ (q : Int), 2 ^ b * exp2 q ≤ exp2 (q + Int.ofNat b * 65536))
    (nullMass omittedMass : Nat)
    (candMass : Fin L → Nat)
    (w : Fin L)
    (hPosTotal : 0 < nullMass + sumFinNat candMass + omittedMass)
    (winLo nullHi : Int)
    (hWinPos : 0 < exp2 winLo)
    (rivalHi : Fin L → Option Int)
    (omittedHi : Option Int)
    (hWinLo : exp2 winLo ≤ candMass w)
    (hNullHi : nullMass ≤ exp2 nullHi)
    (hRivalHi : ∀ j : Fin L, j ≠ w → q16MassEnclosed exp2 (candMass j) none (rivalHi j))
    (hOmitHi : q16MassEnclosed exp2 omittedMass none omittedHi) :
    let rivals := (List.finRange L).filter (· != w)
    let D_exact := nullMass + rivals.foldl (fun acc j => acc + candMass j) 0 + omittedMass
    let denomHiList : List (Option Int) := (some nullHi) :: (rivals.map rivalHi ++ [omittedHi])
    ∃ acc : Int,
      lseFoldHiWith kLogAddCeilQ16 denomHiList = some acc ∧
      D_exact ≤ exp2 acc ∧
      exp2 winLo * (candMass w + D_exact) ≤ candMass w * (exp2 winLo + exp2 acc) ∧
      (Int.ofNat b * 65536 ≤ winLo - acc →
        acceptOddsBits b (candMass w) D_exact ∧
        (1 + 2 ^ b) * D_exact ≤ candMass w + D_exact) := by
  dsimp only
  let rivals := (List.finRange L).filter (· != w)
  let D_exact := nullMass + rivals.foldl (fun acc j => acc + candMass j) 0 + omittedMass
  let items : List (Nat × Option Int × Option Int) :=
    (nullMass, none, some nullHi) ::
      (rivals.map (fun j => (candMass j, none, rivalHi j)) ++ [(omittedMass, none, omittedHi)])
  have hItems : ∀ it ∈ items, q16MassEnclosed exp2 it.1 it.2.1 it.2.2 := by
    intro it hit
    simp only [items, List.mem_cons, List.mem_append, List.mem_map, List.mem_nil_iff, or_false] at hit
    rcases hit with rfl | ⟨⟨j, hjMem, rfl⟩ | rfl⟩
    · exact ⟨trivial, hNullHi⟩
    · have hjNe : j ≠ w := bne_iff_ne.mp (List.mem_filter.mp hjMem).2
      exact hRivalHi j hjNe
    · exact hOmitHi
  have hFold := (lse_fold_sound exp2 hScale items hItems).1
  have hMapEq :
      items.map (fun item => item.2.2) = (some nullHi) :: (rivals.map rivalHi ++ [omittedHi]) := by
    simp [items, List.map_append, List.map_map]
  rw [hMapEq] at hFold
  have hWeightEq : items.foldl (fun acc item => acc + item.1) 0 = D_exact := by
    have hMapFst : ∀ (js : List (Fin L)) (init : Nat),
        (js.map (fun j => (candMass j, (none : Option Int), rivalHi j))).foldl
          (fun acc item => acc + item.1) init =
        js.foldl (fun acc j => acc + candMass j) init := by
      intro js
      induction js with
      | nil => intro init; rfl
      | cons j rest ih =>
        intro init
        simp only [List.map_cons, List.foldl_cons]
        exact ih (init + candMass j)
    simp only [items, List.foldl_cons, Nat.zero_add, List.foldl_append, List.foldl_nil]
    rw [hMapFst rivals nullMass, foldl_add_init candMass rivals nullMass]
  rw [hWeightEq] at hFold
  unfold lseFoldHiWith at hFold ⊢
  simp only [List.foldl_cons, logaddHiWith] at hFold ⊢
  rcases logaddHi_ne_none_of_left (ceilFn := kLogAddCeilQ16) nullHi (rivals.map rivalHi ++ [omittedHi])
    with ⟨acc, hAccEq⟩
  rw [hAccEq] at hFold ⊢
  have hDle : D_exact ≤ exp2 acc := hFold.2
  have hExactTotEq : candMass w + D_exact = nullMass + sumFinNat candMass + omittedMass := by
    have hsp := finRange_split_winner candMass w
    dsimp only [D_exact, rivals]
    omega
  have hMono := posterior_odds_monotone b (exp2 winLo) (candMass w) (exp2 acc) D_exact
    hWinLo hDle (by omega) (by omega)
  refine ⟨acc, rfl, hDle, hMono.1, ?_⟩
  intro hThresh
  have hLeWin : acc + Int.ofNat b * 65536 ≤ winLo := by omega
  have hAccLo : acceptOddsBits b (exp2 winLo) (exp2 acc) := by
    unfold acceptOddsBits
    calc
      2 ^ b * exp2 acc ≤ exp2 (acc + Int.ofNat b * 65536) := hShift acc
      _ ≤ exp2 winLo := hScale.1 _ _ hLeWin
  have hAccExact : acceptOddsBits b (candMass w) D_exact := hMono.2.1 hAccLo
  have hMonoExact := posterior_odds_monotone b (candMass w) (candMass w) D_exact D_exact
    (Nat.le_refl _) (Nat.le_refl _) (by omega) (by omega)
  exact ⟨hAccExact, hMonoExact.2.2 hAccExact⟩

/-! ### Theorem 37: `np_likelihood_optimal` (Neyman-Pearson Lemma) -/

/-- Theorem 37 (`np_likelihood_optimal`):
    For any finite observation space `Fin N`, nonnegative mass functions `p0, p1 : Fin N → Nat`,
    and threshold `cNum / cDen >= 0` (`cDen > 0`), the likelihood-ratio test
    `npLrTest p0 p1 cNum cDen` (`cNum * p0(w) <= cDen * p1(w)`) attains power `npTestMass p1` at
    least that of any competing test `altTest` of no larger false-alarm size `npTestMass p0`. -/
theorem np_likelihood_optimal
    {N : Nat}
    (p0 p1 : Fin N → Nat)
    (cNum cDen : Nat)
    (hDenPos : 0 < cDen)
    (altTest : Fin N → Bool)
    (hSizeLe : npTestMass p0 altTest ≤ npTestMass p0 (npLrTest p0 p1 cNum cDen)) :
    npTestMass p1 altTest ≤ npTestMass p1 (npLrTest p0 p1 cNum cDen) := by
  let lr := npLrTest p0 p1 cNum cDen
  have hPointwise : ∀ ω : Fin N,
      cDen * (if altTest ω then p1 ω else 0) + cNum * (if lr ω then p0 ω else 0) ≤
        cDen * (if lr ω then p1 ω else 0) + cNum * (if altTest ω then p0 ω else 0) := by
    intro ω
    by_cases hLr : lr ω = true
    · have hGe : cNum * p0 ω ≤ cDen * p1 ω := of_decide_eq_true hLr
      cases altTest ω
      · simp [hLr, hGe]
      · simp [hLr]
    · have hLrFalse : lr ω = false := Bool.eq_false_iff.mpr hLr
      have hLt : ¬(cNum * p0 ω ≤ cDen * p1 ω) := of_decide_eq_false hLrFalse
      cases altTest ω
      · simp [hLrFalse]
      · simp only [hLrFalse, Bool.false_eq_true, ↓reduceIte]
        omega
  have hSumLe := sumFinNat_le
    (fun ω => cDen * (if altTest ω then p1 ω else 0) + cNum * (if lr ω then p0 ω else 0))
    (fun ω => cDen * (if lr ω then p1 ω else 0) + cNum * (if altTest ω then p0 ω else 0))
    hPointwise
  have hSumSplit : ∀ (f g : Fin N → Nat),
      sumFinNat (fun ω => f ω + g ω) = sumFinNat f + sumFinNat g := by
    intro f g
    unfold sumFinNat
    exact foldl_add_fn f g (List.finRange N)
  rw [hSumSplit, hSumSplit,
      ← mul_sumFinNat cDen (fun ω => if altTest ω then p1 ω else 0),
      ← mul_sumFinNat cNum (fun ω => if lr ω then p0 ω else 0),
      ← mul_sumFinNat cDen (fun ω => if lr ω then p1 ω else 0),
      ← mul_sumFinNat cNum (fun ω => if altTest ω then p0 ω else 0)] at hSumLe
  change cDen * npTestMass p1 altTest + cNum * npTestMass p0 lr ≤
         cDen * npTestMass p1 lr + cNum * npTestMass p0 altTest at hSumLe
  have hSizeScaled : cNum * npTestMass p0 altTest ≤ cNum * npTestMass p0 lr :=
    Nat.mul_le_mul_left cNum hSizeLe
  have hCanc : cDen * npTestMass p1 altTest ≤ cDen * npTestMass p1 lr := by omega
  exact Nat.le_of_mul_le_mul_left hCanc hDenPos

/-! ### Theorem 38: `sign_mixture_null_mean` -/

private theorem map_val_finRange (M : Nat) : (List.finRange M).map Fin.val = List.range M := by
  apply List.ext_getElem
  · simp
  · intro i h1 h2
    simp

private theorem signWord_prefix_sum {n : Nat}
    (pDis qAgr : Fin n → Nat) (tmpl : BitVec n) :
    ∀ (k : Nat), k ≤ n →
      (List.range (2 ^ k)).foldl
        (fun sum s =>
          sum + ((List.finRange n).take k).foldl
            (fun prod i =>
              prod * signBitLrNum (pDis i) (qAgr i) (Nat.testBit s i.val) (tmpl.getLsbD i.val))
            1)
        0 =
      2 ^ k * ((List.finRange n).take k).foldl (fun prod i => prod * (qAgr i + pDis i)) 1 := by
  intro k
  induction k with
  | zero =>
    intro _
    simp
  | succ m ih =>
    intro hm
    have hmLt : m < n := by omega
    have hTake : (List.finRange n).take (m + 1) =
        (List.finRange n).take m ++ [⟨m, hmLt⟩] := by
      rw [List.take_add_one]
      simp [hmLt]
    rw [hTake]
    simp only [List.foldl_append, List.foldl_cons, List.foldl_nil]
    have hPowSplit : 2 ^ (m + 1) = 2 ^ m + 2 ^ m := by
      rw [Nat.pow_succ]; omega
    have hRangeSplit : List.range (2 ^ (m + 1)) =
        List.range (2 ^ m) ++ (List.range (2 ^ m)).map (fun s => s + 2 ^ m) := by
      rw [hPowSplit, List.range_add]
      congr 1
      rw [List.map_congr_left]
      intro s _; omega
    rw [hRangeSplit, List.foldl_append]
    let prefProd := fun (s : Nat) =>
      ((List.finRange n).take m).foldl
        (fun prod i => prod * signBitLrNum (pDis i) (qAgr i) (Nat.testBit s i.val) (tmpl.getLsbD i.val))
        1
    let denM := ((List.finRange n).take m).foldl (fun prod i => prod * (qAgr i + pDis i)) 1
    let idxM : Fin n := ⟨m, hmLt⟩
    have hBitLo : ∀ s < 2 ^ m, Nat.testBit s m = false := by
      intro s hs
      exact Nat.testBit_lt_two_pow hs
    have hBitHi : ∀ s < 2 ^ m, Nat.testBit (s + 2 ^ m) m = true := by
      intro s hs
      rw [Nat.testBit_eq_decide_div_mod_eq]
      have hpos : 0 < 2 ^ m := Nat.pow_pos (by decide)
      have hdiv : (s + 2 ^ m) / 2 ^ m = 1 := by
        rw [Nat.add_div_right s hpos, Nat.div_eq_of_lt hs, Nat.zero_add]
      rw [hdiv]
      rfl
    have hPrefSame : ∀ s < 2 ^ m, prefProd (s + 2 ^ m) = prefProd s := by
      intro s _
      dsimp only [prefProd]
      have hMemLt : ∀ i ∈ (List.finRange n).take m, i.val < m := by
        intro i hi
        rcases List.mem_iff_getElem.mp hi with ⟨k, hk, hget⟩
        simp only [List.length_take, List.length_finRange] at hk
        have hval := congrArg Fin.val hget
        simp at hval
        omega
      have hCongr : ∀ (xs : List (Fin n)), (∀ i ∈ xs, i.val < m) → ∀ init : Nat,
          xs.foldl (fun prod i =>
            prod * signBitLrNum (pDis i) (qAgr i) (Nat.testBit (s + 2 ^ m) i.val) (tmpl.getLsbD i.val)) init =
          xs.foldl (fun prod i =>
            prod * signBitLrNum (pDis i) (qAgr i) (Nat.testBit s i.val) (tmpl.getLsbD i.val)) init := by
        intro xs
        induction xs with
        | nil => intros; rfl
        | cons x rest ihx =>
          intro hlt init
          simp only [List.foldl_cons]
          have hbit : Nat.testBit (s + 2 ^ m) x.val = Nat.testBit s x.val := by
            have hxlt : x.val < m := hlt x List.mem_cons_self
            have hmod : (s + 2 ^ m) % (2 ^ (x.val + 1)) = s % (2 ^ (x.val + 1)) := by
              have hdvd : 2 ^ (x.val + 1) ∣ 2 ^ m := Nat.pow_dvd_pow 2 (by omega)
              rcases hdvd with ⟨k, hk⟩
              rw [hk, Nat.add_mul_mod_self_left]
            rw [Nat.testBit_eq_decide_div_mod_eq, Nat.testBit_eq_decide_div_mod_eq]
            have hdiv : ((s + 2 ^ m) / 2 ^ x.val) % 2 = (s / 2 ^ x.val) % 2 := by
              have h1 : ∀ a : Nat, (a / 2 ^ x.val) % 2 = (a % 2 ^ (x.val + 1)) / 2 ^ x.val := by
                intro a
                rw [Nat.pow_succ, Nat.mod_mul_right_div_self]
              rw [h1 (s + 2 ^ m), h1 s, hmod]
            rw [hdiv]
          rw [hbit]
          exact ihx (fun y hy => hlt y (List.mem_cons_of_mem x hy)) _
      exact hCongr _ hMemLt 1
    let wFalse := signBitLrNum (pDis idxM) (qAgr idxM) false (tmpl.getLsbD m)
    let wTrue  := signBitLrNum (pDis idxM) (qAgr idxM) true  (tmpl.getLsbD m)
    have hTwoWeights : wFalse + wTrue = 2 * (qAgr idxM + pDis idxM) := by
      dsimp only [wFalse, wTrue, signBitLrNum]
      cases tmpl.getLsbD m <;> simp <;> omega
    have hFirstHalf :
        (List.range (2 ^ m)).foldl
          (fun sum s =>
            sum + prefProd s * signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit s m) (tmpl.getLsbD m))
          0 =
        (List.range (2 ^ m)).foldl (fun sum s => sum + prefProd s * wFalse) 0 := by
      have hCongr : ∀ (xs : List Nat), (∀ s ∈ xs, s < 2 ^ m) → ∀ init : Nat,
          xs.foldl (fun sum s =>
            sum + prefProd s * signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit s m) (tmpl.getLsbD m)) init =
          xs.foldl (fun sum s => sum + prefProd s * wFalse) init := by
        intro xs
        induction xs with
        | nil => intros; rfl
        | cons s rest ihs =>
          intro hlt init
          simp only [List.foldl_cons]
          rw [hBitLo s (hlt s List.mem_cons_self)]
          exact ihs (fun y hy => hlt y (List.mem_cons_of_mem s hy)) _
      exact hCongr (List.range (2 ^ m)) (fun s hs => List.mem_range.mp hs) 0
    have hSecondHalf : ∀ init : Nat,
        ((List.range (2 ^ m)).map (fun s => s + 2 ^ m)).foldl
          (fun sum s =>
            sum + prefProd s * signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit s m) (tmpl.getLsbD m))
          init =
        init + (List.range (2 ^ m)).foldl (fun sum s => sum + prefProd s * wTrue) 0 := by
      intro init
      rw [List.foldl_map]
      rw [foldl_add_init
        (fun s => prefProd (s + 2 ^ m) * signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit (s + 2 ^ m) m) (tmpl.getLsbD m))
        (List.range (2 ^ m)) init]
      congr 1
      have hCongr : ∀ (xs : List Nat), (∀ s ∈ xs, s < 2 ^ m) → ∀ acc : Nat,
          xs.foldl (fun sum s =>
            sum + prefProd (s + 2 ^ m) *
              signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit (s + 2 ^ m) m) (tmpl.getLsbD m)) acc =
          xs.foldl (fun sum s => sum + prefProd s * wTrue) acc := by
        intro xs
        induction xs with
        | nil => intros; rfl
        | cons s rest ihs =>
          intro hlt acc
          simp only [List.foldl_cons]
          have hslt := hlt s List.mem_cons_self
          rw [hPrefSame s hslt, hBitHi s hslt]
          exact ihs (fun y hy => hlt y (List.mem_cons_of_mem s hy)) _
      exact hCongr (List.range (2 ^ m)) (fun s hs => List.mem_range.mp hs) 0
    change ((List.range (2 ^ m)).map (fun s => s + 2 ^ m)).foldl
      (fun sum s =>
        sum + prefProd s * signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit s m) (tmpl.getLsbD m))
      ((List.range (2 ^ m)).foldl
        (fun sum s =>
          sum + prefProd s * signBitLrNum (pDis idxM) (qAgr idxM) (Nat.testBit s m) (tmpl.getLsbD m))
        0) = 2 ^ (m + 1) * (denM * (qAgr idxM + pDis idxM))
    rw [hFirstHalf, hSecondHalf, ← foldl_add_fn (fun s => prefProd s * wFalse) (fun s => prefProd s * wTrue)]
    have hFactorSum :
        (List.range (2 ^ m)).foldl (fun sum s => sum + (prefProd s * wFalse + prefProd s * wTrue)) 0 =
          (wFalse + wTrue) * (List.range (2 ^ m)).foldl (fun sum s => sum + prefProd s) 0 := by
      rw [foldl_mul_left (wFalse + wTrue) prefProd (List.range (2 ^ m))]
      congr 1; funext sum s
      rw [← Nat.mul_add, Nat.mul_comm]
    rw [hFactorSum, hTwoWeights, ih (by omega), Nat.pow_succ]
    change (2 * (qAgr idxM + pDis idxM)) * (2 ^ m * denM) = (2 ^ m * 2) * (denM * (qAgr idxM + pDis idxM))
    ac_rfl

/-- Theorem 38 (`sign_mixture_null_mean`):
    Under fair independent coin signs (`2^n` equiprobable sign vectors `BitVec n`) at fixed
    magnitudes (`wAgree = 2 * qAgr`, `wDisagree = 2 * pDis`, common denominator `qAgr + pDis`) and
    nonnegative template prior weights `prior : Fin M → Nat` summing to at most `priorDen`, every
    individual template has exact `H_0` mean likelihood ratio `1` and the finite prior mixture has
    `H_0` mean likelihood ratio at most `1`. -/
theorem sign_mixture_null_mean
    {n M : Nat}
    (pDis qAgr : Fin n → Nat)
    (_hDenPos : ∀ i : Fin n, 0 < qAgr i + pDis i)
    (tmpl : Fin M → BitVec n)
    (prior : Fin M → Nat)
    (priorDen : Nat)
    (hPriorLe : sumFinNat prior ≤ priorDen) :
    let wordDen := signWordLrDen pDis qAgr
    (∀ c : BitVec n,
      sumFinNat (fun ω : Fin (2 ^ n) => signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) c) =
        2 ^ n * wordDen) ∧
    sumFinNat (fun ω : Fin (2 ^ n) =>
      sumFinNat (fun m : Fin M =>
        prior m * signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) (tmpl m))) ≤
      2 ^ n * (priorDen * wordDen) := by
  dsimp only
  have hSingle : ∀ c : BitVec n,
      sumFinNat (fun ω : Fin (2 ^ n) => signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) c) =
        2 ^ n * signWordLrDen pDis qAgr := by
    intro c
    have hPref := signWord_prefix_sum pDis qAgr c n (Nat.le_refl n)
    have hTakeAll : (List.finRange n).take n = List.finRange n :=
      List.take_of_length_le (by rw [List.length_finRange]; exact Nat.le_refl n)
    rw [hTakeAll] at hPref
    unfold sumFinNat signWordLrNum signWordLrDen
    have hFinToRange : ∀ (g : Nat → Nat),
        (List.finRange (2 ^ n)).foldl (fun acc (ω : Fin (2 ^ n)) => acc + g ω.val) 0 =
          (List.range (2 ^ n)).foldl (fun acc s => acc + g s) 0 := by
      intro g
      rw [← List.foldl_map (f := Fin.val) (g := fun acc s => acc + g s), map_val_finRange]
    rw [hFinToRange (fun s =>
      (List.finRange n).foldl
        (fun acc i => acc * signBitLrNum (pDis i) (qAgr i)
          ((BitVec.ofNat n s).getLsbD i.val) (c.getLsbD i.val))
        1)]
    have hBitEq : ∀ (s : Nat) (i : Fin n),
        (BitVec.ofNat n s).getLsbD i.val = Nat.testBit s i.val := by
      intro s i
      rw [BitVec.getLsbD_ofNat]
      simp [i.isLt]
    have hBodyEq :
        (List.range (2 ^ n)).foldl
          (fun acc s =>
            acc + (List.finRange n).foldl
              (fun prod i => prod * signBitLrNum (pDis i) (qAgr i)
                ((BitVec.ofNat n s).getLsbD i.val) (c.getLsbD i.val))
              1)
          0 =
        (List.range (2 ^ n)).foldl
          (fun acc s =>
            acc + (List.finRange n).foldl
              (fun prod i => prod * signBitLrNum (pDis i) (qAgr i)
                (Nat.testBit s i.val) (c.getLsbD i.val))
              1)
          0 := by
      congr 1; funext acc s
      congr 1; congr 1; funext prod i
      rw [hBitEq s i]
    rw [hBodyEq]
    exact hPref
  refine ⟨hSingle, ?_⟩
  rw [(sumFinNat_swap (fun (m : Fin M) (ω : Fin (2 ^ n)) =>
        prior m * signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) (tmpl m))).symm]
  calc
    sumFinNat (fun m : Fin M =>
      sumFinNat (fun ω : Fin (2 ^ n) =>
        prior m * signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) (tmpl m)))
        = sumFinNat (fun m : Fin M =>
            prior m * sumFinNat (fun ω : Fin (2 ^ n) =>
              signWordLrNum pDis qAgr (BitVec.ofNat n ω.val) (tmpl m))) := by
            congr 1; funext m
            exact (mul_sumFinNat (prior m) _).symm
    _ = sumFinNat (fun m : Fin M => prior m * (2 ^ n * signWordLrDen pDis qAgr)) := by
            congr 1; funext m
            rw [hSingle (tmpl m)]
    _ = (2 ^ n * signWordLrDen pDis qAgr) * sumFinNat prior := by
            rw [mul_sumFinNat (2 ^ n * signWordLrDen pDis qAgr) prior]
            congr 1; funext m; exact Nat.mul_comm _ _
    _ ≤ (2 ^ n * signWordLrDen pDis qAgr) * priorDen :=
            Nat.mul_le_mul_left _ hPriorLe
    _ = 2 ^ n * (priorDen * signWordLrDen pDis qAgr) := by ac_rfl

/-! ### Theorem 40: `joint_check_no_double_credit` -/

private theorem nodup_map_of_inj {α β : Type} (f : α → β)
    (hf : ∀ a b : α, f a = f b → a = b) :
    ∀ xs : List α, xs.Nodup → (xs.map f).Nodup
  | [], _ => List.Pairwise.nil
  | x :: xs, hnd => by
      rcases List.nodup_cons.mp hnd with ⟨hxNotIn, hndXs⟩
      rw [List.map_cons, List.nodup_cons]
      refine ⟨?_, nodup_map_of_inj f hf xs hndXs⟩
      intro hmem
      rcases List.mem_map.mp hmem with ⟨y, hyIn, hfy⟩
      exact hxNotIn (hf y x hfy ▸ hyIn)

/-- Theorem 40 (`joint_check_no_double_credit`):
    Conditioning candidate masses on a deterministic membership check twice equals conditioning
    once, and folding a deterministic CRC into an injective generator (`foldCrc : Fin U → Fin K`
    bijecting onto `{x | crcValid x = true}`) produces the exact same total valid mass, winner
    mass, rival sum, and posterior odds as conditioning `Fin K` on `crcValid` once (zero extra
    independent CRC-width evidence factor). -/
theorem joint_check_no_double_credit
    {U K : Nat}
    (mass : Fin K → Nat)
    (crcValid : Fin K → Bool)
    (foldCrc : Fin U → Fin K)
    (hInj : ∀ u1 u2 : Fin U, foldCrc u1 = foldCrc u2 → u1 = u2)
    (hValid : ∀ u : Fin U, crcValid (foldCrc u) = true)
    (hSurj : ∀ x : Fin K, crcValid x = true → ∃ u : Fin U, foldCrc u = x)
    (w : Fin U) :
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
     W_folded = W_cond ∧ D_folded = D_cond) := by
  have hIdem : ∀ x : Fin K,
      condCheckOnce (condCheckOnce mass crcValid) crcValid x = condCheckOnce mass crcValid x := by
    intro x
    unfold condCheckOnce
    cases crcValid x <;> rfl
  have hIdemSum :
      sumFinNat (condCheckOnce (condCheckOnce mass crcValid) crcValid) =
        sumFinNat (condCheckOnce mass crcValid) := by
    congr 1; funext x; exact hIdem x
  have hReindex : ∀ (f : Fin K → Nat),
      sumFinNat (fun u : Fin U => f (foldCrc u)) = sumFinNat (condCheckOnce f crcValid) := by
    intro f
    unfold sumFinNat condCheckOnce
    have hMapNodup : ((List.finRange U).map foldCrc).Nodup :=
      nodup_map_of_inj foldCrc hInj (List.finRange U) (List.nodup_finRange U)
    have hFoldMap :
        (List.finRange U).foldl (fun acc u => acc + f (foldCrc u)) 0 =
          ((List.finRange U).map foldCrc).foldl (fun acc x => acc + f x) 0 := by
      rw [List.foldl_map]
    rw [hFoldMap]
    have hFilterNodup : ((List.finRange K).filter crcValid).Nodup :=
      (List.nodup_finRange K).filter crcValid
    have hFilterSum :
        (List.finRange K).foldl (fun acc x => acc + if crcValid x then f x else 0) 0 =
          ((List.finRange K).filter crcValid).foldl (fun acc x => acc + f x) 0 := by
      have hgen : ∀ (xs : List (Fin K)),
          xs.foldl (fun acc x => acc + if crcValid x then f x else 0) 0 =
            (xs.filter crcValid).foldl (fun acc x => acc + f x) 0 := by
        intro xs
        induction xs with
        | nil => rfl
        | cons x rest ih =>
          simp only [List.foldl_cons, Nat.zero_add, List.filter_cons]
          cases hcx : crcValid x
          · simp only [Bool.false_eq_true, ↓reduceIte]
            exact ih
          · simp only [↓reduceIte, List.foldl_cons, Nat.zero_add]
            rw [foldl_add_init (fun y => if crcValid y then f y else 0) rest (f x),
                foldl_add_init f (rest.filter crcValid) (f x), ih]
      exact hgen (List.finRange K)
    rw [hFilterSum]
    have hSameSet : ∀ x : Fin K,
        x ∈ (List.finRange U).map foldCrc ↔ x ∈ (List.finRange K).filter crcValid := by
      intro x
      simp only [List.mem_map, List.mem_finRange, true_and, List.mem_filter]
      constructor
      · rintro ⟨u, rfl⟩
        exact hValid u
      · intro hx
        exact hSurj x hx
    have hNodupPermSum : ∀ (as bs : List (Fin K)),
        as.Nodup → bs.Nodup → (∀ x, x ∈ as ↔ x ∈ bs) →
        as.foldl (fun acc x => acc + f x) 0 = bs.foldl (fun acc x => acc + f x) 0 := by
      intro as
      induction as with
      | nil =>
        intro bs _ _ hiff
        cases bs with
        | nil => rfl
        | cons b rest =>
          have hb : b ∈ ([] : List (Fin K)) := (hiff b).mpr List.mem_cons_self
          cases hb
      | cons a rest ih =>
        intro bs hndA hndB hiff
        rcases List.nodup_cons.mp hndA with ⟨haNotIn, hndRest⟩
        have haInB : a ∈ bs := (hiff a).mp List.mem_cons_self
        have hEraseSum : ∀ (ys : List (Fin K)), ys.Nodup → a ∈ ys →
            ys.foldl (fun acc x => acc + f x) 0 =
              f a + (ys.erase a).foldl (fun acc x => acc + f x) 0 := by
          intro ys
          induction ys with
          | nil => intro _ hm; cases hm
          | cons y yr ihy =>
            intro hndY hmY
            rcases List.nodup_cons.mp hndY with ⟨_, hndYr⟩
            by_cases hya : y == a
            · have heq : y = a := beq_iff_eq.mp hya
              subst heq
              simp only [List.foldl_cons, Nat.zero_add, List.erase_cons_head]
              exact foldl_add_init f yr (f y)
            · have hyaFalse : (y == a) = false := Bool.eq_false_iff.mpr hya
              have hne : y ≠ a := fun h => hya (beq_iff_eq.mpr h)
              have haYr : a ∈ yr := by
                rcases List.mem_cons.mp hmY with rfl | hin
                · exact False.elim (hne rfl)
                · exact hin
              simp only [List.foldl_cons, Nat.zero_add]
              rw [List.erase_cons_tail (by simpa using hyaFalse), List.foldl_cons, Nat.zero_add,
                  foldl_add_init f yr (f y), foldl_add_init f (yr.erase a) (f y),
                  ihy hndYr haYr]
              omega
        rw [List.foldl_cons, Nat.zero_add, foldl_add_init f rest (f a),
            hEraseSum bs hndB haInB]
        congr 1
        apply ih (bs.erase a) hndRest (hndB.erase a)
        intro x
        constructor
        · intro hxRest
          have hxa : x ≠ a := fun h => haNotIn (h ▸ hxRest)
          exact (List.mem_erase_of_ne hxa).mpr ((hiff x).mp (List.mem_cons_of_mem a hxRest))
        · intro hxEr
          have hxa : x ≠ a := fun h => hndB.not_mem_erase (h ▸ hxEr)
          have hxInB : x ∈ bs := List.mem_of_mem_erase hxEr
          rcases List.mem_cons.mp ((hiff x).mpr hxInB) with rfl | hIn
          · exact False.elim (hxa rfl)
          · exact hIn
    exact hNodupPermSum _ _ hMapNodup hFilterNodup hSameSet
  have hCountU : sumFinNat (condCheckOnce (fun _ : Fin K => 1) crcValid) = U := by
    rw [← hReindex (fun _ => 1)]
    unfold sumFinNat
    rw [foldl_const 1 (List.finRange U), List.length_finRange, Nat.mul_one]
  have hWinEq : mass (foldCrc w) = condCheckOnce mass crcValid (foldCrc w) := by
    unfold condCheckOnce
    rw [hValid w]
    simp
  refine ⟨hIdem, hIdemSum, hReindex mass, hCountU, ?_⟩
  dsimp only
  rw [hReindex mass, ← hWinEq]
  exact ⟨rfl, rfl⟩

end BobcatBounds
