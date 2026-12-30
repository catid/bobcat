/-
  BobcatBounds/OSD.lean
  Zero-Mathlib Lean 4 proofs of Milestone 2 & 3 MRIP / Ordered Statistics Decoding,
  `eBCH(128, 64)` minimum distance, and restricted erasure obligations (Section 6.7):
    - 43 `mrip_transform_invertible`
    - 44 `mrip_weight_maximal`
    - 45 `osd_shell_complete`
    - 46 `osd_ml_stop_sufficient`
    - 47 `ebch128_distance_22`
    - 48 `restricted_erasure_exact`
    - 65 `osd_byte_dp_tail_conservative`
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures
import BobcatBounds.GF8
import BobcatBounds.Verify

namespace BobcatBounds

set_option maxRecDepth 200000
set_option maxHeartbeats 800000

/-! ### 1. `GF(2)` Matrix Algebra over `BinMat` -/

private theorem foldl_xor_init {α : Type} :
    ∀ (xs : List α) (f : α → Bool) (init : Bool),
      xs.foldl (fun acc x => xor acc (f x)) init =
        xor init (xs.foldl (fun acc x => xor acc (f x)) false)
  | [], _, init => by cases init <;> rfl
  | x :: xs, f, init => by
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init xs f (xor init (f x)), foldl_xor_init xs f (f x)]
      cases init <;> cases f x <;>
        cases xs.foldl (fun acc y => xor acc (f y)) false <;> rfl

private theorem foldl_xor_congr {α : Type} (xs : List α) (f g : α → Bool)
    (hfg : ∀ x ∈ xs, f x = g x) :
    xs.foldl (fun acc x => xor acc (f x)) false =
      xs.foldl (fun acc x => xor acc (g x)) false := by
  induction xs with
  | nil => rfl
  | cons x rest ih =>
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init rest f (f x), foldl_xor_init rest g (g x),
          hfg x (by simp), ih (fun y hy => hfg y (by simp [hy]))]

private theorem foldl_xor_const_false {α : Type} :
    ∀ (xs : List α), xs.foldl (fun acc _ => xor acc false) false = false
  | [] => rfl
  | _ :: xs => by
      rw [List.foldl_cons, Bool.xor_false]
      exact foldl_xor_const_false xs

private theorem foldl_xor_add {α : Type} :
    ∀ (xs : List α) (f g : α → Bool),
      xs.foldl (fun acc x => xor acc (xor (f x) (g x))) false =
        xor (xs.foldl (fun acc x => xor acc (f x)) false)
            (xs.foldl (fun acc x => xor acc (g x)) false)
  | [], _, _ => rfl
  | x :: xs, f, g => by
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init xs (fun y => xor (f y) (g y)) (xor (f x) (g x)),
          foldl_xor_init xs f (f x),
          foldl_xor_init xs g (g x),
          foldl_xor_add xs f g]
      cases f x <;> cases g x <;>
        cases xs.foldl (fun acc y => xor acc (f y)) false <;>
        cases xs.foldl (fun acc y => xor acc (g y)) false <;> rfl

private theorem foldl_xor_and_left {α : Type} (c : Bool) (xs : List α) (f : α → Bool) :
    xs.foldl (fun acc x => xor acc (c && f x)) false =
      (c && xs.foldl (fun acc x => xor acc (f x)) false) := by
  cases c with
  | false =>
      simp only [Bool.false_and]
      exact foldl_xor_const_false xs
  | true =>
      simp only [Bool.true_and]

private theorem foldl_xor_and_right {α : Type} (c : Bool) (xs : List α) (f : α → Bool) :
    xs.foldl (fun acc x => xor acc (f x && c)) false =
      (xs.foldl (fun acc x => xor acc (f x)) false && c) := by
  cases c with
  | false =>
      simp only [Bool.and_false]
      exact foldl_xor_const_false xs
  | true =>
      simp only [Bool.and_true]

private theorem foldl_xor_swap {α β : Type} (xs : List α) (ys : List β) (f : α → β → Bool) :
    xs.foldl (fun acc x => xor acc (ys.foldl (fun a y => xor a (f x y)) false)) false =
      ys.foldl (fun a y => xor a (xs.foldl (fun acc x => xor acc (f x y)) false)) false := by
  induction xs with
  | nil =>
      symm
      exact foldl_xor_const_false ys
  | cons x rest ih =>
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init rest (fun x' => ys.foldl (fun a y => xor a (f x' y)) false), ih,
          ← foldl_xor_add ys (fun y => f x y) (fun y => rest.foldl (fun acc x' => xor acc (f x' y)) false)]
      apply foldl_xor_congr
      intro y _
      exact (foldl_xor_init rest (fun x' => f x' y) (f x y)).symm

private theorem foldl_xor_delta_nodup {α : Type} [DecidableEq α] :
    ∀ (xs : List α) (target : α) (f : α → Bool),
      xs.Nodup → target ∈ xs →
      xs.foldl (fun acc x => xor acc (if x == target then f x else false)) false = f target
  | [], _, _, _, hm => nomatch hm
  | x :: xs, target, f, hNd, hm => by
      rw [List.nodup_cons] at hNd
      rcases hNd with ⟨hxNot, hNdXs⟩
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init]
      simp only [List.mem_cons] at hm
      by_cases hxt : x == target
      · have hEq : x = target := beq_iff_eq.mp hxt
        subst hEq
        simp only [beq_self_eq_true, ↓reduceIte]
        have hRestFalse :
            xs.foldl (fun acc y => xor acc (if y == x then f y else false)) false = false := by
          refine Eq.trans ?_ (foldl_xor_const_false xs)
          apply foldl_xor_congr
          intro y hy
          have hyNe : (y == x) = false := beq_false_of_ne (fun h => hxNot (h ▸ hy))
          rw [hyNe]
          rfl
        rw [hRestFalse, Bool.xor_false]
      · simp only [hxt, Bool.false_eq_true, ↓reduceIte, Bool.false_xor]
        have hNe : target ≠ x := fun h => hxt (beq_iff_eq.mpr h.symm)
        rcases hm with hEq | hmXs
        · exact False.elim (hNe hEq)
        · exact foldl_xor_delta_nodup xs target f hNdXs hmXs

private theorem finRange_nodup (m : Nat) : (List.finRange m).Nodup :=
  List.nodup_finRange m

private theorem mem_finRange {m : Nat} (i : Fin m) : i ∈ List.finRange m :=
  List.mem_finRange i

private theorem binDot_delta_left {m : Nat} (i : Fin m) (v : Fin m → Bool) :
    binDot (fun t => t == i) v = v i := by
  unfold binDot
  have hCong : (List.finRange m).foldl (fun acc t => xor acc ((t == i) && v t)) false =
      (List.finRange m).foldl (fun acc t => xor acc (if t == i then v t else false)) false := by
    apply foldl_xor_congr
    intro t _
    cases t == i <;> rfl
  rw [hCong]
  exact foldl_xor_delta_nodup (List.finRange m) i v (finRange_nodup m) (mem_finRange i)

private theorem binDot_delta_right {m : Nat} (u : Fin m → Bool) (j : Fin m) :
    binDot u (fun t => t == j) = u j := by
  unfold binDot
  have hCong : (List.finRange m).foldl (fun acc t => xor acc (u t && (t == j))) false =
      (List.finRange m).foldl (fun acc t => xor acc (if t == j then u t else false)) false := by
    apply foldl_xor_congr
    intro t _
    cases t == j <;> simp
  rw [hCong]
  exact foldl_xor_delta_nodup (List.finRange m) j u (finRange_nodup m) (mem_finRange j)

private theorem fin_val_beq_eq {m : Nat} (a b : Fin m) : (a.val == b.val) = (a == b) := by
  by_cases h : a = b
  · subst h; simp
  · have hVal : a.val ≠ b.val := fun hv => h (Fin.ext hv)
    rw [beq_false_of_ne hVal, beq_false_of_ne h]

private theorem binMatMul_id_left {r c : Nat} (M : BinMat r c) :
    binMatMul (binMatId r) M = M := by
  funext i j
  unfold binMatMul binMatId
  have hEq : (fun t : Fin r => i.val == t.val) = (fun t : Fin r => t == i) := by
    funext t
    rw [fin_val_beq_eq]
    by_cases h : i = t
    · subst h; simp
    · have h' : t ≠ i := fun e => h e.symm
      rw [beq_false_of_ne h, beq_false_of_ne h']
  rw [hEq]
  exact binDot_delta_left i (fun t => M t j)

private theorem binMatMul_id_right {r c : Nat} (M : BinMat r c) :
    binMatMul M (binMatId c) = M := by
  funext i j
  unfold binMatMul binMatId
  have hEq : (fun t : Fin c => t.val == j.val) = (fun t : Fin c => t == j) := by
    funext t
    exact fin_val_beq_eq t j
  rw [hEq]
  exact binDot_delta_right (fun t => M i t) j

private theorem binVecMatMul_id {k : Nat} (u : Fin k → Bool) :
    binVecMatMul u (binMatId k) = u := by
  funext j
  unfold binVecMatMul binMatId
  have hEq : (fun t : Fin k => t.val == j.val) = (fun t : Fin k => t == j) := by
    funext t
    exact fin_val_beq_eq t j
  rw [hEq]
  exact binDot_delta_right u j

private theorem binMatMul_assoc {a b c d : Nat}
    (A : BinMat a b) (B : BinMat b c) (C : BinMat c d) :
    binMatMul (binMatMul A B) C = binMatMul A (binMatMul B C) := by
  funext i l
  unfold binMatMul binDot
  have hL : (List.finRange c).foldl
      (fun acc s => xor acc (((List.finRange b).foldl (fun a' t => xor a' (A i t && B t s)) false) && C s l))
      false =
      (List.finRange c).foldl
        (fun acc s => xor acc ((List.finRange b).foldl (fun a' t => xor a' ((A i t && B t s) && C s l)) false))
        false := by
    apply foldl_xor_congr
    intro s _
    exact (foldl_xor_and_right (C s l) (List.finRange b) (fun t => A i t && B t s)).symm
  have hR : (List.finRange b).foldl
      (fun acc t => xor acc (A i t && ((List.finRange c).foldl (fun a' s => xor a' (B t s && C s l)) false)))
      false =
      (List.finRange b).foldl
        (fun acc t => xor acc ((List.finRange c).foldl (fun a' s => xor a' (A i t && (B t s && C s l))) false))
        false := by
    apply foldl_xor_congr
    intro t _
    exact (foldl_xor_and_left (A i t) (List.finRange c) (fun s => B t s && C s l)).symm
  rw [hL, hR, foldl_xor_swap]
  apply foldl_xor_congr
  intro t _
  apply foldl_xor_congr
  intro s _
  exact Bool.and_assoc (A i t) (B t s) (C s l)

private theorem binVecMatMul_mul {a b c : Nat}
    (u : Fin a → Bool) (A : BinMat a b) (B : BinMat b c) :
    binVecMatMul u (binMatMul A B) = binVecMatMul (binVecMatMul u A) B := by
  let Umat : BinMat 1 a := fun _ i => u i
  have h := congrFun (binMatMul_assoc Umat A B) ⟨0, by decide⟩
  exact h.symm

private theorem binMatVecMul_mul {a b c : Nat}
    (A : BinMat a b) (B : BinMat b c) (x : Fin c → Bool) :
    binMatVecMul (binMatMul A B) x = binMatVecMul A (binMatVecMul B x) := by
  let Xmat : BinMat c 1 := fun i _ => x i
  funext i
  exact congrFun (congrFun (binMatMul_assoc A B Xmat) i) ⟨0, by decide⟩

private theorem binDot_xor_left {m : Nat} (u1 u2 v : Fin m → Bool) :
    binDot (fun t => xor (u1 t) (u2 t)) v = xor (binDot u1 v) (binDot u2 v) := by
  unfold binDot
  rw [← foldl_xor_add]
  apply foldl_xor_congr
  intro t _
  dsimp only
  cases u1 t <;> cases u2 t <;> cases v t <;> rfl

private theorem binDot_xor_right {m : Nat} (u value_1 value_2 : Fin m → Bool) :
    binDot u (fun t => xor (value_1 t) (value_2 t)) = xor (binDot u value_1) (binDot u value_2) := by
  unfold binDot
  rw [← foldl_xor_add]
  apply foldl_xor_congr
  intro t _
  dsimp only
  cases u t <;> cases value_1 t <;> cases value_2 t <;> rfl

private theorem binDot_zero_right {m : Nat} (u : Fin m → Bool) :
    binDot u (fun _ => false) = false := by
  unfold binDot
  simp only [Bool.and_false]
  exact foldl_xor_const_false (List.finRange m)

private theorem binDot_zero_left {m : Nat} (v : Fin m → Bool) :
    binDot (fun _ => false) v = false := by
  unfold binDot
  simp only [Bool.false_and]
  exact foldl_xor_const_false (List.finRange m)

/-! ### 2. Elementary Involution Matrices & Theorem 43 (`mrip_transform_invertible`) -/

private def elemSwapMat {k : Nat} (r1 r2 : Fin k) : BinMat k k :=
  binSwapRows r1 r2 (binMatId k)

private def elemElimMat {k n : Nat} (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) : BinMat k k :=
  binElimRowsU pivRow pivCol G (binMatId k)

private theorem binSwapRows_eq_mul {k c : Nat} (r1 r2 : Fin k) (M : BinMat k c) :
    binSwapRows r1 r2 M = binMatMul (elemSwapMat r1 r2) M := by
  funext i j
  unfold binSwapRows elemSwapMat binMatMul
  by_cases h1 : i == r1
  · simp only [h1, ↓reduceIte]
    have hRow : (fun t : Fin k => (if i == r1 then binMatId k r2 t else if i == r2 then binMatId k r1 t else binMatId k i t)) =
        (fun t : Fin k => t == r2) := by
      funext t
      simp only [h1, ↓reduceIte, binMatId, fin_val_beq_eq]
      by_cases ht : r2 = t
      · subst ht; simp
      · have ht' : t ≠ r2 := fun e => ht e.symm
        rw [beq_false_of_ne ht, beq_false_of_ne ht']
    exact ((congrArg (fun u => binDot u (fun t => M t j)) hRow).trans (binDot_delta_left r2 (fun t => M t j))).symm
  · by_cases h2 : i == r2
    · simp only [h1, h2, Bool.false_eq_true, ↓reduceIte]
      have hRow : (fun t : Fin k => if i == r1 then binMatId k r2 t else if i == r2 then binMatId k r1 t else binMatId k i t) =
          (fun t : Fin k => t == r1) := by
        funext t
        simp only [h1, h2, Bool.false_eq_true, ↓reduceIte, binMatId, fin_val_beq_eq]
        by_cases ht : r1 = t
        · subst ht; simp
        · have ht' : t ≠ r1 := fun e => ht e.symm
          rw [beq_false_of_ne ht, beq_false_of_ne ht']
      exact (binDot_delta_left r1 (fun t => M t j)).symm.trans (congrArg (fun u => binDot u (fun t => M t j)) hRow.symm)
    · simp only [h1, h2, Bool.false_eq_true, ↓reduceIte]
      have hRow : (fun t : Fin k => if i == r1 then binMatId k r2 t else if i == r2 then binMatId k r1 t else binMatId k i t) =
          (fun t : Fin k => t == i) := by
        funext t
        simp only [h1, h2, Bool.false_eq_true, ↓reduceIte, binMatId, fin_val_beq_eq]
        by_cases ht : i = t
        · subst ht; simp
        · have ht' : t ≠ i := fun e => ht e.symm
          rw [beq_false_of_ne ht, beq_false_of_ne ht']
      exact (binDot_delta_left i (fun t => M t j)).symm.trans (congrArg (fun u => binDot u (fun t => M t j)) hRow.symm)

private theorem elemSwapMat_symm {k : Nat} (r1 r2 i j : Fin k) :
    elemSwapMat r1 r2 i j = elemSwapMat r1 r2 j i := by
  let sw : Fin k → Fin k := fun x => if x == r1 then r2 else if x == r2 then r1 else x
  have hInv : ∀ x : Fin k, sw (sw x) = x := by
    intro x
    dsimp only [sw]
    cases hx1 : x == r1
    · simp only [Bool.false_eq_true, ↓reduceIte]
      cases hx2 : x == r2
      · simp only [Bool.false_eq_true, ↓reduceIte, hx1, hx2]
      · simp only [↓reduceIte, beq_self_eq_true]
        cases h21 : r1 == r1
        · simp at h21
        · exact (beq_iff_eq.mp hx2).symm
    · simp only [↓reduceIte]
      cases h21 : r2 == r1
      · simp only [Bool.false_eq_true, ↓reduceIte, beq_self_eq_true]
        exact (beq_iff_eq.mp hx1).symm
      · simp only [↓reduceIte]
        exact (beq_iff_eq.mp h21).trans (beq_iff_eq.mp hx1).symm
  have hElem : ∀ a b : Fin k, elemSwapMat r1 r2 a b = (sw a == b) := by
    intro a b
    unfold elemSwapMat binSwapRows binMatId
    dsimp only [sw]
    cases ha1 : a == r1
    · simp only [Bool.false_eq_true, ↓reduceIte]
      cases ha2 : a == r2 <;> simp [Bool.false_eq_true, fin_val_beq_eq]
    · simp [fin_val_beq_eq]
  rw [hElem i j, hElem j i]
  exact Bool.eq_iff_iff.mpr
    ⟨fun h => beq_iff_eq.mpr (by have e := beq_iff_eq.mp h; rw [← e, hInv i]),
     fun h => beq_iff_eq.mpr (by have e := beq_iff_eq.mp h; rw [← e, hInv j])⟩

private theorem binSwapCols_eq_mul {r k : Nat} (c1 c2 : Fin k) (M : BinMat r k) :
    binSwapCols c1 c2 M = binMatMul M (elemSwapMat c1 c2) := by
  funext i j
  have hColSymm : (fun t : Fin k => elemSwapMat c1 c2 t j) =
      (fun t : Fin k => elemSwapMat c1 c2 j t) := by
    funext t
    exact elemSwapMat_symm c1 c2 t j
  unfold binMatMul
  rw [hColSymm]
  unfold binSwapCols elemSwapMat binSwapRows
  by_cases hj1 : j == c1
  · simp only [hj1, ↓reduceIte]
    have hEq : (fun t : Fin k => binMatId k c2 t) = (fun t : Fin k => t == c2) := by
      funext t; simp only [binMatId, fin_val_beq_eq]
      by_cases ht : c2 = t
      · subst ht; simp
      · rw [beq_false_of_ne ht, beq_false_of_ne (fun e => ht e.symm)]
    rw [hEq, binDot_delta_right]
  · by_cases hj2 : j == c2
    · simp only [hj1, hj2, Bool.false_eq_true, ↓reduceIte]
      have hEq : (fun t : Fin k => binMatId k c1 t) = (fun t : Fin k => t == c1) := by
        funext t; simp only [binMatId, fin_val_beq_eq]
        by_cases ht : c1 = t
        · subst ht; simp
        · rw [beq_false_of_ne ht, beq_false_of_ne (fun e => ht e.symm)]
      rw [hEq, binDot_delta_right]
    · simp only [hj1, hj2, Bool.false_eq_true, ↓reduceIte]
      have hEq : (fun t : Fin k => binMatId k j t) = (fun t : Fin k => t == j) := by
        funext t; simp only [binMatId, fin_val_beq_eq]
        by_cases ht : j = t
        · subst ht; simp
        · rw [beq_false_of_ne ht, beq_false_of_ne (fun e => ht e.symm)]
      rw [hEq, binDot_delta_right]

private theorem elemSwapMat_involution {k : Nat} (r1 r2 : Fin k) :
    binMatMul (elemSwapMat r1 r2) (elemSwapMat r1 r2) = binMatId k := by
  rw [← binSwapRows_eq_mul]
  funext i j
  unfold elemSwapMat binSwapRows
  by_cases hi1 : i == r1
  · have hEq : i = r1 := beq_iff_eq.mp hi1
    rw [hEq]
    by_cases h12 : r1 == r2
    · have h12' : r1 = r2 := beq_iff_eq.mp h12
      rw [h12']
      simp
    · have h21 : (r2 == r1) = false := beq_false_of_ne (fun e => h12 (beq_iff_eq.mpr e.symm))
      simp [h21]
  · by_cases hi2 : i == r2
    · have hEq : i = r2 := beq_iff_eq.mp hi2
      rw [hEq] at hi1 ⊢
      simp [hi1]
    · simp [hi1, hi2]

private theorem binElimRowsU_eq_mul {k n c : Nat}
    (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) (M : BinMat k c) :
    (fun i j => if i != pivRow && G i pivCol then xor (M i j) (M pivRow j) else M i j) =
      binMatMul (elemElimMat pivRow pivCol G) M := by
  funext i j
  unfold binMatMul elemElimMat binElimRowsU
  have hIdRow : ∀ r : Fin k, (fun t : Fin k => binMatId k r t) = (fun t : Fin k => t == r) := by
    intro r
    funext t
    simp only [binMatId, fin_val_beq_eq]
    by_cases ht : r = t
    · subst ht; simp
    · rw [beq_false_of_ne ht, beq_false_of_ne (fun e => ht e.symm)]
  by_cases hCond : (i != pivRow && G i pivCol) = true
  · have hSplit : (fun t : Fin k => if i != pivRow && G i pivCol then xor (binMatId k i t) (binMatId k pivRow t) else binMatId k i t) =
        (fun t : Fin k => xor (t == i) (t == pivRow)) := by
      funext t
      rw [hCond]
      simp only [↓reduceIte]
      rw [congrFun (hIdRow i) t, congrFun (hIdRow pivRow) t]
    rw [hSplit, hCond, binDot_xor_left, binDot_delta_left, binDot_delta_left]
    simp
  · have hCondF : (i != pivRow && G i pivCol) = false := Bool.eq_false_iff.mpr hCond
    have hKeep : (fun t : Fin k => if i != pivRow && G i pivCol then xor (binMatId k i t) (binMatId k pivRow t) else binMatId k i t) =
        (fun t : Fin k => t == i) := by
      funext t
      rw [hCondF]
      simp only [Bool.false_eq_true, ↓reduceIte]
      exact congrFun (hIdRow i) t
    rw [hKeep, hCondF, binDot_delta_left]
    simp

private theorem binElimColsUinv_eq_mul {k n : Nat}
    (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) (Uinv : BinMat k k) :
    binElimColsUinv pivRow pivCol G Uinv = binMatMul Uinv (elemElimMat pivRow pivCol G) := by
  funext i j
  unfold binElimColsUinv binMatMul elemElimMat binElimRowsU
  by_cases hj : j == pivRow
  · have hjEq : j = pivRow := beq_iff_eq.mp hj
    subst hjEq
    simp only [beq_self_eq_true, ↓reduceIte]
    have hCol : (fun t : Fin k =>
        if t != j && G t pivCol then xor (binMatId k t j) (binMatId k j j) else binMatId k t j) =
        (fun t : Fin k => xor (t == j) (t != j && G t pivCol)) := by
      funext t
      unfold binMatId
      simp only [fin_val_beq_eq, beq_self_eq_true]
      by_cases htj : t == j
      · simp [htj, bne]
      · simp only [htj, bne, Bool.not_false, Bool.true_and, Bool.false_xor]
        cases G t pivCol <;> rfl
    rw [hCol, binDot_xor_right, binDot_delta_right]
    unfold binDot
    have hStepEq : ∀ (xs : List (Fin k)) (acc : Bool),
        xs.foldl (fun a t => if t != j && G t pivCol then xor a (Uinv i t) else a) acc =
          xs.foldl (fun a t => xor a (Uinv i t && (t != j && G t pivCol))) acc := by
      intro xs
      induction xs with
      | nil => intro _; rfl
      | cons t ts ih =>
          intro acc
          simp only [List.foldl_cons]
          rw [ih]
          congr 1
          cases (t != j && G t pivCol) <;> simp
    rw [hStepEq (List.finRange k) (Uinv i j)]
    exact foldl_xor_init (List.finRange k) (fun t => Uinv i t && (t != j && G t pivCol)) (Uinv i j)
  · simp only [hj, Bool.false_eq_true, ↓reduceIte]
    have hCol : (fun t : Fin k =>
        if t != pivRow && G t pivCol then xor (binMatId k t j) (binMatId k pivRow j) else binMatId k t j) =
        (fun t : Fin k => t == j) := by
      funext t
      unfold binMatId
      simp only [fin_val_beq_eq]
      have hpj : (pivRow == j) = false := by
        apply beq_false_of_ne
        intro e; subst e; simp at hj
      rw [hpj]
      cases (t != pivRow && G t pivCol) <;> simp
    rw [hCol, binDot_delta_right]

private theorem elemElimMat_involution {k n : Nat}
    (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n)
    (_hPiv : G pivRow pivCol = true) :
    binMatMul (elemElimMat pivRow pivCol G) (elemElimMat pivRow pivCol G) = binMatId k := by
  rw [← binElimRowsU_eq_mul]
  funext i j
  unfold elemElimMat binElimRowsU
  have hPivSelf : (pivRow != pivRow && G pivRow pivCol) = false := by simp
  simp only [hPivSelf, Bool.false_eq_true, ↓reduceIte]
  by_cases hCond : (i != pivRow && G i pivCol) = true
  · simp only [hCond, ↓reduceIte]
    cases binMatId k i j <;> cases binMatId k pivRow j <;> rfl
  · have hF : (i != pivRow && G i pivCol) = false := Bool.eq_false_iff.mpr hCond
    simp [hF]

private theorem binElimRowsG_eq_mul {k n : Nat}
    (pivRow : Fin k) (pivCol : Fin n) (G : BinMat k n) :
    binElimRowsG pivRow pivCol G = binMatMul (elemElimMat pivRow pivCol G) G :=
  binElimRowsU_eq_mul pivRow pivCol G G

private theorem list_find?_some_prop {α : Type} {p : α → Bool} :
    ∀ {xs : List α} {x : α}, xs.find? p = some x → x ∈ xs ∧ p x = true
  | [], _, h => nomatch h
  | a :: as, x, h => by
      simp only [List.find?] at h
      cases hpa : p a
      · rw [hpa] at h
        rcases list_find?_some_prop h with ⟨hm, hp⟩
        exact ⟨by simp [hm], hp⟩
      · rw [hpa] at h
        injection h with hEq
        subst hEq
        exact ⟨by simp, hpa⟩

private theorem list_find?_none_prop {α : Type} {p : α → Bool} :
    ∀ {xs : List α}, xs.find? p = none → ∀ x ∈ xs, p x = false
  | [], _, _, hm => nomatch hm
  | a :: as, h, x, hm => by
      simp only [List.find?] at h
      cases hpa : p a
      · rw [hpa] at h
        rcases List.mem_cons.mp hm with rfl | hRest
        · exact hpa
        · exact list_find?_none_prop h x hRest
      · rw [hpa] at h
        nomatch h

/-! ### 3. Wide-Matrix `GF(2)` Kernel Lemma & Unified `mripLoop` Invariant (Theorems 43 & 44) -/

private def skipFin {m : Nat} (piv : Fin (m + 1)) (j : Fin m) : Fin (m + 1) :=
  if j.val < piv.val then
    ⟨j.val, Nat.lt_trans j.isLt (Nat.lt_succ_self m)⟩
  else
    ⟨j.val + 1, Nat.succ_lt_succ j.isLt⟩

private theorem skipFin_ne {m : Nat} (piv : Fin (m + 1)) (j : Fin m) :
    skipFin piv j ≠ piv := by
  unfold skipFin
  split <;> intro h <;> have hv := congrArg Fin.val h <;> dsimp at hv <;> omega

private theorem skipFin_inj {m : Nat} (piv : Fin (m + 1)) {j1 j2 : Fin m}
    (h : skipFin piv j1 = skipFin piv j2) : j1 = j2 := by
  unfold skipFin at h
  apply Fin.ext
  by_cases h1 : j1.val < piv.val <;> by_cases h2 : j2.val < piv.val <;>
    simp [h1, h2] at h <;> omega

private def unskipFin {m : Nat} (piv : Fin (m + 1)) (x : Fin (m + 1)) (hne : x ≠ piv) : Fin m :=
  if hlt : x.val < piv.val then
    ⟨x.val, Nat.lt_of_lt_of_le hlt (Nat.le_of_lt_succ piv.isLt)⟩
  else
    have hgt : piv.val < x.val := by
      have hneV : x.val ≠ piv.val := fun e => hne (Fin.ext e)
      omega
    ⟨x.val - 1, by omega⟩

private theorem skipFin_unskipFin {m : Nat} (piv x : Fin (m + 1)) (hne : x ≠ piv) :
    skipFin piv (unskipFin piv x hne) = x := by
  apply Fin.ext
  unfold skipFin unskipFin
  by_cases hlt : x.val < piv.val
  · simp [hlt]
  · have hneV : x.val ≠ piv.val := fun e => hne (Fin.ext e)
    have hnl : ¬(x.val - 1 < piv.val) := by omega
    simp [hlt, hnl]
    omega

/-- Permuting/bijecting an XOR fold over `Nodup` lists with identical membership. -/
private theorem foldl_xor_perm_nodup {α : Type} [DecidableEq α] :
    ∀ (xs ys : List α) (f : α → Bool),
      xs.Nodup → ys.Nodup → (∀ z, z ∈ xs ↔ z ∈ ys) →
      xs.foldl (fun acc x => xor acc (f x)) false =
        ys.foldl (fun acc x => xor acc (f x)) false
  | [], ys, f, _, _, hMem => by
      cases ys with
      | nil => rfl
      | cons y yr =>
          have hy : y ∈ ([] : List α) := (hMem y).mpr (by simp)
          nomatch hy
  | x :: xs, ys, f, hNdX, hNdY, hMem => by
      rw [List.nodup_cons] at hNdX
      rcases hNdX with ⟨hxNot, hNdXs⟩
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init]
      have hxInY : x ∈ ys := (hMem x).mp (by simp)
      -- Split ys into filter (!= x) and the single x
      have hSplitY : ys.foldl (fun acc z => xor acc (f z)) false =
          xor (f x) ((ys.filter (· != x)).foldl (fun acc z => xor acc (f z)) false) := by
        have hAdd := foldl_xor_add ys
          (fun z => if z == x then f z else false)
          (fun z => if z != x then f z else false)
        have hSumEq : ys.foldl (fun acc z => xor acc (f z)) false =
            ys.foldl (fun acc z => xor acc (xor (if z == x then f z else false)
                                                (if z != x then f z else false))) false := by
          apply foldl_xor_congr
          intro z _
          by_cases hzx : z == x <;> simp [hzx, bne]
        rw [hSumEq, hAdd, foldl_xor_delta_nodup ys x f hNdY hxInY]
        congr 1
        clear hSumEq hAdd hMem hxInY hNdXs hxNot
        induction ys with
        | nil => rfl
        | cons y yr ih =>
            rw [List.nodup_cons] at hNdY
            simp only [List.foldl_cons, List.filter, Bool.false_xor]
            by_cases hyx : y != x
            · simp only [hyx, ↓reduceIte, List.foldl_cons, Bool.false_xor]
              rw [foldl_xor_init yr, foldl_xor_init (yr.filter (· != x)), ih hNdY.2]
            · simp only [hyx, Bool.false_eq_true, ↓reduceIte]
              exact ih hNdY.2
      rw [hSplitY]
      congr 1
      apply foldl_xor_perm_nodup xs (ys.filter (· != x)) f hNdXs
        (List.Pairwise.sublist List.filter_sublist hNdY)
      intro z
      rw [List.mem_filter]
      constructor
      · intro hzx
        have hne : z ≠ x := fun e => hxNot (e ▸ hzx)
        have hInY : z ∈ ys := (hMem z).mp (by simp [hzx])
        exact ⟨hInY, bne_iff_ne.mpr hne⟩
      · rintro ⟨hInY, hBne⟩
        have hne : z ≠ x := bne_iff_ne.mp hBne
        rcases List.mem_cons.mp ((hMem z).mpr hInY) with rfl | hInXs
        · exact False.elim (hne rfl)
        · exact hInXs

private theorem nodup_map_of_inj {α β : Type} (f : α → β) :
    ∀ {xs : List α}, xs.Nodup → (∀ a ∈ xs, ∀ b ∈ xs, f a = f b → a = b) → (xs.map f).Nodup
  | [], _, _ => List.Pairwise.nil
  | x :: xs, hNd, hInj => by
      rw [List.nodup_cons] at hNd
      simp only [List.map_cons, List.nodup_cons]
      refine ⟨?_, nodup_map_of_inj f hNd.2 (fun a ha b hb => hInj a (by simp [ha]) b (by simp [hb]))⟩
      intro hIn
      rw [List.mem_map] at hIn
      rcases hIn with ⟨y, hy, hfy⟩
      have hEq : y = x := hInj y (by simp [hy]) x (by simp) hfy
      exact hNd.1 (hEq ▸ hy)

private theorem nodup_reverse_osd {α : Type} :
    ∀ {xs : List α}, xs.Nodup → xs.reverse.Nodup
  | [], _ => List.Pairwise.nil
  | x :: xs, hNd => by
      rw [List.nodup_cons] at hNd
      rw [List.reverse_cons, List.nodup_append]
      refine ⟨nodup_reverse_osd hNd.2, List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil, ?_⟩
      intro a ha b hb hEq
      simp only [List.mem_singleton] at hb
      subst hb
      rw [List.mem_reverse] at ha
      exact hNd.1 (hEq ▸ ha)

private theorem binDot_split_piv {m : Nat} (piv : Fin (m + 1)) (u v : Fin (m + 1) → Bool) :
    binDot u v =
      xor (u piv && v piv)
          (binDot (fun j : Fin m => u (skipFin piv j)) (fun j : Fin m => v (skipFin piv j))) := by
  unfold binDot
  let restList : List (Fin (m + 1)) := (List.finRange m).map (skipFin piv)
  have hPerm : (List.finRange (m + 1)).foldl (fun acc t => xor acc (u t && v t)) false =
      (piv :: restList).foldl (fun acc t => xor acc (u t && v t)) false := by
    apply foldl_xor_perm_nodup _ _ _ (finRange_nodup (m + 1))
    · rw [List.nodup_cons]
      refine ⟨?_, ?_⟩
      · intro hIn
        rw [List.mem_map] at hIn
        rcases hIn with ⟨j, _, hEq⟩
        exact skipFin_ne piv j hEq
      · exact nodup_map_of_inj (skipFin piv) (finRange_nodup m)
          (fun j1 _ j2 _ hEq => skipFin_inj piv hEq)
    · intro x
      simp only [mem_finRange, List.mem_cons, true_iff]
      by_cases hxp : x = piv
      · exact Or.inl hxp
      · right
        rw [List.mem_map]
        exact ⟨unskipFin piv x hxp, mem_finRange _, skipFin_unskipFin piv x hxp⟩
  rw [hPerm, List.foldl_cons, Bool.false_xor, foldl_xor_init]
  congr 1
  dsimp only [restList]
  clear hPerm restList
  have hMapFold : ∀ (xs : List (Fin m)) (acc : Bool),
      (xs.map (skipFin piv)).foldl (fun a t => xor a (u t && v t)) acc =
        xs.foldl (fun a j => xor a (u (skipFin piv j) && v (skipFin piv j))) acc := by
    intro xs
    induction xs with
    | nil => intro _; rfl
    | cons j js ih =>
        intro acc
        simp only [List.map_cons, List.foldl_cons]
        exact ih _
  exact hMapFold (List.finRange m) false

/-- Every wide `GF(2)` matrix (`r < m`) has a nonzero vector in its right kernel. -/
private theorem binMat_wide_nontrivial_ker :
    ∀ (r m : Nat), r < m → ∀ M : BinMat r m,
      ∃ coeff : Fin m → Bool,
        (∃ j : Fin m, coeff j = true) ∧
        (∀ i : Fin r, binDot (M i) coeff = false)
  | 0, m, hrm, _ =>
      let j0 : Fin m := ⟨0, hrm⟩
      ⟨fun j => j == j0, ⟨j0, by simp⟩, fun i => Fin.elim0 i⟩
  | r + 1, 0, hrm, _ => by omega
  | r + 1, m + 1, hrm, M => by
      have hrm' : r < m := by omega
      let lastRow : Fin (r + 1) := ⟨r, Nat.lt_succ_self r⟩
      by_cases hAny : ∃ piv : Fin (m + 1), M lastRow piv = true
      · rcases hAny with ⟨piv, hPiv⟩
        let M' : BinMat r m := fun i j =>
          let iLift : Fin (r + 1) := ⟨i.val, Nat.lt_trans i.isLt (Nat.lt_succ_self r)⟩
          xor (M iLift (skipFin piv j)) (M iLift piv && M lastRow (skipFin piv j))
        rcases binMat_wide_nontrivial_ker r m hrm' M' with ⟨c', ⟨j0, hj0⟩, hKer'⟩
        let cPiv : Bool := binDot (fun j : Fin m => M lastRow (skipFin piv j)) c'
        let coeff : Fin (m + 1) → Bool := fun x =>
          if hxp : x = piv then cPiv else c' (unskipFin piv x hxp)
        have hCoeffSkip : ∀ j : Fin m, coeff (skipFin piv j) = c' j := by
          intro j
          have hne := skipFin_ne piv j
          dsimp only [coeff]
          simp only [hne, ↓reduceDIte]
          have hInj : unskipFin piv (skipFin piv j) hne = j :=
            skipFin_inj piv (skipFin_unskipFin piv (skipFin piv j) hne)
          rw [hInj]
        have hCoeffPiv : coeff piv = cPiv := by
          dsimp only [coeff]; simp
        refine ⟨coeff, ⟨skipFin piv j0, by rw [hCoeffSkip]; exact hj0⟩, ?_⟩
        intro i
        rw [binDot_split_piv piv (M i) coeff]
        have hSub : (fun j : Fin m => coeff (skipFin piv j)) = c' := funext hCoeffSkip
        rw [hSub, hCoeffPiv]
        by_cases hiLast : i.val < r
        · let iTop : Fin r := ⟨i.val, hiLast⟩
          have hiEq : (⟨iTop.val, Nat.lt_trans iTop.isLt (Nat.lt_succ_self r)⟩ : Fin (r + 1)) = i :=
            Fin.ext rfl
          have hK := hKer' iTop
          dsimp only [M'] at hK
          simp only [hiEq] at hK
          rw [binDot_xor_left] at hK
          have hScale : binDot (fun j : Fin m => M i piv && M lastRow (skipFin piv j)) c' =
              (M i piv && cPiv) := by
            dsimp only [cPiv, binDot]
            cases M i piv with
            | false =>
                simp only [Bool.false_and]
                exact foldl_xor_const_false (List.finRange m)
            | true =>
                simp only [Bool.true_and]
          rw [hScale] at hK
          rw [Bool.xor_comm]
          exact hK
        · have hiBound := i.isLt
          have hiEq : i = lastRow := Fin.ext (by dsimp only [lastRow]; omega)
          subst hiEq
          rw [hPiv, Bool.true_and]
          exact Bool.xor_self cPiv
      · have hAllZero : ∀ j : Fin (m + 1), M lastRow j = false := by
          intro j
          cases hj : M lastRow j
          · rfl
          · exact False.elim (hAny ⟨j, hj⟩)
        let Mtop : BinMat r (m + 1) := fun i j =>
          M ⟨i.val, Nat.lt_trans i.isLt (Nat.lt_succ_self r)⟩ j
        rcases binMat_wide_nontrivial_ker r (m + 1) (by omega) Mtop with ⟨coeff, hNz, hKerTop⟩
        refine ⟨coeff, hNz, ?_⟩
        intro i
        by_cases hiLast : i.val < r
        · exact hKerTop ⟨i.val, hiLast⟩
        · have hiBound := i.isLt
          have hiEq : i = lastRow := Fin.ext (by dsimp only [lastRow]; omega)
          subst hiEq
          have hFn : M lastRow = (fun _ => false) := funext hAllZero
          rw [hFn]
          exact binDot_zero_left coeff

private theorem binColsIndep_mul_left {k n m : Nat}
    (U Uinv : BinMat k k) (hInv : binMatMul Uinv U = binMatId k)
    (G : BinMat k n) (cols : Fin m → Fin n)
    (hInd : binColsIndep G cols) :
    binColsIndep (binMatMul U G) cols := by
  intro coeff hZero
  apply hInd coeff
  intro t
  let Gsub : BinMat k m := fun i j => G i (cols j)
  have hUGsub : binMatVecMul (binMatMul U Gsub) coeff = (fun _ => false) := by
    funext i
    have hMatEq : binMatMul U Gsub i = (fun j => binMatMul U G i (cols j)) := rfl
    rw [binMatVecMul, hMatEq, hZero i]
  have hMul := congrArg (binMatVecMul Uinv) hUGsub
  rw [← binMatVecMul_mul, ← binMatMul_assoc, hInv, binMatMul_id_left] at hMul
  have hRhs : binMatVecMul Uinv (fun _ => false) t = false := by
    unfold binMatVecMul
    exact binDot_zero_right (Uinv t)
  exact (congrFun hMul t).trans hRhs

private theorem binColsIndep_injective {r n m : Nat}
    {M : BinMat r n} {cols : Fin m → Fin n} (hInd : binColsIndep M cols) :
    ∀ a b : Fin m, cols a = cols b → a = b := by
  intro a b hEq
  by_cases hab : a = b
  · exact hab
  · exfalso
    let coeff : Fin m → Bool := fun t => xor (t == a) (t == b)
    have hZero : ∀ i : Fin r, binDot (fun t => M i (cols t)) coeff = false := by
      intro i
      dsimp only [coeff]
      rw [binDot_xor_right, binDot_delta_right, binDot_delta_right, hEq, Bool.xor_self]
    have haFalse := hInd coeff hZero a
    dsimp only [coeff] at haFalse
    have habF : (a == b) = false := beq_false_of_ne hab
    simp [habF] at haFalse

private theorem binDot_zeroPad {k s : Nat} (hsk : s ≤ k)
    (f : Fin k → Bool) (c0 : Fin s → Bool) :
    binDot f (fun a : Fin k => if h : a.val < s then c0 ⟨a.val, h⟩ else false) =
      binDot (fun t : Fin s => f ⟨t.val, Nat.lt_of_lt_of_le t.isLt hsk⟩) c0 := by
  unfold binDot
  let emb : Fin s → Fin k := fun t => ⟨t.val, Nat.lt_of_lt_of_le t.isLt hsk⟩
  let active : List (Fin k) := (List.finRange k).filter (fun a => decide (a.val < s))
  have hFilterEq :
      (List.finRange k).foldl
        (fun acc a => xor acc (f a && (if h : a.val < s then c0 ⟨a.val, h⟩ else false))) false =
      active.foldl
        (fun acc a => xor acc (f a && (if h : a.val < s then c0 ⟨a.val, h⟩ else false))) false := by
    dsimp only [active]
    generalize (List.finRange k) = xs
    induction xs with
    | nil => rfl
    | cons a as ih =>
        simp only [List.filter, List.foldl_cons, Bool.false_xor]
        by_cases ha : a.val < s
        · simp only [ha, decide_true, List.foldl_cons, Bool.false_xor]
          rw [foldl_xor_init as, foldl_xor_init (as.filter _), ih]
        · simp only [ha, decide_false, ↓reduceDIte, Bool.and_false]
          exact ih
  rw [hFilterEq]
  have hPerm :
      active.foldl
        (fun acc a => xor acc (f a && (if h : a.val < s then c0 ⟨a.val, h⟩ else false))) false =
      ((List.finRange s).map emb).foldl
        (fun acc a => xor acc (f a && (if h : a.val < s then c0 ⟨a.val, h⟩ else false))) false := by
    apply foldl_xor_perm_nodup active ((List.finRange s).map emb) _
      (List.Pairwise.sublist List.filter_sublist (finRange_nodup k))
    · exact nodup_map_of_inj emb (finRange_nodup s)
        (fun t1 _ t2 _ hEq => Fin.ext (congrArg (@Fin.val k) hEq))
    · intro a
      simp only [active, List.mem_filter, mem_finRange, true_and, decide_eq_true_eq, List.mem_map]
      constructor
      · intro has
        exact ⟨⟨a.val, has⟩, Fin.ext rfl⟩
      · rintro ⟨t, rfl⟩
        exact t.isLt
  rw [hPerm]
  have hMapFold : ∀ (xs : List (Fin s)) (acc : Bool),
      (xs.map emb).foldl
        (fun ac a => xor ac (f a && (if h : a.val < s then c0 ⟨a.val, h⟩ else false))) acc =
      xs.foldl (fun ac t => xor ac (f (emb t) && c0 t)) acc := by
    intro xs
    induction xs with
    | nil => intro _; rfl
    | cons t ts ih =>
        intro acc
        simp only [List.map_cons, List.foldl_cons]
        have ht : (emb t).val < s := t.isLt
        simp only [ht, ↓reduceDIte]
        exact ih _
  exact hMapFold (List.finRange s) false

/-- Unified loop invariant for `mripLoop`: tracks `U * G = curG`, two-sided inverse `Uinv`,
    selected pivot column indices in `colOrder`, exact unit pivot columns, and bottom-row
    vanishing on all earlier scanned columns. -/
private theorem mripLoop_spec {k n : Nat} (G : BinMat k n) (colOrder : List (Fin n)) :
    ∀ (cols : List (Fin n)) (r off : Nat)
      (curG : BinMat k n) (U Uinv : BinMat k k)
      (acc : List (Fin n)) (posList : List (Fin colOrder.length)),
      r ≤ k →
      off ≤ colOrder.length →
      cols = colOrder.drop off →
      posList.length = r →
      acc.reverse = posList.map colOrder.get →
      posList.Pairwise (fun a b => a.val < b.val) →
      (∀ idx ∈ posList, idx.val < off) →
      binMatMul U G = curG →
      binMatMul U Uinv = binMatId k →
      binMatMul Uinv U = binMatId k →
      (∀ (m : Nat) (hm : m < posList.length) (i : Fin k),
        curG i (colOrder.get (posList[m])) = (i.val == m)) →
      (∀ (m : Nat) (hm : m < posList.length) (j : Fin colOrder.length),
        j.val < (posList[m]).val → ∀ i : Fin k, m ≤ i.val → curG i (colOrder.get j) = false) →
      (∀ (j : Fin colOrder.length),
        j.val < off → ∀ i : Fin k, r ≤ i.val → curG i (colOrder.get j) = false) →
      match mripLoop r cols curG U Uinv acc with
      | some (G', U', Uinv', sel) =>
          ∃ posFinal : List (Fin colOrder.length),
            posFinal.length = k ∧
            sel = posFinal.map colOrder.get ∧
            posFinal.Pairwise (fun a b => a.val < b.val) ∧
            binMatMul U' G = G' ∧
            binMatMul U' Uinv' = binMatId k ∧
            binMatMul Uinv' U' = binMatId k ∧
            (∀ (m : Nat) (hm : m < posFinal.length) (i : Fin k),
              G' i (colOrder.get (posFinal[m])) = (i.val == m)) ∧
            (∀ (m : Nat) (hm : m < posFinal.length) (j : Fin colOrder.length),
              j.val < (posFinal[m]).val → ∀ i : Fin k, m ≤ i.val → G' i (colOrder.get j) = false)
      | none =>
          ∃ (rStop : Nat) (Gstop : BinMat k n) (Ustop UinvStop : BinMat k k),
            rStop < k ∧
            binMatMul Ustop G = Gstop ∧
            binMatMul UinvStop Ustop = binMatId k ∧
            (∀ (j : Fin colOrder.length) (i : Fin k), rStop ≤ i.val → Gstop i (colOrder.get j) = false) := by
  intro cols
  induction cols with
  | nil =>
      intro r off curG U Uinv acc posList
        hrk hOffLe hColsEq hPosLen hAccEq hPosPw _
        hUG hUUinv hUinvU hUnit hPrefVanish hFrontVanish
      rw [mripLoop]
      by_cases hDone : k ≤ r
      · simp only [hDone, ↓reduceDIte]
        have hrEq : r = k := by omega
        exact ⟨posList, hPosLen.trans hrEq, hAccEq, hPosPw, hUG, hUUinv, hUinvU, hUnit, hPrefVanish⟩
      · simp only [hDone, ↓reduceDIte]
        have hrLt : r < k := Nat.lt_of_not_le hDone
        have hDropNil : (colOrder.drop off).length = 0 := by
          rw [← hColsEq]; rfl
        rw [List.length_drop] at hDropNil
        have hOffEq : off = colOrder.length := by omega
        refine ⟨r, curG, U, Uinv, hrLt, hUG, hUinvU, ?_⟩
        intro j i hri
        exact hFrontVanish j (hOffEq ▸ j.isLt) i hri
  | cons col rest ih =>
      intro r off curG U Uinv acc posList
        hrk hOffLe hColsEq hPosLen hAccEq hPosPw hPosLtOff
        hUG hUUinv hUinvU hUnit hPrefVanish hFrontVanish
      rw [mripLoop]
      by_cases hDone : k ≤ r
      · simp only [hDone, ↓reduceDIte]
        have hrEq : r = k := by omega
        exact ⟨posList, hPosLen.trans hrEq, hAccEq, hPosPw, hUG, hUUinv, hUinvU, hUnit, hPrefVanish⟩
      · simp only [hDone, ↓reduceDIte]
        have hrLt : r < k := Nat.lt_of_not_le hDone
        have hOffLt : off < colOrder.length := by
          have hLenPos : 0 < (colOrder.drop off).length := by
            rw [← hColsEq]; simp
          rw [List.length_drop] at hLenPos
          omega
        have hDropCons : colOrder.drop off = colOrder[off] :: colOrder.drop (off + 1) :=
          List.drop_eq_getElem_cons hOffLt
        have hPair : col :: rest = colOrder[off] :: colOrder.drop (off + 1) :=
          hColsEq.trans hDropCons
        injection hPair with hColEq hRestEq
        let curIdx : Fin colOrder.length := ⟨off, hOffLt⟩
        have hColIdx : col = colOrder.get curIdx := hColEq
        cases hFind : mripFindPivotRow curG r col with
        | none =>
            dsimp only
            have hNoneAll := list_find?_none_prop hFind
            have hColZero : ∀ i : Fin k, r ≤ i.val → curG i col = false := by
              intro i hri
              have hF := hNoneAll i (mem_finRange i)
              simp only [hri, decide_true, Bool.true_and] at hF
              exact hF
            have hFrontNext : ∀ (j : Fin colOrder.length),
                j.val < off + 1 → ∀ i : Fin k, r ≤ i.val → curG i (colOrder.get j) = false := by
              intro j hj i hri
              by_cases hjLt : j.val < off
              · exact hFrontVanish j hjLt i hri
              · have hjEq : j = curIdx := Fin.ext (by dsimp only [curIdx]; omega)
                rw [hjEq, ← hColIdx]
                exact hColZero i hri
            exact ih r (off + 1) curG U Uinv acc posList
              hrk (by omega) hRestEq hPosLen hAccEq hPosPw
              (fun idx hIn => Nat.lt_trans (hPosLtOff idx hIn) (Nat.lt_succ_self off))
              hUG hUUinv hUinvU hUnit hPrefVanish hFrontNext
        | some p =>
            dsimp only
            rcases list_find?_some_prop hFind with ⟨_, hpCond⟩
            simp only [Bool.and_eq_true, decide_eq_true_eq] at hpCond
            rcases hpCond with ⟨hrp, hPivTrue⟩
            let rFin : Fin k := ⟨r, hrLt⟩
            let S : BinMat k k := elemSwapMat rFin p
            let gSw : BinMat k n := binSwapRows rFin p curG
            let uSw : BinMat k k := binSwapRows rFin p U
            let uiSw : BinMat k k := binSwapCols rFin p Uinv
            have hgSwEq : gSw = binMatMul S curG := binSwapRows_eq_mul rFin p curG
            have huSwEq : uSw = binMatMul S U := binSwapRows_eq_mul rFin p U
            have huiSwEq : uiSw = binMatMul Uinv S := binSwapCols_eq_mul rFin p Uinv
            have hGswPiv : gSw rFin col = true := by
              dsimp only [gSw, binSwapRows]
              simp [hPivTrue]
            let E : BinMat k k := elemElimMat rFin col gSw
            let gElim : BinMat k n := binElimRowsG rFin col gSw
            let uElim : BinMat k k := binElimRowsU rFin col gSw uSw
            let uiElim : BinMat k k := binElimColsUinv rFin col gSw uiSw
            have hgElimEq : gElim = binMatMul E gSw := binElimRowsG_eq_mul rFin col gSw
            have huElimEq : uElim = binMatMul E uSw := binElimRowsU_eq_mul rFin col gSw uSw
            have huiElimEq : uiElim = binMatMul uiSw E := binElimColsUinv_eq_mul rFin col gSw uiSw
            have hSS : binMatMul S S = binMatId k := elemSwapMat_involution rFin p
            have hEE : binMatMul E E = binMatId k := elemElimMat_involution rFin col gSw hGswPiv
            have hUG' : binMatMul uElim G = gElim := by
              simp only [huElimEq, huSwEq, hgElimEq, hgSwEq, binMatMul_assoc, hUG]
            have hUUinv' : binMatMul uElim uiElim = binMatId k := by
              rw [huElimEq, huSwEq, huiElimEq, huiSwEq]
              calc binMatMul (binMatMul E (binMatMul S U)) (binMatMul (binMatMul Uinv S) E)
                  = binMatMul E (binMatMul (binMatMul S (binMatMul (binMatMul U Uinv) S)) E) := by
                      simp only [binMatMul_assoc]
                _ = binMatMul E (binMatMul (binMatMul S (binMatMul (binMatId k) S)) E) := by rw [hUUinv]
                _ = binMatMul E (binMatMul (binMatMul S S) E) := by rw [binMatMul_id_left]
                _ = binMatMul E (binMatMul (binMatId k) E) := by rw [hSS]
                _ = binMatMul E E := by rw [binMatMul_id_left]
                _ = binMatId k := hEE
            have hUinvU' : binMatMul uiElim uElim = binMatId k := by
              rw [huElimEq, huSwEq, huiElimEq, huiSwEq]
              calc binMatMul (binMatMul (binMatMul Uinv S) E) (binMatMul E (binMatMul S U))
                  = binMatMul Uinv (binMatMul S (binMatMul (binMatMul E E) (binMatMul S U))) := by
                      simp only [binMatMul_assoc]
                _ = binMatMul Uinv (binMatMul S (binMatMul (binMatId k) (binMatMul S U))) := by rw [hEE]
                _ = binMatMul Uinv (binMatMul (binMatMul S S) U) := by
                      rw [binMatMul_id_left, ← binMatMul_assoc S S U]
                _ = binMatMul Uinv (binMatMul (binMatId k) U) := by rw [hSS]
                _ = binMatMul Uinv U := by rw [binMatMul_id_left]
                _ = binMatId k := hUinvU
            have hPreserveZero : ∀ (m0 : Nat) (c : Fin n),
                m0 ≤ r →
                (∀ i : Fin k, m0 ≤ i.val → curG i c = false) →
                (∀ i : Fin k, m0 ≤ i.val → gElim i c = false) := by
              intro m0 c hm0 hCz
              have hSwZ : ∀ i : Fin k, m0 ≤ i.val → gSw i c = false := by
                intro i hmi
                dsimp only [gSw, binSwapRows]
                by_cases h1 : i == rFin
                · simp only [h1, ↓reduceIte]
                  exact hCz p (by omega)
                · by_cases h2 : i == p
                  · simp only [h1, h2, Bool.false_eq_true, ↓reduceIte]
                    exact hCz rFin hm0
                  · simp only [h1, h2, Bool.false_eq_true, ↓reduceIte]
                    exact hCz i hmi
              intro i hmi
              dsimp only [gElim, binElimRowsG]
              have hi0 : gSw i c = false := hSwZ i hmi
              have hr0 : gSw rFin c = false := hSwZ rFin hm0
              rw [hi0, hr0]
              cases (i != rFin && gSw i col) <;> rfl
            have hNewColUnit : ∀ i : Fin k, gElim i col = (i.val == r) := by
              intro i
              dsimp only [gElim, binElimRowsG]
              by_cases hi : i == rFin
              · have hiEq : i = rFin := beq_iff_eq.mp hi
                rw [hiEq]
                have hSelfF : (rFin != rFin && gSw rFin col) = false := by simp
                have hValTrue : (rFin.val == r) = true := by simp [rFin]
                rw [hSelfF, hValTrue]
                simp [hGswPiv]
              · have hneV : (i.val == r) = false := by
                  apply beq_false_of_ne
                  intro hv; exact hi (beq_iff_eq.mpr (Fin.ext hv))
                have hBne : (i != rFin) = true :=
                  bne_iff_ne.mpr (fun e => hi (beq_iff_eq.mpr e))
                rw [hneV, hBne, Bool.true_and, hGswPiv]
                cases gSw i col <;> rfl
            let posNext : List (Fin colOrder.length) := posList ++ [curIdx]
            have hPosNextLen : posNext.length = r + 1 := by
              simp [posNext, hPosLen]
            have hAccNext : (col :: acc).reverse = posNext.map colOrder.get := by
              simp [posNext, List.reverse_cons, hAccEq, hColIdx]
            have hPosNextPw : posNext.Pairwise (fun a b => a.val < b.val) := by
              dsimp only [posNext]
              rw [List.pairwise_append]
              refine ⟨hPosPw, List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil, ?_⟩
              intro a ha b hb
              simp only [List.mem_singleton] at hb
              subst hb
              exact hPosLtOff a ha
            have hPosNextLt : ∀ idx ∈ posNext, idx.val < off + 1 := by
              intro idx hIn
              simp only [posNext, List.mem_append, List.mem_singleton] at hIn
              rcases hIn with hOld | rfl
              · exact Nat.lt_trans (hPosLtOff idx hOld) (Nat.lt_succ_self off)
              · exact Nat.lt_succ_self off
            have hUnitNext : ∀ (m : Nat) (hm : m < posNext.length) (i : Fin k),
                gElim i (colOrder.get (posNext[m])) = (i.val == m) := by
              intro m hm i
              by_cases hmr : m < posList.length
              · have hGet : posNext[m] = posList[m] := List.getElem_append_left hmr
                rw [hGet]
                let cm := colOrder.get (posList[m])
                have hmrVal : m < r := hPosLen ▸ hmr
                have hSwUnit : ∀ t : Fin k, gSw t cm = (t.val == m) := by
                  intro t
                  dsimp only [gSw, binSwapRows, cm]
                  by_cases h1 : t == rFin
                  · have htEq : t = rFin := beq_iff_eq.mp h1
                    rw [htEq]
                    simp only [beq_self_eq_true, ↓reduceIte]
                    rw [hUnit m hmr p]
                    have hpNe : p.val ≠ m := by omega
                    have hrNe : rFin.val ≠ m := by dsimp only [rFin]; omega
                    rw [beq_false_of_ne hpNe, beq_false_of_ne hrNe]
                  · by_cases h2 : t == p
                    · have htEq : t = p := beq_iff_eq.mp h2
                      simp only [h1, h2, Bool.false_eq_true, ↓reduceIte]
                      rw [htEq, hUnit m hmr rFin]
                      have hrNe : rFin.val ≠ m := by dsimp only [rFin]; omega
                      have hpNe : p.val ≠ m := by omega
                      rw [beq_false_of_ne hrNe, beq_false_of_ne hpNe]
                    · simp only [h1, h2, Bool.false_eq_true, ↓reduceIte]
                      exact hUnit m hmr t
                dsimp only [gElim, binElimRowsG]
                have hrFalse : gSw rFin cm = false := by
                  rw [hSwUnit rFin]
                  exact beq_false_of_ne (by dsimp only [rFin]; omega)
                rw [hrFalse, hSwUnit i]
                cases (i != rFin && gSw i col) <;> simp
              · have hmEq : m = posList.length := by
                  rw [hPosNextLen] at hm; omega
                have hGet : posNext[m] = curIdx := by
                  dsimp only [posNext]
                  subst hmEq
                  simp
                rw [hGet, ← hColIdx, hmEq, hPosLen]
                exact hNewColUnit i
            have hPrefNext : ∀ (m : Nat) (hm : m < posNext.length) (j : Fin colOrder.length),
                j.val < (posNext[m]).val → ∀ i : Fin k, m ≤ i.val → gElim i (colOrder.get j) = false := by
              intro m hm j hjLt i hmi
              by_cases hmr : m < posList.length
              · have hGet : posNext[m] = posList[m] := List.getElem_append_left hmr
                rw [hGet] at hjLt
                have hmrLe : m ≤ r := by omega
                exact hPreserveZero m (colOrder.get j) hmrLe (hPrefVanish m hmr j hjLt) i hmi
              · have hmEq : m = posList.length := by
                  rw [hPosNextLen] at hm; omega
                have hGet : posNext[m] = curIdx := by
                  dsimp only [posNext]
                  subst hmEq
                  simp
                rw [hGet] at hjLt
                rw [hmEq, hPosLen] at hmi
                exact hPreserveZero r (colOrder.get j) (Nat.le_refl r) (hFrontVanish j hjLt) i hmi
            have hFrontNext : ∀ (j : Fin colOrder.length),
                j.val < off + 1 → ∀ i : Fin k, r + 1 ≤ i.val → gElim i (colOrder.get j) = false := by
              intro j hjLt i hri
              by_cases hjOld : j.val < off
              · exact hPreserveZero r (colOrder.get j) (Nat.le_refl r) (hFrontVanish j hjOld) i (by omega)
              · have hjEq : j = curIdx := Fin.ext (by dsimp only [curIdx]; omega)
                rw [hjEq, ← hColIdx, hNewColUnit i]
                exact beq_false_of_ne (by omega)
            exact ih (r + 1) (off + 1) gElim uElim uiElim (col :: acc) posNext
              (by omega) (by omega) hRestEq hPosNextLen hAccNext hPosNextPw hPosNextLt
              hUG' hUUinv' hUinvU' hUnitNext hPrefNext hFrontNext

/-- Theorem 43 (`mrip_transform_invertible`):
    1. Every full-rank `k`-row matrix `G` whose reliability proposal `colOrder` covers a `k`-column
       basis is accepted by `mripTransform` (`mripTransform G colOrder ≠ none`).
    2. Every accepted `mripTransform G colOrder = some (G', U, Uinv, sel)` produces an invertible
       `U` (`U * Uinv = I_k`, `Uinv * U = I_k`) with `G' = U * G`, `k` selected independent columns
       with `(U G)_I = I_k`, and exact row-space (codeword image) preservation `{u G} = {v G'}`. -/
theorem mrip_transform_invertible {k n : Nat}
    (G : BinMat k n) (colOrder : List (Fin n)) :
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
          (∃ v : Fin k → Bool, w = binVecMatMul v G'))) := by
  have hInit := mripLoop_spec G colOrder colOrder 0 0 G (binMatId k) (binMatId k) [] []
    (Nat.zero_le k) (Nat.zero_le _) rfl rfl rfl List.Pairwise.nil
    (fun _ h => nomatch h)
    (binMatMul_id_left G) (binMatMul_id_left _) (binMatMul_id_left _)
    (fun _ hm => nomatch hm)
    (fun _ hm => nomatch hm)
    (fun _ hj => by omega)
  constructor
  · rintro ⟨basis, hInd, hInOrder⟩
    cases hRes : mripTransform G colOrder with
    | some quad =>
        rcases quad with ⟨G', U, Uinv, sel⟩
        exact ⟨G', U, Uinv, sel, rfl⟩
    | none =>
        unfold mripTransform at hRes
        rw [hRes] at hInit
        rcases hInit with ⟨rStop, Gstop, Ustop, UinvStop, hrLt, hUGs, hUinvUs, hZeroRows⟩
        -- Map each basis a to an index in colOrder
        have hIdx : ∀ a : Fin k, ∃ j : Fin colOrder.length, colOrder.get j = basis a := by
          intro a
          rcases List.getElem_of_mem (hInOrder a) with ⟨idx, hlt, hEq⟩
          exact ⟨⟨idx, hlt⟩, hEq⟩
        let Mtop : BinMat rStop k := fun i a =>
          Gstop ⟨i.val, Nat.lt_trans i.isLt hrLt⟩ (basis a)
        rcases binMat_wide_nontrivial_ker rStop k hrLt Mtop with ⟨coeff, ⟨a0, ha0⟩, hKerTop⟩
        have hIndStop : binColsIndep Gstop basis := by
          rw [← hUGs]
          exact binColsIndep_mul_left Ustop UinvStop hUinvUs G basis hInd
        have hAllRowsZero : ∀ i : Fin k, binDot (fun a => Gstop i (basis a)) coeff = false := by
          intro i
          by_cases hiLt : i.val < rStop
          · exact hKerTop ⟨i.val, hiLt⟩
          · have hRowZ : (fun a : Fin k => Gstop i (basis a)) = (fun _ => false) := by
              funext a
              rcases hIdx a with ⟨ja, hja⟩
              rw [← hja]
              exact hZeroRows ja i (by omega)
            rw [hRowZ]
            exact binDot_zero_left coeff
        have hFalse := hIndStop coeff hAllRowsZero a0
        rw [ha0] at hFalse
        nomatch hFalse
  · intro G' U Uinv sel hRes
    unfold mripTransform at hRes
    rw [hRes] at hInit
    rcases hInit with ⟨posFinal, hPosLen, hSelEq, _, hUG, hUUinv, hUinvU, hUnit, _⟩
    have hLen : sel.length = k := by
      rw [hSelEq, List.length_map, hPosLen]
    refine ⟨hLen, ?_⟩
    intro selFn
    have hSelFnEq : ∀ m : Fin k,
        selFn m = colOrder.get (posFinal[m.val]'(by rw [hPosLen]; exact m.isLt)) := by
      intro m
      dsimp only [selFn]
      simp [hSelEq]
    have hSubId : ∀ i m : Fin k, G' i (selFn m) = binMatId k i m := by
      intro i m
      rw [hSelFnEq m]
      exact hUnit m.val (by rw [hPosLen]; exact m.isLt) i
    have hSelInd : binColsIndep G selFn := by
      have hGeq : G = binMatMul Uinv G' := by
        rw [← hUG, ← binMatMul_assoc, hUinvU, binMatMul_id_left]
      rw [hGeq]
      apply binColsIndep_mul_left Uinv U hUUinv G' selFn
      intro coeff hZero m
      have hm := hZero m
      have hRow : (fun j : Fin k => G' m (selFn j)) = (fun j : Fin k => j == m) := by
        funext j
        rw [hSubId m j, binMatId, fin_val_beq_eq]
        by_cases hjm : m = j
        · subst hjm; simp
        · rw [beq_false_of_ne hjm, beq_false_of_ne (fun e => hjm e.symm)]
      rw [hRow, binDot_delta_left] at hm
      exact hm
    refine ⟨hUG, hUUinv, hUinvU, hSubId, hSelInd, ?_⟩
    intro w
    constructor
    · rintro ⟨u, rfl⟩
      refine ⟨binVecMatMul u Uinv, ?_⟩
      rw [← hUG, binVecMatMul_mul, ← binVecMatMul_mul u Uinv U, hUinvU, binVecMatMul_id]
    · rintro ⟨v, rfl⟩
      refine ⟨binVecMatMul v U, ?_⟩
      rw [← hUG, binVecMatMul_mul]

/-! ### 3b. Theorem 44 (`mrip_weight_maximal`) -/

private def insByKey {α : Type} (key : α → Nat) (x : α) : List α → List α
  | [] => [x]
  | y :: ys => if key x ≤ key y then x :: y :: ys else y :: insByKey key x ys

private def sortByKey {α : Type} (key : α → Nat) : List α → List α
  | [] => []
  | x :: xs => insByKey key x (sortByKey key xs)

private theorem mem_insByKey {α : Type} (key : α → Nat) (x z : α) :
    ∀ ys : List α, z ∈ insByKey key x ys ↔ (z = x ∨ z ∈ ys)
  | [] => by simp [insByKey]
  | y :: ys => by
      simp only [insByKey]
      split
      · simp
      · simp only [List.mem_cons, mem_insByKey key x z ys]
        constructor
        · rintro (rfl | rfl | h); exact Or.inr (Or.inl rfl); exact Or.inl rfl; exact Or.inr (Or.inr h)
        · rintro (rfl | rfl | h); exact Or.inr (Or.inl rfl); exact Or.inl rfl; exact Or.inr (Or.inr h)

private theorem mem_sortByKey {α : Type} (key : α → Nat) (z : α) :
    ∀ xs : List α, z ∈ sortByKey key xs ↔ z ∈ xs
  | [] => Iff.rfl
  | x :: xs => by
      simp only [sortByKey, mem_insByKey, mem_sortByKey key z xs, List.mem_cons]

private theorem length_insByKey {α : Type} (key : α → Nat) (x : α) :
    ∀ ys : List α, (insByKey key x ys).length = ys.length + 1
  | [] => rfl
  | y :: ys => by
      simp only [insByKey]
      split
      · rfl
      · simp [length_insByKey key x ys]

private theorem length_sortByKey {α : Type} (key : α → Nat) :
    ∀ xs : List α, (sortByKey key xs).length = xs.length
  | [] => rfl
  | x :: xs => by
      simp [sortByKey, length_insByKey, length_sortByKey key xs]

private theorem nodup_insByKey {α : Type} (key : α → Nat) {x : α} {ys : List α}
    (hx : x ∉ ys) (hNd : ys.Nodup) : (insByKey key x ys).Nodup := by
  induction ys with
  | nil => exact List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | cons y yr ih =>
      rw [List.nodup_cons] at hNd
      have hxy : x ≠ y := fun e => hx (by simp [e])
      have hxYr : x ∉ yr := fun h => hx (by simp [h])
      simp only [insByKey]
      split
      · rw [List.nodup_cons]
        refine ⟨?_, List.nodup_cons.mpr hNd⟩
        intro hIn
        rcases List.mem_cons.mp hIn with rfl | hInYr
        · exact hxy rfl
        · exact hxYr hInYr
      · rw [List.nodup_cons]
        refine ⟨?_, ih hxYr hNd.2⟩
        intro hIn
        rcases (mem_insByKey key x y yr).mp hIn with hEq | hInYr
        · exact hxy hEq.symm
        · exact hNd.1 hInYr

private theorem nodup_sortByKey {α : Type} (key : α → Nat) :
    ∀ {xs : List α}, xs.Nodup → (sortByKey key xs).Nodup
  | [], _ => List.Pairwise.nil
  | x :: xs, hNd => by
      rw [List.nodup_cons] at hNd
      have hxNot : x ∉ sortByKey key xs := fun h => hNd.1 ((mem_sortByKey key x xs).mp h)
      exact nodup_insByKey key hxNot (nodup_sortByKey key hNd.2)

private theorem pairwise_insByKey {α : Type} (key : α → Nat) (x : α) :
    ∀ {ys : List α}, ys.Pairwise (fun a b => key a ≤ key b) →
      (insByKey key x ys).Pairwise (fun a b => key a ≤ key b)
  | [], _ => List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | y :: yr, hPw => by
      rw [List.pairwise_cons] at hPw
      simp only [insByKey]
      by_cases hle : key x ≤ key y
      · simp only [hle, ↓reduceIte, List.pairwise_cons]
        refine ⟨?_, hPw⟩
        intro z hz
        rcases List.mem_cons.mp hz with rfl | hIn
        · exact hle
        · exact Nat.le_trans hle (hPw.1 z hIn)
      · simp only [hle, ↓reduceIte, List.pairwise_cons]
        refine ⟨?_, pairwise_insByKey key x hPw.2⟩
        intro z hz
        rcases (mem_insByKey key x z yr).mp hz with rfl | hIn
        · omega
        · exact hPw.1 z hIn

private theorem pairwise_sortByKey {α : Type} (key : α → Nat) :
    ∀ xs : List α, (sortByKey key xs).Pairwise (fun a b => key a ≤ key b)
  | [] => List.Pairwise.nil
  | x :: xs => pairwise_insByKey key x (pairwise_sortByKey key xs)

private theorem pairwise_getElem_rel {α : Type} {R : α → α → Prop} :
    ∀ {xs : List α}, xs.Pairwise R →
      ∀ (i j : Nat) (hi : i < xs.length) (hj : j < xs.length), i < j → R xs[i] xs[j]
  | [], _, _, _, hi, _, _ => nomatch hi
  | x :: xs, hPw, 0, j + 1, _, hj, _ => by
      rw [List.pairwise_cons] at hPw
      exact hPw.1 (xs[j]'(Nat.lt_of_succ_lt_succ hj)) (List.getElem_mem _)
  | _ :: xs, hPw, i + 1, j + 1, hi, hj, hij => by
      rw [List.pairwise_cons] at hPw
      exact pairwise_getElem_rel hPw.2 i j (Nat.lt_of_succ_lt_succ hi)
        (Nat.lt_of_succ_lt_succ hj) (Nat.lt_of_succ_lt_succ hij)

private theorem foldl_int_add_init {α : Type} :
    ∀ (xs : List α) (f : α → Int) (init : Int),
      xs.foldl (fun acc x => acc + f x) init =
        init + xs.foldl (fun acc x => acc + f x) 0
  | [], _, init => by simp
  | x :: xs, f, init => by
      simp only [List.foldl_cons, Int.zero_add]
      rw [foldl_int_add_init xs f (init + f x), foldl_int_add_init xs f (f x), Int.add_assoc]

private theorem foldl_int_add_perm_nodup {α : Type} [DecidableEq α] :
    ∀ (xs ys : List α) (f : α → Int),
      xs.Nodup → ys.Nodup → (∀ z, z ∈ xs ↔ z ∈ ys) →
      xs.foldl (fun acc x => acc + f x) 0 =
        ys.foldl (fun acc x => acc + f x) 0
  | [], ys, _, _, _, hMem => by
      cases ys with
      | nil => rfl
      | cons y _ =>
          have hy : y ∈ ([] : List α) := (hMem y).mpr (by simp)
          nomatch hy
  | x :: xs, ys, f, hNdX, hNdY, hMem => by
      rw [List.nodup_cons] at hNdX
      rcases hNdX with ⟨hxNot, hNdXs⟩
      simp only [List.foldl_cons, Int.zero_add]
      rw [foldl_int_add_init]
      have hxInY : x ∈ ys := (hMem x).mp (by simp)
      have hSplitY : ∀ (zs : List α), zs.Nodup → x ∈ zs →
          zs.foldl (fun acc z => acc + f z) 0 =
            f x + (zs.filter (· != x)).foldl (fun acc z => acc + f z) 0 := by
        intro zs
        induction zs with
        | nil => intro _ hm; nomatch hm
        | cons z zr ih =>
            intro hNdZ hmZ
            rw [List.nodup_cons] at hNdZ
            simp only [List.foldl_cons, Int.zero_add, List.filter]
            rw [foldl_int_add_init]
            by_cases hzx : z == x
            · have hEq : z = x := beq_iff_eq.mp hzx
              subst hEq
              simp only [bne_self_eq_false]
              congr 1
              have hFiltId : zr.filter (· != z) = zr := by
                rw [List.filter_eq_self]
                intro u hu
                exact bne_iff_ne.mpr (fun e => hNdZ.1 (e ▸ hu))
              rw [hFiltId]
            · have hNe : z ≠ x := fun e => hzx (beq_iff_eq.mpr e)
              have hBne : (z != x) = true := bne_iff_ne.mpr hNe
              rcases List.mem_cons.mp hmZ with rfl | hmZr
              · exact False.elim (hNe rfl)
              · simp only [hBne, List.foldl_cons, Int.zero_add]
                rw [foldl_int_add_init (zr.filter (· != x)), ih hNdZ.2 hmZr]
                omega
      rw [hSplitY ys hNdY hxInY]
      congr 1
      apply foldl_int_add_perm_nodup xs (ys.filter (· != x)) f hNdXs
        (List.Pairwise.sublist List.filter_sublist hNdY)
      intro z
      rw [List.mem_filter]
      constructor
      · intro hzx
        have hne : z ≠ x := fun e => hxNot (e ▸ hzx)
        exact ⟨(hMem z).mp (by simp [hzx]), bne_iff_ne.mpr hne⟩
      · rintro ⟨hInY, hBne⟩
        have hne : z ≠ x := bne_iff_ne.mp hBne
        rcases List.mem_cons.mp ((hMem z).mpr hInY) with rfl | hInXs
        · exact False.elim (hne rfl)
        · exact hInXs

private theorem sumFinInt_le {m : Nat} (f g : Fin m → Int)
    (hle : ∀ i : Fin m, f i ≤ g i) :
    sumFinInt f ≤ sumFinInt g := by
  unfold sumFinInt
  generalize (List.finRange m) = xs
  induction xs with
  | nil => exact Int.le_refl 0
  | cons x xr ih =>
      simp only [List.foldl_cons, Int.zero_add]
      rw [foldl_int_add_init xr f (f x), foldl_int_add_init xr g (g x)]
      have hx := hle x
      omega

private def firstColIdx {n : Nat} (colOrder : List (Fin n)) (c : Fin n)
    (hMem : c ∈ colOrder) : Fin colOrder.length :=
  match colOrder with
  | [] => nomatch hMem
  | x :: xs =>
      if hxc : x = c then
        ⟨0, by simp⟩
      else
        have hInXs : c ∈ xs := by
          rcases List.mem_cons.mp hMem with rfl | hRest
          · exact False.elim (hxc rfl)
          · exact hRest
        let sub := firstColIdx xs c hInXs
        ⟨sub.val + 1, Nat.succ_lt_succ sub.isLt⟩

private theorem firstColIdx_spec {n : Nat} :
    ∀ (colOrder : List (Fin n)) (c : Fin n) (hMem : c ∈ colOrder),
      colOrder[firstColIdx colOrder c hMem] = c
  | [], _, hMem => nomatch hMem
  | x :: xs, c, hMem => by
      unfold firstColIdx
      by_cases hxc : x = c
      · simp [hxc]
      · simp only [hxc, ↓reduceDIte]
        exact firstColIdx_spec xs c _

/-- Theorem 44 (`mrip_weight_maximal`):
    When `colOrder` is ordered by nonincreasing proposal reliability `w : Fin n → Int`,
    the `k` independent columns selected by `mripTransform G colOrder` maximize the sum of
    proposal reliabilities among all `k`-column `GF(2)` bases covered by `colOrder`. -/
theorem mrip_weight_maximal {k n : Nat}
    (G : BinMat k n) (colOrder : List (Fin n)) (w : Fin n → Int)
    (hSortedW : ∀ (i j : Fin colOrder.length), i.val ≤ j.val → w (colOrder[j]) ≤ w (colOrder[i]))
    (G' : BinMat k n) (U Uinv : BinMat k k) (sel : List (Fin n))
    (hMrip : mripTransform G colOrder = some (G', U, Uinv, sel))
    (alt : Fin k → Fin n)
    (hAltInd : binColsIndep G alt)
    (hAltInOrder : ∀ a : Fin k, alt a ∈ colOrder) :
    ∃ hLen : sel.length = k,
      let selFn : Fin k → Fin n := fun m => sel[m.val]'(by rw [hLen]; exact m.isLt)
      sumFinInt (fun a => w (alt a)) ≤ sumFinInt (fun m => w (selFn m)) := by
  have hInit := mripLoop_spec G colOrder colOrder 0 0 G (binMatId k) (binMatId k) [] []
    (Nat.zero_le k) (Nat.zero_le _) rfl rfl rfl List.Pairwise.nil
    (fun _ h => nomatch h)
    (binMatMul_id_left G) (binMatMul_id_left _) (binMatMul_id_left _)
    (fun _ hm => nomatch hm)
    (fun _ hm => nomatch hm)
    (fun _ hj => by omega)
  unfold mripTransform at hMrip
  rw [hMrip] at hInit
  rcases hInit with ⟨posFinal, hPosLen, hSelEq, _, hUG, _, hUinvU, _, hPrefVanish⟩
  have hLen : sel.length = k := by rw [hSelEq, List.length_map, hPosLen]
  refine ⟨hLen, ?_⟩
  intro selFn
  let idxOfAlt : Fin k → Fin colOrder.length := fun a => firstColIdx colOrder (alt a) (hAltInOrder a)
  have hIdxSpec : ∀ a : Fin k, colOrder.get (idxOfAlt a) = alt a :=
    fun a => firstColIdx_spec colOrder (alt a) (hAltInOrder a)
  let sortedA : List (Fin k) := sortByKey (fun a => (idxOfAlt a).val) (List.finRange k)
  have hSortLen : sortedA.length = k := by
    dsimp only [sortedA]
    rw [length_sortByKey, List.length_finRange]
  have hSortNd : sortedA.Nodup := nodup_sortByKey _ (finRange_nodup k)
  have hSortMem : ∀ a : Fin k, a ∈ sortedA := by
    intro a
    dsimp only [sortedA]
    rw [mem_sortByKey]
    exact mem_finRange a
  have hSortPw : sortedA.Pairwise (fun a b => (idxOfAlt a).val ≤ (idxOfAlt b).val) :=
    pairwise_sortByKey _ (List.finRange k)
  let σ : Fin k → Fin k := fun m => sortedA[m.val]'(by rw [hSortLen]; exact m.isLt)
  have hSigmaInj : ∀ m1 m2 : Fin k, σ m1 = σ m2 → m1 = m2 := by
    intro m1 m2 hEq
    by_cases hm : m1 = m2
    · exact hm
    · exfalso
      by_cases hlt : m1.val < m2.val
      · exact pairwise_getElem_rel hSortNd m1.val m2.val
          (by rw [hSortLen]; exact m1.isLt) (by rw [hSortLen]; exact m2.isLt) hlt hEq
      · have hgt : m2.val < m1.val := by
          have hneV : m1.val ≠ m2.val := fun hv => hm (Fin.ext hv)
          omega
        exact pairwise_getElem_rel hSortNd m2.val m1.val
          (by rw [hSortLen]; exact m2.isLt) (by rw [hSortLen]; exact m1.isLt) hgt hEq.symm
  -- Prove binColsIndep G' (alt ∘ σ)
  have hIndG' : binColsIndep G' (fun m => alt (σ m)) := by
    have hIndOrig : binColsIndep G (fun m => alt (σ m)) := by
      intro c0 hZero m
      let cPush : Fin k → Bool := fun a =>
        match (List.finRange k).find? (fun m' => σ m' == a) with
        | some m' => c0 m'
        | none => false
      have hPushEq : ∀ m' : Fin k, cPush (σ m') = c0 m' := by
        intro m'
        dsimp only [cPush]
        cases hF : (List.finRange k).find? (fun u => σ u == σ m') with
        | none =>
            have hFalse := list_find?_none_prop hF m' (mem_finRange m')
            simp at hFalse
        | some u =>
            rcases list_find?_some_prop hF with ⟨_, huEq⟩
            have hEq : u = m' := hSigmaInj u m' (beq_iff_eq.mp huEq)
            rw [hEq]
      have hZeroOrig : ∀ i : Fin k, binDot (fun a => G i (alt a)) cPush = false := by
        intro i
        rw [← hZero i]
        unfold binDot
        have hMapPerm :
            (List.finRange k).foldl (fun acc a => xor acc (G i (alt a) && cPush a)) false =
              sortedA.foldl (fun acc a => xor acc (G i (alt a) && cPush a)) false := by
          apply foldl_xor_perm_nodup _ _ _ (finRange_nodup k) hSortNd
          intro a; simp [hSortMem a]
        rw [hMapPerm]
        have hSortEqMap : sortedA = (List.finRange k).map σ := by
          apply List.ext_getElem
          · simp [hSortLen]
          · intro idx h1 h2; simp [σ]
        rw [hSortEqMap]
        have hFoldMap : ∀ (xs : List (Fin k)) (acc : Bool),
            (xs.map σ).foldl (fun ac a => xor ac (G i (alt a) && cPush a)) acc =
              xs.foldl (fun ac m' => xor ac (G i (alt (σ m')) && c0 m')) acc := by
          intro xs
          induction xs with
          | nil => intro _; rfl
          | cons u us ih =>
              intro acc
              simp only [List.map_cons, List.foldl_cons, hPushEq u]
              exact ih _
        exact hFoldMap (List.finRange k) false
      have hPushZero := hAltInd cPush hZeroOrig (σ m)
      rw [hPushEq m] at hPushZero
      exact hPushZero
    rw [← hUG]
    exact binColsIndep_mul_left U Uinv hUinvU G (fun m => alt (σ m)) hIndOrig
  -- Pointwise index dominance: posFinal[m] <= idxOfAlt (σ m)
  have hPosDom : ∀ m : Fin k,
      (posFinal[m.val]'(by rw [hPosLen]; exact m.isLt)).val ≤ (idxOfAlt (σ m)).val := by
    intro m
    apply Classical.byContradiction
    intro hNotLe
    have hLtPos : (idxOfAlt (σ m)).val < (posFinal[m.val]'(by rw [hPosLen]; exact m.isLt)).val := by
      omega
    -- All t : Fin (m.val + 1) satisfy idxOfAlt (σ t) <= idxOfAlt (σ m) < posFinal[m]
    let embM : Fin (m.val + 1) → Fin k := fun t => ⟨t.val, Nat.lt_of_lt_of_le t.isLt m.isLt⟩
    have hSubLt : ∀ t : Fin (m.val + 1),
        (idxOfAlt (σ (embM t))).val < (posFinal[m.val]'(by rw [hPosLen]; exact m.isLt)).val := by
      intro t
      by_cases htm : t.val = m.val
      · have hEq : embM t = m := Fin.ext htm
        rw [hEq]; exact hLtPos
      · have htLt : t.val < m.val := by omega
        have hLe : (idxOfAlt (σ (embM t))).val ≤ (idxOfAlt (σ m)).val :=
          pairwise_getElem_rel hSortPw t.val m.val
            (by rw [hSortLen]; exact (embM t).isLt)
            (by rw [hSortLen]; exact m.isLt) htLt
        omega
    let Msub : BinMat m.val (m.val + 1) := fun i t =>
      G' ⟨i.val, Nat.lt_trans i.isLt m.isLt⟩ (alt (σ (embM t)))
    rcases binMat_wide_nontrivial_ker m.val (m.val + 1) (Nat.lt_succ_self m.val) Msub with
      ⟨c0, ⟨t0, ht0⟩, hKerSub⟩
    let cPad : Fin k → Bool := fun a => if h : a.val < m.val + 1 then c0 ⟨a.val, h⟩ else false
    have hAllZero : ∀ i : Fin k, binDot (fun a => G' i (alt (σ a))) cPad = false := by
      intro i
      rw [binDot_zeroPad m.isLt (fun a => G' i (alt (σ a))) c0]
      by_cases him : i.val < m.val
      · exact hKerSub ⟨i.val, him⟩
      · have hRowZ : (fun t : Fin (m.val + 1) => G' i (alt (σ (embM t)))) = (fun _ => false) := by
          funext t
          rw [← hIdxSpec (σ (embM t))]
          exact hPrefVanish m.val (by rw [hPosLen]; exact m.isLt)
            (idxOfAlt (σ (embM t))) (hSubLt t) i (by omega)
        rw [hRowZ]
        exact binDot_zero_left c0
    have hFalse := hIndG' cPad hAllZero (embM t0)
    dsimp only [cPad, embM] at hFalse
    simp [t0.isLt, ht0] at hFalse
  -- Sum permutation + pointwise monotonicity
  have hSumPerm : sumFinInt (fun a => w (alt a)) = sumFinInt (fun m => w (alt (σ m))) := by
    unfold sumFinInt
    have hPerm1 :
        (List.finRange k).foldl (fun acc a => acc + w (alt a)) 0 =
          sortedA.foldl (fun acc a => acc + w (alt a)) 0 := by
      apply foldl_int_add_perm_nodup _ _ _ (finRange_nodup k) hSortNd
      intro a; simp [hSortMem a]
    rw [hPerm1]
    have hSortEqMap : sortedA = (List.finRange k).map σ := by
      apply List.ext_getElem
      · simp [hSortLen]
      · intro idx h1 h2; simp [σ]
    rw [hSortEqMap]
    have hFoldMap : ∀ (xs : List (Fin k)) (acc : Int),
        (xs.map σ).foldl (fun ac a => ac + w (alt a)) acc =
          xs.foldl (fun ac m => ac + w (alt (σ m))) acc := by
      intro xs
      induction xs with
      | nil => intro _; rfl
      | cons u us ih =>
          intro acc
          simp only [List.map_cons, List.foldl_cons]
          exact ih _
    exact hFoldMap (List.finRange k) 0
  rw [hSumPerm]
  apply sumFinInt_le
  intro m
  have hSelFnEq : selFn m = colOrder.get (posFinal[m.val]'(by rw [hPosLen]; exact m.isLt)) := by
    dsimp only [selFn]; simp [hSelEq]
  rw [hSelFnEq, ← hIdxSpec (σ m)]
  exact hSortedW (posFinal[m.val]'(by rw [hPosLen]; exact m.isLt)) (idxOfAlt (σ m)) (hPosDom m)

/-! ### 4. Reflected Gray OSD Shells & ML Early-Stop Sufficiency (Theorems 45 & 46) -/

private theorem boolListWeight_append :
    ∀ (xs ys : List Bool), boolListWeight (xs ++ ys) = boolListWeight xs + boolListWeight ys
  | [], _ => by simp [boolListWeight]
  | false :: xs, ys => by
      simp only [List.cons_append, boolListWeight, List.countP_cons]
      exact boolListWeight_append xs ys
  | true :: xs, ys => by
      simp only [List.cons_append, boolListWeight, List.countP_cons, beq_self_eq_true, ↓reduceIte]
      have h := boolListWeight_append xs ys
      unfold boolListWeight at h
      omega

private theorem boolListWeight_replicate_false :
    ∀ m : Nat, boolListWeight (List.replicate m false) = 0
  | 0 => rfl
  | m + 1 => boolListWeight_replicate_false m

private theorem eq_replicate_false_of_weight_zero :
    ∀ (bs : List Bool), boolListWeight bs = 0 → bs = List.replicate bs.length false
  | [], _ => rfl
  | false :: bs, h => by
      simp only [boolListWeight, List.countP_cons] at h
      simp only [List.length_cons, List.replicate]
      exact congrArg (false :: ·) (eq_replicate_false_of_weight_zero bs h)
  | true :: bs, h => by
      simp only [boolListWeight, List.countP_cons, beq_self_eq_true, ↓reduceIte] at h
      omega

private theorem list_snoc_cases {α : Type} :
    ∀ (xs : List α), xs = [] ∨ ∃ (init : List α) (last : α), xs = init ++ [last]
  | [] => Or.inl rfl
  | x :: xs => by
      rcases list_snoc_cases xs with rfl | ⟨init, last, rfl⟩
      · exact Or.inr ⟨[], x, rfl⟩
      · exact Or.inr ⟨x :: init, last, rfl⟩

private theorem list_snoc_inj {α : Type} :
    ∀ {xs ys : List α} {a b : α}, xs ++ [a] = ys ++ [b] → xs = ys ∧ a = b
  | [], [], a, b, h => by
      simp at h
      exact ⟨rfl, h⟩
  | [], y :: ys, a, b, h => by
      have hLen := congrArg List.length h
      simp at hLen
  | x :: xs, [], a, b, h => by
      have hLen := congrArg List.length h
      simp at hLen
  | x :: xs, y :: ys, a, b, h => by
      simp only [List.cons_append, List.cons.injEq] at h
      rcases h with ⟨rfl, hRest⟩
      rcases list_snoc_inj hRest with ⟨hxy, hab⟩
      exact ⟨congrArg (x :: ·) hxy, hab⟩

private theorem osdGrayLists_length :
    ∀ (m q : Nat), (osdGrayLists m q).length = natChoose m q
  | 0, 0 => rfl
  | 0, _ + 1 => rfl
  | m + 1, 0 => rfl
  | m + 1, w + 1 => by
      simp only [osdGrayLists, natChoose, List.length_append, List.length_map, List.length_reverse]
      rw [osdGrayLists_length m (w + 1), osdGrayLists_length m w]
      omega

private theorem osdGrayLists_mem_iff :
    ∀ (m q : Nat) (bs : List Bool),
      bs ∈ osdGrayLists m q ↔ (bs.length = m ∧ boolListWeight bs = q)
  | 0, 0, bs => by
      simp only [osdGrayLists, List.mem_singleton]
      constructor
      · rintro rfl; exact ⟨rfl, rfl⟩
      · rintro ⟨hLen, _⟩
        cases bs with
        | nil => rfl
        | cons _ _ => simp at hLen
  | 0, w + 1, bs => by
      simp only [osdGrayLists, List.not_mem_nil, false_iff]
      rintro ⟨hLen, hWt⟩
      cases bs with
      | nil => simp [boolListWeight] at hWt
      | cons _ _ => simp at hLen
  | m + 1, 0, bs => by
      simp only [osdGrayLists, List.mem_singleton]
      constructor
      · rintro rfl
        exact ⟨List.length_replicate, boolListWeight_replicate_false (m + 1)⟩
      · rintro ⟨hLen, hWt⟩
        have hRep := eq_replicate_false_of_weight_zero bs hWt
        rw [hLen] at hRep
        exact hRep
  | m + 1, w + 1, bs => by
      simp only [osdGrayLists, List.mem_append, List.mem_map, List.mem_reverse]
      constructor
      · rintro (⟨u, hu, rfl⟩ | ⟨u, hu, rfl⟩)
        · rcases (osdGrayLists_mem_iff m (w + 1) u).mp hu with ⟨hL, hW⟩
          rw [List.length_append, List.length_singleton, hL,
              boolListWeight_append, hW]
          exact ⟨rfl, rfl⟩
        · rcases (osdGrayLists_mem_iff m w u).mp hu with ⟨hL, hW⟩
          rw [List.length_append, List.length_singleton, hL,
              boolListWeight_append, hW]
          exact ⟨rfl, rfl⟩
      · rintro ⟨hLen, hWt⟩
        rcases list_snoc_cases bs with rfl | ⟨init, last, rfl⟩
        · simp at hLen
        · rw [List.length_append, List.length_singleton] at hLen
          have hInitLen : init.length = m := by omega
          rw [boolListWeight_append] at hWt
          cases last with
          | false =>
              have hwLast : boolListWeight [false] = 0 := rfl
              rw [hwLast, Nat.add_zero] at hWt
              left
              exact ⟨init, (osdGrayLists_mem_iff m (w + 1) init).mpr ⟨hInitLen, hWt⟩, rfl⟩
          | true =>
              have hwLast : boolListWeight [true] = 1 := rfl
              rw [hwLast] at hWt
              right
              exact ⟨init, (osdGrayLists_mem_iff m w init).mpr ⟨hInitLen, by omega⟩, rfl⟩

private theorem osdGrayLists_nodup :
    ∀ (m q : Nat), (osdGrayLists m q).Nodup
  | 0, 0 => List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | 0, _ + 1 => List.Pairwise.nil
  | m + 1, 0 => List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | m + 1, w + 1 => by
      simp only [osdGrayLists]
      rw [List.nodup_append]
      refine ⟨?_, ?_, ?_⟩
      · exact nodup_map_of_inj (fun bs => bs ++ [false]) (osdGrayLists_nodup m (w + 1))
          (fun a _ b _ hEq => (list_snoc_inj hEq).1)
      · exact nodup_map_of_inj (fun bs => bs ++ [true]) (nodup_reverse_osd (osdGrayLists_nodup m w))
          (fun a _ b _ hEq => (list_snoc_inj hEq).1)
      · intro x hx1 y hy2 hxy
        rw [List.mem_map] at hx1 hy2
        rcases hx1 with ⟨u1, _, rfl⟩
        rcases hy2 with ⟨u2, _, rfl⟩
        have hLast := (list_snoc_inj hxy).2
        nomatch hLast

/-- Theorem 45 (`osd_shell_complete`):
    Shell `q` (`osdGrayLists k q`) enumerates every length-`k`, weight-`q` pivot-change pattern
    without duplicates, has exact cardinality `natChoose k q`, and generates the exact `GF(2)`-linear
    wire delta image `binVecMatMul (hard ⊕ delta) G' = (hard G') ⊕ (delta G')` (with single-pivot
    flip XORing the corresponding row of `G'`). -/
theorem osd_shell_complete (k n q : Nat) (G' : BinMat k n) (hard : Fin k → Bool) :
    (osdGrayLists k q).length = natChoose k q ∧
    (osdGrayLists k q).Nodup ∧
    (∀ bs : List Bool, bs ∈ osdGrayLists k q ↔ (bs.length = k ∧ boolListWeight bs = q)) ∧
    (∀ delta : Fin k → Bool,
      binVecMatMul (fun i => xor (hard i) (delta i)) G' =
        fun j => xor (binVecMatMul hard G' j) (binVecMatMul delta G' j)) ∧
    (∀ (u : Fin k → Bool) (pivRow : Fin k) (j : Fin n),
      binVecMatMul (fun i => xor (u i) (i == pivRow)) G' j =
        xor (binVecMatMul u G' j) (G' pivRow j)) := by
  refine ⟨osdGrayLists_length k q, osdGrayLists_nodup k q, osdGrayLists_mem_iff k q, ?_, ?_⟩
  · intro delta
    funext j
    unfold binVecMatMul
    exact binDot_xor_left hard delta (fun i => G' i j)
  · intro u pivRow j
    unfold binVecMatMul
    rw [binDot_xor_left, binDot_delta_left]

/-! ### 4b. Theorem 46 (`osd_ml_stop_sufficient`) -/

private theorem llrBitDisagree_eq_natAbs (ell : Int) (bit : Bool) :
    llrBitDisagree ell bit =
      if bit != llrHardBit ell then Int.ofNat ell.natAbs else 0 := by
  unfold llrBitDisagree llrHardBit
  cases bit <;> by_cases hlt : ell < 0 <;> by_cases hgt : ell > 0 <;>
    simp [hlt, hgt] <;> omega

private theorem llrBitDisagree_nonneg (ell : Int) (bit : Bool) :
    0 ≤ llrBitDisagree ell bit := by
  rw [llrBitDisagree_eq_natAbs]
  split
  · exact Int.natCast_nonneg ell.natAbs
  · exact Int.le_refl 0

private theorem foldl_int_nonneg_sublist {α : Type} [DecidableEq α]
    (f : α → Int) (hf : ∀ x, 0 ≤ f x) :
    ∀ (sub full : List α),
      sub.Nodup → full.Nodup → (∀ x ∈ sub, x ∈ full) →
      sub.foldl (fun acc x => acc + f x) 0 ≤ full.foldl (fun acc x => acc + f x) 0 := by
  intro sub
  induction sub with
  | nil =>
      intro full _ _ _
      simp only [List.foldl_nil]
      have hAllNonneg : ∀ zs : List α, 0 ≤ zs.foldl (fun acc x => acc + f x) 0 := by
        intro zs
        induction zs with
        | nil => exact Int.le_refl 0
        | cons y yr ih =>
            simp only [List.foldl_cons, Int.zero_add]
            rw [foldl_int_add_init]
            have hy := hf y
            omega
      exact hAllNonneg full
  | cons x sub ih =>
      intro full hNdS hNdF hSub
      rw [List.nodup_cons] at hNdS
      simp only [List.foldl_cons, Int.zero_add]
      rw [foldl_int_add_init]
      have hxIn : x ∈ full := hSub x (by simp)
      let restFull := full.filter (· != x)
      have hSplit : full.foldl (fun acc z => acc + f z) 0 =
          f x + restFull.foldl (fun acc z => acc + f z) 0 := by
        have hPerm := foldl_int_add_perm_nodup full (x :: restFull) f hNdF
          (by
            rw [List.nodup_cons]
            refine ⟨?_, List.Pairwise.sublist List.filter_sublist hNdF⟩
            intro hIn
            rw [List.mem_filter] at hIn
            simp at hIn)
          (by
            intro z
            simp only [restFull, List.mem_cons, List.mem_filter, bne_iff_ne]
            constructor
            · intro hz
              by_cases hEq : z = x
              · exact Or.inl hEq
              · exact Or.inr ⟨hz, hEq⟩
            · rintro (rfl | ⟨hz, _⟩)
              · exact hxIn
              · exact hz)
        rw [hPerm, List.foldl_cons, Int.zero_add, foldl_int_add_init]
      rw [hSplit]
      have hIh := ih restFull hNdS.2
        (List.Pairwise.sublist List.filter_sublist hNdF)
        (by
          intro z hz
          rw [List.mem_filter, bne_iff_ne]
          refine ⟨hSub z (by simp [hz]), ?_⟩
          intro hzx
          subst hzx
          exact hNdS.1 hz)
      omega

private theorem finRange_pairwise_lt (k : Nat) :
    (List.finRange k).Pairwise (fun a b : Fin k => a.val < b.val) := by
  rw [List.pairwise_iff_getElem]
  intro i j hi hj hij
  simp [hij]

private theorem strictly_inc_index_le {k : Nat}
    (xs : List (Fin k))
    (hPw : xs.Pairwise (fun a b : Fin k => a.val < b.val)) :
    ∀ (t : Nat) (ht : t < xs.length), t ≤ (xs[t]).val := by
  intro t
  induction t with
  | zero => intro _; exact Nat.zero_le _
  | succ s ih =>
      intro ht
      have hs : s < xs.length := Nat.lt_trans (Nat.lt_succ_self s) ht
      have hPrev := ih hs
      have hStep := pairwise_getElem_rel hPw s (s + 1) hs ht (Nat.lt_succ_self s)
      omega

/-- Theorem 46 (`osd_ml_stop_sufficient`):
    For a generator `G'` systematic on injective pivots `piv : Fin k → Fin n` sorted by
    nondecreasing channel magnitude `|llrs (piv 0)| <= ... <= |llrs (piv (k - 1))|`:
    1. Every unvisited message `u` differing from the pivot hard slice in at least `q + 1`
       coordinates (`q + 1 <= osdPivotDiffCount llrs piv u`) has wire LLR disagreement at least
       `osdStopThreshold llrs piv q hqk` (the sum of the `q + 1` smallest pivot magnitudes).
    2. Consequently, any candidate `uBest` optimal across shells `0..q` with disagreement at most
       that threshold is globally ML-optimal across all `2^k` codewords, and if strictly below the
       threshold and strictly below all other visited candidates in shells `0..q`, `uBest` is the
       unique global ML codeword. -/
theorem osd_ml_stop_sufficient {k n : Nat}
    (G' : BinMat k n) (llrs : Fin n → Int) (piv : Fin k → Fin n)
    (hPivInj : ∀ m1 m2 : Fin k, piv m1 = piv m2 → m1 = m2)
    (hSys : ∀ i m : Fin k, G' i (piv m) = (i == m))
    (hPivSorted : ∀ m1 m2 : Fin k, m1.val ≤ m2.val →
      (llrs (piv m1)).natAbs ≤ (llrs (piv m2)).natAbs)
    (q : Nat) (hqk : q + 1 ≤ k) :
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
        llrDisagreeVec llrs (binVecMatMul uBest G') < llrDisagreeVec llrs (binVecMatMul u G')) := by
  have hUnseenLb : ∀ u : Fin k → Bool,
      q + 1 ≤ osdPivotDiffCount llrs piv u →
      osdStopThreshold llrs piv q hqk ≤ llrDisagreeVec llrs (binVecMatMul u G') := by
    intro u hDiffGe
    let w := binVecMatMul u G'
    have hwPiv : ∀ m : Fin k, w (piv m) = u m := by
      intro m
      dsimp only [w, binVecMatMul]
      have hCol : (fun i : Fin k => G' i (piv m)) = (fun i : Fin k => i == m) :=
        funext (fun i => hSys i m)
      rw [hCol, binDot_delta_right]
    let diffList : List (Fin k) :=
      (List.finRange k).filter (fun m => u m != llrHardBit (llrs (piv m)))
    have hDiffLen : q + 1 ≤ diffList.length := hDiffGe
    let prefDiff : List (Fin k) := diffList.take (q + 1)
    have hPrefLen : prefDiff.length = q + 1 := by
      dsimp only [prefDiff]
      rw [List.length_take]
      omega
    -- Map prefDiff through injective piv into List (Fin n)
    let pivSub : List (Fin n) := prefDiff.map piv
    have hPrefNd : prefDiff.Nodup :=
      List.Pairwise.sublist (List.take_sublist (q + 1) diffList)
        (List.Pairwise.sublist List.filter_sublist (finRange_nodup k))
    have hPivSubNd : pivSub.Nodup :=
      nodup_map_of_inj piv hPrefNd (fun a _ b _ hEq => hPivInj a b hEq)
    have hSubLeVec :
        pivSub.foldl (fun acc j => acc + llrBitDisagree (llrs j) (w j)) 0 ≤
          llrDisagreeVec llrs w := by
      unfold llrDisagreeVec
      exact foldl_int_nonneg_sublist
        (fun j => llrBitDisagree (llrs j) (w j))
        (fun j => llrBitDisagree_nonneg (llrs j) (w j))
        pivSub (List.finRange n)
        hPivSubNd (finRange_nodup n) (fun j _ => mem_finRange j)
    -- Rewrite pivSub foldl to sumFinInt over Fin (q + 1)
    have hFoldMap : ∀ (xs : List (Fin k)) (acc : Int),
        (xs.map piv).foldl (fun ac j => ac + llrBitDisagree (llrs j) (w j)) acc =
          xs.foldl (fun ac m => ac + llrBitDisagree (llrs (piv m)) (w (piv m))) acc := by
      intro xs
      induction xs with
      | nil => intro _; rfl
      | cons a as ih =>
          intro acc
          simp only [List.map_cons, List.foldl_cons]
          exact ih _
    let mFn : Fin (q + 1) → Fin k :=
      fun s => prefDiff[s.val]'(by rw [hPrefLen]; exact s.isLt)
    have hPrefEqMap : prefDiff = (List.finRange (q + 1)).map mFn := by
      apply List.ext_getElem
      · simp [hPrefLen]
      · intro idx h1 h2; simp [mFn]
    have hPivSubEq :
        pivSub.foldl (fun acc j => acc + llrBitDisagree (llrs j) (w j)) 0 =
          sumFinInt (fun s : Fin (q + 1) =>
            llrBitDisagree (llrs (piv (mFn s))) (w (piv (mFn s)))) := by
      dsimp only [pivSub]
      rw [hFoldMap, hPrefEqMap]
      unfold sumFinInt
      have hIdxFold : ∀ (xs : List (Fin (q + 1))) (acc : Int),
          (xs.map mFn).foldl
            (fun ac m => ac + llrBitDisagree (llrs (piv m)) (w (piv m))) acc =
          xs.foldl
            (fun ac s => ac + llrBitDisagree (llrs (piv (mFn s))) (w (piv (mFn s)))) acc := by
        intro xs
        induction xs with
        | nil => intro _; rfl
        | cons s ss ih =>
            intro acc
            simp only [List.map_cons, List.foldl_cons]
            exact ih _
      exact hIdxFold (List.finRange (q + 1)) 0
    have hThreshLe :
        osdStopThreshold llrs piv q hqk ≤
          sumFinInt (fun s : Fin (q + 1) =>
            llrBitDisagree (llrs (piv (mFn s))) (w (piv (mFn s)))) := by
      unfold osdStopThreshold
      apply sumFinInt_le
      intro s
      have hmInPref : mFn s ∈ prefDiff := by
        dsimp only [mFn]; exact List.getElem_mem _
      have hmInDiff : mFn s ∈ diffList := List.mem_of_mem_take hmInPref
      have hmDiffTrue : (u (mFn s) != llrHardBit (llrs (piv (mFn s)))) = true :=
        (List.mem_filter.mp hmInDiff).2
      change Int.ofNat (llrs (piv ⟨s.val, _⟩)).natAbs ≤
        llrBitDisagree (llrs (piv (mFn s))) (w (piv (mFn s)))
      rw [hwPiv (mFn s), llrBitDisagree_eq_natAbs, hmDiffTrue]
      simp only [↓reduceIte]
      have hPrefPw : prefDiff.Pairwise (fun a b : Fin k => a.val < b.val) :=
        List.Pairwise.sublist (List.take_sublist (q + 1) diffList)
          (List.Pairwise.sublist List.filter_sublist (finRange_pairwise_lt k))
      have hsLeM : s.val ≤ (mFn s).val :=
        strictly_inc_index_le prefDiff hPrefPw s.val (by rw [hPrefLen]; exact s.isLt)
      have hNatLe := hPivSorted ⟨s.val, Nat.lt_of_lt_of_le s.isLt hqk⟩ (mFn s) hsLeM
      exact Int.ofNat_le.mpr hNatLe
    rw [← hPivSubEq] at hThreshLe
    exact Int.le_trans hThreshLe hSubLeVec
  refine ⟨hUnseenLb, ?_, ?_⟩
  · intro uBest hVisited hBelow u
    by_cases hVis : osdPivotDiffCount llrs piv u ≤ q
    · exact hVisited u hVis
    · exact Int.le_trans hBelow (hUnseenLb u (by omega))
  · intro uBest _ hVisitedLt hBelowLt u hNe
    by_cases hVis : osdPivotDiffCount llrs piv u ≤ q
    · exact hVisitedLt u hVis hNe
    · exact Int.lt_of_lt_of_le hBelowLt (hUnseenLb u (by omega))


/-! ### 5. `GF(2^7)` Field (`0x89`), Cyclotomic Factorization & `eBCH(128, 64)` `d = 22` (Theorem 47) -/

private theorem gf7MulX_zero : gf7MulX 0#7 = 0#7 := rfl

private theorem gf7MulX_xor (a b : BitVec 7) :
    gf7MulX (a ^^^ b) = gf7MulX a ^^^ gf7MulX b := by
  unfold gf7MulX
  rw [bvBitMask_eq_ite, bvBitMask_eq_ite, bvBitMask_eq_ite,
      bv_shiftLeft_xor, bv_ite_xor_bit, bv_xor_xor_comm]

private theorem gf7IterMulX_zero : ∀ k : Nat, gf7IterMulX k 0#7 = 0#7
  | 0 => rfl
  | k + 1 => by simp [gf7IterMulX, gf7IterMulX_zero k, gf7MulX_zero]

private theorem gf7IterMulX_xor :
    ∀ (k : Nat) (a b : BitVec 7),
      gf7IterMulX k (a ^^^ b) = gf7IterMulX k a ^^^ gf7IterMulX k b
  | 0, _, _ => rfl
  | k + 1, a, b => by
      simp only [gf7IterMulX, gf7IterMulX_xor k a b, gf7MulX_xor]

private theorem gf7MulAux_zero_left (b : BitVec 7) :
    ∀ k : Nat, gf7MulAux 0#7 b k = 0#7
  | 0 => rfl
  | k + 1 => by
      simp [gf7MulAux, gf7MulAux_zero_left b k, gf7IterMulX_zero]

private theorem gf7MulAux_zero_right (a : BitVec 7) :
    ∀ k : Nat, gf7MulAux a 0#7 k = 0#7
  | 0 => rfl
  | k + 1 => by
      simp [gf7MulAux, gf7MulAux_zero_right a k, bvBitMask_eq_ite]

private theorem gf7MulAux_xor_left (a1 a2 b : BitVec 7) :
    ∀ k : Nat, gf7MulAux (a1 ^^^ a2) b k = gf7MulAux a1 b k ^^^ gf7MulAux a2 b k
  | 0 => by simp [gf7MulAux]
  | k + 1 => by
      simp only [gf7MulAux, bvBitMask_eq_ite, gf7IterMulX_xor, gf7MulAux_xor_left a1 a2 b k]
      cases b.getLsbD k
      · simp
      · simp only [↓reduceIte, bv_xor_xor_comm]

private theorem gf7MulAux_xor_right (a b1 b2 : BitVec 7) :
    ∀ k : Nat, gf7MulAux a (b1 ^^^ b2) k = gf7MulAux a b1 k ^^^ gf7MulAux a b2 k
  | 0 => by simp [gf7MulAux]
  | k + 1 => by
      simp only [gf7MulAux, bvBitMask_eq_ite, bv_ite_xor_bit,
                 gf7MulAux_xor_right a b1 b2 k, bv_xor_xor_comm]

private theorem gf7Mul_zero_left (b : BitVec 7) : gf7Mul 0#7 b = 0#7 :=
  gf7MulAux_zero_left b 7

private theorem gf7Mul_zero_right (a : BitVec 7) : gf7Mul a 0#7 = 0#7 :=
  gf7MulAux_zero_right a 7

private theorem gf7Mul_xor_left (a1 a2 b : BitVec 7) :
    gf7Mul (a1 ^^^ a2) b = gf7Mul a1 b ^^^ gf7Mul a2 b :=
  gf7MulAux_xor_left a1 a2 b 7

private theorem gf7Mul_xor_right (a b1 b2 : BitVec 7) :
    gf7Mul a (b1 ^^^ b2) = gf7Mul a b1 ^^^ gf7Mul a b2 :=
  gf7MulAux_xor_right a b1 b2 7

private theorem cert_gf7_comm_basis :
    (List.range 7).all (fun i =>
      (List.range 7).all (fun j =>
        gf7Mul (bvBasis 7 i) (bvBasis 7 j) == gf7Mul (bvBasis 7 j) (bvBasis 7 i))) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_comm (a b : BitVec 7) : gf7Mul a b = gf7Mul b a := by
  exact f2_bilinear_eq_of_basis
    gf7Mul (fun x y => gf7Mul y x)
    gf7Mul_zero_left gf7Mul_zero_right
    gf7Mul_zero_right gf7Mul_zero_left
    gf7Mul_xor_left (fun x1 x2 y => gf7Mul_xor_right y x1 x2)
    gf7Mul_xor_right (fun x y1 y2 => gf7Mul_xor_left y1 y2 x)
    (fun i hi j hj =>
      beq_iff_eq.mp (of_range_all (of_range_all cert_gf7_comm_basis i hi) j hj))
    a b

private theorem cert_gf7_assoc_basis :
    (List.range 7).all (fun k =>
      (List.range 7).all (fun i =>
        (List.range 7).all (fun j =>
          gf7Mul (gf7Mul (bvBasis 7 i) (bvBasis 7 j)) (bvBasis 7 k) ==
            gf7Mul (bvBasis 7 i) (gf7Mul (bvBasis 7 j) (bvBasis 7 k))))) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_assoc (a b c : BitVec 7) :
    gf7Mul (gf7Mul a b) c = gf7Mul a (gf7Mul b c) := by
  have hBasisC : ∀ k, k < 7 →
      gf7Mul (gf7Mul a b) (bvBasis 7 k) = gf7Mul a (gf7Mul b (bvBasis 7 k)) := by
    intro k hk
    exact f2_bilinear_eq_of_basis
      (fun x y => gf7Mul (gf7Mul x y) (bvBasis 7 k))
      (fun x y => gf7Mul x (gf7Mul y (bvBasis 7 k)))
      (fun y => by simp [gf7Mul_zero_left])
      (fun _ => by simp [gf7Mul_zero_left])
      (fun x => by simp [gf7Mul_zero_right, gf7Mul_zero_left])
      (fun x => by simp [gf7Mul_zero_left, gf7Mul_zero_right])
      (fun x1 x2 y => by simp [gf7Mul_xor_left])
      (fun x1 x2 y => by simp [gf7Mul_xor_left])
      (fun x y1 y2 => by simp [gf7Mul_xor_right, gf7Mul_xor_left])
      (fun x y1 y2 => by simp [gf7Mul_xor_left, gf7Mul_xor_right])
      (fun i hi j hj =>
        beq_iff_eq.mp (of_range_all (of_range_all (of_range_all cert_gf7_assoc_basis k hk) i hi) j hj))
      a b
  exact f2_linear_eq_of_basis
    (fun z => gf7Mul (gf7Mul a b) z)
    (fun z => gf7Mul a (gf7Mul b z))
    (by simp [gf7Mul_zero_right])
    (by simp [gf7Mul_zero_right])
    (fun z1 z2 => by simp [gf7Mul_xor_right])
    (fun z1 z2 => by simp [gf7Mul_xor_right])
    hBasisC
    c

private theorem cert_gf7_one_right :
    (List.range 7).all (fun i => gf7Mul (bvBasis 7 i) 1#7 == bvBasis 7 i) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_one_right (a : BitVec 7) : gf7Mul a 1#7 = a := by
  exact f2_linear_eq_of_basis
    (fun x => gf7Mul x 1#7) (fun x => x)
    (gf7Mul_zero_left 1#7) rfl
    (fun x1 x2 => gf7Mul_xor_left x1 x2 1#7) (fun _ _ => rfl)
    (fun i hi => beq_iff_eq.mp (of_range_all cert_gf7_one_right i hi))
    a

private theorem gf7Mul_one_left (a : BitVec 7) : gf7Mul 1#7 a = a := by
  rw [gf7Mul_comm, gf7Mul_one_right]

private def gf7InvFast (a : BitVec 7) : BitVec 7 :=
  let a2 := gf7Mul a a
  let a4 := gf7Mul a2 a2
  let a8 := gf7Mul a4 a4
  let a16 := gf7Mul a8 a8
  let a32 := gf7Mul a16 a16
  let a64 := gf7Mul a32 a32
  gf7Mul a64 (gf7Mul a32 (gf7Mul a16 (gf7Mul a8 (gf7Mul a4 a2))))

private theorem cert_gf7_inv :
    (List.range 128).all (fun n =>
      n == 0 || (gf7Mul (BitVec.ofNat 7 n) (gf7InvFast (BitVec.ofNat 7 n)) == 1#7)) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_inv_right {a : BitVec 7} (ha : a ≠ 0#7) :
    gf7Mul a (gf7InvFast a) = 1#7 := by
  have hLt : a.toNat < 128 := a.isLt
  have hAll := of_range_all cert_gf7_inv a.toNat hLt
  have hEqBv : BitVec.ofNat 7 a.toNat = a :=
    BitVec.eq_of_toNat_eq (by simp)
  rw [hEqBv] at hAll
  have hNz : (a.toNat == 0) = false := by
    apply beq_false_of_ne
    intro h0
    apply ha
    apply BitVec.eq_of_toNat_eq
    exact h0
  rw [hNz, Bool.false_or] at hAll
  exact beq_iff_eq.mp hAll

private theorem gf7_no_zero_divisors {a b : BitVec 7} (h : gf7Mul a b = 0#7) :
    a = 0#7 ∨ b = 0#7 := by
  by_cases ha : a = 0#7
  · exact Or.inl ha
  · right
    have hInv := gf7Mul_inv_right ha
    calc b = gf7Mul 1#7 b := (gf7Mul_one_left b).symm
      _ = gf7Mul (gf7Mul (gf7InvFast a) a) b := by rw [gf7Mul_comm (gf7InvFast a) a, hInv]
      _ = gf7Mul (gf7InvFast a) (gf7Mul a b) := gf7Mul_assoc _ _ _
      _ = gf7Mul (gf7InvFast a) 0#7 := by rw [h]
      _ = 0#7 := gf7Mul_zero_right _

private theorem gf7Pow_add (x : BitVec 7) :
    ∀ (e1 e2 : Nat), gf7Pow x (e1 + e2) = gf7Mul (gf7Pow x e1) (gf7Pow x e2)
  | 0, e2 => by simp [gf7Pow, gf7Mul_one_left]
  | e1 + 1, e2 => by
      rw [Nat.succ_add, gf7Pow, gf7Pow, gf7Pow_add x e1 e2, gf7Mul_assoc]

private theorem gf7Pow_mul (x : BitVec 7) (e1 : Nat) :
    ∀ e2 : Nat, gf7Pow (gf7Pow x e1) e2 = gf7Pow x (e1 * e2)
  | 0 => by simp [gf7Pow]
  | e2 + 1 => by
      rw [Nat.mul_succ, Nat.add_comm (e1 * e2) e1, gf7Pow, gf7Pow_add, gf7Pow_mul x e1 e2]

private theorem cert_gf7_alpha_prim :
    (gf7Pow 0x02#7 127 == 1#7) &&
    (List.range 127).all (fun e => e == 0 || (gf7Pow 0x02#7 e != 1#7)) = true :=
  @Eq.refl Bool true

private theorem gf7Pow_alpha_ne_zero : ∀ e : Nat, gf7Pow 0x02#7 e ≠ 0#7
  | 0 => by decide
  | e + 1 => by
      intro h0
      rw [gf7Pow] at h0
      rcases gf7_no_zero_divisors h0 with h2 | hRec
      · nomatch h2
      · exact gf7Pow_alpha_ne_zero e hRec

private theorem gf7Pow_alpha_inj {i j : Nat} (hi : i < 127) (hj : j < 127)
    (hEq : gf7Pow 0x02#7 i = gf7Pow 0x02#7 j) : i = j := by
  have hPrim := (Bool.and_eq_true _ _).mp cert_gf7_alpha_prim
  have hNot1 : ∀ d : Nat, 0 < d → d < 127 → gf7Pow 0x02#7 d ≠ 1#7 := by
    intro d hd0 hd127
    have hRow := of_range_all hPrim.2 d hd127
    have hdF : (d == 0) = false := beq_false_of_ne (by omega)
    rw [hdF, Bool.false_or] at hRow
    exact bne_iff_ne.mp hRow
  have hCancel : ∀ {a b : Nat}, a < b → b < 127 → gf7Pow 0x02#7 a = gf7Pow 0x02#7 b → False := by
    intro a b hab hb127 hAb
    have hSplit : b = a + (b - a) := by omega
    rw [hSplit, gf7Pow_add] at hAb
    let pa := gf7Pow 0x02#7 a
    have hPaNz : pa ≠ 0#7 := gf7Pow_alpha_ne_zero a
    have hMul := congrArg (gf7Mul (gf7InvFast pa)) hAb
    dsimp only [pa] at hMul
    rw [gf7Mul_comm (gf7InvFast _) (gf7Pow 0x02#7 a),
        ← gf7Mul_assoc (gf7InvFast (gf7Pow 0x02#7 a)) (gf7Pow 0x02#7 a),
        gf7Mul_comm (gf7InvFast (gf7Pow 0x02#7 a)) (gf7Pow 0x02#7 a),
        gf7Mul_inv_right hPaNz, gf7Mul_one_left] at hMul
    exact hNot1 (b - a) (by omega) (by omega) hMul.symm
  by_cases hij : i = j
  · exact hij
  · by_cases hlt : i < j
    · exact False.elim (hCancel hlt hj hEq)
    · exact False.elim (hCancel (by omega) hi hEq.symm)

private def poly7Eval : List (BitVec 7) → BitVec 7 → BitVec 7
  | [], _ => 0#7
  | c :: cs, z => c ^^^ gf7Mul z (poly7Eval cs z)

private def poly7Add : List (BitVec 7) → List (BitVec 7) → List (BitVec 7)
  | [], q => q
  | p, [] => p
  | a :: as, b :: bs => (a ^^^ b) :: poly7Add as bs

private def poly7MulLinear (p : List (BitVec 7)) (r : BitVec 7) : List (BitVec 7) :=
  poly7Add (p.map (gf7Mul r)) (0#7 :: p)

private def poly7FromRoots (roots : List (BitVec 7)) : List (BitVec 7) :=
  roots.foldl poly7MulLinear [1#7]

private theorem poly7Eval_add :
    ∀ (p q : List (BitVec 7)) (z : BitVec 7),
      poly7Eval (poly7Add p q) z = poly7Eval p z ^^^ poly7Eval q z
  | [], q, z => by simp [poly7Add, poly7Eval]
  | a :: as, [], z => by simp [poly7Add, poly7Eval]
  | a :: as, b :: bs, z => by
      simp only [poly7Add, poly7Eval, poly7Eval_add as bs z,
                 gf7Mul_xor_right, bv_xor_xor_comm]

private theorem poly7Eval_scale (r : BitVec 7) :
    ∀ (p : List (BitVec 7)) (z : BitVec 7),
      poly7Eval (p.map (gf7Mul r)) z = gf7Mul r (poly7Eval p z)
  | [], _ => by simp [poly7Eval, gf7Mul_zero_right]
  | c :: cs, z => by
      simp only [List.map_cons, poly7Eval, poly7Eval_scale r cs z, gf7Mul_xor_right]
      congr 1
      rw [← gf7Mul_assoc z r, gf7Mul_comm z r, gf7Mul_assoc r z]

private theorem poly7Eval_mulLinear (p : List (BitVec 7)) (r z : BitVec 7) :
    poly7Eval (poly7MulLinear p r) z = gf7Mul (z ^^^ r) (poly7Eval p z) := by
  unfold poly7MulLinear
  rw [poly7Eval_add, poly7Eval_scale, poly7Eval, BitVec.zero_xor,
      BitVec.xor_comm, ← gf7Mul_xor_left]

private theorem poly7Add_length :
    ∀ (p q : List (BitVec 7)), (poly7Add p q).length = max p.length q.length
  | [], q => by simp [poly7Add]
  | a :: as, [] => by simp [poly7Add]
  | a :: as, b :: bs => by
      simp only [poly7Add, List.length_cons, poly7Add_length as bs]
      omega

private theorem poly7MulLinear_length (p : List (BitVec 7)) (r : BitVec 7) :
    (poly7MulLinear p r).length = p.length + 1 := by
  unfold poly7MulLinear
  rw [poly7Add_length, List.length_map, List.length_cons]
  omega

private theorem poly7FromRoots_props (roots : List (BitVec 7)) :
    (poly7FromRoots roots).length = roots.length + 1 ∧
    (∀ z ∈ roots, poly7Eval (poly7FromRoots roots) z = 0#7) ∧
    (∀ z : BitVec 7, (∀ r ∈ roots, z ≠ r) → poly7Eval (poly7FromRoots roots) z ≠ 0#7) := by
  unfold poly7FromRoots
  have hGen : ∀ (rs : List (BitVec 7)) (acc : List (BitVec 7)),
      (rs.foldl poly7MulLinear acc).length = acc.length + rs.length ∧
      (∀ z : BitVec 7, poly7Eval acc z = 0#7 → poly7Eval (rs.foldl poly7MulLinear acc) z = 0#7) ∧
      (∀ z ∈ rs, poly7Eval (rs.foldl poly7MulLinear acc) z = 0#7) ∧
      (∀ z : BitVec 7, poly7Eval acc z ≠ 0#7 → (∀ r ∈ rs, z ≠ r) →
        poly7Eval (rs.foldl poly7MulLinear acc) z ≠ 0#7) := by
    intro rs
    induction rs with
    | nil =>
        intro acc
        exact ⟨by simp, fun _ h => h, (fun _ h => nomatch h), fun _ h _ => h⟩
    | cons r rest ih =>
        intro acc
        rcases ih (poly7MulLinear acc r) with ⟨hL, hZeroProp, hInRest, hNzRest⟩
        rw [poly7MulLinear_length] at hL
        simp only [List.foldl_cons, List.length_cons]
        refine ⟨by omega, ?_, ?_, ?_⟩
        · intro z hz0
          apply hZeroProp z
          rw [poly7Eval_mulLinear, hz0, gf7Mul_zero_right]
        · intro z hzMem
          rcases List.mem_cons.mp hzMem with rfl | hTail
          · apply hZeroProp z
            rw [poly7Eval_mulLinear, BitVec.xor_self, gf7Mul_zero_left]
          · exact hInRest z hTail
        · intro z hAccNz hAllNe
          apply hNzRest z
          · rw [poly7Eval_mulLinear]
            intro hProd0
            rcases gf7_no_zero_divisors hProd0 with hzr | hAcc0
            · have hEq : z = r := by
                have hT := congrArg (· ^^^ r) hzr
                simp [BitVec.xor_assoc] at hT
                exact hT
              exact hAllNe r (by simp) hEq
            · exact hAccNz hAcc0
          · intro r' hr'
            exact hAllNe r' (by simp [hr'])
  rcases hGen roots [1#7] with ⟨hL, _, hRootZ, hRootNz⟩
  have hEval1 : ∀ z : BitVec 7, poly7Eval [1#7] z = 1#7 := by
    intro z; simp [poly7Eval, gf7Mul_zero_right]
  refine ⟨by simpa [Nat.add_comm] using hL, hRootZ, ?_⟩
  intro z hAllNe
  apply hRootNz z
  · rw [hEval1 z]; decide
  · exact hAllNe

private def poly7EvalShift : List (BitVec 7) → BitVec 7 → Nat → BitVec 7
  | [], _, _ => 0#7
  | c :: cs, z, d => gf7Mul c (gf7Pow z d) ^^^ poly7EvalShift cs z (d + 1)

private theorem poly7EvalShift_eq :
    ∀ (p : List (BitVec 7)) (z : BitVec 7) (d : Nat),
      poly7EvalShift p z d = gf7Mul (gf7Pow z d) (poly7Eval p z)
  | [], z, d => by simp [poly7EvalShift, poly7Eval, gf7Mul_zero_right]
  | c :: cs, z, d => by
      simp only [poly7EvalShift, poly7Eval, poly7EvalShift_eq cs z (d + 1), gf7Mul_xor_right]
      congr 1
      · exact gf7Mul_comm c (gf7Pow z d)
      · change gf7Mul (gf7Mul z (gf7Pow z d)) (poly7Eval cs z) =
          gf7Mul (gf7Pow z d) (gf7Mul z (poly7Eval cs z))
        rw [gf7Mul_comm z (gf7Pow z d), gf7Mul_assoc (gf7Pow z d) z]

private theorem bvToPoly7_eval {w : Nat} (v : BitVec w) (z : BitVec 7) :
    poly7Eval ((List.range w).map (fun i => if v.getLsbD i then 1#7 else 0#7)) z =
      bvEval7 v z := by
  have hShift0 := poly7EvalShift_eq
    ((List.range w).map (fun i => if v.getLsbD i then 1#7 else 0#7)) z 0
  simp only [gf7Pow, gf7Mul_one_left] at hShift0
  rw [← hShift0]
  unfold bvEval7
  have hAux : ∀ m : Nat,
      poly7EvalShift ((List.range m).map (fun i => if v.getLsbD i then 1#7 else 0#7)) z 0 =
        bvEval7Aux v z m := by
    intro m
    induction m with
    | zero => rfl
    | succ k ih =>
        rw [List.range_succ, List.map_append, List.map_singleton]
        have hSplit : ∀ (xs : List (BitVec 7)) (c : BitVec 7) (d : Nat),
            poly7EvalShift (xs ++ [c]) z d =
              poly7EvalShift xs z d ^^^ gf7Mul c (gf7Pow z (d + xs.length)) := by
          intro xs c
          induction xs with
          | nil =>
              intro d
              simp [poly7EvalShift]
          | cons a as ihS =>
              intro d
              simp only [List.cons_append, List.length_cons, poly7EvalShift, ihS (d + 1),
                         BitVec.xor_assoc]
              have hIdx : d + 1 + as.length = d + (as.length + 1) := by omega
              rw [hIdx]
        rw [hSplit, List.length_map, List.length_range, Nat.zero_add, ih]
        change _ = bvEval7Aux v z k ^^^ (if v.getLsbD k then gf7Pow z k else 0#7)
        cases v.getLsbD k <;> simp [gf7Mul_zero_left, gf7Mul_one_left]
  exact hAux w

private theorem cert_ebch128_gen_props :
    (ebch128Cyclotomic63.length == 63) &&
    decide ebch128Cyclotomic63.Nodup &&
    ebch128Cyclotomic63.all (fun e =>
      decide (e < 127) && decide ((2 * e) % 127 ∈ ebch128Cyclotomic63)) &&
    (List.range 21).all (fun e => e == 0 || decide (e ∈ ebch128Cyclotomic63)) &&
    (poly7FromRoots (ebch128Cyclotomic63.map (gf7Pow 0x02#7)) ==
      (List.range 64).map (fun i => if kEbch128Gen64.getLsbD i then 1#7 else 0#7)) &&
    kEbch128Gen64.getLsbD 63 = true :=
  @Eq.refl Bool true

private theorem bvEval7Aux_zero (w : Nat) (z : BitVec 7) :
    ∀ m : Nat, bvEval7Aux (0#w) z m = 0#7
  | 0 => rfl
  | m + 1 => by simp [bvEval7Aux, bvEval7Aux_zero w z m]

private theorem bvEval7_zero (w : Nat) (z : BitVec 7) : bvEval7 (0#w) z = 0#7 :=
  bvEval7Aux_zero w z w

private theorem bvEval7Aux_xor {w : Nat} (a b : BitVec w) (z : BitVec 7) :
    ∀ m : Nat, bvEval7Aux (a ^^^ b) z m = bvEval7Aux a z m ^^^ bvEval7Aux b z m
  | 0 => by simp [bvEval7Aux]
  | m + 1 => by
      simp only [bvEval7Aux, bvEval7Aux_xor a b z m, bv_ite_xor_bit, bv_xor_xor_comm]

private theorem bvEval7_xor {w : Nat} (a b : BitVec w) (z : BitVec 7) :
    bvEval7 (a ^^^ b) z = bvEval7 a z ^^^ bvEval7 b z :=
  bvEval7Aux_xor a b z w

private theorem bv_getLsbD_ge {w : Nat} (x : BitVec w) (j : Nat) (hj : w ≤ j) :
    x.getLsbD j = false := by
  unfold BitVec.getLsbD
  exact Nat.testBit_lt_two_pow (Nat.lt_of_lt_of_le x.isLt (Nat.pow_le_pow_right (by decide) hj))

private theorem bv_getLsbD_zeroExtend {w v : Nat} (x : BitVec w) (j : Nat) (hj : j < v) :
    (x.zeroExtend v).getLsbD j = x.getLsbD j := by
  rw [BitVec.zeroExtend_eq_setWidth, BitVec.getLsbD_setWidth]
  simp [hj]

private theorem bvEval7_shift_gen127 (k : Nat) (hk : k < 64) (z : BitVec 7) :
    bvEval7 ((kEbch128Gen64.zeroExtend 127) <<< k) z =
      gf7Mul (gf7Pow z k) (bvEval7 kEbch128Gen64 z) := by
  let g127 : BitVec 127 := kEbch128Gen64.zeroExtend 127
  -- Bits 0..k-1 and k+64..126 of (g127 <<< k) are false
  have hLow : ∀ m ≤ k, bvEval7Aux (g127 <<< k) z m = 0#7 := by
    intro m hm
    induction m with
    | zero => rfl
    | succ j ih =>
        have hjk : j < k := by omega
        have hj127 : j < 127 := by omega
        have hBit : (g127 <<< k).getLsbD j = false := by
          rw [BitVec.getLsbD_shiftLeft]
          simp [hj127, hjk]
        simp [bvEval7Aux, hBit, ih (by omega)]
  have hMid : ∀ t ≤ 64,
      bvEval7Aux (g127 <<< k) z (k + t) =
        gf7Mul (gf7Pow z k) (bvEval7Aux kEbch128Gen64 z t) := by
    intro t ht
    induction t with
    | zero =>
        rw [Nat.add_zero, hLow k (Nat.le_refl k)]
        simp [bvEval7Aux, gf7Mul_zero_right]
    | succ s ih =>
        have hks : k + s < 127 := by omega
        have hs127 : s < 127 := by omega
        have hBit : (g127 <<< k).getLsbD (k + s) = kEbch128Gen64.getLsbD s := by
          dsimp only [g127]
          rw [BitVec.getLsbD_shiftLeft]
          have hNotLt : ¬(k + s < k) := by omega
          have hSub : k + s - k = s := by omega
          simp only [hks, decide_true, hNotLt, decide_false, Bool.not_false, Bool.true_and, hSub]
          exact bv_getLsbD_zeroExtend kEbch128Gen64 s hs127
        rw [Nat.add_succ, bvEval7Aux, ih (by omega), hBit, bvEval7Aux, gf7Mul_xor_right]
        congr 1
        cases kEbch128Gen64.getLsbD s
        · simp [gf7Mul_zero_right]
        · simp only [↓reduceIte, gf7Pow_add]
  have hHigh : ∀ m : Nat, k + 64 ≤ m → m ≤ 127 →
      bvEval7Aux (g127 <<< k) z m = bvEval7Aux (g127 <<< k) z (k + 64) := by
    intro m hLo hHi
    induction m with
    | zero => omega
    | succ j ih =>
        by_cases hj : k + 64 ≤ j
        · have hj127 : j < 127 := by omega
          have hSubGe : 64 ≤ j - k := by omega
          have hSub127 : j - k < 127 := by omega
          have hBit : (g127 <<< k).getLsbD j = false := by
            dsimp only [g127]
            rw [BitVec.getLsbD_shiftLeft]
            have hNotLt : ¬(j < k) := by omega
            simp only [hj127, decide_true, hNotLt, decide_false, Bool.not_false, Bool.true_and]
            rw [bv_getLsbD_zeroExtend kEbch128Gen64 (j - k) hSub127]
            exact bv_getLsbD_ge kEbch128Gen64 (j - k) hSubGe
          rw [bvEval7Aux, hBit]
          simp [ih hj (by omega)]
        · have hEq : j + 1 = k + 64 := by omega
          rw [hEq]
  unfold bvEval7
  rw [hHigh 127 (by omega) (Nat.le_refl 127), hMid 64 (Nat.le_refl 64)]

private theorem polyMod127By63Aux_props (z : BitVec 7)
    (hRoot : bvEval7 kEbch128Gen64 z = 0#7) :
    ∀ (k : Nat) (p : BitVec 127),
      k ≤ 64 →
      (∀ j : Nat, 63 + k ≤ j → j < 127 → p.getLsbD j = false) →
      let r := polyMod127By63Aux (kEbch128Gen64.zeroExtend 127) k p
      (∀ j : Nat, 63 ≤ j → j < 127 → r.getLsbD j = false) ∧
      bvEval7 r z = bvEval7 p z
  | 0, p, _, hHigh => ⟨hHigh, rfl⟩
  | k + 1, p, hkLe, hHigh => by
      let g127 : BitVec 127 := kEbch128Gen64.zeroExtend 127
      let bit := 63 + k
      let pNext := p ^^^ (bvBitMask p bit 127 &&& (g127 <<< k))
      have hpNextEq : pNext = p ^^^ (if p.getLsbD bit then g127 <<< k else 0#127) := by
        dsimp only [pNext]
        rw [bvBitMask_eq_ite]
      have hk64 : k < 64 := by omega
      have hGen63 : kEbch128Gen64.getLsbD 63 = true :=
        ((Bool.and_eq_true _ _).mp cert_ebch128_gen_props).2
      have hHighNext : ∀ j : Nat, 63 + k ≤ j → j < 127 → pNext.getLsbD j = false := by
        intro j hjLo hj127
        rw [hpNextEq, BitVec.getLsbD_xor]
        by_cases hjEq : j = 63 + k
        · subst hjEq
          have hSh63 : (g127 <<< k).getLsbD (63 + k) = true := by
            dsimp only [g127]
            rw [BitVec.getLsbD_shiftLeft]
            have hNotLt : ¬(63 + k < k) := by omega
            have hSub : 63 + k - k = 63 := by omega
            simp only [hj127, decide_true, hNotLt, decide_false, Bool.not_false, Bool.true_and, hSub]
            rw [bv_getLsbD_zeroExtend kEbch128Gen64 63 (by decide)]
            exact hGen63
          cases p.getLsbD bit <;> simp [hSh63]
        · have hjGt : 63 + (k + 1) ≤ j := by omega
          have hpZ : p.getLsbD j = false := hHigh j hjGt hj127
          have hShZ : (g127 <<< k).getLsbD j = false := by
            dsimp only [g127]
            rw [BitVec.getLsbD_shiftLeft]
            have hNotLt : ¬(j < k) := by omega
            have hSubGe : 64 ≤ j - k := by omega
            have hSub127 : j - k < 127 := by omega
            simp only [hj127, decide_true, hNotLt, decide_false, Bool.not_false, Bool.true_and]
            rw [bv_getLsbD_zeroExtend kEbch128Gen64 (j - k) hSub127]
            exact bv_getLsbD_ge kEbch128Gen64 (j - k) hSubGe
          cases p.getLsbD bit <;> simp [hpZ, hShZ]
      have hEvalNext : bvEval7 pNext z = bvEval7 p z := by
        rw [hpNextEq, bvEval7_xor]
        cases p.getLsbD bit
        · simp [bvEval7_zero]
        · simp only [↓reduceIte]
          dsimp only [g127]
          rw [bvEval7_shift_gen127 k hk64 z, hRoot, gf7Mul_zero_right, BitVec.xor_zero]
      rcases polyMod127By63Aux_props z hRoot k pNext (by omega) hHighNext with ⟨hRHigh, hREval⟩
      exact ⟨hRHigh, hREval.trans hEvalNext⟩

private theorem mask63_getLsbD (j : Nat) (_hj : j < 127) :
    (((1#127 <<< 63) - 1#127).getLsbD j) = decide (j < 63) := by
  have hVal : ((1#127 <<< 63) - 1#127).toNat = 2 ^ 63 - 1 := by decide
  unfold BitVec.getLsbD
  rw [hVal, Nat.testBit_two_pow_sub_one]

private theorem ebch128Cyc127_props (m : BitVec 64) :
    (∀ i : Nat, i < 64 → (ebch128Cyc127 m).getLsbD (63 + i) = m.getLsbD i) ∧
    (∀ e ∈ ebch128Cyclotomic63, bvEval7 (ebch128Cyc127 m) (gf7Pow 0x02#7 e) = 0#7) := by
  -- First prove kEbch128Gen64 vanishes on all e in ebch128Cyclotomic63
  have hGenAll := cert_ebch128_gen_props
  simp only [Bool.and_eq_true] at hGenAll
  have hPolyEq : poly7FromRoots (ebch128Cyclotomic63.map (gf7Pow 0x02#7)) =
      (List.range 64).map (fun i => if kEbch128Gen64.getLsbD i then 1#7 else 0#7) :=
    beq_iff_eq.mp hGenAll.1.2
  have hGenRoots : ∀ e ∈ ebch128Cyclotomic63, bvEval7 kEbch128Gen64 (gf7Pow 0x02#7 e) = 0#7 := by
    intro e he
    rw [← bvToPoly7_eval, ← hPolyEq]
    exact (poly7FromRoots_props _).2.1 (gf7Pow 0x02#7 e) (List.mem_map.mpr ⟨e, he, rfl⟩)
  let shifted : BitVec 127 := (m.zeroExtend 127) <<< 63
  let r : BitVec 127 := polyMod127By63Aux (kEbch128Gen64.zeroExtend 127) 64 shifted
  -- Pick root e = 1 to get r's high bits zero
  have h1Mem : 1 ∈ ebch128Cyclotomic63 := by decide
  have hRHigh : ∀ j : Nat, 63 ≤ j → j < 127 → r.getLsbD j = false :=
    (polyMod127By63Aux_props (gf7Pow 0x02#7 1) (hGenRoots 1 h1Mem) 64 shifted (Nat.le_refl 64)
      (fun _ hjLo hj127 => by omega)).1
  have hRemEqR : (r &&& ((1#127 <<< 63) - 1#127)) = r := by
    apply BitVec.eq_of_getLsbD_eq
    intro j hj
    rw [BitVec.getLsbD_and, mask63_getLsbD j hj]
    by_cases hj63 : j < 63
    · simp [hj63]
    · simp [hj63, hRHigh j (by omega) hj]
  constructor
  · intro i hi
    unfold ebch128Cyc127
    dsimp only
    change (shifted ^^^ (r &&& ((1#127 <<< 63) - 1#127))).getLsbD (63 + i) = m.getLsbD i
    rw [hRemEqR, BitVec.getLsbD_xor, hRHigh (63 + i) (by omega) (by omega), Bool.xor_false]
    dsimp only [shifted]
    rw [BitVec.getLsbD_shiftLeft]
    have hLt127 : 63 + i < 127 := by omega
    have hNotLt : ¬(63 + i < 63) := by omega
    have hSub : 63 + i - 63 = i := by omega
    simp only [hLt127, decide_true, hNotLt, decide_false, Bool.not_false, Bool.true_and, hSub]
    exact bv_getLsbD_zeroExtend m i (by omega)
  · intro e he
    unfold ebch128Cyc127
    dsimp only
    change bvEval7 (shifted ^^^ (r &&& ((1#127 <<< 63) - 1#127))) (gf7Pow 0x02#7 e) = 0#7
    rw [hRemEqR, bvEval7_xor]
    have hREval : bvEval7 r (gf7Pow 0x02#7 e) = bvEval7 shifted (gf7Pow 0x02#7 e) :=
      (polyMod127By63Aux_props (gf7Pow 0x02#7 e) (hGenRoots e he) 64 shifted (Nat.le_refl 64)
        (fun _ hjLo hj127 => by omega)).2
    rw [hREval, BitVec.xor_self]

private theorem foldl_bv7_xor_init {α : Type} :
    ∀ (xs : List α) (f : α → BitVec 7) (init : BitVec 7),
      xs.foldl (fun acc x => acc ^^^ f x) init =
        init ^^^ xs.foldl (fun acc x => acc ^^^ f x) 0#7
  | [], _, init => by simp
  | x :: xs, f, init => by
      simp only [List.foldl_cons, BitVec.zero_xor]
      rw [foldl_bv7_xor_init xs f (init ^^^ f x), foldl_bv7_xor_init xs f (f x), BitVec.xor_assoc]

private theorem foldl_bv7_xor_add {α : Type} :
    ∀ (xs : List α) (f g : α → BitVec 7),
      xs.foldl (fun acc x => acc ^^^ (f x ^^^ g x)) 0#7 =
        (xs.foldl (fun acc x => acc ^^^ f x) 0#7) ^^^
        (xs.foldl (fun acc x => acc ^^^ g x) 0#7)
  | [], _, _ => by simp
  | x :: xs, f, g => by
      simp only [List.foldl_cons, BitVec.zero_xor]
      rw [foldl_bv7_xor_init xs (fun y => f y ^^^ g y) (f x ^^^ g x),
          foldl_bv7_xor_init xs f (f x),
          foldl_bv7_xor_init xs g (g x),
          foldl_bv7_xor_add xs f g,
          bv_xor_xor_comm]

private theorem foldl_bv7_xor_scale {α : Type} (c : BitVec 7) :
    ∀ (xs : List α) (f : α → BitVec 7),
      xs.foldl (fun acc x => acc ^^^ gf7Mul c (f x)) 0#7 =
        gf7Mul c (xs.foldl (fun acc x => acc ^^^ f x) 0#7)
  | [], _ => by simp [gf7Mul_zero_right]
  | x :: xs, f => by
      simp only [List.foldl_cons, BitVec.zero_xor]
      rw [foldl_bv7_xor_init xs (fun y => gf7Mul c (f y)) (gf7Mul c (f x)),
          foldl_bv7_xor_init xs f (f x),
          foldl_bv7_xor_scale c xs f,
          gf7Mul_xor_right]

private theorem foldl_bv7_delta_nodup {α : Type} [DecidableEq α] :
    ∀ (xs : List α) (target : α) (f : α → BitVec 7),
      xs.Nodup → target ∈ xs →
      (∀ y ∈ xs, y ≠ target → f y = 0#7) →
      xs.foldl (fun acc x => acc ^^^ f x) 0#7 = f target
  | [], _, _, _, hm, _ => nomatch hm
  | x :: xs, target, f, hNd, hm, hOther0 => by
      rw [List.nodup_cons] at hNd
      simp only [List.foldl_cons, BitVec.zero_xor]
      rw [foldl_bv7_xor_init]
      by_cases hxt : x = target
      · subst hxt
        have hTail0 : ∀ (ys : List α), (∀ y ∈ ys, f y = 0#7) →
            ys.foldl (fun acc y => acc ^^^ f y) 0#7 = 0#7 := by
          intro ys
          induction ys with
          | nil => intro _; rfl
          | cons y yr ih =>
              intro hAll0
              simp only [List.foldl_cons, BitVec.zero_xor, hAll0 y (by simp)]
              exact ih (fun u hu => hAll0 u (by simp [hu]))
        rw [hTail0 xs (fun y hy => hOther0 y (by simp [hy]) (fun e => hNd.1 (e ▸ hy))),
            BitVec.xor_zero]
      · rcases List.mem_cons.mp hm with rfl | hmXs
        · exact False.elim (hxt rfl)
        · rw [hOther0 x (by simp) hxt, BitVec.zero_xor]
          exact foldl_bv7_delta_nodup xs target f hNd.2 hmXs
            (fun y hy hne => hOther0 y (by simp [hy]) hne)

private theorem bvEval7_eq_support_sum (c : BitVec 127) (e : Nat) :
    let S := (List.range 127).filter (fun j => c.getLsbD j)
    bvEval7 c (gf7Pow 0x02#7 e) =
      S.foldl (fun acc j => acc ^^^ gf7Pow (gf7Pow 0x02#7 j) e) 0#7 ∧
    S.length = bitVecPopcount c := by
  dsimp only
  unfold bvEval7 bitVecPopcount
  have hAux : ∀ m : Nat,
      let Sm := (List.range m).filter (fun j => c.getLsbD j)
      bvEval7Aux c (gf7Pow 0x02#7 e) m =
        Sm.foldl (fun acc j => acc ^^^ gf7Pow (gf7Pow 0x02#7 j) e) 0#7 ∧
      Sm.length = bitVecPopcountAux c m := by
    intro m
    induction m with
    | zero => exact ⟨rfl, rfl⟩
    | succ k ih =>
        dsimp only at ih ⊢
        rw [List.range_succ, List.filter_append, List.filter]
        unfold bvEval7Aux bitVecPopcountAux
        cases hck : c.getLsbD k
        · simp [ih.1, ih.2]
        · simp only [↓reduceIte, List.foldl_append, List.foldl_cons,
                     List.length_append, ih.1, ih.2]
          refine ⟨?_, rfl⟩
          congr 1
          rw [gf7Pow_mul, gf7Pow_mul, Nat.mul_comm e k]
  exact hAux 127

/-- BCH minimum distance `>= 21` on `BitVec 127` via Lagrange annihilator over `GF(2^7)`. -/
private theorem bch127_weight_ge_21 (c : BitVec 127)
    (hNz : c ≠ 0#127)
    (hRoots : ∀ e : Nat, 1 ≤ e → e ≤ 20 → bvEval7 c (gf7Pow 0x02#7 e) = 0#7) :
    21 ≤ bitVecPopcount c := by
  apply Classical.byContradiction
  intro hNotGe
  have hPopLe20 : bitVecPopcount c ≤ 20 := by omega
  let S : List Nat := (List.range 127).filter (fun j => c.getLsbD j)
  have hSNd : S.Nodup := List.Pairwise.sublist List.filter_sublist List.nodup_range
  have hSLen : S.length = bitVecPopcount c := (bvEval7_eq_support_sum c 0).2
  -- Since c != 0#127, some bit j0 < 127 is true
  have hHasBit : ∃ j0 : Nat, j0 < 127 ∧ c.getLsbD j0 = true := by
    apply Classical.byContradiction
    intro hNone
    apply hNz
    apply BitVec.eq_of_getLsbD_eq
    intro j hj
    cases hcj : c.getLsbD j
    · simp
    · exact False.elim (hNone ⟨j, hj, hcj⟩)
  rcases hHasBit with ⟨j0, hj0Lt, hj0Bit⟩
  have hj0Mem : j0 ∈ S := List.mem_filter.mpr ⟨List.mem_range.mpr hj0Lt, hj0Bit⟩
  let Srest : List Nat := S.filter (· != j0)
  have hSrestLen : Srest.length + 1 ≤ S.length := by
    have hPermLen : ∀ (xs : List Nat), j0 ∈ xs →
        (xs.filter (· != j0)).length + 1 ≤ xs.length := by
      intro xs
      induction xs with
      | nil => intro h; nomatch h
      | cons x xr ih =>
          intro hm
          simp only [List.filter, List.length_cons]
          by_cases hxj : x == j0
          · simp only [beq_iff_eq] at hxj
            subst hxj
            simp only [bne_self_eq_false]
            have hLe := List.Sublist.length_le (List.filter_sublist (l := xr) (p := (· != x)))
            omega
          · have hBne : (x != j0) = true :=
              bne_iff_ne.mpr (fun e => hxj (beq_iff_eq.mpr e))
            rcases List.mem_cons.mp hm with rfl | hmXr
            · simp at hxj
            · simp only [hBne, List.length_cons]
              have h1 := ih hmXr
              omega
    exact hPermLen S hj0Mem
  let rootsRest : List (BitVec 7) := Srest.map (gf7Pow 0x02#7)
  let Q : List (BitVec 7) := poly7FromRoots rootsRest
  rcases poly7FromRoots_props rootsRest with ⟨hQLen, hQVanish, hQNonzero⟩
  have hQLenLe20 : Q.length ≤ 20 := by
    have hQLen' : Q.length = rootsRest.length + 1 := hQLen
    rw [List.length_map] at hQLen'
    omega
  -- Sum over j in S of poly7EvalShift Q (α^j) d vanishes for 1 <= d and d + Q.length <= 21
  have hShiftSumZero : ∀ (P : List (BitVec 7)) (d : Nat),
      1 ≤ d → d + P.length ≤ 21 →
      S.foldl (fun acc j => acc ^^^ poly7EvalShift P (gf7Pow 0x02#7 j) d) 0#7 = 0#7 := by
    intro P
    induction P with
    | nil =>
        intro d _ _
        simp only [poly7EvalShift]
        induction S with
        | nil => rfl
        | cons _ sr ih =>
            rw [List.foldl_cons, BitVec.xor_zero]
            exact ih
    | cons p0 ps ih =>
        intro d hdLo hdHi
        rw [List.length_cons] at hdHi
        have hd20 : d ≤ 20 := by omega
        simp only [poly7EvalShift]
        rw [foldl_bv7_xor_add,
            foldl_bv7_xor_scale p0 S (fun j => gf7Pow (gf7Pow 0x02#7 j) d),
            ← (bvEval7_eq_support_sum c d).1,
            hRoots d hdLo hd20,
            gf7Mul_zero_right, BitVec.zero_xor]
        exact ih (d + 1) (by omega) (by omega)
  have hSumZero := hShiftSumZero Q 1 (by omega) (by omega)
  have hTermEq : ∀ j : Nat,
      poly7EvalShift Q (gf7Pow 0x02#7 j) 1 =
        gf7Mul (gf7Pow 0x02#7 j) (poly7Eval Q (gf7Pow 0x02#7 j)) := by
    intro j
    rw [poly7EvalShift_eq Q (gf7Pow 0x02#7 j) 1, gf7Pow, gf7Pow, gf7Mul_one_right]
  have hCollapse :
      S.foldl (fun acc j => acc ^^^ poly7EvalShift Q (gf7Pow 0x02#7 j) 1) 0#7 =
        gf7Mul (gf7Pow 0x02#7 j0) (poly7Eval Q (gf7Pow 0x02#7 j0)) := by
    rw [foldl_bv7_delta_nodup S j0 (fun j => poly7EvalShift Q (gf7Pow 0x02#7 j) 1) hSNd hj0Mem]
    · exact hTermEq j0
    · intro y hy hyNe
      rw [hTermEq y]
      have hyInRest : gf7Pow 0x02#7 y ∈ rootsRest := by
        dsimp only [rootsRest, Srest]
        rw [List.mem_map]
        exact ⟨y, List.mem_filter.mpr ⟨hy, bne_iff_ne.mpr hyNe⟩, rfl⟩
      rw [hQVanish _ hyInRest, gf7Mul_zero_right]
  rw [hCollapse] at hSumZero
  rcases gf7_no_zero_divisors hSumZero with hAlpha0 | hQj0
  · exact gf7Pow_alpha_ne_zero j0 hAlpha0
  · apply hQNonzero (gf7Pow 0x02#7 j0)
    · intro r hr
      dsimp only [rootsRest, Srest] at hr
      rw [List.mem_map] at hr
      rcases hr with ⟨u, huRest, rfl⟩
      rcases List.mem_filter.mp huRest with ⟨huS, huBne⟩
      have huLt127 : u < 127 := List.mem_range.mp (List.mem_filter.mp huS).1
      have huNe : u ≠ j0 := bne_iff_ne.mp huBne
      intro hEqPow
      exact huNe (gf7Pow_alpha_inj hj0Lt huLt127 hEqPow).symm
    · exact hQj0

private theorem ebch128Encode_getLsbD (m : BitVec 64) (i : Nat) (hi : i < 128) :
    (ebch128Encode m).getLsbD i =
      if i == 0 then (bitVecPopcount (ebch128Cyc127 m) % 2 == 1)
      else (ebch128Cyc127 m).getLsbD (i - 1) := by
  unfold ebch128Encode
  dsimp only
  let c127 := ebch128Cyc127 m
  let oddPar : Bool := bitVecPopcount c127 % 2 == 1
  change (((c127.zeroExtend 128 <<< 1) ||| (if oddPar then 1#128 else 0#128)).getLsbD i) =
    if i == 0 then oddPar else c127.getLsbD (i - 1)
  rw [BitVec.getLsbD_or, BitVec.getLsbD_shiftLeft]
  by_cases hi0 : i = 0
  · subst hi0
    cases oddPar <;> simp
  · have hi0F : (i == 0) = false := beq_false_of_ne hi0
    have hNotLt1 : ¬(i < 1) := by omega
    have hLow0 : (if oddPar then 1#128 else 0#128).getLsbD i = false := by
      cases oddPar
      · simp
      · simp only [↓reduceIte, BitVec.getLsbD_ofNat]
        cases i with
        | zero => omega
        | succ k => simp [Nat.testBit_succ]
    have hiSub128 : i - 1 < 128 := by omega
    simp only [hi, decide_true, hi0F, Bool.false_eq_true, ↓reduceIte,
               hNotLt1, decide_false, Bool.not_false, Bool.true_and, hLow0, Bool.or_false]
    exact bv_getLsbD_zeroExtend c127 (i - 1) hiSub128

private theorem ebch128Encode_popcount (m : BitVec 64) :
    bitVecPopcount (ebch128Encode m) =
      (if bitVecPopcount (ebch128Cyc127 m) % 2 == 1 then 1 else 0) +
        bitVecPopcount (ebch128Cyc127 m) := by
  unfold bitVecPopcount
  have hStep : ∀ k : Nat, k ≤ 127 →
      bitVecPopcountAux (ebch128Encode m) (k + 1) =
        (if bitVecPopcount (ebch128Cyc127 m) % 2 == 1 then 1 else 0) +
          bitVecPopcountAux (ebch128Cyc127 m) k := by
    intro k hk
    induction k with
    | zero =>
        simp only [bitVecPopcountAux, ebch128Encode_getLsbD m 0 (by decide)]
        simp
    | succ s ih =>
        rw [bitVecPopcountAux, ih (by omega),
            ebch128Encode_getLsbD m (s + 1) (by omega)]
        have hNe0 : (s + 1 == 0) = false := beq_false_of_ne (by omega)
        have hSub : s + 1 - 1 = s := by omega
        simp only [hNe0, Bool.false_eq_true, ↓reduceIte, hSub, bitVecPopcountAux]
        omega
  exact hStep 127 (Nat.le_refl 127)

private theorem polyMod127By63Aux_zero (g127 : BitVec 127) :
    ∀ k : Nat, polyMod127By63Aux g127 k 0#127 = 0#127
  | 0 => rfl
  | k + 1 => by
      unfold polyMod127By63Aux
      dsimp only
      rw [bvBitMask_eq_ite]
      simp [polyMod127By63Aux_zero g127 k]

private theorem polyMod127By63Aux_xor (g127 : BitVec 127) :
    ∀ (k : Nat) (a b : BitVec 127),
      polyMod127By63Aux g127 k (a ^^^ b) =
        polyMod127By63Aux g127 k a ^^^ polyMod127By63Aux g127 k b
  | 0, _, _ => rfl
  | k + 1, a, b => by
      unfold polyMod127By63Aux
      dsimp only
      rw [bvBitMask_eq_ite, bvBitMask_eq_ite, bvBitMask_eq_ite,
          bv_ite_xor_bit, bv_xor_xor_comm]
      exact polyMod127By63Aux_xor g127 k _ _

private theorem ebch128Cyc127_zero : ebch128Cyc127 0#64 = 0#127 := by
  unfold ebch128Cyc127
  dsimp only
  have hSh0 : ((0#64).zeroExtend 127 <<< 63) = 0#127 := by decide
  rw [hSh0]
  simp [polyMod127By63Aux_zero]

private theorem ebch128Cyc127_xor (a b : BitVec 64) :
    ebch128Cyc127 (a ^^^ b) = ebch128Cyc127 a ^^^ ebch128Cyc127 b := by
  unfold ebch128Cyc127
  dsimp only
  rw [bv_zeroExtend_xor, bv_shiftLeft_xor, polyMod127By63Aux_xor, bv_and_xor, bv_xor_xor_comm]

private theorem popcount_xor_mod2 {w : Nat} (a b : BitVec w) :
    bitVecPopcount (a ^^^ b) % 2 = (bitVecPopcount a + bitVecPopcount b) % 2 := by
  unfold bitVecPopcount
  have hAux : ∀ k : Nat,
      bitVecPopcountAux (a ^^^ b) k % 2 = (bitVecPopcountAux a k + bitVecPopcountAux b k) % 2 := by
    intro k
    induction k with
    | zero => rfl
    | succ m ih =>
        unfold bitVecPopcountAux
        rw [BitVec.getLsbD_xor]
        cases a.getLsbD m <;> cases b.getLsbD m <;> simp <;> omega
  exact hAux w

private theorem ebch128Encode_zero : ebch128Encode 0#64 = 0#128 := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  rw [ebch128Encode_getLsbD 0#64 i hi, ebch128Cyc127_zero]
  have hPop0 : bitVecPopcount 0#127 = 0 := by decide
  by_cases hi0 : i == 0 <;> simp [hi0, hPop0]

private theorem ebch128Encode_xor (a b : BitVec 64) :
    ebch128Encode (a ^^^ b) = ebch128Encode a ^^^ ebch128Encode b := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  rw [BitVec.getLsbD_xor, ebch128Encode_getLsbD _ i hi,
      ebch128Encode_getLsbD a i hi, ebch128Encode_getLsbD b i hi,
      ebch128Cyc127_xor]
  by_cases hi0 : i == 0
  · simp only [hi0, ↓reduceIte]
    have hMod := popcount_xor_mod2 (ebch128Cyc127 a) (ebch128Cyc127 b)
    have h1 : bitVecPopcount (ebch128Cyc127 a) % 2 = 0 ∨
              bitVecPopcount (ebch128Cyc127 a) % 2 = 1 := by omega
    have h2 : bitVecPopcount (ebch128Cyc127 b) % 2 = 0 ∨
              bitVecPopcount (ebch128Cyc127 b) % 2 = 1 := by omega
    have hSum : (bitVecPopcount (ebch128Cyc127 a) + bitVecPopcount (ebch128Cyc127 b)) % 2 =
        (bitVecPopcount (ebch128Cyc127 a) % 2 + bitVecPopcount (ebch128Cyc127 b) % 2) % 2 :=
      Nat.add_mod _ _ 2
    rw [hSum] at hMod
    rcases h1 with ha | ha <;> rcases h2 with hb | hb <;>
      simp [ha, hb] at hMod ⊢ <;> simp [hMod]
  · simp [hi0, BitVec.getLsbD_xor]

private theorem cert_ebch128_witness :
    (kEbch128WitnessMsg != 0#64) &&
    (ebch128Encode kEbch128WitnessMsg == kEbch128WitnessCw) &&
    (bitVecPopcount kEbch128WitnessCw == 22) = true :=
  @Eq.refl Bool true

/-- Theorem 47 (`ebch128_distance_22`):
    1. Generator `kEbch128Gen64` (`0xa1ab815bc7ec8025`) has exact degree `63` (bit `63 = true`)
       and factors over `GF(2^7)` (`0x89`, primitive `0x02#7`) into the 63-element cyclotomic
       root set `ebch128Cyclotomic63` containing consecutive powers `1..20`.
    2. `ebch128Encode : BitVec 64 → BitVec 128` is `GF(2)`-linear and injective (exact code
       dimension `64`), produces strictly even-weight codewords, and every nonzero codeword
       has Hamming weight at least `22`.
    3. Explicit witness `kEbch128WitnessMsg` encodes to `kEbch128WitnessCw` of exact weight `22`,
       establishing exact minimum distance `d_min = 22`. -/
theorem ebch128_distance_22 :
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
    bitVecPopcount kEbch128WitnessCw = 22 := by
  have hGen := cert_ebch128_gen_props
  simp only [Bool.and_eq_true, decide_eq_true_eq] at hGen
  have hLen63 : ebch128Cyclotomic63.length = 63 := beq_iff_eq.mp hGen.1.1.1.1.1
  have hNd63 : ebch128Cyclotomic63.Nodup := hGen.1.1.1.1.2
  have h1to20All := hGen.1.1.2
  have hPolyEq : poly7FromRoots (ebch128Cyclotomic63.map (gf7Pow 0x02#7)) =
      (List.range 64).map (fun i => if kEbch128Gen64.getLsbD i then 1#7 else 0#7) :=
    beq_iff_eq.mp hGen.1.2
  have hDeg63 : kEbch128Gen64.getLsbD 63 = true := hGen.2
  have h1to20 : ∀ e : Nat, 1 ≤ e → e ≤ 20 →
      e ∈ ebch128Cyclotomic63 ∧ bvEval7 kEbch128Gen64 (gf7Pow 0x02#7 e) = 0#7 := by
    intro e he1 he20
    have hRow := of_range_all h1to20All e (by omega)
    have hNe0 : (e == 0) = false := beq_false_of_ne (by omega)
    rw [hNe0, Bool.false_or, decide_eq_true_eq] at hRow
    refine ⟨hRow, ?_⟩
    rw [← bvToPoly7_eval, ← hPolyEq]
    exact (poly7FromRoots_props _).2.1 (gf7Pow 0x02#7 e) (List.mem_map.mpr ⟨e, hRow, rfl⟩)
  have hInj : ∀ a b : BitVec 64, ebch128Encode a = ebch128Encode b → a = b := by
    intro a b hEq
    apply BitVec.eq_of_getLsbD_eq
    intro i hi
    have hBit := congrArg (fun w : BitVec 128 => w.getLsbD (64 + i)) hEq
    rw [ebch128Encode_getLsbD a (64 + i) (by omega),
        ebch128Encode_getLsbD b (64 + i) (by omega)] at hBit
    have hNe0 : (64 + i == 0) = false := beq_false_of_ne (by omega)
    have hSub : 64 + i - 1 = 63 + i := by omega
    simp only [hNe0, Bool.false_eq_true, ↓reduceIte, hSub] at hBit
    rw [← (ebch128Cyc127_props a).1 i hi, ← (ebch128Cyc127_props b).1 i hi, hBit]
  have hEven : ∀ m : BitVec 64, bitVecPopcount (ebch128Encode m) % 2 = 0 := by
    intro m
    rw [ebch128Encode_popcount m]
    by_cases hOdd : bitVecPopcount (ebch128Cyc127 m) % 2 = 1
    · simp [hOdd]; omega
    · have hNot1 : (bitVecPopcount (ebch128Cyc127 m) % 2 == 1) = false :=
        beq_false_of_ne hOdd
      simp [hNot1]; omega
  have hDist22 : ∀ m : BitVec 64, m ≠ 0#64 → 22 ≤ bitVecPopcount (ebch128Encode m) := by
    intro m hmNz
    have hcNz : ebch128Cyc127 m ≠ 0#127 := by
      intro hc0
      apply hmNz
      apply BitVec.eq_of_getLsbD_eq
      intro i hi
      rw [← (ebch128Cyc127_props m).1 i hi, hc0]
      simp
    have hCyc21 : 21 ≤ bitVecPopcount (ebch128Cyc127 m) :=
      bch127_weight_ge_21 (ebch128Cyc127 m) hcNz
        (fun e he1 he20 => (ebch128Cyc127_props m).2 e (h1to20 e he1 he20).1)
    rw [ebch128Encode_popcount m]
    by_cases hOdd : bitVecPopcount (ebch128Cyc127 m) % 2 = 1
    · simp [hOdd]; omega
    · have hNot1 : (bitVecPopcount (ebch128Cyc127 m) % 2 == 1) = false :=
        beq_false_of_ne hOdd
      simp [hNot1]; omega
  have hWit := cert_ebch128_witness
  simp only [Bool.and_eq_true, bne_iff_ne, beq_iff_eq, decide_eq_true_eq] at hWit
  exact ⟨hDeg63, hLen63, hNd63, h1to20,
         ebch128Encode_zero, ebch128Encode_xor, hInj, hEven, hDist22,
         hWit.1.1, hWit.1.2, hWit.2⟩

/-! ### 6. Restricted Erasure Uniqueness, Residual Check Dimension & Mode S Burst Window (Theorem 48) -/

private theorem modeSNextResidue_xor_osd (a b : Nat) :
    modeSNextResidue (a ^^^ b) = modeSNextResidue a ^^^ modeSNextResidue b := by
  unfold modeSNextResidue
  dsimp only
  have hNatXor : ∀ x y : Nat, Nat.xor x y = x ^^^ y := fun _ _ => rfl
  simp only [hNatXor]
  apply Nat.eq_of_testBit_eq
  intro i
  have hShXor : ∀ k : Nat, ((a ^^^ b) <<< 1).testBit k = (((a <<< 1) ^^^ (b <<< 1)).testBit k) := by
    intro k
    rw [Nat.testBit_xor, Nat.testBit_shiftLeft, Nat.testBit_shiftLeft, Nat.testBit_shiftLeft,
        Nat.testBit_xor]
    cases decide (k ≥ 1) <;> rfl
  have h24 : ((a ^^^ b) <<< 1).testBit 24 = xor ((a <<< 1).testBit 24) ((b <<< 1).testBit 24) := by
    rw [hShXor 24, Nat.testBit_xor]
  rw [h24]
  cases ha : (a <<< 1).testBit 24 <;> cases hb : (b <<< 1).testBit 24
  · have hCond : xor false false = false := rfl
    rw [hCond]
    simp only [Bool.false_eq_true, ↓reduceIte, Nat.testBit_xor, hShXor i]
  · have hCond : xor false true = true := rfl
    rw [hCond]
    simp only [Bool.false_eq_true, ↓reduceIte, Nat.testBit_xor, hShXor i]
    cases (a <<< 1).testBit i <;> cases (b <<< 1).testBit i <;> cases kModeSGen.testBit i <;> rfl
  · have hCond : xor true false = true := rfl
    rw [hCond]
    simp only [Bool.false_eq_true, ↓reduceIte, Nat.testBit_xor, hShXor i]
    cases (a <<< 1).testBit i <;> cases (b <<< 1).testBit i <;> cases kModeSGen.testBit i <;> rfl
  · have hCond : xor true true = false := rfl
    rw [hCond]
    simp only [Bool.false_eq_true, ↓reduceIte, Nat.testBit_xor, hShXor i]
    cases (a <<< 1).testBit i <;> cases (b <<< 1).testBit i <;> cases kModeSGen.testBit i <;> rfl

private theorem modeSNextResidue_lt24_osd {v : Nat} (hv : v < 2 ^ 24) :
    modeSNextResidue v < 2 ^ 24 := by
  unfold modeSNextResidue
  dsimp only
  have hNatXor : ∀ x y : Nat, Nat.xor x y = x ^^^ y := fun _ _ => rfl
  simp only [hNatXor]
  have hShLt25 : v <<< 1 < 2 ^ 25 := by
    rw [Nat.shiftLeft_eq]
    omega
  have hHighZero : ∀ x : Nat, (∀ k ≥ 24, x.testBit k = false) → x < 2 ^ 24 := by
    intro x hx
    apply Classical.byContradiction
    intro hGe
    have hModEq : x % 2 ^ 24 = x := by
      apply Nat.eq_of_testBit_eq
      intro k
      rw [Nat.testBit_mod_two_pow]
      by_cases hk24 : k < 24
      · simp [hk24]
      · simp [hk24, hx k (by omega)]
    have hLt := Nat.mod_lt x (by decide : 0 < 2 ^ 24)
    omega
  apply hHighZero
  intro k hk24
  have hShHigh : ∀ m ≥ 25, (v <<< 1).testBit m = false := by
    intro m hm25
    exact Nat.testBit_lt_two_pow (Nat.lt_of_lt_of_le hShLt25 (Nat.pow_le_pow_right (by decide) hm25))
  have hGen24 : kModeSGen.testBit 24 = true := by decide
  have hGenHigh : ∀ m ≥ 25, kModeSGen.testBit m = false := by
    intro m hm25
    exact Nat.testBit_lt_two_pow (Nat.lt_of_lt_of_le (by decide : kModeSGen < 2 ^ 25)
      (Nat.pow_le_pow_right (by decide) hm25))
  by_cases hkEq : k = 24
  · subst hkEq
    cases h24 : (v <<< 1).testBit 24
    · simp [h24]
    · simp [Nat.testBit_xor, h24, hGen24]
  · have hk25 : k ≥ 25 := by omega
    cases h24 : (v <<< 1).testBit 24 <;>
      simp [Nat.testBit_xor, hShHigh k hk25, hGenHigh k hk25]

private theorem modeSNextResidue_inj_lt24 {a b : Nat}
    (_ha : a < 2 ^ 24) (_hb : b < 2 ^ 24)
    (hEq : modeSNextResidue a = modeSNextResidue b) : a = b := by
  let d := a ^^^ b
  have hd0 : modeSNextResidue d = 0 := by
    dsimp only [d]
    rw [modeSNextResidue_xor_osd, hEq, Nat.xor_self]
  unfold modeSNextResidue at hd0
  dsimp only at hd0
  have hShBit0 : (d <<< 1).testBit 0 = false := by
    rw [Nat.testBit_shiftLeft]
    simp
  have hGenBit0 : kModeSGen.testBit 0 = true := by decide
  cases h24 : (d <<< 1).testBit 24
  · rw [h24] at hd0
    simp only [Bool.false_eq_true, ↓reduceIte] at hd0
    rw [Nat.shiftLeft_eq] at hd0
    have hdZero : d = 0 := by omega
    have hT := congrArg (· ^^^ b) hdZero
    dsimp only [d] at hT
    rw [Nat.xor_assoc, Nat.xor_self, Nat.xor_zero, Nat.zero_xor] at hT
    exact hT
  · rw [h24] at hd0
    simp only [↓reduceIte] at hd0
    have hBit0 := congrArg (fun x => x.testBit 0) hd0
    change ((d <<< 1) ^^^ kModeSGen).testBit 0 = (0 : Nat).testBit 0 at hBit0
    rw [Nat.testBit_xor, hShBit0, hGenBit0] at hBit0
    nomatch hBit0

private def iterNextOSD : Nat → Nat → Nat
  | 0, v => v
  | s + 1, v => modeSNextResidue (iterNextOSD s v)

private theorem iterNextOSD_xor :
    ∀ (s a b : Nat), iterNextOSD s (a ^^^ b) = iterNextOSD s a ^^^ iterNextOSD s b
  | 0, _, _ => rfl
  | s + 1, a, b => by
      simp only [iterNextOSD, iterNextOSD_xor s a b, modeSNextResidue_xor_osd]

private theorem iterNextOSD_zero : ∀ s : Nat, iterNextOSD s 0 = 0
  | 0 => rfl
  | s + 1 => by simp [iterNextOSD, iterNextOSD_zero s, modeSNextResidue]

private theorem iterNextOSD_lt24 {v : Nat} (hv : v < 2 ^ 24) :
    ∀ s : Nat, iterNextOSD s v < 2 ^ 24
  | 0 => hv
  | s + 1 => modeSNextResidue_lt24_osd (iterNextOSD_lt24 hv s)

private theorem iterNextOSD_inj_lt24 :
    ∀ (s : Nat) {a b : Nat}, a < 2 ^ 24 → b < 2 ^ 24 →
      iterNextOSD s a = iterNextOSD s b → a = b
  | 0, _, _, _, _, h => h
  | s + 1, a, b, ha, hb, h => by
      simp only [iterNextOSD] at h
      have hPrev := modeSNextResidue_inj_lt24 (iterNextOSD_lt24 ha s) (iterNextOSD_lt24 hb s) h
      exact iterNextOSD_inj_lt24 s ha hb hPrev

private theorem modeSResidue_add_osd (t : Nat) :
    ∀ pos : Nat, modeSResidue (pos + t) = iterNextOSD pos (modeSResidue t)
  | 0 => by simp [iterNextOSD]
  | pos + 1 => by
      rw [Nat.succ_add, modeSResidue, modeSResidue_add_osd t pos, iterNextOSD]

private theorem modeSResidue_lt24_pow (t : Nat) (ht : t < 24) :
    modeSResidue t = 1 <<< t := by
  induction t with
  | zero => rfl
  | succ s ih =>
      rw [modeSResidue, ih (by omega)]
      unfold modeSNextResidue
      dsimp only
      have hSh : (1 <<< s) <<< 1 = 1 <<< (s + 1) := by
        simp [Nat.shiftLeft_eq, Nat.pow_succ]
      rw [hSh]
      have hLt : 1 <<< (s + 1) < 2 ^ 24 := by
        rw [Nat.shiftLeft_eq, Nat.one_mul]
        exact Nat.pow_lt_pow_right (by decide) ht
      have hF : (1 <<< (s + 1)).testBit 24 = false := Nat.testBit_lt_two_pow hLt
      rw [hF]
      rfl

/-- Theorem 48 (`restricted_erasure_exact`):
    1. **Exactness & Uniqueness:** For any parity-check matrix `H : BinMat r n` and erasure pattern
       `erasures : Fin e → Fin n` whose restricted columns are `GF(2)`-independent
       (`binColsIndep H erasures`), every consistent right-hand side `rhs` has a unique solution
       `x : Fin e → Bool` to `H_E x = rhs`.
    2. **Residual Check Dimension `rank(H) - rank(H_E)`:** Under invertible row elimination
       `R : BinMat r r` (`R * Rinv = I_r`, `Rinv * R = I_r`) placing `R * H_E` into top-`rE` rows
       (`(R * H_E)_{i, j} = false` for `i >= rE`) and `R * H` into top-`rH` rows (`rE <= rH <= r`)
       with `rH - rE` pivot columns `resPiv : Fin (rH - rE) → Fin n` satisfying
       `(R * H)_{rE + a, resPiv b} = (a == b)`, the `rH - rE` residual rows annihilate every erasure
       column and have exact full row rank `rH - rE` (`binColsIndep H_res resPiv`).
    3. **Contiguous Mode S Burst Window (`<= 24` bits):** Every contiguous erasure window
       `[pos, pos + w)` of width `w <= 24` (`pos + w <= 112`) in the 24-row Mode S CRC parity-check
       matrix has `GF(2)`-independent columns (`binColsIndep`). -/
theorem restricted_erasure_exact :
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
      binColsIndep HmodeS winCols) := by
  refine ⟨?_, ?_, ?_⟩
  · intro r n e H erasures rhs hInd ⟨x, hx⟩
    refine ⟨x, hx, ?_⟩
    intro y hy
    funext j
    let diff : Fin e → Bool := fun t => xor (y t) (x t)
    have hDiffZero : ∀ i : Fin r, binDot (fun t => H i (erasures t)) diff = false := by
      intro i
      dsimp only [diff]
      rw [binDot_xor_right]
      have hx_i := congrFun hx i
      have hy_i := congrFun hy i
      unfold binMatVecMul at hx_i hy_i
      rw [hx_i, hy_i, Bool.xor_self]
    have hj0 := hInd diff hDiffZero j
    dsimp only [diff] at hj0
    cases hyj : y j <;> cases hxj : x j <;> rw [hyj, hxj] at hj0 <;> (try rfl) <;> nomatch hj0
  · intro r n e rE rH hrEH hrHr H R erasures resPiv hVanishE hPivRes
    dsimp only
    constructor
    · intro a j
      have hEq : binMatMul R H ⟨rE + a.val, by omega⟩ (erasures j) =
          binMatMul R (fun r' j' => H r' (erasures j')) ⟨rE + a.val, by omega⟩ j := rfl
      rw [hEq]
      exact hVanishE ⟨rE + a.val, by omega⟩ j (Nat.le_add_right rE a.val)
    · intro coeff hZero b
      have hb := hZero b
      have hRow : (fun t : Fin (rH - rE) => binMatMul R H ⟨rE + b.val, by omega⟩ (resPiv t)) =
          (fun t : Fin (rH - rE) => t == b) := by
        funext t
        rw [hPivRes b t]
        by_cases hbt : b = t
        · subst hbt; simp
        · rw [beq_false_of_ne hbt, beq_false_of_ne (fun e' => hbt e'.symm)]
      rw [hRow, binDot_delta_left] at hb
      exact hb
  · intro pos w hw hEnd
    dsimp only
    intro coeff hZero t
    -- Pack coeff into a < 2^24 polynomial polyVal = \bigoplus_{s < w} coeff(s) * (1 <<< s)
    let polyVal : Nat :=
      (List.finRange w).foldl (fun acc s => if coeff s then acc ^^^ (1 <<< s.val) else acc) 0
    have hPolyTestBit : ∀ k : Nat,
        polyVal.testBit k =
          (List.finRange w).foldl
            (fun acc s => xor acc (decide (k = s.val) && coeff s)) false := by
      intro k
      dsimp only [polyVal]
      have hFold : ∀ (xs : List (Fin w)) (init : Nat),
          (xs.foldl (fun acc s => if coeff s then acc ^^^ (1 <<< s.val) else acc) init).testBit k =
            xs.foldl (fun acc s => xor acc (decide (k = s.val) && coeff s)) (init.testBit k) := by
        intro xs
        induction xs with
        | nil => intro _; rfl
        | cons s sr ih =>
            intro init
            simp only [List.foldl_cons]
            rw [ih]
            congr 1
            have h1Bit : (1 <<< s.val).testBit k = decide (k = s.val) := by
              rw [Nat.testBit_shiftLeft]
              by_cases hks : k < s.val
              · have hNe : k ≠ s.val := by omega
                have hNotGe : ¬(k ≥ s.val) := by omega
                simp [hNotGe, hNe]
              · have hGe : k ≥ s.val := by omega
                rw [decide_eq_true hGe, Bool.true_and]
                cases hSub : k - s.val with
                | zero =>
                    have hEq : k = s.val := by omega
                    simp [hEq]
                | succ u =>
                    have hNe : k ≠ s.val := by omega
                    simp [Nat.testBit_succ, hNe]
            cases coeff s <;> simp [Nat.testBit_xor, h1Bit]
      have h0Bit : (0 : Nat).testBit k = false := Nat.zero_testBit k
      rw [hFold (List.finRange w) 0, h0Bit]
    have hPolyLt24 : polyVal < 2 ^ 24 := by
      have hHighZero : ∀ x : Nat, (∀ k ≥ 24, x.testBit k = false) → x < 2 ^ 24 := by
        intro x hx
        apply Classical.byContradiction
        intro hGe
        have hModEq : x % 2 ^ 24 = x := by
          apply Nat.eq_of_testBit_eq
          intro k
          rw [Nat.testBit_mod_two_pow]
          by_cases hk24 : k < 24
          · simp [hk24]
          · simp [hk24, hx k (by omega)]
        have hLt := Nat.mod_lt x (by decide : 0 < 2 ^ 24)
        omega
      apply hHighZero
      intro k hk24
      rw [hPolyTestBit k]
      have hAllF : ∀ (xs : List (Fin w)),
          xs.foldl (fun acc s => xor acc (decide (k = s.val) && coeff s)) false = false := by
        intro xs
        induction xs with
        | nil => rfl
        | cons s sr ih =>
            have hNe : k ≠ s.val := by have := s.isLt; omega
            simp [hNe, ih]
      exact hAllF (List.finRange w)
    -- Image iterNextOSD pos polyVal equals XOR sum of modeSResidue (pos + s.val)
    have hIterPoly :
        iterNextOSD pos polyVal =
          (List.finRange w).foldl
            (fun acc s => if coeff s then acc ^^^ modeSResidue (pos + s.val) else acc) 0 := by
      dsimp only [polyVal]
      have hFold : ∀ (xs : List (Fin w)) (init : Nat),
          iterNextOSD pos (xs.foldl (fun acc s => if coeff s then acc ^^^ (1 <<< s.val) else acc) init) =
            xs.foldl (fun acc s => if coeff s then acc ^^^ modeSResidue (pos + s.val) else acc)
              (iterNextOSD pos init) := by
        intro xs
        induction xs with
        | nil => intro _; rfl
        | cons s sr ih =>
            intro init
            simp only [List.foldl_cons]
            rw [ih]
            congr 1
            cases coeff s
            · rfl
            · simp only [↓reduceIte, iterNextOSD_xor, modeSResidue_add_osd,
                         modeSResidue_lt24_pow s.val (Nat.lt_of_lt_of_le s.isLt hw)]
      rw [hFold (List.finRange w) 0, iterNextOSD_zero]
    -- Show iterNextOSD pos polyVal = 0 because < 2^24 and bits 0..23 match hZero r = false
    have hImgZero : iterNextOSD pos polyVal = 0 := by
      apply Nat.eq_of_testBit_eq
      intro k
      by_cases hk24 : k < 24
      · rw [hIterPoly]
        have hBitEq : ∀ (xs : List (Fin w)) (init : Nat),
            (xs.foldl (fun acc s => if coeff s then acc ^^^ modeSResidue (pos + s.val) else acc) init).testBit k =
              xs.foldl (fun acc s => xor acc ((modeSResidue (pos + s.val)).testBit k && coeff s)) (init.testBit k) := by
          intro xs
          induction xs with
          | nil => intro _; rfl
          | cons s sr ih =>
              intro init
              simp only [List.foldl_cons]
              rw [ih]
              congr 1
              cases coeff s <;> simp [Nat.testBit_xor]
        rw [hBitEq (List.finRange w) 0, Nat.zero_testBit]
        exact hZero ⟨k, hk24⟩
      · rw [Nat.zero_testBit]
        have hkGe24 : 24 ≤ k := by omega
        exact Nat.testBit_lt_two_pow
          (Nat.lt_of_lt_of_le (iterNextOSD_lt24 hPolyLt24 pos)
            (Nat.pow_le_pow_right (by decide) hkGe24))
    have hPolyZero : polyVal = 0 :=
      iterNextOSD_inj_lt24 pos hPolyLt24 (by decide : 0 < 2 ^ 24)
        (hImgZero.trans (iterNextOSD_zero pos).symm)
    have hBitT := congrArg (fun x => x.testBit t.val) hPolyZero
    rw [hPolyTestBit t.val, Nat.zero_testBit] at hBitT
    have hCong : (List.finRange w).foldl
        (fun acc s => xor acc (decide (t.val = s.val) && coeff s)) false =
        binDot (fun s : Fin w => s == t) coeff := by
      unfold binDot
      apply foldl_xor_congr
      intro s _
      by_cases hst : s = t
      · subst hst; simp
      · have hValNe : t.val ≠ s.val := fun hv => hst (Fin.ext hv.symm)
        simp [hst, hValNe, beq_false_of_ne]
    rw [hCong, binDot_delta_left] at hBitT
    exact hBitT

/-! ### Private Proof Helpers for `osd_byte_dp_tail_conservative` -/

private theorem osd_foldl_add_init {α : Type} (f : α → Nat) (xs : List α) (init : Nat) :
    xs.foldl (fun acc x => acc + f x) init = init + xs.foldl (fun acc x => acc + f x) 0 := by
  induction xs generalizing init with
  | nil => simp
  | cons x xr ih =>
      simp only [List.foldl_cons, Nat.zero_add]
      rw [ih (init + f x), ih (f x)]
      omega

private theorem osd_foldl_nat_init (xs : List Nat) (init : Nat) :
    xs.foldl (· + ·) init = init + xs.foldl (· + ·) 0 :=
  osd_foldl_add_init id xs init

private theorem osd_foldl_int_init {α : Type} (f : α → Int) (xs : List α) (init : Int) :
    xs.foldl (fun acc x => acc + f x) init = init + xs.foldl (fun acc x => acc + f x) 0 := by
  induction xs generalizing init with
  | nil => simp
  | cons x xr ih =>
      simp only [List.foldl_cons, Int.zero_add]
      rw [ih (init + f x), ih (f x)]
      omega

private theorem osd_llrBitDisagree_eq_natAbs (ell : Int) (bit : Bool) :
    llrBitDisagree ell bit =
      if bit != llrHardBit ell then Int.ofNat ell.natAbs else 0 := by
  unfold llrBitDisagree llrHardBit
  cases bit <;> by_cases hlt : ell < 0 <;> by_cases hgt : ell > 0 <;>
    simp [hlt, hgt] <;> omega

private theorem osd_llrBitDisagree_nonneg (ell : Int) (bit : Bool) :
    0 ≤ llrBitDisagree ell bit := by
  rw [osd_llrBitDisagree_eq_natAbs]
  split
  · exact Int.natCast_nonneg _
  · exact Int.le_refl 0

private theorem osd_erase_first {α : Type} [DecidableEq α] (a : α) :
    ∀ {ys : List α}, a ∈ ys → ys.Nodup →
      ∃ zs : List α, zs.Nodup ∧ zs.length + 1 = ys.length ∧
        ∀ x : α, x ∈ zs ↔ (x ∈ ys ∧ x ≠ a)
  | [], hMem, _ => nomatch hMem
  | y :: yr, hMem, hNd => by
      rw [List.nodup_cons] at hNd
      by_cases hEq : a = y
      · subst hEq
        refine ⟨yr, hNd.2, rfl, ?_⟩
        intro x
        simp only [List.mem_cons]
        constructor
        · intro hx; exact ⟨Or.inr hx, fun h => hNd.1 (h ▸ hx)⟩
        · rintro ⟨rfl | hx, hNe⟩
          · exact False.elim (hNe rfl)
          · exact hx
      · rcases List.mem_cons.mp hMem with hAy | hInYr
        · exact False.elim (hEq hAy)
        · rcases osd_erase_first a hInYr hNd.2 with ⟨zs, hZsNd, hZsLen, hZsMem⟩
          refine ⟨y :: zs, ?_, by simp [hZsLen], ?_⟩
          · rw [List.nodup_cons]
            refine ⟨fun hy => hNd.1 ((hZsMem y).mp hy).1, hZsNd⟩
          · intro x
            simp only [List.mem_cons, hZsMem]
            constructor
            · rintro (rfl | ⟨hx, hNe⟩)
              · exact ⟨Or.inl rfl, fun h => hEq h.symm⟩
              · exact ⟨Or.inr hx, hNe⟩
            · rintro ⟨rfl | hx, hNe⟩
              · exact Or.inl rfl
              · exact Or.inr ⟨hx, hNe⟩

private theorem osd_nodup_length_le_of_subset {α : Type} [DecidableEq α] :
    ∀ {xs ys : List α}, xs.Nodup → ys.Nodup → (∀ x ∈ xs, x ∈ ys) → xs.length ≤ ys.length
  | [], _, _, _, _ => Nat.zero_le _
  | x :: xr, ys, hNdX, hNdY, hSub => by
      rw [List.nodup_cons] at hNdX
      have hxIn : x ∈ ys := hSub x List.mem_cons_self
      rcases osd_erase_first x hxIn hNdY with ⟨zs, hZsNd, hZsLen, hZsMem⟩
      have hSubXr : ∀ z ∈ xr, z ∈ zs := by
        intro z hz
        have hzNe : z ≠ x := fun hEq => hNdX.1 (hEq ▸ hz)
        exact (hZsMem z).mpr ⟨hSub z (List.mem_cons_of_mem x hz), hzNe⟩
      have hLe := osd_nodup_length_le_of_subset hNdX.2 hZsNd hSubXr
      simp only [List.length_cons]
      omega

private theorem osd_nodup_sum_le_of_subset {α : Type} [DecidableEq α] (f : α → Nat) :
    ∀ {xs ys : List α}, xs.Nodup → ys.Nodup → (∀ x ∈ xs, x ∈ ys) →
      xs.foldl (fun acc x => acc + f x) 0 ≤ ys.foldl (fun acc x => acc + f x) 0
  | [], _, _, _, _ => Nat.zero_le _
  | x :: xr, ys, hNdX, hNdY, hSub => by
      rw [List.nodup_cons] at hNdX
      have hxIn : x ∈ ys := hSub x List.mem_cons_self
      have hEraseSum : ∀ {ws : List α}, x ∈ ws → ws.Nodup →
          ∃ zs : List α, zs.Nodup ∧
            ws.foldl (fun acc w => acc + f w) 0 = f x + zs.foldl (fun acc w => acc + f w) 0 ∧
            ∀ z : α, z ∈ zs ↔ (z ∈ ws ∧ z ≠ x) := by
        intro ws hIn hW
        induction ws with
        | nil => nomatch hIn
        | cons w wr ih =>
            rw [List.nodup_cons] at hW
            by_cases hEq : x = w
            · subst hEq
              refine ⟨wr, hW.2, ?_, ?_⟩
              · simp only [List.foldl_cons, Nat.zero_add]
                exact osd_foldl_add_init f wr (f x)
              · intro z
                simp only [List.mem_cons]
                constructor
                · intro hz; exact ⟨Or.inr hz, fun h => hW.1 (h ▸ hz)⟩
                · rintro ⟨rfl | hz, hNe⟩
                  · exact False.elim (hNe rfl)
                  · exact hz
            · rcases List.mem_cons.mp hIn with hXw | hInWr
              · exact False.elim (hEq hXw)
              · rcases ih hInWr hW.2 with ⟨zs, hZNd, hZSum, hZMem⟩
                refine ⟨w :: zs, ?_, ?_, ?_⟩
                · rw [List.nodup_cons]
                  exact ⟨fun hw => hW.1 ((hZMem w).mp hw).1, hZNd⟩
                · simp only [List.foldl_cons, Nat.zero_add]
                  rw [osd_foldl_add_init f wr (f w), osd_foldl_add_init f zs (f w), hZSum]
                  omega
                · intro z
                  simp only [List.mem_cons, hZMem]
                  constructor
                  · rintro (rfl | ⟨hz, hNe⟩)
                    · exact ⟨Or.inl rfl, fun h => hEq h.symm⟩
                    · exact ⟨Or.inr hz, hNe⟩
                  · rintro ⟨rfl | hz, hNe⟩
                    · exact Or.inl rfl
                    · exact Or.inr ⟨hz, hNe⟩
      rcases hEraseSum hxIn hNdY with ⟨zs, hZsNd, hYsSum, hZsMem⟩
      have hSubXr : ∀ z ∈ xr, z ∈ zs := by
        intro z hz
        exact (hZsMem z).mpr ⟨hSub z (List.mem_cons_of_mem x hz), fun hEq => hNdX.1 (hEq ▸ hz)⟩
      have hLe := osd_nodup_sum_le_of_subset f hNdX.2 hZsNd hSubXr
      simp only [List.foldl_cons, Nat.zero_add]
      rw [osd_foldl_add_init f xr (f x), hYsSum]
      omega

private theorem osd_nodup_map_of_inj {α β : Type} (f : α → β) :
    ∀ {xs : List α}, xs.Nodup → (∀ a ∈ xs, ∀ b ∈ xs, f a = f b → a = b) → (xs.map f).Nodup
  | [], _, _ => List.Pairwise.nil
  | x :: xr, hNd, hInj => by
      rw [List.nodup_cons] at hNd
      simp only [List.map_cons, List.nodup_cons]
      refine ⟨?_, osd_nodup_map_of_inj f hNd.2 (fun a ha b hb =>
        hInj a (List.mem_cons_of_mem x ha) b (List.mem_cons_of_mem x hb))⟩
      intro hIn
      rcases List.mem_map.mp hIn with ⟨y, hyIn, hEq⟩
      have hyx : y = x := hInj y (List.mem_cons_of_mem x hyIn) x List.mem_cons_self hEq
      exact hNd.1 (hyx ▸ hyIn)

private theorem osdInsertNat_length (x : Nat) :
    ∀ ys : List Nat, (osdInsertNat x ys).length = ys.length + 1
  | [] => rfl
  | y :: yr => by
      simp only [osdInsertNat]
      split
      · rfl
      · simp [osdInsertNat_length x yr]

private theorem osdSortNat_length : ∀ xs : List Nat, (osdSortNat xs).length = xs.length
  | [] => rfl
  | x :: xr => by simp [osdSortNat, osdInsertNat_length, osdSortNat_length xr]

private theorem osdInsertNat_mem (x z : Nat) :
    ∀ ys : List Nat, z ∈ osdInsertNat x ys ↔ (z = x ∨ z ∈ ys)
  | [] => by simp [osdInsertNat]
  | y :: yr => by
      simp only [osdInsertNat]
      split
      · simp
      · simp only [List.mem_cons, osdInsertNat_mem x z yr]
        constructor
        · rintro (rfl | rfl | h); exact Or.inr (Or.inl rfl); exact Or.inl rfl; exact Or.inr (Or.inr h)
        · rintro (rfl | rfl | h); exact Or.inr (Or.inl rfl); exact Or.inl rfl; exact Or.inr (Or.inr h)

private theorem osdInsertNat_pairwise (x : Nat) :
    ∀ {ys : List Nat}, ys.Pairwise (· ≤ ·) → (osdInsertNat x ys).Pairwise (· ≤ ·)
  | [], _ => List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | y :: yr, hPw => by
      have hPwFull : (y :: yr).Pairwise (· ≤ ·) := hPw
      rcases List.pairwise_cons.mp hPw with ⟨hHead, hTail⟩
      simp only [osdInsertNat]
      by_cases hle : x ≤ y
      · simp only [hle, ↓reduceIte]
        apply List.Pairwise.cons _ hPwFull
        intro z hz
        rcases List.mem_cons.mp hz with rfl | hIn
        · exact hle
        · exact Nat.le_trans hle (hHead z hIn)
      · simp only [hle, ↓reduceIte]
        apply List.Pairwise.cons _ (osdInsertNat_pairwise x hTail)
        intro z hz
        rcases (osdInsertNat_mem x z yr).mp hz with rfl | hIn
        · omega
        · exact hHead z hIn

private theorem osdSortNat_pairwise : ∀ xs : List Nat, (osdSortNat xs).Pairwise (· ≤ ·)
  | [] => List.Pairwise.nil
  | x :: xr => osdInsertNat_pairwise x (osdSortNat_pairwise xr)

private theorem osdInsertNat_sum (x : Nat) :
    ∀ ys : List Nat, (osdInsertNat x ys).foldl (· + ·) 0 = x + ys.foldl (· + ·) 0
  | [] => by simp [osdInsertNat]
  | y :: yr => by
      simp only [osdInsertNat]
      split
      · simp only [List.foldl_cons, Nat.zero_add]
        rw [osd_foldl_nat_init yr (x + y), osd_foldl_nat_init yr y]
        omega
      · simp only [List.foldl_cons, Nat.zero_add]
        rw [osd_foldl_nat_init (osdInsertNat x yr) y, osdInsertNat_sum x yr, osd_foldl_nat_init yr y]
        omega

private theorem osdSortNat_sum :
    ∀ xs : List Nat, (osdSortNat xs).foldl (· + ·) 0 = xs.foldl (· + ·) 0
  | [] => rfl
  | x :: xr => by
      simp only [osdSortNat, List.foldl_cons, Nat.zero_add]
      rw [osdInsertNat_sum, osdSortNat_sum xr]; exact (osd_foldl_nat_init xr x).symm

private theorem osdInsertNat_countP (p : Nat → Bool) (x : Nat) :
    ∀ ys : List Nat, (osdInsertNat x ys).countP p = (if p x then 1 else 0) + ys.countP p
  | [] => by simp [osdInsertNat]
  | y :: yr => by
      simp only [osdInsertNat]
      split
      · simp only [List.countP_cons]
        omega
      · simp only [List.countP_cons, osdInsertNat_countP p x yr]
        omega

private theorem osdSortNat_countP (p : Nat → Bool) :
    ∀ xs : List Nat, (osdSortNat xs).countP p = xs.countP p
  | [] => rfl
  | x :: xr => by
      simp only [osdSortNat, osdInsertNat_countP, osdSortNat_countP p xr, List.countP_cons]
      omega

private theorem osd_sorted_countP_ge_succ {xs : List Nat} (hPw : xs.Pairwise (· ≤ ·))
    (i : Nat) (hi : i < xs.length) :
    i + 1 ≤ xs.countP (fun z => decide (z ≤ xs[i]'hi)) := by
  induction xs generalizing i with
  | nil => nomatch hi
  | cons x xr ih =>
      rw [List.pairwise_cons] at hPw
      cases i with
      | zero =>
          simp only [List.countP_cons, List.getElem_cons_zero, Nat.le_refl, decide_true, ↓reduceIte]
          omega
      | succ i' =>
          have hi' : i' < xr.length := Nat.lt_of_succ_lt_succ hi
          have hHeadLe : x ≤ xr[i']'hi' := hPw.1 _ (List.getElem_mem _)
          simp only [List.countP_cons, List.getElem_cons_succ, hHeadLe, decide_true, ↓reduceIte]
          have hRec := ih hPw.2 i' hi'
          omega

private theorem osd_countP_eq_zero_of_all_gt (t : Nat) :
    ∀ {ys : List Nat}, (∀ z ∈ ys, t < z) → ys.countP (fun z => decide (z ≤ t)) = 0
  | [], _ => rfl
  | y :: yr, hAll => by
      have hy : ¬(y ≤ t) := by have := hAll y List.mem_cons_self; omega
      simp only [List.countP_cons, hy, decide_false, Bool.false_eq_true, ↓reduceIte, Nat.add_zero]
      exact osd_countP_eq_zero_of_all_gt t (fun z hz => hAll z (List.mem_cons_of_mem y hz))

private theorem osd_sorted_countP_le_idx {xs : List Nat} (hPw : xs.Pairwise (· ≤ ·))
    (i t : Nat) (hi : i < xs.length) (hLt : t < xs[i]'hi) :
    xs.countP (fun z => decide (z ≤ t)) ≤ i := by
  induction xs generalizing i with
  | nil => nomatch hi
  | cons x xr ih =>
      rw [List.pairwise_cons] at hPw
      cases i with
      | zero =>
          apply Nat.le_of_eq
          apply osd_countP_eq_zero_of_all_gt t
          intro z hz
          rcases List.mem_cons.mp hz with rfl | hIn
          · simpa using hLt
          · exact Nat.lt_of_lt_of_le (by simpa using hLt) (hPw.1 z hIn)
      | succ i' =>
          have hi' : i' < xr.length := Nat.lt_of_succ_lt_succ hi
          have hRec := ih hPw.2 i' hi' (by simpa using hLt)
          simp only [List.countP_cons]
          split <;> omega

private theorem osd_take_sum_pointwise_le :
    ∀ (req : Nat) {as bs : List Nat} (_hReqA : req ≤ as.length) (_hReqB : req ≤ bs.length),
      (∀ (i : Nat) (hiA : i < as.length) (hiB : i < bs.length), i < req → bs[i]'hiB ≤ as[i]'hiA) →
      osdPrefixSumNat bs req ≤ osdPrefixSumNat as req
  | 0, _, _, _, _, _ => Nat.le_refl _
  | _ + 1, [], _, hReqA, _, _ => nomatch hReqA
  | _ + 1, _ :: _, [], _, hReqB, _ => nomatch hReqB
  | req + 1, a :: ar, b :: br, hReqA, hReqB, hPt => by
      unfold osdPrefixSumNat
      simp only [List.take_succ_cons, List.foldl_cons, Nat.zero_add]
      rw [osd_foldl_nat_init (br.take req) b, osd_foldl_nat_init (ar.take req) a]
      have h0 : b ≤ a := hPt 0 (Nat.zero_lt_succ _) (Nat.zero_lt_succ _) (Nat.zero_lt_succ _)
      have hTail : osdPrefixSumNat br req ≤ osdPrefixSumNat ar req :=
        osd_take_sum_pointwise_le req
          (Nat.le_of_succ_le_succ hReqA) (Nat.le_of_succ_le_succ hReqB)
          (fun i hiA hiB hiR => hPt (i + 1) (Nat.succ_lt_succ hiA) (Nat.succ_lt_succ hiB) (Nat.succ_lt_succ hiR))
      unfold osdPrefixSumNat at hTail
      omega

private theorem osdPrefixSumNat_mono (xs : List Nat) {r1 r2 : Nat} (hle : r1 ≤ r2) :
    osdPrefixSumNat xs r1 ≤ osdPrefixSumNat xs r2 := by
  unfold osdPrefixSumNat
  induction xs generalizing r1 r2 with
  | nil => simp
  | cons x xr ih =>
      cases r1 with
      | zero => simp
      | succ r1' =>
          cases r2 with
          | zero => nomatch hle
          | succ r2' =>
              simp only [List.take_succ_cons, List.foldl_cons, Nat.zero_add]
              rw [osd_foldl_nat_init (xr.take r1') x, osd_foldl_nat_init (xr.take r2') x]
              have hRec := ih (Nat.le_of_succ_le_succ hle)
              omega

private theorem osd_sorted_dominates_of_inj {α β : Type} [DecidableEq α] [DecidableEq β]
    (us : List α) (vs : List β) (keyU : α → Nat) (keyV : β → Nat) (f : α → β)
    (hNdU : us.Nodup) (hNdV : vs.Nodup)
    (hMapMem : ∀ u ∈ us, f u ∈ vs)
    (hInj : ∀ u1 ∈ us, ∀ u2 ∈ us, f u1 = f u2 → u1 = u2)
    (hKeyLe : ∀ u ∈ us, keyV (f u) ≤ keyU u) :
    let sortU := osdSortNat (us.map keyU)
    let sortV := osdSortNat (vs.map keyV)
    sortU.length ≤ sortV.length ∧
    ∀ req : Nat, req ≤ sortU.length → osdPrefixSumNat sortV req ≤ osdPrefixSumNat sortU req := by
  dsimp only
  have hLenU : (osdSortNat (us.map keyU)).length = us.length := by
    rw [osdSortNat_length, List.length_map]
  have hLenV : (osdSortNat (vs.map keyV)).length = vs.length := by
    rw [osdSortNat_length, List.length_map]
  have hSubLen : us.length ≤ vs.length := by
    have hMapNd : (us.map f).Nodup := osd_nodup_map_of_inj f hNdU hInj
    have hLenMap : (us.map f).length = us.length := List.length_map _
    rw [← hLenMap]
    exact osd_nodup_length_le_of_subset hMapNd hNdV (by
      intro b hb
      rcases List.mem_map.mp hb with ⟨u, hu, rfl⟩
      exact hMapMem u hu)
  have hCountLe : ∀ t : Nat,
      (osdSortNat (us.map keyU)).countP (fun z => decide (z ≤ t)) ≤
        (osdSortNat (vs.map keyV)).countP (fun z => decide (z ≤ t)) := by
    intro t
    rw [osdSortNat_countP, osdSortNat_countP]
    have hCountMap : ∀ {γ : Type} (g : γ → Nat) (ws : List γ),
        (ws.map g).countP (fun z => decide (z ≤ t)) =
          (ws.filter (fun w => decide (g w ≤ t))).length := by
      intro γ g ws
      induction ws with
      | nil => rfl
      | cons w wr ih =>
          simp only [List.map_cons, List.countP_cons, List.filter_cons]
          cases decide (g w ≤ t) <;> simp [ih] <;> omega
    rw [hCountMap keyU us, hCountMap keyV vs]
    let uSub := us.filter (fun u => decide (keyU u ≤ t))
    let vSub := vs.filter (fun v => decide (keyV v ≤ t))
    have hUNd : uSub.Nodup := List.Pairwise.sublist List.filter_sublist hNdU
    have hVNd : vSub.Nodup := List.Pairwise.sublist List.filter_sublist hNdV
    have hMapSubNd : (uSub.map f).Nodup :=
      osd_nodup_map_of_inj f hUNd (fun u1 h1 u2 h2 =>
        hInj u1 (List.mem_filter.mp h1).1 u2 (List.mem_filter.mp h2).1)
    have hSubIn : ∀ b ∈ uSub.map f, b ∈ vSub := by
      intro b hb
      rcases List.mem_map.mp hb with ⟨u, hu, rfl⟩
      rcases List.mem_filter.mp hu with ⟨huIn, huLeB⟩
      have huLe : keyU u ≤ t := of_decide_eq_true huLeB
      have hvLe : keyV (f u) ≤ t := Nat.le_trans (hKeyLe u huIn) huLe
      exact List.mem_filter.mpr ⟨hMapMem u huIn, decide_eq_true hvLe⟩
    have hLen := osd_nodup_length_le_of_subset hMapSubNd hVNd hSubIn
    simpa using hLen
  refine ⟨by omega, ?_⟩
  intro req hReqU
  have hReqV : req ≤ (osdSortNat (vs.map keyV)).length := by omega
  apply osd_take_sum_pointwise_le req hReqU hReqV
  intro i hiU hiV _
  let valU := (osdSortNat (us.map keyU))[i]'hiU
  let valV := (osdSortNat (vs.map keyV))[i]'hiV
  by_cases hLe : valV ≤ valU
  · exact hLe
  · have hLt : valU < valV := by omega
    have hGe1 := osd_sorted_countP_ge_succ (osdSortNat_pairwise (us.map keyU)) i hiU
    have hLe2 := osd_sorted_countP_le_idx (osdSortNat_pairwise (vs.map keyV)) i valU hiV hLt
    have hMid := hCountLe valU
    dsimp only [valU] at hMid hLe2
    omega

private theorem osdColByteIdx_byteBit {nBytes : Nat} (b : Fin nBytes) (r : Fin 8) :
    osdColByteIdx (osdByteBitIdx b r) = b ∧
    osdColBitInByte (osdByteBitIdx b r) = r := by
  constructor
  · apply Fin.ext
    unfold osdColByteIdx osdByteBitIdx
    dsimp only
    have hb := b.isLt
    have hr := r.isLt
    have hShr := Nat.shiftRight_eq_div_pow (8 * b.val + r.val) 3
    omega
  · apply Fin.ext
    unfold osdColBitInByte osdByteBitIdx
    dsimp only
    have hr := r.isLt
    omega

private theorem osdByteBitIdx_colSplit {nBytes : Nat} (col : Fin (8 * nBytes)) :
    osdByteBitIdx (osdColByteIdx col) (osdColBitInByte col) = col := by
  apply Fin.ext
  unfold osdByteBitIdx osdColByteIdx osdColBitInByte
  dsimp only
  have hShr := Nat.shiftRight_eq_div_pow col.val 3
  omega

private theorem osdByteMinNonPiv_spec {k nBytes : Nat} (llrs : Fin (8 * nBytes) → Int)
    (piv : Fin k → Fin (8 * nBytes)) (b : Fin nBytes) :
    (osdByteMinNonPiv llrs piv b = none ↔
      ∀ r : Fin 8, osdIsPivotCol piv (osdByteBitIdx b r) = true) ∧
    (∀ m : Nat, osdByteMinNonPiv llrs piv b = some m →
      (∃ r : Fin 8,
        osdIsPivotCol piv (osdByteBitIdx b r) = false ∧
        (llrs (osdByteBitIdx b r)).natAbs = m) ∧
      (∀ r : Fin 8,
        osdIsPivotCol piv (osdByteBitIdx b r) = false →
        m ≤ (llrs (osdByteBitIdx b r)).natAbs)) := by
  let stepFn (acc : Option Nat) (r : Fin 8) : Option Nat :=
    let col := osdByteBitIdx b r
    if osdIsPivotCol piv col then acc
    else optNatMin acc (some (llrs col).natAbs)
  have hFold : ∀ (rs : List (Fin 8)) (visited : List (Fin 8)) (acc : Option Nat),
      ((acc = none ↔ ∀ r ∈ visited, osdIsPivotCol piv (osdByteBitIdx b r) = true) ∧
       (∀ m : Nat, acc = some m →
         (∃ r ∈ visited, osdIsPivotCol piv (osdByteBitIdx b r) = false ∧
           (llrs (osdByteBitIdx b r)).natAbs = m) ∧
         (∀ r ∈ visited, osdIsPivotCol piv (osdByteBitIdx b r) = false →
           m ≤ (llrs (osdByteBitIdx b r)).natAbs))) →
      let res := rs.foldl stepFn acc
      (res = none ↔ ∀ r ∈ visited ++ rs, osdIsPivotCol piv (osdByteBitIdx b r) = true) ∧
      (∀ m : Nat, res = some m →
        (∃ r ∈ visited ++ rs, osdIsPivotCol piv (osdByteBitIdx b r) = false ∧
          (llrs (osdByteBitIdx b r)).natAbs = m) ∧
        (∀ r ∈ visited ++ rs, osdIsPivotCol piv (osdByteBitIdx b r) = false →
          m ≤ (llrs (osdByteBitIdx b r)).natAbs)) := by
    intro rs
    induction rs with
    | nil =>
        intro visited acc hInv
        simpa using hInv
    | cons r rest ih =>
        intro visited acc ⟨hNone, hSome⟩
        dsimp only [List.foldl_cons]
        let acc1 := stepFn acc r
        have hRIn : r ∈ visited ++ [r] := List.mem_append_right visited (@List.mem_singleton_self _ r)
        have hInv1 :
            (acc1 = none ↔ ∀ x ∈ visited ++ [r], osdIsPivotCol piv (osdByteBitIdx b x) = true) ∧
            (∀ m : Nat, acc1 = some m →
              (∃ x ∈ visited ++ [r], osdIsPivotCol piv (osdByteBitIdx b x) = false ∧
                (llrs (osdByteBitIdx b x)).natAbs = m) ∧
              (∀ x ∈ visited ++ [r], osdIsPivotCol piv (osdByteBitIdx b x) = false →
                m ≤ (llrs (osdByteBitIdx b x)).natAbs)) := by
          dsimp only [acc1, stepFn]
          cases hPiv : osdIsPivotCol piv (osdByteBitIdx b r) with
          | true =>
              simp only [↓reduceIte]
              refine ⟨?_, ?_⟩
              · constructor
                · intro hA x hx
                  rcases List.mem_append.mp hx with hV | hR
                  · exact hNone.mp hA x hV
                  · rcases List.mem_singleton.mp hR with rfl; exact hPiv
                · intro hAll
                  exact hNone.mpr (fun x hx => hAll x (List.mem_append_left [r] hx))
              · intro m hA
                rcases hSome m hA with ⟨⟨w, hwIn, hwF, hwEq⟩, hLeAll⟩
                refine ⟨⟨w, List.mem_append_left [r] hwIn, hwF, hwEq⟩, ?_⟩
                intro x hx hxF
                rcases List.mem_append.mp hx with hV | hR
                · exact hLeAll x hV hxF
                · rcases List.mem_singleton.mp hR with rfl
                  rw [hPiv] at hxF; cases hxF
          | false =>
              simp only [Bool.false_eq_true, ↓reduceIte]
              cases hAcc : acc with
              | none =>
                  dsimp only [optNatMin]
                  refine ⟨?_, ?_⟩
                  · constructor
                    · intro h; cases h
                    · intro hAll
                      have := hAll r hRIn
                      rw [hPiv] at this; cases this
                  · intro m hEq
                    injection hEq with hM
                    subst hM
                    refine ⟨⟨r, hRIn, hPiv, rfl⟩, ?_⟩
                    intro x hx hxF
                    rcases List.mem_append.mp hx with hV | hR
                    · have hT := hNone.mp hAcc x hV
                      rw [hT] at hxF; cases hxF
                    · rcases List.mem_singleton.mp hR with rfl
                      exact Nat.le_refl _
              | some m0 =>
                  dsimp only [optNatMin]
                  rcases hSome m0 hAcc with ⟨⟨w, hwIn, hwF, hwEq⟩, hLeAll⟩
                  refine ⟨?_, ?_⟩
                  · constructor
                    · intro h; cases h
                    · intro hAll
                      have := hAll r hRIn
                      rw [hPiv] at this; cases this
                  · intro m hEq
                    injection hEq with hM
                    subst hM
                    let mr := (llrs (osdByteBitIdx b r)).natAbs
                    by_cases hCmp : m0 ≤ mr
                    · have hMinEq : min m0 mr = m0 := Nat.min_eq_left hCmp
                      refine ⟨⟨w, List.mem_append_left [r] hwIn, hwF, by rw [hMinEq]; exact hwEq⟩, ?_⟩
                      intro x hx hxF
                      rw [hMinEq]
                      rcases List.mem_append.mp hx with hV | hR
                      · exact hLeAll x hV hxF
                      · rcases List.mem_singleton.mp hR with rfl
                        exact hCmp
                    · have hMinEq : min m0 mr = mr := Nat.min_eq_right (by omega)
                      refine ⟨⟨r, hRIn, hPiv, hMinEq.symm⟩, ?_⟩
                      intro x hx hxF
                      rw [hMinEq]
                      rcases List.mem_append.mp hx with hV | hR
                      · have h0 := hLeAll x hV hxF
                        omega
                      · rcases List.mem_singleton.mp hR with rfl
                        exact Nat.le_refl _
        have hStep := ih (visited ++ [r]) acc1 hInv1
        simpa [List.append_assoc] using hStep
  have hBase := hFold (List.finRange 8) [] none
    ⟨Iff.intro (fun _ r hr => nomatch hr) (fun _ => rfl), fun _ h => nomatch h⟩
  simp only [List.nil_append] at hBase
  unfold osdByteMinNonPiv
  refine ⟨?_, ?_⟩
  · constructor
    · intro hN r; exact hBase.1.mp hN r (List.mem_finRange r)
    · intro hAll; exact hBase.1.mpr (fun r _ => hAll r)
  · intro m hSm
    rcases hBase.2 m hSm with ⟨⟨r, _, hrF, hrEq⟩, hAll⟩
    exact ⟨⟨r, hrF, hrEq⟩, fun r' hr' => hAll r' (List.mem_finRange r') hr'⟩

private theorem osd_list_find_some {α : Type} (p : α → Bool) :
    ∀ {xs : List α}, xs.any p = true → ∃ x : α, xs.find? p = some x ∧ x ∈ xs ∧ p x = true
  | [], h => nomatch h
  | x :: xr, h => by
      simp only [List.any_cons] at h
      cases hpx : p x with
      | true =>
          exact ⟨x, by simp [List.find?, hpx], List.mem_cons_self, hpx⟩
      | false =>
          simp only [hpx, Bool.false_or] at h
          rcases osd_list_find_some p h with ⟨y, hyF, hyIn, hyP⟩
          exact ⟨y, by simp [List.find?, hpx, hyF], List.mem_cons_of_mem x hyIn, hyP⟩

private theorem osd_filterMap_eq_filter_map {α β : Type} (f : α → Option β) (dflt : β) :
    ∀ xs : List α,
      xs.filterMap f = (xs.filter (fun x => (f x).isSome)).map (fun x => (f x).getD dflt)
  | [] => rfl
  | x :: xr => by
      cases hfx : f x with
      | none =>
          simp [List.filterMap, List.filter, hfx, osd_filterMap_eq_filter_map f dflt xr]
      | some v =>
          simp [List.filterMap, List.filter, hfx, osd_filterMap_eq_filter_map f dflt xr]

private theorem osd_filter_partition_length {α : Type} (p : α → Bool) :
    ∀ xs : List α, (xs.filter p).length + (xs.filter (fun x => !p x)).length = xs.length
  | [] => rfl
  | x :: xr => by
      have ih := osd_filter_partition_length p xr
      cases hpx : p x with
      | true =>
          simp only [List.filter_cons, hpx, ↓reduceIte, Bool.not_true, Bool.false_eq_true, List.length_cons]
          omega
      | false =>
          simp only [List.filter_cons, hpx, Bool.false_eq_true, ↓reduceIte, Bool.not_false, List.length_cons]
          omega

private theorem osd_filter_partition_sum_int {α : Type} (p : α → Bool) (f : α → Int) :
    ∀ xs : List α,
      (xs.filter p).foldl (fun acc x => acc + f x) 0 +
        (xs.filter (fun x => !p x)).foldl (fun acc x => acc + f x) 0 =
      xs.foldl (fun acc x => acc + f x) 0
  | [] => rfl
  | x :: xr => by
      have ih := osd_filter_partition_sum_int p f xr
      cases hpx : p x with
      | true =>
          simp only [List.filter_cons, hpx, ↓reduceIte, Bool.not_true, Bool.false_eq_true, List.foldl_cons, Int.zero_add]
          rw [osd_foldl_int_init f (xr.filter p) (f x), osd_foldl_int_init f xr (f x), ← ih]
          omega
      | false =>
          simp only [List.filter_cons, hpx, Bool.false_eq_true, ↓reduceIte, Bool.not_false, List.foldl_cons, Int.zero_add]
          rw [osd_foldl_int_init f (xr.filter (fun y => !p y)) (f x), osd_foldl_int_init f xr (f x), ← ih]
          omega

private theorem osd_finRange_nodup (m : Nat) : (List.finRange m).Nodup :=
  List.nodup_finRange m

/-! ### Part 3 Helpers: `Q16RatScale` Subtraction-Free Capped DP & Tail Fold -/

private theorem osd_logaddHi_encloses (s : Q16RatScale) (hScale : ValidQ16RatLogAddScale s)
    (unitDen w1 w2 : Nat) (hi1 hi2 : Option Int)
    (h1 : q16RatMassEnclosed s unitDen w1 none hi1)
    (h2 : q16RatMassEnclosed s unitDen w2 none hi2) :
    q16RatMassEnclosed s unitDen (w1 + w2) none (logaddHiWith kLogAddCeilQ16 hi1 hi2) := by
  have hUnit : 0 < unitDen := h1.1
  have hFold := ((lse_fold_sound).2 s hScale unitDen hUnit [(w1, none, hi1), (w2, none, hi2)]
    (by
      intro item hMem
      simp only [List.mem_cons, List.mem_nil_iff, or_false] at hMem
      rcases hMem with rfl | rfl
      · exact h1
      · exact h2)).1
  have hEq : lseFoldHiWith kLogAddCeilQ16 [hi1, hi2] = logaddHiWith kLogAddCeilQ16 hi1 hi2 := by
    unfold lseFoldHiWith
    cases hi1 <;> rfl
  rcases hFold with ⟨_, _, hHi⟩
  dsimp only [List.map, List.foldl] at hHi
  have hW : 0 + w1 + w2 = w1 + w2 := by omega
  rw [hW, hEq] at hHi
  exact ⟨hUnit, trivial, hHi⟩

private theorem osd_stay_encloses (s : Q16RatScale)
    (unitDen stepDen m : Nat) (hStepPos : 0 < stepDen) (hi : Option Int)
    (hEnc : q16RatMassEnclosed s unitDen m none hi) :
    q16RatMassEnclosed s (unitDen * stepDen) (m * stepDen) none hi := by
  rcases hEnc with ⟨hUnit, _, hHi⟩
  refine ⟨Nat.mul_pos hUnit hStepPos, trivial, ?_⟩
  cases hi with
  | none =>
      subst hHi; simp
  | some q =>
      dsimp only at hHi ⊢
      calc
        (m * stepDen) * s.den q = (m * s.den q) * stepDen := by ac_rfl
        _ ≤ (s.num q * unitDen) * stepDen := Nat.mul_le_mul_right stepDen hHi
        _ = s.num q * (unitDen * stepDen) := by ac_rfl

private theorem osd_flip_encloses (s : Q16RatScale)
    (unitDen stepDen a m : Nat) (stepQ16 : Int) (hi : Option Int)
    (hEnc : q16RatMassEnclosed s unitDen m none hi)
    (hStep : q16RatStepEncloses s stepDen a stepQ16) :
    q16RatMassEnclosed s (unitDen * stepDen) (m * a) none (Option.map (· + stepQ16) hi) := by
  rcases hEnc with ⟨hUnit, _, hHi⟩
  rcases hStep with ⟨hStepPos, hProp⟩
  refine ⟨Nat.mul_pos hUnit hStepPos, trivial, ?_⟩
  cases hi with
  | none =>
      subst hHi; simp
  | some q =>
      dsimp only [Option.map] at hHi ⊢
      have hDenPos : 0 < s.den q := s.den_pos q
      have hSc : ((m * a) * s.den (q + stepQ16)) * s.den q ≤
          (s.num (q + stepQ16) * (unitDen * stepDen)) * s.den q := by
        calc
          ((m * a) * s.den (q + stepQ16)) * s.den q
              = (m * s.den q) * (a * s.den (q + stepQ16)) := by ac_rfl
          _ ≤ (s.num q * unitDen) * (a * s.den (q + stepQ16)) :=
                Nat.mul_le_mul_right _ hHi
          _ = ((s.num q * a) * s.den (q + stepQ16)) * unitDen := by ac_rfl
          _ ≤ (s.num (q + stepQ16) * (s.den q * stepDen)) * unitDen :=
                Nat.mul_le_mul_right unitDen (hProp q)
          _ = (s.num (q + stepQ16) * (unitDen * stepDen)) * s.den q := by ac_rfl
      exact Nat.le_of_mul_le_mul_right hSc hDenPos

private theorem osd_dp_step_encloses (s : Q16RatScale) (hScale : ValidQ16RatLogAddScale s)
    (cap unitDen stepDen a : Nat) (_hCap : 1 ≤ cap) (stepQ16 : Int)
    (mass : Nat → Nat) (dp : Nat → Option Int)
    (hInv : ∀ w : Nat, q16RatMassEnclosed s unitDen (mass w) none (dp w))
    (hStep : q16RatStepEncloses s stepDen a stepQ16) :
    ∀ w : Nat,
      q16RatMassEnclosed s (unitDen * stepDen)
        (osdMassDpStep cap stepDen a mass w) none
        (osdLogDpStepHiWith kLogAddCeilQ16 cap stepQ16 dp w) := by
  intro w
  unfold osdMassDpStep osdLogDpStepHiWith
  by_cases hw0 : w == 0
  · simp only [hw0, ↓reduceIte]
    exact osd_stay_encloses s unitDen stepDen (mass 0) hStep.1 (dp 0) (hInv 0)
  · simp only [hw0, Bool.false_eq_true, ↓reduceIte]
    by_cases hwLt : w < cap
    · simp only [hwLt, ↓reduceIte]
      have hStay := osd_stay_encloses s unitDen stepDen (mass w) hStep.1 (dp w) (hInv w)
      have hFlip := osd_flip_encloses s unitDen stepDen a (mass (w - 1)) stepQ16 (dp (w - 1)) (hInv (w - 1)) hStep
      exact osd_logaddHi_encloses s hScale (unitDen * stepDen) _ _ _ _ hStay hFlip
    · simp only [hwLt, ↓reduceIte]
      by_cases hwEq : w == cap
      · simp only [hwEq, ↓reduceIte]
        have hStayC := osd_stay_encloses s unitDen stepDen (mass cap) hStep.1 (dp cap) (hInv cap)
        have hFlipC := osd_flip_encloses s unitDen stepDen a (mass cap) stepQ16 (dp cap) (hInv cap) hStep
        have hEnter := osd_flip_encloses s unitDen stepDen a (mass (cap - 1)) stepQ16 (dp (cap - 1)) (hInv (cap - 1)) hStep
        have h12 := osd_logaddHi_encloses s hScale (unitDen * stepDen) _ _ _ _ hStayC hFlipC
        exact osd_logaddHi_encloses s hScale (unitDen * stepDen) _ _ _ _ h12 hEnter
      · simp only [hwEq, Bool.false_eq_true, ↓reduceIte]
        exact ⟨Nat.mul_pos (hInv 0).1 hStep.1, trivial, rfl⟩

private theorem osd_dp_run_encloses (s : Q16RatScale) (hScale : ValidQ16RatLogAddScale s)
    (cap stepDen : Nat) (hCap : 1 ≤ cap) (hStepPos : 0 < stepDen) :
    ∀ (pivots : List (Nat × Int)) (unitDen : Nat) (mass : Nat → Nat) (dp : Nat → Option Int),
      (∀ w : Nat, q16RatMassEnclosed s unitDen (mass w) none (dp w)) →
      (∀ p ∈ pivots, q16RatStepEncloses s stepDen p.1 p.2) →
      ∀ w : Nat,
        q16RatMassEnclosed s (unitDen * stepDen ^ pivots.length)
          (osdMassDpRun cap stepDen (pivots.map Prod.fst) mass w) none
          (osdLogDpRunHiWith kLogAddCeilQ16 cap (pivots.map Prod.snd) dp w)
  | [], unitDen, mass, dp, hInv, _, w => by
      simp only [List.length_nil, Nat.pow_zero, Nat.mul_one, List.map_nil, osdMassDpRun, osdLogDpRunHiWith]
      exact hInv w
  | (a, stepQ16) :: rest, unitDen, mass, dp, hInv, hAll, w => by
      simp only [List.map_cons, osdMassDpRun, osdLogDpRunHiWith, List.length_cons]
      have hHead : q16RatStepEncloses s stepDen a stepQ16 := hAll (a, stepQ16) List.mem_cons_self
      have hNext := osd_dp_step_encloses s hScale cap unitDen stepDen a hCap stepQ16 mass dp hInv hHead
      have hRec := osd_dp_run_encloses s hScale cap stepDen hCap hStepPos rest (unitDen * stepDen)
        (osdMassDpStep cap stepDen a mass) (osdLogDpStepHiWith kLogAddCeilQ16 cap stepQ16 dp)
        hNext (fun p hp => hAll p (List.mem_cons_of_mem _ hp)) w
      have hPow : (unitDen * stepDen) * stepDen ^ rest.length = unitDen * stepDen ^ (rest.length + 1) := by
        rw [Nat.pow_succ]; ac_rfl
      rw [← hPow]
      exact hRec

private theorem osd_mass_sum_step (cap : Nat) (hCap : 1 ≤ cap) (stepDen a : Nat) (mass : Nat → Nat) :
    ((List.range (cap + 1)).foldl (fun acc w => acc + osdMassDpStep cap stepDen a mass w) 0) =
      ((List.range (cap + 1)).foldl (fun acc w => acc + mass w) 0) * (stepDen + a) := by
  have hSplit : ∀ n : Nat, n ≤ cap →
      (List.range n).foldl (fun acc w => acc + osdMassDpStep cap stepDen a mass w) 0 =
        (if n == 0 then 0
         else
           ((List.range n).foldl (fun acc w => acc + mass w) 0) * stepDen +
           ((List.range (n - 1)).foldl (fun acc w => acc + mass w) 0) * a) := by
    intro n
    induction n with
    | zero => intro _; rfl
    | succ m ih =>
        intro hmLe
        have hRm1 : List.range (m + 1) = List.range m ++ [m] := List.range_succ
        rw [hRm1, List.foldl_append, List.foldl_cons, List.foldl_nil]
        cases m with
        | zero =>
            simp only [List.range_zero, List.foldl_nil, Nat.zero_add, osdMassDpStep]
            simp
        | succ m' =>
            have hmLt : m' + 1 < cap := hmLe
            have hPrev := ih (Nat.le_of_lt hmLt)
            have hNe0 : ((m' + 1 == 0) = false) := rfl
            rw [hNe0] at hPrev
            simp only [Bool.false_eq_true, ↓reduceIte] at hPrev
            rw [hPrev]
            have hStepVal : osdMassDpStep cap stepDen a mass (m' + 1) =
                mass (m' + 1) * stepDen + mass m' * a := by
              unfold osdMassDpStep
              simp [hmLt]
            rw [hStepVal]
            have hNe02 : ((m' + 1 + 1 == 0) = false) := rfl
            rw [hNe02]
            simp only [Bool.false_eq_true, ↓reduceIte, Nat.add_sub_cancel,
              List.foldl_append, List.foldl_cons, List.foldl_nil]
            have hRm0 : List.range (m' + 1) = List.range m' ++ [m'] := List.range_succ
            rw [hRm0, List.foldl_append, List.foldl_cons, List.foldl_nil]
            simp only [Nat.add_mul]
            omega
  have hRC1 : List.range (cap + 1) = List.range cap ++ [cap] := List.range_succ
  rw [hRC1, List.foldl_append, List.foldl_cons, List.foldl_nil]
  rw [hSplit cap (Nat.le_refl cap)]
  have hCapNe0 : (cap == 0) = false := by cases cap with | zero => nomatch hCap | succ _ => rfl
  rw [hCapNe0]
  simp only [Bool.false_eq_true, ↓reduceIte]
  have hCapVal : osdMassDpStep cap stepDen a mass cap =
      (mass cap * stepDen + mass cap * a) + mass (cap - 1) * a := by
    unfold osdMassDpStep
    simp [hCapNe0]
  rw [hCapVal]
  have hSubSucc : (cap - 1) + 1 = cap := by omega
  have hRangeCap : List.range cap = List.range (cap - 1) ++ [cap - 1] := by
    have hR : List.range ((cap - 1) + 1) = List.range (cap - 1) ++ [cap - 1] := List.range_succ
    simpa only [hSubSucc] using hR
  have hFoldSplit : (List.range cap).foldl (fun acc w => acc + mass w) 0 =
      (List.range (cap - 1)).foldl (fun acc w => acc + mass w) 0 + mass (cap - 1) := by
    have hTmp := congrArg (fun xs => xs.foldl (fun acc w => acc + mass w) 0) hRangeCap
    simpa only [List.foldl_append, List.foldl_cons, List.foldl_nil] using hTmp
  simp only [List.foldl_append, List.foldl_cons, List.foldl_nil]
  rw [hFoldSplit]
  simp only [Nat.add_mul, Nat.mul_add]
  omega

private theorem osd_logaddHi_isSome_left (x : Int) (b : Option Int) :
    (logaddHiWith kLogAddCeilQ16 (some x) b).isSome = true := by
  cases b <;> rfl

private theorem osd_logaddHi_isSome_right (a : Option Int) (y : Int) :
    (logaddHiWith kLogAddCeilQ16 a (some y)).isSome = true := by
  cases a <;> rfl

/-! ### Theorem 65 (`osd_byte_dp_tail_conservative`) -/

/-- Theorem 65 (`osd_byte_dp_tail_conservative`):
    RS physical wire-byte grouping (`byte_idx = col >> 3`, pure-pivot wire bytes `= +∞`) dominates
    bit-distance parameters, excludes impossible unvisited shells `(d_byte - h_byte) - w > n_avail`,
    and feeds a subtraction-free `(cap + 1)`-state (`cap = max(d_rem, q + 1)`, i.e.
    `max(d_rem, q + 1) + 1` states `0..cap`, whereas the stock bit-level tail DP uses `q + 2` states)
    `Q16RatScale` `logaddHiWith` dynamic program (`osdLogDpRunHiWith`, `osdByteTailFoldHiWith`) whose
    `min(upper_q16, stock_hi_q16)` clamp conservatively encloses omitted likelihood mass. -/
theorem osd_byte_dp_tail_conservative :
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
            q16RatLe s (osdClampToStockFallbackHi candHi stockHi) stockHi)) := by
  refine ⟨?_, ?_, ?_⟩
  · -- Part 1: Constructive 65-pivot zero-LLR erasure non-vacuity witness on `canonicalQ16RatScale`
    have hScale : ValidQ16RatLogAddScale canonicalQ16RatScale := validQ16RatLogAddScale_canonical
    have hZeroEq : canonicalQ16RatScale.num 0 = canonicalQ16RatScale.den 0 := by
      unfold canonicalQ16RatScale canonicalQ16RatNum canonicalQ16RatDen
      dsimp only
      have h0 : (0 : Int) / 65536 = 0 := rfl
      have hr0 : ((0 : Int) % 65536).toNat = 0 := rfl
      rw [h0, hr0]
      simp only [Int.le_refl, ↓reduceIte, Int.toNat_zero, Nat.pow_zero, Nat.mul_one]
      have hAux : ∀ n b, q16DyadicMantissaAux n b 0 = (1 <<< 60) ^ n := by
        intro n
        induction n with
        | zero => intro _; rfl
        | succ m ih =>
            intro b
            unfold q16DyadicMantissaAux q16DyadicFactor
            have hMod : (0 % 2 == 1) = false := rfl
            have hDiv : 0 / 2 = 0 := rfl
            rw [hMod, hDiv]
            simp only [Bool.false_eq_true, ↓reduceIte, ih (b + 1), Nat.pow_succ]
            ac_rfl
      unfold q16DyadicMantissa kQ16BaseDen
      exact hAux 16 0
    have hStep0 : q16RatStepEncloses canonicalQ16RatScale 1 1 0 := by
      refine ⟨Nat.zero_lt_one, ?_⟩
      intro q
      simp only [Int.add_zero, Nat.mul_one]
      exact Nat.le_refl _
    have hSumPow : ∀ (m : Nat) (mass : Nat → Nat),
        (List.range 3).foldl
          (fun acc w => acc + osdMassDpRun 2 1 (List.replicate m 1) mass w) 0 =
        ((List.range 3).foldl (fun acc w => acc + mass w) 0) * 2 ^ m := by
      intro m
      induction m with
      | zero => intro mass; simp [osdMassDpRun]
      | succ m' ih =>
          intro mass
          simp only [List.replicate_succ, osdMassDpRun]
          rw [ih (osdMassDpStep 2 1 1 mass), osd_mass_sum_step 2 (by decide) 1 1 mass]
          have h11 : 1 + 1 = 2 := rfl
          rw [h11, Nat.pow_succ]
          ac_rfl
    have hInitSum : (List.range 3).foldl (fun acc w => acc + osdMassDpInit w) 0 = 1 := by decide
    have hGt64 :
        2 ^ 64 < (List.range 3).foldl
          (fun acc w => acc + osdMassDpRun 2 1 (List.replicate 65 1) osdMassDpInit w) 0 := by
      rw [hSumPow 65 osdMassDpInit, hInitSum, Nat.one_mul]
      decide
    have hSomeRun : ∀ (m : Nat) (dp : Nat → Option Int),
        (dp 2).isSome = true →
        (osdLogDpRunHiWith kLogAddCeilQ16 2 (List.replicate m 0) dp 2).isSome = true := by
      intro m
      induction m with
      | zero => intro dp h; exact h
      | succ m' ih =>
          intro dp h
          simp only [List.replicate_succ, osdLogDpRunHiWith]
          apply ih
          unfold osdLogDpStepHiWith
          simp only [show (2 == 0) = false from rfl, Bool.false_eq_true, ↓reduceIte,
            show ¬(2 < 2) by omega, show (2 == 2) = true from rfl]
          cases h2 : dp 2 with
          | none => rw [h2] at h; cases h
          | some value_2 =>
              have hInner : (logaddHiWith kLogAddCeilQ16 (some value_2) (Option.map (· + 0) (some value_2))).isSome = true :=
                osd_logaddHi_isSome_left value_2 _
              cases hInEq : logaddHiWith kLogAddCeilQ16 (some value_2) (Option.map (· + 0) (some value_2)) with
              | none => rw [hInEq] at hInner; cases hInner
              | some vIn => exact osd_logaddHi_isSome_left vIn _
    have hStep2Some : (osdLogDpRunHiWith kLogAddCeilQ16 2 (List.replicate 2 0) osdLogDpInit 2).isSome = true := by decide
    have h65Split : List.replicate 65 (0 : Int) = List.replicate 2 0 ++ List.replicate 63 0 := rfl
    have hRunAppend : ∀ (xs ys : List Int) (dp : Nat → Option Int),
        osdLogDpRunHiWith kLogAddCeilQ16 2 (xs ++ ys) dp = osdLogDpRunHiWith kLogAddCeilQ16 2 ys (osdLogDpRunHiWith kLogAddCeilQ16 2 xs dp) := by
      intro xs
      induction xs with
      | nil => intro _ _; rfl
      | cons x xr ih => intro ys dp; exact ih ys (osdLogDpStepHiWith kLogAddCeilQ16 2 x dp)
    have h65Some : (osdLogDpRunHiWith kLogAddCeilQ16 2 (List.replicate 65 0) osdLogDpInit 2).isSome = true := by
      rw [h65Split, hRunAppend]
      exact hSomeRun 63 _ hStep2Some
    cases hQ2 : osdLogDpRunHiWith kLogAddCeilQ16 2 (List.replicate 65 0) osdLogDpInit 2 with
    | none => rw [hQ2] at h65Some; cases h65Some
    | some q2 =>
        let piv65 : List (Nat × Int) := List.replicate 65 (1, 0)
        have hMapFst : piv65.map Prod.fst = List.replicate 65 1 := by decide
        have hMapSnd : piv65.map Prod.snd = List.replicate 65 0 := by decide
        have hInitEnc : ∀ w : Nat, q16RatMassEnclosed canonicalQ16RatScale 1 (osdMassDpInit w) none (osdLogDpInit w) := by
          intro w
          unfold osdMassDpInit osdLogDpInit
          by_cases hw : w == 0
          · simp only [hw, ↓reduceIte]
            exact ⟨Nat.zero_lt_one, trivial, by dsimp only; rw [hZeroEq]; omega⟩
          · simp only [hw, Bool.false_eq_true, ↓reduceIte]
            exact ⟨Nat.zero_lt_one, trivial, rfl⟩
        have hAll65 : ∀ p ∈ piv65, q16RatStepEncloses canonicalQ16RatScale 1 p.1 p.2 := by
          intro p hp
          have hEqP : p = (1, 0) := List.eq_of_mem_replicate hp
          rw [hEqP]
          exact hStep0
        have hEnc65 := osd_dp_run_encloses canonicalQ16RatScale hScale 2 1 (by decide) Nat.zero_lt_one
          piv65 1 osdMassDpInit osdLogDpInit hInitEnc hAll65 2
        rw [hMapFst, hMapSnd, hQ2] at hEnc65
        have hDen1 : 1 * 1 ^ piv65.length = 1 := by simp
        rw [hDen1] at hEnc65
        exact ⟨canonicalQ16RatScale, q2, hScale, hZeroEq, hGt64, rfl, hEnc65⟩
  · -- Part 2: RS Physical Wire-Byte Grouping, Pure-Pivot +∞, Dominance, & Cheap Byte Bound
    intro k nBytes G' llrs piv cStar _hPivInj hSys
    have hByteDomBit :
        (osdCleanByteMinima llrs piv cStar).length ≤
          (osdCleanNonPivBitMinima llrs piv cStar).length ∧
        (∀ req : Nat,
          req ≤ (osdCleanByteMinima llrs piv cStar).length →
          osdPrefixSumNat (osdCleanNonPivBitMinima llrs piv cStar) req ≤
            osdPrefixSumNat (osdCleanByteMinima llrs piv cStar) req) := by
      let fByte (b : Fin nBytes) : Option Nat :=
        if osdByteDirty llrs cStar b then none else osdByteMinNonPiv llrs piv b
      let fBit (col : Fin (8 * nBytes)) : Option Nat :=
        if (cStar col != llrHardBit (llrs col)) || osdIsPivotCol piv col then none
        else some (llrs col).natAbs
      let cleanBytes := (List.finRange nBytes).filter (fun b => (fByte b).isSome)
      let cleanCols := (List.finRange (8 * nBytes)).filter (fun col => (fBit col).isSome)
      let keyByte (b : Fin nBytes) : Nat := (fByte b).getD 0
      let keyCol (col : Fin (8 * nBytes)) : Nat := (fBit col).getD 0
      let witnessCol (b : Fin nBytes) : Fin (8 * nBytes) :=
        match (List.finRange 8).find? (fun r =>
          !osdIsPivotCol piv (osdByteBitIdx b r) &&
          ((llrs (osdByteBitIdx b r)).natAbs == keyByte b)) with
        | some r => osdByteBitIdx b r
        | none => osdByteBitIdx b ⟨0, by decide⟩
      have hWit : ∀ b ∈ cleanBytes,
          witnessCol b ∈ cleanCols ∧
          osdColByteIdx (witnessCol b) = b ∧
          keyCol (witnessCol b) ≤ keyByte b := by
        intro b hb
        have hIsSome : (fByte b).isSome = true := (List.mem_filter.mp hb).2
        dsimp only [fByte] at hIsSome
        cases hDirty : osdByteDirty llrs cStar b with
        | true => rw [hDirty] at hIsSome; cases hIsSome
        | false =>
            rw [hDirty] at hIsSome
            simp only [Bool.false_eq_true, ↓reduceIte] at hIsSome
            cases hMin : osdByteMinNonPiv llrs piv b with
            | none => rw [hMin] at hIsSome; cases hIsSome
            | some m =>
                have hKeyB : keyByte b = m := by dsimp only [keyByte, fByte]; simp [hDirty, hMin]
                rcases ((osdByteMinNonPiv_spec llrs piv b).2 m hMin).1 with ⟨r0, hr0Piv, hr0Mag⟩
                have hAny : (List.finRange 8).any (fun r =>
                    !osdIsPivotCol piv (osdByteBitIdx b r) &&
                    ((llrs (osdByteBitIdx b r)).natAbs == keyByte b)) = true := by
                  apply List.any_eq_true.mpr
                  refine ⟨r0, List.mem_finRange r0, ?_⟩
                  simp [hr0Piv, hKeyB, hr0Mag]
                rcases osd_list_find_some _ hAny with ⟨rW, hrWFind, _, hrWProp⟩
                have hWitEq : witnessCol b = osdByteBitIdx b rW := by
                  dsimp only [witnessCol]; rw [hrWFind]
                rcases Bool.and_eq_true_iff.mp hrWProp with ⟨hNotPivW, hMagEqB⟩
                have hPivFalse : osdIsPivotCol piv (osdByteBitIdx b rW) = false := by
                  cases hP : osdIsPivotCol piv (osdByteBitIdx b rW) with
                  | false => rfl
                  | true => rw [hP] at hNotPivW; cases hNotPivW
                have hMagEq : (llrs (osdByteBitIdx b rW)).natAbs = keyByte b := beq_iff_eq.mp hMagEqB
                have hCleanBit : (cStar (osdByteBitIdx b rW) != llrHardBit (llrs (osdByteBitIdx b rW))) = false := by
                  unfold osdByteDirty osdByteDiffers at hDirty
                  cases hBitD : (cStar (osdByteBitIdx b rW) != llrHardBit (llrs (osdByteBitIdx b rW))) with
                  | false => rfl
                  | true =>
                      have hAnyD : (List.finRange 8).any
                          (fun r => cStar (osdByteBitIdx b r) != llrHardBit (llrs (osdByteBitIdx b r))) = true :=
                        List.any_eq_true.mpr ⟨rW, List.mem_finRange rW, hBitD⟩
                      rw [hDirty] at hAnyD; cases hAnyD
                have hInCols : osdByteBitIdx b rW ∈ cleanCols := by
                  apply List.mem_filter.mpr
                  refine ⟨List.mem_finRange _, ?_⟩
                  dsimp only [fBit]
                  simp [hCleanBit, hPivFalse]
                have hKeyC : keyCol (osdByteBitIdx b rW) = (llrs (osdByteBitIdx b rW)).natAbs := by
                  dsimp only [keyCol, fBit]
                  simp [hCleanBit, hPivFalse]
                rw [hWitEq]
                exact ⟨hInCols, (osdColByteIdx_byteBit b rW).1, by rw [hKeyC, hMagEq]; exact Nat.le_refl _⟩
      have hDom := osd_sorted_dominates_of_inj cleanBytes cleanCols keyByte keyCol witnessCol
        (List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes))
        (List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup (8 * nBytes)))
        (fun b hb => (hWit b hb).1)
        (fun b1 h1 b2 h2 hEq => by
          have := congrArg osdColByteIdx hEq
          rw [(hWit b1 h1).2.1, (hWit b2 h2).2.1] at this
          exact this)
        (fun b hb => (hWit b hb).2.2)
      have hEqByte : osdCleanByteMinima llrs piv cStar = osdSortNat (cleanBytes.map keyByte) := by
        unfold osdCleanByteMinima
        rw [osd_filterMap_eq_filter_map fByte 0]
      have hEqBit : osdCleanNonPivBitMinima llrs piv cStar = osdSortNat (cleanCols.map keyCol) := by
        unfold osdCleanNonPivBitMinima
        rw [osd_filterMap_eq_filter_map fBit 0]
      rw [hEqByte, hEqBit]
      exact hDom
    refine ⟨osdColByteIdx_byteBit, osdByteBitIdx_colSplit,
      fun b => (osdByteMinNonPiv_spec llrs piv b).1, ?_, hByteDomBit.1, hByteDomBit.2, ?_⟩
    · -- `osdDirtyByteCount llrs cStar ≤ osdDirtyBitCount llrs cStar`
      unfold osdDirtyByteCount osdDirtyBitCount
      let dirtyBytes := (List.finRange nBytes).filter (fun b => osdByteDirty llrs cStar b)
      let dirtyBits := (List.finRange (8 * nBytes)).filter (fun col => cStar col != llrHardBit (llrs col))
      let pickDirtyCol (b : Fin nBytes) : Fin (8 * nBytes) :=
        match (List.finRange 8).find? (fun r => cStar (osdByteBitIdx b r) != llrHardBit (llrs (osdByteBitIdx b r))) with
        | some r => osdByteBitIdx b r
        | none => osdByteBitIdx b ⟨0, by decide⟩
      have hPickSpec : ∀ b ∈ dirtyBytes,
          pickDirtyCol b ∈ dirtyBits ∧ osdColByteIdx (pickDirtyCol b) = b := by
        intro b hb
        have hDirty : osdByteDirty llrs cStar b = true := (List.mem_filter.mp hb).2
        unfold osdByteDirty osdByteDiffers at hDirty
        rcases osd_list_find_some _ hDirty with ⟨r, hrFind, _, hrDiff⟩
        have hPickEq : pickDirtyCol b = osdByteBitIdx b r := by
          dsimp only [pickDirtyCol]; rw [hrFind]
        rw [hPickEq]
        exact ⟨List.mem_filter.mpr ⟨List.mem_finRange _, hrDiff⟩, (osdColByteIdx_byteBit b r).1⟩
      have hDbNd : dirtyBytes.Nodup := List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes)
      have hDbitNd : dirtyBits.Nodup := List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup (8 * nBytes))
      have hMapNd : (dirtyBytes.map pickDirtyCol).Nodup :=
        osd_nodup_map_of_inj pickDirtyCol hDbNd (fun b1 h1 b2 h2 hEq => by
          have := congrArg osdColByteIdx hEq
          rw [(hPickSpec b1 h1).2, (hPickSpec b2 h2).2] at this
          exact this)
      have hLenEq : (dirtyBytes.map pickDirtyCol).length = dirtyBytes.length := List.length_map _
      rw [← hLenEq]
      exact osd_nodup_length_le_of_subset hMapNd hDbitNd (by
        intro col hCol
        rcases List.mem_map.mp hCol with ⟨b, hb, rfl⟩
        exact (hPickSpec b hb).1)
    · -- Cheap Byte Bound `U` & Pure-Pivot Impossibility
      intro u dByte
      dsimp only
      intro hDist
      let c := binVecMatMul u G'
      let w := osdPivotDiffCount llrs piv u
      let hByte := osdDirtyByteCount llrs cStar
      let req := (dByte - hByte) - w
      let avail := osdCleanByteMinima llrs piv cStar
      have hcPiv : ∀ m : Fin k, c (piv m) = u m := by
        intro m
        dsimp only [c, binVecMatMul]
        have hCol : (fun i : Fin k => G' i (piv m)) = (fun i : Fin k => i == m) :=
          funext (fun i => hSys i m)
        rw [hCol]
        unfold binDot
        have hFoldDelta : ∀ (xs : List (Fin k)) (init : Bool),
            xs.Nodup →
            xs.foldl (fun acc i => xor acc (u i && (i == m))) init =
              if m ∈ xs then xor init (u m) else init := by
          intro xs
          induction xs with
          | nil => intro init _; simp
          | cons x xr ih =>
              intro init hNd
              rw [List.nodup_cons] at hNd
              simp only [List.foldl_cons, List.mem_cons]
              by_cases hxm : x = m
              · subst hxm
                simp only [beq_self_eq_true, Bool.and_true, true_or, ↓reduceIte]
                rw [ih (xor init (u x)) hNd.2]
                simp [hNd.1]
              · have hBeqF : (x == m) = false := beq_eq_false_iff_ne.mpr hxm
                have hNeSymm : m ≠ x := fun h => hxm h.symm
                simp only [hBeqF, Bool.and_false, Bool.bne_false, hNeSymm, false_or]
                exact ih init hNd.2
        rw [hFoldDelta (List.finRange k) false (osd_finRange_nodup k)]
        simp [List.mem_finRange m]
      let diffBytes := (List.finRange nBytes).filter (fun b => osdByteDiffers c cStar b)
      have hDiffLen : dByte ≤ diffBytes.length := hDist
      let dirtyInDiff := diffBytes.filter (fun b => osdByteDirty llrs cStar b)
      let cleanDiff := diffBytes.filter (fun b => !osdByteDirty llrs cStar b)
      have hPart1 : dirtyInDiff.length + cleanDiff.length = diffBytes.length :=
        osd_filter_partition_length (fun b => osdByteDirty llrs cStar b) diffBytes
      have hDirtySub : dirtyInDiff.length ≤ hByte := by
        apply osd_nodup_length_le_of_subset
          (List.Pairwise.sublist List.filter_sublist
            (List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes)))
          (List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes))
        intro b hb
        exact List.mem_filter.mpr ⟨List.mem_finRange b, (List.mem_filter.mp hb).2⟩
      let hasFlippedPiv (b : Fin nBytes) : Bool :=
        (List.finRange k).any (fun m =>
          (osdColByteIdx (piv m) == b) && (u m != llrHardBit (llrs (piv m))))
      let pivDiffBytes := cleanDiff.filter hasFlippedPiv
      let npFlipBytes := cleanDiff.filter (fun b => !hasFlippedPiv b)
      have hPart2 : pivDiffBytes.length + npFlipBytes.length = cleanDiff.length :=
        osd_filter_partition_length hasFlippedPiv cleanDiff
      have hPivBytesLeW : pivDiffBytes.length ≤ w := by
        let flippedPivs := (List.finRange k).filter (fun m => u m != llrHardBit (llrs (piv m)))
        let pickPiv (b : Fin nBytes) : Option (Fin k) :=
          (List.finRange k).find? (fun m =>
            (osdColByteIdx (piv m) == b) && (u m != llrHardBit (llrs (piv m))))
        have hPdbNd : pivDiffBytes.Nodup :=
          List.Pairwise.sublist List.filter_sublist
            (List.Pairwise.sublist List.filter_sublist
              (List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes)))
        cases hPdb : pivDiffBytes with
        | nil => exact Nat.zero_le _
        | cons bHead bTail =>
            have hHeadHas : hasFlippedPiv bHead = true := by
              have hIn : bHead ∈ pivDiffBytes := by rw [hPdb]; exact List.mem_cons_self
              exact (List.mem_filter.mp hIn).2
            rcases osd_list_find_some _ hHeadHas with ⟨mDflt, _, _, _⟩
            let mapPiv (b : Fin nBytes) : Fin k := (pickPiv b).getD mDflt
            have hMapSpec : ∀ b ∈ pivDiffBytes,
                mapPiv b ∈ flippedPivs ∧ osdColByteIdx (piv (mapPiv b)) = b := by
              intro b hb
              have hHas : hasFlippedPiv b = true := (List.mem_filter.mp hb).2
              rcases osd_list_find_some _ hHas with ⟨mW, hmFind, _, hmProp⟩
              have hEqM : mapPiv b = mW := by dsimp only [mapPiv, pickPiv]; rw [hmFind]; rfl
              rcases Bool.and_eq_true_iff.mp hmProp with ⟨hByteEq, hFlipEq⟩
              rw [hEqM]
              exact ⟨List.mem_filter.mpr ⟨List.mem_finRange _, hFlipEq⟩, beq_iff_eq.mp hByteEq⟩
            have hPdbNd' : (bHead :: bTail).Nodup := hPdb ▸ hPdbNd
            have hFpNd : flippedPivs.Nodup :=
              List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup k)
            have hMapNd : ((bHead :: bTail).map mapPiv).Nodup :=
              osd_nodup_map_of_inj mapPiv hPdbNd' (fun b1 h1 b2 h2 hEq => by
                have h1' : b1 ∈ pivDiffBytes := by rw [hPdb]; exact h1
                have h2' : b2 ∈ pivDiffBytes := by rw [hPdb]; exact h2
                have := congrArg (fun m => osdColByteIdx (piv m)) hEq
                rw [(hMapSpec b1 h1').2, (hMapSpec b2 h2').2] at this
                exact this)
            have hLenMap : ((bHead :: bTail).map mapPiv).length = (bHead :: bTail).length :=
              List.length_map _
            rw [← hLenMap]
            exact osd_nodup_length_le_of_subset hMapNd hFpNd (by
              intro m hm
              rcases List.mem_map.mp hm with ⟨b, hb, rfl⟩
              exact (hMapSpec b (by rw [hPdb]; exact hb)).1)
      have hReqLeNp : req ≤ npFlipBytes.length := by omega
      let fByte (b : Fin nBytes) : Option Nat :=
        if osdByteDirty llrs cStar b then none else osdByteMinNonPiv llrs piv b
      let cleanAvailBytes := (List.finRange nBytes).filter (fun b => (fByte b).isSome)
      let keyByte (b : Fin nBytes) : Nat := (fByte b).getD 0
      let pickNpR (b : Fin nBytes) : Fin 8 :=
        match (List.finRange 8).find? (fun r =>
          (c (osdByteBitIdx b r) != llrHardBit (llrs (osdByteBitIdx b r))) &&
          !osdIsPivotCol piv (osdByteBitIdx b r)) with
        | some r => r
        | none => ⟨0, by decide⟩
      have hNpSpec : ∀ b ∈ npFlipBytes,
          b ∈ cleanAvailBytes ∧
          let col := osdByteBitIdx b (pickNpR b)
          osdIsPivotCol piv col = false ∧
          (c col != llrHardBit (llrs col)) = true ∧
          keyByte b ≤ (llrs col).natAbs := by
        intro b hb
        rcases List.mem_filter.mp hb with ⟨hbCleanDiff, hbNoPivB⟩
        rcases List.mem_filter.mp hbCleanDiff with ⟨hbDiff, hbCleanB⟩
        have hDiff : osdByteDiffers c cStar b = true := (List.mem_filter.mp hbDiff).2
        have hDirtyF : osdByteDirty llrs cStar b = false := by
          cases hD : osdByteDirty llrs cStar b with
          | false => rfl
          | true => rw [hD] at hbCleanB; cases hbCleanB
        have hNoPiv : hasFlippedPiv b = false := by
          cases hF : hasFlippedPiv b with
          | false => rfl
          | true => rw [hF] at hbNoPivB; cases hbNoPivB
        unfold osdByteDiffers at hDiff
        rcases osd_list_find_some _ hDiff with ⟨r0, _, _, hr0Diff⟩
        have hStarHard : cStar (osdByteBitIdx b r0) = llrHardBit (llrs (osdByteBitIdx b r0)) := by
          unfold osdByteDirty osdByteDiffers at hDirtyF
          cases hCmp : (cStar (osdByteBitIdx b r0) != llrHardBit (llrs (osdByteBitIdx b r0))) with
          | false =>
              cases b1 : cStar (osdByteBitIdx b r0) <;>
                cases b2 : llrHardBit (llrs (osdByteBitIdx b r0)) <;>
                rw [b1, b2] at hCmp <;> first | rfl | cases hCmp
          | true =>
              have hAnyD : (List.finRange 8).any
                  (fun r => cStar (osdByteBitIdx b r) != llrHardBit (llrs (osdByteBitIdx b r))) = true :=
                List.any_eq_true.mpr ⟨r0, List.mem_finRange r0, hCmp⟩
              rw [hDirtyF] at hAnyD; cases hAnyD
        rw [hStarHard] at hr0Diff
        have hr0NotPiv : osdIsPivotCol piv (osdByteBitIdx b r0) = false := by
          cases hP0 : osdIsPivotCol piv (osdByteBitIdx b r0) with
          | false => rfl
          | true =>
              unfold osdIsPivotCol at hP0
              rcases List.any_eq_true.mp hP0 with ⟨m0, _, hm0EqB⟩
              have hm0Eq : piv m0 = osdByteBitIdx b r0 := beq_iff_eq.mp hm0EqB
              have hByteM0 : osdColByteIdx (piv m0) = b := by
                rw [hm0Eq]; exact (osdColByteIdx_byteBit b r0).1
              have hFlipM0 : (u m0 != llrHardBit (llrs (piv m0))) = true := by
                rw [← hcPiv m0, hm0Eq]; exact hr0Diff
              have hHasT : hasFlippedPiv b = true :=
                List.any_eq_true.mpr ⟨m0, List.mem_finRange m0, by simp [hByteM0, hFlipM0]⟩
              rw [hNoPiv] at hHasT; cases hHasT
        have hAnyNp : (List.finRange 8).any (fun r =>
            (c (osdByteBitIdx b r) != llrHardBit (llrs (osdByteBitIdx b r))) &&
            !osdIsPivotCol piv (osdByteBitIdx b r)) = true :=
          List.any_eq_true.mpr ⟨r0, List.mem_finRange r0, by simp [hr0Diff, hr0NotPiv]⟩
        rcases osd_list_find_some _ hAnyNp with ⟨rW, hrWFind, _, hrWProp⟩
        have hPickEq : pickNpR b = rW := by dsimp only [pickNpR]; rw [hrWFind]
        rcases Bool.and_eq_true_iff.mp hrWProp with ⟨hrWDiff, hrWNotPivB⟩
        have hrWNotPiv : osdIsPivotCol piv (osdByteBitIdx b rW) = false := by
          cases hPW : osdIsPivotCol piv (osdByteBitIdx b rW) with
          | false => rfl
          | true => rw [hPW] at hrWNotPivB; cases hrWNotPivB
        cases hMin : osdByteMinNonPiv llrs piv b with
        | none =>
            have hAllPiv := ((osdByteMinNonPiv_spec llrs piv b).1).mp hMin rW
            rw [hAllPiv] at hrWNotPiv; cases hrWNotPiv
        | some mVal =>
            have hInAvail : b ∈ cleanAvailBytes := by
              apply List.mem_filter.mpr
              refine ⟨List.mem_finRange b, ?_⟩
              dsimp only [fByte]; simp [hDirtyF, hMin]
            have hKeyEq : keyByte b = mVal := by
              dsimp only [keyByte, fByte]; simp [hDirtyF, hMin]
            have hMinLe : mVal ≤ (llrs (osdByteBitIdx b rW)).natAbs :=
              ((osdByteMinNonPiv_spec llrs piv b).2 mVal hMin).2 rW hrWNotPiv
            refine ⟨hInAvail, ?_⟩
            dsimp only
            rw [hPickEq, hKeyEq]
            exact ⟨hrWNotPiv, hrWDiff, hMinLe⟩
      have hNpNd : npFlipBytes.Nodup :=
        List.Pairwise.sublist List.filter_sublist
          (List.Pairwise.sublist List.filter_sublist
            (List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes)))
      have hAvailNd : cleanAvailBytes.Nodup :=
        List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup nBytes)
      have hDomAvail := osd_sorted_dominates_of_inj npFlipBytes cleanAvailBytes keyByte keyByte id
        hNpNd hAvailNd (fun b hb => (hNpSpec b hb).1) (fun _ _ _ _ h => h) (fun _ _ => Nat.le_refl _)
      have hAvailEq : avail = osdSortNat (cleanAvailBytes.map keyByte) := by
        dsimp only [avail]
        unfold osdCleanByteMinima
        rw [osd_filterMap_eq_filter_map fByte 0]
      have hSortNpLen : (osdSortNat (npFlipBytes.map keyByte)).length = npFlipBytes.length := by
        rw [osdSortNat_length, List.length_map]
      have hReqLeAvail : req ≤ avail.length := by
        rw [hAvailEq]
        exact Nat.le_trans (by rw [hSortNpLen]; exact hReqLeNp) hDomAvail.1
      have hPrefLeNpSum : osdPrefixSumNat avail req ≤
          npFlipBytes.foldl (fun acc b => acc + keyByte b) 0 := by
        have h1 : osdPrefixSumNat avail req ≤ osdPrefixSumNat (osdSortNat (npFlipBytes.map keyByte)) req := by
          rw [hAvailEq]
          exact hDomAvail.2 req (by rw [hSortNpLen]; exact hReqLeNp)
        have h2 : osdPrefixSumNat (osdSortNat (npFlipBytes.map keyByte)) req ≤
            osdPrefixSumNat (osdSortNat (npFlipBytes.map keyByte)) npFlipBytes.length :=
          osdPrefixSumNat_mono _ hReqLeNp
        have h3 : osdPrefixSumNat (osdSortNat (npFlipBytes.map keyByte)) npFlipBytes.length =
            (npFlipBytes.map keyByte).foldl (· + ·) 0 := by
          unfold osdPrefixSumNat
          rw [List.take_of_length_le (Nat.le_of_eq hSortNpLen), osdSortNat_sum]
        have h4 : (npFlipBytes.map keyByte).foldl (· + ·) 0 =
            npFlipBytes.foldl (fun acc b => acc + keyByte b) 0 := by
          have hMapFold : ∀ (xs : List (Fin nBytes)) (init : Nat),
              (xs.map keyByte).foldl (· + ·) init = xs.foldl (fun acc b => acc + keyByte b) init := by
            intro xs
            induction xs with
            | nil => intro _; rfl
            | cons x xr ih =>
                intro init
                simp only [List.map_cons, List.foldl_cons]
                exact ih (init + keyByte x)
          exact hMapFold npFlipBytes 0
        omega
      let npCols := (List.finRange (8 * nBytes)).filter (fun col => !osdIsPivotCol piv col)
      let mapNpCol (b : Fin nBytes) : Fin (8 * nBytes) := osdByteBitIdx b (pickNpR b)
      have hMapColNd : (npFlipBytes.map mapNpCol).Nodup :=
        osd_nodup_map_of_inj mapNpCol hNpNd (fun b1 _ b2 _ hEq => by
          have := congrArg osdColByteIdx hEq
          rw [(osdColByteIdx_byteBit b1 _).1, (osdColByteIdx_byteBit b2 _).1] at this
          exact this)
      have hNpColsNd : npCols.Nodup :=
        List.Pairwise.sublist List.filter_sublist (osd_finRange_nodup (8 * nBytes))
      let colDisNat (col : Fin (8 * nBytes)) : Nat :=
        if c col != llrHardBit (llrs col) then (llrs col).natAbs else 0
      have hSumByteLeCol : npFlipBytes.foldl (fun acc b => acc + keyByte b) 0 ≤
          (npFlipBytes.map mapNpCol).foldl (fun acc col => acc + colDisNat col) 0 := by
        have hGen : ∀ xs : List (Fin nBytes),
            (∀ b ∈ xs, b ∈ npFlipBytes) →
            xs.foldl (fun acc b => acc + keyByte b) 0 ≤
              (xs.map mapNpCol).foldl (fun acc col => acc + colDisNat col) 0 := by
          intro xs
          induction xs with
          | nil => intro _; exact Nat.le_refl 0
          | cons x xr ih =>
              intro hSub
              simp only [List.map_cons, List.foldl_cons, Nat.zero_add]
              rw [osd_foldl_add_init keyByte xr (keyByte x),
                  osd_foldl_add_init colDisNat (xr.map mapNpCol) (colDisNat (mapNpCol x))]
              rcases (hNpSpec x (hSub x List.mem_cons_self)) with ⟨_, _, hxDiff, hxLe⟩
              have hxEq : colDisNat (mapNpCol x) = (llrs (mapNpCol x)).natAbs := by
                dsimp only [colDisNat, mapNpCol]; simp [hxDiff]
              have hxLe' : keyByte x ≤ colDisNat (mapNpCol x) := by
                rw [hxEq]; exact hxLe
              have hRec := ih (fun b hb => hSub b (List.mem_cons_of_mem x hb))
              omega
        exact hGen npFlipBytes (fun _ h => h)
      have hSubColsLe : (npFlipBytes.map mapNpCol).foldl (fun acc col => acc + colDisNat col) 0 ≤
          npCols.foldl (fun acc col => acc + colDisNat col) 0 :=
        osd_nodup_sum_le_of_subset colDisNat hMapColNd hNpColsNd (by
          intro col hCol
          rcases List.mem_map.mp hCol with ⟨b, hb, rfl⟩
          apply List.mem_filter.mpr
          refine ⟨List.mem_finRange _, ?_⟩
          have hFalse := (hNpSpec b hb).2.1
          dsimp only [mapNpCol]
          rw [hFalse]
          rfl)
      have hNatToIntFold : ∀ (xs : List (Fin (8 * nBytes))),
          Int.ofNat (xs.foldl (fun acc col => acc + colDisNat col) 0) =
            xs.foldl (fun acc col => acc + llrBitDisagree (llrs col) (c col)) 0 := by
        intro xs
        induction xs with
        | nil => rfl
        | cons x xr ih =>
            simp only [List.foldl_cons, Nat.zero_add, Int.zero_add]
            rw [osd_foldl_add_init colDisNat xr (colDisNat x),
                osd_foldl_int_init (fun col => llrBitDisagree (llrs col) (c col)) xr
                  (llrBitDisagree (llrs x) (c x))]
            have hAddCast : Int.ofNat (colDisNat x + xr.foldl (fun acc col => acc + colDisNat col) 0) =
                Int.ofNat (colDisNat x) + Int.ofNat (xr.foldl (fun acc col => acc + colDisNat col) 0) := by
              simp only [Int.ofNat_eq_natCast, Int.natCast_add]
            rw [hAddCast, ih]
            have hBitEq : Int.ofNat (colDisNat x) = llrBitDisagree (llrs x) (c x) := by
              dsimp only [colDisNat]
              rw [osd_llrBitDisagree_eq_natAbs]
              split <;> rfl
            rw [hBitEq]
      have hNpDisGe : Int.ofNat (osdPrefixSumNat avail req) ≤ osdNonPivotDisagree llrs piv c := by
        unfold osdNonPivotDisagree
        rw [← hNatToIntFold npCols]
        exact Int.ofNat_le.mpr (Nat.le_trans hPrefLeNpSum (Nat.le_trans hSumByteLeCol hSubColsLe))
      have hSplitDis : osdPivotDisagree llrs piv c + osdNonPivotDisagree llrs piv c =
          llrDisagreeVec llrs c := by
        unfold osdPivotDisagree osdNonPivotDisagree llrDisagreeVec
        exact osd_filter_partition_sum_int (fun col => osdIsPivotCol piv col)
          (fun col => llrBitDisagree (llrs col) (c col)) (List.finRange (8 * nBytes))
      exact ⟨hReqLeAvail, hNpDisGe, by
        rw [← hSplitDis]
        exact Int.add_le_add_left hNpDisGe _⟩
  · -- Part 3: Subtraction-free `Q16RatScale` DP, `osdByteTailFoldHiWith`, and `osdClampToStockHi`
    intro s hScale hZeroLe q cap stepDen hQCap hStepPos pivots hPivSteps
    have hCap1 : 1 ≤ cap := by omega
    have hInitEnc : ∀ w : Nat, q16RatMassEnclosed s 1 (osdMassDpInit w) none (osdLogDpInit w) := by
      intro w
      unfold osdMassDpInit osdLogDpInit
      by_cases hw : w == 0
      · simp only [hw, ↓reduceIte]
        exact ⟨Nat.zero_lt_one, trivial, by dsimp only; omega⟩
      · simp only [hw, Bool.false_eq_true, ↓reduceIte]
        exact ⟨Nat.zero_lt_one, trivial, rfl⟩
    have hDpAll : ∀ w : Nat,
        q16RatMassEnclosed s (stepDen ^ pivots.length)
          (osdMassDpRun cap stepDen (pivots.map Prod.fst) osdMassDpInit w) none
          (osdLogDpRunHiWith kLogAddCeilQ16 cap (pivots.map Prod.snd) osdLogDpInit w) := by
      intro w
      have hRun := osd_dp_run_encloses s hScale cap stepDen hCap1 hStepPos pivots 1
        osdMassDpInit osdLogDpInit hInitEnc hPivSteps w
      simpa only [Nat.one_mul] using hRun
    refine ⟨hDpAll, ?_, ?_⟩
    · -- `osdByteTailFoldHiWith` encloses `omittedMass`
      intro dRem nAvail extraDen extraNum extraStepQ16 shellMass hExtra hSkipZero hShellLe
      dsimp only
      let dpMass := osdMassDpRun cap stepDen (pivots.map Prod.fst) osdMassDpInit
      let dpLog := osdLogDpRunHiWith kLogAddCeilQ16 cap (pivots.map Prod.snd) osdLogDpInit
      let dpDen := stepDen ^ pivots.length
      have hDpDenPos : 0 < dpDen := (hDpAll 0).1
      have hExtraDenPos : 0 < extraDen := (hExtra 0).1
      let idxs := osdByteTailShellIndices q cap
      let itemOf (w : Nat) : Nat × Option Int × Option Int :=
        let req := dRem - w
        let hiW : Option Int :=
          if w < cap && decide (nAvail < req) then none
          else Option.map (· + extraStepQ16 req) (dpLog w)
        (shellMass w, none, hiW)
      have hItemsEnc : ∀ item ∈ idxs.map itemOf,
          q16RatMassEnclosed s (dpDen * extraDen) item.1 item.2.1 item.2.2 := by
        intro item hMem
        rcases List.mem_map.mp hMem with ⟨w, hwIn, rfl⟩
        dsimp only [idxs, osdByteTailShellIndices] at hwIn
        rcases List.mem_map.mp hwIn with ⟨off, hOffIn, rfl⟩
        have hOffLt : off < cap + 1 - (q + 1) := List.mem_range.mp hOffIn
        have hwLo : q + 1 ≤ q + 1 + off := by omega
        have hwHi : q + 1 + off ≤ cap := by omega
        dsimp only [itemOf]
        by_cases hSkip : ((decide (q + 1 + off < cap)) && decide (nAvail < dRem - (q + 1 + off))) = true
        · rcases Bool.and_eq_true_iff.mp hSkip with ⟨hwLtCap, hGtB⟩
          have hZero := hSkipZero (q + 1 + off) hwLo (of_decide_eq_true hwLtCap) (of_decide_eq_true hGtB)
          simp only [hSkip, ↓reduceIte, hZero]
          exact ⟨Nat.mul_pos hDpDenPos hExtraDenPos, trivial, rfl⟩
        · simp only [hSkip, Bool.false_eq_true, ↓reduceIte]
          have hFlip := osd_flip_encloses s dpDen extraDen (extraNum (dRem - (q + 1 + off)))
            (dpMass (q + 1 + off)) (extraStepQ16 (dRem - (q + 1 + off))) (dpLog (q + 1 + off))
            (hDpAll (q + 1 + off)) (hExtra (dRem - (q + 1 + off)))
          rcases hFlip with ⟨hUnit2, _, hHi2⟩
          refine ⟨hUnit2, trivial, ?_⟩
          have hLeM : shellMass (q + 1 + off) ≤ dpMass (q + 1 + off) * extraNum (dRem - (q + 1 + off)) :=
            hShellLe (q + 1 + off) hwLo hwHi
          cases hOpt : Option.map (· + extraStepQ16 (dRem - (q + 1 + off))) (dpLog (q + 1 + off)) with
          | none =>
              rw [hOpt] at hHi2
              dsimp only at hHi2
              omega
          | some qVal =>
              rw [hOpt] at hHi2
              dsimp only at hHi2
              exact Nat.le_trans (Nat.mul_le_mul_right _ hLeM) hHi2
      have hFold := ((lse_fold_sound).2 s hScale (dpDen * extraDen)
        (Nat.mul_pos hDpDenPos hExtraDenPos) (idxs.map itemOf) hItemsEnc).1
      have hWeightEq : (idxs.map itemOf).foldl (fun acc item => acc + item.1) 0 =
          idxs.foldl (fun acc w => acc + shellMass w) 0 := by
        have hGen : ∀ (ws : List Nat) (init : Nat),
            (ws.map itemOf).foldl (fun acc item => acc + item.1) init =
              ws.foldl (fun acc w => acc + shellMass w) init := by
          intro ws
          induction ws with
          | nil => intro _; rfl
          | cons x xr ih =>
              intro init
              simp only [List.map_cons, List.foldl_cons]
              exact ih (init + shellMass x)
        exact hGen idxs 0
      have hMapHiEq : (idxs.map itemOf).map (fun item => item.2.2) =
          idxs.map (fun w =>
            let req := dRem - w
            if w < cap && decide (nAvail < req) then none
            else Option.map (· + extraStepQ16 req) (dpLog w)) := by
        rw [List.map_map]
        rfl
      rcases hFold with ⟨hU, _, hHi⟩
      rw [hWeightEq, hMapHiEq] at hHi
      exact ⟨hU, trivial, hHi⟩
    · -- Stock-bound dominance & conservativeness (`min(upper_q16, stock_hi_q16)`)
      intro unitDen omittedMass candHi stockHi hCand hStock
      cases candHi with
      | none =>
          rcases hCand with ⟨hUnit, _, hZero⟩
          subst hZero
          unfold osdClampToStockHi osdClampToStockFallbackHi
          exact ⟨⟨hUnit, trivial, rfl⟩, hStock, Int.le_refl stockHi, hScale.1 stockHi stockHi (Int.le_refl _)⟩
      | some u =>
          unfold osdClampToStockHi osdClampToStockFallbackHi
          dsimp only
          have hMinLe : min u stockHi ≤ stockHi := Int.min_le_right u stockHi
          have hRatLe : q16RatLe s (min u stockHi) stockHi := hScale.1 _ _ hMinLe
          have hMinEnc : q16RatMassEnclosed s unitDen omittedMass none (some (min u stockHi)) := by
            by_cases hCmp : u ≤ stockHi
            · have hEq : min u stockHi = u := Int.min_eq_left hCmp
              rw [hEq]; exact hCand
            · have hEq : min u stockHi = stockHi := Int.min_eq_right (by omega)
              rw [hEq]; exact hStock
          exact ⟨hMinEnc, hMinEnc, hMinLe, hRatLe⟩

end BobcatBounds
