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
    For width-valid `int8_t` (`width = 8`, `[-128, 127]`) and `int16_t` (`width = 16`,
    `[-32768, 32767]`) raw channel inputs, promotion, widened minimum handling (`-128 -> -127`,
    `-32768 -> -32767`), RNE scaling, and saturation yield normalized Q8 LLRs strictly within
    `[-32767, 32767]`, preserve zero and sign monotonicity, keep intermediate products and RNE
    rounding numerators in signed 64-bit bounds, and ensure every allowed Q8 disagreement total
    (and its Q16-scaled `256 * D` distance) fits signed 64 bits. -/
theorem llr_clamp_safe
    (rawVal : Int) (width : Nat) (scaleQ16 : Nat)
    (hRaw : (width = 8 ∧ -128 ≤ rawVal ∧ rawVal ≤ 127) ∨
            (width = 16 ∧ -32768 ≤ rawVal ∧ rawVal ≤ 32767))
    (_hScaleLo : 1 ≤ scaleQ16) (hScaleHi : scaleQ16 ≤ kBobcatMaxLlrScaleQ16)
    (obsCount visits : Nat)
    (hObs : obsCount ≤ kBobcatMaxObservations)
    (hVis : visits ≤ kBobcatMaxHarqVisits)
    (disagree : Fin obsCount → Int)
    (hDis : ∀ i : Fin obsCount, 0 ≤ disagree i ∧ disagree i ≤ Int.ofNat (visits * kBobcatMaxQ8Mag)) :
    let out := normalizeOneLlrQ8 rawVal width scaleQ16
    let prod := normalizeOneLlrIntermProd rawVal width scaleQ16
    let totalDisQ8 := (List.finRange obsCount).foldl (fun acc i => acc + disagree i) 0
    (-32767 ≤ out ∧ out ≤ 32767) ∧
    (rawVal = 0 → out = 0) ∧
    (0 ≤ rawVal → 0 ≤ out) ∧
    (rawVal ≤ 0 → out ≤ 0) ∧
    (Int.ofNat prod ≤ kInt64MaxVal ∧ Int.ofNat (prod + 32768) ≤ kInt64MaxVal) ∧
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
  have hv_abs : v.natAbs ≤ 32767 := by
    dsimp only [v]
    rcases hRaw with ⟨rfl, hLo, hHi⟩ | ⟨rfl, hLo, hHi⟩
    · simp only [beq_self_eq_true, ↓reduceIte]
      by_cases hm : rawVal ≤ -128 <;> simp only [hm, ↓reduceIte] <;> omega
    · have hbf : ((16 : Nat) == 8) = false := by decide
      rw [hbf]
      simp only [Bool.false_eq_true, ↓reduceIte]
      by_cases hm : rawVal ≤ -32768 <;> simp only [hm, ↓reduceIte] <;> omega
  have hProdEq : normalizeOneLlrIntermProd rawVal width scaleQ16 = v.natAbs * scaleQ16 := rfl
  have hProdBound : normalizeOneLlrIntermProd rawVal width scaleQ16 ≤ 32767 * 262144 := by
    rw [hProdEq]
    have hMaxSc : kBobcatMaxLlrScaleQ16 = 262144 := rfl
    rw [hMaxSc] at hScaleHi
    exact Nat.mul_le_mul hv_abs hScaleHi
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
  have hmax_val : kBobcatMaxObservations * (kBobcatMaxHarqVisits * kBobcatMaxQ8Mag) = 17179344896 := rfl
  rw [hmax_val] at hmax_prod
  have hmax_int : ((obsCount * (visits * kBobcatMaxQ8Mag) : Nat) : Int) ≤ 17179344896 := by
    exact Int.ofNat_le.mpr hmax_prod
  have hProd64 : Int.ofNat (normalizeOneLlrIntermProd rawVal width scaleQ16) ≤ kInt64MaxVal :=
    Int.ofNat_le.mpr (Nat.le_trans hProdBound (by decide))
  have hProdRne64 : Int.ofNat (normalizeOneLlrIntermProd rawVal width scaleQ16 + 32768) ≤ kInt64MaxVal :=
    Int.ofNat_le.mpr (Nat.le_trans (Nat.add_le_add_right hProdBound 32768) (by decide))
  unfold kInt64MinVal kInt64MaxVal
  refine ⟨hsc.1,
          fun h0 => hsc.2.1 (hv_sign.1 h0),
          fun hp => hsc.2.2.1 (hv_sign.2.1 hp),
          fun hn => hsc.2.2.2 (hv_sign.2.2 hn),
          ⟨hProd64, hProdRne64⟩,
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

private theorem ceil_div_mul_ge (a D : Nat) (hD : 0 < D) :
    a ≤ ((a + (D - 1)) / D) * D := by
  have hMod := Nat.div_add_mod (a + (D - 1)) D
  have hLt := Nat.mod_lt (a + (D - 1)) hD
  have hComm : D * ((a + (D - 1)) / D) = ((a + (D - 1)) / D) * D := Nat.mul_comm _ _
  rw [hComm] at hMod
  generalize (a + (D - 1)) / D * D = qD at hMod
  generalize (a + (D - 1)) % D = rD at hMod hLt
  omega

private def q96SqLo : Nat → Nat → Nat
  | 0, x => x
  | k + 1, x => q96SqLo k ((x * x) / (2 ^ 96))

private def q96SqHi : Nat → Nat → Nat
  | 0, x => x
  | k + 1, x => q96SqHi k ((x * x) / (2 ^ 96) + 1)

private theorem q96SqLo_bound (B : Nat) (hB : 2 ^ 96 = B) :
    ∀ (k x : Nat), q96SqLo k x * B ^ (2 ^ k - 1) ≤ x ^ (2 ^ k)
  | 0, x => by
      dsimp only [q96SqLo]
      have h0 : 2 ^ 0 - 1 = 0 := rfl
      have h1 : 2 ^ 0 = 1 := rfl
      rw [h0, h1, Nat.pow_zero, Nat.pow_one, Nat.mul_one]
      exact Nat.le_refl x
  | k + 1, x => by
      dsimp only [q96SqLo]
      let y := (x * x) / (2 ^ 96)
      have hy : y * B ≤ x * x := by
        rw [← hB]
        exact Nat.div_mul_le_self (x * x) (2 ^ 96)
      have hPowY : (y * B) ^ (2 ^ k) ≤ (x * x) ^ (2 ^ k) := Nat.pow_le_pow_left hy (2 ^ k)
      have hRhs : (x * x) ^ (2 ^ k) = x ^ (2 ^ (k + 1)) := by
        rw [← Nat.pow_two, ← Nat.pow_mul, Nat.pow_succ, Nat.mul_comm 2 (2 ^ k)]
      have hLhsY : (y * B) ^ (2 ^ k) = y ^ (2 ^ k) * B ^ (2 ^ k) :=
        Nat.mul_pow y B (2 ^ k)
      rw [hLhsY, hRhs] at hPowY
      have ih := Nat.mul_le_mul_right (B ^ (2 ^ k)) (q96SqLo_bound B hB k y)
      have hExp : (2 ^ k - 1) + 2 ^ k = 2 ^ (k + 1) - 1 := by
        have hkPos : 1 ≤ 2 ^ k := Nat.two_pow_pos k
        rw [Nat.pow_succ]; omega
      have hAssoc :
          (q96SqLo k y * B ^ (2 ^ k - 1)) * B ^ (2 ^ k) =
            q96SqLo k y * B ^ (2 ^ (k + 1) - 1) := by
        rw [Nat.mul_assoc, ← Nat.pow_add, hExp]
      rw [hAssoc] at ih
      exact Nat.le_trans ih hPowY

private theorem q96SqHi_bound (B : Nat) (hB : 2 ^ 96 = B) (hBPos : 0 < B) :
    ∀ (k x : Nat), x ^ (2 ^ k) ≤ q96SqHi k x * B ^ (2 ^ k - 1)
  | 0, x => by
      dsimp only [q96SqHi]
      have h0 : 2 ^ 0 - 1 = 0 := rfl
      have h1 : 2 ^ 0 = 1 := rfl
      rw [h0, h1, Nat.pow_zero, Nat.pow_one, Nat.mul_one]
      exact Nat.le_refl x
  | k + 1, x => by
      dsimp only [q96SqHi]
      let y := (x * x) / (2 ^ 96) + 1
      have hy : x * x ≤ y * B := by
        dsimp only [y]
        have hDivMod : B * ((x * x) / B) + (x * x) % B = x * x := Nat.div_add_mod (x * x) B
        have hModLt : (x * x) % B < B := Nat.mod_lt (x * x) hBPos
        have hB2 : (x * x) / (2 ^ 96) = (x * x) / B := by rw [hB]
        rw [hB2, Nat.add_mul, Nat.one_mul, Nat.mul_comm ((x * x) / B) B]
        generalize B * ((x * x) / B) = qB at hDivMod ⊢
        generalize (x * x) % B = rB at hDivMod hModLt
        omega
      have hPowY : (x * x) ^ (2 ^ k) ≤ (y * B) ^ (2 ^ k) := Nat.pow_le_pow_left hy (2 ^ k)
      have hLhs : (x * x) ^ (2 ^ k) = x ^ (2 ^ (k + 1)) := by
        rw [← Nat.pow_two, ← Nat.pow_mul, Nat.pow_succ, Nat.mul_comm 2 (2 ^ k)]
      have hRhsY : (y * B) ^ (2 ^ k) = y ^ (2 ^ k) * B ^ (2 ^ k) :=
        Nat.mul_pow y B (2 ^ k)
      rw [hLhs, hRhsY] at hPowY
      have ih := Nat.mul_le_mul_right (B ^ (2 ^ k)) (q96SqHi_bound B hB hBPos k y)
      have hExp : (2 ^ k - 1) + 2 ^ k = 2 ^ (k + 1) - 1 := by
        have hkPos : 1 ≤ 2 ^ k := Nat.two_pow_pos k
        rw [Nat.pow_succ]; omega
      have hAssoc :
          (q96SqHi k y * B ^ (2 ^ k - 1)) * B ^ (2 ^ k) =
            q96SqHi k y * B ^ (2 ^ (k + 1) - 1) := by
        rw [Nat.mul_assoc, ← Nat.pow_add, hExp]
      rw [hAssoc] at ih
      exact Nat.le_trans hPowY ih

private theorem kPow2NegKCeilQ60_check_lo :
    ∀ bit : Fin 16, 2 * 2 ^ 96 ≤ q96SqLo (bit.val + 1) (kPow2NegKCeilQ60 bit * 2 ^ 36) := by
  decide

private theorem kPow2NegKCeilQ60_check_hi :
    ∀ bit : Fin 16, q96SqHi (bit.val + 1) ((kPow2NegKCeilQ60 bit - 1) * 2 ^ 36) < 2 * 2 ^ 96 := by
  decide

private theorem kPow2NegKCeilQ60_exact_enclosure_aux
    (B P60 P36 : Nat)
    (hB : 2 ^ 96 = B) (hBPos : 0 < B)
    (hP36 : 2 ^ 36 = P36) (hP36Pos : 0 < P36)
    (hMul : P60 * P36 = B)
    (bit : Fin 16) :
    (kPow2NegKCeilQ60 bit - 1) ^ (2 ^ (bit.val + 1)) < 2 * P60 ^ (2 ^ (bit.val + 1)) ∧
    2 * P60 ^ (2 ^ (bit.val + 1)) ≤ (kPow2NegKCeilQ60 bit) ^ (2 ^ (bit.val + 1)) := by
  let k := bit.val + 1
  have hkPos : 1 ≤ 2 ^ k := Nat.two_pow_pos k
  have hPowB : B ^ (2 ^ k) = P60 ^ (2 ^ k) * P36 ^ (2 ^ k) := by
    rw [← hMul, Nat.mul_pow]
  have hPowBSplit : B * B ^ (2 ^ k - 1) = B ^ (2 ^ k) := by
    have h1 : 1 + (2 ^ k - 1) = 2 ^ k := by omega
    calc
      B * B ^ (2 ^ k - 1) = B ^ 1 * B ^ (2 ^ k - 1) := by rw [Nat.pow_one]
      _ = B ^ (1 + (2 ^ k - 1)) := (Nat.pow_add B 1 (2 ^ k - 1)).symm
      _ = B ^ (2 ^ k) := by rw [h1]
  have h36PowPos : 0 < P36 ^ (2 ^ k) := Nat.pow_pos hP36Pos
  have hBRemPos : 0 < B ^ (2 ^ k - 1) := Nat.pow_pos hBPos
  constructor
  · have h1 := q96SqHi_bound B hB hBPos k ((kPow2NegKCeilQ60 bit - 1) * P36)
    have hChk : q96SqHi k ((kPow2NegKCeilQ60 bit - 1) * P36) < 2 * B := by
      rw [← hP36, ← hB]
      exact kPow2NegKCeilQ60_check_hi bit
    have h2 := Nat.mul_lt_mul_of_pos_right hChk hBRemPos
    have h3 : ((kPow2NegKCeilQ60 bit - 1) * P36) ^ (2 ^ k) <
        (2 * P60 ^ (2 ^ k)) * P36 ^ (2 ^ k) := by
      calc
        ((kPow2NegKCeilQ60 bit - 1) * P36) ^ (2 ^ k)
            ≤ q96SqHi k ((kPow2NegKCeilQ60 bit - 1) * P36) * B ^ (2 ^ k - 1) := h1
        _ < (2 * B) * B ^ (2 ^ k - 1) := h2
        _ = 2 * (B * B ^ (2 ^ k - 1)) := by rw [Nat.mul_assoc]
        _ = 2 * (P60 ^ (2 ^ k) * P36 ^ (2 ^ k)) := by rw [hPowBSplit, hPowB]
        _ = (2 * P60 ^ (2 ^ k)) * P36 ^ (2 ^ k) := by rw [Nat.mul_assoc]
    rw [Nat.mul_pow] at h3
    exact Nat.lt_of_mul_lt_mul_right h3
  · have h1 := q96SqLo_bound B hB k (kPow2NegKCeilQ60 bit * P36)
    have hChk : 2 * B ≤ q96SqLo k (kPow2NegKCeilQ60 bit * P36) := by
      rw [← hP36, ← hB]
      exact kPow2NegKCeilQ60_check_lo bit
    have h2 := Nat.mul_le_mul_right (B ^ (2 ^ k - 1)) hChk
    have h3 : (2 * P60 ^ (2 ^ k)) * P36 ^ (2 ^ k) ≤
        (kPow2NegKCeilQ60 bit * P36) ^ (2 ^ k) := by
      calc
        (2 * P60 ^ (2 ^ k)) * P36 ^ (2 ^ k)
            = 2 * (P60 ^ (2 ^ k) * P36 ^ (2 ^ k)) := by rw [Nat.mul_assoc]
        _ = 2 * (B * B ^ (2 ^ k - 1)) := by rw [← hPowB, ← hPowBSplit]
        _ = (2 * B) * B ^ (2 ^ k - 1) := by rw [Nat.mul_assoc]
        _ ≤ q96SqLo k (kPow2NegKCeilQ60 bit * P36) * B ^ (2 ^ k - 1) := h2
        _ ≤ (kPow2NegKCeilQ60 bit * P36) ^ (2 ^ k) := h1
    rw [Nat.mul_pow] at h3
    exact Nat.le_of_mul_le_mul_right h3 h36PowPos

private theorem kPow2NegKCeilQ60_exact_enclosure (bit : Fin 16) :
    (kPow2NegKCeilQ60 bit - 1) ^ (2 ^ (bit.val + 1)) < 2 * (2 ^ 60) ^ (2 ^ (bit.val + 1)) ∧
    2 * (2 ^ 60) ^ (2 ^ (bit.val + 1)) ≤ (kPow2NegKCeilQ60 bit) ^ (2 ^ (bit.val + 1)) :=
  kPow2NegKCeilQ60_exact_enclosure_aux (2 ^ 96) (2 ^ 60) (2 ^ 36)
    rfl (Nat.two_pow_pos 96) rfl (Nat.two_pow_pos 36) (by rw [← Nat.pow_add]) bit

private def exp2FracLoopStep (fracQ16 : Nat) (acc : Nat) (i : Nat) : Nat :=
  if h : i < 16 then
    let oneQ60 := 1 <<< 60
    if ((fracQ16 >>> (15 - i)) &&& 1) != 0 then
      (acc * kPow2NegKCeilQ60 ⟨i, h⟩ + (oneQ60 - 1)) / oneQ60
    else
      acc
  else
    acc

private theorem exp2FracLoop_prefix_enclosure_aux
    (M P60 : Nat) (hM : 2 ^ 16 = M) (hP60 : 2 ^ 60 = P60) (hP60Pos : 0 < P60)
    (fracQ16 : Nat) (hFracLt : fracQ16 < 65536) :
    ∀ (n : Nat), n ≤ 16 →
      let acc := (List.range n).foldl (exp2FracLoopStep fracQ16) P60
      let pref := (fracQ16 >>> (16 - n)) <<< (16 - n)
      2 ^ pref * P60 ^ M ≤ acc ^ M
  | 0, _ => by
      dsimp only
      rw [List.range_zero, List.foldl_nil, Nat.sub_zero]
      have hShr0 : fracQ16 >>> 16 = 0 := by
        rw [Nat.shiftRight_eq_div_pow]
        exact Nat.div_eq_of_lt hFracLt
      have h0Shl : (0 <<< 16 : Nat) = 0 := rfl
      rw [hShr0, h0Shl, Nat.pow_zero, Nat.one_mul]
      exact Nat.le_refl _
  | n + 1, hnLe => by
      dsimp only
      have hnLt : n < 16 := by omega
      rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
      let accPrev := (List.range n).foldl (exp2FracLoopStep fracQ16) P60
      have ih : 2 ^ ((fracQ16 >>> (16 - n)) <<< (16 - n)) * P60 ^ M ≤ accPrev ^ M :=
        exp2FracLoop_prefix_enclosure_aux M P60 hM hP60 hP60Pos fracQ16 hFracLt n (by omega)
      let sh := 15 - n
      have hSub1 : 16 - n = sh + 1 := by omega
      have hSub2 : 16 - (n + 1) = sh := by omega
      rw [hSub1] at ih
      rw [hSub2]
      have hBitSplit :
          (fracQ16 >>> sh) <<< sh =
            ((fracQ16 >>> (sh + 1)) <<< (sh + 1)) + (((fracQ16 >>> sh) % 2) * (2 ^ sh)) := by
        simp only [Nat.shiftRight_eq_div_pow, Nat.shiftLeft_eq]
        have hDiv2 : fracQ16 / (2 ^ (sh + 1)) = (fracQ16 / (2 ^ sh)) / 2 := by
          rw [Nat.pow_succ, ← Nat.div_div_eq_div_mul]
        rw [hDiv2, Nat.pow_succ]
        let u := fracQ16 / (2 ^ sh)
        change u * 2 ^ sh = (u / 2) * (2 ^ sh * 2) + (u % 2) * 2 ^ sh
        have hDm : 2 * (u / 2) + u % 2 = u := Nat.div_add_mod u 2
        calc
          u * 2 ^ sh = (2 * (u / 2) + u % 2) * 2 ^ sh := by congr 1; exact hDm.symm
          _ = (u / 2) * (2 ^ sh * 2) + (u % 2) * 2 ^ sh := by
                rw [Nat.add_mul]
                congr 1
                ac_rfl
      have hAnd1 : ((fracQ16 >>> sh) &&& 1) = (fracQ16 >>> sh) % 2 := Nat.and_one_is_mod _
      unfold exp2FracLoopStep
      simp only [hnLt, ↓reduceDIte]
      change 2 ^ ((fracQ16 >>> sh) <<< sh) * P60 ^ M ≤
        (if (((fracQ16 >>> sh) &&& 1) != 0) = true then
          (accPrev * kPow2NegKCeilQ60 ⟨n, hnLt⟩ + ((1 <<< 60) - 1)) / (1 <<< 60)
         else accPrev) ^ M
      rw [hAnd1]
      have hModCases : (fracQ16 >>> sh) % 2 = 0 ∨ (fracQ16 >>> sh) % 2 = 1 := by omega
      rcases hModCases with hM0 | hM1
      · rw [hBitSplit, hM0, Nat.zero_mul, Nat.add_zero]
        have hBne0 : ((0 : Nat) != 0) = false := rfl
        rw [hBne0]
        exact ih
      · rw [hBitSplit, hM1, Nat.one_mul]
        have hBne1 : ((1 : Nat) != 0) = true := rfl
        rw [hBne1]
        simp only [↓reduceIte]
        let tBit := kPow2NegKCeilQ60 ⟨n, hnLt⟩
        let accNext := (accPrev * tBit + ((1 <<< 60) - 1)) / (1 <<< 60)
        have hCeil0 : accPrev * tBit ≤ accNext * (1 <<< 60) :=
          ceil_div_mul_ge (accPrev * tBit) (1 <<< 60) (by decide)
        have hOne60 : (1 <<< 60 : Nat) = P60 := by rw [Nat.shiftLeft_eq, Nat.one_mul, hP60]
        have hCeil : accPrev * tBit ≤ accNext * P60 := by rw [← hOne60]; exact hCeil0
        have hCeilPow : (accPrev ^ M) * (tBit ^ M) ≤ (accNext ^ M) * (P60 ^ M) := by
          rw [← Nat.mul_pow, ← Nat.mul_pow]
          exact Nat.pow_le_pow_left hCeil M
        have hTab : 2 * P60 ^ (2 ^ (n + 1)) ≤ tBit ^ (2 ^ (n + 1)) := by
          rw [← hP60]
          exact (kPow2NegKCeilQ60_exact_enclosure ⟨n, hnLt⟩).2
        have hTabM : 2 ^ (2 ^ sh) * P60 ^ M ≤ tBit ^ M := by
          have hPowW := Nat.pow_le_pow_left hTab (2 ^ sh)
          have hExp16 : (2 ^ (n + 1)) * (2 ^ sh) = M := by
            rw [← Nat.pow_add]
            have h16 : (n + 1) + sh = 16 := by omega
            rw [h16, hM]
          rw [Nat.mul_pow, ← Nat.pow_mul, ← Nat.pow_mul, hExp16] at hPowW
          exact hPowW
        have hProd := Nat.mul_le_mul ih hTabM
        have hRearr :
            (2 ^ ((fracQ16 >>> (sh + 1)) <<< (sh + 1)) * P60 ^ M) *
              (2 ^ (2 ^ sh) * P60 ^ M) =
            (2 ^ (((fracQ16 >>> (sh + 1)) <<< (sh + 1)) + 2 ^ sh) * P60 ^ M) *
              (P60 ^ M) := by
          rw [Nat.pow_add]
          ac_rfl
        rw [hRearr] at hProd
        have hComb := Nat.le_trans hProd hCeilPow
        exact Nat.le_of_mul_le_mul_right hComb (Nat.pow_pos hP60Pos)

private theorem finRange_foldl_eq_range :
    ∀ (m : Nat) {α : Type} (f : α → Fin m → α) (g : α → Nat → α) (init : α),
      (∀ (a : α) (i : Fin m), f a i = g a i.val) →
      (List.finRange m).foldl f init = (List.range m).foldl g init := by
  intro m α f g init hfg
  have hMap : List.range m = (List.finRange m).map Fin.val := by
    apply List.ext_getElem
    · simp
    · intro i _ _; simp
  rw [hMap, List.foldl_map]
  have hGen : ∀ (xs : List (Fin m)) (acc : α),
      xs.foldl f acc = xs.foldl (fun a x => g a x.val) acc := by
    intro xs
    induction xs with
    | nil => intro acc; rfl
    | cons x xr ih => intro acc; simp [hfg, ih]
  exact hGen (List.finRange m) init

private theorem exp2FracCeilQ60_pow_ge
    (M P60 : Nat) (hM : 2 ^ 16 = M) (hP60 : 2 ^ 60 = P60) (hP60Pos : 0 < P60)
    (fracQ16 : Nat) (hFracLt : fracQ16 < 65536) :
    2 ^ fracQ16 * P60 ^ M ≤ (exp2FracCeilQ60 fracQ16) ^ M := by
  unfold exp2FracCeilQ60
  dsimp only
  have hOne60 : (1 <<< 60 : Nat) = P60 := by rw [Nat.shiftLeft_eq, Nat.one_mul, hP60]
  by_cases h0 : fracQ16 = 0
  · subst h0
    have hBeq0 : ((0 : Nat) == 0) = true := rfl
    rw [hBeq0]
    simp only [↓reduceIte]
    rw [hOne60, Nat.pow_zero, Nat.one_mul]
    exact Nat.le_refl _
  · have hbf : (fracQ16 == 0) = false := beq_false_of_ne h0
    rw [hbf]
    let stepFn := fun acc (bit : Fin 16) =>
      if ((fracQ16 >>> (15 - bit.val)) &&& 1) != 0 then
        (acc * kPow2NegKCeilQ60 bit + ((1 <<< 60) - 1)) / (1 <<< 60)
      else acc
    change 2 ^ fracQ16 * P60 ^ M ≤
      ((if false = true then (1 <<< 60) else (List.finRange 16).foldl stepFn (1 <<< 60)) ^ M)
    simp only [Bool.false_eq_true, ↓reduceIte]
    rw [hOne60]
    have hFoldEq :
        (List.finRange 16).foldl stepFn P60 =
          (List.range 16).foldl (exp2FracLoopStep fracQ16) P60 := by
      apply finRange_foldl_eq_range
      intro a bit
      dsimp only [stepFn, exp2FracLoopStep]
      simp only [bit.isLt, ↓reduceDIte]
    rw [hFoldEq]
    have h16 := exp2FracLoop_prefix_enclosure_aux M P60 hM hP60 hP60Pos fracQ16 hFracLt 16 (Nat.le_refl 16)
    dsimp only at h16
    have hSub0 : 16 - 16 = 0 := rfl
    rw [hSub0, Nat.shiftRight_zero, Nat.shiftLeft_zero] at h16
    exact h16

private theorem pow_strict_mono_pos {a b : Nat} (hLt : b < a) :
    ∀ {n : Nat}, 1 ≤ n → b ^ n < a ^ n
  | 0, hn => by omega
  | 1, _ => by rw [Nat.pow_one, Nat.pow_one]; exact hLt
  | m + 2, _ => by
      have ih := pow_strict_mono_pos hLt (n := m + 1) (by omega)
      rw [Nat.pow_succ b (m + 1), Nat.pow_succ a (m + 1)]
      have haPos : 0 < a := by omega
      calc
        b ^ (m + 1) * b ≤ b ^ (m + 1) * a := Nat.mul_le_mul_left _ (Nat.le_of_lt hLt)
        _ < a ^ (m + 1) * a := Nat.mul_lt_mul_of_pos_right ih haPos

private theorem le_of_pow_le {a b n : Nat} (hn : 1 ≤ n) (h : a ^ n ≤ b ^ n) : a ≤ b := by
  apply Classical.byContradiction
  intro hNot
  have hLt : b < a := by omega
  exact Nat.not_le_of_gt (pow_strict_mono_pos hLt hn) h

private theorem decision_cell_posterior_rat
    (c : CellDecisionMasses)
    (Q l u_m u_w pNum pDen F : Nat)
    (hQPos : 0 < Q)
    (_hlPos : 0 < l)
    (huLt : u_m + u_w < Q)
    (_hpDenPos : 0 < pDen)
    (hPrior : pDen * c.pi0 ≤ pNum * c.pi1)
    (hPfa : 2 ^ F * c.h0Accept ≤ c.h0Total)
    (hSignalL : l * c.h1Total ≤ Q * c.h1EventT)
    (hOmitU : Q * c.mOmitted ≤ u_m * c.h1EventT)
    (hLostU : Q * c.mListedLost ≤ u_w * c.h1EventT) :
    let u := u_m + u_w
    c.wrongJointScaled * (2 ^ F * pDen * (Q - u) * l) ≤
      c.correctJointScaled * (2 ^ F * pDen * u * l + pNum * Q * Q) := by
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
  have hScaledByQ :
      (c.wrongJointScaled * (2 ^ F * pDen * (Q - u) * l)) * Q ≤
        (c.correctJointScaled * (2 ^ F * pDen * u * l + pNum * Q * Q)) * Q := by
    unfold CellDecisionMasses.wrongJointScaled CellDecisionMasses.correctJointScaled
    have hSplitLhs :
        ((c.pi1 * (c.mOmitted + c.mListedLost) * c.h0Total + c.pi0 * c.h0Accept * c.h1Total) *
          (2 ^ F * pDen * (Q - u) * l)) * Q =
        (c.pi1 * c.h0Total * (2 ^ F * pDen * (Q - u) * l)) * (Q * (c.mOmitted + c.mListedLost)) +
        (Q * (Q - u)) * ((pDen * c.pi0) * (2 ^ F * c.h0Accept) * (l * c.h1Total)) := by
      rw [Nat.add_mul, Nat.add_mul]
      congr 1 <;> ac_rfl
    have hSplitRhs :
        ((c.pi1 * c.mCorrect * c.h0Total) * (2 ^ F * pDen * u * l + pNum * Q * Q)) * Q =
        (c.pi1 * c.h0Total * (2 ^ F * pDen * u * l)) * (Q * c.mCorrect) +
        (c.pi1 * c.h0Total * (pNum * Q * Q)) * (Q * c.mCorrect) := by
      rw [Nat.mul_add, Nat.add_mul]
      congr 1 <;> ac_rfl
    rw [hSplitLhs, hSplitRhs]
    apply Nat.add_le_add
    · calc
        (c.pi1 * c.h0Total * (2 ^ F * pDen * (Q - u) * l)) * (Q * (c.mOmitted + c.mListedLost))
            ≤ (c.pi1 * c.h0Total * (2 ^ F * pDen * (Q - u) * l)) * (u * E1) :=
              Nat.mul_le_mul_left _ hBadSum
        _ = (c.pi1 * c.h0Total * (2 ^ F * pDen * u * l)) * ((Q - u) * E1) := by ac_rfl
        _ ≤ (c.pi1 * c.h0Total * (2 ^ F * pDen * u * l)) * (Q * c.mCorrect) :=
              Nat.mul_le_mul_left _ hGoodLo
    · have hProd3 :
          (pDen * c.pi0) * (2 ^ F * c.h0Accept) * (l * c.h1Total) ≤
            (pNum * c.pi1) * c.h0Total * (Q * E1) :=
        Nat.mul_le_mul (Nat.mul_le_mul hPrior hPfa) hSignalL
      calc
        (Q * (Q - u)) * ((pDen * c.pi0) * (2 ^ F * c.h0Accept) * (l * c.h1Total))
            ≤ (Q * (Q - u)) * ((pNum * c.pi1) * c.h0Total * (Q * E1)) :=
              Nat.mul_le_mul_left _ hProd3
        _ = (c.pi1 * c.h0Total * (pNum * Q * Q)) * ((Q - u) * E1) := by ac_rfl
        _ ≤ (c.pi1 * c.h0Total * (pNum * Q * Q)) * (Q * c.mCorrect) :=
              Nat.mul_le_mul_left _ hGoodLo
  exact Nat.le_of_mul_le_mul_right hScaledByQ hQPos

private theorem cellForneyPassQ96_implies_pow_le
    {lLoQ48 uHiQ48 logH0H1Q16 F b : Nat}
    (hPass : cellForneyPassQ96 lLoQ48 uHiQ48 logH0H1Q16 F b = true) :
    let q48 := 2 ^ 48
    let num96 := (q48 - uHiQ48) * lLoQ48
    let den96 := uHiQ48 * lLoQ48 + cellNoiseTerm96 logH0H1Q16 F
    0 < den96 ∧ 2 ^ b * den96 ≤ num96 := by
  unfold cellForneyPassQ96 at hPass
  have hQ48Eq : (1 <<< 48 : Nat) = 2 ^ 48 := by rw [Nat.shiftLeft_eq, Nat.one_mul]
  dsimp only at hPass ⊢
  rw [hQ48Eq] at hPass
  split at hPass
  · cases hPass
  · split at hPass
    · cases hPass
    · rename_i _ hNotGuard2
      let num96 := (2 ^ 48 - uHiQ48) * lLoQ48
      let den96 := uHiQ48 * lLoQ48 + cellNoiseTerm96 logH0H1Q16 F
      have hDenPos : 0 < den96 := by
        apply Classical.byContradiction
        intro hNot
        have hDen0 : den96 = 0 := by omega
        apply hNotGuard2
        change ((num96 == 0 || den96 == 0) || decide (128 ≤ b)) = true
        rw [hDen0]
        cases (num96 == 0) <;> rfl
      have hShrGe : den96 ≤ num96 / (2 ^ b) := by
        have hOneB : (1 <<< b : Nat) = 2 ^ b := by rw [Nat.shiftLeft_eq, Nat.one_mul]
        rw [hOneB] at hPass
        exact of_decide_eq_true hPass
      have hPowBLe : 2 ^ b * den96 ≤ num96 := by
        calc
          2 ^ b * den96 ≤ 2 ^ b * (num96 / 2 ^ b) := Nat.mul_le_mul_left _ hShrGe
          _ ≤ num96 := Nat.mul_div_le num96 (2 ^ b)
      exact ⟨hDenPos, hPowBLe⟩

private theorem decision_cell_posterior_q96_aux
    (M P36 Q48 P60 : Nat)
    (hM : 2 ^ 16 = M) (hMVal : M = 65536) (hM1 : 1 ≤ M)
    (hP36 : 2 ^ 36 = P36)
    (hQ48Pos : 0 < Q48)
    (hP60 : 2 ^ 60 = P60) (hP60Pos : 0 < P60)
    (hNoisePow : Q48 * Q48 = P36 * P60)
    (c : CellDecisionMasses)
    (lLoQ48 u_m u_w uHiQ48 logH0H1Q16 F : Nat)
    (hlLoGe1 : 1 ≤ lLoQ48)
    (_hlLoLe : lLoQ48 ≤ Q48)
    (huLeHi : u_m + u_w ≤ uHiQ48)
    (huHiLt : uHiQ48 < Q48)
    (_hLogHi : logH0H1Q16 ≤ 32 * 65536)
    (_hF20 : 20 ≤ F)
    (_hF60 : F ≤ 60)
    (hPriorQ16 : c.pi0 ^ M ≤ 2 ^ logH0H1Q16 * c.pi1 ^ M)
    (hPfa : 2 ^ F * c.h0Accept ≤ c.h0Total)
    (hSignalL : lLoQ48 * c.h1Total ≤ Q48 * c.h1EventT)
    (hOmitU : Q48 * c.mOmitted ≤ u_m * c.h1EventT)
    (hLostU : Q48 * c.mListedLost ≤ u_w * c.h1EventT) :
    let hInt := logH0H1Q16 >>> 16
    let hFrac := logH0H1Q16 &&& 0xFFFF
    let fracQ60 := exp2FracCeilQ60 hFrac
    let num96 := (Q48 - uHiQ48) * lLoQ48
    let den96 := uHiQ48 * lLoQ48 + cellNoiseTerm96 logH0H1Q16 F
    P60 * c.pi0 ≤ (2 ^ hInt * fracQ60) * c.pi1 ∧
    c.wrongJointScaled * num96 ≤ c.correctJointScaled * den96 := by
  dsimp only
  have hhIntDiv : (logH0H1Q16 >>> 16) = logH0H1Q16 / 65536 := Nat.shiftRight_eq_div_pow logH0H1Q16 16
  have hhFracMod : (logH0H1Q16 &&& 0xFFFF) = logH0H1Q16 % 65536 := Nat.and_two_pow_sub_one_eq_mod logH0H1Q16 16
  have hhFracLt : (logH0H1Q16 &&& 0xFFFF) < 65536 := by
    rw [hhFracMod]; exact Nat.mod_lt _ (by decide)
  have hLogDecomp : M * (logH0H1Q16 >>> 16) + (logH0H1Q16 &&& 0xFFFF) = logH0H1Q16 := by
    rw [hMVal, hhIntDiv, hhFracMod]; exact Nat.div_add_mod logH0H1Q16 65536
  have hFracEnc : 2 ^ (logH0H1Q16 &&& 0xFFFF) * P60 ^ M ≤ (exp2FracCeilQ60 (logH0H1Q16 &&& 0xFFFF)) ^ M :=
    exp2FracCeilQ60_pow_ge M P60 hM hP60 hP60Pos (logH0H1Q16 &&& 0xFFFF) hhFracLt
  have hNoiseDef :
      cellNoiseTerm96 logH0H1Q16 F =
        (if F ≤ 36 + (logH0H1Q16 >>> 16) then
           exp2FracCeilQ60 (logH0H1Q16 &&& 0xFFFF) <<< ((36 + (logH0H1Q16 >>> 16)) - F)
         else
           (exp2FracCeilQ60 (logH0H1Q16 &&& 0xFFFF) + (1 <<< (F - (36 + (logH0H1Q16 >>> 16)))) - 1) /
             (1 <<< (F - (36 + (logH0H1Q16 >>> 16))))) := rfl
  generalize exp2FracCeilQ60 (logH0H1Q16 &&& 0xFFFF) = fq at hFracEnc hNoiseDef ⊢
  generalize cellNoiseTerm96 logH0H1Q16 F = nt at hNoiseDef ⊢
  generalize (logH0H1Q16 >>> 16) = hInt at hLogDecomp hNoiseDef ⊢
  generalize (logH0H1Q16 &&& 0xFFFF) = hFrac at hLogDecomp hFracEnc
  have hPrior60 : P60 * c.pi0 ≤ (2 ^ hInt * fq) * c.pi1 := by
    have hIntPow : (2 ^ hInt) ^ M = 2 ^ (M * hInt) := by
      rw [← Nat.pow_mul, Nat.mul_comm]
    have hFullEnc : 2 ^ logH0H1Q16 * P60 ^ M ≤ (2 ^ hInt * fq) ^ M := by
      rw [Nat.mul_pow, hIntPow, ← hLogDecomp, Nat.pow_add, Nat.mul_assoc]
      exact Nat.mul_le_mul_left (2 ^ (M * hInt)) hFracEnc
    have hPiPow : (P60 * c.pi0) ^ M ≤ ((2 ^ hInt * fq) * c.pi1) ^ M := by
      calc
        (P60 * c.pi0) ^ M
            = P60 ^ M * c.pi0 ^ M := Nat.mul_pow _ _ _
        _ ≤ P60 ^ M * (2 ^ logH0H1Q16 * c.pi1 ^ M) :=
              Nat.mul_le_mul_left _ hPriorQ16
        _ = (2 ^ logH0H1Q16 * P60 ^ M) * c.pi1 ^ M := by ac_rfl
        _ ≤ (2 ^ hInt * fq) ^ M * c.pi1 ^ M :=
              Nat.mul_le_mul_right _ hFullEnc
        _ = ((2 ^ hInt * fq) * c.pi1) ^ M := (Nat.mul_pow _ _ _).symm
    exact le_of_pow_le hM1 hPiPow
  let uExtra := uHiQ48 - (u_m + u_w)
  have huSum : u_m + (u_w + uExtra) = uHiQ48 := by omega
  have hLostHi : Q48 * c.mListedLost ≤ (u_w + uExtra) * c.h1EventT :=
    Nat.le_trans hLostU (Nat.mul_le_mul_right _ (Nat.le_add_right u_w uExtra))
  have hRatInst := decision_cell_posterior_rat c Q48 lLoQ48 u_m (u_w + uExtra)
    (2 ^ hInt * fq) P60 F
    hQ48Pos (by omega) (by omega) hP60Pos
    hPrior60 hPfa hSignalL hOmitU hLostHi
  dsimp only at hRatInst
  rw [huSum] at hRatInst
  have hNoiseEnc :
      (2 ^ hInt * fq) * Q48 * Q48 ≤ 2 ^ F * P60 * nt := by
    have h36PowEq : P36 * 2 ^ hInt = 2 ^ (36 + hInt) := by
      rw [← hP36, ← Nat.pow_add]
    have hLhsP60 : (2 ^ hInt * fq) * Q48 * Q48 = (P36 * 2 ^ hInt) * P60 * fq := by
      calc
        (2 ^ hInt * fq) * Q48 * Q48
            = 2 ^ hInt * (Q48 * Q48) * fq := by ac_rfl
        _ = 2 ^ hInt * (P36 * P60) * fq := by rw [hNoisePow]
        _ = (P36 * 2 ^ hInt) * P60 * fq := by ac_rfl
    rw [hLhsP60, hNoiseDef]
    generalize 36 + hInt = s36 at h36PowEq ⊢
    rw [h36PowEq]
    by_cases hFLe : F ≤ s36
    · simp only [hFLe, ↓reduceIte, Nat.shiftLeft_eq]
      have hExpEq : 2 ^ F * 2 ^ (s36 - F) = 2 ^ s36 := by
        rw [← Nat.pow_add]; congr 1; omega
      have hEqAll :
          2 ^ F * P60 * (fq * 2 ^ (s36 - F)) =
            2 ^ s36 * P60 * fq := by
        calc
          2 ^ F * P60 * (fq * 2 ^ (s36 - F))
              = (2 ^ F * 2 ^ (s36 - F)) * P60 * fq := by ac_rfl
          _ = 2 ^ s36 * P60 * fq := by rw [hExpEq]
      rw [hEqAll]
      exact Nat.le_refl _
    · simp only [hFLe, ↓reduceIte]
      let rsh := F - s36
      have hOneRsh : (1 <<< rsh : Nat) = 2 ^ rsh := by
        rw [Nat.shiftLeft_eq, Nat.one_mul]
      rw [hOneRsh]
      have hCeilRsh : fq ≤ ((fq + 2 ^ rsh - 1) / (2 ^ rsh)) * (2 ^ rsh) := by
        have hPosR : 0 < 2 ^ rsh := Nat.two_pow_pos rsh
        generalize 2 ^ rsh = DR at hPosR ⊢
        have hSubEq : fq + DR - 1 = fq + (DR - 1) := by omega
        rw [hSubEq]
        exact ceil_div_mul_ge fq DR hPosR
      generalize (fq + 2 ^ rsh - 1) / (2 ^ rsh) = qCeil at hCeilRsh ⊢
      have hExpR : 2 ^ s36 * 2 ^ rsh = 2 ^ F := by
        dsimp only [rsh]
        rw [← Nat.pow_add]; congr 1; omega
      generalize 2 ^ rsh = DR at hCeilRsh hExpR ⊢
      generalize 2 ^ s36 = PS at hExpR ⊢
      calc
        PS * P60 * fq
            ≤ PS * P60 * (qCeil * DR) :=
              Nat.mul_le_mul_left _ hCeilRsh
        _ = (PS * DR) * P60 * qCeil := by ac_rfl
        _ = 2 ^ F * P60 * qCeil := by rw [hExpR]
  let num96 := (Q48 - uHiQ48) * lLoQ48
  let den96 := uHiQ48 * lLoQ48 + nt
  have hNum96 : c.wrongJointScaled * num96 ≤ c.correctJointScaled * den96 := by
    have hFactorPos : 0 < 2 ^ F * P60 := Nat.mul_pos (Nat.two_pow_pos F) hP60Pos
    have hSc :
        (c.wrongJointScaled * num96) * (2 ^ F * P60) ≤
          (c.correctJointScaled * den96) * (2 ^ F * P60) := by
      have hLhsEq :
          (c.wrongJointScaled * num96) * (2 ^ F * P60) =
            c.wrongJointScaled * (2 ^ F * P60 * (Q48 - uHiQ48) * lLoQ48) := by
        dsimp only [num96]; ac_rfl
      have hRhsLe :
          c.correctJointScaled * (2 ^ F * P60 * uHiQ48 * lLoQ48 + (2 ^ hInt * fq) * Q48 * Q48) ≤
            (c.correctJointScaled * den96) * (2 ^ F * P60) := by
        have hDenExpand :
            (c.correctJointScaled * den96) * (2 ^ F * P60) =
              c.correctJointScaled * (2 ^ F * P60 * uHiQ48 * lLoQ48 + 2 ^ F * P60 * nt) := by
          dsimp only [den96]
          rw [Nat.mul_assoc, Nat.add_mul]
          congr 1
          congr 1 <;> ac_rfl
        rw [hDenExpand]
        exact Nat.mul_le_mul_left _ (Nat.add_le_add_left hNoiseEnc _)
      rw [hLhsEq]
      exact Nat.le_trans hRatInst hRhsLe
    exact Nat.le_of_mul_le_mul_right hSc hFactorPos
  exact ⟨hPrior60, hNum96⟩

/-- Theorem 41 (`decision_cell_posterior`):
    1. **Rational Prior-Odds `Q_cell` Lower Bound:** Under certified signal floor `P(T | H_1) >= l / Q`,
       omission/list-loss ceilings `P(omitted | H_1, T) <= u_m / Q` and
       `P(listed_lost | H_1, T) <= u_w / Q` (`u = u_m + u_w < Q`), null false-alarm bound
       `P_0(T) <= 2^(-F)`, and arbitrary rational prior odds `pDen * pi_0 <= pNum * pi_1`,
       `wrongJointScaled * (2^F * pDen * (Q - u) * l) <= correctJointScaled * (2^F * pDen * u * l + pNum * Q^2)`.
    2. **Exact 1-ULP Q60 Table & C++ Fractional Q16 `log_h0_h1_q16 in [0, 32 * 65536]` Coverage (`B2-23`):**
       Every `kPow2NegKCeilQ60` entry is the exact 1-ULP upward Q60 ceiling of `2^(2^-(bit+1))`, and
       for any permitted fractional Q16 prior `logH0H1Q16 <= 32 * 65536` (`pi_0^65536 <= 2^logH0H1Q16 * pi_1^65536`),
       C++'s `exp2FracCeilQ60`, Q96 `cellNoiseTerm96`, and `cellForneyPassQ96` conservatively bound the
       posterior odds ratio and enforce `2^b * wrongJointScaled <= correctJointScaled`. -/
theorem decision_cell_posterior :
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
        2 ^ b * c.wrongJointScaled ≤ c.correctJointScaled)) := by
  refine ⟨decision_cell_posterior_rat, kPow2NegKCeilQ60_exact_enclosure, ?_⟩
  intro c lLoQ48 u_m u_w uHiQ48 logH0H1Q16 F b
    hl1 hl2 hu1 hu2 hLog hF1 hF2 hPrior hPfa hSig hOm hLo
  dsimp only
  have hPow96Eq : (2 ^ 48 : Nat) * (2 ^ 48) = (2 ^ 36) * (2 ^ 60) :=
    (Nat.pow_add 2 48 48).symm.trans (Nat.pow_add 2 36 60)
  rcases decision_cell_posterior_q96_aux 65536 (2 ^ 36) (2 ^ 48) (2 ^ 60)
    (by decide) rfl (by decide) rfl (Nat.two_pow_pos 48) rfl (Nat.two_pow_pos 60)
    hPow96Eq
    c lLoQ48 u_m u_w uHiQ48 logH0H1Q16 F
    hl1 hl2 hu1 hu2 hLog hF1 hF2 hPrior hPfa hSig hOm hLo with ⟨hP60, hNumDen⟩
  refine ⟨hP60, hNumDen, ?_⟩
  intro hPass
  have hForney := cellForneyPassQ96_implies_pow_le hPass
  rcases hForney with ⟨hDenPos, hPowBLe⟩
  generalize cellNoiseTerm96 logH0H1Q16 F = nt at hNumDen hDenPos hPowBLe
  generalize (2 ^ 48 : Nat) = Q48 at hNumDen hDenPos hPowBLe
  let num96 := (Q48 - uHiQ48) * lLoQ48
  let den96 := uHiQ48 * lLoQ48 + nt
  have hMulDen : (2 ^ b * c.wrongJointScaled) * den96 ≤ c.correctJointScaled * den96 := by
    calc
      (2 ^ b * c.wrongJointScaled) * den96
          = c.wrongJointScaled * (2 ^ b * den96) := by ac_rfl
      _ ≤ c.wrongJointScaled * num96 := Nat.mul_le_mul_left _ hPowBLe
      _ ≤ c.correctJointScaled * den96 := hNumDen
  exact Nat.le_of_mul_le_mul_right hMulDen hDenPos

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


/-! ### Constructive `Q16RatScale` Witness (`canonicalQ16RatScale`) & Kernel Proof -/

/-- Pinned 16-factor RNE Q60 dyadic roots `round(2^60 * 2^(2^b / 65536))` (`b = 0..15`). -/
def kQ16DyadicRootQ60 : Nat → Nat
  | 0  => 1152933698645489088
  | 1  => 1152945892813103188
  | 2  => 1152970281535252809
  | 3  => 1153019060527275927
  | 4  => 1153116624702523244
  | 5  => 1153311777820267002
  | 6  => 1153702183144312518
  | 7  => 1154483390303177194
  | 8  => 1156047391917129431
  | 9  => 1159181754367685997
  | 10 => 1165475996665667822
  | 11 => 1178167198179750971
  | 12 => 1203965700457697122
  | 13 => 1257269815929830109
  | 14 => 1371062456318104877
  | 15 => 1630477228166597777
  | _  => 1 <<< 60

def q16DyadicFactor (b : Nat) (bit : Bool) : Nat :=
  if bit then kQ16DyadicRootQ60 b else (1 <<< 60)

def q16DyadicMantissaAux : Nat → Nat → Nat → Nat
  | 0, _, _ => 1
  | n + 1, b, v =>
      q16DyadicFactor b (v % 2 == 1) * q16DyadicMantissaAux n (b + 1) (v / 2)

/-- 16-factor Q60 dyadic mantissa `M(r) ∈ [2^960, 2^961)` for `r ∈ {0, ..., 65535}`. -/
def q16DyadicMantissa (r : Nat) : Nat :=
  q16DyadicMantissaAux 16 0 r

/-- Exact Q960 denominator `(2^60)^16` written with exponents `≤ 256`. -/
def kQ16BaseDen : Nat := (1 <<< 60) ^ 16

private theorem kQ16BaseDen_pos : 0 < kQ16BaseDen := Nat.pow_pos (by decide)

private theorem kQ16DyadicRootQ60_pos (b : Nat) : 0 < kQ16DyadicRootQ60 b := by
  match b with
  | 0 => decide | 1 => decide | 2 => decide | 3 => decide
  | 4 => decide | 5 => decide | 6 => decide | 7 => decide
  | 8 => decide | 9 => decide | 10 => decide | 11 => decide
  | 12 => decide | 13 => decide | 14 => decide | 15 => decide
  | _ + 16 => simp [kQ16DyadicRootQ60]

private theorem q16DyadicFactor_pos (b : Nat) (bit : Bool) : 0 < q16DyadicFactor b bit := by
  unfold q16DyadicFactor
  cases bit
  · simp only [Bool.false_eq_true, ↓reduceIte]; decide
  · simp only [↓reduceIte]; exact kQ16DyadicRootQ60_pos b

private theorem q16DyadicMantissaAux_pos (n b v : Nat) : 0 < q16DyadicMantissaAux n b v := by
  induction n generalizing b v with
  | zero => exact Nat.zero_lt_one
  | succ k ih =>
    unfold q16DyadicMantissaAux
    exact Nat.mul_pos (q16DyadicFactor_pos b (v % 2 == 1)) (ih (b + 1) (v / 2))

private theorem q16DyadicMantissa_pos (r : Nat) : 0 < q16DyadicMantissa r :=
  q16DyadicMantissaAux_pos 16 0 r

def canonicalQ16RatNum (q : Int) : Nat :=
  let k := q / 65536
  let r := (q % 65536).toNat
  if 0 ≤ k then q16DyadicMantissa r * 2 ^ k.toNat
  else q16DyadicMantissa r

def canonicalQ16RatDen (q : Int) : Nat :=
  let k := q / 65536
  if 0 ≤ k then kQ16BaseDen
  else kQ16BaseDen * 2 ^ (-k).toNat

/-- Constructive zero-Mathlib rational Q16 base-2 scale witness (`Rank 3`). -/
def canonicalQ16RatScale : Q16RatScale where
  num := canonicalQ16RatNum
  den := canonicalQ16RatDen
  num_pos := by
    intro q
    unfold canonicalQ16RatNum
    dsimp only
    split
    · exact Nat.mul_pos (q16DyadicMantissa_pos _) (Nat.pow_pos (by decide))
    · exact q16DyadicMantissa_pos _
  den_pos := by
    intro q
    unfold canonicalQ16RatDen
    dsimp only
    split
    · exact kQ16BaseDen_pos
    · exact Nat.mul_pos kQ16BaseDen_pos (Nat.pow_pos (by decide))

private theorem q16DyadicMantissa_zero : q16DyadicMantissa 0 = kQ16BaseDen := by
  have hAux : ∀ n b, q16DyadicMantissaAux n b 0 = (1 <<< 60) ^ n := by
    intro n
    induction n with
    | zero => intro _; rfl
    | succ k ih =>
      intro b
      unfold q16DyadicMantissaAux q16DyadicFactor
      have h0 : (0 % 2 == 1) = false := rfl
      have hd : 0 / 2 = 0 := rfl
      rw [h0, hd]
      simp only [Bool.false_eq_true, ↓reduceIte]
      rw [ih (b + 1), Nat.pow_succ (1 <<< 60) k, Nat.mul_comm]
  exact hAux 16 0

private def dyadicOnesProd : Nat → Nat → Nat
  | _, 0 => 1
  | b, m + 1 => kQ16DyadicRootQ60 b * dyadicOnesProd (b + 1) m

private theorem q16DyadicMantissa_65535 : q16DyadicMantissa 65535 = dyadicOnesProd 0 16 := rfl

private def checkDyadicCarryM (m : Nat) : Bool :=
  decide (((1 <<< 32) + 1) * (dyadicOnesProd 0 m * (1 <<< 60)) ≤
          (1 <<< 32) * (((1 <<< 60) ^ m) * kQ16DyadicRootQ60 m))

private def checkAllDyadicCarries : Bool :=
  (List.range 16).all checkDyadicCarryM &&
  decide (((1 <<< 32) + 1) * dyadicOnesProd 0 16 ≤ (1 <<< 32) * (2 * kQ16BaseDen))

private theorem cert_dyadicCarries : checkAllDyadicCarries = true :=
  @Eq.refl Bool true

private theorem dyadicCarry_step_m (m : Nat) (hm : m < 16) :
    (2 ^ 32 + 1) * (dyadicOnesProd 0 m * 2 ^ 60) ≤
      2 ^ 32 * ((2 ^ 60) ^ m * kQ16DyadicRootQ60 m) := by
  have hc := cert_dyadicCarries
  unfold checkAllDyadicCarries at hc
  rcases Bool.and_eq_true_iff.mp hc with ⟨hAll, _⟩
  rw [List.all_eq_true] at hAll
  have hmMem : m ∈ List.range 16 := List.mem_range.mpr hm
  have hM := hAll m hmMem
  unfold checkDyadicCarryM at hM
  have hDec := of_decide_eq_true hM
  have h32 : (1 <<< 32 : Nat) = 2 ^ 32 := one_shiftLeft_eq_pow2 32
  have h60 : (1 <<< 60 : Nat) = 2 ^ 60 := one_shiftLeft_eq_pow2 60
  simpa only [h32, h60] using hDec

private theorem dyadicCarry_wrap16 :
    (2 ^ 32 + 1) * q16DyadicMantissa 65535 ≤ 2 ^ 32 * (2 * q16DyadicMantissa 0) := by
  have hc := cert_dyadicCarries
  unfold checkAllDyadicCarries at hc
  rcases Bool.and_eq_true_iff.mp hc with ⟨_, hWrap⟩
  have hDec := of_decide_eq_true hWrap
  have h32 : (1 <<< 32 : Nat) = 2 ^ 32 := one_shiftLeft_eq_pow2 32
  rw [h32] at hDec
  rw [q16DyadicMantissa_65535, q16DyadicMantissa_zero]
  exact hDec

private theorem kQ16BaseDen_eq_pow60_16 : kQ16BaseDen = (2 ^ 60) ^ 16 := by
  unfold kQ16BaseDen
  rw [one_shiftLeft_eq_pow2 60]

attribute [irreducible] kQ16BaseDen

private theorem q16DyadicMantissaAux_carry_decomp (n b v : Nat) (hLt : v + 1 < 2 ^ n) :
    ∃ (m tail : Nat),
      m < n ∧
      0 < tail ∧
      q16DyadicMantissaAux n b v = dyadicOnesProd b m * (2 ^ 60) * tail ∧
      q16DyadicMantissaAux n b (v + 1) = ((2 ^ 60) ^ m) * kQ16DyadicRootQ60 (b + m) * tail := by
  induction n generalizing b v with
  | zero =>
    have : 2 ^ 0 = 1 := rfl
    omega
  | succ k ih =>
    have hPow : 2 ^ (k + 1) = 2 ^ k * 2 := Nat.pow_succ 2 k
    have h60 : (1 <<< 60 : Nat) = 2 ^ 60 := one_shiftLeft_eq_pow2 60
    by_cases hEven : v % 2 = 0
    · have hB0 : (v % 2 == 1) = false := by
        rw [hEven]; rfl
      have hMod1 : (v + 1) % 2 = 1 := by omega
      have hB1 : ((v + 1) % 2 == 1) = true := by
        rw [hMod1]; rfl
      have hDivEq : (v + 1) / 2 = v / 2 := by omega
      let tail := q16DyadicMantissaAux k (b + 1) (v / 2)
      refine ⟨0, tail, Nat.zero_lt_succ k, q16DyadicMantissaAux_pos k (b + 1) (v / 2), ?_, ?_⟩
      · change q16DyadicFactor b (v % 2 == 1) * tail = 1 * 2 ^ 60 * tail
        unfold q16DyadicFactor
        rw [hB0, h60]
        simp only [Bool.false_eq_true, ↓reduceIte, Nat.one_mul]
      · change q16DyadicFactor b ((v + 1) % 2 == 1) * q16DyadicMantissaAux k (b + 1) ((v + 1) / 2) =
               ((2 ^ 60) ^ 0) * kQ16DyadicRootQ60 (b + 0) * tail
        unfold q16DyadicFactor
        rw [hB1, hDivEq]
        simp only [↓reduceIte, Nat.add_zero, Nat.pow_zero, Nat.one_mul]
        rfl
    · have hOdd : v % 2 = 1 := by omega
      have hB0 : (v % 2 == 1) = true := by
        rw [hOdd]; rfl
      have hMod1 : (v + 1) % 2 = 0 := by omega
      have hB1 : ((v + 1) % 2 == 1) = false := by
        rw [hMod1]; rfl
      have hDiv1 : (v + 1) / 2 = v / 2 + 1 := by omega
      have hSubLt : v / 2 + 1 < 2 ^ k := by omega
      rcases ih (b + 1) (v / 2) hSubLt with ⟨m1, tail, hm1Lt, hTailPos, hEq0, hEq1⟩
      refine ⟨m1 + 1, tail, Nat.succ_lt_succ hm1Lt, hTailPos, ?_, ?_⟩
      · unfold q16DyadicMantissaAux q16DyadicFactor dyadicOnesProd
        rw [hB0]
        simp only [↓reduceIte]
        rw [hEq0]
        ac_rfl
      · unfold q16DyadicMantissaAux q16DyadicFactor
        rw [hB1, hDiv1, h60]
        simp only [Bool.false_eq_true, ↓reduceIte]
        rw [hEq1, Nat.pow_succ (2 ^ 60) m1]
        have hIdx : b + 1 + m1 = b + (m1 + 1) := by omega
        rw [hIdx]
        ac_rfl

private theorem q16DyadicMantissa_step_lt (r : Nat) (hr : r < 65535) :
    (2 ^ 32 + 1) * q16DyadicMantissa r ≤ 2 ^ 32 * q16DyadicMantissa (r + 1) := by
  have hLt : r + 1 < 2 ^ 16 := by
    have : (2 : Nat) ^ 16 = 65536 := rfl
    omega
  rcases q16DyadicMantissaAux_carry_decomp 16 0 r hLt with ⟨m, tail, hmLt, _, hEq0, hEq1⟩
  unfold q16DyadicMantissa
  rw [hEq0, hEq1, Nat.zero_add]
  have hBase := dyadicCarry_step_m m hmLt
  calc
    (2 ^ 32 + 1) * (dyadicOnesProd 0 m * 2 ^ 60 * tail)
        = ((2 ^ 32 + 1) * (dyadicOnesProd 0 m * 2 ^ 60)) * tail := by ac_rfl
    _ ≤ (2 ^ 32 * ((2 ^ 60) ^ m * kQ16DyadicRootQ60 m)) * tail := Nat.mul_le_mul_right tail hBase
    _ = 2 ^ 32 * ((2 ^ 60) ^ m * kQ16DyadicRootQ60 m * tail) := by ac_rfl

private theorem q16DyadicMantissa_def (r : Nat) :
    q16DyadicMantissa r = q16DyadicMantissaAux 16 0 r := rfl

private theorem canonical_num_zero_eq_den_zero :
    canonicalQ16RatScale.num 0 = canonicalQ16RatScale.den 0 := by
  change canonicalQ16RatNum 0 = canonicalQ16RatDen 0
  unfold canonicalQ16RatNum canonicalQ16RatDen
  have hDiv0 : (0 : Int) / 65536 = 0 := rfl
  have hMod0 : ((0 : Int) % 65536).toNat = 0 := rfl
  have hGe0 : (0 : Int) ≤ 0 := Int.le_refl 0
  rw [hDiv0, hMod0]
  simp only [hGe0, ↓reduceIte, Int.toNat_zero, Nat.pow_zero, Nat.mul_one]
  exact q16DyadicMantissa_zero

attribute [irreducible] q16DyadicMantissa

private theorem canonical_base_shift (q : Int) (K0 : Nat) (hK0 : 0 ≤ q / 65536 + Int.ofNat K0) :
    let r := (q % 65536).toNat
    let e := (q / 65536 + Int.ofNat K0).toNat
    65536 * e + r = (q + Int.ofNat K0 * 65536).toNat ∧
    canonicalQ16RatScale.num q * (kQ16BaseDen * 2 ^ K0) =
      q16DyadicMantissa r * 2 ^ e * canonicalQ16RatScale.den q := by
  dsimp only
  have hArith :
      65536 * (q / 65536 + Int.ofNat K0).toNat + (q % 65536).toNat =
        (q + Int.ofNat K0 * 65536).toNat := by
    simp only [Int.ofNat_eq_natCast] at hK0 ⊢
    omega
  refine ⟨hArith, ?_⟩
  change canonicalQ16RatNum q * (kQ16BaseDen * 2 ^ K0) =
         q16DyadicMantissa (q % 65536).toNat * 2 ^ (q / 65536 + Int.ofNat K0).toNat * canonicalQ16RatDen q
  unfold canonicalQ16RatNum canonicalQ16RatDen
  dsimp only
  by_cases hk : 0 ≤ q / 65536
  · simp only [hk, ↓reduceIte]
    have hExp : (q / 65536).toNat + K0 = (q / 65536 + Int.ofNat K0).toNat := by
      simp only [Int.ofNat_eq_natCast] at hK0 ⊢
      omega
    calc
      q16DyadicMantissa (q % 65536).toNat * 2 ^ (q / 65536).toNat * (kQ16BaseDen * 2 ^ K0)
          = q16DyadicMantissa (q % 65536).toNat * (2 ^ (q / 65536).toNat * 2 ^ K0) * kQ16BaseDen := by ac_rfl
      _ = q16DyadicMantissa (q % 65536).toNat * 2 ^ ((q / 65536).toNat + K0) * kQ16BaseDen := by
            rw [← Nat.pow_add]
      _ = q16DyadicMantissa (q % 65536).toNat * 2 ^ (q / 65536 + Int.ofNat K0).toNat * kQ16BaseDen := by
            rw [hExp]
  · simp only [hk, ↓reduceIte]
    have hExp : K0 = (q / 65536 + Int.ofNat K0).toNat + (-(q / 65536)).toNat := by
      simp only [Int.ofNat_eq_natCast] at hK0 ⊢
      omega
    calc
      q16DyadicMantissa (q % 65536).toNat * (kQ16BaseDen * 2 ^ K0)
          = q16DyadicMantissa (q % 65536).toNat *
              (kQ16BaseDen * 2 ^ ((q / 65536 + Int.ofNat K0).toNat + (-(q / 65536)).toNat)) := by
              conv => lhs; rhs; rhs; rw [hExp]
      _ = q16DyadicMantissa (q % 65536).toNat *
            (kQ16BaseDen * (2 ^ (q / 65536 + Int.ofNat K0).toNat * 2 ^ (-(q / 65536)).toNat)) := by
            rw [Nat.pow_add]
      _ = q16DyadicMantissa (q % 65536).toNat * 2 ^ (q / 65536 + Int.ofNat K0).toNat *
            (kQ16BaseDen * 2 ^ (-(q / 65536)).toNat) := by ac_rfl

private theorem canonical_cross_proportional (q1 q2 : Int) :
    let K0 := (-(q1 / 65536)).toNat + (-(q2 / 65536)).toNat
    let r1 := (q1 % 65536).toNat
    let e1 := (q1 / 65536 + Int.ofNat K0).toNat
    let r2 := (q2 % 65536).toNat
    let e2 := (q2 / 65536 + Int.ofNat K0).toNat
    (65536 * e1 + r1 = (q1 + Int.ofNat K0 * 65536).toNat) ∧
    (65536 * e2 + r2 = (q2 + Int.ofNat K0 * 65536).toNat) ∧
    ((canonicalQ16RatScale.num q1 * canonicalQ16RatScale.den q2) * (kQ16BaseDen * 2 ^ K0) =
      (q16DyadicMantissa r1 * 2 ^ e1) * (canonicalQ16RatScale.den q1 * canonicalQ16RatScale.den q2)) ∧
    ((canonicalQ16RatScale.num q2 * canonicalQ16RatScale.den q1) * (kQ16BaseDen * 2 ^ K0) =
      (q16DyadicMantissa r2 * 2 ^ e2) * (canonicalQ16RatScale.den q1 * canonicalQ16RatScale.den q2)) := by
  dsimp only
  let K0 := (-(q1 / 65536)).toNat + (-(q2 / 65536)).toNat
  have hK1 : 0 ≤ q1 / 65536 + Int.ofNat K0 := by
    dsimp only [K0]; simp only [Int.ofNat_eq_natCast]; omega
  have hK2 : 0 ≤ q2 / 65536 + Int.ofNat K0 := by
    dsimp only [K0]; simp only [Int.ofNat_eq_natCast]; omega
  rcases canonical_base_shift q1 K0 hK1 with ⟨hA1, hB1⟩
  rcases canonical_base_shift q2 K0 hK2 with ⟨hA2, hB2⟩
  refine ⟨hA1, hA2, ?_, ?_⟩
  · calc
      (canonicalQ16RatScale.num q1 * canonicalQ16RatScale.den q2) * (kQ16BaseDen * 2 ^ K0)
          = (canonicalQ16RatScale.num q1 * (kQ16BaseDen * 2 ^ K0)) * canonicalQ16RatScale.den q2 := by ac_rfl
      _ = (q16DyadicMantissa (q1 % 65536).toNat * 2 ^ (q1 / 65536 + Int.ofNat K0).toNat *
            canonicalQ16RatScale.den q1) * canonicalQ16RatScale.den q2 := by rw [hB1]
      _ = (q16DyadicMantissa (q1 % 65536).toNat * 2 ^ (q1 / 65536 + Int.ofNat K0).toNat) *
            (canonicalQ16RatScale.den q1 * canonicalQ16RatScale.den q2) := by ac_rfl
  · calc
      (canonicalQ16RatScale.num q2 * canonicalQ16RatScale.den q1) * (kQ16BaseDen * 2 ^ K0)
          = (canonicalQ16RatScale.num q2 * (kQ16BaseDen * 2 ^ K0)) * canonicalQ16RatScale.den q1 := by ac_rfl
      _ = (q16DyadicMantissa (q2 % 65536).toNat * 2 ^ (q2 / 65536 + Int.ofNat K0).toNat *
            canonicalQ16RatScale.den q2) * canonicalQ16RatScale.den q1 := by rw [hB2]
      _ = (q16DyadicMantissa (q2 % 65536).toNat * 2 ^ (q2 / 65536 + Int.ofNat K0).toNat) *
            (canonicalQ16RatScale.den q1 * canonicalQ16RatScale.den q2) := by ac_rfl

private def kMul32 : Nat := 1 <<< 32
private theorem kMul32_pos : 0 < kMul32 := by decide
private theorem kMul32_eq : kMul32 = 2 ^ 32 := one_shiftLeft_eq_pow2 32
attribute [irreducible] kMul32

private theorem canonical_step_growth (q : Int) :
    (kMul32 + 1) * (canonicalQ16RatScale.num q * canonicalQ16RatScale.den (q + 1)) ≤
      kMul32 * (canonicalQ16RatScale.num (q + 1) * canonicalQ16RatScale.den q) := by
  have hProp := canonical_cross_proportional q (q + 1)
  dsimp only at hProp
  rcases hProp with ⟨_, _, hEq1, hEq2⟩
  let K0 := (-(q / 65536)).toNat + (-((q + 1) / 65536)).toNat
  let r1 := (q % 65536).toNat
  let e1 := (q / 65536 + Int.ofNat K0).toNat
  let r2 := ((q + 1) % 65536).toNat
  let e2 := ((q + 1) / 65536 + Int.ofNat K0).toNat
  let D := canonicalQ16RatScale.den q * canonicalQ16RatScale.den (q + 1)
  let B := kQ16BaseDen * 2 ^ K0
  have hBPos : 0 < B := Nat.mul_pos kQ16BaseDen_pos (Nat.pow_pos (by decide))
  have hCore : (kMul32 + 1) * (q16DyadicMantissa r1 * 2 ^ e1) ≤
      kMul32 * (q16DyadicMantissa r2 * 2 ^ e2) := by
    by_cases hRem : q % 65536 < 65535
    · have heEq : e2 = e1 := by
        dsimp only [e1, e2, K0]; simp only [Int.ofNat_eq_natCast]; omega
      have hrEq : r2 = r1 + 1 := by dsimp only [r1, r2]; omega
      have hrLt : r1 < 65535 := by dsimp only [r1]; omega
      rw [heEq, hrEq]
      have hStep := q16DyadicMantissa_step_lt r1 hrLt
      rw [← kMul32_eq] at hStep
      calc
        (kMul32 + 1) * (q16DyadicMantissa r1 * 2 ^ e1)
            = ((kMul32 + 1) * q16DyadicMantissa r1) * 2 ^ e1 := by ac_rfl
        _ ≤ (kMul32 * q16DyadicMantissa (r1 + 1)) * 2 ^ e1 := Nat.mul_le_mul_right _ hStep
        _ = kMul32 * (q16DyadicMantissa (r1 + 1) * 2 ^ e1) := by ac_rfl
    · have hr1 : r1 = 65535 := by dsimp only [r1]; omega
      have hr2 : r2 = 0 := by dsimp only [r2]; omega
      have he2 : e2 = e1 + 1 := by
        dsimp only [e1, e2, K0]; simp only [Int.ofNat_eq_natCast]; omega
      rw [hr1, hr2, he2, Nat.pow_succ 2 e1]
      have hWrap := dyadicCarry_wrap16
      rw [← kMul32_eq] at hWrap
      calc
        (kMul32 + 1) * (q16DyadicMantissa 65535 * 2 ^ e1)
            = ((kMul32 + 1) * q16DyadicMantissa 65535) * 2 ^ e1 := by ac_rfl
        _ ≤ (kMul32 * (2 * q16DyadicMantissa 0)) * 2 ^ e1 := Nat.mul_le_mul_right _ hWrap
        _ = kMul32 * (q16DyadicMantissa 0 * (2 ^ e1 * 2)) := by ac_rfl
  let L := canonicalQ16RatScale.num q * canonicalQ16RatScale.den (q + 1)
  let R := canonicalQ16RatScale.num (q + 1) * canonicalQ16RatScale.den q
  let M1 := q16DyadicMantissa r1 * 2 ^ e1
  let M2 := q16DyadicMantissa r2 * 2 ^ e2
  have hEq1' : L * B = M1 * D := hEq1
  have hEq2' : R * B = M2 * D := hEq2
  have hCore' : (kMul32 + 1) * M1 ≤ kMul32 * M2 := hCore
  have hScaled : ((kMul32 + 1) * L) * B ≤ (kMul32 * R) * B := by
    calc
      ((kMul32 + 1) * L) * B = (kMul32 + 1) * (L * B) := by ac_rfl
      _ = ((kMul32 + 1) * M1) * D := by rw [hEq1']; ac_rfl
      _ ≤ (kMul32 * M2) * D := Nat.mul_le_mul_right D hCore'
      _ = kMul32 * (M2 * D) := by ac_rfl
      _ = kMul32 * (R * B) := by rw [← hEq2']
      _ = (kMul32 * R) * B := by ac_rfl
  exact Nat.le_of_mul_le_mul_right hScaled hBPos

private theorem q16RatLe_trans (s : Q16RatScale) {q1 q2 q3 : Int}
    (h12 : q16RatLe s q1 q2) (h23 : q16RatLe s q2 q3) : q16RatLe s q1 q3 := by
  unfold q16RatLe at *
  have hScaled : (s.num q1 * s.den q3) * s.den q2 ≤ (s.num q3 * s.den q1) * s.den q2 := by
    calc
      (s.num q1 * s.den q3) * s.den q2 = (s.num q1 * s.den q2) * s.den q3 := by ac_rfl
      _ ≤ (s.num q2 * s.den q1) * s.den q3 := Nat.mul_le_mul_right _ h12
      _ = (s.num q2 * s.den q3) * s.den q1 := by ac_rfl
      _ ≤ (s.num q3 * s.den q2) * s.den q1 := Nat.mul_le_mul_right _ h23
      _ = (s.num q3 * s.den q1) * s.den q2 := by ac_rfl
  exact Nat.le_of_mul_le_mul_right hScaled (s.den_pos q2)

private theorem canonical_monotone (q1 q2 : Int) (hle : q1 ≤ q2) :
    q16RatLe canonicalQ16RatScale q1 q2 := by
  have hStep1 : ∀ q : Int, q16RatLe canonicalQ16RatScale q (q + 1) := by
    intro q
    unfold q16RatLe
    have h := canonical_step_growth q
    have hMul : kMul32 * (canonicalQ16RatScale.num q * canonicalQ16RatScale.den (q + 1)) ≤
        kMul32 * (canonicalQ16RatScale.num (q + 1) * canonicalQ16RatScale.den q) := by
      calc
        kMul32 * (canonicalQ16RatScale.num q * canonicalQ16RatScale.den (q + 1))
            ≤ (kMul32 + 1) * (canonicalQ16RatScale.num q * canonicalQ16RatScale.den (q + 1)) :=
              Nat.mul_le_mul_right _ (Nat.le_succ _)
        _ ≤ kMul32 * (canonicalQ16RatScale.num (q + 1) * canonicalQ16RatScale.den q) := h
    exact Nat.le_of_mul_le_mul_left hMul kMul32_pos
  have hAddNat : ∀ d : Nat, q16RatLe canonicalQ16RatScale q1 (q1 + Int.ofNat d) := by
    intro d
    induction d with
    | zero =>
      have h0 : q1 + Int.ofNat 0 = q1 := by simp
      rw [h0]
      exact Nat.le_refl _
    | succ k ih =>
      have hEq : q1 + Int.ofNat (k + 1) = (q1 + Int.ofNat k) + 1 := by
        simp only [Int.ofNat_eq_natCast]; omega
      rw [hEq]
      exact q16RatLe_trans canonicalQ16RatScale ih (hStep1 (q1 + Int.ofNat k))
  have hTarget : q1 + Int.ofNat (q2 - q1).toNat = q2 := by
    simp only [Int.ofNat_eq_natCast]; omega
  rw [← hTarget]
  exact hAddNat (q2 - q1).toNat

private theorem canonical_octave_shift (b : Nat) (q : Int) :
    2 ^ b * canonicalQ16RatScale.num q * canonicalQ16RatScale.den (q + Int.ofNat b * 65536) =
      canonicalQ16RatScale.num (q + Int.ofNat b * 65536) * canonicalQ16RatScale.den q := by
  let q2 := q + Int.ofNat b * 65536
  have hProp := canonical_cross_proportional q q2
  dsimp only at hProp
  rcases hProp with ⟨_, _, hEq1, hEq2⟩
  let K0 := (-(q / 65536)).toNat + (-(q2 / 65536)).toNat
  let B := kQ16BaseDen * 2 ^ K0
  let D := canonicalQ16RatScale.den q * canonicalQ16RatScale.den q2
  have hBPos : 0 < B := Nat.mul_pos kQ16BaseDen_pos (Nat.pow_pos (by decide))
  have hrEq : (q2 % 65536).toNat = (q % 65536).toNat := by
    dsimp only [q2]; simp only [Int.ofNat_eq_natCast]; omega
  have heEq : (q2 / 65536 + Int.ofNat K0).toNat = (q / 65536 + Int.ofNat K0).toNat + b := by
    dsimp only [q2, K0]; simp only [Int.ofNat_eq_natCast]; omega
  let L := canonicalQ16RatScale.num q * canonicalQ16RatScale.den q2
  let R := canonicalQ16RatScale.num q2 * canonicalQ16RatScale.den q
  let r1 := (q % 65536).toNat
  let e1 := (q / 65536 + Int.ofNat K0).toNat
  let r2 := (q2 % 65536).toNat
  let e2 := (q2 / 65536 + Int.ofNat K0).toNat
  have hEq1' : L * B = (q16DyadicMantissa r1 * 2 ^ e1) * D := hEq1
  have hEq2' : R * B = (q16DyadicMantissa r2 * 2 ^ e2) * D := hEq2
  have hr2Eq : r2 = r1 := hrEq
  have he2Eq : e2 = e1 + b := heEq
  have hScaled : (2 ^ b * L) * B = R * B := by
    calc
      (2 ^ b * L) * B = 2 ^ b * (L * B) := by ac_rfl
      _ = 2 ^ b * ((q16DyadicMantissa r1 * 2 ^ e1) * D) := by rw [hEq1']
      _ = (q16DyadicMantissa r1 * (2 ^ e1 * 2 ^ b)) * D := by ac_rfl
      _ = (q16DyadicMantissa r2 * 2 ^ e2) * D := by rw [hr2Eq, he2Eq, Nat.pow_add]
      _ = R * B := hEq2'.symm
  have hAssoc : 2 ^ b * canonicalQ16RatScale.num q * canonicalQ16RatScale.den q2 = 2 ^ b * L := by
    dsimp only [L]; ac_rfl
  rw [hAssoc]
  exact Nat.eq_of_mul_eq_mul_right hBPos hScaled

private def pow16Fast (x : Nat) : Nat :=
  let x2 := x * x
  let x4 := x2 * x2
  let x8 := x4 * x4
  x8 * x8

private theorem pow16Fast_eq_pow (x : Nat) : pow16Fast x = x ^ 16 := by
  unfold pow16Fast
  dsimp only
  have hsq : ∀ u n : Nat, (u ^ n) * (u ^ n) = u ^ (n + n) := fun u n => (Nat.pow_add u n n).symm
  have h1 : x * x = x ^ 2 := by rw [Nat.pow_succ, Nat.pow_one]
  rw [h1, hsq, hsq, hsq]

private def kRatBFac  : Nat := 1 <<< 42
private def kRatALo   : Nat := (kRatBFac - 1) ^ 16
private def kRatAHi   : Nat := (kRatBFac + 1) ^ 16
private def kRatSLo   : Nat := 1 <<< 36
private def kRatSHi   : Nat := (1 <<< 36) + 1
private def kRatCLo64 : Nat := (1 <<< 64) - (1 <<< 12)
private def kRatCHi64 : Nat := (1 <<< 64) + (1 <<< 12)

private theorem kRatALo_pos : 0 < kRatALo := Nat.pow_pos (by decide)
private theorem kRatAHi_pos : 0 < kRatAHi := Nat.pow_pos (by decide)

private def checkOneDyadicRootSqK (k b : Nat) : Bool :=
  let m0 := kQ16DyadicRootQ60 b * 16
  let (mlo, elo) := iterSqLo64 k m0 64
  let (mhi, ehi) := iterSqHi64 k m0 64
  let sh_lo := Int.ofNat (1 <<< b) + elo
  let sh_hi := Int.ofNat (1 <<< b) + ehi
  decide (0 ≤ sh_lo) &&
  decide ((kRatBFac - 1) * (1 <<< sh_lo.toNat) ≤ kRatBFac * mlo) &&
  decide (0 ≤ sh_hi) &&
  decide (kRatBFac * mhi ≤ (kRatBFac + 1) * (1 <<< sh_hi.toNat))

private theorem cert_ratRoots16 : (List.range 16).all (checkOneDyadicRootSqK 16) = true :=
  @Eq.refl Bool true

private def checkRatCLo : Bool :=
  let aLo := pow16Fast (kRatBFac - 1)
  let aHi := pow16Fast (kRatBFac + 1)
  let (mhi_c, ehi_c) := iterSqHi64 16 kRatCLo64 64
  decide (0 ≤ ehi_c) && decide (mhi_c * aHi ≤ (1 <<< ehi_c.toNat) * aLo)

private theorem cert_ratCLo : checkRatCLo = true := @Eq.refl Bool true

private def checkRatCHi : Bool :=
  let aLo := pow16Fast (kRatBFac - 1)
  let aHi := pow16Fast (kRatBFac + 1)
  let (mlo_c, elo_c) := iterSqLo64 16 kRatCHi64 64
  decide (0 ≤ elo_c) && decide ((1 <<< elo_c.toNat) * aHi ≤ mlo_c * aLo)

private theorem cert_ratCHi : checkRatCHi = true := @Eq.refl Bool true

private theorem cert_ratTail :
    decide (pow16Fast (kRatBFac + 1) ≤ pow16Fast (kRatBFac - 1) * (1 <<< 256)) = true :=
  @Eq.refl Bool true

private theorem cert_ratS :
    decide (kRatSLo * pow16Fast (kRatBFac + 1) ≤ kRatSHi * pow16Fast (kRatBFac - 1)) = true :=
  @Eq.refl Bool true

private def checkOneRatLogAddJK (k : Nat) (j : Nat) : Bool :=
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
    let rloAdj := (kRatCLo64 * (rlo >>> q)) >>> 64
    let m0_lo := (1 <<< 64) + rloAdj
    let (m16_lo, e16_lo) := iterSqLo64 k m0_lo 64
    let sh_lo := Int.ofNat fl + e16_lo
    let ok_lo := decide (0 ≤ sh_lo) && decide (kRatSHi * (1 <<< sh_lo.toNat) ≤ kRatSLo * m16_lo)
    let rhiSh := (rhi + ((1 <<< q) - 1)) >>> q
    let rhiAdj := (kRatCHi64 * rhiSh + ((1 <<< 64) - 1)) >>> 64
    let m0_hi := (1 <<< 64) + rhiAdj
    let (m16_hi, e16_hi) := iterSqHi64 k m0_hi 64
    let sh_hi := Int.ofNat cl + e16_hi
    let ok_hi := decide (0 ≤ sh_hi) && decide (kRatSHi * m16_hi ≤ kRatSLo * (1 <<< sh_hi.toNat))
    ok_lo && ok_hi

private abbrev checkOneRatLogAddJ (j : Nat) : Bool := checkOneRatLogAddJK 16 j

private def checkRatLogAddPow2 : Nat → Nat → Bool
  | 0, j => checkOneRatLogAddJ j
  | d + 1, base => checkRatLogAddPow2 d base && checkRatLogAddPow2 d (base + (1 <<< d))

private theorem rat_logadd_blk_0 : checkRatLogAddPow2 10 0    = true := @Eq.refl Bool true
private theorem rat_logadd_blk_1 : checkRatLogAddPow2 10 1024 = true := @Eq.refl Bool true
private theorem rat_logadd_blk_2 : checkRatLogAddPow2 10 2048 = true := @Eq.refl Bool true
private theorem rat_logadd_blk_3 : checkRatLogAddPow2 10 3072 = true := @Eq.refl Bool true
private theorem rat_logadd_blk_4 : checkRatLogAddPow2 10 4096 = true := @Eq.refl Bool true
private theorem rat_logadd_blk_5 : checkRatLogAddPow2 10 5120 = true := @Eq.refl Bool true
private theorem rat_logadd_blk_6 : checkRatLogAddPow2 10 6144 = true := @Eq.refl Bool true
private theorem rat_logadd_blk_7 : checkRatLogAddPow2 10 7168 = true := @Eq.refl Bool true
private theorem rat_logadd_8192  : checkOneRatLogAddJ 8192    = true := @Eq.refl Bool true

private theorem of_checkRatLogAddPow2 :
    ∀ d base j, checkRatLogAddPow2 d base = true → base ≤ j → j < base + (1 <<< d) →
      checkOneRatLogAddJ j = true := by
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

private theorem checkOneRatLogAddJ_all (j : Nat) (hj : j ≤ 8192) :
    checkOneRatLogAddJ j = true := by
  have h10 : 1 <<< 10 = 1024 := rfl
  by_cases h0 : j < 1024
  · exact of_checkRatLogAddPow2 10 0 j rat_logadd_blk_0 (Nat.zero_le j) (by omega)
  · by_cases h1 : j < 2048
    · exact of_checkRatLogAddPow2 10 1024 j rat_logadd_blk_1 (by omega) (by omega)
    · by_cases h2 : j < 3072
      · exact of_checkRatLogAddPow2 10 2048 j rat_logadd_blk_2 (by omega) (by omega)
      · by_cases h3 : j < 4096
        · exact of_checkRatLogAddPow2 10 3072 j rat_logadd_blk_3 (by omega) (by omega)
        · by_cases h4 : j < 5120
          · exact of_checkRatLogAddPow2 10 4096 j rat_logadd_blk_4 (by omega) (by omega)
          · by_cases h5 : j < 6144
            · exact of_checkRatLogAddPow2 10 5120 j rat_logadd_blk_5 (by omega) (by omega)
            · by_cases h6 : j < 7168
              · exact of_checkRatLogAddPow2 10 6144 j rat_logadd_blk_6 (by omega) (by omega)
              · by_cases h7 : j < 8192
                · exact of_checkRatLogAddPow2 10 7168 j rat_logadd_blk_7 (by omega) (by omega)
                · have heq : j = 8192 := by omega
                  subst heq
                  exact rat_logadd_8192

private theorem kRatSLo_pos : 0 < kRatSLo := by decide
private theorem kRatSHi_pos : 0 < kRatSHi := by decide
private theorem kRatBFac_pos : 0 < kRatBFac := by decide
private theorem kRatBFac_sub_le : kRatBFac - 1 ≤ kRatBFac := Nat.sub_le kRatBFac 1
private theorem kRatBFac_le_add : kRatBFac ≤ kRatBFac + 1 := Nat.le_succ kRatBFac
private theorem kRatBFac16_lo : (kRatBFac - 1) ^ 16 = kRatALo := rfl
private theorem kRatBFac16_hi : (kRatBFac + 1) ^ 16 = kRatAHi := rfl

private theorem ratAHi_le_ratALo_256 : kRatAHi ≤ kRatALo * 2 ^ 256 := by
  have hDec := of_decide_eq_true cert_ratTail
  rw [pow16Fast_eq_pow, pow16Fast_eq_pow, one_shiftLeft_eq_pow2] at hDec
  exact hDec

private theorem ratSLo_AHi_le_ratSHi_ALo : kRatSLo * kRatAHi ≤ kRatSHi * kRatALo := by
  have hDec := of_decide_eq_true cert_ratS
  rw [pow16Fast_eq_pow, pow16Fast_eq_pow] at hDec
  exact hDec

private theorem toNat_zero_drop_eq {e : Int} {drop total : Nat}
    (he : 0 ≤ e) (h : e + Int.ofNat drop = Int.ofNat total) :
    e.toNat + drop = total := by
  simp only [Int.ofNat_eq_natCast] at h
  omega

private theorem powE_pow2 (E e : Nat) : (2 ^ e) ^ E = 2 ^ (E * e) := by
  rw [← Nat.pow_mul, Nat.mul_comm e E]

private theorem pow_add_powE (E fl a : Nat) :
    2 ^ fl * (2 ^ a) ^ E = 2 ^ (fl + E * a) := by
  rw [powE_pow2 E a, ← Nat.pow_add]

private theorem pow2_powE_mul_le {E e b g : Nat} (h : E * e + b ≤ g) :
    (2 ^ e) ^ E * 2 ^ b ≤ 2 ^ g := by
  rw [powE_pow2 E e, ← Nat.pow_add]
  exact Nat.pow_le_pow_right (by decide) h

private theorem pow_16384_K2_to_powE {K2 E : Nat} (hE256 : 256 * K2 = E) :
    (2 ^ (256 * 64)) ^ K2 = (2 ^ 64) ^ E := by
  have h64 : (2 ^ 64) ^ 256 = 2 ^ (256 * 64) := by
    rw [← Nat.pow_mul, Nat.mul_comm 64 256]
  rw [← h64, ← Nat.pow_mul, hE256]

private theorem pow_256_j_K2_to_powE {K2 E : Nat} (hE256 : 256 * K2 = E) (hK2 : K2 = 256) (r j : Nat) :
    (r ^ 256 * 2 ^ j) ^ K2 = r ^ E * 2 ^ (256 * j) := by
  rw [Nat.mul_pow, ← Nat.pow_mul, hE256, ← Nat.pow_mul]
  congr 2
  rw [hK2, Nat.mul_comm j 256]

private theorem iterSqLo64_sound_E {k E : Nat} (hEK : 2 ^ k = E) (m0 : Nat) :
    ∃ drop : Nat,
      (iterSqLo64 k m0 64).2 + Int.ofNat drop = Int.ofNat (E * 64) ∧
      (iterSqLo64 k m0 64).1 * (2 ^ drop) ≤ m0 ^ E := by
  rcases iterSqLo64_sound k m0 with ⟨drop, hEq, hLe⟩
  rw [hEK] at hEq hLe
  exact ⟨drop, hEq, hLe⟩

private theorem iterSqHi64_sound_E {k E : Nat} (hEK : 2 ^ k = E) (m0 : Nat) :
    ∃ drop : Nat,
      (iterSqHi64 k m0 64).2 + Int.ofNat drop = Int.ofNat (E * 64) ∧
      m0 ^ E ≤ (iterSqHi64 k m0 64).1 * (2 ^ drop) := by
  rcases iterSqHi64_sound k m0 with ⟨drop, hEq, hGe⟩
  rw [hEK] at hEq hGe
  exact ⟨drop, hEq, hGe⟩

attribute [irreducible] kRatBFac kRatALo kRatAHi kRatSLo kRatSHi kRatCLo64 kRatCHi64

private theorem cLo64_powE_bound {k E : Nat} (hEK : 2 ^ k = E)
    (hSh0 : 0 ≤ (iterSqHi64 k kRatCLo64 64).2)
    (hLe : (iterSqHi64 k kRatCLo64 64).1 * kRatAHi ≤ (1 <<< (iterSqHi64 k kRatCLo64 64).2.toNat) * kRatALo) :
    kRatCLo64 ^ E * kRatAHi ≤ (2 ^ 64) ^ E * kRatALo := by
  rcases iterSqHi64_sound_E hEK kRatCLo64 with ⟨drop, hDropEq, hDropGe⟩
  have hShEq := toNat_zero_drop_eq hSh0 hDropEq
  rw [one_shiftLeft_eq_pow2 (iterSqHi64 k kRatCLo64 64).2.toNat] at hLe
  calc
    kRatCLo64 ^ E * kRatAHi
        ≤ ((iterSqHi64 k kRatCLo64 64).1 * 2 ^ drop) * kRatAHi := Nat.mul_le_mul_right _ hDropGe
    _ = ((iterSqHi64 k kRatCLo64 64).1 * kRatAHi) * 2 ^ drop := by ac_rfl
    _ ≤ (2 ^ (iterSqHi64 k kRatCLo64 64).2.toNat * kRatALo) * 2 ^ drop := Nat.mul_le_mul_right _ hLe
    _ = (2 ^ (iterSqHi64 k kRatCLo64 64).2.toNat * 2 ^ drop) * kRatALo := by ac_rfl
    _ = 2 ^ (E * 64) * kRatALo := by rw [← Nat.pow_add, hShEq]
    _ = (2 ^ 64) ^ E * kRatALo := by rw [← powE_pow2 E 64]

private theorem cHi64_powE_bound {k E : Nat} (hEK : 2 ^ k = E)
    (hSh0 : 0 ≤ (iterSqLo64 k kRatCHi64 64).2)
    (hLe : (1 <<< (iterSqLo64 k kRatCHi64 64).2.toNat) * kRatAHi ≤ (iterSqLo64 k kRatCHi64 64).1 * kRatALo) :
    (2 ^ 64) ^ E * kRatAHi ≤ kRatCHi64 ^ E * kRatALo := by
  rcases iterSqLo64_sound_E hEK kRatCHi64 with ⟨drop, hDropEq, hDropLe⟩
  have hShEq := toNat_zero_drop_eq hSh0 hDropEq
  rw [one_shiftLeft_eq_pow2 (iterSqLo64 k kRatCHi64 64).2.toNat] at hLe
  calc
    (2 ^ 64) ^ E * kRatAHi
        = 2 ^ (E * 64) * kRatAHi := by rw [powE_pow2 E 64]
    _ = (2 ^ (iterSqLo64 k kRatCHi64 64).2.toNat * kRatAHi) * 2 ^ drop := by
          rw [← hShEq, Nat.pow_add]; ac_rfl
    _ ≤ ((iterSqLo64 k kRatCHi64 64).1 * kRatALo) * 2 ^ drop := Nat.mul_le_mul_right _ hLe
    _ = ((iterSqLo64 k kRatCHi64 64).1 * 2 ^ drop) * kRatALo := by ac_rfl
    _ ≤ kRatCHi64 ^ E * kRatALo := Nat.mul_le_mul_right _ hDropLe

private theorem dyadicFactor_powE_bounds {k E : Nat} (hEK : 2 ^ k = E)
    (hRoots : ∀ b < 16, checkOneDyadicRootSqK k b = true)
    (b : Nat) (hb : b < 16) (bit : Bool) :
    let bitVal := if bit then 1 else 0
    (kRatBFac - 1) * 2 ^ (bitVal * 2 ^ b) * (2 ^ 60) ^ E ≤
      kRatBFac * (q16DyadicFactor b bit) ^ E ∧
    kRatBFac * (q16DyadicFactor b bit) ^ E ≤
      (kRatBFac + 1) * 2 ^ (bitVal * 2 ^ b) * (2 ^ 60) ^ E := by
  dsimp only
  cases bit
  · unfold q16DyadicFactor
    have h60 : (1 <<< 60 : Nat) = 2 ^ 60 := one_shiftLeft_eq_pow2 60
    simp only [Bool.false_eq_true, ↓reduceIte, Nat.zero_mul, Nat.pow_zero, Nat.mul_one, h60]
    exact ⟨Nat.mul_le_mul_right _ kRatBFac_sub_le,
           Nat.mul_le_mul_right _ kRatBFac_le_add⟩
  · unfold q16DyadicFactor
    simp only [↓reduceIte, Nat.one_mul]
    have hB := hRoots b hb
    unfold checkOneDyadicRootSqK at hB
    simp only [Bool.and_eq_true, decide_eq_true_eq] at hB
    rcases hB with ⟨⟨⟨hShLo0, hLo⟩, hShHi0⟩, hHi⟩
    let m0 := kQ16DyadicRootQ60 b * 16
    have hbShift : (1 <<< b : Nat) = 2 ^ b := one_shiftLeft_eq_pow2 b
    have hSplit64 : (2 ^ 64) ^ E = (2 ^ 60) ^ E * 16 ^ E := by
      have : (2 ^ 64 : Nat) = 2 ^ 60 * 16 := rfl
      rw [this, Nat.mul_pow]
    have hm0Pow : m0 ^ E = (kQ16DyadicRootQ60 b) ^ E * 16 ^ E :=
      Nat.mul_pow (kQ16DyadicRootQ60 b) 16 E
    have h16Pos : 0 < 16 ^ E := Nat.pow_pos (by decide)
    constructor
    · rcases iterSqLo64_sound_E hEK m0 with ⟨drop, hDropEq, hDropLe⟩
      rw [hbShift] at hShLo0 hLo
      have hShEq : (Int.ofNat (2 ^ b) + (iterSqLo64 k m0 64).2).toNat + drop = 2 ^ b + E * 64 :=
        toNat_add_drop_eq hShLo0 hDropEq
      rw [one_shiftLeft_eq_pow2 (Int.ofNat (2 ^ b) + (iterSqLo64 k m0 64).2).toNat] at hLo
      have hScaled16 :
          ((kRatBFac - 1) * 2 ^ (2 ^ b) * (2 ^ 60) ^ E) * 16 ^ E ≤
            (kRatBFac * (kQ16DyadicRootQ60 b) ^ E) * 16 ^ E := by
        calc
          ((kRatBFac - 1) * 2 ^ (2 ^ b) * (2 ^ 60) ^ E) * 16 ^ E
              = (kRatBFac - 1) * (2 ^ (2 ^ b) * (2 ^ 64) ^ E) := by rw [hSplit64]; ac_rfl
          _ = (kRatBFac - 1) * 2 ^ (2 ^ b + E * 64) := by
                rw [pow_add_powE E (2 ^ b) 64]
          _ = ((kRatBFac - 1) * 2 ^ (Int.ofNat (2 ^ b) + (iterSqLo64 k m0 64).2).toNat) * 2 ^ drop := by
                rw [← hShEq, Nat.pow_add]; ac_rfl
          _ ≤ (kRatBFac * (iterSqLo64 k m0 64).1) * 2 ^ drop := Nat.mul_le_mul_right _ hLo
          _ = kRatBFac * ((iterSqLo64 k m0 64).1 * 2 ^ drop) := by ac_rfl
          _ ≤ kRatBFac * m0 ^ E := Nat.mul_le_mul_left _ hDropLe
          _ = (kRatBFac * (kQ16DyadicRootQ60 b) ^ E) * 16 ^ E := by rw [hm0Pow]; ac_rfl
      exact Nat.le_of_mul_le_mul_right hScaled16 h16Pos
    · rcases iterSqHi64_sound_E hEK m0 with ⟨drop, hDropEq, hDropGe⟩
      rw [hbShift] at hShHi0 hHi
      have hShEq : (Int.ofNat (2 ^ b) + (iterSqHi64 k m0 64).2).toNat + drop = 2 ^ b + E * 64 :=
        toNat_add_drop_eq hShHi0 hDropEq
      rw [one_shiftLeft_eq_pow2 (Int.ofNat (2 ^ b) + (iterSqHi64 k m0 64).2).toNat] at hHi
      have hScaled16 :
          (kRatBFac * (kQ16DyadicRootQ60 b) ^ E) * 16 ^ E ≤
            ((kRatBFac + 1) * 2 ^ (2 ^ b) * (2 ^ 60) ^ E) * 16 ^ E := by
        calc
          (kRatBFac * (kQ16DyadicRootQ60 b) ^ E) * 16 ^ E
              = kRatBFac * m0 ^ E := by rw [hm0Pow]; ac_rfl
          _ ≤ kRatBFac * ((iterSqHi64 k m0 64).1 * 2 ^ drop) := Nat.mul_le_mul_left _ hDropGe
          _ = (kRatBFac * (iterSqHi64 k m0 64).1) * 2 ^ drop := by ac_rfl
          _ ≤ ((kRatBFac + 1) * 2 ^ (Int.ofNat (2 ^ b) + (iterSqHi64 k m0 64).2).toNat) * 2 ^ drop :=
                Nat.mul_le_mul_right _ hHi
          _ = (kRatBFac + 1) * 2 ^ (2 ^ b + E * 64) := by
                rw [Nat.mul_assoc, ← Nat.pow_add, hShEq]
          _ = (kRatBFac + 1) * (2 ^ (2 ^ b) * (2 ^ 64) ^ E) := by
                rw [pow_add_powE E (2 ^ b) 64]
          _ = ((kRatBFac + 1) * 2 ^ (2 ^ b) * (2 ^ 60) ^ E) * 16 ^ E := by rw [hSplit64]; ac_rfl
      exact Nat.le_of_mul_le_mul_right hScaled16 h16Pos

private theorem q16DyadicMantissa_powE_bounds {k E : Nat} (hEK : 2 ^ k = E)
    (hRoots : ∀ b < 16, checkOneDyadicRootSqK k b = true)
    (r : Nat) (hr : r < 65536) :
    kRatALo * 2 ^ r * kQ16BaseDen ^ E ≤ (kRatBFac ^ 16) * (q16DyadicMantissa r) ^ E ∧
    (kRatBFac ^ 16) * (q16DyadicMantissa r) ^ E ≤ kRatAHi * 2 ^ r * kQ16BaseDen ^ E := by
  have hAux : ∀ (n b v : Nat), b + n ≤ 16 → v < 2 ^ n →
      (kRatBFac - 1) ^ n * 2 ^ (v * 2 ^ b) * ((2 ^ 60) ^ n) ^ E ≤
        (kRatBFac ^ n) * (q16DyadicMantissaAux n b v) ^ E ∧
      (kRatBFac ^ n) * (q16DyadicMantissaAux n b v) ^ E ≤
        (kRatBFac + 1) ^ n * 2 ^ (v * 2 ^ b) * ((2 ^ 60) ^ n) ^ E := by
    intro n
    induction n with
    | zero =>
      intro b v _ hv
      have hv0 : v = 0 := by
        have : 2 ^ 0 = 1 := rfl
        omega
      subst hv0
      simp only [q16DyadicMantissaAux, Nat.pow_zero, Nat.zero_mul, Nat.one_mul, Nat.one_pow]
      exact ⟨Nat.le_refl 1, Nat.le_refl 1⟩
    | succ m ih =>
      intro b v hbn hv
      have hbLt : b < 16 := by omega
      have hDivLt : v / 2 < 2 ^ m := by
        have : 2 ^ (m + 1) = 2 ^ m * 2 := Nat.pow_succ 2 m
        omega
      rcases dyadicFactor_powE_bounds hEK hRoots b hbLt (v % 2 == 1) with ⟨hFLo, hFHi⟩
      rcases ih (b + 1) (v / 2) (by omega) hDivLt with ⟨hTLo, hTHi⟩
      have hBitVal : (if (v % 2 == 1) = true then 1 else 0) = v % 2 := by
        have hMod2 : v % 2 = 0 ∨ v % 2 = 1 := by omega
        rcases hMod2 with h0 | h1
        · simp [h0]
        · simp [h1]
      rw [hBitVal] at hFLo hFHi
      have hExpSplit : (v % 2) * 2 ^ b + (v / 2) * 2 ^ (b + 1) = v * 2 ^ b := by
        rw [Nat.pow_succ 2 b]
        have hDivMod : v % 2 + 2 * (v / 2) = v := Nat.mod_add_div v 2
        calc
          (v % 2) * 2 ^ b + (v / 2) * (2 ^ b * 2)
              = (v % 2 + 2 * (v / 2)) * 2 ^ b := by
                rw [Nat.add_mul]
                congr 1
                ac_rfl
          _ = v * 2 ^ b := by rw [hDivMod]
      have hPowSplit : 2 ^ (v * 2 ^ b) = 2 ^ ((v % 2) * 2 ^ b) * 2 ^ ((v / 2) * 2 ^ (b + 1)) := by
        rw [← hExpSplit, Nat.pow_add]
      have hDenSplit : ((2 ^ 60) ^ (m + 1)) ^ E = (2 ^ 60) ^ E * ((2 ^ 60) ^ m) ^ E := by
        rw [Nat.pow_succ (2 ^ 60) m, Nat.mul_pow]
        ac_rfl
      unfold q16DyadicMantissaAux
      rw [Nat.mul_pow, hDenSplit]
      constructor
      · calc
          (kRatBFac - 1) ^ (m + 1) * 2 ^ (v * 2 ^ b) * ((2 ^ 60) ^ E * ((2 ^ 60) ^ m) ^ E)
              = ((kRatBFac - 1) * 2 ^ ((v % 2) * 2 ^ b) * (2 ^ 60) ^ E) *
                ((kRatBFac - 1) ^ m * 2 ^ ((v / 2) * 2 ^ (b + 1)) * ((2 ^ 60) ^ m) ^ E) := by
                rw [hPowSplit, Nat.pow_succ (kRatBFac - 1) m]
                ac_rfl
          _ ≤ (kRatBFac * (q16DyadicFactor b (v % 2 == 1)) ^ E) *
              ((kRatBFac ^ m) * (q16DyadicMantissaAux m (b + 1) (v / 2)) ^ E) :=
                Nat.mul_le_mul hFLo hTLo
          _ = kRatBFac ^ (m + 1) *
              ((q16DyadicFactor b (v % 2 == 1)) ^ E * (q16DyadicMantissaAux m (b + 1) (v / 2)) ^ E) := by
                rw [Nat.pow_succ kRatBFac m]
                ac_rfl
      · calc
          kRatBFac ^ (m + 1) *
              ((q16DyadicFactor b (v % 2 == 1)) ^ E * (q16DyadicMantissaAux m (b + 1) (v / 2)) ^ E)
              = (kRatBFac * (q16DyadicFactor b (v % 2 == 1)) ^ E) *
                ((kRatBFac ^ m) * (q16DyadicMantissaAux m (b + 1) (v / 2)) ^ E) := by
                rw [Nat.pow_succ kRatBFac m]
                ac_rfl
          _ ≤ ((kRatBFac + 1) * 2 ^ ((v % 2) * 2 ^ b) * (2 ^ 60) ^ E) *
              ((kRatBFac + 1) ^ m * 2 ^ ((v / 2) * 2 ^ (b + 1)) * ((2 ^ 60) ^ m) ^ E) :=
                Nat.mul_le_mul hFHi hTHi
          _ = (kRatBFac + 1) ^ (m + 1) * 2 ^ (v * 2 ^ b) * ((2 ^ 60) ^ E * ((2 ^ 60) ^ m) ^ E) := by
                rw [hPowSplit, Nat.pow_succ (kRatBFac + 1) m]
                ac_rfl
  have hrLt : r < 2 ^ 16 := by
    have : (2 : Nat) ^ 16 = 65536 := rfl
    omega
  have h16 := hAux 16 0 r (Nat.le_refl 16) hrLt
  simp only [Nat.pow_zero, Nat.mul_one] at h16
  rw [← kQ16BaseDen_eq_pow60_16, kRatBFac16_lo, kRatBFac16_hi, ← q16DyadicMantissa_def r] at h16
  exact h16

private theorem canonical_rel_powE {k E : Nat} (hEK : 2 ^ k = E) (hEVal : E = 65536)
    (hRoots : ∀ b < 16, checkOneDyadicRootSqK k b = true)
    (q1 q2 : Int) (_hle : q1 ≤ q2) :
    let d := (q2 - q1).toNat
    let U1 := canonicalQ16RatScale.num q1 * canonicalQ16RatScale.den q2
    let U2 := canonicalQ16RatScale.num q2 * canonicalQ16RatScale.den q1
    kRatALo * 2 ^ d * U1 ^ E ≤ kRatAHi * U2 ^ E ∧
    kRatALo * U2 ^ E ≤ kRatAHi * 2 ^ d * U1 ^ E := by
  dsimp only
  let K0 := (-(q1 / 65536)).toNat + (-(q2 / 65536)).toNat
  let r1 := (q1 % 65536).toNat
  let e1 := (q1 / 65536 + Int.ofNat K0).toNat
  let r2 := (q2 % 65536).toNat
  let e2 := (q2 / 65536 + Int.ofNat K0).toNat
  let d := (q2 - q1).toNat
  have hProp := canonical_cross_proportional q1 q2
  dsimp only at hProp
  rcases hProp with ⟨hN1, hN2, hEq1, hEq2⟩
  have hr1Lt : r1 < 65536 := by dsimp only [r1]; omega
  have hr2Lt : r2 < 65536 := by dsimp only [r2]; omega
  rcases q16DyadicMantissa_powE_bounds hEK hRoots r1 hr1Lt with ⟨hM1Lo, hM1Hi⟩
  rcases q16DyadicMantissa_powE_bounds hEK hRoots r2 hr2Lt with ⟨hM2Lo, hM2Hi⟩
  let N1 := 65536 * e1 + r1
  let N2 := 65536 * e2 + r2
  have hNDiff : N2 = N1 + d := by
    dsimp only [N1, N2, d]
    rw [hN1, hN2]
    have hqArith :
        (q2 + Int.ofNat K0 * 65536).toNat = (q1 + Int.ofNat K0 * 65536).toNat + (q2 - q1).toNat := by
      dsimp only [K0]; simp only [Int.ofNat_eq_natCast]; omega
    exact hqArith
  let mantissaTerm_1 := q16DyadicMantissa r1 * 2 ^ e1
  let mantissaTerm_2 := q16DyadicMantissa r2 * 2 ^ e2
  have hV1Pow : mantissaTerm_1 ^ E = (q16DyadicMantissa r1) ^ E * 2 ^ (65536 * e1) := by
    dsimp only [mantissaTerm_1]
    rw [Nat.mul_pow, powE_pow2 E e1]
    congr 2
    rw [hEVal]
  have hV2Pow : mantissaTerm_2 ^ E = (q16DyadicMantissa r2) ^ E * 2 ^ (65536 * e2) := by
    dsimp only [mantissaTerm_2]
    rw [Nat.mul_pow, powE_pow2 E e2]
    congr 2
    rw [hEVal]
  have hV1Bounds :
      kRatALo * 2 ^ N1 * kQ16BaseDen ^ E ≤ (kRatBFac ^ 16) * mantissaTerm_1 ^ E ∧
      (kRatBFac ^ 16) * mantissaTerm_1 ^ E ≤ kRatAHi * 2 ^ N1 * kQ16BaseDen ^ E := by
    dsimp only [N1]
    rw [hV1Pow, Nat.pow_add]
    constructor
    · calc
        kRatALo * (2 ^ (65536 * e1) * 2 ^ r1) * kQ16BaseDen ^ E
            = (kRatALo * 2 ^ r1 * kQ16BaseDen ^ E) * 2 ^ (65536 * e1) := by ac_rfl
        _ ≤ ((kRatBFac ^ 16) * (q16DyadicMantissa r1) ^ E) * 2 ^ (65536 * e1) :=
              Nat.mul_le_mul_right _ hM1Lo
        _ = (kRatBFac ^ 16) * ((q16DyadicMantissa r1) ^ E * 2 ^ (65536 * e1)) := by ac_rfl
    · calc
        (kRatBFac ^ 16) * ((q16DyadicMantissa r1) ^ E * 2 ^ (65536 * e1))
            = ((kRatBFac ^ 16) * (q16DyadicMantissa r1) ^ E) * 2 ^ (65536 * e1) := by ac_rfl
        _ ≤ (kRatAHi * 2 ^ r1 * kQ16BaseDen ^ E) * 2 ^ (65536 * e1) :=
              Nat.mul_le_mul_right _ hM1Hi
        _ = kRatAHi * (2 ^ (65536 * e1) * 2 ^ r1) * kQ16BaseDen ^ E := by ac_rfl
  have hV2Bounds :
      kRatALo * (2 ^ N1 * 2 ^ d) * kQ16BaseDen ^ E ≤ (kRatBFac ^ 16) * mantissaTerm_2 ^ E ∧
      (kRatBFac ^ 16) * mantissaTerm_2 ^ E ≤ kRatAHi * (2 ^ N1 * 2 ^ d) * kQ16BaseDen ^ E := by
    rw [← Nat.pow_add, ← hNDiff]
    dsimp only [N2]
    rw [hV2Pow, Nat.pow_add]
    constructor
    · calc
        kRatALo * (2 ^ (65536 * e2) * 2 ^ r2) * kQ16BaseDen ^ E
            = (kRatALo * 2 ^ r2 * kQ16BaseDen ^ E) * 2 ^ (65536 * e2) := by ac_rfl
        _ ≤ ((kRatBFac ^ 16) * (q16DyadicMantissa r2) ^ E) * 2 ^ (65536 * e2) :=
              Nat.mul_le_mul_right _ hM2Lo
        _ = (kRatBFac ^ 16) * ((q16DyadicMantissa r2) ^ E * 2 ^ (65536 * e2)) := by ac_rfl
    · calc
        (kRatBFac ^ 16) * ((q16DyadicMantissa r2) ^ E * 2 ^ (65536 * e2))
            = ((kRatBFac ^ 16) * (q16DyadicMantissa r2) ^ E) * 2 ^ (65536 * e2) := by ac_rfl
        _ ≤ (kRatAHi * 2 ^ r2 * kQ16BaseDen ^ E) * 2 ^ (65536 * e2) :=
              Nat.mul_le_mul_right _ hM2Hi
        _ = kRatAHi * (2 ^ (65536 * e2) * 2 ^ r2) * kQ16BaseDen ^ E := by ac_rfl
  let Cpos := (kRatBFac ^ 16) * 2 ^ N1 * kQ16BaseDen ^ E
  have hCpos : 0 < Cpos :=
    Nat.mul_pos (Nat.mul_pos (Nat.pow_pos kRatBFac_pos) (Nat.pow_pos (by decide)))
                (Nat.pow_pos kQ16BaseDen_pos)
  have hVRelLo : kRatALo * 2 ^ d * mantissaTerm_1 ^ E ≤ kRatAHi * mantissaTerm_2 ^ E := by
    have hSc : (kRatALo * 2 ^ d * mantissaTerm_1 ^ E) * Cpos ≤ (kRatAHi * mantissaTerm_2 ^ E) * Cpos := by
      calc
        (kRatALo * 2 ^ d * mantissaTerm_1 ^ E) * Cpos
            = ((kRatBFac ^ 16) * mantissaTerm_1 ^ E) * (kRatALo * (2 ^ N1 * 2 ^ d) * kQ16BaseDen ^ E) := by
              dsimp only [Cpos]; ac_rfl
        _ ≤ (kRatAHi * 2 ^ N1 * kQ16BaseDen ^ E) * ((kRatBFac ^ 16) * mantissaTerm_2 ^ E) :=
              Nat.mul_le_mul hV1Bounds.2 hV2Bounds.1
        _ = (kRatAHi * mantissaTerm_2 ^ E) * Cpos := by dsimp only [Cpos]; ac_rfl
    exact Nat.le_of_mul_le_mul_right hSc hCpos
  have hVRelHi : kRatALo * mantissaTerm_2 ^ E ≤ kRatAHi * 2 ^ d * mantissaTerm_1 ^ E := by
    have hSc : (kRatALo * mantissaTerm_2 ^ E) * Cpos ≤ (kRatAHi * 2 ^ d * mantissaTerm_1 ^ E) * Cpos := by
      calc
        (kRatALo * mantissaTerm_2 ^ E) * Cpos
            = ((kRatBFac ^ 16) * mantissaTerm_2 ^ E) * (kRatALo * 2 ^ N1 * kQ16BaseDen ^ E) := by
              dsimp only [Cpos]; ac_rfl
        _ ≤ (kRatAHi * (2 ^ N1 * 2 ^ d) * kQ16BaseDen ^ E) * ((kRatBFac ^ 16) * mantissaTerm_1 ^ E) :=
              Nat.mul_le_mul hV2Bounds.2 hV1Bounds.1
        _ = (kRatAHi * 2 ^ d * mantissaTerm_1 ^ E) * Cpos := by dsimp only [Cpos]; ac_rfl
    exact Nat.le_of_mul_le_mul_right hSc hCpos
  let U1 := canonicalQ16RatScale.num q1 * canonicalQ16RatScale.den q2
  let U2 := canonicalQ16RatScale.num q2 * canonicalQ16RatScale.den q1
  let D := canonicalQ16RatScale.den q1 * canonicalQ16RatScale.den q2
  let P := (kQ16BaseDen * 2 ^ K0) ^ E
  have hPPos : 0 < P := Nat.pow_pos (Nat.mul_pos kQ16BaseDen_pos (Nat.pow_pos (by decide)))
  have hUP1 : U1 ^ E * P = mantissaTerm_1 ^ E * D ^ E := by
    dsimp only [U1, mantissaTerm_1, D, P]
    rw [← Nat.mul_pow, hEq1, Nat.mul_pow]
  have hUP2 : U2 ^ E * P = mantissaTerm_2 ^ E * D ^ E := by
    dsimp only [U2, mantissaTerm_2, D, P]
    rw [← Nat.mul_pow, hEq2, Nat.mul_pow]
  constructor
  · have h1 : (kRatALo * 2 ^ d * U1 ^ E) * P ≤ (kRatAHi * U2 ^ E) * P := by
      calc
        (kRatALo * 2 ^ d * U1 ^ E) * P
            = kRatALo * 2 ^ d * (U1 ^ E * P) := by ac_rfl
        _ = (kRatALo * 2 ^ d * mantissaTerm_1 ^ E) * D ^ E := by rw [hUP1]; ac_rfl
        _ ≤ (kRatAHi * mantissaTerm_2 ^ E) * D ^ E := Nat.mul_le_mul_right _ hVRelLo
        _ = kRatAHi * (mantissaTerm_2 ^ E * D ^ E) := by ac_rfl
        _ = kRatAHi * (U2 ^ E * P) := by rw [← hUP2]
        _ = (kRatAHi * U2 ^ E) * P := by ac_rfl
    exact Nat.le_of_mul_le_mul_right h1 hPPos
  · have h2 : (kRatALo * U2 ^ E) * P ≤ (kRatAHi * 2 ^ d * U1 ^ E) * P := by
      calc
        (kRatALo * U2 ^ E) * P
            = kRatALo * (U2 ^ E * P) := by ac_rfl
        _ = (kRatALo * mantissaTerm_2 ^ E) * D ^ E := by rw [hUP2]; ac_rfl
        _ ≤ (kRatAHi * 2 ^ d * mantissaTerm_1 ^ E) * D ^ E := Nat.mul_le_mul_right _ hVRelHi
        _ = (kRatAHi * 2 ^ d) * (mantissaTerm_1 ^ E * D ^ E) := by ac_rfl
        _ = (kRatAHi * 2 ^ d) * (U1 ^ E * P) := by rw [← hUP1]
        _ = (kRatAHi * 2 ^ d * U1 ^ E) * P := by ac_rfl
    exact Nat.le_of_mul_le_mul_right h2 hPPos

private theorem validQ16RatLogAddScale_canonical_core
    (k E K2 : Nat)
    (hEK : 2 ^ k = E)
    (hEVal : E = 65536)
    (hEPos : 0 < E)
    (hE256 : 256 * K2 = E)
    (hK2 : K2 = 256)
    (hRoots : ∀ b < 16, checkOneDyadicRootSqK k b = true)
    (hCLoSh : 0 ≤ (iterSqHi64 k kRatCLo64 64).2)
    (hCLoLe : (iterSqHi64 k kRatCLo64 64).1 * kRatAHi ≤ (1 <<< (iterSqHi64 k kRatCLo64 64).2.toNat) * kRatALo)
    (hCHiSh : 0 ≤ (iterSqLo64 k kRatCHi64 64).2)
    (hCHiLe : (1 <<< (iterSqLo64 k kRatCHi64 64).2.toNat) * kRatAHi ≤ (iterSqLo64 k kRatCHi64 64).1 * kRatALo)
    (hCertAll : ∀ (j : Nat), j ≤ 8192 → checkOneRatLogAddJK k j = true) :
    ValidQ16RatLogAddScale canonicalQ16RatScale := by
  let s := canonicalQ16RatScale
  have hCLoB := cLo64_powE_bound hEK hCLoSh hCLoLe
  have hCHiB := cHi64_powE_bound hEK hCHiSh hCHiLe
  refine ⟨canonical_monotone, ?_, ?_, ?_⟩
  · -- Upper logadd enclosure
    intro hi lo hLe
    dsimp only
    let gap := (hi - lo).toNat
    let jf := gap / 256
    let corrHi : Int := if jf ≤ 8192 then Int.ofNat (kLogAddCeilQ16 jf) else 1
    let c := hi + corrHi
    unfold q16RatAddLe
    let X := s.num hi * (s.den lo * s.den c)
    let Y := s.num lo * (s.den hi * s.den c)
    let Z := s.num c * (s.den hi * s.den lo)
    have hLhsEq : (s.num hi * s.den lo + s.num lo * s.den hi) * s.den c = X + Y := by
      dsimp only [X, Y]; rw [Nat.add_mul]; ac_rfl
    rw [hLhsEq]
    change X + Y ≤ Z
    by_cases hjf8192 : jf ≤ 8192
    · by_cases hjf0 : jf = 0
      · have hCorr65 : corrHi = Int.ofNat 1 * 65536 := by
          dsimp only [corrHi]; simp [hjf0]; rfl
        have hcEq : c = hi + Int.ofNat 1 * 65536 := by dsimp only [c]; rw [hCorr65]
        have hOct := canonical_octave_shift 1 hi
        rw [← hcEq, Nat.pow_one] at hOct
        have hZ2X : Z = X + X := by
          dsimp only [Z, X]
          calc
            s.num c * (s.den hi * s.den lo)
                = (s.num c * s.den hi) * s.den lo := by ac_rfl
            _ = (2 * s.num hi * s.den c) * s.den lo := by rw [← hOct]
            _ = s.num hi * (s.den lo * s.den c) + s.num hi * (s.den lo * s.den c) := by
                  rw [Nat.two_mul, Nat.add_mul, Nat.add_mul]; ac_rfl
        have hMono := canonical_monotone lo hi hLe
        unfold q16RatLe at hMono
        have hYX : Y ≤ X := by
          dsimp only [Y, X]
          calc
            s.num lo * (s.den hi * s.den c) = (s.num lo * s.den hi) * s.den c := by ac_rfl
            _ ≤ (s.num hi * s.den lo) * s.den c := Nat.mul_le_mul_right _ hMono
            _ = s.num hi * (s.den lo * s.den c) := by ac_rfl
        rw [hZ2X]
        exact Nat.add_le_add_left hYX X
      · have hClPos : corrHi = Int.ofNat (kLogAddCeilQ16 jf) := by
          dsimp only [corrHi]; simp [hjf8192]
        let cl := kLogAddCeilQ16 jf
        have hJfLeGap : 256 * jf ≤ gap := Nat.mul_div_le gap 256
        have hRelLoHi := (canonical_rel_powE hEK hEVal hRoots lo hi hLe).1
        have hXYPow : kRatALo * 2 ^ (256 * jf) * Y ^ E ≤ kRatAHi * X ^ E := by
          calc
            kRatALo * 2 ^ (256 * jf) * Y ^ E
                ≤ kRatALo * 2 ^ gap * Y ^ E :=
                  Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ (Nat.pow_le_pow_right (by decide) hJfLeGap))
            _ = (kRatALo * 2 ^ gap * (s.num lo * s.den hi) ^ E) * (s.den c) ^ E := by
                  dsimp only [Y]; simp only [Nat.mul_pow]; ac_rfl
            _ ≤ (kRatAHi * (s.num hi * s.den lo) ^ E) * (s.den c) ^ E :=
                  Nat.mul_le_mul_right _ hRelLoHi
            _ = kRatAHi * X ^ E := by dsimp only [X]; simp only [Nat.mul_pow]; ac_rfl
        have hcGe : hi ≤ c := by dsimp only [c]; rw [hClPos]; simp only [Int.ofNat_eq_natCast]; omega
        have hcDiff : (c - hi).toNat = cl := by dsimp only [c, cl]; rw [hClPos]; simp only [Int.ofNat_eq_natCast]; omega
        have hRelHiC := (canonical_rel_powE hEK hEVal hRoots hi c hcGe).1
        change kRatALo * 2 ^ (c - hi).toNat * (s.num hi * s.den c) ^ E ≤
               kRatAHi * (s.num c * s.den hi) ^ E at hRelHiC
        rw [hcDiff] at hRelHiC
        have hXZPow : kRatALo * 2 ^ cl * X ^ E ≤ kRatAHi * Z ^ E := by
          calc
            kRatALo * 2 ^ cl * X ^ E
                = (kRatALo * 2 ^ cl * (s.num hi * s.den c) ^ E) * (s.den lo) ^ E := by
                  dsimp only [X]; simp only [Nat.mul_pow]; ac_rfl
            _ ≤ (kRatAHi * (s.num c * s.den hi) ^ E) * (s.den lo) ^ E :=
                  Nat.mul_le_mul_right _ hRelHiC
            _ = kRatAHi * Z ^ E := by dsimp only [Z]; simp only [Nat.mul_pow]; ac_rfl
        have hjchk := hCertAll jf hjf8192
        unfold checkOneRatLogAddJK at hjchk
        have hbeq0 : (jf == 0) = false := beq_false_of_ne hjf0
        have hgt : decide (8192 < jf) = false := decide_eq_false (by omega)
        simp only [hbeq0, hgt, Bool.false_eq_true, ↓reduceIte, Bool.and_eq_true,
                   decide_eq_true_eq] at hjchk
        rcases hjchk with ⟨_, hShHi0, hm16Hi⟩
        let qDiv := jf / 256
        let rem := jf % 256
        have hjfSplit : jf = 256 * qDiv + rem := (Nat.div_add_mod jf 256).symm
        have hremLt : rem < 256 := Nat.mod_lt jf (by decide)
        have hRoot := checkOneRoot256_all rem hremLt
        unfold checkOneRoot256 at hRoot
        simp only [Bool.and_eq_true, decide_eq_true_eq] at hRoot
        rcases hRoot with ⟨_, hRootHi⟩
        rw [one_shiftLeft_eq_pow2, Nat.shiftLeft_eq, pow256Fast_eq_pow] at hRootHi
        let rhi := natTreeGetAt 8 kLogAddRootHi64Tree rem
        let rhiSh := (rhi + ((1 <<< qDiv) - 1)) >>> qDiv
        have hrhiSh_ge : rhi ≤ rhiSh * 2 ^ qDiv := ceil_shr_mul_ge rhi qDiv
        have hRhiE : (2 ^ 64) ^ E ≤ rhiSh ^ E * 2 ^ (256 * jf) := by
          have h256 : 2 ^ (256 * 64) ≤ rhiSh ^ 256 * 2 ^ jf := by
            calc
              2 ^ (256 * 64) ≤ rhi ^ 256 * 2 ^ rem := hRootHi
              _ ≤ (rhiSh * 2 ^ qDiv) ^ 256 * 2 ^ rem :=
                    Nat.mul_le_mul_right _ (nat_pow_mono_le hrhiSh_ge 256)
              _ = rhiSh ^ 256 * 2 ^ jf := by
                    rw [hjfSplit, Nat.pow_add, Nat.mul_pow, ← Nat.pow_mul]; ac_rfl
          have hK := nat_pow_mono_le h256 K2
          rw [pow_16384_K2_to_powE hE256, pow_256_j_K2_to_powE hE256 hK2 rhiSh jf] at hK
          exact hK
        let rhiAdj := (kRatCHi64 * rhiSh + ((1 <<< 64) - 1)) >>> 64
        have hAdjGe : kRatCHi64 * rhiSh ≤ rhiAdj * 2 ^ 64 := ceil_shr_mul_ge (kRatCHi64 * rhiSh) 64
        have hAdjE : kRatCHi64 ^ E * rhiSh ^ E ≤ rhiAdj ^ E * (2 ^ 64) ^ E := by
          rw [← Nat.mul_pow kRatCHi64 rhiSh E, ← Nat.mul_pow rhiAdj (2 ^ 64) E]
          exact nat_pow_mono_le hAdjGe E
        have hYLinear : Y * 2 ^ 64 ≤ X * rhiAdj := by
          let F := kRatALo * kRatAHi * 2 ^ (256 * jf) * (2 ^ 64) ^ E
          have hFPos : 0 < F :=
            Nat.mul_pos (Nat.mul_pos (Nat.mul_pos kRatALo_pos kRatAHi_pos) (Nat.pow_pos (by decide)))
                        (Nat.pow_pos (Nat.pow_pos (by decide)))
          have hSc : (Y * 2 ^ 64) ^ E * F ≤ (X * rhiAdj) ^ E * F := by
            rw [Nat.mul_pow Y (2 ^ 64) E, Nat.mul_pow X rhiAdj E]
            calc
              (Y ^ E * (2 ^ 64) ^ E) * F
                  = (kRatALo * 2 ^ (256 * jf) * Y ^ E) * ((2 ^ 64) ^ E * kRatAHi) * (2 ^ 64) ^ E := by
                    dsimp only [F]; ac_rfl
              _ ≤ (kRatAHi * X ^ E) * (kRatCHi64 ^ E * kRatALo) * (rhiSh ^ E * 2 ^ (256 * jf)) :=
                    Nat.mul_le_mul (Nat.mul_le_mul hXYPow hCHiB) hRhiE
              _ = X ^ E * (kRatCHi64 ^ E * rhiSh ^ E) * (kRatALo * kRatAHi * 2 ^ (256 * jf)) := by ac_rfl
              _ ≤ X ^ E * (rhiAdj ^ E * (2 ^ 64) ^ E) * (kRatALo * kRatAHi * 2 ^ (256 * jf)) :=
                    Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ hAdjE)
              _ = (X ^ E * rhiAdj ^ E) * F := by dsimp only [F]; ac_rfl
          exact nat_le_of_pow_le_pow hEPos (Nat.le_of_mul_le_mul_right hSc hFPos)
        let m0_hi := (1 <<< 64) + rhiAdj
        have hm0_ge : (X + Y) * 2 ^ 64 ≤ X * m0_hi := by
          dsimp only [m0_hi]
          rw [one_shiftLeft_eq_pow2 64, Nat.add_mul, Nat.mul_add]
          exact Nat.add_le_add_left hYLinear (X * 2 ^ 64)
        rcases iterSqHi64_sound_E hEK m0_hi with ⟨drop, hDropEq, hDropGe⟩
        have hShEq : (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat + drop = cl + E * 64 :=
          toNat_add_drop_eq hShHi0 hDropEq
        change kRatSHi * (iterSqHi64 k m0_hi 64).1 ≤
               kRatSLo * (1 <<< (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat) at hm16Hi
        rw [one_shiftLeft_eq_pow2 (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat] at hm16Hi
        have hm16HiA : kRatAHi * (iterSqHi64 k m0_hi 64).1 ≤
            kRatALo * 2 ^ (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat := by
          have hScS : (kRatAHi * (iterSqHi64 k m0_hi 64).1) * (kRatSLo * kRatSHi) ≤
              (kRatALo * 2 ^ (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat) * (kRatSLo * kRatSHi) := by
            calc
              (kRatAHi * (iterSqHi64 k m0_hi 64).1) * (kRatSLo * kRatSHi)
                  = (kRatSLo * kRatAHi) * (kRatSHi * (iterSqHi64 k m0_hi 64).1) := by ac_rfl
              _ ≤ (kRatSHi * kRatALo) * (kRatSLo * 2 ^ (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat) :=
                    Nat.mul_le_mul ratSLo_AHi_le_ratSHi_ALo hm16Hi
              _ = (kRatALo * 2 ^ (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat) * (kRatSLo * kRatSHi) := by
                    ac_rfl
          exact Nat.le_of_mul_le_mul_right hScS (Nat.mul_pos kRatSLo_pos kRatSHi_pos)
        have hM0Bound : kRatAHi * m0_hi ^ E ≤ kRatALo * 2 ^ cl * (2 ^ 64) ^ E := by
          calc
            kRatAHi * m0_hi ^ E
                ≤ kRatAHi * ((iterSqHi64 k m0_hi 64).1 * 2 ^ drop) := Nat.mul_le_mul_left _ hDropGe
            _ = (kRatAHi * (iterSqHi64 k m0_hi 64).1) * 2 ^ drop := by ac_rfl
            _ ≤ (kRatALo * 2 ^ (Int.ofNat cl + (iterSqHi64 k m0_hi 64).2).toNat) * 2 ^ drop :=
                  Nat.mul_le_mul_right _ hm16HiA
            _ = kRatALo * 2 ^ (cl + E * 64) := by
                  rw [Nat.mul_assoc, ← Nat.pow_add, hShEq]
            _ = kRatALo * 2 ^ cl * (2 ^ 64) ^ E := by
                  rw [← pow_add_powE E cl 64]; ac_rfl
        let G := kRatAHi * (2 ^ 64) ^ E
        have hGPos : 0 < G := Nat.mul_pos kRatAHi_pos (Nat.pow_pos (Nat.pow_pos (by decide)))
        have hFinalE : (X + Y) ^ E * G ≤ Z ^ E * G := by
          calc
            (X + Y) ^ E * G
                = kRatAHi * ((X + Y) * 2 ^ 64) ^ E := by
                  dsimp only [G]; rw [Nat.mul_pow (X + Y) (2 ^ 64) E]; ac_rfl
            _ ≤ kRatAHi * (X * m0_hi) ^ E := Nat.mul_le_mul_left _ (nat_pow_mono_le hm0_ge E)
            _ = X ^ E * (kRatAHi * m0_hi ^ E) := by rw [Nat.mul_pow X m0_hi E]; ac_rfl
            _ ≤ X ^ E * (kRatALo * 2 ^ cl * (2 ^ 64) ^ E) := Nat.mul_le_mul_left _ hM0Bound
            _ = (kRatALo * 2 ^ cl * X ^ E) * (2 ^ 64) ^ E := by ac_rfl
            _ ≤ (kRatAHi * Z ^ E) * (2 ^ 64) ^ E := Nat.mul_le_mul_right _ hXZPow
            _ = Z ^ E * G := by dsimp only [G]; ac_rfl
        exact nat_le_of_pow_le_pow hEPos (Nat.le_of_mul_le_mul_right hFinalE hGPos)
    · have hCorr1 : corrHi = 1 := by dsimp only [corrHi]; simp [hjf8192]
      have hc1 : c = hi + 1 := by dsimp only [c]; rw [hCorr1]
      have hGapGe : E * 32 + 256 ≤ gap := by
        rw [hEVal]
        have : 8193 ≤ gap / 256 := by dsimp only [jf] at hjf8192; omega
        omega
      have hPowGap : (2 ^ 32) ^ E * 2 ^ 256 ≤ 2 ^ gap :=
        pow2_powE_mul_le hGapGe
      have hRelLoHi := (canonical_rel_powE hEK hEVal hRoots lo hi hLe).1
      have hXYPow : kRatALo * ((2 ^ 32) ^ E * 2 ^ 256) * Y ^ E ≤ kRatAHi * X ^ E := by
        calc
          kRatALo * ((2 ^ 32) ^ E * 2 ^ 256) * Y ^ E
              ≤ kRatALo * 2 ^ gap * Y ^ E :=
                Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ hPowGap)
          _ = (kRatALo * 2 ^ gap * (s.num lo * s.den hi) ^ E) * (s.den c) ^ E := by
                dsimp only [Y]; simp only [Nat.mul_pow]; ac_rfl
          _ ≤ (kRatAHi * (s.num hi * s.den lo) ^ E) * (s.den c) ^ E :=
                Nat.mul_le_mul_right _ hRelLoHi
          _ = kRatAHi * X ^ E := by dsimp only [X]; simp only [Nat.mul_pow]; ac_rfl
      have h2_32 : kMul32 * Y ≤ X := by
        have hE_cmp : (kMul32 * Y) ^ E * kRatAHi ≤ X ^ E * kRatAHi := by
          calc
            (kMul32 * Y) ^ E * kRatAHi
                = kRatAHi * ((2 ^ 32) ^ E * Y ^ E) := by
                  rw [Nat.mul_pow kMul32 Y E, kMul32_eq]; ac_rfl
            _ ≤ (kRatALo * 2 ^ 256) * ((2 ^ 32) ^ E * Y ^ E) :=
                  Nat.mul_le_mul_right _ ratAHi_le_ratALo_256
            _ = kRatALo * ((2 ^ 32) ^ E * 2 ^ 256) * Y ^ E := by ac_rfl
            _ ≤ kRatAHi * X ^ E := hXYPow
            _ = X ^ E * kRatAHi := Nat.mul_comm _ _
        exact nat_le_of_pow_le_pow hEPos (Nat.le_of_mul_le_mul_right hE_cmp kRatAHi_pos)
      have hStepZ : (kMul32 + 1) * X ≤ kMul32 * Z := by
        have hStep := canonical_step_growth hi
        dsimp only [X, Z]
        rw [hc1]
        calc
          (kMul32 + 1) * (s.num hi * (s.den lo * s.den (hi + 1)))
              = ((kMul32 + 1) * (s.num hi * s.den (hi + 1))) * s.den lo := by ac_rfl
          _ ≤ (kMul32 * (s.num (hi + 1) * s.den hi)) * s.den lo := Nat.mul_le_mul_right _ hStep
          _ = kMul32 * (s.num (hi + 1) * (s.den hi * s.den lo)) := by ac_rfl
      have hMul32 : kMul32 * (X + Y) ≤ kMul32 * Z := by
        calc
          kMul32 * (X + Y) = kMul32 * X + kMul32 * Y := Nat.mul_add _ _ _
          _ ≤ kMul32 * X + X := Nat.add_le_add_left h2_32 _
          _ = (kMul32 + 1) * X := by rw [Nat.add_mul, Nat.one_mul]
          _ ≤ kMul32 * Z := hStepZ
      exact Nat.le_of_mul_le_mul_left hMul32 kMul32_pos
  · -- Lower logadd enclosure
    intro hi lo hLe
    dsimp only
    let gap := (hi - lo).toNat
    let jc := (gap + 255) / 256
    let corrLo : Int := if jc ≤ 8192 then Int.ofNat (kLogAddFloorQ16 jc) else 0
    let c := hi + corrLo
    unfold q16RatLeAdd
    let X := s.num hi * (s.den lo * s.den c)
    let Y := s.num lo * (s.den hi * s.den c)
    let Z := s.num c * (s.den hi * s.den lo)
    have hRhsEq : (s.num hi * s.den lo + s.num lo * s.den hi) * s.den c = X + Y := by
      dsimp only [X, Y]; rw [Nat.add_mul]; ac_rfl
    rw [hRhsEq]
    change Z ≤ X + Y
    by_cases hjc8192 : jc ≤ 8192
    · by_cases hjc0 : jc = 0
      · have hGap0 : gap = 0 := by dsimp only [jc] at hjc0; omega
        have hLoEqHi : lo = hi := by dsimp only [gap] at hGap0; omega
        have hCorr65 : corrLo = Int.ofNat 1 * 65536 := by
          dsimp only [corrLo]; simp [hjc0]; rfl
        have hcEq : c = hi + Int.ofNat 1 * 65536 := by dsimp only [c]; rw [hCorr65]
        have hOct := canonical_octave_shift 1 hi
        rw [← hcEq, Nat.pow_one] at hOct
        have hYX : Y = X := by dsimp only [X, Y]; rw [hLoEqHi]
        rw [hYX]
        dsimp only [Z, X]
        rw [hLoEqHi]
        have hEqZ : s.num c * (s.den hi * s.den hi) =
            s.num hi * (s.den hi * s.den c) + s.num hi * (s.den hi * s.den c) := by
          calc
            s.num c * (s.den hi * s.den hi)
                = (s.num c * s.den hi) * s.den hi := by ac_rfl
            _ = (2 * s.num hi * s.den c) * s.den hi := by rw [← hOct]
            _ = s.num hi * (s.den hi * s.den c) + s.num hi * (s.den hi * s.den c) := by
                  rw [Nat.two_mul, Nat.add_mul, Nat.add_mul]; ac_rfl
        rw [hEqZ]
        exact Nat.le_refl _
      · have hFlPos : corrLo = Int.ofNat (kLogAddFloorQ16 jc) := by
          dsimp only [corrLo]; simp [hjc8192]
        let fl := kLogAddFloorQ16 jc
        have hGapLeJc : gap ≤ 256 * jc := gap_le_mul_ceil256 gap
        have hRelLoHi := (canonical_rel_powE hEK hEVal hRoots lo hi hLe).2
        have hXYPow : kRatALo * X ^ E ≤ kRatAHi * 2 ^ (256 * jc) * Y ^ E := by
          calc
            kRatALo * X ^ E
                = (kRatALo * (s.num hi * s.den lo) ^ E) * (s.den c) ^ E := by
                  dsimp only [X]; simp only [Nat.mul_pow]; ac_rfl
            _ ≤ (kRatAHi * 2 ^ gap * (s.num lo * s.den hi) ^ E) * (s.den c) ^ E :=
                  Nat.mul_le_mul_right _ hRelLoHi
            _ = kRatAHi * 2 ^ gap * Y ^ E := by dsimp only [Y]; simp only [Nat.mul_pow]; ac_rfl
            _ ≤ kRatAHi * 2 ^ (256 * jc) * Y ^ E :=
                  Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ (Nat.pow_le_pow_right (by decide) hGapLeJc))
        have hcGe : hi ≤ c := by dsimp only [c]; rw [hFlPos]; simp only [Int.ofNat_eq_natCast]; omega
        have hcDiff : (c - hi).toNat = fl := by dsimp only [c, fl]; rw [hFlPos]; simp only [Int.ofNat_eq_natCast]; omega
        have hRelHiC := (canonical_rel_powE hEK hEVal hRoots hi c hcGe).2
        change kRatALo * (s.num c * s.den hi) ^ E ≤
               kRatAHi * 2 ^ (c - hi).toNat * (s.num hi * s.den c) ^ E at hRelHiC
        rw [hcDiff] at hRelHiC
        have hZXPow : kRatALo * Z ^ E ≤ kRatAHi * 2 ^ fl * X ^ E := by
          calc
            kRatALo * Z ^ E
                = (kRatALo * (s.num c * s.den hi) ^ E) * (s.den lo) ^ E := by
                  dsimp only [Z]; simp only [Nat.mul_pow]; ac_rfl
            _ ≤ (kRatAHi * 2 ^ fl * (s.num hi * s.den c) ^ E) * (s.den lo) ^ E :=
                  Nat.mul_le_mul_right _ hRelHiC
            _ = kRatAHi * 2 ^ fl * X ^ E := by dsimp only [X]; simp only [Nat.mul_pow]; ac_rfl
        have hjchk := hCertAll jc hjc8192
        unfold checkOneRatLogAddJK at hjchk
        have hbeq0 : (jc == 0) = false := beq_false_of_ne hjc0
        have hgt : decide (8192 < jc) = false := decide_eq_false (by omega)
        simp only [hbeq0, hgt, Bool.false_eq_true, ↓reduceIte, Bool.and_eq_true,
                   decide_eq_true_eq] at hjchk
        rcases hjchk with ⟨⟨hShLo0, hm16Lo⟩, _⟩
        let qDiv := jc / 256
        let rem := jc % 256
        have hjcSplit : jc = 256 * qDiv + rem := (Nat.div_add_mod jc 256).symm
        have hremLt : rem < 256 := Nat.mod_lt jc (by decide)
        have hRoot := checkOneRoot256_all rem hremLt
        unfold checkOneRoot256 at hRoot
        simp only [Bool.and_eq_true, decide_eq_true_eq] at hRoot
        rcases hRoot with ⟨hRootLo, _⟩
        rw [Nat.shiftLeft_eq, one_shiftLeft_eq_pow2, pow256Fast_eq_pow] at hRootLo
        let rlo := natTreeGetAt 8 kLogAddRootLo64Tree rem
        let rloSh := rlo >>> qDiv
        have hrloSh_le : rloSh * 2 ^ qDiv ≤ rlo := by
          dsimp only [rloSh]
          rw [Nat.shiftRight_eq_div_pow]
          exact Nat.div_mul_le_self rlo (2 ^ qDiv)
        have hRloE : rloSh ^ E * 2 ^ (256 * jc) ≤ (2 ^ 64) ^ E := by
          have h256 : rloSh ^ 256 * 2 ^ jc ≤ 2 ^ (256 * 64) := by
            calc
              rloSh ^ 256 * 2 ^ jc
                  = (rloSh * 2 ^ qDiv) ^ 256 * 2 ^ rem := by
                    rw [hjcSplit, Nat.pow_add, Nat.mul_pow, ← Nat.pow_mul]; ac_rfl
              _ ≤ rlo ^ 256 * 2 ^ rem :=
                    Nat.mul_le_mul_right _ (nat_pow_mono_le hrloSh_le 256)
              _ ≤ 2 ^ (256 * 64) := hRootLo
          have hK := nat_pow_mono_le h256 K2
          rw [pow_256_j_K2_to_powE hE256 hK2 rloSh jc, pow_16384_K2_to_powE hE256] at hK
          exact hK
        let rloAdj := (kRatCLo64 * rloSh) >>> 64
        have hAdjLe : rloAdj * 2 ^ 64 ≤ kRatCLo64 * rloSh := by
          dsimp only [rloAdj]
          rw [Nat.shiftRight_eq_div_pow]
          exact Nat.div_mul_le_self (kRatCLo64 * rloSh) (2 ^ 64)
        have hAdjE : rloAdj ^ E * (2 ^ 64) ^ E ≤ kRatCLo64 ^ E * rloSh ^ E := by
          rw [← Nat.mul_pow rloAdj (2 ^ 64) E, ← Nat.mul_pow kRatCLo64 rloSh E]
          exact nat_pow_mono_le hAdjLe E
        have hXLinear : X * rloAdj ≤ Y * 2 ^ 64 := by
          let F := kRatALo * kRatAHi * 2 ^ (256 * jc) * (2 ^ 64) ^ E
          have hFPos : 0 < F :=
            Nat.mul_pos (Nat.mul_pos (Nat.mul_pos kRatALo_pos kRatAHi_pos) (Nat.pow_pos (by decide)))
                        (Nat.pow_pos (Nat.pow_pos (by decide)))
          have hSc : (X * rloAdj) ^ E * F ≤ (Y * 2 ^ 64) ^ E * F := by
            rw [Nat.mul_pow X rloAdj E, Nat.mul_pow Y (2 ^ 64) E]
            calc
              (X ^ E * rloAdj ^ E) * F
                  = X ^ E * (rloAdj ^ E * (2 ^ 64) ^ E) * (kRatALo * kRatAHi * 2 ^ (256 * jc)) := by
                    dsimp only [F]; ac_rfl
              _ ≤ X ^ E * (kRatCLo64 ^ E * rloSh ^ E) * (kRatALo * kRatAHi * 2 ^ (256 * jc)) :=
                    Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ hAdjE)
              _ = (kRatALo * X ^ E) * (kRatCLo64 ^ E * kRatAHi) * rloSh ^ E * 2 ^ (256 * jc) := by ac_rfl
              _ ≤ (kRatAHi * 2 ^ (256 * jc) * Y ^ E) * ((2 ^ 64) ^ E * kRatALo) * rloSh ^ E * 2 ^ (256 * jc) :=
                    Nat.mul_le_mul_right _ (Nat.mul_le_mul_right _ (Nat.mul_le_mul hXYPow hCLoB))
              _ = Y ^ E * (rloSh ^ E * 2 ^ (256 * jc)) * (kRatALo * kRatAHi * 2 ^ (256 * jc) * (2 ^ 64) ^ E) := by
                    ac_rfl
              _ ≤ Y ^ E * (2 ^ 64) ^ E * (kRatALo * kRatAHi * 2 ^ (256 * jc) * (2 ^ 64) ^ E) :=
                    Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ hRloE)
              _ = (Y ^ E * (2 ^ 64) ^ E) * F := rfl
          exact nat_le_of_pow_le_pow hEPos (Nat.le_of_mul_le_mul_right hSc hFPos)
        let m0_lo := (1 <<< 64) + rloAdj
        have hm0_le : X * m0_lo ≤ (X + Y) * 2 ^ 64 := by
          dsimp only [m0_lo]
          rw [one_shiftLeft_eq_pow2 64, Nat.mul_add, Nat.add_mul]
          exact Nat.add_le_add_left hXLinear (X * 2 ^ 64)
        rcases iterSqLo64_sound_E hEK m0_lo with ⟨drop, hDropEq, hDropLe⟩
        have hShEq : (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat + drop = fl + E * 64 :=
          toNat_add_drop_eq hShLo0 hDropEq
        change kRatSHi * (1 <<< (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat) ≤
               kRatSLo * (iterSqLo64 k m0_lo 64).1 at hm16Lo
        rw [one_shiftLeft_eq_pow2 (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat] at hm16Lo
        have hm16LoA : kRatAHi * 2 ^ (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat ≤
            kRatALo * (iterSqLo64 k m0_lo 64).1 := by
          have hScS : (kRatAHi * 2 ^ (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat) * (kRatSLo * kRatSHi) ≤
              (kRatALo * (iterSqLo64 k m0_lo 64).1) * (kRatSLo * kRatSHi) := by
            calc
              (kRatAHi * 2 ^ (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat) * (kRatSLo * kRatSHi)
                  = (kRatSLo * kRatAHi) * (kRatSHi * 2 ^ (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat) := by
                    ac_rfl
              _ ≤ (kRatSHi * kRatALo) * (kRatSLo * (iterSqLo64 k m0_lo 64).1) :=
                    Nat.mul_le_mul ratSLo_AHi_le_ratSHi_ALo hm16Lo
              _ = (kRatALo * (iterSqLo64 k m0_lo 64).1) * (kRatSLo * kRatSHi) := by ac_rfl
          exact Nat.le_of_mul_le_mul_right hScS (Nat.mul_pos kRatSLo_pos kRatSHi_pos)
        have hM0Bound : kRatAHi * 2 ^ fl * (2 ^ 64) ^ E ≤ kRatALo * m0_lo ^ E := by
          calc
            kRatAHi * 2 ^ fl * (2 ^ 64) ^ E
                = kRatAHi * 2 ^ (fl + E * 64) := by
                  rw [← pow_add_powE E fl 64]; ac_rfl
            _ = (kRatAHi * 2 ^ (Int.ofNat fl + (iterSqLo64 k m0_lo 64).2).toNat) * 2 ^ drop := by
                  rw [← hShEq, Nat.pow_add]; ac_rfl
            _ ≤ (kRatALo * (iterSqLo64 k m0_lo 64).1) * 2 ^ drop := Nat.mul_le_mul_right _ hm16LoA
            _ = kRatALo * ((iterSqLo64 k m0_lo 64).1 * 2 ^ drop) := by ac_rfl
            _ ≤ kRatALo * m0_lo ^ E := Nat.mul_le_mul_left _ hDropLe
        let G := kRatALo * (2 ^ 64) ^ E
        have hGPos : 0 < G := Nat.mul_pos kRatALo_pos (Nat.pow_pos (Nat.pow_pos (by decide)))
        have hFinalE : Z ^ E * G ≤ (X + Y) ^ E * G := by
          calc
            Z ^ E * G
                = (kRatALo * Z ^ E) * (2 ^ 64) ^ E := by dsimp only [G]; ac_rfl
            _ ≤ (kRatAHi * 2 ^ fl * X ^ E) * (2 ^ 64) ^ E := Nat.mul_le_mul_right _ hZXPow
            _ = X ^ E * (kRatAHi * 2 ^ fl * (2 ^ 64) ^ E) := by ac_rfl
            _ ≤ X ^ E * (kRatALo * m0_lo ^ E) := Nat.mul_le_mul_left _ hM0Bound
            _ = kRatALo * (X * m0_lo) ^ E := by rw [Nat.mul_pow X m0_lo E]; ac_rfl
            _ ≤ kRatALo * ((X + Y) * 2 ^ 64) ^ E := Nat.mul_le_mul_left _ (nat_pow_mono_le hm0_le E)
            _ = (X + Y) ^ E * G := by
                  dsimp only [G]; rw [Nat.mul_pow (X + Y) (2 ^ 64) E]; ac_rfl
        exact nat_le_of_pow_le_pow hEPos (Nat.le_of_mul_le_mul_right hFinalE hGPos)
    · have hCorr0 : corrLo = 0 := by dsimp only [corrLo]; simp [hjc8192]
      have hc0 : c = hi := by dsimp only [c]; rw [hCorr0, Int.add_zero]
      have hZX : Z = X := by
        dsimp only [Z, X]
        rw [hc0]
        ac_rfl
      rw [hZX]
      exact Nat.le_add_right X Y
  · intro b q
    exact Nat.le_of_eq (canonical_octave_shift b q)

/-- Kernel-checked proof that `canonicalQ16RatScale` satisfies `ValidQ16RatLogAddScale`
    against the pinned 8,193-entry `kLogAddFloorQ16` / `kLogAddCeilQ16` tables (`Rank 3`). -/
theorem validQ16RatLogAddScale_canonical : ValidQ16RatLogAddScale canonicalQ16RatScale := by
  have hRoots : ∀ b < 16, checkOneDyadicRootSqK 16 b = true := by
    intro b hb
    have hAll := cert_ratRoots16
    rw [List.all_eq_true] at hAll
    exact hAll b (List.mem_range.mpr hb)
  have hCLo := cert_ratCLo
  unfold checkRatCLo at hCLo
  dsimp only at hCLo
  simp only [Bool.and_eq_true, decide_eq_true_eq] at hCLo
  rcases hCLo with ⟨hCLoSh, hCLoLe⟩
  rw [pow16Fast_eq_pow, pow16Fast_eq_pow, kRatBFac16_lo, kRatBFac16_hi] at hCLoLe
  have hCHi := cert_ratCHi
  unfold checkRatCHi at hCHi
  dsimp only at hCHi
  simp only [Bool.and_eq_true, decide_eq_true_eq] at hCHi
  rcases hCHi with ⟨hCHiSh, hCHiLe⟩
  rw [pow16Fast_eq_pow, pow16Fast_eq_pow, kRatBFac16_lo, kRatBFac16_hi] at hCHiLe
  exact validQ16RatLogAddScale_canonical_core 16 65536 256
    rfl rfl (by decide) rfl rfl
    hRoots hCLoSh hCLoLe hCHiSh hCHiLe checkOneRatLogAddJ_all

/-! ### Theorem 33: `lse_fold_sound` -/

private theorem logadd_rat_step_encloses (s : Q16RatScale) (hScale : ValidQ16RatLogAddScale s)
    (unitDen w1 w2 : Nat) (lo1 hi1 lo2 hi2 : Option Int)
    (h1 : q16RatMassEnclosed s unitDen w1 lo1 hi1)
    (h2 : q16RatMassEnclosed s unitDen w2 lo2 hi2) :
    q16RatMassEnclosed s unitDen (w1 + w2)
      (logaddLoWith kLogAddFloorQ16 lo1 lo2)
      (logaddHiWith kLogAddCeilQ16 hi1 hi2) := by
  rcases h1 with ⟨hUnit, hLo1, hHi1⟩
  rcases h2 with ⟨_, hLo2, hHi2⟩
  refine ⟨hUnit, ?_, ?_⟩
  · cases lo1 with
    | none =>
      cases lo2 with
      | none => trivial
      | some y =>
        dsimp only [logaddLoWith]
        calc
          s.num y * unitDen ≤ w2 * s.den y := hLo2
          _ ≤ (w1 + w2) * s.den y := Nat.mul_le_mul_right _ (Nat.le_add_left w2 w1)
    | some x =>
      cases lo2 with
      | none =>
        dsimp only [logaddLoWith]
        calc
          s.num x * unitDen ≤ w1 * s.den x := hLo1
          _ ≤ (w1 + w2) * s.den x := Nat.mul_le_mul_right _ (Nat.le_add_right w1 w2)
      | some y =>
        dsimp only [logaddLoWith] at hLo1 hLo2 ⊢
        let Dxy := s.den x * s.den y
        have hDxyPos : 0 < Dxy := Nat.mul_pos (s.den_pos x) (s.den_pos y)
        by_cases hyx : y ≤ x
        · simp only [hyx, ↓reduceIte]
          let c := x + (if ((x - y).toNat + 255) / 256 ≤ 8192 then
                          Int.ofNat (kLogAddFloorQ16 (((x - y).toNat + 255) / 256)) else 0)
          have hStep : q16RatLeAdd s c x y := hScale.2.2.1 x y hyx
          unfold q16RatLeAdd at hStep
          have hSc : (s.num c * unitDen) * Dxy ≤ ((w1 + w2) * s.den c) * Dxy := by
            calc
              (s.num c * unitDen) * Dxy
                  = (s.num c * (s.den x * s.den y)) * unitDen := by dsimp only [Dxy]; ac_rfl
              _ ≤ ((s.num x * s.den y + s.num y * s.den x) * s.den c) * unitDen :=
                    Nat.mul_le_mul_right unitDen hStep
              _ = ((s.num x * unitDen) * s.den y + (s.num y * unitDen) * s.den x) * s.den c := by
                    simp only [Nat.add_mul]; congr 1 <;> ac_rfl
              _ ≤ ((w1 * s.den x) * s.den y + (w2 * s.den y) * s.den x) * s.den c :=
                    Nat.mul_le_mul_right _ (Nat.add_le_add (Nat.mul_le_mul_right _ hLo1)
                                                           (Nat.mul_le_mul_right _ hLo2))
              _ = ((w1 + w2) * s.den c) * Dxy := by
                    dsimp only [Dxy]; simp only [Nat.add_mul]; congr 1 <;> ac_rfl
          exact Nat.le_of_mul_le_mul_right hSc hDxyPos
        · simp only [hyx, ↓reduceIte]
          have hxy : x ≤ y := by omega
          let c := y + (if ((y - x).toNat + 255) / 256 ≤ 8192 then
                          Int.ofNat (kLogAddFloorQ16 (((y - x).toNat + 255) / 256)) else 0)
          have hStep : q16RatLeAdd s c y x := hScale.2.2.1 y x hxy
          unfold q16RatLeAdd at hStep
          have hDyxPos : 0 < s.den y * s.den x := Nat.mul_pos (s.den_pos y) (s.den_pos x)
          have hSc : (s.num c * unitDen) * (s.den y * s.den x) ≤ ((w1 + w2) * s.den c) * (s.den y * s.den x) := by
            calc
              (s.num c * unitDen) * (s.den y * s.den x)
                  = (s.num c * (s.den y * s.den x)) * unitDen := by ac_rfl
              _ ≤ ((s.num y * s.den x + s.num x * s.den y) * s.den c) * unitDen :=
                    Nat.mul_le_mul_right unitDen hStep
              _ = ((s.num y * unitDen) * s.den x + (s.num x * unitDen) * s.den y) * s.den c := by
                    simp only [Nat.add_mul]; congr 1 <;> ac_rfl
              _ ≤ ((w2 * s.den y) * s.den x + (w1 * s.den x) * s.den y) * s.den c :=
                    Nat.mul_le_mul_right _ (Nat.add_le_add (Nat.mul_le_mul_right _ hLo2)
                                                           (Nat.mul_le_mul_right _ hLo1))
              _ = ((w1 + w2) * s.den c) * (s.den y * s.den x) := by
                    rw [Nat.add_comm w1 w2]; simp only [Nat.add_mul]; congr 1 <;> ac_rfl
          exact Nat.le_of_mul_le_mul_right hSc hDyxPos
  · cases hi1 with
    | none =>
      subst hHi1
      cases hi2 with
      | none => subst hHi2; rfl
      | some y =>
        dsimp only [logaddHiWith]
        simpa using hHi2
    | some x =>
      cases hi2 with
      | none =>
        subst hHi2
        dsimp only [logaddHiWith]
        simpa using hHi1
      | some y =>
        dsimp only [logaddHiWith] at hHi1 hHi2 ⊢
        by_cases hyx : y ≤ x
        · simp only [hyx, ↓reduceIte]
          let c := x + (if (x - y).toNat / 256 ≤ 8192 then
                          Int.ofNat (kLogAddCeilQ16 ((x - y).toNat / 256)) else 1)
          have hStep : q16RatAddLe s x y c := hScale.2.1 x y hyx
          unfold q16RatAddLe at hStep
          have hDxyPos : 0 < s.den x * s.den y := Nat.mul_pos (s.den_pos x) (s.den_pos y)
          have hSc : ((w1 + w2) * s.den c) * (s.den x * s.den y) ≤
              (s.num c * unitDen) * (s.den x * s.den y) := by
            calc
              ((w1 + w2) * s.den c) * (s.den x * s.den y)
                  = ((w1 * s.den x) * s.den y + (w2 * s.den y) * s.den x) * s.den c := by
                    simp only [Nat.add_mul]; congr 1 <;> ac_rfl
              _ ≤ ((s.num x * unitDen) * s.den y + (s.num y * unitDen) * s.den x) * s.den c :=
                    Nat.mul_le_mul_right _ (Nat.add_le_add (Nat.mul_le_mul_right _ hHi1)
                                                           (Nat.mul_le_mul_right _ hHi2))
              _ = ((s.num x * s.den y + s.num y * s.den x) * s.den c) * unitDen := by
                    simp only [Nat.add_mul]; congr 1 <;> ac_rfl
              _ ≤ (s.num c * (s.den x * s.den y)) * unitDen :=
                    Nat.mul_le_mul_right unitDen hStep
              _ = (s.num c * unitDen) * (s.den x * s.den y) := by ac_rfl
          exact Nat.le_of_mul_le_mul_right hSc hDxyPos
        · simp only [hyx, ↓reduceIte]
          have hxy : x ≤ y := by omega
          let c := y + (if (y - x).toNat / 256 ≤ 8192 then
                          Int.ofNat (kLogAddCeilQ16 ((y - x).toNat / 256)) else 1)
          have hStep : q16RatAddLe s y x c := hScale.2.1 y x hxy
          unfold q16RatAddLe at hStep
          have hDyxPos : 0 < s.den y * s.den x := Nat.mul_pos (s.den_pos y) (s.den_pos x)
          have hSc : ((w1 + w2) * s.den c) * (s.den y * s.den x) ≤
              (s.num c * unitDen) * (s.den y * s.den x) := by
            calc
              ((w1 + w2) * s.den c) * (s.den y * s.den x)
                  = ((w2 * s.den y) * s.den x + (w1 * s.den x) * s.den y) * s.den c := by
                    rw [Nat.add_comm w1 w2]; simp only [Nat.add_mul]; congr 1 <;> ac_rfl
              _ ≤ ((s.num y * unitDen) * s.den x + (s.num x * unitDen) * s.den y) * s.den c :=
                    Nat.mul_le_mul_right _ (Nat.add_le_add (Nat.mul_le_mul_right _ hHi2)
                                                           (Nat.mul_le_mul_right _ hHi1))
              _ = ((s.num y * s.den x + s.num x * s.den y) * s.den c) * unitDen := by
                    simp only [Nat.add_mul]; congr 1 <;> ac_rfl
              _ ≤ (s.num c * (s.den y * s.den x)) * unitDen :=
                    Nat.mul_le_mul_right unitDen hStep
              _ = (s.num c * unitDen) * (s.den y * s.den x) := by ac_rfl
          exact Nat.le_of_mul_le_mul_right hSc hDyxPos

private theorem lse_fold_sound_univ
    (s : Q16RatScale)
    (hScale : ValidQ16RatLogAddScale s)
    (unitDen : Nat)
    (hUnit : 0 < unitDen)
    (items : List (Nat × Option Int × Option Int))
    (hItems : ∀ item ∈ items, q16RatMassEnclosed s unitDen item.1 item.2.1 item.2.2) :
    let totalWeight := items.foldl (fun acc item => acc + item.1) 0
    let foldLo := lseFoldLoWith kLogAddFloorQ16 (items.map (fun item => item.2.1))
    let foldHi := lseFoldHiWith kLogAddCeilQ16 (items.map (fun item => item.2.2))
    q16RatMassEnclosed s unitDen totalWeight foldLo foldHi ∧
    lseFoldLoWith kLogAddFloorQ16 [] = none ∧
    lseFoldHiWith kLogAddCeilQ16 [] = none := by
  dsimp only
  refine ⟨?_, rfl, rfl⟩
  unfold lseFoldLoWith lseFoldHiWith
  have hgen : ∀ (xs : List (Nat × Option Int × Option Int))
      (accW : Nat) (accLo accHi : Option Int),
      q16RatMassEnclosed s unitDen accW accLo accHi →
      (∀ it ∈ xs, q16RatMassEnclosed s unitDen it.1 it.2.1 it.2.2) →
      q16RatMassEnclosed s unitDen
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
      have hHd : q16RatMassEnclosed s unitDen hd.1 hd.2.1 hd.2.2 := hAll hd List.mem_cons_self
      have hStep := logadd_rat_step_encloses s hScale unitDen accW hd.1 accLo accHi hd.2.1 hd.2.2 hAcc hHd
      exact ih (accW + hd.1)
        (logaddLoWith kLogAddFloorQ16 accLo hd.2.1)
        (logaddHiWith kLogAddCeilQ16 accHi hd.2.2)
        hStep
        (fun it hit => hAll it (List.mem_cons_of_mem hd hit))
  exact hgen items 0 none none ⟨hUnit, trivial, rfl⟩ hItems

/-- Theorem 33 (`lse_fold_sound`):
    1. **Constructive Non-Vacuity Witness:** Exhibits `canonicalQ16RatScale` satisfying
       `ValidQ16RatLogAddScale` together with positive masses `w1 = 1, w2 = 1` (`unitDen = 1`)
       enclosed by `[some 0, some 0]`.
    2. **Universal Fold Soundness:** For any `s : Q16RatScale` satisfying `ValidQ16RatLogAddScale s`,
       `0 < unitDen`, and any finite list of enclosed nonnegative weights `(w_i, lo_i, hi_i)`,
       `lseFoldLoWith kLogAddFloorQ16` and `lseFoldHiWith kLogAddCeilQ16` enclose `\sum_i w_i`. -/
theorem lse_fold_sound :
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
          lseFoldHiWith kLogAddCeilQ16 [] = none) := by
  refine ⟨?_, lse_fold_sound_univ⟩
  have h0Eq := canonical_num_zero_eq_den_zero
  have hEnc1 : q16RatMassEnclosed canonicalQ16RatScale 1 1 (some 0) (some 0) := by
    unfold q16RatMassEnclosed
    dsimp only
    rw [h0Eq]
    exact ⟨Nat.zero_lt_one, by omega, by omega⟩
  have hFold2 := (lse_fold_sound_univ canonicalQ16RatScale validQ16RatLogAddScale_canonical 1 Nat.zero_lt_one
    [(1, some 0, some 0), (1, some 0, some 0)]
    (by
      intro item hMem
      simp only [List.mem_cons, List.mem_nil_iff, or_false] at hMem
      rcases hMem with rfl | rfl <;> exact hEnc1)).1
  exact ⟨canonicalQ16RatScale, 1, 1, 1, validQ16RatLogAddScale_canonical,
         Nat.zero_lt_one, Nat.zero_lt_one, hEnc1, hEnc1, hFold2⟩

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

private theorem posterior_tail_conservative_univ
    {L : Nat}
    (s : Q16RatScale)
    (hScale : ValidQ16RatLogAddScale s)
    (unitDen b nullMass omittedMass : Nat)
    (candMass : Fin L → Nat)
    (w : Fin L)
    (hUnitPos : 0 < unitDen)
    (_hPosTotal : 0 < nullMass + sumFinNat candMass + omittedMass)
    (winLo nullHi : Int)
    (rivalHi : Fin L → Option Int)
    (omittedHi : Option Int)
    (hWinLo : s.num winLo * unitDen ≤ candMass w * s.den winLo)
    (hNullHi : nullMass * s.den nullHi ≤ s.num nullHi * unitDen)
    (hRivalHi : ∀ j : Fin L, j ≠ w → q16RatMassEnclosed s unitDen (candMass j) none (rivalHi j))
    (hOmitHi : q16RatMassEnclosed s unitDen omittedMass none omittedHi) :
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
        (1 + 2 ^ b) * D_exact ≤ candMass w + D_exact) := by
  dsimp only
  let rivals := (List.finRange L).filter (· != w)
  let D_exact := nullMass + rivals.foldl (fun acc j => acc + candMass j) 0 + omittedMass
  let items : List (Nat × Option Int × Option Int) :=
    (nullMass, none, some nullHi) ::
      (rivals.map (fun j => (candMass j, none, rivalHi j)) ++ [(omittedMass, none, omittedHi)])
  have hItems : ∀ it ∈ items, q16RatMassEnclosed s unitDen it.1 it.2.1 it.2.2 := by
    intro it hit
    simp only [items, List.mem_cons, List.mem_append, List.mem_map, List.mem_nil_iff, or_false] at hit
    rcases hit with rfl | ⟨⟨j, hjMem, rfl⟩ | rfl⟩
    · exact ⟨hUnitPos, trivial, hNullHi⟩
    · have hjNe : j ≠ w := bne_iff_ne.mp (List.mem_filter.mp hjMem).2
      exact hRivalHi j hjNe
    · exact hOmitHi
  have hFold := (lse_fold_sound_univ s hScale unitDen hUnitPos items hItems).1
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
  have hDle : D_exact * s.den acc ≤ s.num acc * unitDen := hFold.2.2
  have hCross : s.num winLo * s.den acc * D_exact ≤ candMass w * s.num acc * s.den winLo := by
    have hSc : (s.num winLo * s.den acc * D_exact) * unitDen ≤
        (candMass w * s.num acc * s.den winLo) * unitDen := by
      calc
        (s.num winLo * s.den acc * D_exact) * unitDen
            = (s.num winLo * unitDen) * (D_exact * s.den acc) := by ac_rfl
        _ ≤ (candMass w * s.den winLo) * (s.num acc * unitDen) := Nat.mul_le_mul hWinLo hDle
        _ = (candMass w * s.num acc * s.den winLo) * unitDen := by ac_rfl
    exact Nat.le_of_mul_le_mul_right hSc hUnitPos
  have hOddsMono :
      (s.num winLo * s.den acc) * (candMass w + D_exact) ≤
        candMass w * (s.num winLo * s.den acc + s.num acc * s.den winLo) := by
    calc
      (s.num winLo * s.den acc) * (candMass w + D_exact)
          = (s.num winLo * s.den acc) * candMass w + s.num winLo * s.den acc * D_exact :=
            Nat.mul_add _ _ _
      _ ≤ candMass w * (s.num winLo * s.den acc) + candMass w * s.num acc * s.den winLo := by
            rw [Nat.mul_comm (s.num winLo * s.den acc) (candMass w)]
            exact Nat.add_le_add_left hCross _
      _ = candMass w * (s.num winLo * s.den acc + s.num acc * s.den winLo) := by
            rw [Nat.mul_add]; ac_rfl
  refine ⟨acc, rfl, hDle, hOddsMono, ?_⟩
  intro hThresh
  let qShift := acc + Int.ofNat b * 65536
  have hLeWin : qShift ≤ winLo := by dsimp only [qShift]; omega
  have hOct := hScale.2.2.2 b acc
  have hMono := hScale.1 qShift winLo hLeWin
  unfold q16RatLe at hMono
  have hShiftLe : 2 ^ b * s.num acc * s.den winLo ≤ s.num winLo * s.den acc := by
    have hSc : (2 ^ b * s.num acc * s.den winLo) * s.den qShift ≤
        (s.num winLo * s.den acc) * s.den qShift := by
      calc
        (2 ^ b * s.num acc * s.den winLo) * s.den qShift
            = (2 ^ b * s.num acc * s.den qShift) * s.den winLo := by ac_rfl
        _ ≤ (s.num qShift * s.den acc) * s.den winLo := Nat.mul_le_mul_right _ hOct
        _ = (s.num qShift * s.den winLo) * s.den acc := by ac_rfl
        _ ≤ (s.num winLo * s.den qShift) * s.den acc := Nat.mul_le_mul_right _ hMono
        _ = (s.num winLo * s.den acc) * s.den qShift := by ac_rfl
    exact Nat.le_of_mul_le_mul_right hSc (s.den_pos qShift)
  have hAccExact : acceptOddsBits b (candMass w) D_exact := by
    unfold acceptOddsBits
    let M := s.den acc * s.den winLo * unitDen
    have hMPos : 0 < M :=
      Nat.mul_pos (Nat.mul_pos (s.den_pos acc) (s.den_pos winLo)) hUnitPos
    have hSc : (2 ^ b * D_exact) * M ≤ candMass w * M := by
      calc
        (2 ^ b * D_exact) * M
            = 2 ^ b * (D_exact * s.den acc) * s.den winLo * unitDen := by dsimp only [M]; ac_rfl
        _ ≤ 2 ^ b * (s.num acc * unitDen) * s.den winLo * unitDen :=
              Nat.mul_le_mul_right _ (Nat.mul_le_mul_right _ (Nat.mul_le_mul_left _ hDle))
        _ = (2 ^ b * s.num acc * s.den winLo) * unitDen * unitDen := by ac_rfl
        _ ≤ (s.num winLo * s.den acc) * unitDen * unitDen :=
              Nat.mul_le_mul_right _ (Nat.mul_le_mul_right _ hShiftLe)
        _ = (s.num winLo * unitDen) * s.den acc * unitDen := by ac_rfl
        _ ≤ (candMass w * s.den winLo) * s.den acc * unitDen :=
              Nat.mul_le_mul_right _ (Nat.mul_le_mul_right _ hWinLo)
        _ = candMass w * M := by dsimp only [M]; ac_rfl
    exact Nat.le_of_mul_le_mul_right hSc hMPos
  have hErrBound : (1 + 2 ^ b) * D_exact ≤ candMass w + D_exact := by
    unfold acceptOddsBits at hAccExact
    calc
      (1 + 2 ^ b) * D_exact = D_exact + 2 ^ b * D_exact := by rw [Nat.add_mul, Nat.one_mul]
      _ ≤ D_exact + candMass w := Nat.add_le_add_left hAccExact D_exact
      _ = candMass w + D_exact := Nat.add_comm _ _
  exact ⟨hAccExact, hErrBound⟩


/-- Theorem 35 (`posterior_tail_conservative`):
    1. **Constructive Non-Vacuity Witness:** Exhibits `canonicalQ16RatScale` satisfying
       `ValidQ16RatLogAddScale` together with a concrete `L = 2` positive-mass posterior decision
       (`candMass = [4, 1], nullMass = 1, omittedMass = 0, b = 1, winLo = 131072, acc = 65536`)
       satisfying threshold acceptance `acceptOddsBits 1 4 2`.
    2. **Universal Conservative Tail & Acceptance Bound:** Across any valid `s : Q16RatScale` and
       `0 < unitDen`, the folded Q16 denominator `acc` upper-bounds `D_exact`, lower-bounds exact
       posterior odds, and guarantees `acceptOddsBits b (candMass w) D_exact` and
       `(1 + 2^b) * D_exact <= candMass w + D_exact` whenever `b * 65536 <= winLo - acc`. -/
theorem posterior_tail_conservative :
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
              (1 + 2 ^ b) * D_exact ≤ candMass w + D_exact)) := by
  refine ⟨?_, @posterior_tail_conservative_univ⟩
  let cm : Fin 2 → Nat := fun j => if j.val == 0 then 4 else 1
  let w0 : Fin 2 := ⟨0, by decide⟩
  have h0Eq := canonical_num_zero_eq_den_zero
  have hWin2 : canonicalQ16RatScale.num 131072 * 1 ≤ cm w0 * canonicalQ16RatScale.den 131072 := by
    have hOct2 := canonical_octave_shift 2 0
    simp only [Int.zero_add] at hOct2
    have h131 : (Int.ofNat 2 * 65536 : Int) = 131072 := rfl
    rw [h131] at hOct2
    have hCm0 : cm w0 = 4 := rfl
    rw [hCm0, h0Eq] at *
    have hDenPos := canonicalQ16RatScale.den_pos 0
    have hEq4 : canonicalQ16RatScale.num 131072 = 4 * canonicalQ16RatScale.den 131072 := by
      have hSc : canonicalQ16RatScale.num 131072 * canonicalQ16RatScale.den 0 =
          (4 * canonicalQ16RatScale.den 131072) * canonicalQ16RatScale.den 0 := by
        rw [← hOct2]
        have : (2 : Nat) ^ 2 = 4 := rfl
        rw [this]
        ac_rfl
      exact Nat.eq_of_mul_eq_mul_right hDenPos hSc
    omega
  have hNull : 1 * canonicalQ16RatScale.den 0 ≤ canonicalQ16RatScale.num 0 * 1 := by omega
  have hRiv : ∀ j : Fin 2, j ≠ w0 → q16RatMassEnclosed canonicalQ16RatScale 1 (cm j) none (some 0) := by
    intro j hjNe
    have hj1 : j.val = 1 := by
      have : j.val < 2 := j.isLt
      have : j.val ≠ 0 := fun h => hjNe (Fin.ext h)
      omega
    have hCm1 : cm j = 1 := by dsimp only [cm]; rw [hj1]; rfl
    rw [hCm1]
    exact ⟨Nat.zero_lt_one, trivial, hNull⟩
  have hOmit : q16RatMassEnclosed canonicalQ16RatScale 1 0 none none := ⟨Nat.zero_lt_one, trivial, rfl⟩
  have hPosTot : 0 < 1 + sumFinNat cm + 0 := by decide
  rcases posterior_tail_conservative_univ canonicalQ16RatScale validQ16RatLogAddScale_canonical
      1 1 1 0 cm w0 Nat.zero_lt_one hPosTot 131072 0 (fun _ => some 0) none
      hWin2 hNull hRiv hOmit with ⟨acc, hFoldAcc, hDle, _, hImp⟩
  have hRivals : ((List.finRange 2).filter (· != w0)).map (fun _ : Fin 2 => (some 0 : Option Int)) = [some 0] := rfl
  rw [hRivals] at hFoldAcc
  dsimp only [List.cons_append, List.nil_append] at hFoldAcc
  have hAccVal : acc = 65536 := by
    have hEval : lseFoldHiWith kLogAddCeilQ16 [some 0, some 0, none] = some 65536 := rfl
    rw [hEval] at hFoldAcc
    injection hFoldAcc with hEq
    exact hEq.symm
  have hDExact2 : (1 + ((List.finRange 2).filter (· != w0)).foldl (fun a j => a + cm j) 0 + 0) = 2 := rfl
  rw [hDExact2] at hDle hImp
  have hCm0 : cm w0 = 4 := rfl
  rw [hCm0] at hImp
  have hTh : Int.ofNat 1 * 65536 ≤ (131072 : Int) - acc := by
    rw [hAccVal]; decide
  exact ⟨canonicalQ16RatScale, acc, validQ16RatLogAddScale_canonical, h0Eq,
         hFoldAcc, hTh, hDle, (hImp hTh).1⟩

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
