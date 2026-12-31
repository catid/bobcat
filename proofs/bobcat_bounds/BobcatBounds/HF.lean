/-
  BobcatBounds/HF.lean
  Zero-Mathlib Lean 4 proofs of Milestone 4 HF LDPC systematic kernel, FreeDV shortening
  bijection, layered normalized min-sum bounds, QRN odd monotone clipping, rate-compatible
  VARA QC-LDPC uniqueness, absence of length-four loops, RV0 distance, IR-HARQ prefix nesting, exact
  incremental LLR combining, and validate-before-write replay immunity (Section 6.9):
    - 54 `ldpc_systematic_kernel`
    - 55 `minsum_layer_bounded`
    - 56 `qrn_bounded_odd_monotone`
    - 57 `qc_systematic_unique`
    - 58 `qc_lifts_no_four_cycles`
    - 59 `ir_prefix_nested`
    - 60 `harq_merge_likelihood`
    - 61 `harq_replay_no_change`
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures

namespace BobcatBounds

set_option maxRecDepth 200000
set_option maxHeartbeats 800000

private theorem bool_xor_eq_false_iff (a b : Bool) : xor a b = false ↔ a = b := by
  cases a <;> cases b <;> decide

private theorem bool_xor_solve_mid (a b c : Bool) (h : xor (xor a b) c = false) :
    b = xor a c := by
  cases a <;> cases b <;> cases c <;> simp_all

/-! ### 1. `GF(2)` Permuted Systematic Kernel, `TC128` Certificate & FreeDV Shortening (Theorem 54) -/

private theorem foldl_xor_init {α : Type} (g : α → Bool) :
    ∀ (xs : List α) (init : Bool),
      xs.foldl (fun acc a => xor acc (g a)) init =
        xor init (xs.foldl (fun acc a => xor acc (g a)) false)
  | [], init => by simp
  | x :: xs, init => by
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init g xs (xor init (g x)), foldl_xor_init g xs (g x), Bool.xor_assoc]

private theorem foldl_xor_append {α : Type} (g : α → Bool) :
    ∀ (xs ys : List α),
      (xs ++ ys).foldl (fun acc a => xor acc (g a)) false =
        xor (xs.foldl (fun acc a => xor acc (g a)) false)
            (ys.foldl (fun acc a => xor acc (g a)) false)
  | [], ys => by simp
  | x :: xs, ys => by
      simp only [List.cons_append, List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init g (xs ++ ys) (g x), foldl_xor_init g xs (g x),
          foldl_xor_append g xs ys, Bool.xor_assoc]

private theorem foldl_xor_zero {α : Type} (g : α → Bool) :
    ∀ (xs : List α), (∀ a ∈ xs, g a = false) →
      xs.foldl (fun acc a => xor acc (g a)) false = false
  | [], _ => rfl
  | x :: xs, h0 => by
      simp only [List.foldl_cons, Bool.false_xor]
      rw [h0 x (by simp), foldl_xor_zero g xs (fun a ha => h0 a (by simp [ha]))]

private theorem foldl_xor_congr {α : Type} (g1 g2 : α → Bool) :
    ∀ (xs : List α), (∀ a ∈ xs, g1 a = g2 a) →
      xs.foldl (fun acc a => xor acc (g1 a)) false =
        xs.foldl (fun acc a => xor acc (g2 a)) false
  | [], _ => rfl
  | x :: xs, hEq => by
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init g1 xs (g1 x), foldl_xor_init g2 xs (g2 x),
          hEq x (by simp), foldl_xor_congr g1 g2 xs (fun a ha => hEq a (by simp [ha]))]

private theorem foldl_xor_split {α : Type} (g1 g2 : α → Bool) :
    ∀ (xs : List α),
      xs.foldl (fun acc a => xor acc (xor (g1 a) (g2 a))) false =
        xor (xs.foldl (fun acc a => xor acc (g1 a)) false)
            (xs.foldl (fun acc a => xor acc (g2 a)) false)
  | [] => rfl
  | x :: xs => by
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init (fun a => xor (g1 a) (g2 a)) xs (xor (g1 x) (g2 x)),
          foldl_xor_init g1 xs (g1 x), foldl_xor_init g2 xs (g2 x),
          foldl_xor_split g1 g2 xs]
      cases g1 x <;> cases g2 x <;>
        cases xs.foldl (fun acc a => xor acc (g1 a)) false <;>
        cases xs.foldl (fun acc a => xor acc (g2 a)) false <;> rfl

private theorem foldl_xor_extract {α : Type} [DecidableEq α] (g : α → Bool) (target : α) :
    ∀ (ys : List α), ys.Nodup → target ∈ ys →
      ys.foldl (fun acc a => xor acc (g a)) false =
        xor (g target) ((ys.filter (fun a => a != target)).foldl (fun acc a => xor acc (g a)) false)
  | [], _, hMem => nomatch hMem
  | y :: yr, hNd, hMem => by
      rw [List.nodup_cons] at hNd
      rcases hNd with ⟨hyNotIn, hNdYr⟩
      simp only [List.foldl_cons, Bool.false_xor]
      rw [foldl_xor_init g yr (g y)]
      by_cases hEq : y = target
      · subst hEq
        have hFilt : yr.filter (fun a => a != y) = yr := by
          rw [List.filter_eq_self]
          intro a ha
          exact bne_iff_ne.mpr (fun e => hyNotIn (e ▸ ha))
        simp [List.filter, hFilt]
      · have hBne : (y != target) = true := bne_iff_ne.mpr hEq
        have hInYr : target ∈ yr := by
          rcases List.mem_cons.mp hMem with hY | hT
          · exact False.elim (hEq hY.symm)
          · exact hT
        simp only [List.filter, hBne, List.foldl_cons, Bool.false_xor]
        rw [foldl_xor_init g (yr.filter (fun a => a != target)) (g y),
            foldl_xor_extract g target yr hNdYr hInYr]
        rw [← Bool.xor_assoc (g y) (g target), Bool.xor_comm (g y) (g target), Bool.xor_assoc]

private theorem nodup_filter_local {α : Type} (p : α → Bool) :
    ∀ {xs : List α}, xs.Nodup → (xs.filter p).Nodup
  | [], _ => List.Pairwise.nil
  | x :: xs, hNd => by
      rw [List.nodup_cons] at hNd
      simp only [List.filter]
      cases p x
      · exact nodup_filter_local p hNd.2
      · rw [List.nodup_cons]
        exact ⟨fun hIn => hNd.1 (List.mem_filter.mp hIn).1, nodup_filter_local p hNd.2⟩

private theorem foldl_xor_perm {α : Type} [DecidableEq α] (g : α → Bool) :
    ∀ (xs ys : List α), xs.Nodup → ys.Nodup → (∀ a, a ∈ xs ↔ a ∈ ys) →
      xs.foldl (fun acc a => xor acc (g a)) false =
        ys.foldl (fun acc a => xor acc (g a)) false
  | [], ys, _, _, hEqv => by
      cases ys with
      | nil => rfl
      | cons y yr =>
          have hIn : y ∈ ([] : List α) := (hEqv y).mpr (by simp)
          nomatch hIn
  | x :: xr, ys, hNdX, hNdY, hEqv => by
      rw [List.nodup_cons] at hNdX
      have hxInY : x ∈ ys := (hEqv x).mp (by simp)
      rw [List.foldl_cons, Bool.false_xor, foldl_xor_init g xr (g x),
          foldl_xor_extract g x ys hNdY hxInY]
      refine congrArg (xor (g x)) (foldl_xor_perm g xr (ys.filter (fun a => a != x)) hNdX.2
        (nodup_filter_local _ hNdY) ?_)
      intro a
      rw [List.mem_filter, bne_iff_ne]
      constructor
      · intro haXr
        have haNe : a ≠ x := fun e => hNdX.1 (e ▸ haXr)
        exact ⟨(hEqv a).mp (by simp [haXr]), haNe⟩
      · rintro ⟨haY, haNe⟩
        rcases List.mem_cons.mp ((hEqv a).mpr haY) with rfl | haXr
        · exact False.elim (haNe rfl)
        · exact haXr

private theorem nodup_map_inj {α β : Type} (f : α → β) (hInj : ∀ a b, f a = f b → a = b) :
    ∀ {xs : List α}, xs.Nodup → (xs.map f).Nodup
  | [], _ => List.Pairwise.nil
  | x :: xs, hNd => by
      simp only [List.map_cons]
      rw [List.nodup_cons] at hNd ⊢
      refine ⟨?_, nodup_map_inj f hInj hNd.2⟩
      intro hIn
      rw [List.mem_map] at hIn
      rcases hIn with ⟨y, hy, hfy⟩
      exact hNd.1 (hInj y x hfy ▸ hy)

private theorem binDot_comm {n : Nat} (u v : Fin n → Bool) :
    binDot u v = binDot v u := by
  unfold binDot
  exact foldl_xor_congr _ _ _ (fun t _ => Bool.and_comm (u t) (v t))

private theorem binDot_zero_left {n : Nat} (v : Fin n → Bool) :
    binDot (fun _ => false) v = false := by
  unfold binDot
  exact foldl_xor_zero _ _ (fun _ _ => rfl)

private theorem binDot_zero_right {n : Nat} (u : Fin n → Bool) :
    binDot u (fun _ => false) = false := by
  rw [binDot_comm, binDot_zero_left]

private theorem binDot_xor_left {n : Nat} (u1 u2 v : Fin n → Bool) :
    binDot (fun t => xor (u1 t) (u2 t)) v = xor (binDot u1 v) (binDot u2 v) := by
  unfold binDot
  have hAnd : ∀ t ∈ List.finRange n,
      (xor (u1 t) (u2 t) && v t) = xor (u1 t && v t) (u2 t && v t) := by
    intro t _
    cases u1 t <;> cases u2 t <;> cases v t <;> rfl
  rw [foldl_xor_congr _ _ _ hAnd, foldl_xor_split]

private theorem binDot_xor_right {n : Nat} (u vertex_1 vertex_2 : Fin n → Bool) :
    binDot u (fun t => xor (vertex_1 t) (vertex_2 t)) = xor (binDot u vertex_1) (binDot u vertex_2) := by
  rw [binDot_comm, binDot_xor_left, binDot_comm vertex_1 u, binDot_comm vertex_2 u]

private theorem binDot_id_left {n : Nat} (i : Fin n) (v : Fin n → Bool) :
    binDot (fun t : Fin n => i.val == t.val) v = v i := by
  unfold binDot
  rw [foldl_xor_extract (fun t : Fin n => (i.val == t.val) && v t) i (List.finRange n)
        (List.nodup_finRange n) (List.mem_finRange i)]
  simp only [beq_self_eq_true, Bool.true_and]
  have hRest0 : ((List.finRange n).filter (fun a => a != i)).foldl
      (fun acc a => xor acc ((i.val == a.val) && v a)) false = false := by
    apply foldl_xor_zero
    intro a ha
    rw [List.mem_filter, bne_iff_ne] at ha
    have hNeVal : i.val ≠ a.val := fun e => ha.2 (Fin.ext e).symm
    simp [beq_false_of_ne hNeVal]
  rw [hRest0, Bool.xor_false]

private theorem binDot_id_right {n : Nat} (u : Fin n → Bool) (j : Fin n) :
    binDot u (fun t : Fin n => t.val == j.val) = u j := by
  rw [binDot_comm]
  have hEq : (fun t : Fin n => t.val == j.val) = (fun t : Fin n => j.val == t.val) := by
    funext t
    by_cases h : t.val = j.val
    · simp [h]
    · have h2 : j.val ≠ t.val := fun e => h e.symm
      simp [beq_false_of_ne h, beq_false_of_ne h2]
  rw [hEq]
  exact binDot_id_left j u

private theorem binDot_bij {n : Nat}
    (perm permInv : Fin n → Fin n)
    (hLeft : ∀ x, permInv (perm x) = x)
    (hRight : ∀ y, perm (permInv y) = y)
    (u v : Fin n → Bool) :
    binDot (fun j => u (permInv j)) (fun j => v (permInv j)) = binDot u v := by
  unfold binDot
  have hMap : (List.finRange n).foldl (fun acc j => xor acc (u (permInv j) && v (permInv j))) false =
      ((List.finRange n).map permInv).foldl (fun acc p => xor acc (u p && v p)) false := by
    rw [List.foldl_map]
  rw [hMap]
  apply foldl_xor_perm (fun p => u p && v p) ((List.finRange n).map permInv) (List.finRange n)
  · apply nodup_map_inj permInv
    · intro a b hab
      have h := congrArg perm hab
      rw [hRight a, hRight b] at h
      exact h
    · exact List.nodup_finRange n
  · exact List.nodup_finRange n
  · intro p
    simp only [List.mem_map, List.mem_finRange, true_and, iff_true]
    exact ⟨perm p, hLeft p⟩

private def finInL {k m : Nat} (i : Fin k) : Fin (k + m) :=
  ⟨i.val, Nat.lt_of_lt_of_le i.isLt (Nat.le_add_right k m)⟩

private def finInR {k m : Nat} (r : Fin m) : Fin (k + m) :=
  ⟨k + r.val, Nat.add_lt_add_left r.isLt k⟩

private theorem binDot_split_add {k m : Nat} (u v : Fin (k + m) → Bool) :
    binDot u v =
      xor (binDot (fun i : Fin k => u (finInL i)) (fun i : Fin k => v (finInL i)))
          (binDot (fun r : Fin m => u (finInR r)) (fun r : Fin m => v (finInR r))) := by
  let xs : List (Fin (k + m)) :=
    (List.finRange k).map finInL ++ (List.finRange m).map finInR
  have hNdL : ((List.finRange k).map (@finInL k m)).Nodup :=
    nodup_map_inj finInL (fun a b h => Fin.ext (by have hv := congrArg Fin.val h; exact hv)) (List.nodup_finRange k)
  have hNdR : ((List.finRange m).map (@finInR k m)).Nodup :=
    nodup_map_inj finInR (fun a b h => Fin.ext (by have hv := congrArg Fin.val h; dsimp [finInR] at hv; omega))
      (List.nodup_finRange m)
  have hNdXs : xs.Nodup := by
    dsimp only [xs]
    rw [List.nodup_append]
    refine ⟨hNdL, hNdR, ?_⟩
    intro a haL b hbR hEq
    rw [List.mem_map] at haL hbR
    rcases haL with ⟨ia, _, rfl⟩
    rcases hbR with ⟨rb, _, rfl⟩
    have hv := congrArg Fin.val hEq
    dsimp only [finInL, finInR] at hv
    omega
  have hPerm : binDot u v = xs.foldl (fun acc t => xor acc (u t && v t)) false := by
    unfold binDot
    apply foldl_xor_perm _ _ _ (List.nodup_finRange (k + m)) hNdXs
    intro j
    simp only [List.mem_finRange, true_iff]
    dsimp only [xs]
    rw [List.mem_append, List.mem_map, List.mem_map]
    by_cases hlt : j.val < k
    · left
      exact ⟨⟨j.val, hlt⟩, List.mem_finRange _, Fin.ext rfl⟩
    · right
      exact ⟨⟨j.val - k, by omega⟩, List.mem_finRange _, Fin.ext (by dsimp [finInR]; omega)⟩
  rw [hPerm]
  dsimp only [xs]
  rw [foldl_xor_append, List.foldl_map, List.foldl_map]
  rfl

private theorem binMatMul_assoc {a b c d : Nat}
    (A : BinMat a b) (B : BinMat b c) (C : BinMat c d) :
    binMatMul (binMatMul A B) C = binMatMul A (binMatMul B C) := by
  funext i l
  unfold binMatMul
  have hStepL : ∀ (xs : List (Fin c)),
      xs.foldl (fun acc s => xor acc (binDot (fun t => A i t) (fun t => B t s) && C s l)) false =
        binDot (fun t => A i t)
          (fun t => xs.foldl (fun acc s => xor acc (B t s && C s l)) false) := by
    intro xs
    induction xs with
    | nil =>
        simp only [List.foldl_nil]
        exact (binDot_zero_right _).symm
    | cons s sr ih =>
        simp only [List.foldl_cons, Bool.false_xor]
        rw [foldl_xor_init _ sr _, ih]
        have hCol : (fun t => sr.foldl (fun acc s' => xor acc (B t s' && C s' l)) (B t s && C s l)) =
            (fun t => xor (B t s && C s l)
                          (sr.foldl (fun acc s' => xor acc (B t s' && C s' l)) false)) := by
          funext t
          exact foldl_xor_init (fun s' => B t s' && C s' l) sr (B t s && C s l)
        rw [hCol, binDot_xor_right]
        refine congrArg (xor · _) ?_
        cases C s l
        · simp [binDot_zero_right]
        · simp
  exact hStepL (List.finRange c)

private theorem binMatVecMul_mul {a b c : Nat}
    (A : BinMat a b) (B : BinMat b c) (x : Fin c → Bool) :
    binMatVecMul (binMatMul A B) x = binMatVecMul A (binMatVecMul B x) := by
  let X : BinMat c 1 := fun j _ => x j
  funext i
  exact congrFun (congrFun (binMatMul_assoc A B X) i) ⟨0, by decide⟩

private theorem binMatId_mul_vec {m : Nat} (x : Fin m → Bool) :
    binMatVecMul (binMatId m) x = x := by
  funext i
  unfold binMatVecMul binMatId
  exact binDot_id_left i x

private theorem binMatMul_id_left {m c : Nat} (M : BinMat m c) :
    binMatMul (binMatId m) M = M := by
  funext i j
  unfold binMatMul binMatId
  exact binDot_id_left i (fun t => M t j)

private theorem sysPermuted_kernel_props {k m : Nat}
    (H_sys : BinMat m k) (H_par H_par_inv : BinMat m m)
    (perm permInv : Fin (k + m) → Fin (k + m))
    (hParR : binMatMul H_par H_par_inv = binMatId m)
    (hParL : binMatMul H_par_inv H_par = binMatId m)
    (hPermL : ∀ j, permInv (perm j) = j)
    (hPermR : ∀ j, perm (permInv j) = j) :
    let H := sysPermutedH H_sys H_par permInv
    let G := sysPermutedG H_sys H_par_inv permInv
    binColsIndep G (fun i : Fin k => perm (finInL i)) ∧
    binColsIndep H (fun s : Fin m => perm (finInR s)) ∧
    binMatMul G (binMatTranspose H) = (fun _ _ => false) ∧
    (∀ u1 u2 : Fin k → Bool, binVecMatMul u1 G = binVecMatMul u2 G → u1 = u2) ∧
    (∀ c : Fin (k + m) → Bool,
      binMatVecMul H c = (fun _ => false) ↔ ∃ u : Fin k → Bool, c = binVecMatMul u G) := by
  intro H G
  let H0 : BinMat m (k + m) := sysPermutedH H_sys H_par id
  let G0 : BinMat k (k + m) := sysPermutedG H_sys H_par_inv id
  have hHG0 : ∀ (r : Fin m) (j : Fin (k + m)), H r j = H0 r (permInv j) := fun _ _ => rfl
  have hGG0 : ∀ (i : Fin k) (j : Fin (k + m)), G i j = G0 i (permInv j) := fun _ _ => rfl
  -- 1. Full rank k of G on permuted systematic columns
  have hRankG : binColsIndep G (fun i : Fin k => perm (finInL i)) := by
    intro coeff hZero j
    have hj := hZero j
    have hRow : (fun t : Fin k => G j (perm (finInL t))) = (fun t : Fin k => j.val == t.val) := by
      funext t
      rw [hGG0, hPermL]
      dsimp only [G0, sysPermutedG, finInL, id]
      simp [t.isLt]
    rw [hRow, binDot_id_left] at hj
    exact hj
  -- 2. Full rank m of H on permuted parity columns
  have hRankH : binColsIndep H (fun s : Fin m => perm (finInR s)) := by
    intro coeff hZero
    have hVec0 : binMatVecMul H_par coeff = (fun _ => false) := by
      funext r
      have hr := hZero r
      have hRow : (fun s : Fin m => H r (perm (finInR s))) = (fun s : Fin m => H_par r s) := by
        funext s
        rw [hHG0, hPermL]
        dsimp only [H0, sysPermutedH, finInR, id]
        have hNotLt : ¬(k + s.val < k) := by omega
        have hSub : k + s.val - k = s.val := by omega
        simp [hNotLt, hSub]
      rw [hRow] at hr
      exact hr
    have hCoeffEq : coeff = binMatVecMul H_par_inv (binMatVecMul H_par coeff) := by
      rw [← binMatVecMul_mul, hParL, binMatId_mul_vec]
    rw [hVec0] at hCoeffEq
    intro s
    rw [congrFun hCoeffEq s]
    exact binDot_zero_right _
  -- 3. Orthogonality G * H^T = 0
  have hOrth : binMatMul G (binMatTranspose H) = (fun _ _ => false) := by
    funext i r
    change binDot (fun t => G0 i (permInv t)) (fun t => H0 r (permInv t)) = false
    rw [binDot_bij perm permInv hPermL hPermR (G0 i) (H0 r), binDot_split_add]
    have hLeftL : (fun t : Fin k => G0 i (finInL t)) = (fun t : Fin k => i.val == t.val) := by
      funext t; dsimp only [G0, sysPermutedG, finInL, id]; simp [t.isLt]
    have hLeftR : (fun t : Fin k => H0 r (finInL t)) = (fun t : Fin k => H_sys r t) := by
      funext t; dsimp only [H0, sysPermutedH, finInL, id]; simp [t.isLt]
    have hRightL : (fun s : Fin m => G0 i (finInR s)) = (fun s : Fin m => binMatMul H_par_inv H_sys s i) := by
      funext s
      dsimp only [G0, sysPermutedG, finInR, id]
      have hNot : ¬(k + s.val < k) := by omega
      have hSub : k + s.val - k = s.val := by omega
      simp [hNot, hSub]
    have hRightR : (fun s : Fin m => H0 r (finInR s)) = (fun s : Fin m => H_par r s) := by
      funext s
      dsimp only [H0, sysPermutedH, finInR, id]
      have hNot : ¬(k + s.val < k) := by omega
      have hSub : k + s.val - k = s.val := by omega
      simp [hNot, hSub]
    rw [hLeftL, hLeftR, hRightL, hRightR, binDot_id_left, binDot_comm (fun s => binMatMul H_par_inv H_sys s i)]
    change xor (H_sys r i) ((binMatMul H_par (binMatMul H_par_inv H_sys)) r i) = false
    rw [← binMatMul_assoc, hParR, binMatMul_id_left, Bool.xor_self]
  -- 4. Injectivity of encoding u ↦ u * G
  have hEncSys : ∀ (u : Fin k → Bool) (i : Fin k),
      binVecMatMul u G (perm (finInL i)) = u i := by
    intro u i
    unfold binVecMatMul
    have hCol : (fun t : Fin k => G t (perm (finInL i))) = (fun t : Fin k => t.val == i.val) := by
      funext t
      rw [hGG0, hPermL]
      dsimp only [G0, sysPermutedG, finInL, id]
      simp [i.isLt]
    rw [hCol]
    exact binDot_id_right u i
  have hInj : ∀ u1 u2 : Fin k → Bool, binVecMatMul u1 G = binVecMatMul u2 G → u1 = u2 := by
    intro u1 u2 hEq
    funext i
    rw [← hEncSys u1 i, ← hEncSys u2 i, hEq]
  -- 5. Exact kernel equality: binMatVecMul H c = 0 ↔ ∃ u, c = binVecMatMul u G
  refine ⟨hRankG, hRankH, hOrth, hInj, ?_⟩
  intro c
  constructor
  · intro hSyn0
    let u : Fin k → Bool := fun i => c (perm (finInL i))
    let p : Fin m → Bool := fun s => c (perm (finInR s))
    have hSysEqPar : binMatVecMul H_par p = binMatVecMul H_sys u := by
      funext r
      have hr := congrFun hSyn0 r
      have hDotEq : binMatVecMul H c r =
          binDot (fun j => H0 r (permInv j)) (fun j => (fun q => c (perm q)) (permInv j)) := by
        unfold binMatVecMul
        refine foldl_xor_congr _ _ _ (fun j _ => ?_)
        dsimp only
        rw [hHG0, hPermR]
      rw [hDotEq, binDot_bij perm permInv hPermL hPermR (H0 r) (fun q => c (perm q)),
          binDot_split_add] at hr
      have hL1 : (fun i : Fin k => H0 r (finInL i)) = H_sys r := by
        funext i; dsimp only [H0, sysPermutedH, finInL, id]; simp [i.isLt]
      have hR1 : (fun s : Fin m => H0 r (finInR s)) = H_par r := by
        funext s; dsimp only [H0, sysPermutedH, finInR, id]
        have hN : ¬(k + s.val < k) := by omega
        have hSub : k + s.val - k = s.val := by omega
        simp [hN, hSub]
      rw [hL1, hR1] at hr
      change xor (binMatVecMul H_sys u r) (binMatVecMul H_par p r) = false at hr
      exact ((bool_xor_eq_false_iff _ _).mp hr).symm
    have hpSolved : p = binMatVecMul (binMatMul H_par_inv H_sys) u := by
      have h1 : p = binMatVecMul H_par_inv (binMatVecMul H_par p) := by
        rw [← binMatVecMul_mul, hParL, binMatId_mul_vec]
      rw [h1, hSysEqPar, ← binMatVecMul_mul]
    refine ⟨u, ?_⟩
    funext j
    have hjEq : j = perm (permInv j) := (hPermR j).symm
    rw [hjEq]
    generalize permInv j = q
    by_cases hlt : q.val < k
    · have hqEq : q = finInL ⟨q.val, hlt⟩ := Fin.ext rfl
      rw [hqEq, hEncSys u ⟨q.val, hlt⟩]
    · have hqEq : q = finInR ⟨q.val - k, by omega⟩ := Fin.ext (by dsimp [finInR]; omega)
      rw [hqEq]
      change p ⟨q.val - k, by omega⟩ = binVecMatMul u G (perm (finInR ⟨q.val - k, by omega⟩))
      rw [hpSolved]
      unfold binMatVecMul binVecMatMul
      rw [binDot_comm]
      refine foldl_xor_congr _ _ _ (fun i _ => ?_)
      dsimp only
      rw [hGG0, hPermL]
      dsimp only [G0, sysPermutedG, finInR, id]
      have hN : ¬(k + (q.val - k) < k) := by omega
      have hSub : k + (q.val - k) - k = q.val - k := by omega
      simp [hN, hSub]
  · rintro ⟨u, rfl⟩
    funext r
    have hTr : binMatVecMul H (binVecMatMul u G) r =
        binMatVecMul (binMatTranspose (binMatMul G (binMatTranspose H))) u r := by
      have hH : H = binMatTranspose (binMatTranspose H) := rfl
      have hVecEq : binVecMatMul u G = binMatVecMul (binMatTranspose G) u := by
        funext j; unfold binVecMatMul binMatVecMul binMatTranspose; exact binDot_comm _ _
      have hMatTr : binMatMul (binMatTranspose (binMatTranspose H)) (binMatTranspose G) =
          binMatTranspose (binMatMul G (binMatTranspose H)) := by
        funext a b; unfold binMatMul binMatTranspose; exact binDot_comm _ _
      rw [hVecEq]
      change binMatVecMul (binMatTranspose (binMatTranspose H)) (binMatVecMul (binMatTranspose G) u) r = _
      rw [← binMatVecMul_mul, hMatTr]
    rw [hTr, hOrth]
    exact binDot_zero_left u

/-! ### 1b. Block-Circulant (`z = 16`) Certificate for Pinned CCSDS `TC128` (`ID = 6`) -/

private def IsBlockCirc16 (M : BinMat 64 64) : Prop :=
  ∀ (br bc : Fin 4) (tr tc : Fin 16),
    M ⟨br.val * 16 + tr.val, by omega⟩ ⟨bc.val * 16 + tc.val, by omega⟩ =
      M ⟨br.val * 16, by omega⟩ ⟨bc.val * 16 + (tc.val + 16 - tr.val) % 16, by omega⟩

private theorem tc128Hpar_blockCirc : IsBlockCirc16 kTc128Hpar := by
  intro br bc tr tc
  unfold kTc128Hpar
  have hBr : (br.val * 16 + tr.val) / 16 = br.val := by omega
  have hTr : (br.val * 16 + tr.val) % 16 = tr.val := by omega
  have hBr0 : (br.val * 16) / 16 = br.val := by omega
  have hTr0 : (br.val * 16) % 16 = 0 := by omega
  have hBc : (bc.val * 16 + tc.val) / 16 = bc.val := by omega
  have hTc : (bc.val * 16 + tc.val) % 16 = tc.val := by omega
  have hBcS : (bc.val * 16 + (tc.val + 16 - tr.val) % 16) / 16 = bc.val := by omega
  have hTcS : (bc.val * 16 + (tc.val + 16 - tr.val) % 16) % 16 = (tc.val + 16 - tr.val) % 16 := by omega
  dsimp only
  rw [hBr, hTr, hBr0, hTr0, hBc, hTc, hBcS, hTcS]
  have hShiftEq : ∀ s : Nat,
      (((tr.val + s) % 16 == tc.val) = ((0 + s) % 16 == (tc.val + 16 - tr.val) % 16)) := by
    intro s
    rw [Nat.zero_add]
    have htr16 := tr.isLt
    have htc16 := tc.isLt
    by_cases h1 : (tr.val + s) % 16 = tc.val
    · have h2 : s % 16 = (tc.val + 16 - tr.val) % 16 := by omega
      rw [beq_iff_eq.mpr h1, beq_iff_eq.mpr h2]
    · have h2 : s % 16 ≠ (tc.val + 16 - tr.val) % 16 := by omega
      rw [beq_false_of_ne h1, beq_false_of_ne h2]
  have hRec : ∀ (xs : List Nat) (init : Bool),
      xs.foldl (fun acc u => xor acc ((tr.val + u) % 16 == tc.val)) init =
        xs.foldl (fun acc u => xor acc ((0 + u) % 16 == (tc.val + 16 - tr.val) % 16)) init := by
    intro xs
    induction xs with
    | nil => intro _; rfl
    | cons u ur ihu =>
        intro init
        simp only [List.foldl_cons, hShiftEq u]
        exact ihu _
  exact hRec (kTc128CellShifts br.val (4 + bc.val)) false

private theorem tc128HparInv_blockCirc : IsBlockCirc16 kTc128HparInv := by
  intro br bc tr tc
  unfold kTc128HparInv
  have hBr : (br.val * 16 + tr.val) / 16 = br.val := by omega
  have hTr : (br.val * 16 + tr.val) % 16 = tr.val := by omega
  have hBr0 : (br.val * 16) / 16 = br.val := by omega
  have hTr0 : (br.val * 16) % 16 = 0 := by omega
  have hBc : (bc.val * 16 + tc.val) / 16 = bc.val := by omega
  have hTc : (bc.val * 16 + tc.val) % 16 = tc.val := by omega
  have hBcS : (bc.val * 16 + (tc.val + 16 - tr.val) % 16) / 16 = bc.val := by omega
  have hTcS : (bc.val * 16 + (tc.val + 16 - tr.val) % 16) % 16 = (tc.val + 16 - tr.val) % 16 := by omega
  have hMod : ((tc.val + 16 - tr.val) % 16 + 16 - 0) % 16 = (tc.val + 16 - tr.val) % 16 := by omega
  dsimp only
  rw [hBr, hTr, hBr0, hTr0, hBc, hTc, hBcS, hTcS, hMod]

private theorem blockCirc16_mul_eq {A B : BinMat 64 64}
    (hA : IsBlockCirc16 A) (hB : IsBlockCirc16 B) :
    IsBlockCirc16 (binMatMul A B) := by
  intro br bc tr tc
  unfold binMatMul
  let shiftPerm : Fin 64 → Fin 64 := fun q =>
    ⟨(q.val / 16) * 16 + (q.val % 16 + tr.val) % 16, by omega⟩
  let shiftInv : Fin 64 → Fin 64 := fun q =>
    ⟨(q.val / 16) * 16 + (q.val % 16 + 16 - tr.val) % 16, by omega⟩
  have hL : ∀ x : Fin 64, shiftInv (shiftPerm x) = x := by
    intro x; apply Fin.ext; dsimp only [shiftPerm, shiftInv]; have hx := x.isLt; omega
  have hR : ∀ y : Fin 64, shiftPerm (shiftInv y) = y := by
    intro y; apply Fin.ext; dsimp only [shiftPerm, shiftInv]; have hy := y.isLt; omega
  rw [← binDot_bij shiftInv shiftPerm hR hL]
  unfold binDot
  refine foldl_xor_congr _ _ _ (fun q _ => ?_)
  let bm : Fin 4 := ⟨q.val / 16, by omega⟩
  let tm : Fin 16 := ⟨q.val % 16, by omega⟩
  let tmSh : Fin 16 := ⟨(q.val % 16 + tr.val) % 16, by omega⟩
  have hQ : q = ⟨bm.val * 16 + tm.val, by omega⟩ := Fin.ext (by dsimp [bm, tm]; omega)
  have hQp : shiftPerm q = ⟨bm.val * 16 + tmSh.val, by omega⟩ := by
    apply Fin.ext; dsimp [shiftPerm, bm, tmSh]
  dsimp only
  rw [hQp, hA br bm tr tmSh, hB bm bc tmSh tc]
  conv => rhs; rw [hQ]
  have h1 : (tmSh.val + 16 - tr.val) % 16 = tm.val := by
    dsimp [tmSh, tm]; have htr := tr.isLt; omega
  have h2 : (tc.val + 16 - tmSh.val) % 16 = ((tc.val + 16 - tr.val) % 16 + 16 - tm.val) % 16 := by
    dsimp [tmSh, tm]; have htr := tr.isLt; have htc := tc.isLt; omega
  have hFin1 : (⟨bm.val * 16 + (tmSh.val + 16 - tr.val) % 16, by omega⟩ : Fin 64) =
      ⟨bm.val * 16 + tm.val, by omega⟩ :=
    Fin.ext (by dsimp; rw [h1])
  have hFin2 : (⟨bc.val * 16 + (tc.val + 16 - tmSh.val) % 16, by omega⟩ : Fin 64) =
      ⟨bc.val * 16 + ((tc.val + 16 - tr.val) % 16 + 16 - tm.val) % 16, by omega⟩ :=
    Fin.ext (by dsimp; rw [h2])
  rw [hFin1, hFin2, ← hB bm bc tm ⟨(tc.val + 16 - tr.val) % 16, by omega⟩]

private def checkBlockCirc16Id (M : BinMat 64 64) : Bool :=
  (List.finRange 4).all (fun br =>
    (List.finRange 64).all (fun c =>
      M ⟨br.val * 16, by omega⟩ c == (br.val * 16 == c.val)))

private theorem blockCirc16_eq_id_of_check {M : BinMat 64 64}
    (hCirc : IsBlockCirc16 M) (hChk : checkBlockCirc16Id M = true) :
    M = binMatId 64 := by
  unfold checkBlockCirc16Id at hChk
  rw [List.all_eq_true] at hChk
  funext r c
  let br : Fin 4 := ⟨r.val / 16, by omega⟩
  let tr : Fin 16 := ⟨r.val % 16, by omega⟩
  let bc : Fin 4 := ⟨c.val / 16, by omega⟩
  let tc : Fin 16 := ⟨c.val % 16, by omega⟩
  have hr : r = ⟨br.val * 16 + tr.val, by omega⟩ := Fin.ext (by dsimp [br, tr]; omega)
  have hc : c = ⟨bc.val * 16 + tc.val, by omega⟩ := Fin.ext (by dsimp [bc, tc]; omega)
  rw [hr, hc, hCirc br bc tr tc]
  let c0 : Fin 64 := ⟨bc.val * 16 + (tc.val + 16 - tr.val) % 16, by omega⟩
  have hRow := hChk br (List.mem_finRange br)
  rw [List.all_eq_true] at hRow
  have hCell := beq_iff_eq.mp (hRow c0 (List.mem_finRange c0))
  change M ⟨br.val * 16, by omega⟩ c0 = ((br.val * 16 + tr.val) == (bc.val * 16 + tc.val))
  rw [hCell]
  dsimp only [c0]
  have htr := tr.isLt
  have htc := tc.isLt
  by_cases hEq : br.val * 16 + tr.val = bc.val * 16 + tc.val
  · have hEq0 : br.val * 16 = bc.val * 16 + (tc.val + 16 - tr.val) % 16 := by omega
    rw [beq_iff_eq.mpr hEq0, beq_iff_eq.mpr hEq]
  · have hNe0 : br.val * 16 ≠ bc.val * 16 + (tc.val + 16 - tr.val) % 16 := by omega
    rw [beq_false_of_ne hNe0, beq_false_of_ne hEq]

private theorem cert_tc128_mul_right :
    checkBlockCirc16Id (binMatMul kTc128Hpar kTc128HparInv) = true :=
  @Eq.refl Bool true

private theorem cert_tc128_mul_left :
    checkBlockCirc16Id (binMatMul kTc128HparInv kTc128Hpar) = true :=
  @Eq.refl Bool true

private theorem cert_tc128_first_parity_row :
    packRow64Msb (fun c : Fin 64 =>
      sysPermutedG kTc128Hsys kTc128HparInv id ⟨0, by decide⟩ ⟨64 + c.val, by omega⟩) =
      0x0e69166bef4c0bc2#64 :=
  @Eq.refl (BitVec 64) 0x0e69166bef4c0bc2#64

private def checkParentSpecs16 : Bool :=
  (kLdpcParentSpecs.map LdpcParentSpec.graphId == List.range' 1 16) &&
  kLdpcParentSpecs.all (fun s =>
    decide (1 ≤ s.graphId ∧ s.graphId ≤ 16 ∧ 0 < s.u ∧ s.u ≤ s.k ∧ s.k < s.n ∧
            0 < s.scaleNum ∧ s.scaleNum < s.scaleDen ∧ s.maxOrder ≤ 3))

private theorem cert_parentSpecs16 : checkParentSpecs16 = true :=
  @Eq.refl Bool true

private def checkFreeDvSpecs6 : Bool :=
  (kLdpcFreeDvSpecs.map LdpcFreeDvSpec.profileId == List.range' 17 6) &&
  kLdpcFreeDvSpecs.all (fun f =>
    kLdpcParentSpecs.any (fun p =>
      decide (p.graphId = f.parentId ∧ 0 < f.u ∧ f.u ≤ f.sentSys ∧
              f.sentSys + f.fixedOnes = p.k ∧
              f.wireN = f.sentSys + (p.n - p.k))))

private theorem cert_freeDvSpecs6 : checkFreeDvSpecs6 = true :=
  @Eq.refl Bool true

/-- Theorem 54 (`ldpc_systematic_kernel`):
    1. **Permuted Systematic `GF(2)` Kernel Theorem:** For any `(k, m)`, `H_sys : BinMat m k`,
       invertible parity submatrix `(H_par, H_par_inv)` (`H_par * H_par_inv = I_m` and
       `H_par_inv * H_par = I_m`), and wire column bijection `(perm, permInv)` on `Fin (k + m)`,
       the generator `G = sysPermutedG H_sys H_par_inv permInv` has full rank `k`, `H` has full
       rank `m`, `G * H^T = 0`, encoding `u ↦ u * G` is injective, and `Im G = ker H`.
    2. **16 Parent Graphs & Compressed `TC128` Row Certificate:** All 16 parent specs (`IDs 1..16`)
       satisfy `0 < u <= k < n`, `0 < scaleNum < scaleDen`, `maxOrder <= 3`, and the pinned CCSDS
       `TC128` (`ID = 6`, `128, 64`) block-circulant parity inverse certificate satisfies
       `H_par * H_par_inv = I_64`, `H_par_inv * H_par = I_64`, `Im G = ker H`, and exact first
       parity row `0x0e69166bef4c0bc2`.
    3. **6 FreeDV Shortened Wire Profiles (`IDs 17..22`):** Every FreeDV profile links to a valid
       parent with `sentSys + fixedOnes = p.k` and `wireN = sentSys + (p.n - p.k)`, and fixed-ones
       restoration `freeDvRestoreOnes` is the exact two-sided inverse to `freeDvProjectEncode` on
       valid shortened wire pairs with unique shortened extension. -/
theorem ldpc_systematic_kernel :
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
           freeDvProjectEncode fixedOnes parityFn (fullSys.take sentSys) = (rxSys, rxPar)))) := by
  have hTcR : binMatMul kTc128Hpar kTc128HparInv = binMatId 64 :=
    blockCirc16_eq_id_of_check
      (blockCirc16_mul_eq tc128Hpar_blockCirc tc128HparInv_blockCirc)
      cert_tc128_mul_right
  have hTcL : binMatMul kTc128HparInv kTc128Hpar = binMatId 64 :=
    blockCirc16_eq_id_of_check
      (blockCirc16_mul_eq tc128HparInv_blockCirc tc128Hpar_blockCirc)
      cert_tc128_mul_left
  have hTcKer := (sysPermuted_kernel_props kTc128Hsys kTc128Hpar kTc128HparInv id id
    hTcR hTcL (fun _ => rfl) (fun _ => rfl)).2.2.2.2
  have hP16 := cert_parentSpecs16
  unfold checkParentSpecs16 at hP16
  rw [Bool.and_eq_true, beq_iff_eq, List.all_eq_true] at hP16
  have hF6 := cert_freeDvSpecs6
  unfold checkFreeDvSpecs6 at hF6
  rw [Bool.and_eq_true, beq_iff_eq, List.all_eq_true] at hF6
  refine ⟨fun H_sys H_par H_par_inv perm permInv hR hL hPL hPR =>
            sysPermuted_kernel_props H_sys H_par H_par_inv perm permInv hR hL hPL hPR,
          ⟨hP16.1, fun s hs => of_decide_eq_true (hP16.2 s hs),
           hTcR, hTcL, cert_tc128_first_parity_row, hTcKer⟩,
          ⟨hF6.1, ?_, ?_, ?_⟩⟩
  · intro f hf
    have hAny := hF6.2 f hf
    rw [List.any_eq_true] at hAny
    rcases hAny with ⟨p, hp, hDec⟩
    exact ⟨p, hp, of_decide_eq_true hDec⟩
  · intro sentSys fixedOnes parityFn sysPrefix hLen
    unfold freeDvProjectEncode freeDvRestoreOnes
    dsimp only
    refine ⟨rfl, ?_⟩
    rw [List.take_append_of_le_length (by omega), ← hLen, List.take_length]
  · intro sentSys fixedOnes parityFn rxSys rxPar
    constructor
    · rintro ⟨hLen, rfl⟩
      refine ⟨rxSys ++ List.replicate fixedOnes true, ?_, ?_, rfl, ?_⟩
      · rw [List.length_append, List.length_replicate, hLen]
      · rw [List.drop_append_of_le_length (by omega), ← hLen, List.drop_length, List.nil_append]
      · unfold freeDvProjectEncode
        rw [List.take_append_of_le_length (by omega), ← hLen, List.take_length]
    · rintro ⟨fullSys, hFullLen, hDrop, hRestEq, hProjEq⟩
      unfold freeDvRestoreOnes at hRestEq
      injection hRestEq with hSysEq hParEq
      have hRxLen : rxSys.length = sentSys := by
        have hL := congrArg List.length hSysEq
        rw [List.length_append, List.length_replicate, hFullLen] at hL
        omega
      exact ⟨hRxLen, hParEq.trans (congrArg parityFn hSysEq.symm)⟩

/-! ### 2. Layered Normalized Min-Sum Equivalence & Bounds (Theorem 55) -/

private theorem list_nonempty_min_eq {α : Type} (g : α → Nat) (j0 : α) (js : List α)
    (target : Nat)
    (hAttained : ∃ w ∈ j0 :: js, g w = target)
    (hLower : ∀ j ∈ j0 :: js, target ≤ g j) :
    js.foldl (fun best j => min best (g j)) (g j0) = target := by
  have hAux : ∀ (xs : List α) (acc : Nat),
      target ≤ acc →
      (∀ j ∈ xs, target ≤ g j) →
      (acc = target ∨ ∃ w ∈ xs, g w = target) →
      xs.foldl (fun best j => min best (g j)) acc = target := by
    intro xs
    induction xs with
    | nil =>
        intro acc _ _ hOr
        rcases hOr with hAcc | ⟨_, hIn, _⟩
        · exact hAcc
        · nomatch hIn
    | cons x xr ih =>
        intro acc hLeAcc hAll hOr
        simp only [List.foldl_cons]
        have hxGe : target ≤ g x := hAll x (by simp)
        have hMinGe : target ≤ min acc (g x) := by
          rw [Nat.min_def]; split <;> omega
        apply ih (min acc (g x)) hMinGe (fun j hj => hAll j (by simp [hj]))
        rcases hOr with rfl | ⟨w, hwMem, hwEq⟩
        · left
          rw [Nat.min_def]; split <;> omega
        · rcases List.mem_cons.mp hwMem with rfl | hwTail
          · left
            rw [hwEq, Nat.min_def]; split <;> omega
          · right
            exact ⟨w, hwTail, hwEq⟩
  apply hAux js (g j0) (hLower j0 (by simp)) (fun j hj => hLower j (by simp [hj]))
  rcases hAttained with ⟨w, hwMem, hwEq⟩
  rcases List.mem_cons.mp hwMem with rfl | hwTail
  · exact Or.inl hwEq
  · exact Or.inr ⟨w, hwTail, hwEq⟩

private theorem twoMin_scan_invariant {d : Nat} (hd : 2 ≤ d) (extrinsics : Fin d → Int) :
    let i0 : Fin d := ⟨0, by omega⟩
    let i1 : Fin d := ⟨1, by omega⟩
    let m0 := (extrinsics i0).natAbs
    let m1 := (extrinsics i1).natAbs
    let init : Nat × Fin d × Nat := if m0 ≤ m1 then (m0, i0, m1) else (m1, i1, m0)
    let scanRes : Nat × Fin d × Nat :=
      ((List.finRange d).drop 2).foldl
        (fun (a1, id1, a2) j =>
          let mj := (extrinsics j).natAbs
          if mj < a1 then (mj, j, a1)
          else if mj < a2 then (a1, id1, mj)
          else (a1, id1, a2))
        init
    scanRes.1 = (extrinsics scanRes.2.1).natAbs ∧
    (∀ j : Fin d, scanRes.1 ≤ (extrinsics j).natAbs) ∧
    (∃ j2 : Fin d, j2 ≠ scanRes.2.1 ∧ scanRes.2.2 = (extrinsics j2).natAbs) ∧
    (∀ j : Fin d, j ≠ scanRes.2.1 → scanRes.2.2 ≤ (extrinsics j).natAbs) := by
  intro i0 i1 m0 m1 init scanRes
  let stepFn : (Nat × Fin d × Nat) → Fin d → (Nat × Fin d × Nat) :=
    fun (a1, id1, a2) j =>
      let mj := (extrinsics j).natAbs
      if mj < a1 then (mj, j, a1)
      else if mj < a2 then (a1, id1, mj)
      else (a1, id1, a2)
  let Inv (seen : List (Fin d)) (st : Nat × Fin d × Nat) : Prop :=
    st.2.1 ∈ seen ∧
    st.1 = (extrinsics st.2.1).natAbs ∧
    (∀ j ∈ seen, st.1 ≤ (extrinsics j).natAbs) ∧
    (∃ j2 ∈ seen, j2 ≠ st.2.1 ∧ st.2.2 = (extrinsics j2).natAbs) ∧
    (∀ j ∈ seen, j ≠ st.2.1 → st.2.2 ≤ (extrinsics j).natAbs)
  have hStep : ∀ (seen : List (Fin d)) (jNew : Fin d) (st : Nat × Fin d × Nat),
      jNew ∉ seen → Inv seen st → Inv (seen ++ [jNew]) (stepFn st jNew) := by
    intro seen jNew ⟨a1, id1, a2⟩ hNotIn hInvOld
    dsimp only [Inv] at hInvOld
    rcases hInvOld with ⟨hIdMem, hA1Eq, hA1Min, ⟨j2, hj2Mem, hj2Ne, hA2Eq⟩, hA2Min⟩
    dsimp only [stepFn]
    let mj := (extrinsics jNew).natAbs
    have hMjDef : mj = (extrinsics jNew).natAbs := rfl
    change Inv (seen ++ [jNew])
      (if mj < a1 then (mj, jNew, a1) else if mj < a2 then (a1, id1, mj) else (a1, id1, a2))
    have hIdNeNew : id1 ≠ jNew := fun e => hNotIn (e ▸ hIdMem)
    by_cases hLt1 : mj < a1
    · simp only [hLt1, ↓reduceIte]
      dsimp only [Inv]
      refine ⟨by simp, hMjDef, ?_, ⟨id1, by simp [hIdMem], hIdNeNew, hA1Eq⟩, ?_⟩
      · intro x hx
        simp only [List.mem_append, List.mem_singleton] at hx
        rcases hx with hxOld | rfl
        · exact Nat.le_of_lt (Nat.lt_of_lt_of_le hLt1 (hA1Min x hxOld))
        · exact Nat.le_of_eq hMjDef
      · intro x hx hxNe
        simp only [List.mem_append, List.mem_singleton] at hx
        rcases hx with hxOld | rfl
        · exact hA1Min x hxOld
        · exact False.elim (hxNe rfl)
    · simp only [hLt1, ↓reduceIte]
      by_cases hLt2 : mj < a2
      · simp only [hLt2, ↓reduceIte]
        dsimp only [Inv]
        refine ⟨by simp [hIdMem], hA1Eq, ?_, ⟨jNew, by simp, hIdNeNew.symm, hMjDef⟩, ?_⟩
        · intro x hx
          simp only [List.mem_append, List.mem_singleton] at hx
          rcases hx with hxOld | rfl
          · exact hA1Min x hxOld
          · rw [← hMjDef]; omega
        · intro x hx hxNe
          simp only [List.mem_append, List.mem_singleton] at hx
          rcases hx with hxOld | rfl
          · exact Nat.le_of_lt (Nat.lt_of_lt_of_le hLt2 (hA2Min x hxOld hxNe))
          · exact Nat.le_of_eq hMjDef
      · simp only [hLt2, ↓reduceIte]
        dsimp only [Inv]
        refine ⟨by simp [hIdMem], hA1Eq, ?_, ⟨j2, by simp [hj2Mem], hj2Ne, hA2Eq⟩, ?_⟩
        · intro x hx
          simp only [List.mem_append, List.mem_singleton] at hx
          rcases hx with hxOld | rfl
          · exact hA1Min x hxOld
          · rw [← hMjDef]; omega
        · intro x hx hxNe
          simp only [List.mem_append, List.mem_singleton] at hx
          rcases hx with hxOld | rfl
          · exact hA2Min x hxOld hxNe
          · rw [← hMjDef]; omega
  have hFold : ∀ (rem seen : List (Fin d)) (st : Nat × Fin d × Nat),
      (seen ++ rem).Nodup → Inv seen st → Inv (seen ++ rem) (rem.foldl stepFn st) := by
    intro rem
    induction rem with
    | nil =>
        intro seen st _ hInv
        simpa using hInv
    | cons j jr ih =>
        intro seen st hNd hInv
        have hjNotIn : j ∉ seen := by
          intro hIn
          rw [List.nodup_append] at hNd
          exact hNd.2.2 j hIn j (by simp) rfl
        have hNext := hStep seen j st hjNotIn hInv
        have hAssoc : (seen ++ [j]) ++ jr = seen ++ (j :: jr) := by simp
        rw [List.foldl_cons, ← hAssoc]
        exact ih (seen ++ [j]) (stepFn st j) (hAssoc.symm ▸ hNd) hNext
  -- Verify take 2 of List.finRange d is [i0, i1]
  have hTake2 : (List.finRange d).take 2 = [i0, i1] := by
    rcases d with _ | _ | dRest
    · omega
    · omega
    · simp [List.finRange_succ, i0, i1]
  have hInitInv : Inv [i0, i1] init := by
    have hi01 : i0 ≠ i1 := by intro h; have hv := congrArg Fin.val h; dsimp [i0, i1] at hv; omega
    dsimp only [init]
    by_cases hLe : m0 ≤ m1
    · simp only [hLe, ↓reduceIte]
      refine ⟨by simp, rfl, ?_, ⟨i1, by simp, hi01.symm, rfl⟩, ?_⟩
      · intro j hj
        simp only [List.mem_cons, List.not_mem_nil, or_false] at hj
        rcases hj with rfl | rfl
        · exact Nat.le_refl _
        · exact hLe
      · intro j hj hjNe
        simp only [List.mem_cons, List.not_mem_nil, or_false] at hj
        rcases hj with rfl | rfl
        · exact False.elim (hjNe rfl)
        · exact Nat.le_refl _
    · simp only [hLe, ↓reduceIte]
      refine ⟨by simp, rfl, ?_, ⟨i0, by simp, hi01, rfl⟩, ?_⟩
      · intro j hj
        simp only [List.mem_cons, List.not_mem_nil, or_false] at hj
        rcases hj with rfl | rfl
        · dsimp only [m0, m1] at hLe ⊢; omega
        · exact Nat.le_refl _
      · intro j hj hjNe
        simp only [List.mem_cons, List.not_mem_nil, or_false] at hj
        rcases hj with rfl | rfl
        · exact Nat.le_refl _
        · exact False.elim (hjNe rfl)
  have hSplit : [i0, i1] ++ (List.finRange d).drop 2 = List.finRange d := by
    rw [← hTake2, List.take_append_drop]
  have hFinal := hFold ((List.finRange d).drop 2) [i0, i1] init
    (by rw [hSplit]; exact List.nodup_finRange d) hInitInv
  rw [hSplit] at hFinal
  dsimp only [Inv] at hFinal
  rcases hFinal with ⟨_, hM1, hAll1, ⟨j2, _, hj2Ne, hM2⟩, hAll2⟩
  exact ⟨hM1, fun j => hAll1 j (List.mem_finRange j), ⟨j2, hj2Ne, hM2⟩,
         fun j hj => hAll2 j (List.mem_finRange j) hj⟩

private theorem sumFinInt_replace {deg : Nat} (msgs : Fin deg → Int) (e : Fin deg) (newMsg : Int) :
    sumFinInt (fun j => if j == e then newMsg else msgs j) =
      sumFinInt msgs - msgs e + newMsg := by
  unfold sumFinInt
  have hAux : ∀ (xs : List (Fin deg)) (acc : Int),
      xs.Nodup →
      (if e ∈ xs then
         xs.foldl (fun a j => a + (if j == e then newMsg else msgs j)) acc =
           xs.foldl (fun a j => a + msgs j) acc - msgs e + newMsg
       else
         xs.foldl (fun a j => a + (if j == e then newMsg else msgs j)) acc =
           xs.foldl (fun a j => a + msgs j) acc) := by
    intro xs
    induction xs with
    | nil => intro acc _; simp
    | cons x xr ih =>
        intro acc hNd
        rw [List.nodup_cons] at hNd
        by_cases hxe : x = e
        · subst hxe
          have hNotIn : ¬(x ∈ xr) := hNd.1
          have hSub := ih (acc + newMsg) hNd.2
          have hSubOld : ∀ (ys : List (Fin deg)) (a1 a2 : Int),
              ys.foldl (fun a j => a + msgs j) a1 - a1 =
                ys.foldl (fun a j => a + msgs j) a2 - a2 := by
            intro ys
            induction ys with
            | nil => intro a1 a2; simp
            | cons y yr ihy =>
                intro a1 a2
                simp only [List.foldl_cons]
                have h1 := ihy (a1 + msgs y) (a2 + msgs y)
                omega
          simp only [List.mem_cons, true_or, ↓reduceIte, List.foldl_cons, beq_self_eq_true]
          simp only [hNotIn, ↓reduceIte] at hSub
          rw [hSub]
          have hShift := hSubOld xr (acc + newMsg) (acc + msgs x)
          omega
        · have hBne : (x == e) = false := beq_false_of_ne hxe
          have hMemIff : (e ∈ x :: xr) ↔ (e ∈ xr) := by
            simp [ Ne.symm hxe ]
          have hSub := ih (acc + msgs x) hNd.2
          by_cases hIn : e ∈ xr
          · have hInC : e ∈ x :: xr := List.mem_cons.mpr (Or.inr hIn)
            simp only [hInC, ↓reduceIte, List.foldl_cons, hBne, Bool.false_eq_true]
            simp only [hIn, ↓reduceIte] at hSub
            exact hSub
          · have hNotC : ¬(e ∈ x :: xr) := fun h => hIn ((List.mem_cons.mp h).resolve_left (Ne.symm hxe))
            simp only [hNotC, ↓reduceIte, List.foldl_cons, hBne, Bool.false_eq_true]
            simp only [hIn, ↓reduceIte] at hSub
            exact hSub
  have hMain := hAux (List.finRange deg) 0 (List.nodup_finRange deg)
  simp only [List.mem_finRange, ↓reduceIte] at hMain
  exact hMain

private theorem sumFinInt_bound {deg : Nat} (msgs : Fin deg → Int) (B : Nat)
    (hB : ∀ j : Fin deg, -Int.ofNat B ≤ msgs j ∧ msgs j ≤ Int.ofNat B) :
    -(Int.ofNat B * Int.ofNat deg) ≤ sumFinInt msgs ∧
    sumFinInt msgs ≤ Int.ofNat B * Int.ofNat deg := by
  unfold sumFinInt
  have hAux : ∀ (xs : List (Fin deg)) (acc : Int),
      xs.foldl (fun a j => a + msgs j) acc - acc ≤ Int.ofNat B * Int.ofNat xs.length ∧
      -(Int.ofNat B * Int.ofNat xs.length) ≤ xs.foldl (fun a j => a + msgs j) acc - acc := by
    intro xs
    induction xs with
    | nil => intro acc; simp
    | cons x xr ih =>
        intro acc
        simp only [List.foldl_cons, List.length_cons]
        rcases ih (acc + msgs x) with ⟨hUp, hLo⟩
        rcases hB x with ⟨hxLo, hxHi⟩
        have hMul : Int.ofNat B * Int.ofNat (xr.length + 1) =
            Int.ofNat B * Int.ofNat xr.length + Int.ofNat B := by
          simp only [Int.ofNat_eq_natCast]
          have : ((xr.length + 1 : Nat) : Int) = (xr.length : Int) + 1 := by omega
          rw [this, Int.mul_add, Int.mul_one]
        rw [hMul]
        omega
  rcases hAux (List.finRange deg) 0 with ⟨hUp, hLo⟩
  rw [List.length_finRange] at hUp hLo
  omega

private theorem llrBitDisagree_eq_hardBit (ell : Int) (b : Bool) :
    llrBitDisagree ell b = if b != llrHardBit ell then Int.ofNat ell.natAbs else 0 := by
  unfold llrBitDisagree llrHardBit
  cases b <;> by_cases hlt : ell < 0 <;> by_cases hgt : ell > 0 <;>
    simp [hlt, hgt] <;> omega

private theorem bool_dual_init_term (b h y : Bool) (mag : Nat) :
    (if xor b h then 0 else (if h != y then mag else 0)) +
      (if xor b h then (if h == y then mag else 0) else 0) =
    (if b != y then mag else 0) := by
  cases b <;> cases h <;> cases y <;> simp

private theorem nat_foldl_add_shift {α : Type} (f : α → Nat) (xs : List α) (init : Nat) :
    xs.foldl (fun acc x => acc + f x) init = init + xs.foldl (fun acc x => acc + f x) 0 := by
  induction xs generalizing init with
  | nil => simp
  | cons x xr ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [ih (init + f x), ih (f x)]
    omega

private theorem int_foldl_add_shift {α : Type} (f : α → Int) (xs : List α) (init : Int) :
    xs.foldl (fun acc x => acc + f x) init = init + xs.foldl (fun acc x => acc + f x) 0 := by
  induction xs generalizing init with
  | nil => simp
  | cons x xr ih =>
    simp only [List.foldl_cons, Int.zero_add]
    rw [ih (init + f x), ih (f x)]
    omega

private theorem int_ofNat_sumFinNat {n : Nat} (f : Fin n → Nat) :
    Int.ofNat (sumFinNat f) = (List.finRange n).foldl (fun acc j => acc + Int.ofNat (f j)) 0 := by
  unfold sumFinNat
  have hAux : ∀ (xs : List (Fin n)),
      Int.ofNat (xs.foldl (fun acc j => acc + f j) 0) =
        xs.foldl (fun acc j => acc + Int.ofNat (f j)) 0 := by
    intro xs
    induction xs with
    | nil => rfl
    | cons x xr ih =>
      simp only [List.foldl_cons, Nat.zero_add, Int.zero_add]
      rw [nat_foldl_add_shift f xr (f x), int_foldl_add_shift (fun j => Int.ofNat (f j)) xr (Int.ofNat (f x))]
      simp only [Int.ofNat_eq_natCast] at ih ⊢
      rw [Int.natCast_add, ih]
  exact hAux (List.finRange n)

private theorem foldl_sum_le_nat {α : Type} (f g : α → Nat) (xs : List α)
    (hle : ∀ x : α, f x ≤ g x) :
    xs.foldl (fun acc x => acc + f x) 0 ≤ xs.foldl (fun acc x => acc + g x) 0 := by
  induction xs with
  | nil => exact Nat.le_refl 0
  | cons x xr ih =>
    simp only [List.foldl_cons, Nat.zero_add]
    rw [nat_foldl_add_shift f xr (f x), nat_foldl_add_shift g xr (g x)]
    exact Nat.add_le_add (hle x) ih

private theorem sumFinNat_drop_at {n : Nat} (fNew fOld : Fin n → Nat) (p : Fin n) (α : Nat)
    (hAll : ∀ j : Fin n, fNew j ≤ fOld j)
    (hAt : fNew p + α ≤ fOld p) :
    α + sumFinNat fNew ≤ sumFinNat fOld := by
  unfold sumFinNat
  have hAux : ∀ (xs : List (Fin n)), p ∈ xs →
      α + xs.foldl (fun acc j => acc + fNew j) 0 ≤ xs.foldl (fun acc j => acc + fOld j) 0 := by
    intro xs
    induction xs with
    | nil => intro hm; nomatch hm
    | cons x xr ih =>
      intro hm
      simp only [List.foldl_cons, Nat.zero_add]
      rw [nat_foldl_add_shift fNew xr (fNew x), nat_foldl_add_shift fOld xr (fOld x)]
      rcases List.mem_cons.mp hm with rfl | hIn
      · have hRest := foldl_sum_le_nat fNew fOld xr hAll
        omega
      · have hRest := ih hIn
        have hx := hAll x
        omega
  exact hAux (List.finRange n) (List.mem_finRange p)

private theorem binRowListXor_dot {m n : Nat} (H : BinMat m n) (v : Fin n → Bool) :
    ∀ rows : List (Fin m),
      binDot (binRowListXor H rows) v =
        rows.foldl (fun acc r => xor acc (binDot (fun j => H r j) v)) false
  | [] => by
      change binDot (fun _ => false) v = false
      exact binDot_zero_left v
  | r :: rs => by
      have hEqRow : binRowListXor H (r :: rs) =
          (fun j => xor (H r j) (binRowListXor H rs j)) := by
        funext j
        unfold binRowListXor
        simp only [List.foldl_cons, Bool.false_xor]
        exact foldl_xor_init (fun r' => H r' j) rs (H r j)
      rw [hEqRow, binDot_xor_left, binRowListXor_dot H v rs]
      simp only [List.foldl_cons, Bool.false_xor]
      exact (foldl_xor_init (fun r' => binDot (fun j => H r' j) v) rs
        (binDot (fun j => H r j) v)).symm

private theorem clampSymInt_127_spec (y : Int) :
    (-127 ≤ clampSymInt 127 y ∧ clampSymInt 127 y ≤ 127) ∧
    ((-127 ≤ y ∧ y ≤ 127) → clampSymInt 127 y = y) := by
  unfold clampSymInt
  simp only [Int.ofNat_eq_natCast]
  constructor
  · split
    · omega
    · split <;> omega
  · intro _
    split
    · omega
    · split <;> omega

/-- CSR Dual Parity-Check Reweighting & Finite Row-XOR Closure (`Rank 1 + 17b + BC-P1-04`,
    folded into `Theorem 55`, `src/ldpc/engine.cpp:377-637`):
    1. Initial error/clean remainders around `cHat` decompose `llrDisagreeVec llrs c'` exactly.
    2. `GF(2)` parity checks are closed under 2-row (`r1 ⊕ r2`), 3-row (`r1 ⊕ r2 ⊕ r3`), and
       arbitrary finite row-list (`binRowListXor H rows`) XOR combinations on any codeword `c`.
    3. For any codewords `cHat, c'` (`d = c' ⊕ cHat`), 1-row, 2-row, 3-row, finite-list XORs,
       shortened-coordinate masks `S && txMask`, and shortened-masked 3-row cancellation checks
       `S3 = (H r1 && txMask) ⊕ (H r2 && txMask) ⊕ (H r3 && txMask)` (`srows[ra] ^ srows[rb] ^ srows[rc]`)
       all satisfy `binDot · d = false` and directly preserve the global codeword disagreement
       lower bound `Int.ofNat (dualFloor + α) ≤ llrDisagreeVec llrs c'`. -/
theorem dual_check_reweighting_lb :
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
            (ldpcDualStepClean S e α cleanRem) d) ≤ llrDisagreeVec llrs c'))) := by
  intro m n H llrs cHat c'
  dsimp only
  let d : Fin n → Bool := fun j => xor (c' j) (cHat j)
  have hSingleStep :
      ∀ (S : Fin n → Bool) (e : Fin n) (dualFloor α : Nat) (errRem cleanRem : Fin n → Nat),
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
            (ldpcDualStepClean S e α cleanRem) d) ≤ llrDisagreeVec llrs c') := by
    intro S e dualFloor α errRem cleanRem hSe hEven _hUniqueErr hAlphaErr hAlphaClean
    have hPartner : d e = true → ∃ v : Fin n, S v = true ∧ v ≠ e ∧ d v = true := by
      intro hde
      cases hFind : (List.finRange n).find? (fun v => S v && (v != e) && d v) with
      | some v =>
        have hPred := List.find?_some hFind
        simp only [Bool.and_eq_true, bne_iff_ne] at hPred
        exact ⟨v, hPred.1.1, hPred.1.2, hPred.2⟩
      | none =>
        have hNone := List.find?_eq_none.mp hFind
        unfold binDot at hEven
        rw [foldl_xor_extract (fun j => S j && d j) e (List.finRange n)
              (List.nodup_finRange n) (List.mem_finRange e)] at hEven
        have hRestZero :
            ((List.finRange n).filter (fun a => a != e)).foldl
              (fun acc a => xor acc (S a && d a)) false = false := by
          apply foldl_xor_zero
          intro v hvMem
          rcases List.mem_filter.mp hvMem with ⟨hvIn, hvNeB⟩
          have hNot := hNone v hvIn
          cases hSv : S v <;> cases hdv : d v
          · rfl
          · rfl
          · rfl
          · exfalso
            apply hNot
            simp [hSv, hvNeB, hdv]
        rw [hRestZero, hSe, hde] at hEven
        nomatch hEven
    let fOld : Fin n → Nat :=
      fun j => (if d j then 0 else errRem j) + (if d j then cleanRem j else 0)
    let fNew : Fin n → Nat :=
      fun j => (if d j then 0 else ldpcDualStepErr e α errRem j) +
               (if d j then ldpcDualStepClean S e α cleanRem j else 0)
    have hPointLe : ∀ j : Fin n, fNew j ≤ fOld j := by
      intro j
      dsimp only [fNew, fOld, ldpcDualStepErr, ldpcDualStepClean]
      apply Nat.add_le_add
      · cases d j
        · by_cases hje : j == e <;> simp [hje, Nat.sub_le]
        · exact Nat.le_refl _
      · cases d j
        · exact Nat.le_refl _
        · by_cases hSj : (S j && (j != e)) <;> simp [hSj, Nat.sub_le]
    have hPotStep :
        ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
          (ldpcDualStepClean S e α cleanRem) d ≤
        ldpcDualPotential dualFloor errRem cleanRem d := by
      unfold ldpcDualPotential
      change (dualFloor + α) + sumFinNat fNew ≤ dualFloor + sumFinNat fOld
      cases hde : d e
      · have hAtE : fNew e + α ≤ fOld e := by
          dsimp only [fNew, fOld, ldpcDualStepErr, ldpcDualStepClean]
          simp only [hde, Bool.false_eq_true, ↓reduceIte, beq_self_eq_true, Nat.add_zero]
          omega
        have hDrop := sumFinNat_drop_at fNew fOld e α hPointLe hAtE
        omega
      · rcases hPartner hde with ⟨v, hSv, hvNe, hdv⟩
        have hAtV : fNew v + α ≤ fOld v := by
          dsimp only [fNew, fOld, ldpcDualStepErr, ldpcDualStepClean]
          have hvBne : (v != e) = true := bne_iff_ne.mpr hvNe
          simp only [hdv, ↓reduceIte, hSv, hvBne, Bool.true_and, Nat.zero_add]
          have hCl := hAlphaClean v hSv hvNe
          omega
        have hDrop := sumFinNat_drop_at fNew fOld v α hPointLe hAtV
        omega
    refine ⟨hPartner, hPotStep, ?_⟩
    intro hPrevLb
    have hFlLe : dualFloor + α ≤
        ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
          (ldpcDualStepClean S e α cleanRem) d := by
      unfold ldpcDualPotential
      exact Nat.le_add_right _ _
    have h1 : Int.ofNat (dualFloor + α) ≤
        Int.ofNat (ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
          (ldpcDualStepClean S e α cleanRem) d) := Int.ofNat_le.mpr hFlLe
    have h2 : Int.ofNat (ldpcDualPotential (dualFloor + α) (ldpcDualStepErr e α errRem)
          (ldpcDualStepClean S e α cleanRem) d) ≤
        Int.ofNat (ldpcDualPotential dualFloor errRem cleanRem d) := Int.ofNat_le.mpr hPotStep
    exact ⟨Int.le_trans h1 (Int.le_trans h2 hPrevLb), Int.le_trans h2 hPrevLb⟩
  have hRowClosure : ∀ (v : Fin n → Bool),
      (∀ r1 r2 : Fin m,
        binDot (fun j => H r1 j) v = false →
        binDot (fun j => H r2 j) v = false →
        binDot (fun j => xor (H r1 j) (H r2 j)) v = false) ∧
      (∀ r1 r2 r3 : Fin m,
        binDot (fun j => H r1 j) v = false →
        binDot (fun j => H r2 j) v = false →
        binDot (fun j => H r3 j) v = false →
        binDot (fun j => xor (xor (H r1 j) (H r2 j)) (H r3 j)) v = false) ∧
      (∀ rows : List (Fin m),
        (∀ r ∈ rows, binDot (fun j => H r j) v = false) →
        binDot (binRowListXor H rows) v = false) := by
    intro v
    refine ⟨?_, ?_, ?_⟩
    · intro r1 r2 h1 h2
      rw [binDot_xor_left, h1, h2]
      rfl
    · intro r1 r2 r3 h1 h2 h3
      rw [binDot_xor_left, binDot_xor_left, h1, h2, h3]
      rfl
    · intro rows hAllRows
      rw [binRowListXor_dot]
      exact foldl_xor_zero (fun r => binDot (fun j => H r j) v) rows hAllRows
  refine ⟨?_, hRowClosure, ?_, hSingleStep⟩
  · -- (a) Initial exact decomposition
    unfold ldpcDualPotential llrDisagreeVec
    rw [Nat.zero_add, int_ofNat_sumFinNat]
    have hTerm : ∀ j : Fin n,
        Int.ofNat ((if d j then 0 else ldpcDualInitErr llrs cHat j) +
                   (if d j then ldpcDualInitClean llrs cHat j else 0)) =
          llrBitDisagree (llrs j) (c' j) := by
      intro j
      unfold ldpcDualInitErr ldpcDualInitClean
      have hBool := bool_dual_init_term (c' j) (cHat j) (llrHardBit (llrs j)) (llrs j).natAbs
      change Int.ofNat ((if xor (c' j) (cHat j) then 0 else
                           if cHat j != llrHardBit (llrs j) then (llrs j).natAbs else 0) +
                        (if xor (c' j) (cHat j) then
                           if cHat j == llrHardBit (llrs j) then (llrs j).natAbs else 0 else 0)) = _
      rw [hBool, llrBitDisagree_eq_hardBit]
      cases (c' j != llrHardBit (llrs j)) <;> rfl
    have hCongr : ∀ (xs : List (Fin n)) (init : Int),
        xs.foldl (fun acc j =>
          acc + Int.ofNat ((if d j then 0 else ldpcDualInitErr llrs cHat j) +
                           (if d j then ldpcDualInitClean llrs cHat j else 0))) init =
        xs.foldl (fun acc j => acc + llrBitDisagree (llrs j) (c' j)) init := by
      intro xs
      induction xs with
      | nil => intro _; rfl
      | cons x xr ih =>
        intro init
        simp only [List.foldl_cons, hTerm x]
        exact ih _
    exact hCongr (List.finRange n) 0
  · -- (c) 1-row, 2-row, 3-row, finite-list XORs, shortened mask, & 3-row cancelled dual step
    intro hHat hC'
    have hRow : ∀ r : Fin m, binDot (fun j => H r j) d = false := by
      intro r
      have h1 : binDot (fun j => H r j) c' = false := congrFun hC' r
      have h2 : binDot (fun j => H r j) cHat = false := congrFun hHat r
      dsimp only [d]
      rw [binDot_xor_right, h1, h2]
      rfl
    rcases hRowClosure d with ⟨h2Row, h3Row, hListRow⟩
    have hMask : ∀ (S txMask : Fin n → Bool),
        binDot S d = false →
        (∀ j : Fin n, txMask j = false → c' j = cHat j) →
        binDot (fun j => S j && txMask j) d = false := by
      intro S txMask hSd hPin
      unfold binDot at hSd ⊢
      have hCongr :
          (List.finRange n).foldl (fun acc j => xor acc ((S j && txMask j) && d j)) false =
            (List.finRange n).foldl (fun acc j => xor acc (S j && d j)) false := by
        apply foldl_xor_congr
        intro j _
        cases htx : txMask j
        · have hEqC : c' j = cHat j := hPin j htx
          have hd0 : d j = false := by
            dsimp only [d]
            rw [hEqC]
            cases cHat j <;> rfl
          rw [hd0]
          simp
        · simp
      rw [hCongr]
      exact hSd
    refine ⟨hRow,
            fun r1 r2 => h2Row r1 r2 (hRow r1) (hRow r2),
            fun r1 r2 r3 => h3Row r1 r2 r3 (hRow r1) (hRow r2) (hRow r3),
            fun rows => hListRow rows (fun r _ => hRow r),
            hMask,
            ?_⟩
    intro r1 r2 r3 txMask hPin
    let S3 : Fin n → Bool :=
      fun j => xor (xor (H r1 j && txMask j) (H r2 j && txMask j)) (H r3 j && txMask j)
    have hS3Fact : S3 = (fun j => (xor (xor (H r1 j) (H r2 j)) (H r3 j)) && txMask j) := by
      funext j
      dsimp only [S3]
      cases H r1 j <;> cases H r2 j <;> cases H r3 j <;> cases txMask j <;> rfl
    have hDotS3 : binDot S3 d = false := by
      rw [hS3Fact]
      exact hMask (fun j => xor (xor (H r1 j) (H r2 j)) (H r3 j)) txMask
        (h3Row r1 r2 r3 (hRow r1) (hRow r2) (hRow r3)) hPin
    refine ⟨hDotS3, ?_⟩
    intro e dualFloor α errRem cleanRem hS3e hUniqErr hAlphaErr hAlphaClean hPrevLb
    exact (hSingleStep S3 e dualFloor α errRem cleanRem
      hS3e hDotS3 hUniqErr hAlphaErr hAlphaClean).2.2 hPrevLb

private theorem minSumTwoMinEdge_bounded127 {d : Nat} (hd : 2 ≤ d)
    (scaleNum scaleDen : Nat) (extrinsics : Fin d → Int) (edge : Fin d)
    (hScaleLe : scaleNum ≤ scaleDen)
    (hDenPos : 0 < scaleDen)
    (hExtBnd : ∀ j : Fin d, -127 ≤ extrinsics j ∧ extrinsics j ≤ 127) :
    -127 ≤ minSumTwoMinEdge scaleNum scaleDen extrinsics edge ∧
    minSumTwoMinEdge scaleNum scaleDen extrinsics edge ≤ 127 := by
  have hScan := twoMin_scan_invariant hd extrinsics
  dsimp only at hScan
  unfold minSumTwoMinEdge
  simp only [hd, ↓reduceDIte]
  let i0 : Fin d := ⟨0, by omega⟩
  let i1 : Fin d := ⟨1, by omega⟩
  let init : Nat × Fin d × Nat :=
    if (extrinsics i0).natAbs ≤ (extrinsics i1).natAbs then
      ((extrinsics i0).natAbs, i0, (extrinsics i1).natAbs)
    else
      ((extrinsics i1).natAbs, i1, (extrinsics i0).natAbs)
  rcases hEqScan : ((List.finRange d).drop 2).foldl
    (fun (a1, id1, a2) j =>
      let mj := (extrinsics j).natAbs
      if mj < a1 then (mj, j, a1)
      else if mj < a2 then (a1, id1, mj)
      else (a1, id1, a2)) init with ⟨min1, idx1, min2⟩
  rw [hEqScan] at hScan ⊢
  dsimp only at hScan ⊢
  rcases hScan with ⟨hM1Eq, _, ⟨j2, _, hM2Eq⟩, _⟩
  have hNatAbs127 : ∀ j : Fin d, (extrinsics j).natAbs ≤ 127 := by
    intro j; rcases hExtBnd j with ⟨h1, h2⟩; omega
  have hMinOther127 : (if edge == idx1 then min2 else min1) ≤ 127 := by
    split
    · rw [hM2Eq]; exact hNatAbs127 j2
    · rw [hM1Eq]; exact hNatAbs127 idx1
  let minOther := if edge == idx1 then min2 else min1
  have hProdLe : scaleNum * minOther ≤ scaleDen * 127 :=
    Nat.le_trans (Nat.mul_le_mul_left scaleNum hMinOther127)
                 (Nat.mul_le_mul_right 127 hScaleLe)
  have hMagLe : (scaleNum * (if edge == idx1 then min2 else min1)) / scaleDen ≤ 127 := by
    change (scaleNum * minOther) / scaleDen ≤ 127
    have h1 := Nat.div_le_div_right (c := scaleDen) hProdLe
    have h2 : (scaleDen * 127) / scaleDen = 127 := by
      rw [Nat.mul_comm]; exact Nat.mul_div_left 127 hDenPos
    omega
  generalize (scaleNum * (if edge == idx1 then min2 else min1)) / scaleDen = mag at hMagLe ⊢
  simp only [Int.ofNat_eq_natCast]
  split
  · omega
  · split <;> omega

/-- Theorem 55 (`minsum_layer_bounded`):
    1. **Two-Minimum Equivalence Including Ties:** `minSumTwoMinEdge = minSumExplicitEdge`.
    2. **Clamp-for-Min-Only `int8` Extrinsic Bound (`+-127`, `src/ldpc/kernels_common.hpp:105-128`):**
       For **arbitrary unclamped** incoming `diffs` (including `-16,384`-pinned shortened variables),
       `minSumClampedLayerEdge` clamps solely for the min/sign scan and emits check-to-variable
       messages in `[-127, 127]`, agreeing with `minSumTwoMinEdge` when `diffs` already lie in `[-127, 127]`.
    3. **Production `int16` Variable-Total & `row_scratch` Safety (`BC-P1-04`, `kernels_common.hpp:67-131`):**
       Unclamped updates `diff = total - msgs e` and `total' = diff + newMsg` preserve exact algebraic
       sum conservation `total' = chLlr + sumFinInt msgs'`, stay within `[-18416, 2159]` (or `[-18416, 18416]`
       symmetrically) for `deg <= 16`, within `[-23242, 6985]` at `deg <= 54` (exact max column degree across
       all 16 Bobcat/DATAC parent graphs), and never overflow signed `int16` (`[-32768, 32767]`) up to `deg <= 129`.
    4. **Finite 2-Row / 3-Row / List-Row Dual Parity Closure & Reweighting LB (`dual_check_reweighting_lb`).** -/
theorem minsum_layer_bounded :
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
            (ldpcDualStepClean S e α cleanRem) d) ≤ llrDisagreeVec llrs c'))) := by
  refine ⟨?_, ?_, ?_, @dual_check_reweighting_lb⟩
  · intro d hd scaleNum scaleDen extrinsics edge
    have hScan := twoMin_scan_invariant hd extrinsics
    dsimp only at hScan
    unfold minSumTwoMinEdge minSumExplicitEdge
    simp only [hd, ↓reduceDIte]
    let i0 : Fin d := ⟨0, by omega⟩
    let i1 : Fin d := ⟨1, by omega⟩
    let init : Nat × Fin d × Nat :=
      if (extrinsics i0).natAbs ≤ (extrinsics i1).natAbs then
        ((extrinsics i0).natAbs, i0, (extrinsics i1).natAbs)
      else
        ((extrinsics i1).natAbs, i1, (extrinsics i0).natAbs)
    rcases hEqScan : ((List.finRange d).drop 2).foldl
      (fun (a1, id1, a2) j =>
        let mj := (extrinsics j).natAbs
        if mj < a1 then (mj, j, a1)
        else if mj < a2 then (a1, id1, mj)
        else (a1, id1, a2)) init with ⟨min1, idx1, min2⟩
    rw [hEqScan] at hScan ⊢
    dsimp only at hScan ⊢
    rcases hScan with ⟨hM1Eq, hM1Min, ⟨j2, hj2Ne, hM2Eq⟩, hM2Min⟩
    let others := (List.finRange d).filter (fun j => j != edge)
    have hOtherWitness : ∃ w : Fin d, w ∈ others := by
      by_cases h0 : i0 = edge
      · refine ⟨i1, ?_⟩
        dsimp only [others]
        rw [List.mem_filter]
        refine ⟨List.mem_finRange i1, bne_iff_ne.mpr ?_⟩
        intro h1
        have hv : (0 : Nat) = 1 := congrArg Fin.val (h0.trans h1.symm)
        omega
      · exact ⟨i0, List.mem_filter.mpr ⟨List.mem_finRange i0, bne_iff_ne.mpr h0⟩⟩
    cases hOthers : others with
    | nil =>
        rcases hOtherWitness with ⟨w, hw⟩
        rw [hOthers] at hw
        nomatch hw
    | cons j0 js =>
        have hOthers' : (List.finRange d).filter (fun j => j != edge) = j0 :: js := hOthers
        rw [hOthers']
        dsimp only
        have hSignEq :
            xor ((List.finRange d).foldl (fun s j => xor s (minSumNegSign (extrinsics j))) false)
                (minSumNegSign (extrinsics edge)) =
            (j0 :: js).foldl (fun s j => xor s (minSumNegSign (extrinsics j))) false := by
          rw [foldl_xor_extract (fun j => minSumNegSign (extrinsics j)) edge (List.finRange d)
                (List.nodup_finRange d) (List.mem_finRange edge)]
          change xor (xor (minSumNegSign (extrinsics edge))
                          (others.foldl (fun s j => xor s (minSumNegSign (extrinsics j))) false))
                     (minSumNegSign (extrinsics edge)) = _
          rw [hOthers]
          cases minSumNegSign (extrinsics edge) <;>
            cases (j0 :: js).foldl (fun s j => xor s (minSumNegSign (extrinsics j))) false <;> rfl
        have hMinEq :
            (if edge == idx1 then min2 else min1) =
            js.foldl (fun best j => min best (extrinsics j).natAbs) (extrinsics j0).natAbs := by
          symm
          by_cases hEdge : edge == idx1
          · simp only [hEdge, ↓reduceIte]
            have hEdgeEq : edge = idx1 := beq_iff_eq.mp hEdge
            apply list_nonempty_min_eq (fun j => (extrinsics j).natAbs) j0 js min2
            · refine ⟨j2, ?_, hM2Eq.symm⟩
              rw [← hOthers, List.mem_filter, bne_iff_ne, hEdgeEq]
              exact ⟨List.mem_finRange j2, hj2Ne⟩
            · intro j hj
              rw [← hOthers, List.mem_filter, bne_iff_ne, hEdgeEq] at hj
              exact hM2Min j hj.2
          · simp only [hEdge, Bool.false_eq_true, ↓reduceIte]
            have hIdxNe : idx1 ≠ edge := fun e => hEdge (beq_iff_eq.mpr e.symm)
            apply list_nonempty_min_eq (fun j => (extrinsics j).natAbs) j0 js min1
            · refine ⟨idx1, ?_, hM1Eq.symm⟩
              rw [← hOthers, List.mem_filter, bne_iff_ne]
              exact ⟨List.mem_finRange idx1, hIdxNe⟩
            · intro j _
              exact hM1Min j
        rw [hMinEq, hSignEq]
  · intro d hd scaleNum scaleDen diffs edge hScaleLe hDenPos
    have hClampedBnd :
        -127 ≤ minSumClampedLayerEdge scaleNum scaleDen diffs edge ∧
        minSumClampedLayerEdge scaleNum scaleDen diffs edge ≤ 127 := by
      unfold minSumClampedLayerEdge
      exact minSumTwoMinEdge_bounded127 hd scaleNum scaleDen
        (fun j => clampSymInt 127 (diffs j)) edge hScaleLe hDenPos
        (fun j => (clampSymInt_127_spec (diffs j)).1)
    refine ⟨hClampedBnd, ?_⟩
    intro hDiffBnd
    have hEqClamped : (fun j => clampSymInt 127 (diffs j)) = diffs := by
      funext j
      exact (clampSymInt_127_spec (diffs j)).2 (hDiffBnd j)
    have hEdgeEq :
        minSumClampedLayerEdge scaleNum scaleDen diffs edge =
          minSumTwoMinEdge scaleNum scaleDen diffs edge := by
      unfold minSumClampedLayerEdge
      rw [hEqClamped]
    exact ⟨hEdgeEq, hEdgeEq ▸ hClampedBnd.1, hEdgeEq ▸ hClampedBnd.2⟩
  · intro deg chLlr msgs e newMsg hMsgs hNew
    dsimp only
    have hRepNew := sumFinInt_replace msgs e newMsg
    have hRepZero := sumFinInt_replace msgs e 0
    have hUpdBnd : ∀ j : Fin deg,
        -Int.ofNat 127 ≤ (if j == e then newMsg else msgs j) ∧
        (if j == e then newMsg else msgs j) ≤ Int.ofNat 127 := by
      intro j
      simp only [Int.ofNat_eq_natCast]
      by_cases hje : j == e
      · simp [hje, hNew.1, hNew.2]
      · simp [hje, (hMsgs j).1, (hMsgs j).2]
    have hZeroBnd : ∀ j : Fin deg,
        -Int.ofNat 127 ≤ (if j == e then (0 : Int) else msgs j) ∧
        (if j == e then (0 : Int) else msgs j) ≤ Int.ofNat 127 := by
      intro j
      simp only [Int.ofNat_eq_natCast]
      by_cases hje : j == e
      · simp [hje]
      · simp [hje, (hMsgs j).1, (hMsgs j).2]
    rcases sumFinInt_bound (fun j => if j == e then newMsg else msgs j) 127 hUpdBnd with
      ⟨hLoNew, hHiNew⟩
    rcases sumFinInt_bound (fun j => if j == e then (0 : Int) else msgs j) 127 hZeroBnd with
      ⟨hLoZero, hHiZero⟩
    simp only [Int.ofNat_eq_natCast] at hLoNew hHiNew hLoZero hHiZero ⊢
    refine ⟨by omega, by omega, by omega, ?_, ?_⟩
    · intro hPin
      rcases hPin with rfl | ⟨hChLo, hChHi⟩
      · refine ⟨fun _ => ⟨by omega, by omega, by omega, by omega⟩,
                fun _ => ⟨by omega, by omega, by omega, by omega⟩,
                fun _ => ⟨by omega, by omega, by omega, by omega⟩⟩
      · refine ⟨fun _ => ⟨by omega, by omega, by omega, by omega⟩,
                fun _ => ⟨by omega, by omega, by omega, by omega⟩,
                fun _ => ⟨by omega, by omega, by omega, by omega⟩⟩
    · rintro ⟨hChLo, hChHi⟩
      exact ⟨fun _ => ⟨by omega, by omega⟩,
             fun _ => ⟨by omega, by omega, by omega, by omega⟩⟩

/-! ### 3. QRN Bounded, Odd, Monotone & Blanked Transform (Theorem 56) -/

private theorem rneDivNat_step_le (n den : Nat) (hDen : 0 < den) :
    rneDivNat n den ≤ rneDivNat (n + 1) den := by
  have hDenNe0 : (den == 0) = false := beq_false_of_ne (by omega)
  unfold rneDivNat
  simp only [hDenNe0, Bool.false_eq_true, ↓reduceIte]
  let q := n / den
  let r := n % den
  have hDivMod : den * q + r = n := Nat.div_add_mod n den
  have hrLt : r < den := Nat.mod_lt n hDen
  by_cases hWrap : r + 1 < den
  · have hQ1 : (n + 1) / den = q := by
      have hn1 : n + 1 = (r + 1) + den * q := by omega
      rw [hn1, Nat.add_mul_div_left _ _ hDen, Nat.div_eq_of_lt hWrap, Nat.zero_add]
    have hR1 : (n + 1) % den = r + 1 := by
      have hn1 : n + 1 = (r + 1) + den * q := by omega
      rw [hn1, Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt hWrap]
    change (if 2 * r > den then q + 1
            else if 2 * r < den then q
            else if q % 2 == 1 then q + 1 else q) ≤
           (let q1 := (n + 1) / den; let r1 := (n + 1) % den
            if 2 * r1 > den then q1 + 1
            else if 2 * r1 < den then q1
            else if q1 % 2 == 1 then q1 + 1 else q1)
    dsimp only
    rw [hQ1, hR1]
    split <;> split <;> try omega
    all_goals (try (split <;> try omega))
    all_goals (try (split <;> try omega))
    all_goals (try (split <;> try omega))
  · have hrEq : r + 1 = den := by omega
    have hQ1 : (n + 1) / den = q + 1 := by
      have hn1 : n + 1 = den * (q + 1) := by rw [Nat.mul_add, Nat.mul_one]; omega
      rw [hn1, Nat.mul_comm, Nat.mul_div_left _ hDen]
    have hR1 : (n + 1) % den = 0 := by
      have hn1 : n + 1 = den * (q + 1) := by rw [Nat.mul_add, Nat.mul_one]; omega
      rw [hn1, Nat.mul_mod_right]
    change (if 2 * r > den then q + 1
            else if 2 * r < den then q
            else if q % 2 == 1 then q + 1 else q) ≤
           (let q1 := (n + 1) / den; let r1 := (n + 1) % den
            if 2 * r1 > den then q1 + 1
            else if 2 * r1 < den then q1
            else if q1 % 2 == 1 then q1 + 1 else q1)
    dsimp only
    rw [hQ1, hR1]
    have hZeroLt : 2 * 0 < den := by omega
    have hNotZeroGt : ¬(2 * 0 > den) := by omega
    simp only [hNotZeroGt, hZeroLt, ↓reduceIte]
    split <;> try omega
    split <;> try omega
    split <;> omega

private theorem rneDivNat_mono {a b den : Nat} (hDen : 0 < den) (hab : a ≤ b) :
    rneDivNat a den ≤ rneDivNat b den := by
  have hDiff : ∀ (k : Nat), rneDivNat a den ≤ rneDivNat (a + k) den := by
    intro k
    induction k with
    | zero => exact Nat.le_refl _
    | succ k ih =>
        exact Nat.le_trans ih (rneDivNat_step_le (a + k) den hDen)
  have hEq : a + (b - a) = b := by omega
  rw [← hEq]
  exact hDiff (b - a)

private theorem clampSymInt_neg (a : Nat) (y : Int) :
    clampSymInt a (-y) = -(clampSymInt a y) := by
  unfold clampSymInt
  simp only [Int.ofNat_eq_natCast]
  split <;> split <;> try omega
  all_goals (try (split <;> omega))

private theorem clampSymInt_mono (a : Nat) {y1 y2 : Int} (h : y1 ≤ y2) :
    clampSymInt a y1 ≤ clampSymInt a y2 := by
  unfold clampSymInt
  simp only [Int.ofNat_eq_natCast]
  split <;> split <;> try omega
  all_goals (try (split <;> omega))

private theorem min_mono_right_local (C x y : Nat) (h : x ≤ y) :
    min C x ≤ min C y := by
  rw [Nat.min_def, Nat.min_def]
  split <;> split <;> omega

theorem qrnPilotScaleQ20_pos (pilots : Nat) : 0 < qrnPilotScaleQ20 pilots := by
  unfold qrnPilotScaleQ20
  split <;> decide

/-- Theorem 56 (`qrn_bounded_odd_monotone`):
    For pilot count `pilots : Nat` and fixed `vFloor vNom rMed : Nat` with `0 < vFloor`:
    0. **Positive Finite-Sample Scale:** `0 < qrnPilotScaleQ20 pilots`.
    1. **Blanking:** Whenever `4 * qrnVarianceFromMedian pilots vFloor rMed > 81 * vNom`, `qrnToneLlr` is
       identically zero on all `y : Int`.
    2. **Magnitude Bound:** Every tone LLR lies in `[-4096, 4096]`.
    3. **Odd Symmetry:** `qrnToneLlr pilots vFloor vNom rMed (-y) = -(qrnToneLlr pilots vFloor vNom rMed y)`.
    4. **Monotone Nondecreasing:** `y1 <= y2 → qrnToneLlr pilots vFloor vNom rMed y1 <= qrnToneLlr pilots vFloor vNom rMed y2`. -/
theorem qrn_bounded_odd_monotone (pilots vFloor vNom rMed : Nat) (hFloorPos : 0 < vFloor) :
    let v := qrnVarianceFromMedian pilots vFloor rMed
    let f := qrnToneLlr pilots vFloor vNom rMed
    0 < qrnPilotScaleQ20 pilots ∧
    (4 * v > 81 * vNom → ∀ y : Int, f y = 0) ∧
    (∀ y : Int, -4096 ≤ f y ∧ f y ≤ 4096) ∧
    (∀ y : Int, f (-y) = -(f y)) ∧
    (∀ y1 y2 : Int, y1 ≤ y2 → f y1 ≤ f y2) := by
  intro v f
  have hScalePos : 0 < qrnPilotScaleQ20 pilots := qrnPilotScaleQ20_pos pilots
  have hvPos : 0 < v := by
    dsimp only [v, qrnVarianceFromMedian]
    rw [Nat.min_def, Nat.max_def]
    split <;> split <;> omega
  have hDenPos : 0 < 512 * v := by omega
  have hBlank : 4 * v > 81 * vNom → ∀ y : Int, f y = 0 := by
    intro hGt y
    dsimp only [f, qrnToneLlr]
    change (if 4 * v > 81 * vNom then 0 else _) = 0
    simp [hGt]
  have hBound : ∀ y : Int, -4096 ≤ f y ∧ f y ≤ 4096 := by
    intro y
    dsimp only [f, qrnToneLlr]
    simp only [Int.ofNat_eq_natCast]
    split
    · omega
    · split
      · omega
      · have hMinLe : min 4096 (rneDivNat ((clampSymInt (4096 + 3 * Nat.sqrt v) y).natAbs * 1549082005) (512 * v)) ≤ 4096 :=
          Nat.min_le_left _ _
        split
        · omega
        · split <;> omega
  have hOdd : ∀ y : Int, f (-y) = -(f y) := by
    intro y
    dsimp only [f, qrnToneLlr]
    change (if 4 * v > 81 * vNom then 0 else _) = -(if 4 * v > 81 * vNom then 0 else _)
    by_cases hB : 4 * v > 81 * vNom
    · simp [hB]
    · simp only [hB, ↓reduceIte]
      let a := 4096 + 3 * Nat.sqrt v
      change (let yClip := clampSymInt a (-y); _) = -(let yClip := clampSymInt a y; _)
      rw [clampSymInt_neg a y]
      generalize clampSymInt a y = c
      dsimp only
      by_cases hc0 : c = 0
      · subst hc0; simp
      · have hNegNe0 : (-c == 0) = false := beq_false_of_ne (by omega)
        have hcNe0 : (c == 0) = false := beq_false_of_ne hc0
        simp only [hNegNe0, hcNe0, Bool.false_eq_true, ↓reduceIte, Int.natAbs_neg]
        generalize min 4096 (rneDivNat (c.natAbs * 1549082005) (512 * v)) = sc
        by_cases hsc0 : sc == 0
        · simp [hsc0]
        · simp only [hsc0, Bool.false_eq_true, ↓reduceIte]
          by_cases hNeg : c < 0
          · have hPos : ¬(-c < 0) := by omega
            simp only [hNeg, hPos, ↓reduceIte]
            omega
          · have hNeg2 : -c < 0 := by omega
            simp only [hNeg, hNeg2, ↓reduceIte]
  refine ⟨hScalePos, hBlank, hBound, hOdd, ?_⟩
  intro y1 y2 hy
  dsimp only [f, qrnToneLlr]
  change (if 4 * v > 81 * vNom then 0 else _) ≤ (if 4 * v > 81 * vNom then 0 else _)
  by_cases hB : 4 * v > 81 * vNom
  · simp [hB]
  · simp only [hB, ↓reduceIte]
    let a := 4096 + 3 * Nat.sqrt v
    let core (c : Int) : Int :=
      if c == 0 then 0
      else
        let sc := min 4096 (rneDivNat (c.natAbs * 1549082005) (512 * v))
        if sc == 0 then 0
        else if c < 0 then -Int.ofNat sc else Int.ofNat sc
    change core (clampSymInt a y1) ≤ core (clampSymInt a y2)
    have hCoreOdd : ∀ c : Int, core (-c) = -(core c) := by
      intro c
      dsimp only [core]
      by_cases hc0 : c = 0
      · subst hc0; simp
      · have h1 : (-c == 0) = false := beq_false_of_ne (by omega)
        have h2 : (c == 0) = false := beq_false_of_ne hc0
        simp only [h1, h2, Bool.false_eq_true, ↓reduceIte, Int.natAbs_neg]
        split
        · omega
        · by_cases hlt : c < 0
          · have hgt : ¬(-c < 0) := by omega
            simp only [hlt, hgt, ↓reduceIte]; omega
          · have hlt2 : -c < 0 := by omega
            simp only [hlt, hlt2, ↓reduceIte]
    have hCoreNonneg : ∀ c : Int, 0 ≤ c → 0 ≤ core c := by
      intro c hc
      dsimp only [core]
      simp only [Int.ofNat_eq_natCast]
      split
      · omega
      · split
        · omega
        · have hNotNeg : ¬(c < 0) := by omega
          simp only [hNotNeg, ↓reduceIte]; omega
    have hCoreMonoNonneg : ∀ c1 c2 : Int, 0 ≤ c1 → c1 ≤ c2 → core c1 ≤ core c2 := by
      intro c1 c2 hc1 h12
      have hAbsLe : c1.natAbs ≤ c2.natAbs := by omega
      have hRneLe : rneDivNat (c1.natAbs * 1549082005) (512 * v) ≤
          rneDivNat (c2.natAbs * 1549082005) (512 * v) :=
        rneDivNat_mono hDenPos (Nat.mul_le_mul_right 1549082005 hAbsLe)
      have hScLe : min 4096 (rneDivNat (c1.natAbs * 1549082005) (512 * v)) ≤
          min 4096 (rneDivNat (c2.natAbs * 1549082005) (512 * v)) :=
        min_mono_right_local 4096 _ _ hRneLe
      dsimp only [core]
      by_cases hc10 : c1 == 0
      · simp only [hc10, ↓reduceIte]
        exact hCoreNonneg c2 (by omega)
      · have hc2Ne0 : (c2 == 0) = false := beq_false_of_ne (by
          have : c1 ≠ 0 := fun e => hc10 (beq_iff_eq.mpr e)
          omega)
        have hNot1 : ¬(c1 < 0) := by omega
        have hNot2 : ¬(c2 < 0) := by omega
        simp only [hc10, hc2Ne0, Bool.false_eq_true, ↓reduceIte, hNot1, hNot2]
        have hScMono : ∀ {sc1 sc2 : Nat}, sc1 ≤ sc2 →
            (if sc1 == 0 then (0 : Int) else Int.ofNat sc1) ≤
            (if sc2 == 0 then (0 : Int) else Int.ofNat sc2) := by
          intro sc1 sc2 hLe
          cases sc1 <;> cases sc2 <;> simp [Int.ofNat_eq_natCast] at hLe ⊢ <;> omega
        exact hScMono hScLe
    have hcLe : clampSymInt a y1 ≤ clampSymInt a y2 := clampSymInt_mono a hy
    generalize clampSymInt a y1 = c1 at hcLe ⊢
    generalize clampSymInt a y2 = c2 at hcLe ⊢
    by_cases h1 : 0 ≤ c1
    · exact hCoreMonoNonneg c1 c2 h1 hcLe
    · by_cases h2 : 0 ≤ c2
      · have hNeg1 : core c1 ≤ 0 := by
          have hPosNeg1 : 0 ≤ core (-c1) := hCoreNonneg (-c1) (by omega)
          rw [hCoreOdd c1] at hPosNeg1
          omega
        have hPos2 : 0 ≤ core c2 := hCoreNonneg c2 h2
        omega
      · have hPosMono := hCoreMonoNonneg (-c2) (-c1) (by omega) (by omega)
        rw [hCoreOdd c2, hCoreOdd c1] at hPosMono
        omega

/-! ### 4. VARA QC-LDPC Lower-Bidiagonal Parity Uniqueness (Theorem 57) -/

/-- Theorem 57 (`qc_systematic_unique`):
    1. **Zero Syndrome:** For every circulant lift `Z`, shift table `shifts`, and systematic input
       `u : Fin 8 → Nat → Bool`, `varaEncodeParity shifts Z u` annihilates all `24` check-block rows.
    2. **Unique Parity Solution:** For `0 < Z`, any parity assignment `p'` annihilating all `24`
       check-block rows on `0 <= t < Z` agrees pointwise with `varaEncodeParity shifts Z u` on
       `0 <= t < Z`. -/
theorem qc_systematic_unique (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u : Fin 8 → Nat → Bool) :
    (∀ (r : Fin 24) (t : Nat),
      varaCheckSyndrome shifts Z u (varaEncodeParity shifts Z u) r t = false) ∧
    (0 < Z →
      ∀ p' : Fin 24 → Nat → Bool,
        (∀ (r : Fin 24) (t : Nat), t < Z → varaCheckSyndrome shifts Z u p' r t = false) →
        ∀ (r : Fin 24) (t : Nat), t < Z → p' r t = varaEncodeParity shifts Z u r t) := by
  constructor
  · intro ⟨rv, hrv⟩ t
    cases rv with
    | zero =>
        unfold varaCheckSyndrome varaEncodeParity
        dsimp only
        unfold varaEncodeParityAux
        have hFin0 : (⟨0, by decide⟩ : Fin 24) = ⟨0, hrv⟩ := rfl
        simp only [Nat.mod_mod, hFin0, Bool.false_xor, Bool.xor_self]
    | succ rPrev =>
        have hPrev : rPrev < 24 := by omega
        unfold varaCheckSyndrome varaEncodeParity
        simp only [hPrev, ↓reduceDIte]
        conv => lhs; arg 1; arg 2; unfold varaEncodeParityAux
        simp only [hrv, ↓reduceDIte, Nat.mod_mod]
        cases varaEncodeParityAux shifts Z u rPrev (t % Z) <;>
          cases varaSysRowXor shifts Z u ⟨rPrev + 1, hrv⟩ (t % Z) <;> rfl
  · intro _ p' hSyn0 r t ht
    have hMod : t % Z = t := Nat.mod_eq_of_lt ht
    have hInd : ∀ (rv : Nat) (hrv : rv < 24),
        p' ⟨rv, hrv⟩ t = varaEncodeParityAux shifts Z u rv (t % Z) := by
      intro rv
      induction rv with
      | zero =>
          intro h0
          have hs := hSyn0 ⟨0, h0⟩ t ht
          unfold varaCheckSyndrome at hs
          dsimp only at hs
          rw [hMod, Bool.false_xor] at hs
          unfold varaEncodeParityAux
          have hFin0 : (⟨0, by decide⟩ : Fin 24) = ⟨0, h0⟩ := rfl
          rw [hMod, Nat.mod_eq_of_lt ht, hFin0]
          exact (bool_xor_eq_false_iff _ _).mp hs
      | succ rPrev ih =>
          intro hSucc
          have hPrev : rPrev < 24 := by omega
          have hs := hSyn0 ⟨rPrev + 1, hSucc⟩ t ht
          unfold varaCheckSyndrome at hs
          simp only [hPrev, ↓reduceDIte] at hs
          rw [hMod, ih hPrev, hMod] at hs
          rw [hMod]
          unfold varaEncodeParityAux
          simp only [hSucc, ↓reduceDIte, hMod]
          exact bool_xor_solve_mid _ _ _ hs
    exact hInd r.val r.isLt

/-! ### 5. VARA QC-LDPC Lifts: Zero length-four loops, `p[7]` Weight-3 Columns & RV0 Distance (Theorem 58) -/

private def varaRowEdges (r : Fin 24) : List (Nat × Nat) :=
  let (d0, d1, d2) := varaSysOffsets (r.val / 8)
  let (s0, s1, s2) := kVaraQcShifts r
  let sys := [((r.val + d0) % 8, s0), ((r.val + d1) % 8, s1), ((r.val + d2) % 8, s2)]
  let par := if 0 < r.val then [(8 + r.val, 0), (8 + r.val - 1, 0)] else [(8 + r.val, 0)]
  sys ++ par

private theorem add_mod_of_ge_lt (a Z : Nat) (hGe : Z ≤ a) (hLt : a < 2 * Z) :
    a % Z = a - Z := by
  have h : a = (a - Z) + Z * 1 := by omega
  conv => lhs; rw [h]
  rw [Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt (by omega)]

private def checkVaraLiftZProps : Bool :=
  (List.finRange 5).all (fun i => decide (0 < kVaraLiftZ i ∧ 16 ∣ kVaraLiftZ i))

private theorem cert_varaLiftZProps : checkVaraLiftZProps = true :=
  @Eq.refl Bool true

private theorem varaLiftZ_props (i : Fin 5) : 0 < kVaraLiftZ i ∧ 16 ∣ kVaraLiftZ i := by
  have h := cert_varaLiftZProps
  unfold checkVaraLiftZProps at h
  rw [List.all_eq_true] at h
  exact of_decide_eq_true (h i (List.mem_finRange i))

private theorem varaCheckIncidence_iff_edge {Z : Nat} (_hZ : 0 < Z)
    (r : Fin 24) (t : Fin Z) (v : Fin (32 * Z)) :
    varaCheckIncidence kVaraQcShifts Z r t v = true ↔
      ∃ s : Nat, (v.val / Z, s) ∈ varaRowEdges r ∧ v.val % Z = (t.val + s) % Z := by
  unfold varaCheckIncidence varaRowEdges
  dsimp only
  have htMod : (t.val + 0) % Z = t.val := by rw [Nat.add_zero]; exact Nat.mod_eq_of_lt t.isLt
  by_cases hSys : v.val / Z < 8
  · simp only [hSys, ↓reduceIte]
    rcases kVaraQcShifts r with ⟨s0, s1, s2⟩
    rcases varaSysOffsets (r.val / 8) with ⟨d0, d1, d2⟩
    dsimp only
    constructor
    · intro hOr
      simp only [Bool.or_eq_true, Bool.and_eq_true, beq_iff_eq] at hOr
      rcases hOr with ((⟨hb, ho⟩ | ⟨hb, ho⟩) | ⟨hb, ho⟩)
      · exact ⟨s0, by simp [hb], ho⟩
      · exact ⟨s1, by simp [hb], ho⟩
      · exact ⟨s2, by simp [hb], ho⟩
    · rintro ⟨s, hMem, hOff⟩
      rw [List.mem_append] at hMem
      rcases hMem with hInSys | hInPar
      · simp only [List.mem_cons, List.not_mem_nil, or_false, Prod.mk.injEq] at hInSys
        simp only [Bool.or_eq_true, Bool.and_eq_true, beq_iff_eq]
        rcases hInSys with ⟨hb, rfl⟩ | ⟨hb, rfl⟩ | ⟨hb, rfl⟩
        · exact Or.inl (Or.inl ⟨hb, hOff⟩)
        · exact Or.inl (Or.inr ⟨hb, hOff⟩)
        · exact Or.inr ⟨hb, hOff⟩
      · exfalso
        by_cases hr0 : 0 < r.val
        · simp only [hr0, ↓reduceIte, List.mem_cons, List.not_mem_nil, or_false, Prod.mk.injEq] at hInPar
          rcases hInPar with ⟨hb, _⟩ | ⟨hb, _⟩ <;> omega
        · simp only [hr0, ↓reduceIte, List.mem_singleton, Prod.mk.injEq] at hInPar
          omega
  · simp only [hSys, ↓reduceIte]
    rcases kVaraQcShifts r with ⟨s0, s1, s2⟩
    rcases varaSysOffsets (r.val / 8) with ⟨d0, d1, d2⟩
    dsimp only
    constructor
    · intro hOr
      simp only [Bool.or_eq_true, Bool.and_eq_true, beq_iff_eq, decide_eq_true_eq] at hOr
      rcases hOr with ⟨hp, ho⟩ | ⟨⟨hr0, hp⟩, ho⟩
      · have hBlkEq : v.val / Z = 8 + r.val := by omega
        refine ⟨0, List.mem_append.mpr (Or.inr ?_), by rw [htMod]; exact ho⟩
        by_cases hrPos : 0 < r.val <;> simp [hrPos, hBlkEq]
      · have hBlkEq : v.val / Z = 8 + r.val - 1 := by omega
        refine ⟨0, List.mem_append.mpr (Or.inr ?_), by rw [htMod]; exact ho⟩
        simp [hr0, hBlkEq]
    · rintro ⟨s, hMem, hOff⟩
      rw [List.mem_append] at hMem
      rcases hMem with hInSys | hInPar
      · exfalso
        simp only [List.mem_cons, List.not_mem_nil, or_false, Prod.mk.injEq] at hInSys
        rcases hInSys with ⟨hb, _⟩ | ⟨hb, _⟩ | ⟨hb, _⟩ <;> omega
      · simp only [Bool.or_eq_true, Bool.and_eq_true, beq_iff_eq, decide_eq_true_eq]
        by_cases hr0 : 0 < r.val
        · simp only [hr0, ↓reduceIte, List.mem_cons, List.not_mem_nil, or_false, Prod.mk.injEq] at hInPar
          rcases hInPar with ⟨hb, rfl⟩ | ⟨hb, rfl⟩
          · rw [htMod] at hOff
            exact Or.inl ⟨by omega, hOff⟩
          · rw [htMod] at hOff
            exact Or.inr ⟨⟨hr0, by omega⟩, hOff⟩
        · simp only [hr0, ↓reduceIte, List.mem_singleton, Prod.mk.injEq] at hInPar
          rcases hInPar with ⟨hb, rfl⟩
          rw [htMod] at hOff
          exact Or.inl ⟨by omega, hOff⟩

private def listDistinctNat : List Nat → Bool
  | [] => true
  | x :: xs => !(xs.contains x) && listDistinctNat xs

private theorem listDistinctNat_nodup :
    ∀ {xs : List Nat}, listDistinctNat xs = true → xs.Nodup
  | [], _ => List.Pairwise.nil
  | x :: xs, h => by
      simp only [listDistinctNat, Bool.and_eq_true, Bool.not_eq_true'] at h
      rw [List.nodup_cons]
      refine ⟨?_, listDistinctNat_nodup h.2⟩
      intro hIn
      have hc : xs.contains x = true := List.contains_iff_mem.mpr hIn
      rw [h.1] at hc
      nomatch hc

private def checkRowEdgesDistinctBlks : Bool :=
  (List.finRange 24).all (fun r => listDistinctNat ((varaRowEdges r).map Prod.fst))

private theorem cert_rowEdgesDistinctBlks : checkRowEdgesDistinctBlks = true :=
  @Eq.refl Bool true

private theorem varaRowEdges_unique_shift (r : Fin 24) {blk s1 s2 : Nat}
    (h1 : (blk, s1) ∈ varaRowEdges r) (h2 : (blk, s2) ∈ varaRowEdges r) :
    s1 = s2 := by
  have hAll := cert_rowEdgesDistinctBlks
  unfold checkRowEdgesDistinctBlks at hAll
  rw [List.all_eq_true] at hAll
  have hNd := listDistinctNat_nodup (hAll r (List.mem_finRange r))
  generalize varaRowEdges r = es at h1 h2 hNd
  induction es with
  | nil => nomatch h1
  | cons e er ih =>
      simp only [List.map_cons, List.nodup_cons, List.mem_map] at hNd
      rcases List.mem_cons.mp h1 with rfl | h1Tail
      · rcases List.mem_cons.mp h2 with hEq | h2Tail
        · exact (Prod.mk.inj hEq).2.symm
        · exfalso; exact hNd.1 ⟨(blk, s2), h2Tail, rfl⟩
      · rcases List.mem_cons.mp h2 with rfl | h2Tail
        · exfalso; exact hNd.1 ⟨(blk, s1), h1Tail, rfl⟩
        · exact ih h1Tail h2Tail hNd.2

private def checkNo4LoopsMod16 : Bool :=
  (List.finRange 24).all (fun r1 =>
    (List.finRange 24).all (fun r2 =>
      if r1 == r2 then true
      else
        (varaRowEdges r1).all (fun (cA, s1A) =>
          (varaRowEdges r2).all (fun (cA2, s2A) =>
            if cA != cA2 then true
            else
              (varaRowEdges r1).all (fun (cB, s1B) =>
                (varaRowEdges r2).all (fun (cB2, s2B) =>
                  if cB != cB2 || cA == cB then true
                  else ((s1A + s2B) % 16 != (s1B + s2A) % 16)))))))

private theorem cert_no4LoopsMod16 : checkNo4LoopsMod16 = true :=
  @Eq.refl Bool true

private theorem vara_no_four_cycles_all_lifts (i : Fin 5) :
    let Z := kVaraLiftZ i
    ∀ (r1 r2 : Fin 24) (t1 t2 : Fin Z) (vertex_1 vertex_2 : Fin (32 * Z)),
      (r1 ≠ r2 ∨ t1 ≠ t2) →
      vertex_1 ≠ vertex_2 →
      varaCheckIncidence kVaraQcShifts Z r1 t1 vertex_1 = true →
      varaCheckIncidence kVaraQcShifts Z r1 t1 vertex_2 = true →
      varaCheckIncidence kVaraQcShifts Z r2 t2 vertex_1 = true →
      varaCheckIncidence kVaraQcShifts Z r2 t2 vertex_2 = false := by
  intro Z r1 r2 t1 t2 vertex_1 vertex_2 hChkNe hVarNe h11 h12 h21
  have hZProps : 0 < Z ∧ 16 ∣ Z := varaLiftZ_props i
  apply Classical.byContradiction
  intro hNotFalse
  have h22 : varaCheckIncidence kVaraQcShifts Z r2 t2 vertex_2 = true := by
    cases h : varaCheckIncidence kVaraQcShifts Z r2 t2 vertex_2
    · exact False.elim (hNotFalse h)
    · rfl
  rcases (varaCheckIncidence_iff_edge hZProps.1 r1 t1 vertex_1).mp h11 with ⟨s1A, hE1A, hO1A⟩
  rcases (varaCheckIncidence_iff_edge hZProps.1 r1 t1 vertex_2).mp h12 with ⟨s1B, hE1B, hO1B⟩
  rcases (varaCheckIncidence_iff_edge hZProps.1 r2 t2 vertex_1).mp h21 with ⟨s2A, hE2A, hO2A⟩
  rcases (varaCheckIncidence_iff_edge hZProps.1 r2 t2 vertex_2).mp h22 with ⟨s2B, hE2B, hO2B⟩
  -- Distinct blocks: vertex_1.val / Z ≠ vertex_2.val / Z
  have hBlkNe : vertex_1.val / Z ≠ vertex_2.val / Z := by
    intro hBlkEq
    have hsEq : s1A = s1B := varaRowEdges_unique_shift r1 hE1A (hBlkEq ▸ hE1B)
    have hModEq : vertex_1.val % Z = vertex_2.val % Z := by rw [hO1A, hsEq, ← hO1B]
    have hValEq : vertex_1.val = vertex_2.val := by
      have d1 := (Nat.div_add_mod vertex_1.val Z).symm
      have d2 := (Nat.div_add_mod vertex_2.val Z).symm
      rw [hBlkEq, hModEq] at d1
      exact d1.trans d2.symm
    exact hVarNe (Fin.ext hValEq)
  -- Distinct row blocks: r1 ≠ r2
  have hrNe : r1 ≠ r2 := by
    intro hrEq
    subst hrEq
    have hsA : s1A = s2A := varaRowEdges_unique_shift r1 hE1A hE2A
    subst hsA
    have hEqModZ : (t1.val + s1A) % Z = (t2.val + s1A) % Z := hO1A.symm.trans hO2A
    have htEq : t1 = t2 := by
      apply Fin.ext
      have ht1 := t1.isLt
      have ht2 := t2.isLt
      have hAdd1 : (t1.val + s1A % Z) % Z = (t2.val + s1A % Z) % Z := by
        rw [Nat.add_mod_mod, hEqModZ, ← Nat.add_mod_mod]
      have hsLt : s1A % Z < Z := Nat.mod_lt _ hZProps.1
      by_cases hc1 : t1.val + s1A % Z < Z <;> by_cases hc2 : t2.val + s1A % Z < Z
      · rw [Nat.mod_eq_of_lt hc1, Nat.mod_eq_of_lt hc2] at hAdd1; omega
      · rw [Nat.mod_eq_of_lt hc1, add_mod_of_ge_lt (t2.val + s1A % Z) Z (by omega) (by omega)] at hAdd1; omega
      · rw [add_mod_of_ge_lt (t1.val + s1A % Z) Z (by omega) (by omega), Nat.mod_eq_of_lt hc2] at hAdd1; omega
      · rw [add_mod_of_ge_lt (t1.val + s1A % Z) Z (by omega) (by omega),
            add_mod_of_ge_lt (t2.val + s1A % Z) Z (by omega) (by omega)] at hAdd1; omega
    rcases hChkNe with hR | hT
    · exact hR rfl
    · exact hT htEq
  -- Reduce congruences modulo 16
  have hMod16A : (t1.val + s1A) % 16 = (t2.val + s2A) % 16 := by
    rw [← Nat.mod_mod_of_dvd (t1.val + s1A) hZProps.2,
        ← Nat.mod_mod_of_dvd (t2.val + s2A) hZProps.2,
        ← hO1A, hO2A]
  have hMod16B : (t1.val + s1B) % 16 = (t2.val + s2B) % 16 := by
    rw [← Nat.mod_mod_of_dvd (t1.val + s1B) hZProps.2,
        ← Nat.mod_mod_of_dvd (t2.val + s2B) hZProps.2,
        ← hO1B, hO2B]
  have hDiffEq16 : (s1A + s2B) % 16 = (s1B + s2A) % 16 := by
    have hSum1 : ((t1.val + s1A) % 16 + (t2.val + s2B) % 16) % 16 =
                 ((t2.val + s2A) % 16 + (t1.val + s1B) % 16) % 16 := by
      rw [hMod16A, hMod16B, Nat.add_comm]
    rw [← Nat.add_mod, ← Nat.add_mod] at hSum1
    have hR1 : (t1.val + s1A) + (t2.val + s2B) = (s1A + s2B) + (t1.val + t2.val) := by omega
    have hR2 : (t2.val + s2A) + (t1.val + s1B) = (s1B + s2A) + (t1.val + t2.val) := by omega
    rw [hR1, hR2] at hSum1
    have hK := Nat.add_mod (s1A + s2B) (t1.val + t2.val) 16
    have hK2 := Nat.add_mod (s1B + s2A) (t1.val + t2.val) 16
    rw [hK, hK2] at hSum1
    omega
  -- Contradict cert_no4LoopsMod16
  have hCert := cert_no4LoopsMod16
  unfold checkNo4LoopsMod16 at hCert
  rw [List.all_eq_true] at hCert
  have h1 := hCert r1 (List.mem_finRange r1)
  rw [List.all_eq_true] at h1
  have h2 := h1 r2 (List.mem_finRange r2)
  have hrBne : (r1 == r2) = false := beq_false_of_ne hrNe
  simp only [hrBne, Bool.false_eq_true, ↓reduceIte] at h2
  rw [List.all_eq_true] at h2
  have h3 := h2 (vertex_1.val / Z, s1A) hE1A
  rw [List.all_eq_true] at h3
  have h4 := h3 (vertex_1.val / Z, s2A) hE2A
  dsimp only at h4
  simp only [bne_self_eq_false, Bool.false_eq_true, ↓reduceIte] at h4
  rw [List.all_eq_true] at h4
  have h5 := h4 (vertex_2.val / Z, s1B) hE1B
  rw [List.all_eq_true] at h5
  have h6 := h5 (vertex_2.val / Z, s2B) hE2B
  dsimp only at h6
  have hBlkBeq : (vertex_1.val / Z == vertex_2.val / Z) = false := beq_false_of_ne hBlkNe
  simp only [bne_self_eq_false, hBlkBeq, Bool.false_or, Bool.false_eq_true, ↓reduceIte,
             bne_iff_ne] at h6
  exact h6 hDiffEq16

/-! ### 5b. `p[7]` Linearity, Weight-3 Distinct Columns & Punctured Distance `>= 4` -/

private def varaSysZero : Fin 8 → Nat → Bool := fun _ _ => false

private def varaSysXor (u1 u2 : Fin 8 → Nat → Bool) : Fin 8 → Nat → Bool :=
  fun b s => xor (u1 b s) (u2 b s)

private theorem varaSysRowXor_zero (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (r : Fin 24) (t : Nat) :
    varaSysRowXor shifts Z varaSysZero r t = false := by
  unfold varaSysRowXor varaSysZero
  rcases varaSysOffsets (r.val / 8) with ⟨_, _, _⟩
  rcases shifts r with ⟨_, _, _⟩
  rfl

private theorem varaEncodeParityAux_zero (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat) :
    ∀ (rv : Nat) (t : Nat), varaEncodeParityAux shifts Z varaSysZero rv t = false
  | 0, t => by unfold varaEncodeParityAux; exact varaSysRowXor_zero _ _ _ _
  | rv + 1, t => by
      unfold varaEncodeParityAux
      by_cases h : rv + 1 < 24
      · simp only [h, ↓reduceDIte, varaEncodeParityAux_zero shifts Z rv (t % Z),
                   varaSysRowXor_zero, Bool.xor_self]
      · simp [h]

private theorem varaSysRowXor_xor (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u1 u2 : Fin 8 → Nat → Bool) (r : Fin 24) (t : Nat) :
    varaSysRowXor shifts Z (varaSysXor u1 u2) r t =
      xor (varaSysRowXor shifts Z u1 r t) (varaSysRowXor shifts Z u2 r t) := by
  unfold varaSysRowXor varaSysXor
  rcases varaSysOffsets (r.val / 8) with ⟨d0, d1, d2⟩
  rcases shifts r with ⟨s0, s1, s2⟩
  dsimp only
  cases u1 ⟨(r.val + d0) % 8, _⟩ ((t + s0) % Z) <;>
    cases u2 ⟨(r.val + d0) % 8, _⟩ ((t + s0) % Z) <;>
    cases u1 ⟨(r.val + d1) % 8, _⟩ ((t + s1) % Z) <;>
    cases u2 ⟨(r.val + d1) % 8, _⟩ ((t + s1) % Z) <;>
    cases u1 ⟨(r.val + d2) % 8, _⟩ ((t + s2) % Z) <;>
    cases u2 ⟨(r.val + d2) % 8, _⟩ ((t + s2) % Z) <;> rfl

private theorem varaEncodeParityAux_xor (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u1 u2 : Fin 8 → Nat → Bool) :
    ∀ (rv : Nat) (t : Nat),
      varaEncodeParityAux shifts Z (varaSysXor u1 u2) rv t =
        xor (varaEncodeParityAux shifts Z u1 rv t) (varaEncodeParityAux shifts Z u2 rv t)
  | 0, t => by
      unfold varaEncodeParityAux
      exact varaSysRowXor_xor _ _ _ _ _ _
  | rv + 1, t => by
      unfold varaEncodeParityAux
      by_cases h : rv + 1 < 24
      · simp only [h, ↓reduceDIte, varaEncodeParityAux_xor shifts Z u1 u2 rv (t % Z),
                   varaSysRowXor_xor]
        cases varaEncodeParityAux shifts Z u1 rv (t % Z) <;>
          cases varaEncodeParityAux shifts Z u2 rv (t % Z) <;>
          cases varaSysRowXor shifts Z u1 ⟨rv + 1, h⟩ (t % Z) <;>
          cases varaSysRowXor shifts Z u2 ⟨rv + 1, h⟩ (t % Z) <;> rfl
      · simp [h]

private theorem varaEncodeParity_xor (shifts : Fin 24 → Nat × Nat × Nat) (Z : Nat)
    (u1 u2 : Fin 8 → Nat → Bool) (r : Fin 24) (t : Nat) :
    varaEncodeParity shifts Z (varaSysXor u1 u2) r t =
      xor (varaEncodeParity shifts Z u1 r t) (varaEncodeParity shifts Z u2 r t) :=
  varaEncodeParityAux_xor shifts Z u1 u2 r.val (t % Z)

private theorem varaEncodeParity_congr_lt {Z : Nat} (hZ : 0 < Z)
    (shifts : Fin 24 → Nat × Nat × Nat)
    (u1 u2 : Fin 8 → Nat → Bool)
    (hEq : ∀ (b : Fin 8) (s : Nat), s < Z → u1 b s = u2 b s)
    (r : Fin 24) (t : Nat) :
    varaEncodeParity shifts Z u1 r t = varaEncodeParity shifts Z u2 r t := by
  have hRow : ∀ (r' : Fin 24) (t' : Nat),
      varaSysRowXor shifts Z u1 r' t' = varaSysRowXor shifts Z u2 r' t' := by
    intro r' t'
    unfold varaSysRowXor
    rcases varaSysOffsets (r'.val / 8) with ⟨d0, d1, d2⟩
    rcases shifts r' with ⟨s0, s1, s2⟩
    dsimp only
    rw [hEq _ _ (Nat.mod_lt _ hZ), hEq _ _ (Nat.mod_lt _ hZ), hEq _ _ (Nat.mod_lt _ hZ)]
  have hAux : ∀ (rv : Nat) (t' : Nat),
      varaEncodeParityAux shifts Z u1 rv t' = varaEncodeParityAux shifts Z u2 rv t' := by
    intro rv
    induction rv with
    | zero => intro t'; unfold varaEncodeParityAux; exact hRow _ _
    | succ rv ih =>
        intro t'
        unfold varaEncodeParityAux
        by_cases h : rv + 1 < 24
        · simp only [h, ↓reduceDIte, ih (t' % Z), hRow]
        · simp [h]
  exact hAux r.val (t % Z)

private theorem varaEncodeParity_unit_shift {Z : Nat} (hZ : 0 < Z)
    (shifts : Fin 24 → Nat × Nat × Nat)
    (b : Fin 8) (idx : Fin Z) (r : Fin 24) (t : Nat) :
    varaEncodeParity shifts Z (varaSysUnit b idx.val) r t =
      varaEncodeParity shifts Z (varaSysUnit b 0) r ((t % Z + Z - idx.val) % Z) := by
  have hRow : ∀ (r' : Fin 24) (t' : Nat), t' < Z →
      varaSysRowXor shifts Z (varaSysUnit b idx.val) r' t' =
        varaSysRowXor shifts Z (varaSysUnit b 0) r' ((t' + Z - idx.val) % Z) := by
    intro r' t' ht'
    unfold varaSysRowXor varaSysUnit
    rcases varaSysOffsets (r'.val / 8) with ⟨d0, d1, d2⟩
    rcases shifts r' with ⟨s0, s1, s2⟩
    dsimp only
    have hSh : ∀ sh : Nat,
        (((t' + sh) % Z == idx.val) = ((((t' + Z - idx.val) % Z + sh) % Z) == 0)) := by
      intro sh
      have hIdx := idx.isLt
      have hMod : ((t' + Z - idx.val) % Z + sh) % Z = ((t' + sh) % Z + Z - idx.val) % Z := by
        rw [Nat.mod_add_mod]
        have h1 : (t' + Z - idx.val + sh) % Z = (t' + sh + (Z - idx.val)) % Z := by
          refine congrArg (· % Z) (by omega)
        rw [h1, ← Nat.mod_add_mod]
        refine congrArg (· % Z) (by omega)
      rw [hMod]
      have hmLt : (t' + sh) % Z < Z := Nat.mod_lt _ hZ
      by_cases hEq : (t' + sh) % Z = idx.val
      · have hZ0 : ((t' + sh) % Z + Z - idx.val) % Z = 0 := by
          rw [hEq, Nat.add_sub_cancel_left, Nat.mod_self]
        rw [beq_iff_eq.mpr hEq, beq_iff_eq.mpr hZ0]
      · have hNz : ((t' + sh) % Z + Z - idx.val) % Z ≠ 0 := by
          by_cases hLt : (t' + sh) % Z < idx.val
          · rw [Nat.mod_eq_of_lt (by omega)]; omega
          · rw [add_mod_of_ge_lt ((t' + sh) % Z + Z - idx.val) Z (by omega) (by omega)]; omega
        rw [beq_false_of_ne hEq, beq_false_of_ne hNz]
    rw [hSh s0, hSh s1, hSh s2]
  have hAux : ∀ (rv : Nat) (t' : Nat), t' < Z →
      varaEncodeParityAux shifts Z (varaSysUnit b idx.val) rv t' =
        varaEncodeParityAux shifts Z (varaSysUnit b 0) rv ((t' + Z - idx.val) % Z) := by
    intro rv
    induction rv with
    | zero =>
        intro t' ht'
        unfold varaEncodeParityAux
        rw [Nat.mod_eq_of_lt ht', Nat.mod_eq_of_lt (Nat.mod_lt _ hZ)]
        exact hRow _ t' ht'
    | succ rv ih =>
        intro t' ht'
        unfold varaEncodeParityAux
        by_cases h : rv + 1 < 24
        · simp only [h, ↓reduceDIte, Nat.mod_eq_of_lt ht', Nat.mod_eq_of_lt (Nat.mod_lt _ hZ)]
          rw [ih t' ht', hRow _ t' ht']
        · simp [h]
  unfold varaEncodeParity
  rw [Nat.mod_mod]
  exact hAux r.val (t % Z) (Nat.mod_lt _ hZ)

private theorem filter_length_perm {α : Type} [DecidableEq α] (p : α → Bool) :
    ∀ (xs ys : List α), xs.Nodup → ys.Nodup → (∀ a, a ∈ xs ↔ a ∈ ys) →
      (xs.filter p).length = (ys.filter p).length
  | [], ys, _, _, hEqv => by
      cases ys with
      | nil => rfl
      | cons y _ => nomatch (hEqv y).mpr (by simp)
  | x :: xr, ys, hNdX, hNdY, hEqv => by
      rw [List.nodup_cons] at hNdX
      have hxInY : x ∈ ys := (hEqv x).mp (by simp)
      have hSplitY : ∀ (zs : List α), zs.Nodup → x ∈ zs →
          (zs.filter p).length =
            (if p x then 1 else 0) + ((zs.filter (fun a => a != x)).filter p).length := by
        intro zs
        induction zs with
        | nil => intro _ h; nomatch h
        | cons z zr ihz =>
            intro hNdZ hInZ
            rw [List.nodup_cons] at hNdZ
            by_cases hzx : z = x
            · subst hzx
              have hFilt : zr.filter (fun a => a != z) = zr := by
                rw [List.filter_eq_self]
                intro a ha; exact bne_iff_ne.mpr (fun e => hNdZ.1 (e ▸ ha))
              simp only [List.filter, bne_self_eq_false, hFilt]
              cases p z <;> simp <;> omega
            · have hBne : (z != x) = true := bne_iff_ne.mpr hzx
              have hInZr : x ∈ zr := (List.mem_cons.mp hInZ).resolve_left (Ne.symm hzx)
              have hSub := ihz hNdZ.2 hInZr
              simp only [List.filter, hBne]
              cases p z <;> simp [hSub] <;> omega
      rw [hSplitY ys hNdY hxInY]
      have hSub := filter_length_perm p xr (ys.filter (fun a => a != x))
        hNdX.2 (nodup_filter_local _ hNdY)
        (fun a => by
          rw [List.mem_filter, bne_iff_ne]
          constructor
          · intro ha; exact ⟨(hEqv a).mp (by simp [ha]), fun e => hNdX.1 (e ▸ ha)⟩
          · rintro ⟨haY, haNe⟩
            exact ((List.mem_cons.mp ((hEqv a).mpr haY)).resolve_left haNe))
      simp only [List.filter]
      cases p x <;> simp [hSub] <;> omega

private theorem varaBlockWeight_shift {Z : Nat} (hZ : 0 < Z)
    (g : Nat → Bool) (_hMod : ∀ t, g (t % Z) = g t) (idx : Fin Z) :
    varaBlockWeight Z (fun t => g ((t % Z + Z - idx.val) % Z)) = varaBlockWeight Z g := by
  unfold varaBlockWeight
  let sh : Nat → Nat := fun t => (t + Z - idx.val) % Z
  have hMapLen : ((List.range Z).filter (fun t => g ((t % Z + Z - idx.val) % Z))).length =
      (((List.range Z).map sh).filter g).length := by
    rw [List.filter_map, List.length_map]
    refine congrArg List.length (List.filter_congr (fun t ht => ?_))
    have htLt : t < Z := List.mem_range.mp ht
    dsimp only [Function.comp, sh]
    rw [Nat.mod_eq_of_lt htLt]
  rw [hMapLen]
  apply filter_length_perm g ((List.range Z).map sh) (List.range Z)
  ·-- Nodup of map sh on range Z
    have hAux : ∀ {xs : List Nat}, xs.Nodup → (∀ x ∈ xs, x < Z) → (xs.map sh).Nodup := by
      intro xs
      induction xs with
      | nil => intro _ _; exact List.Pairwise.nil
      | cons x xr ih =>
          intro hNd hLt
          rw [List.nodup_cons] at hNd
          simp only [List.map_cons, List.nodup_cons, List.mem_map]
          refine ⟨?_, ih hNd.2 (fun y hy => hLt y (by simp [hy]))⟩
          rintro ⟨y, hy, hShEq⟩
          have hxLt : x < Z := hLt x (by simp)
          have hyLt : y < Z := hLt y (by simp [hy])
          have hIdxLt := idx.isLt
          dsimp only [sh] at hShEq
          have hxy : x = y := by
            by_cases hxI : idx.val ≤ x <;> by_cases hyI : idx.val ≤ y
            · rw [add_mod_of_ge_lt (y + Z - idx.val) Z (by omega) (by omega),
                  add_mod_of_ge_lt (x + Z - idx.val) Z (by omega) (by omega)] at hShEq; omega
            · rw [Nat.mod_eq_of_lt (h := by omega),
                  add_mod_of_ge_lt (x + Z - idx.val) Z (by omega) (by omega)] at hShEq; omega
            · rw [add_mod_of_ge_lt (y + Z - idx.val) Z (by omega) (by omega),
                  Nat.mod_eq_of_lt (h := by omega)] at hShEq; omega
            · rw [Nat.mod_eq_of_lt (h := by omega), Nat.mod_eq_of_lt (h := by omega)] at hShEq; omega
          exact hNd.1 (hxy ▸ hy)
    exact hAux List.nodup_range (fun _ h => List.mem_range.mp h)
  · exact List.nodup_range
  · intro u
    simp only [List.mem_map, List.mem_range]
    constructor
    · rintro ⟨t, _, rfl⟩
      exact Nat.mod_lt _ hZ
    · intro huLt
      refine ⟨(u + idx.val) % Z, Nat.mod_lt _ hZ, ?_⟩
      dsimp only [sh]
      have hIdxLt := idx.isLt
      by_cases hWrap : u + idx.val < Z
      · rw [Nat.mod_eq_of_lt hWrap,
            add_mod_of_ge_lt (u + idx.val + Z - idx.val) Z (by omega) (by omega)]
        omega
      · rw [add_mod_of_ge_lt (u + idx.val) Z (by omega) (by omega),
            Nat.mod_eq_of_lt (by omega)]
        omega

private def varaCol7Support0 (Z : Nat) (b : Fin 8) : List Nat :=
  (List.range Z).filter (varaEncodeParity kVaraQcShifts Z (varaSysUnit b 0) ⟨7, by decide⟩)

private def checkP7BaseCols : Bool :=
  (List.finRange 5).all (fun i =>
    let Z := kVaraLiftZ i
    (List.finRange 8).all (fun b =>
      (varaCol7Support0 Z b).length == 3) &&
    (List.finRange 8).all (fun b1 =>
      (List.finRange 8).all (fun b2 =>
        let sup1 := varaCol7Support0 Z b1
        let sup2 := varaCol7Support0 Z b2
        match sup1 with
        | p0 :: _ =>
            sup2.all (fun q =>
              let delta := (q + Z - p0) % Z
              if b1 == b2 && delta == 0 then true
              else
                !(sup1.all (fun p => sup2.contains ((p + delta) % Z))))
        | [] => false)))

private theorem cert_p7BaseCols : checkP7BaseCols = true :=
  @Eq.refl Bool true

private theorem varaBlockWeight_xor_and (Z : Nat) (f1 f2 : Nat → Bool) :
    varaBlockWeight Z (fun t => xor (f1 t) (f2 t)) +
      2 * varaBlockWeight Z (fun t => f1 t && f2 t) =
    varaBlockWeight Z f1 + varaBlockWeight Z f2 := by
  unfold varaBlockWeight
  have hAux : ∀ (xs : List Nat),
      (xs.filter (fun t => xor (f1 t) (f2 t))).length +
        2 * (xs.filter (fun t => f1 t && f2 t)).length =
      (xs.filter f1).length + (xs.filter f2).length := by
    intro xs
    induction xs with
    | nil => rfl
    | cons x xr ih =>
        simp only [List.filter]
        cases f1 x <;> cases f2 x <;> simp <;> omega
  exact hAux (List.range Z)

private theorem exists_unit_decomp_sys (Z : Nat) (u : Fin 8 → Nat → Bool) :
    ∃ coords : List (Fin 8 × Fin Z),
      coords.Nodup ∧
      coords.length = varaSysWeight Z u ∧
      ∀ (b : Fin 8) (s : Nat), s < Z →
        u b s = coords.foldl (fun acc (bi, si) => xor acc (varaSysUnit bi si.val b s)) false := by
  let blockCoords (b : Fin 8) : List (Fin 8 × Fin Z) :=
    ((List.finRange Z).filter (fun s => u b s.val)).map (fun s => (b, s))
  have hBlockLen : ∀ b : Fin 8, (blockCoords b).length = varaBlockWeight Z (u b) := by
    intro b
    dsimp only [blockCoords]
    rw [List.length_map]
    unfold varaBlockWeight
    have hFiltMap : (((List.finRange Z).map Fin.val).filter (u b)).length =
        ((List.finRange Z).filter (fun s => u b s.val)).length := by
      rw [List.filter_map, List.length_map]; rfl
    rw [← hFiltMap]
    symm
    apply filter_length_perm (u b) (List.range Z) ((List.finRange Z).map Fin.val)
      List.nodup_range
      (nodup_map_inj Fin.val (fun _ _ => Fin.ext) (List.nodup_finRange Z))
    intro x
    simp only [List.mem_range, List.mem_map, List.mem_finRange, true_and]
    exact ⟨fun hx => ⟨⟨x, hx⟩, rfl⟩, fun ⟨s, hs⟩ => hs ▸ s.isLt⟩
  have hBlockNd : ∀ b : Fin 8, (blockCoords b).Nodup := by
    intro b
    exact nodup_map_inj (fun s : Fin Z => (b, s))
      (fun _ _ h => (Prod.mk.inj h).2)
      (nodup_filter_local _ (List.nodup_finRange Z))
  let allCoords := (List.finRange 8).flatMap blockCoords
  have hAllNd : allCoords.Nodup := by
    have hAux : ∀ (bs : List (Fin 8)), bs.Nodup → (bs.flatMap blockCoords).Nodup := by
      intro bs
      induction bs with
      | nil => intro _; exact List.Pairwise.nil
      | cons b br ih =>
          intro hNd
          rw [List.nodup_cons] at hNd
          simp only [List.flatMap_cons]
          rw [List.nodup_append]
          refine ⟨hBlockNd b, ih hNd.2, ?_⟩
          intro p1 hp1 p2 hp2 hEq
          dsimp only [blockCoords] at hp1
          rw [List.mem_map] at hp1
          rcases hp1 with ⟨_, _, rfl⟩
          rw [List.mem_flatMap] at hp2
          rcases hp2 with ⟨b2, hb2In, hp2In⟩
          dsimp only [blockCoords] at hp2In
          rw [List.mem_map] at hp2In
          rcases hp2In with ⟨_, _, rfl⟩
          exact hNd.1 ((Prod.mk.inj hEq).1 ▸ hb2In)
    exact hAux (List.finRange 8) (List.nodup_finRange 8)
  have hAllLen : allCoords.length = varaSysWeight Z u := by
    unfold varaSysWeight
    dsimp only [allCoords]
    have hAux : ∀ (bs : List (Fin 8)) (acc : Nat),
        acc + (bs.flatMap blockCoords).length =
          bs.foldl (fun a b => a + varaBlockWeight Z (u b)) acc := by
      intro bs
      induction bs with
      | nil => intro acc; simp
      | cons b br ih =>
          intro acc
          simp only [List.flatMap_cons, List.length_append, List.foldl_cons, hBlockLen b]
          rw [← Nat.add_assoc]
          exact ih (acc + varaBlockWeight Z (u b))
    simpa using hAux (List.finRange 8) 0
  refine ⟨allCoords, hAllNd, hAllLen, ?_⟩
  intro b s hs
  let sFin : Fin Z := ⟨s, hs⟩
  by_cases hub : u b s = true
  · have hInAll : (b, sFin) ∈ allCoords := by
      dsimp only [allCoords]
      rw [List.mem_flatMap]
      refine ⟨b, List.mem_finRange b, ?_⟩
      dsimp only [blockCoords]
      rw [List.mem_map]
      exact ⟨sFin, List.mem_filter.mpr ⟨List.mem_finRange sFin, hub⟩, rfl⟩
    rw [foldl_xor_extract (fun p : Fin 8 × Fin Z => varaSysUnit p.1 p.2.val b s)
          (b, sFin) allCoords hAllNd hInAll]
    have hSelf : varaSysUnit b sFin.val b s = true := by
      unfold varaSysUnit; simp [sFin]
    have hRest0 : ((allCoords.filter (fun a => a != (b, sFin))).foldl
        (fun acc p => xor acc (varaSysUnit p.1 p.2.val b s)) false) = false := by
      apply foldl_xor_zero
      intro p hp
      rw [List.mem_filter, bne_iff_ne] at hp
      unfold varaSysUnit
      by_cases hbEq : b == p.1
      · have hb1 : p.1 = b := (beq_iff_eq.mp hbEq).symm
        have hsNe : s ≠ p.2.val := by
          intro hsEq
          apply hp.2
          exact Prod.ext hb1 (Fin.ext hsEq.symm)
        rw [Bool.and_eq_false_iff]
        exact Or.inr (beq_false_of_ne hsNe)
      · rw [Bool.and_eq_false_iff]
        exact Or.inl (Bool.eq_false_iff.mpr hbEq)
    rw [hub, hSelf, hRest0, Bool.xor_false]
  · have hubF : u b s = false := by cases h : u b s <;> simp_all
    rw [hubF]
    symm
    apply foldl_xor_zero
    intro p hp
    dsimp only [allCoords] at hp
    rw [List.mem_flatMap] at hp
    rcases hp with ⟨b', _, hpIn⟩
    dsimp only [blockCoords] at hpIn
    rw [List.mem_map] at hpIn
    rcases hpIn with ⟨s', hsFilt, rfl⟩
    rw [List.mem_filter] at hsFilt
    unfold varaSysUnit
    by_cases hbEq : b == b'
    · have hb1 : b' = b := (beq_iff_eq.mp hbEq).symm
      subst hb1
      have hsNe : s ≠ s'.val := by
        intro hEq; rw [← hEq, hubF] at hsFilt; nomatch hsFilt.2
      rw [Bool.and_eq_false_iff]
      exact Or.inr (beq_false_of_ne hsNe)
    · rw [Bool.and_eq_false_iff]
      exact Or.inl (Bool.eq_false_iff.mpr hbEq)

private def varaSysOfCoords {Z : Nat} : List (Fin 8 × Fin Z) → Fin 8 → Nat → Bool
  | [] => varaSysZero
  | (bi, si) :: cs => varaSysXor (varaSysUnit bi si.val) (varaSysOfCoords cs)

/-- Theorem 58 (`qc_lifts_no_four_cycles`):
    Across all five VARA QC-LDPC lifts `i : Fin 5` (`Z ∈ {16, 32, 64, 128, 256}`):
    1. **Zero length-four loops:** No two distinct check rows `(r1, t1) != (r2, t2)` share two distinct
       variable coordinates `vertex_1 != vertex_2`.
    2. **First Transmitted Parity Block `p[7]` (`kVaraParityRowOrder 0 = 7`):** Every systematic
       unit vector `(b, idx)` induces an exact weight-`3` column in `p[7]`, and all `8 * Z`
       systematic columns in `p[7]` are pairwise distinct.
    3. **Punctured RV0 Distance `>= 4`:** Every nonzero systematic word `u` (`0 < varaSysWeight Z u`)
       has punctured `(u, p[7])` weight at least `4`. -/
theorem qc_lifts_no_four_cycles (i : Fin 5) :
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
      4 ≤ varaSysWeight Z u + varaBlockWeight Z (varaEncodeParity kVaraQcShifts Z u r7)) := by
  intro Z r7
  have hR7 : r7 = ⟨7, by decide⟩ := rfl
  have hZPos : 0 < Z := (varaLiftZ_props i).1
  have hBase := cert_p7BaseCols
  unfold checkP7BaseCols at hBase
  rw [List.all_eq_true] at hBase
  have hLiftCert := hBase i (List.mem_finRange i)
  dsimp only at hLiftCert
  rw [Bool.and_eq_true, List.all_eq_true, List.all_eq_true] at hLiftCert
  rcases hLiftCert with ⟨hWt3Base, hDistBase⟩
  -- Weight 3 of every (b, idx) column in p[7]
  have hColWt3 : ∀ (b : Fin 8) (idx : Fin Z),
      varaBlockWeight Z (varaEncodeParity kVaraQcShifts Z (varaSysUnit b idx.val) r7) = 3 := by
    intro b idx
    have hShiftFn : varaEncodeParity kVaraQcShifts Z (varaSysUnit b idx.val) r7 =
        (fun t => varaEncodeParity kVaraQcShifts Z (varaSysUnit b 0) r7 ((t % Z + Z - idx.val) % Z)) := by
      funext t
      exact varaEncodeParity_unit_shift hZPos kVaraQcShifts b idx r7 t
    rw [hShiftFn,
        varaBlockWeight_shift hZPos (varaEncodeParity kVaraQcShifts Z (varaSysUnit b 0) r7)
          (fun t => by unfold varaEncodeParity; rw [Nat.mod_mod]) idx]
    rw [hR7]
    exact beq_iff_eq.mp (hWt3Base b (List.mem_finRange b))
  -- Distinctness of all 8 * Z columns in p[7]
  have hColDist : ∀ (b1 b2 : Fin 8) (idx1 idx2 : Fin Z),
      (∀ t < Z,
        varaEncodeParity kVaraQcShifts Z (varaSysUnit b1 idx1.val) r7 t =
        varaEncodeParity kVaraQcShifts Z (varaSysUnit b2 idx2.val) r7 t) →
      b1 = b2 ∧ idx1 = idx2 := by
    intro b1 b2 idx1 idx2 hColEq
    let delta := (idx1.val + Z - idx2.val) % Z
    have hDeltaLt : delta < Z := Nat.mod_lt _ hZPos
    have hBaseShiftEq : ∀ p < Z,
        varaEncodeParity kVaraQcShifts Z (varaSysUnit b1 0) ⟨7, by decide⟩ p =
        varaEncodeParity kVaraQcShifts Z (varaSysUnit b2 0) ⟨7, by decide⟩ ((p + delta) % Z) := by
      intro p hp
      let t := (p + idx1.val) % Z
      have htLt : t < Z := Nat.mod_lt _ hZPos
      have hEqT := hColEq t htLt
      rw [varaEncodeParity_unit_shift hZPos kVaraQcShifts b1 idx1 r7 t,
          varaEncodeParity_unit_shift hZPos kVaraQcShifts b2 idx2 r7 t,
          Nat.mod_eq_of_lt htLt, hR7] at hEqT
      have hT1 : (t + Z - idx1.val) % Z = p := by
        dsimp only [t]
        have hi1 := idx1.isLt
        by_cases hw : p + idx1.val < Z
        · rw [Nat.mod_eq_of_lt hw,
              add_mod_of_ge_lt (p + idx1.val + Z - idx1.val) Z (by omega) (by omega)]
          omega
        · rw [add_mod_of_ge_lt (p + idx1.val) Z (by omega) (by omega),
              Nat.mod_eq_of_lt (by omega)]
          omega
      have hT2 : (t + Z - idx2.val) % Z = (p + delta) % Z := by
        have hi2 := idx2.isLt
        dsimp only [t, delta]
        have hSub : (p + idx1.val) % Z + Z - idx2.val = (p + idx1.val) % Z + (Z - idx2.val) := by omega
        rw [hSub, Nat.mod_add_mod]
        have hRearr : p + idx1.val + (Z - idx2.val) = p + (idx1.val + Z - idx2.val) := by omega
        rw [hRearr, Nat.add_comm p, ← Nat.mod_add_mod, Nat.add_comm]
      rw [hT1, hT2] at hEqT
      exact hEqT
    -- Extract b1, b2 check from cert_p7BaseCols
    have hD1 := hDistBase b1 (List.mem_finRange b1)
    rw [List.all_eq_true] at hD1
    have hD2 := hD1 b2 (List.mem_finRange b2)
    cases hSup1 : varaCol7Support0 Z b1 with
    | nil =>
        rw [hSup1] at hD2
        nomatch hD2
    | cons p0 pRest =>
        rw [hSup1] at hD2
        dsimp only at hD2
        rw [List.all_eq_true] at hD2
        have hp0Mem : p0 ∈ varaCol7Support0 Z b1 := by rw [hSup1]; simp
        unfold varaCol7Support0 at hp0Mem
        rw [List.mem_filter, List.mem_range] at hp0Mem
        let q0 := (p0 + delta) % Z
        have hq0Mem : q0 ∈ varaCol7Support0 Z b2 := by
          unfold varaCol7Support0
          rw [List.mem_filter, List.mem_range]
          refine ⟨Nat.mod_lt _ hZPos, ?_⟩
          rw [← hBaseShiftEq p0 hp0Mem.1]
          exact hp0Mem.2
        have hDeltaQ0 : (q0 + Z - p0) % Z = delta := by
          dsimp only [q0]
          have hp0Lt := hp0Mem.1
          have hSub : (p0 + delta) % Z + Z - p0 = (p0 + delta) % Z + (Z - p0) := by omega
          rw [hSub, Nat.mod_add_mod]
          have hRearr : p0 + delta + (Z - p0) = delta + Z * 1 := by omega
          rw [hRearr, Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt hDeltaLt]
        have hQ0Check : (if b1 == b2 && delta == 0 then true
            else !((p0 :: pRest).all (fun p => (varaCol7Support0 Z b2).contains ((p + delta) % Z)))) = true := by
          have hRaw := hD2 q0 hq0Mem
          rw [hDeltaQ0] at hRaw
          exact hRaw
        have hAllShifted : (p0 :: pRest).all
            (fun p => (varaCol7Support0 Z b2).contains ((p + delta) % Z)) = true := by
          rw [List.all_eq_true]
          intro p hpIn
          have hpIn1 : p ∈ varaCol7Support0 Z b1 := by rw [hSup1]; exact hpIn
          unfold varaCol7Support0 at hpIn1
          rw [List.mem_filter, List.mem_range] at hpIn1
          rw [List.contains_iff_mem]
          unfold varaCol7Support0
          rw [List.mem_filter, List.mem_range]
          exact ⟨Nat.mod_lt _ hZPos, (hBaseShiftEq p hpIn1.1) ▸ hpIn1.2⟩
        by_cases hSame : b1 == b2 && delta == 0
        · rw [Bool.and_eq_true, beq_iff_eq, beq_iff_eq] at hSame
          refine ⟨hSame.1, Fin.ext ?_⟩
          have hi1 := idx1.isLt
          have hi2 := idx2.isLt
          have hd0 : (idx1.val + Z - idx2.val) % Z = 0 := hSame.2
          by_cases hle : idx2.val ≤ idx1.val
          · have hSub : idx1.val + Z - idx2.val = (idx1.val - idx2.val) + Z * 1 := by omega
            rw [hSub, Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt (by omega)] at hd0
            omega
          · rw [Nat.mod_eq_of_lt (by omega)] at hd0
            omega
        · rw [hAllShifted] at hQ0Check
          simp [hSame] at hQ0Check
  -- Punctured RV0 distance >= 4
  refine ⟨vara_no_four_cycles_all_lifts i, hColWt3, hColDist, ?_⟩
  intro u hWtPos
  rcases exists_unit_decomp_sys Z u with ⟨coords, hCoordsNd, hCoordsLen, hCoordsEq⟩
  have hFoldEqRec : ∀ (cs : List (Fin 8 × Fin Z)) (b : Fin 8) (s : Nat),
      cs.foldl (fun acc (bi, si) => xor acc (varaSysUnit bi si.val b s)) false =
        varaSysOfCoords cs b s := by
    intro cs
    induction cs with
    | nil => intro _ _; rfl
    | cons p cr ih =>
        intro b s
        rcases p with ⟨bi, si⟩
        simp only [List.foldl_cons, Bool.false_xor]
        rw [foldl_xor_init (fun (q : Fin 8 × Fin Z) => varaSysUnit q.1 q.2.val b s) cr
              (varaSysUnit bi si.val b s),
            ih b s]
        rfl
  have hParEq : varaEncodeParity kVaraQcShifts Z u r7 =
      varaEncodeParity kVaraQcShifts Z (varaSysOfCoords coords) r7 := by
    funext t
    exact varaEncodeParity_congr_lt hZPos kVaraQcShifts u (varaSysOfCoords coords)
      (fun b s hs => (hCoordsEq b s hs).trans (hFoldEqRec coords b s)) r7 t
  rw [hParEq, ← hCoordsLen]
  match coords with
  | [] =>
      simp only [List.length_nil] at hCoordsLen
      omega
  | [(b1, s1)] =>
      have hSingle : varaEncodeParity kVaraQcShifts Z (varaSysOfCoords [(b1, s1)]) r7 =
          varaEncodeParity kVaraQcShifts Z (varaSysUnit b1 s1.val) r7 := by
        funext t
        dsimp only [varaSysOfCoords]
        rw [varaEncodeParity_xor]
        unfold varaEncodeParity
        rw [varaEncodeParityAux_zero, Bool.xor_false]
      rw [hSingle, hColWt3 b1 s1]
      simp
  | [(b1, s1), (b2, s2)] =>
      rw [List.nodup_cons] at hCoordsNd
      have hNe12 : (b1, s1) ≠ (b2, s2) := by
        intro hEq; exact hCoordsNd.1 (by simp [hEq])
      let f1 := varaEncodeParity kVaraQcShifts Z (varaSysUnit b1 s1.val) r7
      let f2 := varaEncodeParity kVaraQcShifts Z (varaSysUnit b2 s2.val) r7
      have hPair : varaEncodeParity kVaraQcShifts Z (varaSysOfCoords [(b1, s1), (b2, s2)]) r7 =
          (fun t => xor (f1 t) (f2 t)) := by
        funext t
        dsimp only [varaSysOfCoords, f1, f2]
        rw [varaEncodeParity_xor, varaEncodeParity_xor]
        have hZ0 : varaEncodeParity kVaraQcShifts Z varaSysZero r7 t = false :=
          varaEncodeParityAux_zero _ _ _ _
        rw [hZ0, Bool.xor_false]
      rw [hPair]
      have hEven := varaBlockWeight_xor_and Z f1 f2
      rw [hColWt3 b1 s1, hColWt3 b2 s2] at hEven
      have hDiffWitness : ∃ t0 < Z, xor (f1 t0) (f2 t0) = true := by
        apply Classical.byContradiction
        intro hNoDiff
        have hAllSame : ∀ t < Z, f1 t = f2 t := by
          intro t ht
          cases h1 : f1 t <;> cases h2 : f2 t
          · rfl
          · exfalso; exact hNoDiff ⟨t, ht, by rw [h1, h2]; rfl⟩
          · exfalso; exact hNoDiff ⟨t, ht, by rw [h1, h2]; rfl⟩
          · rfl
        rcases hColDist b1 b2 s1 s2 hAllSame with ⟨rfl, rfl⟩
        exact hNe12 rfl
      rcases hDiffWitness with ⟨t0, ht0Lt, ht0Xor⟩
      have hPosWt : 1 ≤ varaBlockWeight Z (fun t => xor (f1 t) (f2 t)) := by
        unfold varaBlockWeight
        have hMem : t0 ∈ (List.range Z).filter (fun t => xor (f1 t) (f2 t)) :=
          List.mem_filter.mpr ⟨List.mem_range.mpr ht0Lt, ht0Xor⟩
        cases hF : (List.range Z).filter (fun t => xor (f1 t) (f2 t)) with
        | nil => rw [hF] at hMem; nomatch hMem
        | cons _ _ => simp
      simp only [List.length_cons, List.length_nil]
      omega
  | [(b1, s1), (b2, s2), (b3, s3)] =>
      let f1 := varaEncodeParity kVaraQcShifts Z (varaSysUnit b1 s1.val) r7
      let f2 := varaEncodeParity kVaraQcShifts Z (varaSysUnit b2 s2.val) r7
      let f3 := varaEncodeParity kVaraQcShifts Z (varaSysUnit b3 s3.val) r7
      have hTriple : varaEncodeParity kVaraQcShifts Z
          (varaSysOfCoords [(b1, s1), (b2, s2), (b3, s3)]) r7 =
          (fun t => xor (f1 t) (xor (f2 t) (f3 t))) := by
        funext t
        dsimp only [varaSysOfCoords, f1, f2, f3]
        rw [varaEncodeParity_xor, varaEncodeParity_xor, varaEncodeParity_xor]
        have hZ0 : varaEncodeParity kVaraQcShifts Z varaSysZero r7 t = false :=
          varaEncodeParityAux_zero _ _ _ _
        rw [hZ0, Bool.xor_false]
      rw [hTriple]
      have hPar23 := varaBlockWeight_xor_and Z f2 f3
      have hPar123 := varaBlockWeight_xor_and Z f1 (fun t => xor (f2 t) (f3 t))
      rw [hColWt3 b2 s2, hColWt3 b3 s3] at hPar23
      rw [hColWt3 b1 s1] at hPar123
      simp only [List.length_cons, List.length_nil]
      omega
  | _ :: _ :: _ :: _ :: _ =>
      simp only [List.length_cons]
      omega

/-! ### 6. VARA IR-HARQ Prefix Nesting, Permutation Bijection & Disjoint Intervals (Theorem 59) -/

private def checkIrPrefixGrid : Bool :=
  (List.finRange 24).all (fun r => kVaraParityRowOrder (kVaraParityRowOrder r) == r) &&
  (List.finRange 5).all (fun i =>
    let k := kVaraLiftK i
    (List.finRange 5).all (fun q =>
      varaParityLenD k q == kVaraPinnedParityTable i q) &&
    decide (0 < varaParityLenD k ⟨0, by decide⟩ ∧
            varaParityLenD k ⟨0, by decide⟩ < varaParityLenD k ⟨1, by decide⟩ ∧
            varaParityLenD k ⟨1, by decide⟩ < varaParityLenD k ⟨2, by decide⟩ ∧
            varaParityLenD k ⟨2, by decide⟩ < varaParityLenD k ⟨3, by decide⟩ ∧
            varaParityLenD k ⟨3, by decide⟩ < varaParityLenD k ⟨4, by decide⟩ ∧
            varaParityLenD k ⟨4, by decide⟩ = 3 * k) &&
    (List.finRange 5).all (fun q =>
      (List.range (5 - q.val)).all (fun rv =>
        let (lo, hi) := varaRvParityInterval k q.val rv
        decide (lo < hi ∧ hi ≤ 3 * k)) &&
      decide ((varaRvParityInterval k q.val 0).1 = 0 ∧
              (varaRvParityInterval k q.val (4 - q.val)).2 = 3 * k) &&
      (List.range (4 - q.val)).all (fun rv =>
        decide ((varaRvParityInterval k q.val rv).2 = (varaRvParityInterval k q.val (rv + 1)).1)) &&
      (List.range (5 - q.val)).all (fun rv1 =>
        (List.range (5 - q.val)).all (fun rv2 =>
          if rv1 < rv2 then
            decide ((varaRvParityInterval k q.val rv1).2 ≤ (varaRvParityInterval k q.val rv2).1)
          else true))) &&
    decide (varaRvSysInterval k 0 = (0, k) ∧
            (varaRvSysInterval k 1).1 = 0 ∧
            (varaRvSysInterval k 4).2 = k) &&
    (List.range 4).all (fun j =>
      let rv := j + 1
      let (sLo, sHi) := varaRvSysInterval k rv
      decide (sLo < sHi ∧ sHi ≤ k)) &&
    (List.range 3).all (fun j =>
      decide ((varaRvSysInterval k (j + 1)).2 = (varaRvSysInterval k (j + 2)).1)))

private theorem cert_irPrefixGrid : checkIrPrefixGrid = true :=
  @Eq.refl Bool true

/-- Theorem 59 (`ir_prefix_nested`):
    1. **Row Serialization Bijection:** `kVaraParityRowOrder` is an involutive bijection on `Fin 24`
       (both injective and surjective).
    2. **Pinned `5 x 5` Table & Strict Prefix Nesting:** For every lift `i : Fin 5` and rate
       `q : Fin 5`, `varaParityLenD (kVaraLiftK i) q = kVaraPinnedParityTable i q` and
       `0 < D[0] < D[1] < D[2] < D[3] < D[4] = 3 * k`.
    3. **Disjoint Contiguous Parity Suffixes:** For every `i q : Fin 5`, valid RV parity intervals
       (`rv <= 4 - q`) satisfy `0 <= lo < hi <= 3 * k`, start at `0`, meet contiguously
       (`hi(rv) = lo(rv + 1)`), end at `3 * k`, and are pairwise disjoint (`rv1 < rv2 → hi1 <= lo2`).
    4. **In-Range Systematic Full/Quarter Intervals:** `RV0` covers `[0, k)` and `RV1..RV4`
       partition `[0, k)` into `4` contiguous non-empty in-range quarters `sLo < sHi <= k`. -/
theorem ir_prefix_nested :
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
         (varaRvSysInterval k rv).2 = (varaRvSysInterval k (rv + 1)).1))) := by
  have hG := cert_irPrefixGrid
  unfold checkIrPrefixGrid at hG
  rw [Bool.and_eq_true, List.all_eq_true, List.all_eq_true] at hG
  rcases hG with ⟨hInvolAll, hLiftAll⟩
  have hInvol : ∀ r : Fin 24, kVaraParityRowOrder (kVaraParityRowOrder r) = r :=
    fun r => beq_iff_eq.mp (hInvolAll r (List.mem_finRange r))
  refine ⟨⟨hInvol,
           fun a b hab => by rw [← hInvol a, ← hInvol b, hab],
           fun y => ⟨kVaraParityRowOrder y, hInvol y⟩⟩, ?_⟩
  intro i
  have hLi := hLiftAll i (List.mem_finRange i)
  dsimp only at hLi
  simp only [Bool.and_eq_true] at hLi
  rcases hLi with ⟨⟨⟨⟨⟨hTbl, hNest⟩, hParQ⟩, hSysEnds⟩, hSysIn⟩, hSysAdj⟩
  rw [List.all_eq_true] at hTbl hParQ hSysIn hSysAdj
  refine ⟨fun q => beq_iff_eq.mp (hTbl q (List.mem_finRange q)),
          of_decide_eq_true hNest, ?_, ?_⟩
  · intro q
    have hQ := hParQ q (List.mem_finRange q)
    simp only [Bool.and_eq_true] at hQ
    rcases hQ with ⟨⟨⟨hInRange, hEnds⟩, hContig⟩, hDisj⟩
    rw [List.all_eq_true] at hInRange hContig hDisj
    rcases of_decide_eq_true hEnds with ⟨hStart0, hEnd3k⟩
    refine ⟨?_, hStart0, hEnd3k, ?_, ?_⟩
    · intro rv hrvLe
      have hMem : rv ∈ List.range (5 - q.val) := List.mem_range.mpr (by have := q.isLt; omega)
      exact of_decide_eq_true (hInRange rv hMem)
    · intro rv hrvLt
      have hMem : rv ∈ List.range (4 - q.val) := List.mem_range.mpr hrvLt
      exact of_decide_eq_true (hContig rv hMem)
    · intro rv1 rv2 h12 h2Le
      have hqLt := q.isLt
      have hM1 : rv1 ∈ List.range (5 - q.val) := List.mem_range.mpr (by omega)
      have hM2 : rv2 ∈ List.range (5 - q.val) := List.mem_range.mpr (by omega)
      have hD1 := hDisj rv1 hM1
      rw [List.all_eq_true] at hD1
      have hD2 := hD1 rv2 hM2
      simp only [h12, ↓reduceIte] at hD2
      exact of_decide_eq_true hD2
  · rcases of_decide_eq_true hSysEnds with ⟨hS0, hS1, hS4⟩
    refine ⟨hS0, hS1, hS4, ?_, ?_⟩
    · intro rv h1 h4
      have hJ : rv - 1 ∈ List.range 4 := List.mem_range.mpr (by omega)
      have hEq : (rv - 1) + 1 = rv := by omega
      have hRes := of_decide_eq_true (hSysIn (rv - 1) hJ)
      rw [hEq] at hRes
      exact hRes
    · intro rv h1 hLt4
      have hJ : rv - 1 ∈ List.range 3 := List.mem_range.mpr (by omega)
      have hEq1 : (rv - 1) + 1 = rv := by omega
      have hEq2 : (rv - 1) + 2 = rv + 1 := by omega
      have hRes := of_decide_eq_true (hSysAdj (rv - 1) hJ)
      rw [hEq1, hEq2] at hRes
      exact hRes

/-! ### 7. HARQ Incremental LLR Combining & Likelihood Equivalence (Theorem 60) -/

private theorem foldl_int_add_shift {α : Type} (g : α → Int) :
    ∀ (xs : List α) (base : Int),
      xs.foldl (fun acc a => acc + g a) base =
        base + xs.foldl (fun acc a => acc + g a) 0
  | [], base => by simp
  | x :: xr, base => by
      simp only [List.foldl_cons, Int.zero_add]
      rw [foldl_int_add_shift g xr (base + g x), foldl_int_add_shift g xr (g x)]
      omega

private theorem foldl_nat_add_shift {α : Type} (g : α → Nat) :
    ∀ (xs : List α) (base : Nat),
      xs.foldl (fun acc a => acc + g a) base =
        base + xs.foldl (fun acc a => acc + g a) 0
  | [], base => by simp
  | x :: xr, base => by
      simp only [List.foldl_cons, Nat.zero_add]
      rw [foldl_nat_add_shift g xr (base + g x), foldl_nat_add_shift g xr (g x)]
      omega

private theorem foldl_vis_nodup_cap {M : Nat} (idx : Fin M) (cap : Nat) :
    ∀ (obs : List (Fin M × Int)) (base : Nat),
      (obs.map Prod.fst).Nodup →
      base ≤ cap →
      (∀ p ∈ obs, p.1 = idx → base + 1 ≤ cap) →
      obs.foldl (fun acc (j, _) => if j == idx then acc + 1 else acc) base ≤ cap
  | [], base, _, hBase, _ => hBase
  | (j, x) :: rest, base, hNd, hBase, hHit => by
      simp only [List.map_cons, List.nodup_cons, List.mem_map] at hNd
      rcases hNd with ⟨hjNotIn, hNdRest⟩
      simp only [List.foldl_cons]
      by_cases hji : j == idx
      · have hjEq : j = idx := beq_iff_eq.mp hji
        subst hjEq
        simp only [beq_self_eq_true, ↓reduceIte]
        have hNoMore : ∀ (ys : List (Fin M × Int)) (b : Nat),
            (∀ p ∈ ys, p.1 ≠ j) →
            ys.foldl (fun acc (q, _) => if q == j then acc + 1 else acc) b = b := by
          intro ys
          induction ys with
          | nil => intro b _; rfl
          | cons p yr ihy =>
              intro b hNe
              rcases p with ⟨q, v⟩
              have hqNe : (q == j) = false := beq_false_of_ne (hNe (q, v) (by simp))
              simp only [List.foldl_cons, hqNe, Bool.false_eq_true, ↓reduceIte]
              exact ihy b (fun p hp => hNe p (by simp [hp]))
        rw [hNoMore rest (base + 1) (fun p hp hEq => hjNotIn ⟨p, hp, hEq⟩)]
        exact hHit (j, x) (by simp) rfl
      · simp only [hji, Bool.false_eq_true, ↓reduceIte]
        exact foldl_vis_nodup_cap idx cap rest base hNdRest hBase
          (fun p hp hEq => hHit p (by simp [hp]) hEq)

private theorem sumFinInt_add_at {M : Nat} (f : Fin M → Int) (j0 : Fin M) (delta : Int) :
    sumFinInt (fun idx => f idx + (if j0 == idx then delta else 0)) =
      sumFinInt f + delta := by
  unfold sumFinInt
  have hAux : ∀ (xs : List (Fin M)) (a1 a2 : Int),
      xs.Nodup →
      (if j0 ∈ xs then
         xs.foldl (fun acc idx => acc + (f idx + if j0 == idx then delta else 0)) a1 - a1 =
           (xs.foldl (fun acc idx => acc + f idx) a2 - a2) + delta
       else
         xs.foldl (fun acc idx => acc + (f idx + if j0 == idx then delta else 0)) a1 - a1 =
           (xs.foldl (fun acc idx => acc + f idx) a2 - a2)) := by
    intro xs
    induction xs with
    | nil => intro a1 a2 _; simp
    | cons x xr ih =>
        intro a1 a2 hNd
        rw [List.nodup_cons] at hNd
        by_cases hjx : j0 = x
        · subst hjx
          have hNotIn : ¬(j0 ∈ xr) := hNd.1
          have hSub := ih (a1 + (f j0 + delta)) (a2 + f j0) hNd.2
          simp only [hNotIn, ↓reduceIte] at hSub
          simp only [List.mem_cons, true_or, ↓reduceIte, List.foldl_cons, beq_self_eq_true]
          omega
        · have hBne : (j0 == x) = false := beq_false_of_ne hjx
          have hSub := ih (a1 + f x) (a2 + f x) hNd.2
          by_cases hIn : j0 ∈ xr
          · have hInC : j0 ∈ x :: xr := List.mem_cons.mpr (Or.inr hIn)
            simp only [hIn, ↓reduceIte] at hSub
            simp only [hInC, ↓reduceIte, List.foldl_cons, hBne, Bool.false_eq_true, Int.add_zero]
            omega
          · have hNotC : ¬(j0 ∈ x :: xr) := fun h => hIn ((List.mem_cons.mp h).resolve_left hjx)
            simp only [hIn, ↓reduceIte] at hSub
            simp only [hNotC, ↓reduceIte, List.foldl_cons, hBne, Bool.false_eq_true, Int.add_zero]
            omega
  have hM := hAux (List.finRange M) 0 0 (List.nodup_finRange M)
  simp only [List.mem_finRange, ↓reduceIte, Int.sub_zero] at hM
  exact hM

private theorem single_obs_disagree_identity (x : Int) (b : Bool) :
    Int.ofNat x.natAbs - (if b then -x else x) = 2 * llrBitDisagree x b := by
  have hAbs : (x.natAbs : Int) = if 0 ≤ x then x else -x := by
    cases x <;> simp [Int.ofNat_eq_natCast] <;> omega
  unfold llrBitDisagree
  simp only [Int.ofNat_eq_natCast, hAbs]
  cases b <;>
    simp only [Bool.false_and, Bool.true_and, Bool.not_false, Bool.not_true,
               Bool.false_eq_true, ↓reduceIte, decide_eq_true_eq] <;>
    split <;> split <;> omega

private theorem obs_fold_mismatch_identity {M : Nat}
    (cand : Fin M → Bool) :
    ∀ (obs : List (Fin M × Int)),
      let sumFn : Fin M → Int := fun idx =>
        obs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) 0
      let absTot : Int :=
        obs.foldl (fun acc (_, x) => acc + Int.ofNat x.natAbs) 0
      absTot - sumFinInt (fun idx => if cand idx then -(sumFn idx) else sumFn idx) =
        2 * obs.foldl (fun acc (idx, x) => acc + llrBitDisagree x (cand idx)) 0 := by
  intro obs
  refine list_reverse_ind_local
    (fun obs =>
      let sumFn : Fin M → Int := fun idx =>
        obs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) 0
      let absTot : Int :=
        obs.foldl (fun acc (_, x) => acc + Int.ofNat x.natAbs) 0
      absTot - sumFinInt (fun idx => if cand idx then -(sumFn idx) else sumFn idx) =
        2 * obs.foldl (fun acc (idx, x) => acc + llrBitDisagree x (cand idx)) 0)
    ?_ ?_ obs
  · dsimp only
    have hSum0 : sumFinInt (fun (_ : Fin M) => (0 : Int)) = 0 := by
      unfold sumFinInt
      have hZ : ∀ xs : List (Fin M), xs.foldl (fun acc (_ : Fin M) => acc + (0 : Int)) 0 = 0 := by
        intro xs; induction xs with | nil => rfl | cons _ xr ih => simpa using ih
      exact hZ (List.finRange M)
    have hFn0 : (fun idx : Fin M => if cand idx then -(0 : Int) else 0) = (fun _ => 0) := by
      funext idx; cases cand idx <;> rfl
    simp only [List.foldl_nil]
    rw [hFn0, hSum0]
    omega
  · intro prev p ih
    rcases p with ⟨j0, x0⟩
    dsimp only at ih ⊢
    simp only [List.foldl_append, List.foldl_cons, List.foldl_nil]
    let prevSum : Fin M → Int := fun idx =>
      prev.foldl (fun acc p => match p with | (j, x) => if j == idx then acc + x else acc) 0
    have hSignedStep :
        (fun idx : Fin M =>
          if cand idx then
            -(if j0 == idx then prevSum idx + x0 else prevSum idx)
          else
            (if j0 == idx then prevSum idx + x0 else prevSum idx)) =
        (fun idx : Fin M =>
          (if cand idx then -(prevSum idx) else prevSum idx) +
          (if j0 == idx then (if cand j0 then -x0 else x0) else 0)) := by
      funext idx
      by_cases hj : j0 == idx
      · have hjEq : j0 = idx := beq_iff_eq.mp hj
        subst hjEq
        simp only [beq_self_eq_true, ↓reduceIte]
        generalize prevSum j0 = s0
        cases cand j0 <;> simp <;> omega
      · simp [hj]
    change (prev.foldl (fun acc p => match p with | (_, x) => acc + Int.ofNat x.natAbs) 0 + Int.ofNat x0.natAbs) -
           sumFinInt (fun idx =>
             if cand idx then
               -(if j0 == idx then prevSum idx + x0 else prevSum idx)
             else
               (if j0 == idx then prevSum idx + x0 else prevSum idx)) =
           2 * (prev.foldl (fun acc p => match p with | (idx, x) => acc + llrBitDisagree x (cand idx)) 0 +
                llrBitDisagree x0 (cand j0))
    rw [hSignedStep, sumFinInt_add_at]
    have hOne := single_obs_disagree_identity x0 (cand j0)
    dsimp only [prevSum] at ih ⊢
    omega
where
  list_reverse_ind_local {α : Type} (P : List α → Prop)
      (hNil : P [])
      (hSnoc : ∀ (xs : List α) (a : α), P xs → P (xs ++ [a])) :
      ∀ xs : List α, P xs := by
    have hAux : ∀ rev : List α, P rev.reverse := by
      intro rev
      induction rev with
      | nil => exact hNil
      | cons a rs ih => rw [List.reverse_cons]; exact hSnoc rs.reverse a ih
    intro xs
    have h := hAux xs.reverse
    rw [List.reverse_reverse] at h
    exact h

private theorem range_add_nodup (base : Nat) :
    ∀ (n : Nat), ((List.range n).map (fun i => base + i)).Nodup
  | 0 => by simp
  | n + 1 => by
      rw [List.range_succ, List.map_append, List.map_singleton]
      rw [List.nodup_append]
      refine ⟨range_add_nodup base n, by simp [List.Nodup], ?_⟩
      intro x hx y hy _
      rw [List.mem_singleton] at hy
      subst hy
      rw [List.mem_map] at hx
      rcases hx with ⟨i, hi, rfl⟩
      have hiLt : i < n := List.mem_range.mp hi
      omega

private theorem nodup_of_map_nodup {α β : Type} (f : α → β) :
    ∀ (xs : List α), (xs.map f).Nodup → xs.Nodup
  | [], _ => List.Pairwise.nil
  | x :: xr, h => by
      simp only [List.map_cons, List.nodup_cons] at h
      exact List.nodup_cons.mpr
        ⟨fun hMem => h.1 (List.mem_map_of_mem hMem), nodup_of_map_nodup f xr h.2⟩

private theorem varaRvExpectedCoords_nodup (k rate rv : Nat) (hrv : rv ≤ 4) :
    (varaRvExpectedCoords k rate rv).Nodup := by
  unfold varaRvExpectedCoords
  have hsHiLe : (varaRvSysInterval k rv).2 ≤ k := by
    unfold varaRvSysInterval
    by_cases h0 : rv == 0
    · simp [h0]
    · simp only [h0, Bool.false_eq_true, ↓reduceIte]
      calc
        rv * (k / 4) ≤ 4 * (k / 4) := Nat.mul_le_mul_right _ hrv
        _ ≤ k := Nat.mul_div_le k 4
  dsimp only
  rw [List.nodup_append]
  refine ⟨range_add_nodup _ _, range_add_nodup _ _, ?_⟩
  intro x hx y hy hxy
  rw [List.mem_map] at hx hy
  rcases hx with ⟨i, hi, rfl⟩
  rcases hy with ⟨j, _, rfl⟩
  have hiLt : i < (varaRvSysInterval k rv).2 - (varaRvSysInterval k rv).1 := List.mem_range.mp hi
  omega

/-- Theorem 60 (`harq_merge_likelihood`):
    Along every accepted HARQ combining trace
    `HarqReachable session sequence k rate looksBudget st allObs allNorms`:
    1. **Mother Length, Valid Lift & Visit Caps (`B2-26`):** `motherLen = 4 * k`, `varaValidK k = true`,
       `st.k = k`, and every coordinate satisfies `st.visits idx <= (if idx < k then 8 else 4)`.
    2. **No `int32` Sum Overflow:** Every signed Q8 accumulator satisfies
       `-262136 <= st.sumQ8 idx <= 262136` (`8 * 32767 = 262136 < 2^31 - 1`).
    3. **Direct Observation Equivalence:** `st.sumQ8`, `st.visits`, `st.totalAbsQ8`, and
       `st.normOffsetQ16` equal direct folds over all accepted observations `allObs` and round
       normalizers `allNorms`.
    4. **Exact Mismatch Likelihood Identity:** For every candidate mother codeword `cand`,
       `st.totalAbsQ8 - \sum_idx (1 - 2 * cand(idx)) * st.sumQ8(idx) = 2 * \sum_{(idx, x) \in allObs} llrBitDisagree(x, cand(idx))`. -/
theorem harq_merge_likelihood {motherLen : Nat}
    (session sequence k rate looksBudget : Nat)
    (st : HarqCombineState motherLen)
    (allObs : List (Fin motherLen × Int))
    (allNorms : List Int)
    (hReach : HarqReachable session sequence k rate looksBudget st allObs allNorms) :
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
        2 * allObs.foldl (fun acc (idx, x) => acc + llrBitDisagree x (cand idx)) 0) := by
  have hStrong :
      motherLen = 4 * k ∧
      varaValidK k = true ∧
      st.k = k ∧
      (∀ p ∈ allObs, -32767 ≤ p.2 ∧ p.2 ≤ 32767) ∧
      (∀ idx : Fin motherLen, st.visits idx ≤ (if idx.val < k then 8 else 4)) ∧
      (∀ idx : Fin motherLen,
        st.sumQ8 idx = allObs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) 0) ∧
      (∀ idx : Fin motherLen,
        st.visits idx = allObs.foldl (fun acc (j, _) => if j == idx then acc + 1 else acc) 0) ∧
      st.totalAbsQ8 = allObs.foldl (fun acc (_, x) => acc + Int.ofNat x.natAbs) 0 ∧
      st.normOffsetQ16 = allNorms.foldl (· + ·) 0 := by
    induction hReach with
    | init hMLen hValK _ _ =>
        dsimp only [harqZeroState]
        refine ⟨hMLen, hValK, rfl, (fun _ h => nomatch h), (fun _ => Nat.zero_le _),
                (fun _ => rfl), (fun _ => rfl), rfl, rfl⟩
    | @step stPrev stNext obsPrev normsPrev inp _ hStep ih =>
        rcases ih with ⟨hMLen, hValK, hkEq, hObsPrevBnd, hVisCapPrev, hSumPrev, hVisPrev, hAbsPrev, hNormPrev⟩
        unfold harqCombineStep at hStep
        split at hStep
        · injection hStep with hE _; nomatch hE
        · split at hStep
          · injection hStep with hE _; nomatch hE
          · cases hNextSt : harqNextRoundStatus stPrev.rate stPrev.lastRound stPrev.seenMask inp.rv inp.rep with
            | errDuplicate => rw [hNextSt] at hStep; injection hStep with hE _; nomatch hE
            | errBadState => rw [hNextSt] at hStep; injection hStep with hE _; nomatch hE
            | errInvalidArg => rw [hNextSt] at hStep; injection hStep with hE _; nomatch hE
            | errCalibration => rw [hNextSt] at hStep; injection hStep with hE _; nomatch hE
            | ok =>
                rw [hNextSt] at hStep
                dsimp only at hStep
                have hUnpack :
                    ¬(inp.obs.map (fun p => p.1.val) !=
                        varaRvExpectedCoords stPrev.k stPrev.rate inp.rv) = true ∧
                    ¬(!inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767))) = true ∧
                    ¬(!inp.obs.all (fun (idx, _) =>
                        decide (stPrev.visits idx + 1 ≤ (if idx.val < stPrev.k then 8 else 4)))) = true ∧
                    { session := stPrev.session, sequence := stPrev.sequence,
                      k := stPrev.k, rate := stPrev.rate, looksBudget := stPrev.looksBudget,
                      lastRound := some (inp.rv, inp.rep),
                      seenMask := stPrev.seenMask ||| (1 <<< (inp.rv * 4 + inp.rep)),
                      sumQ8 := fun idx =>
                        inp.obs.foldl (fun acc (j, x) => if j == idx then acc + x else acc)
                          (stPrev.sumQ8 idx),
                      visits := fun idx =>
                        inp.obs.foldl (fun acc (j, _) => if j == idx then acc + 1 else acc)
                          (stPrev.visits idx),
                      totalAbsQ8 :=
                        stPrev.totalAbsQ8 + inp.obs.foldl (fun acc (_, x) => acc + Int.ofNat x.natAbs) 0,
                      normOffsetQ16 := stPrev.normOffsetQ16 + inp.roundNormQ16 } = stNext := by
                  revert hStep
                  cases (inp.obs.map (fun p => p.1.val) !=
                         varaRvExpectedCoords stPrev.k stPrev.rate inp.rv) with
                  | true =>
                      intro hS; simp only [↓reduceIte] at hS; injection hS with hE _; nomatch hE
                  | false =>
                      cases (!(decide (((if stPrev.k == 128 then 8 else 4) * (5 - stPrev.rate)) ≤ stPrev.looksBudget) &&
                               inp.looks == stPrev.looksBudget)) with
                      | true =>
                          intro hS; simp only [Bool.false_eq_true, ↓reduceIte] at hS; injection hS with hE _; nomatch hE
                      | false =>
                          cases (!inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767))) with
                          | true =>
                              intro hS; simp only [Bool.false_eq_true, ↓reduceIte] at hS; injection hS with hE _; nomatch hE
                          | false =>
                              cases (!inp.obs.all (fun (idx, _) =>
                                       decide (stPrev.visits idx + 1 ≤ (if idx.val < stPrev.k then 8 else 4)))) with
                              | true =>
                                  intro hS; simp only [Bool.false_eq_true, ↓reduceIte] at hS; injection hS with hE _; nomatch hE
                              | false =>
                                  intro hS
                                  simp only [Bool.false_eq_true, ↓reduceIte] at hS
                                  injection hS with _ hStEq
                                  exact ⟨by decide, by decide, by decide, hStEq⟩
                rcases hUnpack with ⟨hNotBadCoords, hNotBadLlr, hNotBadVis, hStEq⟩
                subst hStEq
                have hCoordsEq :
                    inp.obs.map (fun p => p.1.val) =
                      varaRvExpectedCoords stPrev.k stPrev.rate inp.rv := by
                  cases hBne : (inp.obs.map (fun p => p.1.val) !=
                      varaRvExpectedCoords stPrev.k stPrev.rate inp.rv) with
                  | true => exact False.elim (hNotBadCoords hBne)
                  | false => exact bne_eq_false_iff_eq.mp hBne
                have hRvLe4 : inp.rv ≤ 4 := by
                  unfold harqNextRoundStatus at hNextSt
                  split at hNextSt
                  · nomatch hNextSt
                  · rename_i hNotRvBad
                    cases hRvB : (decide (inp.rv ≤ 4 - stPrev.rate) && decide (inp.rep ≤ 3)) with
                    | false =>
                        exfalso; apply hNotRvBad; rw [hRvB]; rfl
                    | true =>
                        rw [Bool.and_eq_true] at hRvB
                        have h1 := of_decide_eq_true hRvB.1
                        omega
                have hInpNd : (inp.obs.map Prod.fst).Nodup := by
                  have hMapEq :
                      (inp.obs.map Prod.fst).map Fin.val =
                        inp.obs.map (fun p => p.1.val) := by
                    rw [List.map_map]; rfl
                  apply nodup_of_map_nodup Fin.val
                  rw [hMapEq, hCoordsEq]
                  exact varaRvExpectedCoords_nodup stPrev.k stPrev.rate inp.rv hRvLe4
                have hAllLlr : ∀ p ∈ inp.obs, -32767 ≤ p.2 ∧ p.2 ≤ 32767 := by
                  cases hA : inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767)) with
                  | false => exfalso; apply hNotBadLlr; rw [hA]; rfl
                  | true =>
                      rw [List.all_eq_true] at hA
                      intro p hp
                      exact of_decide_eq_true (hA p hp)
                have hAllVis :
                    ∀ p ∈ inp.obs,
                      stPrev.visits p.1 + 1 ≤ (if p.1.val < stPrev.k then 8 else 4) := by
                  cases hA : inp.obs.all (fun (idx, _) =>
                      decide (stPrev.visits idx + 1 ≤ (if idx.val < stPrev.k then 8 else 4))) with
                  | false => exfalso; apply hNotBadVis; rw [hA]; rfl
                  | true =>
                      rw [List.all_eq_true] at hA
                      intro p hp
                      exact of_decide_eq_true (hA p hp)
                dsimp only
                refine ⟨hMLen, hValK, hkEq, ?_, ?_, ?_, ?_, ?_, ?_⟩
                · intro p hp
                  rw [List.mem_append] at hp
                  rcases hp with hpOld | hpNew
                  · exact hObsPrevBnd p hpOld
                  · exact hAllLlr p hpNew
                · intro idx
                  apply foldl_vis_nodup_cap idx (if idx.val < k then 8 else 4) inp.obs
                    (stPrev.visits idx) hInpNd (hVisCapPrev idx)
                  intro p hp hEqIdx
                  have hCap := hAllVis p hp
                  rcases p with ⟨j, x⟩
                  dsimp only at hEqIdx hCap
                  subst hEqIdx
                  rw [hkEq] at hCap
                  exact hCap
                · intro idx
                  rw [List.foldl_append, ← hSumPrev idx]
                · intro idx
                  rw [List.foldl_append, ← hVisPrev idx]
                · rw [List.foldl_append, hAbsPrev]
                  have hEqFold :
                      inp.obs.foldl (fun acc (p : Fin motherLen × Int) => acc + Int.ofNat p.2.natAbs)
                        (obsPrev.foldl (fun acc (p : Fin motherLen × Int) => acc + Int.ofNat p.2.natAbs) 0) =
                      obsPrev.foldl (fun acc (p : Fin motherLen × Int) => acc + Int.ofNat p.2.natAbs) 0 +
                      inp.obs.foldl (fun acc (p : Fin motherLen × Int) => acc + Int.ofNat p.2.natAbs) 0 :=
                    foldl_int_add_shift (fun p : Fin motherLen × Int => Int.ofNat p.2.natAbs) inp.obs _
                  exact hEqFold.symm
                · rw [List.foldl_append, List.foldl_cons, List.foldl_nil, hNormPrev]
  rcases hStrong with ⟨hMLen, hValK, hkEq, hAllBnd, hVisCap, hSumEq, hVisEq, hAbsEq, hNormEq⟩
  have hSumNoOverflow : ∀ idx : Fin motherLen, -262136 ≤ st.sumQ8 idx ∧ st.sumQ8 idx ≤ 262136 := by
    intro idx
    have hFoldBound : ∀ (xs : List (Fin motherLen × Int)),
        (∀ p ∈ xs, -32767 ≤ p.2 ∧ p.2 ≤ 32767) →
        let s : Int := xs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) 0
        let v : Nat := xs.foldl (fun acc (j, _) => if j == idx then acc + 1 else acc) 0
        0 - 32767 * (v : Int) ≤ s ∧ s ≤ 32767 * (v : Int) := by
      intro xs
      induction xs with
      | nil => intro _; simp
      | cons p xr ih =>
          intro hB
          rcases p with ⟨j, x⟩
          have hxB : -32767 ≤ x ∧ x ≤ 32767 := hB (j, x) (by simp)
          have hSub := ih (fun q hq => hB q (by simp [hq]))
          dsimp only at hSub ⊢
          simp only [List.foldl_cons]
          by_cases hji : j == idx
          · simp only [hji, ↓reduceIte, Int.zero_add, Nat.zero_add]
            have hS : ∀ (ys : List (Fin motherLen × Int)) (base : Int),
                ys.foldl (fun acc (q, y) => if q == idx then acc + y else acc) base =
                  base + ys.foldl (fun acc (q, y) => if q == idx then acc + y else acc) 0 := by
              intro ys
              induction ys with
              | nil => intro base; simp
              | cons u ur ihu =>
                  intro base
                  rcases u with ⟨q, y⟩
                  simp only [List.foldl_cons]
                  by_cases hq : q == idx
                  · simp only [hq, ↓reduceIte, Int.zero_add]
                    rw [ihu (base + y), ihu y]
                    omega
                  · simp only [hq, Bool.false_eq_true, ↓reduceIte]
                    exact ihu base
            have hV : ∀ (ys : List (Fin motherLen × Int)) (base : Nat),
                ys.foldl (fun acc (q, _) => if q == idx then acc + 1 else acc) base =
                  base + ys.foldl (fun acc (q, _) => if q == idx then acc + 1 else acc) 0 := by
              intro ys
              induction ys with
              | nil => intro base; simp
              | cons u ur ihu =>
                  intro base
                  rcases u with ⟨q, y⟩
                  simp only [List.foldl_cons]
                  by_cases hq : q == idx
                  · simp only [hq, ↓reduceIte, Nat.zero_add]
                    rw [ihu (base + 1), ihu 1]
                    omega
                  · simp only [hq, Bool.false_eq_true, ↓reduceIte]
                    exact ihu base
            rw [hS xr x, hV xr 1]
            generalize xr.foldl (fun acc (q, y) => if q == idx then acc + y else acc) (0 : Int) = sRest at hSub ⊢
            generalize xr.foldl (fun acc (q, _) => if q == idx then acc + 1 else acc) (0 : Nat) = vRest at hSub ⊢
            omega
          · simp only [hji, Bool.false_eq_true, ↓reduceIte]
            exact hSub
    have hB := hFoldBound allObs hAllBnd
    dsimp only at hB
    rw [← hSumEq idx, ← hVisEq idx] at hB
    have hV8 : st.visits idx ≤ 8 := by
      have hc := hVisCap idx
      split at hc <;> omega
    omega
  refine ⟨hMLen, hValK, hkEq, hVisCap, hSumNoOverflow, hSumEq, hVisEq, hAbsEq, hNormEq, ?_⟩
  intro cand
  have hId := obs_fold_mismatch_identity cand allObs
  dsimp only at hId
  have hFnEq : st.sumQ8 = (fun idx => allObs.foldl (fun acc (j, x) => if j == idx then acc + x else acc) 0) := by
    funext idx; exact hSumEq idx
  rw [hAbsEq, hFnEq]
  exact hId

/-! ### 8. HARQ Validate-Before-Write & Exact Production Status Mapping (Theorem 61) -/

/-- Theorem 61 (`harq_replay_no_change`):
    Mirrors `bobcat_vara_hf_combine` (`src/vara_hf/engine.cpp:3297-3442`, `B2-27` / `BOB-09`):
    1. **Universal Validate-Before-Write Preservation:** Whenever `(harqCombineStep st inp).1 != .ok`,
       the persistent HARQ state `(harqCombineStep st inp).2` equals `st` unchanged.
    2. **Exact Production Guard Order & Status Codes:**
       - Non-DATA `kind != 0` returns `(.errInvalidArg, st)`.
       - Session/sequence/`k`/rate/`motherLen = 4 * k` mismatch returns `(.errBadState, st)`.
       - Out-of-range `(rv, rep)` returns `(.errInvalidArg, st)`.
       - Previously seen `(rv, rep)` in `st.seenMask` returns `(.errDuplicate, st)`, whereas
         missing initial `(0, 0)` or any unseen non-adjacent `(rv, rep)` (including unseen lower-RV
         `(0, 1)` after `(0, 0), (1, 0)`) returns `(.errBadState, st)`.
       - Malformed RV coordinate count/schedule (`!= varaRvExpectedCoords`) returns `(.errInvalidArg, st)`.
       - Insufficient `looksBudget` (`< (k == 128 ? 8 : 4) * (5 - rate)`) or policy `looks != st.looksBudget`
         returns `(.errCalibration, st)`.
       - Out-of-range LLR returns `(.errInvalidArg, st)`, and visit-cap overflow (`8` sys / `4` par)
         returns `(.errBadState, st)`. -/
theorem harq_replay_no_change {motherLen : Nat}
    (st : HarqCombineState motherLen)
    (inp : HarqRoundInput motherLen) :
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
         harqCombineStep st inp = (HarqStatus.errBadState, st)))) := by
  have hNoChange : (harqCombineStep st inp).1 ≠ HarqStatus.ok → (harqCombineStep st inp).2 = st := by
    unfold harqCombineStep
    cases (inp.kind != 0) with
    | true => intro _; rfl
    | false =>
        simp only [Bool.false_eq_true, ↓reduceIte]
        cases (!(inp.session == st.session &&
                 inp.sequence == st.sequence &&
                 inp.k == st.k &&
                 inp.rate == st.rate &&
                 decide (motherLen = 4 * st.k) &&
                 varaValidK st.k &&
                 decide (st.rate ≤ 4))) with
        | true => intro _; rfl
        | false =>
            simp only [Bool.false_eq_true, ↓reduceIte]
            cases harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep with
            | errDuplicate => intro _; rfl
            | errBadState => intro _; rfl
            | errInvalidArg => intro _; rfl
            | errCalibration => intro _; rfl
            | ok =>
                dsimp only
                cases (inp.obs.map (fun p => p.1.val) != varaRvExpectedCoords st.k st.rate inp.rv) with
                | true => intro _; rfl
                | false =>
                    simp only [Bool.false_eq_true, ↓reduceIte]
                    cases (!(decide (((if st.k == 128 then 8 else 4) * (5 - st.rate)) ≤ st.looksBudget) &&
                             inp.looks == st.looksBudget)) with
                    | true => intro _; rfl
                    | false =>
                        simp only [Bool.false_eq_true, ↓reduceIte]
                        cases (!inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767))) with
                        | true => intro _; rfl
                        | false =>
                            simp only [Bool.false_eq_true, ↓reduceIte]
                            cases (!inp.obs.all (fun (idx, _) =>
                                     decide (st.visits idx + 1 ≤ (if idx.val < st.k then 8 else 4)))) with
                            | true => intro _; rfl
                            | false =>
                                simp only [Bool.false_eq_true, ↓reduceIte]
                                intro hNeOk
                                exact False.elim (hNeOk rfl)
  have hHdrTrue :
      inp.session = st.session → inp.sequence = st.sequence →
      inp.k = st.k → inp.rate = st.rate →
      motherLen = 4 * st.k → varaValidK st.k = true → st.rate ≤ 4 →
      (!(inp.session == st.session &&
         inp.sequence == st.sequence &&
         inp.k == st.k &&
         inp.rate == st.rate &&
         decide (motherLen = 4 * st.k) &&
         varaValidK st.k &&
         decide (st.rate ≤ 4))) = false := by
    intro h1 h2 h3 h4 h5 h6 h7
    simp [h1, h2, h3, h4, h5, h6, h7]
  refine ⟨hNoChange, ?_, ?_, ?_, ?_, ?_, ?_⟩
  · intro hkNe
    unfold harqCombineStep
    rw [bne_iff_ne.mpr hkNe]
    rfl
  · intro hk0 hBad
    unfold harqCombineStep
    have hkF : (inp.kind != 0) = false := bne_eq_false_iff_eq.mpr hk0
    rw [hkF]
    have hBadT :
        (!(inp.session == st.session &&
           inp.sequence == st.sequence &&
           inp.k == st.k &&
           inp.rate == st.rate &&
           decide (motherLen = 4 * st.k) &&
           varaValidK st.k &&
           decide (st.rate ≤ 4))) = true := by
      rcases hBad with h | h | h | h | h | h | h
      · simp [beq_false_of_ne h]
      · simp [beq_false_of_ne h]
      · simp [beq_false_of_ne h]
      · simp [beq_false_of_ne h]
      · simp [decide_eq_false h]
      · simp [h]
      · simp [decide_eq_false h]
    simp only [Bool.false_eq_true, ↓reduceIte, hBadT]
  · intro hk0 h1 h2 h3 h4 h5 h6 h7 hRvBad
    unfold harqCombineStep
    rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
    simp only [Bool.false_eq_true, ↓reduceIte]
    have hNext : harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep = HarqStatus.errInvalidArg := by
      unfold harqNextRoundStatus
      have hDecF : (decide (inp.rv ≤ 4 - st.rate) && decide (inp.rep ≤ 3)) = false := by
        cases hc1 : decide (inp.rv ≤ 4 - st.rate) <;> cases hc2 : decide (inp.rep ≤ 3)
        · rfl
        · rfl
        · rfl
        · exact False.elim (hRvBad ⟨of_decide_eq_true hc1, of_decide_eq_true hc2⟩)
      simp [hDecF]
    rw [hNext]
  · intro lastRv lastRep hk0 h1 h2 h3 h4 h5 h6 h7 hRvLe hRepLe hLast
    constructor
    · intro hSeenNz
      unfold harqCombineStep
      rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
      simp only [Bool.false_eq_true, ↓reduceIte]
      have hNext : harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep = HarqStatus.errDuplicate := by
        unfold harqNextRoundStatus
        simp [hRvLe, hRepLe, hLast, bne_iff_ne.mpr hSeenNz]
      rw [hNext]
    · intro hSeenZero hNotAdj
      unfold harqCombineStep
      rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
      simp only [Bool.false_eq_true, ↓reduceIte]
      have hNext : harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep = HarqStatus.errBadState := by
        unfold harqNextRoundStatus
        have hSeenF : ((st.seenMask &&& (1 <<< (inp.rv * 4 + inp.rep))) != 0) = false :=
          bne_eq_false_iff_eq.mpr hSeenZero
        have hAdjF : ((inp.rv == lastRv && inp.rep == lastRep + 1) || (inp.rv == lastRv + 1 && inp.rep == 0)) = false := by
          cases ha : (inp.rv == lastRv && inp.rep == lastRep + 1) <;>
          cases hb : (inp.rv == lastRv + 1 && inp.rep == 0)
          · rfl
          · exfalso; rw [Bool.and_eq_true, beq_iff_eq, beq_iff_eq] at hb; exact hNotAdj (Or.inr hb)
          · exfalso; rw [Bool.and_eq_true, beq_iff_eq, beq_iff_eq] at ha; exact hNotAdj (Or.inl ha)
          · exfalso; rw [Bool.and_eq_true, beq_iff_eq, beq_iff_eq] at ha; exact hNotAdj (Or.inl ha)
        simp [hRvLe, hRepLe, hLast, hSeenF, hAdjF]
      rw [hNext]
  · intro hk0 h1 h2 h3 h4 h5 h6 h7 hRvLe hRepLe hNone hNot00
    unfold harqCombineStep
    rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
    simp only [Bool.false_eq_true, ↓reduceIte]
    have hNext : harqNextRoundStatus st.rate st.lastRound st.seenMask inp.rv inp.rep = HarqStatus.errBadState := by
      unfold harqNextRoundStatus
      have h00F : (inp.rv == 0 && inp.rep == 0) = false := by
        rcases hNot00 with hne | hne
        · simp [beq_false_of_ne hne]
        · simp [beq_false_of_ne hne]
      simp [hRvLe, hRepLe, hNone, h00F]
    rw [hNext]
  · intro hk0 h1 h2 h3 h4 h5 h6 h7 hNextOk
    refine ⟨?_, ?_, ?_⟩
    · intro hCoordsNe
      unfold harqCombineStep
      rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
      simp only [Bool.false_eq_true, ↓reduceIte, hNextOk, bne_iff_ne.mpr hCoordsNe]
    · intro hCoordsEq hCalBad
      unfold harqCombineStep
      rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
      simp only [Bool.false_eq_true, ↓reduceIte, hNextOk, bne_eq_false_iff_eq.mpr hCoordsEq]
      have hCalT :
          (!(decide (((if st.k == 128 then 8 else 4) * (5 - st.rate)) ≤ st.looksBudget) &&
             inp.looks == st.looksBudget)) = true := by
        rcases hCalBad with hL | hNe
        · rw [decide_eq_false hL]; rfl
        · rw [beq_false_of_ne hNe, Bool.and_false]; rfl
      rw [hCalT]; simp only [↓reduceIte]
    · intro hCoordsEq hLooksGe hLooksEq hLlrOk hVisOverflow
      unfold harqCombineStep
      rw [bne_eq_false_iff_eq.mpr hk0, hHdrTrue h1 h2 h3 h4 h5 h6 h7]
      simp only [Bool.false_eq_true, ↓reduceIte, hNextOk, bne_eq_false_iff_eq.mpr hCoordsEq]
      have hCalF :
          (!(decide (((if st.k == 128 then 8 else 4) * (5 - st.rate)) ≤ st.looksBudget) &&
             inp.looks == st.looksBudget)) = false := by
        rw [decide_eq_true hLooksGe, beq_iff_eq.mpr hLooksEq]; rfl
      have hLlrF : (!inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767))) = false := by
        have hAllT : inp.obs.all (fun (_, x) => decide (-32767 ≤ x ∧ x ≤ 32767)) = true := by
          rw [List.all_eq_true]
          intro p hp
          exact decide_eq_true (hLlrOk p hp)
        rw [hAllT]; rfl
      have hVisT :
          (!inp.obs.all (fun (idx, _) =>
             decide (st.visits idx + 1 ≤ (if idx.val < st.k then 8 else 4)))) = true := by
        rcases hVisOverflow with ⟨p, hp, hNotCap⟩
        cases hAllV : inp.obs.all (fun (idx, _) =>
            decide (st.visits idx + 1 ≤ (if idx.val < st.k then 8 else 4))) with
        | false => rfl
        | true =>
            rw [List.all_eq_true] at hAllV
            exact False.elim (hNotCap (of_decide_eq_true (hAllV p hp)))
      rw [hCalF, hLlrF, hVisT]; simp only [Bool.false_eq_true, ↓reduceIte]

end BobcatBounds
