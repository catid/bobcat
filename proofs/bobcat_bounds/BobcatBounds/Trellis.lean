/-
  BobcatBounds/Trellis.lean
  Zero-Mathlib Lean 4 proofs of Milestone 4 reduced syndrome-cut trellis, acyclic Viterbi
  list partition, tail-biting WAVA circular trace & fixed-point optimality, and FM0/Miller
  line-code trellis ML obligations (Section 6.8):
    - 49 `syndrome_cut_ml`
    - 50 `viterbi_list_partition`
    - 51 `wava_trace_closed`
    - 52 `wava_fixed_point_sound`
    - 53 `line_trellis_ml`
    - 66 `wava_second_path_gap_ml`
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures

namespace BobcatBounds

set_option maxRecDepth 200000
set_option maxHeartbeats 800000

/-! ### 1. Descending MSB-Pivot `GF(2)` Echelon Basis & Theorem 49 (`syndrome_cut_ml`) -/

private theorem nat_xor_def (a b : Nat) : Nat.xor a b = a ^^^ b := rfl

private def hasTopBit (m x : Nat) : Prop :=
  x.testBit m = true ∧ ∀ k : Nat, m < k → x.testBit k = false

private theorem nat_lt_two_pow_self : ∀ x : Nat, x < 2 ^ x
  | 0 => by decide
  | x + 1 => by
      have h := nat_lt_two_pow_self x
      rw [Nat.pow_succ]
      omega

private theorem exists_hasTopBit_below :
    ∀ (K x : Nat), (∀ k : Nat, K ≤ k → x.testBit k = false) → x ≠ 0 →
      ∃ m : Nat, m < K ∧ hasTopBit m x
  | 0, x, hZero, hNz => by
      exfalso
      apply hNz
      apply Nat.eq_of_testBit_eq
      intro k
      rw [Nat.zero_testBit]
      exact hZero k (Nat.zero_le k)
  | s + 1, x, hZero, hNz => by
      cases hxs : x.testBit s
      · rcases exists_hasTopBit_below s x
          (fun k hk => by
            by_cases hks : k = s
            · subst hks; exact hxs
            · exact hZero k (by omega))
          hNz with ⟨m, hmLt, hTop⟩
        exact ⟨m, Nat.lt_trans hmLt (Nat.lt_succ_self s), hTop⟩
      · refine ⟨s, Nat.lt_succ_self s, hxs, ?_⟩
        intro k hsk
        exact hZero k (by omega)

private theorem exists_hasTopBit {x : Nat} (hx : x ≠ 0) :
    ∃ m : Nat, hasTopBit m x := by
  have hHigh : ∀ k : Nat, x ≤ k → x.testBit k = false := by
    intro k hxk
    exact Nat.testBit_lt_two_pow
      (Nat.lt_of_lt_of_le (nat_lt_two_pow_self x) (Nat.pow_le_pow_right (by decide) hxk))
  rcases exists_hasTopBit_below x x hHigh hx with ⟨m, _, hTop⟩
  exact ⟨m, hTop⟩

private theorem hasTopBit_unique {m1 m2 x : Nat}
    (h1 : hasTopBit m1 x) (h2 : hasTopBit m2 x) : m1 = m2 := by
  by_cases hEq : m1 = m2
  · exact hEq
  · by_cases hlt : m1 < m2
    · have hF := h1.2 m2 hlt
      rw [h2.1] at hF
      nomatch hF
    · have hF := h2.2 m1 (by omega)
      rw [h1.1] at hF
      nomatch hF

private theorem nat_lt_of_top_diff {m u v : Nat}
    (hAbove : ∀ k : Nat, m < k → u.testBit k = v.testBit k)
    (huF : u.testBit m = false)
    (hvT : v.testBit m = true) :
    u < v := by
  let P := 2 ^ (m + 1)
  have hDivEq : u / P = v / P := by
    dsimp only [P]
    rw [← Nat.shiftRight_eq_div_pow, ← Nat.shiftRight_eq_div_pow]
    apply Nat.eq_of_testBit_eq
    intro j
    rw [Nat.testBit_shiftRight, Nat.testBit_shiftRight]
    exact hAbove (m + 1 + j) (by omega)
  have huModEq : u % P = u % (2 ^ m) := by
    dsimp only [P]
    apply Nat.eq_of_testBit_eq
    intro k
    rw [Nat.testBit_mod_two_pow, Nat.testBit_mod_two_pow]
    by_cases hkm : k < m
    · have hkm1 : k < m + 1 := by omega
      simp [hkm, hkm1]
    · by_cases hEq : k = m
      · subst hEq
        have hLt1 : k < k + 1 := Nat.lt_succ_self k
        have hNotLt : ¬(k < k) := Nat.lt_irrefl k
        simp [hLt1, hNotLt, huF]
      · have hNot1 : ¬(k < m + 1) := by omega
        simp [hkm, hNot1]
  have huModLt : u % P < 2 ^ m := by
    rw [huModEq]
    exact Nat.mod_lt u (Nat.pow_pos (by decide))
  have hvModGe : 2 ^ m ≤ v % P := by
    apply Classical.byContradiction
    intro hNotLe
    have hLt : v % P < 2 ^ m := by omega
    have hBitF : (v % P).testBit m = false := Nat.testBit_lt_two_pow hLt
    dsimp only [P] at hBitF
    rw [Nat.testBit_mod_two_pow] at hBitF
    have hmLt1 : m < m + 1 := Nat.lt_succ_self m
    simp [hmLt1, hvT] at hBitF
  have huDecomp := (Nat.div_add_mod u P).symm
  have hvDecomp := (Nat.div_add_mod v P).symm
  have hPdef : P = 2 ^ m + 2 ^ m := by
    dsimp only [P]; rw [Nat.pow_succ]; omega
  rw [hDivEq] at huDecomp
  omega

private theorem xor_lt_iff_testBit {m b : Nat} (hb : hasTopBit m b) (x : Nat) :
    (x ^^^ b < x) ↔ (x.testBit m = true) := by
  have hAbove : ∀ k : Nat, m < k → (x ^^^ b).testBit k = x.testBit k := by
    intro k hmk
    rw [Nat.testBit_xor, hb.2 k hmk, Bool.xor_false]
  cases hxm : x.testBit m
  · constructor
    · intro hLt
      have hGt : x < x ^^^ b :=
        nat_lt_of_top_diff (fun k hmk => (hAbove k hmk).symm)
          hxm (by rw [Nat.testBit_xor, hxm, hb.1]; rfl)
      omega
    · intro hT; nomatch hT
  · constructor
    · intro _; rfl
    · intro _
      exact nat_lt_of_top_diff hAbove
        (by rw [Nat.testBit_xor, hxm, hb.1]; rfl) hxm

private theorem lt_of_hasTopBit_lt {ma mb a b : Nat}
    (ha : hasTopBit ma a) (hb : hasTopBit mb b) (hLt : ma < mb) :
    a < b := by
  apply @nat_lt_of_top_diff mb
  · intro k hmk
    rw [ha.2 k (by omega), hb.2 k hmk]
  · exact ha.2 mb hLt
  · exact hb.1

private theorem inColSpan_zero : ∀ cols : List Nat, inColSpan cols 0
  | [] => ⟨[], rfl, rfl⟩
  | _ :: cs => by
      rcases inColSpan_zero cs with ⟨bs, hL, hS⟩
      exact ⟨false :: bs, by simp [hL], by simp [directColsSyndrome, hS]⟩

private theorem directColsSyndrome_xor :
    ∀ (cols : List Nat) (b1 b2 : List Bool),
      b1.length = cols.length → b2.length = cols.length →
      directColsSyndrome cols (boolListXor b1 b2) =
        (directColsSyndrome cols b1) ^^^ (directColsSyndrome cols b2)
  | [], [], [], _, _ => rfl
  | c :: cs, x :: xs, y :: ys, h1, h2 => by
      simp only [List.length_cons] at h1 h2
      simp only [boolListXor, directColsSyndrome, nat_xor_def]
      rw [directColsSyndrome_xor cs xs ys (by omega) (by omega)]
      have hHead : (if xor x y then c else 0) = (if x then c else 0) ^^^ (if y then c else 0) := by
        cases x <;> cases y <;> simp [Nat.xor_self]
      rw [hHead]
      -- Rearrange (A ^^^ B) ^^^ (C ^^^ D) = (A ^^^ C) ^^^ (B ^^^ D)
      rw [Nat.xor_assoc, ← Nat.xor_assoc (if y then c else 0),
          Nat.xor_comm (if y then c else 0) (directColsSyndrome cs xs),
          Nat.xor_assoc (directColsSyndrome cs xs), ← Nat.xor_assoc]
  | _ :: _, [], _, h1, _ => by simp at h1
  | _ :: _, _ :: _, [], _, h2 => by simp at h2
  | [], _ :: _, _, h1, _ => by simp at h1

private theorem boolListXor_length :
    ∀ (b1 b2 : List Bool), b1.length = b2.length → (boolListXor b1 b2).length = b1.length
  | [], [], _ => rfl
  | _ :: xs, _ :: ys, h => by
      simp only [List.length_cons] at h
      simp [boolListXor, boolListXor_length xs ys (by omega)]
  | [], _ :: _, h => by simp at h
  | _ :: _, [], h => by simp at h

private theorem inColSpan_xor {cols : List Nat} {s1 s2 : Nat}
    (h1 : inColSpan cols s1) (h2 : inColSpan cols s2) :
    inColSpan cols (s1 ^^^ s2) := by
  rcases h1 with ⟨b1, hL1, rfl⟩
  rcases h2 with ⟨b2, hL2, rfl⟩
  exact ⟨boolListXor b1 b2,
         (boolListXor_length b1 b2 (hL1.trans hL2.symm)).trans hL1,
         directColsSyndrome_xor cols b1 b2 hL1 hL2⟩

private theorem inColSpan_mem {cols : List Nat} :
    ∀ {c : Nat}, c ∈ cols → inColSpan cols c
  | _, hm => by
      induction cols with
      | nil => nomatch hm
      | cons h hs ih =>
          rcases List.mem_cons.mp hm with rfl | hTail
          · rcases inColSpan_zero hs with ⟨bs, hL, hS⟩
            exact ⟨true :: bs, by simp [hL], by simp [directColsSyndrome, hS]⟩
          · rcases ih hTail with ⟨bs, hL, hS⟩
            exact ⟨false :: bs, by simp [hL], by simp [directColsSyndrome, hS]⟩

private theorem inColSpan_mono {A B : List Nat} (hSub : ∀ c ∈ A, inColSpan B c) :
    ∀ {s : Nat}, inColSpan A s → inColSpan B s := by
  induction A with
  | nil =>
      intro s ⟨bs, hL, hS⟩
      cases bs with
      | nil =>
          simp only [directColsSyndrome] at hS
          rw [← hS]
          exact inColSpan_zero B
      | cons _ _ => simp at hL
  | cons a as ih =>
      intro s ⟨bs, hL, hS⟩
      cases bs with
      | nil => simp at hL
      | cons b br =>
          simp only [List.length_cons] at hL
          simp only [directColsSyndrome, nat_xor_def] at hS
          rw [← hS]
          have hRest : inColSpan B (directColsSyndrome as br) :=
            ih (fun c hc => hSub c (by simp [hc])) ⟨br, by omega, rfl⟩
          cases b
          · simp [hRest]
          · simp only [↓reduceIte]
            exact inColSpan_xor (hSub a (by simp)) hRest

/-- Descending MSB-pivot echelon structure on `(pivs, basis)`. -/
private inductive IsEchelon : List Nat → List Nat → Prop where
  | nil : IsEchelon [] []
  | cons (p : Nat) (b : Nat) (ps bs : List Nat) :
      hasTopBit p b →
      (∀ q ∈ ps, q < p) →
      IsEchelon ps bs →
      IsEchelon (p :: ps) (b :: bs)

private theorem echelon_high_zero :
    ∀ {ps bs : List Nat}, IsEchelon ps bs →
      ∀ (k : Nat), (∀ q ∈ ps, q < k) →
      ∀ b ∈ bs, b.testBit k = false
  | [], [], .nil, _, _, _, hb => nomatch hb
  | p :: ps, b :: bs, .cons _ _ _ _ hTop _ hSub, k, hAllLt, x, hx => by
      rcases List.mem_cons.mp hx with rfl | hTail
      · exact hTop.2 k (hAllLt p (by simp))
      · exact echelon_high_zero hSub k (fun q hq => hAllLt q (by simp [hq])) x hTail

private theorem echelon_syndrome_high_zero :
    ∀ {ps bs : List Nat}, IsEchelon ps bs →
      ∀ (k : Nat), (∀ q ∈ ps, q < k) →
      ∀ (bits : List Bool), (directColsSyndrome bs bits).testBit k = false
  | [], [], .nil, _, _, bits => by
      cases bits <;> simp [directColsSyndrome]
  | p :: ps, b :: bs, .cons _ _ _ _ hTop hRestLt hSub, k, hAllLt, bits => by
      cases bits with
      | nil => simp [directColsSyndrome]
      | cons c cs =>
          simp only [directColsSyndrome, nat_xor_def, Nat.testBit_xor]
          have hTail := echelon_syndrome_high_zero hSub k
            (fun q hq => hAllLt q (by simp [hq])) cs
          rw [hTail, Bool.xor_false]
          cases c
          · simp
          · exact hTop.2 k (hAllLt p (by simp))

private theorem echelon_indep :
    ∀ {ps bs : List Nat}, IsEchelon ps bs →
      ∀ (bits : List Bool), bits.length = bs.length →
      (∀ q ∈ ps, (directColsSyndrome bs bits).testBit q = false) →
      ∀ c ∈ bits, c = false
  | [], [], .nil, [], _, _ => fun _ h => nomatch h
  | [], [], .nil, _ :: _, hL, _ => by simp at hL
  | _ :: _, _ :: _, .cons _ _ _ _ _ _ _, [], hL, _ => by simp at hL
  | p :: ps, b :: bs, .cons _ _ _ _ hTop hLt hSub, c :: cs, hL, hZeroPivs => by
      simp only [List.length_cons] at hL
      have hp0 := hZeroPivs p (by simp)
      simp only [directColsSyndrome, nat_xor_def, Nat.testBit_xor] at hp0
      have hTailP : (directColsSyndrome bs cs).testBit p = false :=
        echelon_syndrome_high_zero hSub p hLt cs
      rw [hTailP, Bool.xor_false] at hp0
      have hcF : c = false := by
        cases c
        · rfl
        · simp [hTop.1] at hp0
      subst hcF
      intro z hz
      rcases List.mem_cons.mp hz with rfl | hInCs
      · rfl
      · apply echelon_indep hSub cs (by omega) _ z hInCs
        intro q hq
        have hq0 := hZeroPivs q (by simp [hq])
        simp only [directColsSyndrome, ↓reduceIte, Bool.false_eq_true, nat_xor_def, Nat.zero_xor] at hq0
        exact hq0

private theorem echelon_reduce_props :
    ∀ {ps bs : List Nat}, IsEchelon ps bs →
      ∀ x : Nat,
        inColSpan bs (x ^^^ gf2ReduceByBasis x bs) ∧
        (∀ q ∈ ps, (gf2ReduceByBasis x bs).testBit q = false) ∧
        (∀ k : Nat, (∀ q ∈ ps, q < k) → (gf2ReduceByBasis x bs).testBit k = x.testBit k)
  | [], [], .nil, x => by
      dsimp only [gf2ReduceByBasis, List.foldl_nil]
      rw [Nat.xor_self]
      exact ⟨inColSpan_zero [], (fun _ h => nomatch h), fun _ _ => rfl⟩
  | p :: ps, b :: bs, .cons _ _ _ _ hTop hLt hSub, x => by
      dsimp only [gf2ReduceByBasis, List.foldl_cons]
      let x1 := if x ^^^ b < x then x ^^^ b else x
      change inColSpan (b :: bs) (x ^^^ gf2ReduceByBasis x1 bs) ∧
        (∀ q ∈ p :: ps, (gf2ReduceByBasis x1 bs).testBit q = false) ∧
        (∀ k : Nat, (∀ q ∈ p :: ps, q < k) → (gf2ReduceByBasis x1 bs).testBit k = x.testBit k)
      rcases echelon_reduce_props hSub x1 with ⟨hSpan1, hClear1, hKeep1⟩
      have hx1BitP : x1.testBit p = false := by
        dsimp only [x1]
        by_cases hCond : x ^^^ b < x
        · simp only [hCond, ↓reduceIte, Nat.testBit_xor]
          have hxT : x.testBit p = true := (xor_lt_iff_testBit hTop x).mp hCond
          rw [hxT, hTop.1]; rfl
        · simp only [hCond, ↓reduceIte]
          cases hxp : x.testBit p
          · rfl
          · exfalso; exact hCond ((xor_lt_iff_testBit hTop x).mpr hxp)
      have hStepSpan : inColSpan (b :: bs) (x ^^^ x1) := by
        dsimp only [x1]
        by_cases hCond : x ^^^ b < x
        · simp only [hCond, ↓reduceIte]
          have hEqB : x ^^^ (x ^^^ b) = b := by
            rw [← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor]
          rw [hEqB]
          exact inColSpan_mem (by simp)
        · simp only [hCond, ↓reduceIte, Nat.xor_self]
          exact inColSpan_zero (b :: bs)
      have hLiftSpan1 : inColSpan (b :: bs) (x1 ^^^ gf2ReduceByBasis x1 bs) :=
        inColSpan_mono (fun c hc => inColSpan_mem (by simp [hc])) hSpan1
      have hComb : x ^^^ gf2ReduceByBasis x1 bs =
          (x ^^^ x1) ^^^ (x1 ^^^ gf2ReduceByBasis x1 bs) := by
        rw [Nat.xor_assoc, ← Nat.xor_assoc x1 x1, Nat.xor_self, Nat.zero_xor]
      refine ⟨hComb ▸ inColSpan_xor hStepSpan hLiftSpan1, ?_, ?_⟩
      · intro q hq
        rcases List.mem_cons.mp hq with rfl | hqTail
        · rw [hKeep1 q hLt]
          exact hx1BitP
        · exact hClear1 q hqTail
      · intro k hkAll
        rw [hKeep1 k (fun q hq => hkAll q (by simp [hq]))]
        dsimp only [x1]
        have hpk : p < k := hkAll p (by simp)
        by_cases hCond : x ^^^ b < x
        · simp only [hCond, ↓reduceIte, Nat.testBit_xor, hTop.2 k hpk, Bool.xor_false]
        · simp only [hCond, ↓reduceIte]

private theorem echelon_reduce_zero_iff {ps bs : List Nat}
    (hEch : IsEchelon ps bs) (x : Nat) :
    gf2ReduceByBasis x bs = 0 ↔ inColSpan bs x := by
  rcases echelon_reduce_props hEch x with ⟨hDiffSpan, hClearPivs, hKeep⟩
  constructor
  · intro hZero
    rw [hZero, Nat.xor_zero] at hDiffSpan
    exact hDiffSpan
  · intro hxSpan
    have hRedSpan : inColSpan bs (gf2ReduceByBasis x bs) := by
      have hEq : gf2ReduceByBasis x bs = x ^^^ (x ^^^ gf2ReduceByBasis x bs) := by
        rw [← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor]
      rw [hEq]
      exact inColSpan_xor hxSpan hDiffSpan
    rcases hRedSpan with ⟨bits, hL, hSyn⟩
    rw [← hSyn] at hClearPivs ⊢
    have hAllFalse := echelon_indep hEch bits hL hClearPivs
    clear hSyn hKeep hClearPivs hDiffSpan hxSpan hEch ps
    induction bs generalizing bits with
    | nil =>
        cases bits <;> rfl
    | cons b br ih =>
        cases bits with
        | nil => simp at hL
        | cons c cr =>
            simp only [List.length_cons] at hL
            have hc0 : c = false := hAllFalse c (by simp)
            subst hc0
            simp only [directColsSyndrome, Bool.false_eq_true, ↓reduceIte, nat_xor_def, Nat.zero_xor]
            exact ih cr (by omega) (fun z hz => hAllFalse z (List.mem_cons.mpr (Or.inr hz)))

private theorem echelon_insert_props :
    ∀ {ps bs : List Nat}, IsEchelon ps bs →
      ∀ x : Nat,
        ∃ ps' : List Nat,
          IsEchelon ps' (gf2BasisInsert x bs) ∧
          (∀ q ∈ ps', (∃ q0 ∈ ps, q = q0) ∨ (∀ k : Nat, x.testBit k = false → (∀ b ∈ bs, b.testBit k = false) → q ≠ k)) ∧
          (∀ s : Nat, inColSpan (gf2BasisInsert x bs) s ↔ inColSpan (x :: bs) s)
  | [], [], .nil, x => by
      by_cases hx0 : x == 0
      · have hxEq : x = 0 := beq_iff_eq.mp hx0
        subst hxEq
        have hIns : gf2BasisInsert 0 [] = [] := rfl
        rw [hIns]
        refine ⟨[], .nil, (fun _ h => nomatch h), ?_⟩
        intro s
        constructor
        · exact inColSpan_mono (fun c hc => False.elim (List.not_mem_nil hc))
        · exact inColSpan_mono (fun c hc => by
            rcases List.mem_cons.mp hc with rfl | hF
            · exact inColSpan_zero []
            · exact False.elim (List.not_mem_nil hF))
      · have hxNe : x ≠ 0 := fun e => hx0 (beq_iff_eq.mpr e)
        have hIns : gf2BasisInsert x [] = [x] := by
          unfold gf2BasisInsert; simp [hx0]
        rw [hIns]
        rcases exists_hasTopBit hxNe with ⟨px, hTopX⟩
        refine ⟨[px], .cons px x [] [] hTopX (fun _ h => nomatch h) .nil, ?_, fun _ => Iff.rfl⟩
        intro q hq
        simp only [List.mem_singleton] at hq
        subst hq
        right
        intro k hxk _ hEq
        subst hEq
        rw [hTopX.1] at hxk
        nomatch hxk
  | p :: ps, b :: bs, .cons _ _ _ _ hTopB hLtPs hSub, x => by
      by_cases hx0 : x == 0
      · have hxEq : x = 0 := beq_iff_eq.mp hx0
        subst hxEq
        have hIns : gf2BasisInsert 0 (b :: bs) = b :: bs := rfl
        rw [hIns]
        refine ⟨p :: ps, .cons p b ps bs hTopB hLtPs hSub,
                fun q hq => Or.inl ⟨q, hq, rfl⟩, ?_⟩
        intro s
        constructor
        · exact inColSpan_mono (fun c hc => inColSpan_mem (by simp [hc]))
        · exact inColSpan_mono (fun c hc => by
            rcases List.mem_cons.mp hc with rfl | hTail
            · exact inColSpan_zero (b :: bs)
            · exact inColSpan_mem hTail)
      · let xRed := if x ^^^ b < x then x ^^^ b else x
        have hInsDef : gf2BasisInsert x (b :: bs) =
            (if xRed == 0 then b :: bs
             else if b < xRed then xRed :: b :: bs
             else b :: gf2BasisInsert xRed bs) := by
          conv => lhs; unfold gf2BasisInsert
          simp only [hx0, Bool.false_eq_true, ↓reduceIte]
          rfl
        rw [hInsDef]
        -- Span equivalence between (x :: b :: bs) and (xRed :: b :: bs)
        have hSpanRedIff : ∀ s : Nat, inColSpan (xRed :: b :: bs) s ↔ inColSpan (x :: b :: bs) s := by
          intro s
          have hXredIn : inColSpan (x :: b :: bs) xRed := by
            dsimp only [xRed]
            by_cases hC : x ^^^ b < x
            · simp only [hC, ↓reduceIte]
              exact inColSpan_xor (inColSpan_mem (by simp)) (inColSpan_mem (by simp))
            · simp only [hC, ↓reduceIte]
              exact inColSpan_mem (by simp)
          have hXIn : inColSpan (xRed :: b :: bs) x := by
            dsimp only [xRed]
            by_cases hC : x ^^^ b < x
            · simp only [hC, ↓reduceIte]
              have hEqX : x = (x ^^^ b) ^^^ b := by
                rw [Nat.xor_assoc, Nat.xor_self, Nat.xor_zero]
              conv => rhs; rw [hEqX]
              exact inColSpan_xor (inColSpan_mem (by simp)) (inColSpan_mem (by simp))
            · simp only [hC, ↓reduceIte]
              exact inColSpan_mem (by simp)
          constructor
          · exact inColSpan_mono (fun c hc => by
              rcases List.mem_cons.mp hc with rfl | hTail
              · exact hXredIn
              · exact inColSpan_mem (by simp [hTail]))
          · exact inColSpan_mono (fun c hc => by
              rcases List.mem_cons.mp hc with rfl | hTail
              · exact hXIn
              · exact inColSpan_mem (by simp [hTail]))
        have hxRedBitP : xRed.testBit p = false := by
          dsimp only [xRed]
          by_cases hC : x ^^^ b < x
          · simp only [hC, ↓reduceIte, Nat.testBit_xor]
            have hxT : x.testBit p = true := (xor_lt_iff_testBit hTopB x).mp hC
            rw [hxT, hTopB.1]; rfl
          · simp only [hC, ↓reduceIte]
            cases hxp : x.testBit p
            · rfl
            · exfalso; exact hC ((xor_lt_iff_testBit hTopB x).mpr hxp)
        by_cases hRed0 : xRed == 0
        · have hRedEq0 : xRed = 0 := beq_iff_eq.mp hRed0
          simp only [hRed0, ↓reduceIte]
          refine ⟨p :: ps, .cons p b ps bs hTopB hLtPs hSub,
                  fun q hq => Or.inl ⟨q, hq, rfl⟩, ?_⟩
          intro s
          rw [← hSpanRedIff s, hRedEq0]
          constructor
          · exact inColSpan_mono (fun c hc => inColSpan_mem (by simp [hc]))
          · exact inColSpan_mono (fun c hc => by
              rcases List.mem_cons.mp hc with rfl | hTail
              · exact inColSpan_zero (b :: bs)
              · exact inColSpan_mem hTail)
        · have hRedNe : xRed ≠ 0 := fun e => hRed0 (beq_iff_eq.mpr e)
          simp only [hRed0, Bool.false_eq_true, ↓reduceIte]
          rcases exists_hasTopBit hRedNe with ⟨px, hTopXred⟩
          have hpxNeP : px ≠ p := by
            intro hEq
            subst hEq
            rw [hTopXred.1] at hxRedBitP
            nomatch hxRedBitP
          by_cases hCmp : p < px
          · have hBltXred : b < xRed := lt_of_hasTopBit_lt hTopB hTopXred hCmp
            simp only [hBltXred, ↓reduceIte]
            refine ⟨px :: p :: ps,
                    .cons px xRed (p :: ps) (b :: bs) hTopXred
                      (fun q hq => by
                        rcases List.mem_cons.mp hq with rfl | hTail
                        · exact hCmp
                        · exact Nat.lt_trans (hLtPs q hTail) hCmp)
                      (.cons p b ps bs hTopB hLtPs hSub),
                    ?_, hSpanRedIff⟩
            intro q hq
            rcases List.mem_cons.mp hq with rfl | hOld
            · right
              intro k hxk hAllBs hEq
              subst hEq
              have hbk : b.testBit q = false := hAllBs b (by simp)
              have hxRedK : xRed.testBit q = false := by
                dsimp only [xRed]
                split <;> simp [Nat.testBit_xor, hxk, hbk]
              rw [hTopXred.1] at hxRedK
              nomatch hxRedK
            · exact Or.inl ⟨q, hOld, rfl⟩
          · have hpxLtP : px < p := by omega
            have hXredLtB : xRed < b := lt_of_hasTopBit_lt hTopXred hTopB hpxLtP
            have hNotBlt : ¬(b < xRed) := by omega
            simp only [hNotBlt, ↓reduceIte]
            rcases echelon_insert_props hSub xRed with ⟨psSub, hEchSub, hPivSub, hSpanSub⟩
            have hAllSubLtP : ∀ q ∈ psSub, q < p := by
              intro q hq
              rcases hPivSub q hq with ⟨q0, hq0, rfl⟩ | hFromNew
              · exact hLtPs q hq0
              · apply Classical.byContradiction
                intro hNotLt
                have hGeP : p ≤ q := by omega
                have hxRedQ : xRed.testBit q = false := hTopXred.2 q (by omega)
                have hBsQ : ∀ y ∈ bs, y.testBit q = false :=
                  echelon_high_zero hSub q (fun r hr => Nat.lt_of_lt_of_le (hLtPs r hr) hGeP)
                exact hFromNew q hxRedQ hBsQ rfl
            refine ⟨p :: psSub,
                    .cons p b psSub (gf2BasisInsert xRed bs) hTopB hAllSubLtP hEchSub,
                    ?_, ?_⟩
            · intro q hq
              rcases List.mem_cons.mp hq with rfl | hInSub
              · exact Or.inl ⟨q, by simp, rfl⟩
              · rcases hPivSub q hInSub with ⟨q0, hq0, rfl⟩ | hFromNew
                · exact Or.inl ⟨q, by simp [hq0], rfl⟩
                · right
                  intro k hxk hAllBbs hEq
                  subst hEq
                  have hbk : b.testBit q = false := hAllBbs b (by simp)
                  have hxRedK : xRed.testBit q = false := by
                    dsimp only [xRed]
                    split <;> simp [Nat.testBit_xor, hxk, hbk]
                  exact hFromNew q hxRedK (fun y hy => hAllBbs y (by simp [hy])) rfl
            · intro s
              rw [← hSpanRedIff s]
              -- Span of (b :: gf2BasisInsert xRed bs) == Span of (xRed :: b :: bs)
              have h1 : ∀ u, inColSpan (b :: gf2BasisInsert xRed bs) u ↔
                  inColSpan (b :: xRed :: bs) u := by
                intro u
                constructor
                · exact inColSpan_mono (fun c hc => by
                    rcases List.mem_cons.mp hc with rfl | hTail
                    · exact inColSpan_mem (by simp)
                    · exact inColSpan_mono (fun d hd => inColSpan_mem (by simp [hd]))
                        ((hSpanSub c).mp (inColSpan_mem hTail)))
                · exact inColSpan_mono (fun c hc => by
                    rcases List.mem_cons.mp hc with rfl | hTail
                    · exact inColSpan_mem (by simp)
                    · exact inColSpan_mono (fun d hd => inColSpan_mem (by simp [hd]))
                        ((hSpanSub c).mpr (inColSpan_mem hTail)))
              rw [h1 s]
              constructor
              · exact inColSpan_mono (fun c hc => by
                  rcases List.mem_cons.mp hc with rfl | h2
                  · exact inColSpan_mem (by simp)
                  · rcases List.mem_cons.mp h2 with rfl | h3
                    · exact inColSpan_mem (by simp)
                    · exact inColSpan_mem (by simp [h3]))
              · exact inColSpan_mono (fun c hc => by
                  rcases List.mem_cons.mp hc with rfl | h2
                  · exact inColSpan_mem (by simp)
                  · rcases List.mem_cons.mp h2 with rfl | h3
                    · exact inColSpan_mem (by simp)
                    · exact inColSpan_mem (by simp [h3]))

private theorem gf2BasisOfCols_spec (cols : List Nat) :
    ∃ ps : List Nat,
      IsEchelon ps (gf2BasisOfCols cols) ∧
      (∀ s : Nat, inColSpan (gf2BasisOfCols cols) s ↔ inColSpan cols s) := by
  unfold gf2BasisOfCols
  have hFold : ∀ (cs : List Nat) (ps : List Nat) (bs : List Nat),
      IsEchelon ps bs →
      ∃ ps' : List Nat,
        IsEchelon ps' (cs.foldl (fun basis c => gf2BasisInsert c basis) bs) ∧
        (∀ s : Nat,
          inColSpan (cs.foldl (fun basis c => gf2BasisInsert c basis) bs) s ↔
            inColSpan (cs ++ bs) s) := by
    intro cs
    induction cs with
    | nil =>
        intro ps bs hEch
        exact ⟨ps, hEch, fun _ => Iff.rfl⟩
    | cons c cr ih =>
        intro ps bs hEch
        rcases echelon_insert_props hEch c with ⟨ps1, hEch1, _, hSpan1⟩
        rcases ih ps1 (gf2BasisInsert c bs) hEch1 with ⟨ps2, hEch2, hSpan2⟩
        refine ⟨ps2, hEch2, ?_⟩
        intro s
        rw [List.foldl_cons, hSpan2 s]
        constructor
        · exact inColSpan_mono (fun d hd => by
            rw [List.mem_append] at hd
            rcases hd with hdCr | hdIns
            · exact inColSpan_mem (by simp [hdCr])
            · exact inColSpan_mono
                (fun e he => by
                  rcases List.mem_cons.mp he with rfl | heBs
                  · exact inColSpan_mem (by simp)
                  · exact inColSpan_mem (by simp [heBs]))
                ((hSpan1 d).mp (inColSpan_mem hdIns)))
        · exact inColSpan_mono (fun d hd => by
            simp only [List.cons_append, List.mem_cons, List.mem_append] at hd
            rcases hd with rfl | hdCr | hdBs
            · exact inColSpan_mono (fun e he => inColSpan_mem (List.mem_append.mpr (Or.inr he)))
                ((hSpan1 d).mpr (inColSpan_mem (by simp)))
            · exact inColSpan_mem (List.mem_append.mpr (Or.inl hdCr))
            · exact inColSpan_mono (fun e he => inColSpan_mem (List.mem_append.mpr (Or.inr he)))
                ((hSpan1 d).mpr (inColSpan_mem (by simp [hdBs]))))
  rcases hFold cols [] [] .nil with ⟨ps', hEch', hSpan'⟩
  rw [List.append_nil] at hSpan'
  exact ⟨ps', hEch', hSpan'⟩

private theorem gf2InSpan_iff (cols : List Nat) (s : Nat) :
    gf2InSpan cols s = true ↔ inColSpan cols s := by
  unfold gf2InSpan
  rw [beq_iff_eq]
  rcases gf2BasisOfCols_spec cols with ⟨ps, hEch, hSpanIff⟩
  rw [echelon_reduce_zero_iff hEch s]
  exact hSpanIff s

private theorem syndromeCutPathCheck_iff :
    ∀ (suff pref : List Nat) (cur : Nat) (bits : List Bool),
      inColSpan pref cur →
      (syndromeCutPathCheck pref suff cur bits = true ↔
        (bits.length = suff.length ∧ directColsSyndrome suff bits = cur))
  | [], _, cur, [], _ => by
      simp only [syndromeCutPathCheck, directColsSyndrome, beq_iff_eq]
      exact ⟨fun h => ⟨rfl, h.symm⟩, fun h => h.2.symm⟩
  | [], _, _, _ :: _, _ => by
      simp [syndromeCutPathCheck]
  | _ :: _, _, _, [], _ => by
      simp [syndromeCutPathCheck]
  | h :: suff, pref, cur, b :: bs, hInPref => by
      simp only [syndromeCutPathCheck, Bool.and_eq_true, List.length_cons, directColsSyndrome,
                 nat_xor_def]
      let nxt := if b then cur ^^^ h else cur
      have hNxtInPref : inColSpan (h :: pref) nxt := by
        have hCurLift : inColSpan (h :: pref) cur :=
          inColSpan_mono (fun c hc => inColSpan_mem (by simp [hc])) hInPref
        dsimp only [nxt]
        cases b
        · exact hCurLift
        · simp only [↓reduceIte]
          exact inColSpan_xor hCurLift (inColSpan_mem (by simp))
      have hIh := syndromeCutPathCheck_iff suff (h :: pref) nxt bs hNxtInPref
      change ((gf2InSpan pref cur = true ∧ gf2InSpan (h :: suff) cur = true) ∧
              syndromeCutPathCheck (h :: pref) suff nxt bs = true) ↔ _
      rw [hIh, gf2InSpan_iff, gf2InSpan_iff]
      constructor
      · rintro ⟨_, hLen, hSynRest⟩
        refine ⟨by omega, ?_⟩
        rw [hSynRest]
        dsimp only [nxt]
        cases b
        · simp
        · simp only [↓reduceIte]
          rw [Nat.xor_comm h (cur ^^^ h), Nat.xor_assoc, Nat.xor_self, Nat.xor_zero]
      · rintro ⟨hLen, hSynAll⟩
        have hBsLen : bs.length = suff.length := by omega
        have hInSuff : inColSpan (h :: suff) cur :=
          ⟨b :: bs, by simp [hBsLen], by simp [directColsSyndrome, hSynAll]⟩
        have hSynRest : directColsSyndrome suff bs = nxt := by
          dsimp only [nxt]
          cases b
          · simp only [Bool.false_eq_true, ↓reduceIte, Nat.zero_xor] at hSynAll ⊢
            exact hSynAll
          · simp only [↓reduceIte] at hSynAll ⊢
            have hT := congrArg (· ^^^ h) hSynAll
            rw [Nat.xor_comm h (directColsSyndrome suff bs),
                Nat.xor_assoc, Nat.xor_self, Nat.xor_zero] at hT
            exact hT
        exact ⟨⟨hInPref, hInSuff⟩, hBsLen, hSynRest⟩

private theorem cert_pocsag32_inc_rank :
    syndromeCutInclusiveRankSum kPocsag32PermutedCols = 14972 :=
  @Eq.refl Nat 14972

private theorem cert_bt15_inc_rank :
    syndromeCutInclusiveRankSum kBt15PermutedCols = 220 :=
  @Eq.refl Nat 220

private theorem cert_pocsag32_exec_branches :
    syndromeCutExecutedBranches kPocsag32PermutedCols = 21756 :=
  @Eq.refl Nat 21756

private theorem cert_bt15_exec_branches :
    syndromeCutExecutedBranches kBt15PermutedCols = 316 :=
  @Eq.refl Nat 316

private theorem allBoolLists_mem_iff :
    ∀ (m : Nat) (bs : List Bool), bs ∈ allBoolLists m ↔ bs.length = m
  | 0, bs => by
      simp only [allBoolLists, List.mem_singleton]
      constructor
      · rintro rfl; rfl
      · intro h; cases bs with | nil => rfl | cons _ _ => simp at h
  | m + 1, bs => by
      simp only [allBoolLists, List.mem_append, List.mem_map]
      constructor
      · rintro (⟨u, hu, rfl⟩ | ⟨u, hu, rfl⟩) <;>
          simp [(allBoolLists_mem_iff m u).mp hu]
      · intro hL
        cases bs with
        | nil => simp at hL
        | cons b u =>
            simp only [List.length_cons] at hL
            have hu : u ∈ allBoolLists m := (allBoolLists_mem_iff m u).mpr (by omega)
            cases b
            · exact Or.inl ⟨u, hu, rfl⟩
            · exact Or.inr ⟨u, hu, rfl⟩

private theorem allBoolLists_length : ∀ m : Nat, (allBoolLists m).length = 2 ^ m
  | 0 => rfl
  | m + 1 => by
      simp only [allBoolLists, List.length_append, List.length_map, allBoolLists_length m]
      rw [Nat.pow_succ]
      omega

private theorem nodup_map_inj_on_local {α β : Type} (f : α → β) :
    ∀ (xs : List α), xs.Nodup → (∀ x ∈ xs, ∀ y ∈ xs, f x = f y → x = y) → (xs.map f).Nodup
  | [], _, _ => List.Pairwise.nil
  | x :: xr, hNd, hInj => by
      rw [List.nodup_cons] at hNd
      rw [List.map_cons, List.nodup_cons]
      refine ⟨?_, nodup_map_inj_on_local f xr hNd.2
        (fun a ha b hb => hInj a (by simp [ha]) b (by simp [hb]))⟩
      intro hMem
      rw [List.mem_map] at hMem
      rcases hMem with ⟨y, hy, hEq⟩
      have hxy : y = x := hInj y (by simp [hy]) x (by simp) hEq
      exact hNd.1 (hxy ▸ hy)

private theorem allBoolLists_nodup : ∀ m : Nat, (allBoolLists m).Nodup
  | 0 => by simp [allBoolLists, List.Nodup]
  | m + 1 => by
      simp only [allBoolLists]
      rw [List.nodup_append]
      refine ⟨nodup_map_inj_on_local (false :: ·) _ (allBoolLists_nodup m)
                (fun _ _ _ _ h => (List.cons.inj h).2),
              nodup_map_inj_on_local (true :: ·) _ (allBoolLists_nodup m)
                (fun _ _ _ _ h => (List.cons.inj h).2),
              ?_⟩
      intro x hx y hy hxy
      rw [List.mem_map] at hx hy
      rcases hx with ⟨_, _, rfl⟩
      rcases hy with ⟨_, _, rfl⟩
      nomatch hxy

private theorem filter_len_le_local {α : Type} (p : α → Bool) :
    ∀ (xs : List α), (xs.filter p).length ≤ xs.length
  | [] => Nat.zero_le _
  | x :: xr => by
      simp only [List.filter]
      cases p x <;> simp only [List.length_cons] <;> have := filter_len_le_local p xr <;> omega

private theorem nodup_filter_ne_nat (a : Nat) :
    ∀ (ys : List Nat), ys.Nodup → (ys.filter (· != a)).Nodup
  | [], _ => List.Pairwise.nil
  | y :: yr, h => by
      rw [List.nodup_cons] at h
      simp only [List.filter]
      cases y != a
      · exact nodup_filter_ne_nat a yr h.2
      · rw [List.nodup_cons]
        refine ⟨fun hm => h.1 (List.mem_filter.mp hm).1, nodup_filter_ne_nat a yr h.2⟩

private theorem length_filter_ne_lt_of_mem (a : Nat) :
    ∀ (ys : List Nat), a ∈ ys → (ys.filter (· != a)).length + 1 ≤ ys.length
  | [], hm => nomatch hm
  | y :: yr, hm => by
      rcases List.mem_cons.mp hm with rfl | hTail
      · simp only [List.filter, bne_self_eq_false, List.length_cons]
        have hSub := filter_len_le_local (· != a) yr
        omega
      · have ih := length_filter_ne_lt_of_mem a yr hTail
        simp only [List.filter, List.length_cons]
        cases y != a <;> simp only [List.length_cons] <;> omega

private theorem nodup_length_le_of_subset_nat :
    ∀ (xs ys : List Nat), xs.Nodup → ys.Nodup → (∀ x ∈ xs, x ∈ ys) → xs.length ≤ ys.length
  | [], _, _, _, _ => Nat.zero_le _
  | x :: xr, ys, hx, hy, hSub => by
      rw [List.nodup_cons] at hx
      have hxMem : x ∈ ys := hSub x (by simp)
      have hSubRest : ∀ z ∈ xr, z ∈ ys.filter (· != x) := by
        intro z hz
        rw [List.mem_filter]
        exact ⟨hSub z (by simp [hz]), bne_iff_ne.mpr (fun hEq => hx.1 (hEq ▸ hz))⟩
      have hLe := nodup_length_le_of_subset_nat xr (ys.filter (· != x)) hx.2
        (nodup_filter_ne_nat x ys hy) hSubRest
      have hFilt := length_filter_ne_lt_of_mem x ys hxMem
      simp only [List.length_cons]
      omega

private theorem two_pow_pos_local : ∀ n : Nat, 0 < 2 ^ n
  | 0 => by decide
  | n + 1 => by rw [Nat.pow_succ]; have := two_pow_pos_local n; omega

private theorem two_pow_inj_local : ∀ a b : Nat, 2 ^ a = 2 ^ b → a = b
  | 0, 0, _ => rfl
  | 0, b + 1, h => by rw [Nat.pow_succ] at h; have := two_pow_pos_local b; omega
  | a + 1, 0, h => by rw [Nat.pow_succ] at h; have := two_pow_pos_local a; omega
  | a + 1, b + 1, h => by
      rw [Nat.pow_succ, Nat.pow_succ] at h
      exact congrArg (· + 1) (two_pow_inj_local a b (by omega))

private theorem boolListXor_all_false_eq :
    ∀ (b1 b2 : List Bool),
      b1.length = b2.length →
      (∀ c ∈ boolListXor b1 b2, c = false) →
      b1 = b2
  | [], [], _, _ => rfl
  | x :: xs, y :: ys, hL, hAll => by
      simp only [List.length_cons] at hL
      have hHead : xor x y = false := hAll (xor x y) (by simp [boolListXor])
      have hEqHead : x = y := by cases x <;> cases y <;> simp at hHead <;> rfl
      have hEqTail : xs = ys :=
        boolListXor_all_false_eq xs ys (by omega) (fun c hc => hAll c (by simp [boolListXor, hc]))
      rw [hEqHead, hEqTail]
  | [], _ :: _, hL, _ => by simp at hL
  | _ :: _, [], hL, _ => by simp at hL

private theorem indep_rank_eq_length (B C : List Nat)
    (hIndep : ∀ coeff : List Bool, coeff.length = B.length →
      directColsSyndrome B coeff = 0 → ∀ c ∈ coeff, c = false)
    (hSpanEq : ∀ x : Nat, inColSpan B x ↔ inColSpan C x) :
    B.length = gf2RankCols C := by
  let BC := gf2BasisOfCols C
  rcases gf2BasisOfCols_spec C with ⟨psC, hEchC, hSpanBC⟩
  have hIndepC : ∀ coeff : List Bool, coeff.length = BC.length →
      directColsSyndrome BC coeff = 0 → ∀ c ∈ coeff, c = false :=
    fun coeff hL hS => echelon_indep hEchC coeff hL (fun q _ => by rw [hS, Nat.zero_testBit])
  let LB := (allBoolLists B.length).map (directColsSyndrome B)
  let LC := (allBoolLists BC.length).map (directColsSyndrome BC)
  have hNdB : LB.Nodup := by
    apply nodup_map_inj_on_local (directColsSyndrome B) _ (allBoolLists_nodup B.length)
    intro u1 hu1 u2 hu2 hSynEq
    have hL1 : u1.length = B.length := (allBoolLists_mem_iff B.length u1).mp hu1
    have hL2 : u2.length = B.length := (allBoolLists_mem_iff B.length u2).mp hu2
    have hXorLen : (boolListXor u1 u2).length = B.length :=
      (boolListXor_length u1 u2 (hL1.trans hL2.symm)).trans hL1
    have hXorSyn : directColsSyndrome B (boolListXor u1 u2) = 0 := by
      rw [directColsSyndrome_xor B u1 u2 hL1 hL2, hSynEq, Nat.xor_self]
    exact boolListXor_all_false_eq u1 u2 (hL1.trans hL2.symm) (hIndep _ hXorLen hXorSyn)
  have hNdC : LC.Nodup := by
    apply nodup_map_inj_on_local (directColsSyndrome BC) _ (allBoolLists_nodup BC.length)
    intro u1 hu1 u2 hu2 hSynEq
    have hL1 : u1.length = BC.length := (allBoolLists_mem_iff BC.length u1).mp hu1
    have hL2 : u2.length = BC.length := (allBoolLists_mem_iff BC.length u2).mp hu2
    have hXorLen : (boolListXor u1 u2).length = BC.length :=
      (boolListXor_length u1 u2 (hL1.trans hL2.symm)).trans hL1
    have hXorSyn : directColsSyndrome BC (boolListXor u1 u2) = 0 := by
      rw [directColsSyndrome_xor BC u1 u2 hL1 hL2, hSynEq, Nat.xor_self]
    exact boolListXor_all_false_eq u1 u2 (hL1.trans hL2.symm) (hIndepC _ hXorLen hXorSyn)
  have hMemIff : ∀ x : Nat, x ∈ LB ↔ x ∈ LC := by
    intro x
    have hB : x ∈ LB ↔ inColSpan B x := by
      dsimp only [LB]
      rw [List.mem_map]
      constructor
      · rintro ⟨u, hu, rfl⟩
        exact ⟨u, (allBoolLists_mem_iff B.length u).mp hu, rfl⟩
      · rintro ⟨u, hLu, rfl⟩
        exact ⟨u, (allBoolLists_mem_iff B.length u).mpr hLu, rfl⟩
    have hC : x ∈ LC ↔ inColSpan BC x := by
      dsimp only [LC]
      rw [List.mem_map]
      constructor
      · rintro ⟨u, hu, rfl⟩
        exact ⟨u, (allBoolLists_mem_iff BC.length u).mp hu, rfl⟩
      · rintro ⟨u, hLu, rfl⟩
        exact ⟨u, (allBoolLists_mem_iff BC.length u).mpr hLu, rfl⟩
    rw [hB, hC, hSpanEq x, hSpanBC x]
  have hLe1 : LB.length ≤ LC.length :=
    nodup_length_le_of_subset_nat LB LC hNdB hNdC (fun x hx => (hMemIff x).mp hx)
  have hLe2 : LC.length ≤ LB.length :=
    nodup_length_le_of_subset_nat LC LB hNdC hNdB (fun x hx => (hMemIff x).mpr hx)
  have hLenEq : LB.length = LC.length := Nat.le_antisymm hLe1 hLe2
  dsimp only [LB, LC] at hLenEq
  rw [List.length_map, List.length_map, allBoolLists_length, allBoolLists_length] at hLenEq
  exact two_pow_inj_local B.length BC.length hLenEq

private theorem gf2RankCols_eq_of_span_eq (A C : List Nat)
    (hSpanEq : ∀ x : Nat, inColSpan A x ↔ inColSpan C x) :
    gf2RankCols A = gf2RankCols C := by
  rcases gf2BasisOfCols_spec A with ⟨psA, hEchA, hSpanBA⟩
  unfold gf2RankCols
  exact indep_rank_eq_length (gf2BasisOfCols A) C
    (fun coeff hL hS => echelon_indep hEchA coeff hL (fun q _ => by rw [hS, Nat.zero_testBit]))
    (fun x => (hSpanBA x).trans (hSpanEq x))

private theorem gf2RankCols_basis_self (cols : List Nat) :
    gf2RankCols (gf2BasisOfCols cols) = (gf2BasisOfCols cols).length := by
  rcases gf2BasisOfCols_spec cols with ⟨_, _, hSpan⟩
  calc
    gf2RankCols (gf2BasisOfCols cols) = gf2RankCols cols := gf2RankCols_eq_of_span_eq _ _ hSpan
    _ = (gf2BasisOfCols cols).length := rfl

private theorem gf2RankCols_cons_not_mem (c : Nat) (cs : List Nat)
    (hNotIn : ¬ inColSpan cs c) :
    gf2RankCols (c :: cs) = gf2RankCols cs + 1 := by
  rcases gf2BasisOfCols_spec cs with ⟨ps, hEch, hSpanB⟩
  have hEq := indep_rank_eq_length (c :: gf2BasisOfCols cs) (c :: cs)
    (by
      intro coeff hLen hSyn0
      cases coeff with
      | nil => simp at hLen
      | cons b br =>
          simp only [List.length_cons] at hLen
          simp only [directColsSyndrome, nat_xor_def] at hSyn0
          cases b with
          | true =>
              simp only [↓reduceIte] at hSyn0
              have hcEq : c = directColsSyndrome (gf2BasisOfCols cs) br := by
                have hT := congrArg (c ^^^ ·) hSyn0
                rw [← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor, Nat.xor_zero] at hT
                exact hT.symm
              exact False.elim (hNotIn ((hSpanB c).mp ⟨br, by omega, hcEq.symm⟩))
          | false =>
              simp only [Bool.false_eq_true, ↓reduceIte, Nat.zero_xor] at hSyn0
              have hAllRest := echelon_indep hEch br (by omega)
                (fun q _ => by rw [hSyn0, Nat.zero_testBit])
              intro x hx
              rcases List.mem_cons.mp hx with rfl | hTail
              · rfl
              · exact hAllRest x hTail)
    (by
      intro x
      constructor
      · exact inColSpan_mono (fun d hd => by
          rcases List.mem_cons.mp hd with rfl | hdB
          · exact inColSpan_mem (List.mem_cons_self)
          · exact inColSpan_mono (fun e he => inColSpan_mem (List.mem_cons_of_mem c he))
              ((hSpanB d).mp (inColSpan_mem hdB)))
      · exact inColSpan_mono (fun d hd => by
          rcases List.mem_cons.mp hd with rfl | hdCs
          · exact inColSpan_mem (List.mem_cons_self)
          · exact inColSpan_mono (fun e he => inColSpan_mem (List.mem_cons_of_mem c he))
              ((hSpanB d).mpr (inColSpan_mem hdCs))))
  simp only [List.length_cons] at hEq
  exact hEq.symm

private theorem gf2RankCols_le_length : ∀ cols : List Nat, gf2RankCols cols ≤ cols.length
  | [] => Nat.zero_le _
  | c :: cs => by
      have ih := gf2RankCols_le_length cs
      by_cases hIn : inColSpan cs c
      · have hEq : gf2RankCols (c :: cs) = gf2RankCols cs :=
          gf2RankCols_eq_of_span_eq (c :: cs) cs (fun x =>
            ⟨inColSpan_mono (fun d hd => by
               rcases List.mem_cons.mp hd with rfl | hTail
               · exact hIn
               · exact inColSpan_mem hTail),
             inColSpan_mono (fun d hd => inColSpan_mem (by simp [hd]))⟩)
        simp only [List.length_cons]
        omega
      · rw [gf2RankCols_cons_not_mem c cs hIn, List.length_cons]
        omega

private def synZeroCount (M : List Nat) (t : Nat) : Nat :=
  ((allBoolLists M.length).filter (fun w => directColsSyndrome M w == t)).length

private theorem filter_map_len_local {α β : Type} (f : α → β) (p : β → Bool) :
    ∀ (xs : List α), ((xs.map f).filter p).length = (xs.filter (fun x => p (f x))).length
  | [] => rfl
  | x :: xr => by
      simp only [List.map_cons, List.filter]
      cases p (f x) <;> simp [filter_map_len_local f p xr]

private theorem synZeroCount_cons (c : Nat) (cs : List Nat) (t : Nat) :
    synZeroCount (c :: cs) t = synZeroCount cs t + synZeroCount cs (c ^^^ t) := by
  unfold synZeroCount
  simp only [List.length_cons, allBoolLists, List.filter_append, List.length_append,
             filter_map_len_local]
  congr 1
  · congr 1; congr 1
    funext u
    simp [directColsSyndrome]
  · congr 1; congr 1
    funext u
    simp only [directColsSyndrome, ↓reduceIte, nat_xor_def]
    cases h1 : (c ^^^ directColsSyndrome cs u == t)
    · cases h2 : (directColsSyndrome cs u == c ^^^ t)
      · rfl
      · exfalso
        have he := beq_iff_eq.mp h2
        have he' : c ^^^ directColsSyndrome cs u = t := by
          rw [he, ← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor]
        rw [beq_iff_eq.mpr he'] at h1
        nomatch h1
    · have he := beq_iff_eq.mp h1
      have he' : directColsSyndrome cs u = c ^^^ t := by
        rw [← he, ← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor]
      exact (beq_iff_eq.mpr he').symm

private theorem synZeroCount_eq :
    ∀ (M : List Nat) (t : Nat),
      synZeroCount M t = if gf2InSpan M t then 2 ^ (M.length - gf2RankCols M) else 0
  | [], t => by
      by_cases ht : t = 0
      · subst ht
        have hIn : gf2InSpan [] 0 = true := (gf2InSpan_iff [] 0).mpr (inColSpan_zero [])
        rw [hIn]
        rfl
      · have hNotIn : gf2InSpan [] t = false := by
          cases hB : gf2InSpan [] t with
          | false => rfl
          | true =>
              rcases (gf2InSpan_iff [] t).mp hB with ⟨bs, hL, hS⟩
              cases bs with
              | nil => exact False.elim (ht hS.symm)
              | cons _ _ => simp at hL
        rw [hNotIn]
        simp only [Bool.false_eq_true, ↓reduceIte, synZeroCount, List.length_nil, allBoolLists,
                   List.filter, directColsSyndrome, beq_false_of_ne (Ne.symm ht), List.length_nil]
  | c :: cs, t => by
      rw [synZeroCount_cons c cs t, synZeroCount_eq cs t, synZeroCount_eq cs (c ^^^ t)]
      have hRankLe : gf2RankCols cs ≤ cs.length := gf2RankCols_le_length cs
      by_cases hCIn : inColSpan cs c
      · have hSpanEq : ∀ x : Nat, inColSpan (c :: cs) x ↔ inColSpan cs x := fun x =>
          ⟨inColSpan_mono (fun d hd => by
             rcases List.mem_cons.mp hd with rfl | hTail
             · exact hCIn
             · exact inColSpan_mem hTail),
           inColSpan_mono (fun d hd => inColSpan_mem (by simp [hd]))⟩
        have hRankEq : gf2RankCols (c :: cs) = gf2RankCols cs :=
          gf2RankCols_eq_of_span_eq (c :: cs) cs hSpanEq
        by_cases hTIn : inColSpan cs t
        · have hCTIn : inColSpan cs (c ^^^ t) := inColSpan_xor hCIn hTIn
          have h1 : gf2InSpan cs t = true := (gf2InSpan_iff cs t).mpr hTIn
          have h2 : gf2InSpan cs (c ^^^ t) = true := (gf2InSpan_iff cs (c ^^^ t)).mpr hCTIn
          have h3 : gf2InSpan (c :: cs) t = true := (gf2InSpan_iff (c :: cs) t).mpr ((hSpanEq t).mpr hTIn)
          rw [h1, h2, h3, hRankEq]
          simp only [↓reduceIte, List.length_cons]
          have hSub : cs.length + 1 - gf2RankCols cs = (cs.length - gf2RankCols cs) + 1 := by omega
          rw [hSub, Nat.pow_succ]
          omega
        · have hCTNotIn : ¬ inColSpan cs (c ^^^ t) := fun hCT => by
            have hT : inColSpan cs (c ^^^ (c ^^^ t)) := inColSpan_xor hCIn hCT
            rw [← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor] at hT
            exact hTIn hT
          have h1 : gf2InSpan cs t = false :=
            Bool.eq_false_iff.mpr (fun h => hTIn ((gf2InSpan_iff cs t).mp h))
          have h2 : gf2InSpan cs (c ^^^ t) = false :=
            Bool.eq_false_iff.mpr (fun h => hCTNotIn ((gf2InSpan_iff cs (c ^^^ t)).mp h))
          have h3 : gf2InSpan (c :: cs) t = false :=
            Bool.eq_false_iff.mpr (fun h => hTIn ((hSpanEq t).mp ((gf2InSpan_iff (c :: cs) t).mp h)))
          rw [h1, h2, h3]
          rfl
      · have hRankSucc : gf2RankCols (c :: cs) = gf2RankCols cs + 1 :=
          gf2RankCols_cons_not_mem c cs hCIn
        by_cases hAllIn : inColSpan (c :: cs) t
        · have h3 : gf2InSpan (c :: cs) t = true := (gf2InSpan_iff (c :: cs) t).mpr hAllIn
          rw [h3, hRankSucc]
          simp only [↓reduceIte, List.length_cons, Nat.add_sub_add_right]
          rcases hAllIn with ⟨bs, hL, hS⟩
          cases bs with
          | nil => simp at hL
          | cons b br =>
              simp only [List.length_cons] at hL
              simp only [directColsSyndrome, nat_xor_def] at hS
              cases b with
              | false =>
                  simp only [Bool.false_eq_true, ↓reduceIte, Nat.zero_xor] at hS
                  have hTIn : inColSpan cs t := ⟨br, by omega, hS⟩
                  have hCTNotIn : ¬ inColSpan cs (c ^^^ t) := fun hCT => by
                    have hC : inColSpan cs ((c ^^^ t) ^^^ t) := inColSpan_xor hCT hTIn
                    rw [Nat.xor_assoc, Nat.xor_self, Nat.xor_zero] at hC
                    exact hCIn hC
                  have h1 : gf2InSpan cs t = true := (gf2InSpan_iff cs t).mpr hTIn
                  have h2 : gf2InSpan cs (c ^^^ t) = false :=
                    Bool.eq_false_iff.mpr (fun h => hCTNotIn ((gf2InSpan_iff cs (c ^^^ t)).mp h))
                  rw [h1, h2]
                  simp
              | true =>
                  simp only [↓reduceIte] at hS
                  have hCTIn : inColSpan cs (c ^^^ t) := ⟨br, by omega, by
                    rw [← hS, ← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor]⟩
                  have hTNotIn : ¬ inColSpan cs t := fun hT => by
                    have hC : inColSpan cs ((c ^^^ t) ^^^ t) := inColSpan_xor hCTIn hT
                    rw [Nat.xor_assoc, Nat.xor_self, Nat.xor_zero] at hC
                    exact hCIn hC
                  have h1 : gf2InSpan cs t = false :=
                    Bool.eq_false_iff.mpr (fun h => hTNotIn ((gf2InSpan_iff cs t).mp h))
                  have h2 : gf2InSpan cs (c ^^^ t) = true := (gf2InSpan_iff cs (c ^^^ t)).mpr hCTIn
                  rw [h1, h2]
                  simp
        · have hTNotIn : ¬ inColSpan cs t := fun hT =>
            hAllIn (inColSpan_mono (fun d hd => inColSpan_mem (by simp [hd])) hT)
          have hCTNotIn : ¬ inColSpan cs (c ^^^ t) := fun hCT => by
            have hSub : inColSpan (c :: cs) (c ^^^ (c ^^^ t)) :=
              inColSpan_xor (inColSpan_mem (by simp))
                (inColSpan_mono (fun d hd => inColSpan_mem (by simp [hd])) hCT)
            rw [← Nat.xor_assoc, Nat.xor_self, Nat.zero_xor] at hSub
            exact hAllIn hSub
          have h1 : gf2InSpan cs t = false :=
            Bool.eq_false_iff.mpr (fun h => hTNotIn ((gf2InSpan_iff cs t).mp h))
          have h2 : gf2InSpan cs (c ^^^ t) = false :=
            Bool.eq_false_iff.mpr (fun h => hCTNotIn ((gf2InSpan_iff cs (c ^^^ t)).mp h))
          have h3 : gf2InSpan (c :: cs) t = false :=
            Bool.eq_false_iff.mpr (fun h => hAllIn ((gf2InSpan_iff (c :: cs) t).mp h))
          rw [h1, h2, h3]
          rfl

private def sumNatMap {α : Type} (f : α → Nat) : List α → Nat
  | [] => 0
  | x :: xr => f x + sumNatMap f xr

private theorem sumNatMap_append {α : Type} (f : α → Nat) :
    ∀ (xs ys : List α), sumNatMap f (xs ++ ys) = sumNatMap f xs + sumNatMap f ys
  | [], _ => by simp [sumNatMap]
  | x :: xr, ys => by simp only [List.cons_append, sumNatMap, sumNatMap_append f xr ys]; omega

private theorem sumNatMap_map {α β : Type} (g : α → β) (f : β → Nat) :
    ∀ (xs : List α), sumNatMap f (xs.map g) = sumNatMap (fun x => f (g x)) xs
  | [] => rfl
  | x :: xr => by simp [sumNatMap, sumNatMap_map g f xr]

private theorem sumNatMap_congr {α : Type} {f1 f2 : α → Nat} :
    ∀ (xs : List α), (∀ x ∈ xs, f1 x = f2 x) → sumNatMap f1 xs = sumNatMap f2 xs
  | [], _ => rfl
  | x :: xr, h => by
      simp only [sumNatMap, h x (by simp),
                 sumNatMap_congr xr (fun y hy => h y (by simp [hy]))]

private theorem flatMap_length_eq_sumNatMap {α β : Type} (g : α → List β) :
    ∀ (xs : List α), (xs.flatMap g).length = sumNatMap (fun x => (g x).length) xs
  | [] => rfl
  | x :: xr => by
      rw [List.flatMap_cons, List.length_append, flatMap_length_eq_sumNatMap g xr]
      rfl

private theorem synZeroCount_append :
    ∀ (A B : List Nat) (t : Nat),
      sumNatMap (fun u => synZeroCount B (directColsSyndrome A u ^^^ t)) (allBoolLists A.length) =
        synZeroCount (A ++ B) t
  | [], B, t => by
      simp [allBoolLists, sumNatMap, directColsSyndrome]
  | a :: ar, B, t => by
      simp only [List.length_cons, allBoolLists, sumNatMap_append, sumNatMap_map, List.cons_append]
      rw [synZeroCount_cons a (ar ++ B) t, ← synZeroCount_append ar B t,
          ← synZeroCount_append ar B (a ^^^ t)]
      congr 1
      · apply sumNatMap_congr
        intro u _
        simp [directColsSyndrome]
      · apply sumNatMap_congr
        intro u _
        simp only [directColsSyndrome, ↓reduceIte, nat_xor_def]
        rw [← Nat.xor_assoc, Nat.xor_comm a (directColsSyndrome ar u), Nat.xor_assoc]

private theorem take_getD_drop_local :
    ∀ (cs : List Nat) (i : Nat), i < cs.length →
      cs.take i ++ cs.getD i 0 :: cs.drop (i + 1) = cs
  | [], _, hi => by simp at hi
  | _ :: _, 0, _ => rfl
  | c :: cr, i + 1, hi => by
      simp only [List.length_cons] at hi
      have ih := take_getD_drop_local cr i (by omega)
      simp only [List.take, List.drop, List.getD_cons_succ, List.cons_append, ih]

private theorem syndromeCutValidBranchesAt_eq (cols : List Nat) (i : Nat) (hi : i < cols.length) :
    syndromeCutValidBranchesAt cols i =
      2 ^ (gf2RankCols (cols.take i) + 1 + gf2RankCols (cols.drop (i + 1)) - gf2RankCols cols) := by
  unfold syndromeCutValidBranchesAt
  let bp := gf2BasisOfCols (cols.take i)
  let h := cols.getD i 0
  let suff := cols.drop (i + 1)
  let bs := gf2BasisOfCols suff
  rcases gf2BasisOfCols_spec (cols.take i) with ⟨_, _, hSpanBp⟩
  rcases gf2BasisOfCols_spec suff with ⟨_, _, hSpanBs⟩
  have hBsRank : gf2RankCols bs = bs.length := gf2RankCols_basis_self suff
  have hBsCount : ∀ x : Nat, synZeroCount bs x = if gf2InSpan suff x then 1 else 0 := by
    intro x
    rw [synZeroCount_eq bs x, hBsRank, Nat.sub_self, Nat.pow_zero]
    have hEqSpan : gf2InSpan bs x = gf2InSpan suff x := by
      cases h1 : gf2InSpan bs x <;> cases h2 : gf2InSpan suff x
      · rfl
      · exfalso
        have hx := (hSpanBs x).mpr ((gf2InSpan_iff suff x).mp h2)
        rw [(gf2InSpan_iff bs x).mpr hx] at h1; nomatch h1
      · exfalso
        have hx := (hSpanBs x).mp ((gf2InSpan_iff bs x).mp h1)
        rw [(gf2InSpan_iff suff x).mpr hx] at h2; nomatch h2
      · rfl
    rw [hEqSpan]
  dsimp only
  rw [flatMap_length_eq_sumNatMap]
  have hEach : ∀ u ∈ allBoolLists bp.length,
      ([false, true].filter (fun b =>
        gf2InSpan suff (if b then Nat.xor (directColsSyndrome bp u) h else directColsSyndrome bp u))).length =
      synZeroCount (h :: bs) (directColsSyndrome bp u ^^^ 0) := by
    intro u _
    rw [Nat.xor_zero, synZeroCount_cons h bs (directColsSyndrome bp u),
        Nat.xor_comm h (directColsSyndrome bp u), hBsCount, hBsCount]
    simp only [List.filter, Bool.false_eq_true, ↓reduceIte, nat_xor_def]
    cases gf2InSpan suff (directColsSyndrome bp u) <;>
    cases gf2InSpan suff (directColsSyndrome bp u ^^^ h) <;> rfl
  rw [sumNatMap_congr _ hEach, synZeroCount_append bp (h :: bs) 0, synZeroCount_eq (bp ++ h :: bs) 0]
  have hZeroIn : gf2InSpan (bp ++ h :: bs) 0 = true :=
    (gf2InSpan_iff (bp ++ h :: bs) 0).mpr (inColSpan_zero _)
  rw [hZeroIn]
  simp only [↓reduceIte, List.length_append, List.length_cons]
  have hDecomp : cols.take i ++ h :: suff = cols := take_getD_drop_local cols i hi
  have hRankAll : gf2RankCols (bp ++ h :: bs) = gf2RankCols cols := by
    apply gf2RankCols_eq_of_span_eq
    intro x
    rw [← hDecomp]
    constructor
    · exact inColSpan_mono (fun d hd => by
        rw [List.mem_append] at hd
        rcases hd with hdBp | hdRest
        · exact inColSpan_mono (fun e he => inColSpan_mem (List.mem_append.mpr (Or.inl he)))
            ((hSpanBp d).mp (inColSpan_mem hdBp))
        · rcases List.mem_cons.mp hdRest with rfl | hdBs
          · exact inColSpan_mem (List.mem_append.mpr (Or.inr (List.mem_cons_self)))
          · exact inColSpan_mono
              (fun e he => inColSpan_mem (List.mem_append.mpr (Or.inr (List.mem_cons_of_mem h he))))
              ((hSpanBs d).mp (inColSpan_mem hdBs)))
    · exact inColSpan_mono (fun d hd => by
        rw [List.mem_append] at hd
        rcases hd with hdPref | hdRest
        · exact inColSpan_mono (fun e he => inColSpan_mem (List.mem_append.mpr (Or.inl he)))
            ((hSpanBp d).mpr (inColSpan_mem hdPref))
        · rcases List.mem_cons.mp hdRest with rfl | hdSuff
          · exact inColSpan_mem (List.mem_append.mpr (Or.inr (List.mem_cons_self)))
          · exact inColSpan_mono
              (fun e he => inColSpan_mem (List.mem_append.mpr (Or.inr (List.mem_cons_of_mem h he))))
              ((hSpanBs d).mpr (inColSpan_mem hdSuff)))
  rw [hRankAll]
  have hLenEq : bp.length + (bs.length + 1) =
      gf2RankCols (cols.take i) + 1 + gf2RankCols (cols.drop (i + 1)) := by
    change gf2RankCols (cols.take i) + (gf2RankCols (cols.drop (i + 1)) + 1) = _
    omega
  rw [hLenEq]

private theorem one_shiftLeft_eq_two_pow (e : Nat) : (1 <<< e) = 2 ^ e := by
  rw [Nat.shiftLeft_eq, Nat.one_mul]

private theorem foldl_congr_mem_local {α β : Type} (f g : β → α → β) :
    ∀ (xs : List α) (init : β),
      (∀ x ∈ xs, ∀ acc : β, f acc x = g acc x) →
      xs.foldl f init = xs.foldl g init
  | [], _, _ => rfl
  | x :: xr, init, h => by
      simp only [List.foldl_cons, h x (by simp) init]
      exact foldl_congr_mem_local f g xr (g init x) (fun y hy => h y (by simp [hy]))

private theorem exists_min_on_nonempty_list {α : Type} (cost : α → Int) :
    ∀ (xs : List α), xs ≠ [] →
      ∃ best ∈ xs, ∀ y ∈ xs, cost best ≤ cost y
  | [], hNe => False.elim (hNe rfl)
  | [x], _ => ⟨x, by simp, fun y hy => by simp at hy; subst hy; exact Int.le_refl _⟩
  | x :: y :: yr, _ => by
      rcases exists_min_on_nonempty_list cost (y :: yr) (by simp) with ⟨bRest, hbMem, hbMin⟩
      by_cases hxb : cost x ≤ cost bRest
      · refine ⟨x, by simp, ?_⟩
        intro z hz
        rcases List.mem_cons.mp hz with rfl | hTail
        · exact Int.le_refl _
        · exact Int.le_trans hxb (hbMin z hTail)
      · refine ⟨bRest, by simp [hbMem], ?_⟩
        intro z hz
        rcases List.mem_cons.mp hz with rfl | hTail
        · omega
        · exact hbMin z hTail

/-- Theorem 49 (`syndrome_cut_ml`):
    1. The intersection-of-spans reduced syndrome trellis (`syndromeCutPathCheck [] cols 0`)
       accepts `bits` if and only if `bits` has length `cols.length` and zero full-word syndrome
       (`directColsSyndrome cols bits = 0`).
    2. For every integer path cost `costFn : List Bool → Int`, the set of valid reduced-trellis
       paths is non-empty and attains the exact minimum cost across all zero-syndrome codewords.
    3. `gf2InSpan cols s` decides exact `GF(2)` column-span membership and `gf2BasisOfCols cols` is
       `GF(2)`-linearly independent of rank `gf2RankCols cols`.
    4. At every section `i < cols.length`, the actual executed reduced-trellis branch count
       `syndromeCutValidBranchesAt cols i` equals
       `2 ^ (gf2RankCols (cols.take i) + 1 + gf2RankCols (cols.drop (i + 1)) - gf2RankCols cols)`
       (`B2-28`, `src/golay/syndrome.cpp:302-339`), summing to `syndromeCutExecutedBranches cols`
       (`21,756` on `POCSAG32`, `316` on `BT15`, vs inclusive-rank cut sums `14,972` and `220`). -/
theorem syndrome_cut_ml (cols : List Nat) (costFn : List Bool → Int) :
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
    syndromeCutInclusiveRankSum kBt15PermutedCols = 220 := by
  have hCutIff : ∀ bits : List Bool,
      syndromeCutPathCheck [] cols 0 bits = true ↔
        (bits.length = cols.length ∧ directColsSyndrome cols bits = 0) :=
    fun bits => syndromeCutPathCheck_iff cols [] 0 bits (inColSpan_zero [])
  let validPaths := (allBoolLists cols.length).filter (syndromeCutPathCheck [] cols 0)
  have hZeroMem : List.replicate cols.length false ∈ validPaths := by
    dsimp only [validPaths]
    rw [List.mem_filter]
    refine ⟨(allBoolLists_mem_iff cols.length _).mpr List.length_replicate, ?_⟩
    rw [hCutIff]
    refine ⟨List.length_replicate, ?_⟩
    clear validPaths hCutIff
    induction cols with
    | nil => rfl
    | cons c cs ih =>
        simp [List.replicate, directColsSyndrome, ih]
  have hValidNe : validPaths ≠ [] := by
    intro hNil
    rw [hNil] at hZeroMem
    nomatch hZeroMem
  rcases exists_min_on_nonempty_list costFn validPaths hValidNe with ⟨bestBits, hBestMem, hBestLe⟩
  rw [List.mem_filter] at hBestMem
  refine ⟨hCutIff, ⟨bestBits, hBestMem.2, ?_⟩, gf2InSpan_iff cols, ?_,
          syndromeCutValidBranchesAt_eq cols, ?_,
          cert_pocsag32_exec_branches, cert_bt15_exec_branches,
          cert_pocsag32_inc_rank, cert_bt15_inc_rank⟩
  · intro bits hLen hSyn0
    apply hBestLe bits
    dsimp only [validPaths]
    rw [List.mem_filter]
    exact ⟨(allBoolLists_mem_iff cols.length bits).mpr hLen, (hCutIff bits).mpr ⟨hLen, hSyn0⟩⟩
  · intro coeff hLen hSyn0
    rcases gf2BasisOfCols_spec cols with ⟨ps, hEch, _⟩
    unfold gf2RankCols at hLen
    exact echelon_indep hEch coeff hLen (fun q _ => by rw [hSyn0, Nat.zero_testBit])
  · unfold syndromeCutExecutedBranches
    apply foldl_congr_mem_local
    intro i hi acc
    have hiLt : i < cols.length := List.mem_range.mp hi
    dsimp only
    rw [syndromeCutValidBranchesAt_eq cols i hiLt, one_shiftLeft_eq_two_pow]

/-! ### 2. Acyclic Trellis ACS Optimality & Last-Deviation List Partition (Theorem 50) -/

private theorem trellisEndState_append {S : Nat} (nextSt : Fin S → Bool → Fin S) :
    ∀ (xs ys : List Bool) (s0 : Fin S),
      trellisEndState nextSt s0 (xs ++ ys) =
        trellisEndState nextSt (trellisEndState nextSt s0 xs) ys
  | [], _, _ => rfl
  | b :: xs, ys, s0 => trellisEndState_append nextSt xs ys (nextSt s0 b)

private theorem trellisPathCost_append {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    ∀ (xs ys : List Bool) (t : Nat) (s0 : Fin S),
      trellisPathCost nextSt branchCost t s0 (xs ++ ys) =
        trellisPathCost nextSt branchCost t s0 xs +
        trellisPathCost nextSt branchCost (t + xs.length) (trellisEndState nextSt s0 xs) ys
  | [], ys, t, s0 => by simp [trellisPathCost, trellisEndState]
  | b :: xs, ys, t, s0 => by
      simp only [List.cons_append, List.length_cons, trellisPathCost, trellisEndState]
      rw [trellisPathCost_append nextSt branchCost xs ys (t + 1) (nextSt s0 b)]
      have hT : t + 1 + xs.length = t + (xs.length + 1) := by omega
      rw [hT, Int.add_assoc]

private theorem optMinOriginPath_props {Orig : Type} (P : Int × Orig × List Bool → Prop)
    (a b : Option (Int × Orig × List Bool)) :
    (optMinOriginPath a b = none ↔ (a = none ∧ b = none)) ∧
    (∀ r, optMinOriginPath a b = some r →
      (a = some r ∨ b = some r) ∧
      (∀ ra, a = some ra → r.1 ≤ ra.1) ∧
      (∀ rb, b = some rb → r.1 ≤ rb.1)) ∧
    ((∀ ra, a = some ra → P ra) → (∀ rb, b = some rb → P rb) →
      ∀ r, optMinOriginPath a b = some r → P r) := by
  cases a with
  | none =>
      cases b with
      | none =>
          simp [optMinOriginPath]
      | some rb =>
          rcases rb with ⟨cb, ob, pb⟩
          simp only [optMinOriginPath, Option.some.injEq]
          refine ⟨by simp, ?_, ?_⟩
          · intro r hr; subst hr; simp
          · intro _ hPb r hr; subst hr; exact hPb _ rfl
  | some ra =>
      rcases ra with ⟨ca, oa, pa⟩
      cases b with
      | none =>
          simp only [optMinOriginPath, Option.some.injEq]
          refine ⟨by simp, ?_, ?_⟩
          · intro r hr; subst hr; simp
          · intro hPa _ r hr; subst hr; exact hPa _ rfl
      | some rb =>
          rcases rb with ⟨cb, ob, pb⟩
          simp only [optMinOriginPath]
          by_cases hle : ca ≤ cb
          · simp only [hle, ↓reduceIte, Option.some.injEq]
            refine ⟨by simp, ?_, ?_⟩
            · intro r hr; subst hr
              refine ⟨Or.inl rfl, ?_, ?_⟩
              · intro x hx; subst hx; exact Int.le_refl _
              · intro x hx; subst hx; exact hle
            · intro hPa _ r hr; subst hr; exact hPa _ rfl
          · simp only [hle, ↓reduceIte, Option.some.injEq]
            refine ⟨by simp, ?_, ?_⟩
            · intro r hr; subst hr
              refine ⟨Or.inr rfl, ?_, ?_⟩
              · intro x hx; subst hx; omega
              · intro x hx; subst hx; exact Int.le_refl _
            · intro _ hPb r hr; subst hr; exact hPb _ rfl

private theorem list_reverse_ind {α : Type} (P : List α → Prop)
    (hNil : P [])
    (hSnoc : ∀ (xs : List α) (a : α), P xs → P (xs ++ [a])) :
    ∀ xs : List α, P xs := by
  have hAux : ∀ rev : List α, P rev.reverse := by
    intro rev
    induction rev with
    | nil => exact hNil
    | cons a rs ih =>
        rw [List.reverse_cons]
        exact hSnoc rs.reverse a ih
  intro xs
  have h := hAux xs.reverse
  rw [List.reverse_reverse] at h
  exact h
private theorem list_snoc_bool :
    ∀ (xs : List Bool), xs = [] ∨ ∃ (pref : List Bool) (b : Bool), xs = pref ++ [b]
  | [] => Or.inl rfl
  | x :: xs => by
      rcases list_snoc_bool xs with rfl | ⟨pref, b, rfl⟩
      · exact Or.inr ⟨[], x, rfl⟩
      · exact Or.inr ⟨x :: pref, b, rfl⟩

private theorem trellisAcsStep_preserves {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initActive : Fin S → Option Int)
    (t0 steps : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool))
    (hDp : AcyclicDpValid nextSt branchCost initActive t0 steps dp) :
    AcyclicDpValid nextSt branchCost initActive t0 (steps + 1)
      (trellisAcsStep nextSt branchCost (t0 + steps) dp) := by
  intro dst
  unfold trellisAcsStep
  let tCur := t0 + steps
  let tryEdge (src : Fin S) (b : Bool) : Option (Int × Fin S × List Bool) :=
    if nextSt src b == dst then
      match dp src with
      | none => none
      | some (cPrev, orig, pPrev) =>
          some (cPrev + branchCost tCur src b, orig, pPrev ++ [b])
    else
      none
  let ValidCand (r : Int × Fin S × List Bool) : Prop :=
    ∃ v0 : Int,
      initActive r.2.1 = some v0 ∧
      r.2.2.length = steps + 1 ∧
      trellisEndState nextSt r.2.1 r.2.2 = dst ∧
      r.1 = v0 + trellisPathCost nextSt branchCost t0 r.2.1 r.2.2
  have hTryValid : ∀ (src : Fin S) (b : Bool) (r : Int × Fin S × List Bool),
      tryEdge src b = some r → ValidCand r := by
    intro src b r hTe
    dsimp only [tryEdge] at hTe
    by_cases hNxt : nextSt src b == dst
    · simp only [hNxt, ↓reduceIte] at hTe
      have hNxtEq : nextSt src b = dst := beq_iff_eq.mp hNxt
      cases hSrc : dp src with
      | none => rw [hSrc] at hTe; nomatch hTe
      | some prev =>
          rcases prev with ⟨cPrev, orig, pPrev⟩
          rw [hSrc] at hTe
          simp only [Option.some.injEq] at hTe
          subst hTe
          rcases ((hDp src).2 cPrev orig pPrev hSrc).1 with ⟨v0, hInit, hPLen, hPEnd, hPCost⟩
          refine ⟨v0, hInit, by simp [hPLen], ?_, ?_⟩
          · rw [trellisEndState_append, hPEnd]
            simp [trellisEndState, hNxtEq]
          · rw [trellisPathCost_append, hPLen, hPEnd]
            simp only [trellisPathCost]
            dsimp only [tCur]
            omega
    · simp [hNxt] at hTe
  -- Fold invariant across xs : List (Fin S)
  have hFold : ∀ (xs : List (Fin S)),
      let res := xs.foldl
        (fun best src => optMinOriginPath (optMinOriginPath best (tryEdge src false)) (tryEdge src true))
        none
      (res = none → ∀ src ∈ xs, ∀ b : Bool, tryEdge src b = none) ∧
      (∀ r, res = some r →
        ValidCand r ∧
        ∀ src ∈ xs, ∀ (b : Bool) (rc : Int × Fin S × List Bool),
          tryEdge src b = some rc → r.1 ≤ rc.1) := by
    refine list_reverse_ind
      (fun xs =>
        let res := xs.foldl
          (fun best src => optMinOriginPath (optMinOriginPath best (tryEdge src false)) (tryEdge src true))
          none
        (res = none → ∀ src ∈ xs, ∀ b : Bool, tryEdge src b = none) ∧
        (∀ r, res = some r →
          ValidCand r ∧
          ∀ src ∈ xs, ∀ (b : Bool) (rc : Int × Fin S × List Bool),
            tryEdge src b = some rc → r.1 ≤ rc.1))
      ?_ ?_
    · exact ⟨(fun _ _ h => nomatch h), (fun _ h => nomatch h)⟩
    · intro xs src ih
      dsimp only at ih ⊢
      rw [List.foldl_append, List.foldl_cons, List.foldl_nil]
      let prevRes := xs.foldl
        (fun best s => optMinOriginPath (optMinOriginPath best (tryEdge s false)) (tryEdge s true))
        none
      let midRes := optMinOriginPath prevRes (tryEdge src false)
      let curRes := optMinOriginPath midRes (tryEdge src true)
      rcases optMinOriginPath_props ValidCand prevRes (tryEdge src false) with
        ⟨hMidNone, hMidSome, hMidValid⟩
      rcases optMinOriginPath_props ValidCand midRes (tryEdge src true) with
        ⟨hCurNone, hCurSome, hCurValid⟩
      refine ⟨?_, ?_⟩
      · intro hC0
        rcases hCurNone.mp hC0 with ⟨hM0, hTrue0⟩
        rcases hMidNone.mp hM0 with ⟨hP0, hFalse0⟩
        intro s hs b
        simp only [List.mem_append, List.mem_singleton] at hs
        rcases hs with hsOld | rfl
        · exact ih.1 hP0 s hsOld b
        · cases b
          · exact hFalse0
          · exact hTrue0
      · intro r hCr
        have hValR : ValidCand r :=
          hCurValid
            (fun rm hMr => hMidValid (fun rp hPr => (ih.2 rp hPr).1) (hTryValid src false) rm hMr)
            (hTryValid src true)
            r hCr
        rcases hCurSome r hCr with ⟨_, hLeMid, hLeTrue⟩
        refine ⟨hValR, ?_⟩
        intro s hs b rc hTeRc
        simp only [List.mem_append, List.mem_singleton] at hs
        rcases hs with hsOld | rfl
        · cases hPrevMatch : prevRes with
          | none =>
              have hNoneOld := ih.1 hPrevMatch s hsOld b
              rw [hNoneOld] at hTeRc
              nomatch hTeRc
          | some rp =>
              have hRpLeRc : rp.1 ≤ rc.1 := (ih.2 rp hPrevMatch).2 s hsOld b rc hTeRc
              cases hMidMatch : midRes with
              | none =>
                  have hP0 := (hMidNone.mp hMidMatch).1
                  rw [hPrevMatch] at hP0
                  nomatch hP0
              | some rm =>
                  have hRmLeRp : rm.1 ≤ rp.1 := (hMidSome rm hMidMatch).2.1 rp hPrevMatch
                  have hRLeRm : r.1 ≤ rm.1 := hLeMid rm hMidMatch
                  omega
        · cases b
          · cases hMidMatch : midRes with
            | none =>
                have hF0 := (hMidNone.mp hMidMatch).2
                rw [hF0] at hTeRc
                nomatch hTeRc
            | some rm =>
                have hRmLeRc : rm.1 ≤ rc.1 := (hMidSome rm hMidMatch).2.2 rc hTeRc
                have hRLeRm : r.1 ≤ rm.1 := hLeMid rm hMidMatch
                omega
          · exact hLeTrue rc hTeRc
  rcases hFold (List.finRange S) with ⟨hAllNone, hSomeOpt⟩
  constructor
  · intro hResNone s0 v0 bits hInit hLen hEnd
    rcases list_snoc_bool bits with rfl | ⟨pref, bLast, rfl⟩
    · simp at hLen
    · rw [List.length_append, List.length_singleton] at hLen
      have hPrefLen : pref.length = steps := by omega
      let src := trellisEndState nextSt s0 pref
      rw [trellisEndState_append] at hEnd
      simp only [trellisEndState] at hEnd
      have hTeNone := hAllNone hResNone src (List.mem_finRange src) bLast
      dsimp only [tryEdge] at hTeNone
      have hNxtTrue : (nextSt src bLast == dst) = true := beq_iff_eq.mpr hEnd
      rw [hNxtTrue] at hTeNone
      simp only [↓reduceIte] at hTeNone
      cases hSrc : dp src with
      | none =>
          exact (hDp src).1 hSrc s0 v0 pref hInit hPrefLen rfl
      | some prev =>
          rcases prev with ⟨_, _, _⟩
          rw [hSrc] at hTeNone
          nomatch hTeNone
  · intro cBest orig pBest hResSome
    rcases hSomeOpt (cBest, orig, pBest) hResSome with ⟨hVal, hMinEdges⟩
    refine ⟨hVal, ?_⟩
    intro s0 v0 bits hInit hLen hEnd
    rcases list_snoc_bool bits with rfl | ⟨pref, bLast, rfl⟩
    · simp at hLen
    · rw [List.length_append, List.length_singleton] at hLen
      have hPrefLen : pref.length = steps := by omega
      let src := trellisEndState nextSt s0 pref
      rw [trellisEndState_append] at hEnd
      simp only [trellisEndState] at hEnd
      cases hSrc : dp src with
      | none =>
          exact False.elim ((hDp src).1 hSrc s0 v0 pref hInit hPrefLen rfl)
      | some prev =>
          rcases prev with ⟨cPrev, oPrev, pPrev⟩
          have hPrevLe := ((hDp src).2 cPrev oPrev pPrev hSrc).2 s0 v0 pref hInit hPrefLen rfl
          have hTeSome : tryEdge src bLast =
              some (cPrev + branchCost tCur src bLast, oPrev, pPrev ++ [bLast]) := by
            dsimp only [tryEdge]
            have hNxtTrue : (nextSt src bLast == dst) = true := beq_iff_eq.mpr hEnd
            rw [hNxtTrue, hSrc]
            simp
          have hBestLeEdge := hMinEdges src (List.mem_finRange src) bLast _ hTeSome
          dsimp only at hBestLeEdge
          rw [trellisPathCost_append, hPrefLen]
          simp only [trellisPathCost]
          dsimp only [tCur, src] at hBestLeEdge ⊢
          omega

theorem trellisAcsRun_valid {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initActive : Fin S → Option Int) :
    ∀ (steps t0 : Nat) (dp : Fin S → Option (Int × Fin S × List Bool)) (pastSteps : Nat),
      AcyclicDpValid nextSt branchCost initActive t0 pastSteps dp →
      AcyclicDpValid nextSt branchCost initActive t0 (pastSteps + steps)
        (trellisAcsRun nextSt branchCost (t0 + pastSteps) steps dp)
  | 0, t0, dp, pastSteps, hDp => by
      simp only [Nat.add_zero, trellisAcsRun]
      exact hDp
  | steps + 1, t0, dp, pastSteps, hDp => by
      rw [trellisAcsRun]
      have hStep := trellisAcsStep_preserves nextSt branchCost initActive t0 pastSteps dp hDp
      have hT : t0 + pastSteps + 1 = t0 + (pastSteps + 1) := by omega
      rw [hT]
      have hAdd : pastSteps + (steps + 1) = (pastSteps + 1) + steps := by omega
      rw [hAdd]
      exact trellisAcsRun_valid nextSt branchCost initActive steps t0 _ (pastSteps + 1) hStep

theorem trellisAcsRun_from_init {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initActive : Fin S → Option Int)
    (t0 steps : Nat) :
    let dp0 : Fin S → Option (Int × Fin S × List Bool) := fun s =>
      match initActive s with
      | some v => some (v, s, [])
      | none => none
    AcyclicDpValid nextSt branchCost initActive t0 steps
      (trellisAcsRun nextSt branchCost t0 steps dp0) := by
  intro dp0
  have h0 : AcyclicDpValid nextSt branchCost initActive t0 0 dp0 := by
    intro dst
    dsimp only [dp0]
    constructor
    · intro hNone s0 v0 bits hInit hLen hEnd
      cases bits with
      | nil =>
          simp only [trellisEndState] at hEnd
          subst hEnd
          rw [hInit] at hNone
          nomatch hNone
      | cons _ _ => simp at hLen
    · intro cBest orig pBest hSome
      cases hAct : initActive dst with
      | none => rw [hAct] at hSome; nomatch hSome
      | some vd =>
          rw [hAct] at hSome
          injection hSome with hTuple
          rcases Prod.mk.inj hTuple with ⟨rfl, hRest⟩
          rcases Prod.mk.inj hRest with ⟨hOrig, hPath⟩
          subst hOrig
          subst hPath
          refine ⟨⟨vd, hAct, rfl, rfl, by simp [trellisPathCost]⟩, ?_⟩
          intro s0 v0 bits hInit hLen hEnd
          cases bits with
          | nil =>
              simp only [trellisEndState] at hEnd
              subst hEnd
              rw [hAct] at hInit
              injection hInit with hEqV
              subst hEqV
              simp [trellisPathCost]
          | cons _ _ => simp at hLen
  have hRun := trellisAcsRun_valid nextSt branchCost initActive steps t0 dp0 0 h0
  simp only [Nat.zero_add, Nat.add_zero] at hRun
  exact hRun

/-! ### 2b. Last-Deviation Subspace Partition Helpers -/

private theorem flipBoolListAt_length (bs : List Bool) (idx : Nat) :
    (flipBoolListAt bs idx).length = bs.length := by
  unfold flipBoolListAt
  rw [List.length_map, List.length_range]

private theorem flipBoolListAt_getD (bs : List Bool) (idx i : Nat) (hi : i < bs.length) :
    (flipBoolListAt bs idx).getD i false =
      if i == idx then !(bs.getD i false) else bs.getD i false := by
  unfold flipBoolListAt
  have hLen : ((List.range bs.length).map
      (fun j => if j == idx then !(bs.getD j false) else bs.getD j false)).length = bs.length := by
    rw [List.length_map, List.length_range]
  rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem (by rw [hLen]; exact hi)]
  simp [hi]

private theorem list_ext_getD_bool :
    ∀ (xs ys : List Bool),
      xs.length = ys.length →
      (∀ i : Nat, i < xs.length → xs.getD i false = ys.getD i false) →
      xs = ys
  | [], [], _, _ => rfl
  | x :: xs, y :: ys, hL, hGet => by
      simp only [List.length_cons] at hL
      have h0 := hGet 0 (Nat.zero_lt_succ _)
      simp only [List.getD_cons_zero] at h0
      subst h0
      refine congrArg (x :: ·) (list_ext_getD_bool xs ys (by omega) ?_)
      intro i hi
      have hSucc := hGet (i + 1) (Nat.succ_lt_succ hi)
      simp only [List.getD_cons_succ] at hSucc
      exact hSucc
  | [], _ :: _, hL, _ => by simp at hL
  | _ :: _, [], hL, _ => by simp at hL

private theorem exists_last_diff_below :
    ∀ (K : Nat) (cand base : List Bool),
      K ≤ base.length →
      cand.length = base.length →
      (∃ j < K, cand.getD j false ≠ base.getD j false) →
      ∃ d < K,
        cand.getD d false ≠ base.getD d false ∧
        ∀ i : Nat, d < i → i < K → cand.getD i false = base.getD i false
  | 0, _, _, _, _, ⟨_, hj, _⟩ => by omega
  | s + 1, cand, base, hKLe, hLenEq, ⟨j0, hj0Lt, hj0Ne⟩ => by
      by_cases hAtS : cand.getD s false = base.getD s false
      · have hj0LtS : j0 < s := by
          by_cases hEq : j0 = s
          · subst hEq; exact False.elim (hj0Ne hAtS)
          · omega
        rcases exists_last_diff_below s cand base (by omega) hLenEq ⟨j0, hj0LtS, hj0Ne⟩ with
          ⟨d, hdLt, hdNe, hdAfter⟩
        refine ⟨d, Nat.lt_trans hdLt (Nat.lt_succ_self s), hdNe, ?_⟩
        intro i hdi hiLt1
        by_cases his : i = s
        · subst his; exact hAtS
        · exact hdAfter i hdi (by omega)
      · exact ⟨s, Nat.lt_succ_self s, hAtS, fun i hsi hiLt1 => by omega⟩

/-! ### 2c. Bounded Sorted List-Viterbi Frontier Helpers (`src/viterbi/engine.cpp:850-1015`) -/

private theorem take_length_le_local {α : Type} :
    ∀ (k : Nat) (xs : List α), (xs.take k).length ≤ k
  | 0, _ => Nat.zero_le 0
  | _ + 1, [] => Nat.zero_le _
  | k + 1, _ :: xr => Nat.succ_le_succ (take_length_le_local k xr)

private theorem mem_of_mem_take_local {α : Type} :
    ∀ {k : Nat} {xs : List α} {y : α}, y ∈ xs.take k → y ∈ xs
  | 0, _, _, h => nomatch h
  | _ + 1, [], _, h => nomatch h
  | _ + 1, x :: xr, y, h => by
      rcases List.mem_cons.mp h with rfl | hIn
      · exact List.mem_cons_self
      · exact List.mem_cons_of_mem x (mem_of_mem_take_local hIn)

private theorem pairwise_take_local {α : Type} (R : α → α → Prop) :
    ∀ (k : Nat) (xs : List α), xs.Pairwise R → (xs.take k).Pairwise R
  | 0, _, _ => List.Pairwise.nil
  | _ + 1, [], _ => List.Pairwise.nil
  | k + 1, _ :: xr, hPw => by
      cases hPw with
      | cons hHead hTail =>
          exact List.Pairwise.cons
            (fun y hy => hHead y (mem_of_mem_take_local hy))
            (pairwise_take_local R k xr hTail)

private theorem pairwise_append_cross_local {α : Type} (R : α → α → Prop) :
    ∀ (as bs : List α), (as ++ bs).Pairwise R → ∀ a ∈ as, ∀ b ∈ bs, R a b
  | [], _, _, _, ha, _, _ => nomatch ha
  | x :: xr, bs, hPw, a, ha, b, hb => by
      cases hPw with
      | cons hHead hTail =>
          rcases List.mem_cons.mp ha with rfl | hIn
          · exact hHead b (List.mem_append_right xr hb)
          · exact pairwise_append_cross_local R xr bs hTail a hIn b hb

private theorem pairwise_snoc_local {α : Type} (R : α → α → Prop) :
    ∀ (xs : List α) (y : α), xs.Pairwise R → (∀ x ∈ xs, R x y) → (xs ++ [y]).Pairwise R
  | [], _, _, _ => List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | x :: xr, y, hPw, hAll => by
      cases hPw with
      | cons hHead hTail =>
          refine List.Pairwise.cons ?_
            (pairwise_snoc_local R xr y hTail (fun z hz => hAll z (List.mem_cons_of_mem x hz)))
          intro z hz
          rcases List.mem_append.mp hz with hIn | hSing
          · exact hHead z hIn
          · simp only [List.mem_singleton] at hSing
            subst hSing
            exact hAll x List.mem_cons_self

private theorem listFrontierInsertAux_mem {α : Type} (cost : α → Int) (item : α) :
    ∀ (xs : List α) (y : α),
      y ∈ listFrontierInsertAux cost item xs ↔ (y = item ∨ y ∈ xs)
  | [], y => by
      simp [listFrontierInsertAux]
  | x :: xr, y => by
      unfold listFrontierInsertAux
      by_cases hLt : cost item < cost x
      · simp [hLt]
      · simp only [hLt, ↓reduceIte, List.mem_cons]
        rw [listFrontierInsertAux_mem cost item xr y]
        constructor
        · rintro (rfl | rfl | hIn)
          · exact Or.inr (Or.inl rfl)
          · exact Or.inl rfl
          · exact Or.inr (Or.inr hIn)
        · rintro (rfl | rfl | hIn)
          · exact Or.inr (Or.inl rfl)
          · exact Or.inl rfl
          · exact Or.inr (Or.inr hIn)

private theorem listFrontierInsertAux_pairwise {α : Type} (cost : α → Int) (item : α) :
    ∀ (xs : List α),
      xs.Pairwise (fun a b => cost a ≤ cost b) →
      (listFrontierInsertAux cost item xs).Pairwise (fun a b => cost a ≤ cost b)
  | [], _ => List.Pairwise.cons (fun _ h => nomatch h) List.Pairwise.nil
  | x :: xr, hPw => by
      cases hPw with
      | cons hHead hTail =>
          unfold listFrontierInsertAux
          by_cases hLt : cost item < cost x
          · simp only [hLt, ↓reduceIte]
            refine List.Pairwise.cons ?_ (List.Pairwise.cons hHead hTail)
            intro z hz
            rcases List.mem_cons.mp hz with rfl | hIn
            · omega
            · have hxz := hHead z hIn
              omega
          · simp only [hLt, ↓reduceIte]
            refine List.Pairwise.cons ?_ (listFrontierInsertAux_pairwise cost item xr hTail)
            intro z hz
            rcases (listFrontierInsertAux_mem cost item xr z).mp hz with rfl | hIn
            · omega
            · exact hHead z hIn

private theorem listFrontierInsert_spec {α : Type} (cost : α → Int) (cap : Nat)
    (item : α) (frontier : List α)
    (hPw : frontier.Pairwise (fun n1 n2 => cost n1 ≤ cost n2)) :
    let ins := listFrontierInsert cost cap item frontier
    ins.length ≤ cap ∧
    ins.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) ∧
    (∀ y ∈ ins, y = item ∨ y ∈ frontier) ∧
    (∀ kept ∈ ins, ∀ evicted ∈ (listFrontierInsertAux cost item frontier).drop cap,
      cost kept ≤ cost evicted) := by
  dsimp only [listFrontierInsert]
  let aux := listFrontierInsertAux cost item frontier
  have hAuxPw : aux.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) :=
    listFrontierInsertAux_pairwise cost item frontier hPw
  refine ⟨take_length_le_local cap aux,
          pairwise_take_local (fun n1 n2 => cost n1 ≤ cost n2) cap aux hAuxPw,
          ?_, ?_⟩
  · intro y hy
    exact (listFrontierInsertAux_mem cost item frontier y).mp (mem_of_mem_take_local hy)
  · intro kept hKept evicted hEvicted
    have hSplit : (aux.take cap ++ aux.drop cap).Pairwise (fun n1 n2 => cost n1 ≤ cost n2) := by
      rw [List.take_append_drop]
      exact hAuxPw
    exact pairwise_append_cross_local (fun n1 n2 => cost n1 ≤ cost n2)
      (aux.take cap) (aux.drop cap) hSplit kept hKept evicted hEvicted

private theorem listFrontierInsertMany_preserves {α : Type} (cost : α → Int) (cap : Nat)
    (P : α → Prop) :
    ∀ (items : List α) (frontier : List α),
      frontier.length ≤ cap →
      frontier.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) →
      (∀ y ∈ frontier, P y) →
      (∀ it ∈ items, P it) →
      let out := listFrontierInsertMany cost cap frontier items
      out.length ≤ cap ∧
      out.Pairwise (fun n1 n2 => cost n1 ≤ cost n2) ∧
      (∀ y ∈ out, P y)
  | [], frontier, hLen, hPw, hPF, _ => by
      dsimp only [listFrontierInsertMany]
      exact ⟨hLen, hPw, hPF⟩
  | item0 :: rest, frontier, _, hPw, hPF, hPItems => by
      unfold listFrontierInsertMany
      simp only [List.foldl_cons]
      rcases listFrontierInsert_spec cost cap item0 frontier hPw with ⟨hLen1, hPw1, hMem1, _⟩
      have hPF1 : ∀ y ∈ listFrontierInsert cost cap item0 frontier, P y := by
        intro y hy
        rcases hMem1 y hy with rfl | hInF
        · exact hPItems y List.mem_cons_self
        · exact hPF y hInF
      exact listFrontierInsertMany_preserves cost cap P rest
        (listFrontierInsert cost cap item0 frontier) hLen1 hPw1 hPF1
        (fun z hz => hPItems z (List.mem_cons_of_mem item0 hz))

/-- Theorem 50 (`viterbi_list_partition`):
    1. **Acyclic ACS Optimality:** On any finite `S`-state acyclic trellis, `trellisAcsRun` returns
       `none` on unreachable states and returns a valid `steps`-bit path attaining the global minimum
       cumulative `v0 + trellisPathCost` for every reachable state `dst : Fin S`.
    2. **Disjoint Exhaustive Last-Deviation Split:** Every subspace `(base, freeLen)`
       (`freeLen <= base.length`) partitions exhaustively into `{base}` and the `freeLen` child
       subspaces `lastDevChildren base freeLen`, with `{base}` disjoint from every child and all
       child subspaces pairwise disjoint.
    3. **Bounded Sorted List-Viterbi Frontier Step Preservation (`src/viterbi/engine.cpp:850-1015`):**
       `listFrontierInsert` preserves capacity `<= cap`, `Pairwise` sortedness, and evicted-entry
       dominance; root batch insertion establishes `ListFrontierInv`; every pop-and-split iteration
       `listFrontierPopStep` preserves `ListFrontierInv` under cost-monotone child expansion; and
       every popped entry beats or ties all candidates in remaining frontier subspaces. -/
theorem viterbi_list_partition {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initActive : Fin S → Option Int)
    (t0 steps : Nat) :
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
              node ∈ frontier → subspace node q → cost p ≤ pathCost q))) := by
  refine ⟨trellisAcsRun_from_init nextSt branchCost initActive t0 steps, ?_, ?_⟩
  · intro base freeLen hFreeLe
    refine ⟨?_, ?_, ?_⟩
    · intro cand
      constructor
      · rintro ⟨hLenEq, hFixed⟩
        by_cases hAnyDiff : ∃ j < freeLen, cand.getD j false ≠ base.getD j false
        · right
          rcases exists_last_diff_below freeLen cand base hFreeLe hLenEq hAnyDiff with
            ⟨d, hdLt, hdNe, hdAfter⟩
          refine ⟨(flipBoolListAt base d, d), ?_, ?_⟩
          · unfold lastDevChildren
            rw [List.mem_map]
            exact ⟨d, List.mem_range.mpr hdLt, rfl⟩
          · dsimp only [inLastDevSubspace]
            rw [flipBoolListAt_length]
            refine ⟨hLenEq, ?_⟩
            intro i hdi hiBase
            rw [flipBoolListAt_getD base d i hiBase]
            by_cases hid : i == d
            · have hiEq : i = d := beq_iff_eq.mp hid
              subst hiEq
              simp only [beq_self_eq_true, ↓reduceIte]
              cases h1 : cand.getD i false <;> cases h2 : base.getD i false <;>
                rw [h1, h2] at hdNe <;> simp at hdNe ⊢
            · simp only [hid, Bool.false_eq_true, ↓reduceIte]
              have hGt : d < i := by
                have hne : i ≠ d := fun e => hid (beq_iff_eq.mpr e)
                omega
              by_cases hiFree : i < freeLen
              · exact hdAfter i hGt hiFree
              · exact hFixed i (by omega) hiBase
        · left
          apply list_ext_getD_bool cand base hLenEq
          intro i hiCand
          rw [hLenEq] at hiCand
          by_cases hiFree : i < freeLen
          · apply Classical.byContradiction
            intro hNe
            exact hAnyDiff ⟨i, hiFree, hNe⟩
          · exact hFixed i (by omega) hiCand
      · rintro (rfl | ⟨ch, hChMem, hInCh⟩)
        · exact ⟨rfl, fun _ _ _ => rfl⟩
        · unfold lastDevChildren at hChMem
          rw [List.mem_map] at hChMem
          rcases hChMem with ⟨d, hdRange, rfl⟩
          have hdLt : d < freeLen := List.mem_range.mp hdRange
          rcases hInCh with ⟨hLenCh, hFixedCh⟩
          rw [flipBoolListAt_length] at hLenCh hFixedCh
          refine ⟨hLenCh, ?_⟩
          intro i hiFree hiBase
          have h1 := hFixedCh i (by omega) hiBase
          rw [flipBoolListAt_getD base d i hiBase] at h1
          have hidF : (i == d) = false := beq_false_of_ne (by omega)
          rw [hidF] at h1
          simpa using h1
    · intro ch hChMem hBaseIn
      unfold lastDevChildren at hChMem
      rw [List.mem_map] at hChMem
      rcases hChMem with ⟨d, hdRange, rfl⟩
      have hdLt : d < freeLen := List.mem_range.mp hdRange
      have hdBase : d < base.length := Nat.lt_of_lt_of_le hdLt hFreeLe
      have hEqAtD := hBaseIn.2 d (Nat.le_refl d) (by rw [flipBoolListAt_length]; exact hdBase)
      rw [flipBoolListAt_getD base d d hdBase, beq_self_eq_true] at hEqAtD
      cases base.getD d false <;> simp at hEqAtD
    · intro i j hi hj hij cand hInI hInJ
      have hChildrenLen : (lastDevChildren base freeLen).length = freeLen := by
        unfold lastDevChildren; simp
      have hiFree : i < freeLen := hChildrenLen ▸ hi
      have hjFree : j < freeLen := hChildrenLen ▸ hj
      have hGetI : (lastDevChildren base freeLen)[i]'hi = (flipBoolListAt base i, i) := by
        unfold lastDevChildren at hi ⊢; simp
      have hGetJ : (lastDevChildren base freeLen)[j]'hj = (flipBoolListAt base j, j) := by
        unfold lastDevChildren at hj ⊢; simp
      rw [hGetI] at hInI
      rw [hGetJ] at hInJ
      have hDisjLt : ∀ {a b : Nat} (ha : a < freeLen) (hb : b < freeLen), a < b →
          inLastDevSubspace (flipBoolListAt base a) a cand →
          inLastDevSubspace (flipBoolListAt base b) b cand → False := by
        intro a b _ hb hab hA hB
        have hbBase : b < base.length := Nat.lt_of_lt_of_le hb hFreeLe
        have hEqA := hA.2 b (by omega) (by rw [flipBoolListAt_length]; exact hbBase)
        have hEqB := hB.2 b (Nat.le_refl b) (by rw [flipBoolListAt_length]; exact hbBase)
        rw [flipBoolListAt_getD base a b hbBase, beq_false_of_ne (by omega)] at hEqA
        rw [flipBoolListAt_getD base b b hbBase, beq_self_eq_true] at hEqB
        simp only [Bool.false_eq_true, ↓reduceIte] at hEqA hEqB
        rw [hEqA] at hEqB
        cases base.getD b false <;> simp at hEqB
      by_cases hlt : i < j
      · exact hDisjLt hiFree hjFree hlt hInI hInJ
      · exact hDisjLt hjFree hiFree (by omega) hInJ hInI
  · intro Node Path cost subspace pathCost cap expand
    refine ⟨?_, ?_, ?_⟩
    · intro item frontier _ hPw
      exact listFrontierInsert_spec cost cap item frontier hPw
    · intro roots
      rcases listFrontierInsertMany_preserves cost cap (fun _ => True) roots []
          (Nat.zero_le cap) List.Pairwise.nil (fun _ h => nomatch h) (fun _ _ => trivial) with
        ⟨hLenR, hPwR, _⟩
      exact ⟨hLenR, List.Pairwise.nil, hPwR, fun _ hp _ _ => nomatch hp⟩
    · intro hMono popped frontier hInv
      rcases hInv with ⟨hCap, hPopPw, hFrontPw, hPopLeFront⟩
      refine ⟨?_, ?_⟩
      · cases frontier with
        | nil =>
            dsimp only [listFrontierPopStep]
            exact ⟨Nat.zero_le cap, hPopPw, List.Pairwise.nil, fun _ _ _ hn => nomatch hn⟩
        | cons cur rest =>
            dsimp only [listFrontierPopStep]
            cases hFrontPw with
            | cons hCurLeRest hRestPw =>
                have hRestCap : rest.length ≤ cap := by
                  simp only [List.length_cons] at hCap
                  omega
                rcases listFrontierInsertMany_preserves cost cap (fun y => cost cur ≤ cost y)
                    (expand cur) rest hRestCap hRestPw hCurLeRest (hMono cur) with
                  ⟨hLenNext, hPwNext, hCurLeNext⟩
                have hPopLeCur : ∀ p ∈ popped, cost p ≤ cost cur :=
                  fun p hp => hPopLeFront p hp cur List.mem_cons_self
                have hPopNextPw : (popped ++ [cur]).Pairwise (fun p1 p2 => cost p1 ≤ cost p2) :=
                  pairwise_snoc_local (fun p1 p2 => cost p1 ≤ cost p2) popped cur hPopPw hPopLeCur
                refine ⟨hLenNext, hPopNextPw, hPwNext, ?_⟩
                intro p hp node hNode
                have hCurNode : cost cur ≤ cost node := hCurLeNext node hNode
                rcases List.mem_append.mp hp with hpOld | hpSing
                · exact Int.le_trans (hPopLeCur p hpOld) hCurNode
                · simp only [List.mem_singleton] at hpSing
                  subst hpSing
                  exact hCurNode
      · intro hLb
        refine ⟨hPopPw, ?_⟩
        intro p hp q node hNode hSub
        exact Int.le_trans (hPopLeFront p hp node hNode) (hLb node hNode q hSub)

/-! ### 3. Circular Tail-Biting Survivor Closure & Unconditional 4-Pass WAVA (Theorem 51) -/

private def bitsShiftVal : Nat → List Bool → Nat
  | acc, [] => acc
  | acc, b :: bs => bitsShiftVal (acc * 2 + if b then 1 else 0) bs

private theorem bitsShiftVal_decompose :
    ∀ (bs : List Bool) (acc : Nat),
      bitsShiftVal acc bs = acc * (2 ^ bs.length) + bitsShiftVal 0 bs
  | [], acc => by simp [bitsShiftVal]
  | b :: bs, acc => by
      simp only [bitsShiftVal, List.length_cons, Nat.zero_mul, Nat.zero_add]
      rw [bitsShiftVal_decompose bs (acc * 2 + if b then 1 else 0),
          bitsShiftVal_decompose bs (if b then 1 else 0),
          Nat.pow_succ, Nat.add_mul, Nat.mul_assoc, Nat.mul_comm 2 (2 ^ bs.length)]
      omega

private theorem bitsShiftVal_append :
    ∀ (xs ys : List Bool) (acc : Nat),
      bitsShiftVal acc (xs ++ ys) = bitsShiftVal (bitsShiftVal acc xs) ys
  | [], _, _ => rfl
  | b :: xs, ys, acc => bitsShiftVal_append xs ys (acc * 2 + if b then 1 else 0)

private theorem convRunStates_eq_mod (K : Nat) :
    ∀ (bs : List Bool) (st : Nat),
      bs ≠ [] →
      convRunStates K st bs = (bitsShiftVal st bs) % (2 ^ (K - 1))
  | [], _, hNe => False.elim (hNe rfl)
  | [b], st, _ => by
      simp only [convRunStates, convNextState, bitsShiftVal, Nat.shiftLeft_eq, Nat.one_mul, Nat.pow_one]
  | b1 :: b2 :: br, st, _ => by
      rw [convRunStates, convRunStates_eq_mod K (b2 :: br) (convNextState K st b1) (by simp)]
      simp only [bitsShiftVal, convNextState]
      have hM : 1 <<< (K - 1) = 2 ^ (K - 1) := by simp [Nat.shiftLeft_eq]
      have hSh : st <<< 1 = st * 2 := by simp [Nat.shiftLeft_eq]
      rw [hM, hSh]
      let M := 2 ^ (K - 1)
      let step1 := st * 2 + if b1 then 1 else 0
      change (bitsShiftVal (step1 % M) (b2 :: br)) % M = (bitsShiftVal step1 (b2 :: br)) % M
      rw [bitsShiftVal_decompose (b2 :: br) (step1 % M),
          bitsShiftVal_decompose (b2 :: br) step1]
      rw [Nat.add_mod ((step1 % M) * 2 ^ (b2 :: br).length),
          Nat.mul_mod (step1 % M),
          Nat.mod_mod_of_dvd step1 (Nat.dvd_refl M),
          ← Nat.mul_mod, ← Nat.add_mod]

private theorem dropAcsTie_optMinOriginPathTie {Orig : Type}
    (a b : Option (Int × Orig × List Bool × Bool)) :
    dropAcsTie (optMinOriginPathTie a b) = optMinOriginPath (dropAcsTie a) (dropAcsTie b) := by
  cases a with
  | none =>
      cases b <;> rfl
  | some ra =>
      rcases ra with ⟨ca, oa, pa, ta⟩
      cases b with
      | none => rfl
      | some rb =>
          rcases rb with ⟨cb, ob, pb, tb⟩
          dsimp only [optMinOriginPathTie, dropAcsTie, optMinOriginPath]
          by_cases hLt1 : ca < cb
          · have hLe : ca ≤ cb := Int.le_of_lt hLt1
            simp [hLt1, hLe]
          · by_cases hLt2 : cb < ca
            · have hNotLe : ¬(ca ≤ cb) := by omega
              simp [hLt1, hLt2, hNotLe]
            · have hLe : ca ≤ cb := by omega
              simp [hLt1, hLt2, hLe]

private theorem dropAcsTie_step {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (t : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Bool))
    (dst : Fin S) :
    dropAcsTie (trellisAcsStepTie nextSt branchCost t dp dst) =
      trellisAcsStep nextSt branchCost t (fun s => dropAcsTie (dp s)) dst := by
  unfold trellisAcsStepTie trellisAcsStep
  have hTry : ∀ (src : Fin S) (b : Bool),
      dropAcsTie
        (if nextSt src b == dst then
           match dp src with
           | none => none
           | some (cPrev, orig, pPrev, tiePrev) =>
               some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
         else none) =
      (if nextSt src b == dst then
         match dropAcsTie (dp src) with
         | none => none
         | some (cPrev, orig, pPrev) =>
             some (cPrev + branchCost t src b, orig, pPrev ++ [b])
       else none) := by
    intro src b
    by_cases hNxt : nextSt src b == dst
    · simp only [hNxt, ↓reduceIte]
      cases dp src with
      | none => rfl
      | some entry =>
          rcases entry with ⟨_, _, _, _⟩
          rfl
    · simp [hNxt, dropAcsTie]
  have hFold : ∀ (xs : List (Fin S)) (acc : Option (Int × Fin S × List Bool × Bool)),
      dropAcsTie
        (xs.foldl
          (fun best src =>
            let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Bool) :=
              if nextSt src b == dst then
                match dp src with
                | none => none
                | some (cPrev, orig, pPrev, tiePrev) =>
                    some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
              else none
            optMinOriginPathTie (optMinOriginPathTie best (tryBit false)) (tryBit true))
          acc) =
      xs.foldl
        (fun best src =>
          let tryBit (b : Bool) : Option (Int × Fin S × List Bool) :=
            if nextSt src b == dst then
              match dropAcsTie (dp src) with
              | none => none
              | some (cPrev, orig, pPrev) =>
                  some (cPrev + branchCost t src b, orig, pPrev ++ [b])
            else none
          optMinOriginPath (optMinOriginPath best (tryBit false)) (tryBit true))
        (dropAcsTie acc) := by
    intro xs
    induction xs with
    | nil => intro acc; rfl
    | cons src rest ih =>
        intro acc
        simp only [List.foldl_cons]
        rw [ih]
        congr 1
        rw [dropAcsTie_optMinOriginPathTie, dropAcsTie_optMinOriginPathTie, hTry src false, hTry src true]
  exact hFold (List.finRange S) none

private theorem dropAcsTie_run {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    ∀ (steps t : Nat) (dp : Fin S → Option (Int × Fin S × List Bool × Bool)),
      (fun dst => dropAcsTie (trellisAcsRunTie nextSt branchCost t steps dp dst)) =
        trellisAcsRun nextSt branchCost t steps (fun s => dropAcsTie (dp s))
  | 0, _, _ => rfl
  | steps + 1, t, dp => by
      simp only [trellisAcsRunTie, trellisAcsRun]
      rw [dropAcsTie_run nextSt branchCost steps (t + 1) (trellisAcsStepTie nextSt branchCost t dp)]
      congr 1
      funext dst
      exact dropAcsTie_step nextSt branchCost t dp dst

private def shiftAcsTieEntry {Orig : Type} (delta : Int) :
    Option (Int × Orig × List Bool × Bool) → Option (Int × Orig × List Bool × Bool)
  | none => none
  | some (c, o, p, t) => some (c + delta, o, p, t)

private theorem shiftAcsTieEntry_optMinOriginPathTie {Orig : Type}
    (delta : Int) (a b : Option (Int × Orig × List Bool × Bool)) :
    optMinOriginPathTie (shiftAcsTieEntry delta a) (shiftAcsTieEntry delta b) =
      shiftAcsTieEntry delta (optMinOriginPathTie a b) := by
  cases a with
  | none => cases b <;> rfl
  | some ra =>
      rcases ra with ⟨ca, oa, pa, ta⟩
      cases b with
      | none => rfl
      | some rb =>
          rcases rb with ⟨cb, ob, pb, tb⟩
          dsimp only [shiftAcsTieEntry, optMinOriginPathTie]
          by_cases h1 : ca < cb
          · have h1s : ca + delta < cb + delta := by omega
            simp [h1, h1s]
          · have h1ns : ¬(ca + delta < cb + delta) := by omega
            by_cases h2 : cb < ca
            · have h2s : cb + delta < ca + delta := by omega
              simp [h1, h1ns, h2, h2s]
            · have h2ns : ¬(cb + delta < ca + delta) := by omega
              simp [h1, h1ns, h2, h2ns]

private theorem shiftAcsTieEntry_step {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (delta : Int) (t : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Bool))
    (dst : Fin S) :
    trellisAcsStepTie nextSt branchCost t (fun s => shiftAcsTieEntry delta (dp s)) dst =
      shiftAcsTieEntry delta (trellisAcsStepTie nextSt branchCost t dp dst) := by
  unfold trellisAcsStepTie
  have hTry : ∀ (src : Fin S) (b : Bool),
      (if nextSt src b == dst then
         match shiftAcsTieEntry delta (dp src) with
         | none => none
         | some (cPrev, orig, pPrev, tiePrev) =>
             some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
       else none) =
      shiftAcsTieEntry delta
        (if nextSt src b == dst then
           match dp src with
           | none => none
           | some (cPrev, orig, pPrev, tiePrev) =>
               some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
         else none) := by
    intro src b
    by_cases hNxt : nextSt src b == dst
    · simp only [hNxt, ↓reduceIte]
      cases dp src with
      | none => rfl
      | some entry =>
          rcases entry with ⟨cPrev, orig, pPrev, tiePrev⟩
          dsimp only [shiftAcsTieEntry]
          congr 1
          have hAdd : cPrev + delta + branchCost t src b = cPrev + branchCost t src b + delta := by omega
          rw [hAdd]
    · simp [hNxt, shiftAcsTieEntry]
  have hFold : ∀ (xs : List (Fin S)) (acc : Option (Int × Fin S × List Bool × Bool)),
      xs.foldl
        (fun best src =>
          let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Bool) :=
            if nextSt src b == dst then
              match shiftAcsTieEntry delta (dp src) with
              | none => none
              | some (cPrev, orig, pPrev, tiePrev) =>
                  some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
            else none
          optMinOriginPathTie (optMinOriginPathTie best (tryBit false)) (tryBit true))
        (shiftAcsTieEntry delta acc) =
      shiftAcsTieEntry delta
        (xs.foldl
          (fun best src =>
            let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Bool) :=
              if nextSt src b == dst then
                match dp src with
                | none => none
                | some (cPrev, orig, pPrev, tiePrev) =>
                    some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
              else none
            optMinOriginPathTie (optMinOriginPathTie best (tryBit false)) (tryBit true))
          acc) := by
    intro xs
    induction xs with
    | nil => intro acc; rfl
    | cons src rest ih =>
        intro acc
        simp only [List.foldl_cons]
        rw [hTry src false, hTry src true,
            shiftAcsTieEntry_optMinOriginPathTie,
            shiftAcsTieEntry_optMinOriginPathTie]
        exact ih _
  exact hFold (List.finRange S) none

private theorem shiftAcsTieEntry_run {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (delta : Int) :
    ∀ (steps t : Nat) (dp : Fin S → Option (Int × Fin S × List Bool × Bool)),
      trellisAcsRunTie nextSt branchCost t steps (fun s => shiftAcsTieEntry delta (dp s)) =
        fun dst => shiftAcsTieEntry delta (trellisAcsRunTie nextSt branchCost t steps dp dst)
  | 0, _, _ => rfl
  | steps + 1, t, dp => by
      simp only [trellisAcsRunTie]
      have hStepFn :
          trellisAcsStepTie nextSt branchCost t (fun s => shiftAcsTieEntry delta (dp s)) =
            fun dst => shiftAcsTieEntry delta (trellisAcsStepTie nextSt branchCost t dp dst) := by
        funext dst
        exact shiftAcsTieEntry_step nextSt branchCost delta t dp dst
      rw [hStepFn]
      exact shiftAcsTieEntry_run nextSt branchCost delta steps (t + 1) _

private theorem wavaPassRunTie_add_const {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (pot : Fin S → Int) (delta : Int) (dst : Fin S) :
    wavaPassRunTie nextSt branchCost T (fun s => pot s + delta) dst =
      shiftAcsTieEntry delta (wavaPassRunTie nextSt branchCost T pot dst) := by
  unfold wavaPassRunTie
  have hInit :
      (fun s => some (pot s + delta, s, ([] : List Bool), false)) =
        (fun s => shiftAcsTieEntry delta (some (pot s, s, [], false))) := rfl
  rw [hInit]
  exact congrFun (shiftAcsTieEntry_run nextSt branchCost delta T 0 _) dst

private theorem wavaPassRunTie_valid {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (pot : Fin S → Int) :
    AcyclicDpValid nextSt branchCost (fun s => some (pot s)) 0 T
      (fun dst => dropAcsTie (wavaPassRunTie nextSt branchCost T pot dst)) := by
  unfold wavaPassRunTie
  rw [dropAcsTie_run nextSt branchCost T 0 (fun s => some (pot s, s, [], false))]
  exact trellisAcsRun_from_init nextSt branchCost (fun s => some (pot s)) 0 T

private theorem wavaUnwrappedPasses_spec {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) :
    ∀ (rem : Nat) (pot : Fin S → Int),
      let (pExec, sExec, tables, _) := wavaUnwrappedPasses nextSt branchCost T rem pot
      pExec = rem ∧
      sExec = rem * T ∧
      tables.length = rem ∧
      (∀ dpPass ∈ tables, ∀ (s : Fin S) (c : Int) (orig : Fin S) (bits : List Bool) (tie : Bool),
        dpPass s = some (c, orig, bits, tie) →
        wavaStateClosed dpPass s = true →
        orig = s ∧ bits.length = T ∧ trellisEndState nextSt s bits = s)
  | 0, _ => by
      simp [wavaUnwrappedPasses]
  | rem + 1, pot => by
      let dpPass := wavaPassRunTie nextSt branchCost T pot
      let nextPot := wavaExtractPot pot dpPass
      have hSub := wavaUnwrappedPasses_spec nextSt branchCost T rem nextPot
      rcases hMatch : wavaUnwrappedPasses nextSt branchCost T rem nextPot with
        ⟨pR, sR, tablesR, finalPot⟩
      rw [hMatch] at hSub
      dsimp only at hSub
      rcases hSub with ⟨hpR, hsR, hLenR, hClosedR⟩
      have hUnfold :
          wavaUnwrappedPasses nextSt branchCost T (rem + 1) pot =
            (1 + pR, T + sR, dpPass :: tablesR, finalPot) := by
        unfold wavaUnwrappedPasses
        dsimp only
        rw [hMatch]
      rw [hUnfold]
      dsimp only
      refine ⟨by omega, ?_, by simp [hLenR], ?_⟩
      · rw [hsR, Nat.add_comm rem 1, Nat.add_mul, Nat.one_mul]
      · intro tbl hMem s c orig bits tie hSome hCl
        rcases List.mem_cons.mp hMem with rfl | hInR
        · unfold wavaStateClosed at hCl
          rw [hSome] at hCl
          dsimp only at hCl
          have hOrigEq : orig = s := beq_iff_eq.mp hCl
          subst hOrigEq
          have hVal := wavaPassRunTie_valid nextSt branchCost T pot
          have hDrop : dropAcsTie (dpPass orig) = some (c, orig, bits) := by
            rw [hSome]; rfl
          rcases ((hVal orig).2 c orig bits hDrop).1 with ⟨_, _, hBLen, hBEnd, _⟩
          exact ⟨rfl, hBLen, hBEnd⟩
        · exact hClosedR tbl hInR s c orig bits tie hSome hCl

private theorem wavaUnwrappedPasses_fixed_point {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (basePot : Fin S → Int) (mu : Int)
    (hFix : ∀ s : Fin S, ∃ (orig : Fin S) (bits : List Bool) (tie : Bool),
      wavaPassRunTie nextSt branchCost T basePot s = some (basePot s + mu, orig, bits, tie)) :
    ∀ (rem k0 : Nat),
      let startPot : Fin S → Int := fun s => basePot s + Int.ofNat k0 * mu
      let (pExec, sExec, tables, finalPot) := wavaUnwrappedPasses nextSt branchCost T rem startPot
      pExec = rem ∧
      sExec = rem * T ∧
      (∀ s : Fin S, finalPot s = basePot s + Int.ofNat (k0 + rem) * mu) ∧
      (∀ dpPass ∈ tables, ∀ dst : Fin S,
        wavaStateClosed dpPass dst =
          wavaStateClosed (wavaPassRunTie nextSt branchCost T basePot) dst ∧
        ∃ k : Nat,
          dpPass dst =
            shiftAcsTieEntry (Int.ofNat k * mu)
              (wavaPassRunTie nextSt branchCost T basePot dst))
  | 0, k0 => by
      dsimp only [wavaUnwrappedPasses]
      refine ⟨rfl, by simp, fun _ => by simp, fun _ hMem => nomatch hMem⟩
  | rem + 1, k0 => by
      let startPot : Fin S → Int := fun s => basePot s + Int.ofNat k0 * mu
      let dpPass := wavaPassRunTie nextSt branchCost T startPot
      let nextPot := wavaExtractPot startPot dpPass
      have hDpEq : ∀ dst : Fin S,
          dpPass dst =
            shiftAcsTieEntry (Int.ofNat k0 * mu)
              (wavaPassRunTie nextSt branchCost T basePot dst) :=
        fun dst => wavaPassRunTie_add_const nextSt branchCost T basePot (Int.ofNat k0 * mu) dst
      have hNextPotEq : nextPot = fun s => basePot s + Int.ofNat (k0 + 1) * mu := by
        funext s
        dsimp only [nextPot, wavaExtractPot]
        rw [hDpEq s]
        rcases hFix s with ⟨origS, bitsS, tieS, hBaseS⟩
        rw [hBaseS]
        dsimp only [shiftAcsTieEntry]
        have hArith :
            basePot s + mu + Int.ofNat k0 * mu = basePot s + Int.ofNat (k0 + 1) * mu := by
          have hNat : Int.ofNat (k0 + 1) = Int.ofNat k0 + 1 := by simp
          rw [hNat, Int.add_mul, Int.one_mul]
          omega
        exact hArith
      have hSub := wavaUnwrappedPasses_fixed_point nextSt branchCost T basePot mu hFix rem (k0 + 1)
      dsimp only at hSub
      rw [← hNextPotEq] at hSub
      rcases hMatch : wavaUnwrappedPasses nextSt branchCost T rem nextPot with
        ⟨pR, sR, tablesR, finalPot⟩
      rw [hMatch] at hSub
      dsimp only at hSub
      rcases hSub with ⟨hpR, hsR, hFinPotR, hTablesR⟩
      have hUnfold :
          wavaUnwrappedPasses nextSt branchCost T (rem + 1) startPot =
            (1 + pR, T + sR, dpPass :: tablesR, finalPot) := by
        unfold wavaUnwrappedPasses
        dsimp only
        rw [hMatch]
      dsimp only
      rw [hUnfold]
      dsimp only
      refine ⟨by omega, ?_, ?_, ?_⟩
      · rw [hsR, Nat.add_comm rem 1, Nat.add_mul, Nat.one_mul]
      · intro s
        have hIdx : k0 + 1 + rem = k0 + (rem + 1) := by omega
        rw [hFinPotR s, hIdx]
      · intro tbl hMem dst
        rcases List.mem_cons.mp hMem with rfl | hInR
        · refine ⟨?_, ⟨k0, hDpEq dst⟩⟩
          unfold wavaStateClosed
          rw [hDpEq dst]
          cases wavaPassRunTie nextSt branchCost T basePot dst with
          | none => rfl
          | some entry =>
              rcases entry with ⟨_, _, _, _⟩
              rfl
        · exact hTablesR tbl hInR dst

/-- Theorem 51 (`wava_trace_closed`):
    1. **Closed Survivor Circular Re-Encoding (`src/viterbi/engine.cpp:2203-2209`):** Whenever
       `1 <= K - 1 <= bits.length` (e.g., `K = 9`, `8 <= T`), any survivor path `bits` traced from
       an initial shift-register state `s0` back to `convRunStates K s0 bits = s0` satisfies
       `s0 = tailBitingInitState K bits` and re-encodes circularly.
    2. **Unconditional 4-Pass Unwrapped WAVA Execution (`src/viterbi/engine.cpp:2121, 2134-2177`):**
       `wavaRun4Passes` executes all `kWavaMaxPasses = 4` passes (`4 * T` trellis sections)
       unconditionally without 1-pass early exit, and every closed-origin survivor extracted in
       any of the 4 passes is a genuine length-`T` circular trajectory from `s` back to `s`.
    3. **Uniform Step-Min Normalization Invariance (`src/viterbi/kernels_common.hpp:243-248`):**
       Subtracting any state-independent scalar `shift` from per-state potentials shifts terminal
       metrics by `-shift` while leaving every survivor origin, bit sequence, and tie bit invariant.
    4. **Periodic Optimal Fixed-Point Convergence & 4-Pass Preservation:** Whenever a state
       potential `pot` achieves a periodic Bellman fixed point with period gain `mu`, `mu` lower-bounds
       every circular path cost across all states, every closed fixed-point survivor attains global
       circular ML optimality `= mu`, and all remaining unwrapped passes preserve the exact closed
       survivor table and fixed-point convergence across all 4 passes. -/
theorem wava_trace_closed :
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
            | some (c, orig, bits, tie) => some (c + shift, orig, bits, tie)) := by
  refine ⟨?_, ?_, ?_, ?_, ?_⟩
  · intro K bits s0 hmPos hmLe hClosed
    let m := K - 1
    have hBitsPos : 0 < bits.length := Nat.lt_of_lt_of_le hmPos hmLe
    have hBitsNe : bits ≠ [] := by
      intro hNil; rw [hNil] at hBitsPos; simp at hBitsPos
    let k := bits.length - m
    let pref := bits.take k
    let suff := bits.drop k
    have hSplit : bits = pref ++ suff := (List.take_append_drop k bits).symm
    have hSuffLen : suff.length = m := by
      dsimp only [suff]; rw [List.length_drop]; omega
    have hSuffNe : suff ≠ [] := by
      intro hNil; rw [hNil] at hSuffLen; simp at hSuffLen; omega
    have hRunEq : convRunStates K s0 bits = tailBitingInitState K bits := by
      unfold tailBitingInitState
      change convRunStates K s0 bits = convRunStates K 0 suff
      rw [convRunStates_eq_mod K bits s0 hBitsNe,
          convRunStates_eq_mod K suff 0 hSuffNe]
      conv => lhs; rw [hSplit]
      rw [bitsShiftVal_append, bitsShiftVal_decompose suff (bitsShiftVal s0 pref), hSuffLen]
      dsimp only [m]
      rw [Nat.mul_comm (bitsShiftVal s0 pref) (2 ^ (K - 1)), Nat.mul_add_mod]
    have hs0Eq : s0 = tailBitingInitState K bits := hClosed.symm.trans hRunEq
    refine ⟨hs0Eq, ?_⟩
    rw [← hs0Eq]
    exact hClosed
  · intro S nextSt branchCost T initPot
    unfold wavaRun4Passes
    have hSpec := wavaUnwrappedPasses_spec nextSt branchCost T kWavaMaxPasses initPot
    rcases hW : wavaUnwrappedPasses nextSt branchCost T kWavaMaxPasses initPot with
      ⟨pExec, sExec, passTables, finalPot⟩
    rw [hW] at hSpec
    dsimp only at hSpec ⊢
    rcases hSpec with ⟨hp, hs, hLen, hClosed⟩
    have hk4 : kWavaMaxPasses = 4 := rfl
    rw [hk4] at hp hs hLen
    exact ⟨hk4, hp, hs, hLen, hClosed⟩
  · intro S nextSt branchCost T pot shift dst
    have hSub : (fun s => pot s - shift) = (fun s => pot s + (-shift)) := by
      funext s; omega
    rw [hSub, wavaPassRunTie_add_const nextSt branchCost T pot (-shift) dst]
    cases wavaPassRunTie nextSt branchCost T pot dst with
    | none => rfl
    | some entry =>
        rcases entry with ⟨c, orig, bits, tie⟩
        dsimp only [shiftAcsTieEntry]
        have hSubC : c + (-shift) = c - shift := by omega
        rw [hSubC]
  · intro S nextSt branchCost T pot mu hFix
    have hVal := wavaPassRunTie_valid nextSt branchCost T pot
    refine ⟨?_, ?_, ?_⟩
    · intro s0 bits hBLen hBEnd
      rcases hFix s0 with ⟨orig0, bits0, tie0, hSome0⟩
      have hDrop0 : dropAcsTie (wavaPassRunTie nextSt branchCost T pot s0) =
          some (pot s0 + mu, orig0, bits0) := by rw [hSome0]; rfl
      have hLe := ((hVal s0).2 (pot s0 + mu) orig0 bits0 hDrop0).2 s0 (pot s0) bits rfl hBLen hBEnd
      omega
    · intro sStar pStar tieStar hSomeStar
      have hDropStar : dropAcsTie (wavaPassRunTie nextSt branchCost T pot sStar) =
          some (pot sStar + mu, sStar, pStar) := by rw [hSomeStar]; rfl
      rcases ((hVal sStar).2 (pot sStar + mu) sStar pStar hDropStar).1 with
        ⟨v0, hv0, hPLen, hPEnd, hPCost⟩
      injection hv0 with hv0Eq
      subst hv0Eq
      exact ⟨hPLen, hPEnd, by omega⟩
    · intro rem
      have hFp := wavaUnwrappedPasses_fixed_point nextSt branchCost T pot mu hFix rem 0
      dsimp only at hFp
      have hPot0 : (fun s => pot s + Int.ofNat 0 * mu) = pot := by
        funext s; simp
      rw [hPot0] at hFp
      rcases hW : wavaUnwrappedPasses nextSt branchCost T rem pot with
        ⟨pExec, sExec, tables, finalPot⟩
      rw [hW] at hFp
      dsimp only at hFp ⊢
      rcases hFp with ⟨hp, hs, hFin, hTbls⟩
      refine ⟨hp, hs, fun s => by simpa using hFin s, ?_⟩
      intro dpPass hMem dst
      rcases hTbls dpPass hMem dst with ⟨hClEq, k, hkEq⟩
      refine ⟨hClEq, k, ?_⟩
      rw [hkEq]
      cases wavaPassRunTie nextSt branchCost T pot dst with
      | none => rfl
      | some entry =>
          rcases entry with ⟨_, _, _, _⟩
          rfl
  · intro S nextSt branchCost T initPot
    let dp1 := wavaPassRunTie nextSt branchCost T initPot
    let pot1 := wavaExtractPot initPot dp1
    let dp2 := wavaPassRunTie nextSt branchCost T pot1
    let pot2 := wavaExtractPot pot1 dp2
    let dp3 := wavaPassRunTie nextSt branchCost T pot2
    let pot3 := wavaExtractPot pot2 dp3
    let dp4 := wavaPassRunTie nextSt branchCost T pot3
    have hRun4 : (wavaRun4Passes nextSt branchCost T initPot).2.2.1 = [dp1, dp2, dp3, dp4] := rfl
    unfold wavaRun2PassShortcut
    dsimp only
    cases hRange : List.finRange S with
    | nil =>
        have hEmpty : ∀ dst : Fin S, False := fun dst => by
          have hm : dst ∈ List.finRange S := List.mem_finRange dst
          rw [hRange] at hm
          nomatch hm
        refine ⟨Or.inl ⟨rfl, rfl⟩, dp4, by rw [hRun4]; rfl, 0, ?_⟩
        intro dst
        exact False.elim (hEmpty dst)
    | cons s0 rest =>
        dsimp only
        let mu := pot2 s0 - pot1 s0
        by_cases hConv :
            (((List.finRange S).all (fun s => (dp2 s).isSome) &&
              rest.all (fun s => decide (pot2 s == pot1 s + mu))) = true)
        · have hGoalTrue :
              (((s0 :: rest).all (fun s => (dp2 s).isSome) &&
                rest.all (fun s => decide (pot2 s == pot1 s + mu))) = true) := by
            rw [← hRange]; exact hConv
          dsimp only [dp1, pot1, dp2, pot2, mu] at hGoalTrue
          simp only [hGoalTrue, ↓reduceIte]
          rw [Bool.and_eq_true] at hConv
          rcases hConv with ⟨hAllSome, hRestShift⟩
          rw [List.all_eq_true] at hAllSome hRestShift
          have hPot2Eq : pot2 = fun s => pot1 s + mu := by
            funext s
            have hsMem : s ∈ s0 :: rest := hRange ▸ List.mem_finRange s
            rcases List.mem_cons.mp hsMem with rfl | hsRest
            · dsimp only [mu]; omega
            · exact beq_iff_eq.mp (of_decide_eq_true (hRestShift s hsRest))
          have hDp2Fix : ∀ s : Fin S, ∃ (orig : Fin S) (bits : List Bool) (tie : Bool),
              dp2 s = some (pot1 s + mu, orig, bits, tie) := by
            intro s
            have hIsSome := hAllSome s (List.mem_finRange s)
            cases hD2 : dp2 s with
            | none => rw [hD2] at hIsSome; nomatch hIsSome
            | some entry =>
                rcases entry with ⟨c2, o2, b2, t2⟩
                have hP2 : pot2 s = c2 := by
                  dsimp only [pot2, wavaExtractPot]
                  rw [hD2]
                have hP2Val : pot2 s = pot1 s + mu := congrFun hPot2Eq s
                have hc2 : c2 = pot1 s + mu := by omega
                subst hc2
                exact ⟨o2, b2, t2, rfl⟩
          have hDp3Eq : ∀ dst : Fin S, dp3 dst = shiftAcsTieEntry mu (dp2 dst) := by
            intro dst
            dsimp only [dp3, dp2]
            rw [hPot2Eq]
            exact wavaPassRunTie_add_const nextSt branchCost T pot1 mu dst
          have hPot3Eq : pot3 = fun s => pot1 s + (mu + mu) := by
            funext s
            dsimp only [pot3, wavaExtractPot]
            rw [hDp3Eq s]
            rcases hDp2Fix s with ⟨_, _, _, hS2⟩
            rw [hS2]
            dsimp only [shiftAcsTieEntry]
            omega
          have hDp4Eq : ∀ dst : Fin S, dp4 dst = shiftAcsTieEntry (mu + mu) (dp2 dst) := by
            intro dst
            dsimp only [dp4, dp2]
            rw [hPot3Eq]
            exact wavaPassRunTie_add_const nextSt branchCost T pot1 (mu + mu) dst
          refine ⟨Or.inl ⟨trivial, trivial⟩, dp4, by rw [hRun4]; rfl, mu + mu, ?_⟩
          intro dst
          change wavaStateClosed dp4 dst = wavaStateClosed dp2 dst ∧
                 dp4 dst =
                   match dp2 dst with
                   | none => none
                   | some (c, orig, bits, tie) => some (c + (mu + mu), orig, bits, tie)
          refine ⟨?_, by rw [hDp4Eq dst]; cases dp2 dst with | none => rfl | some e => rcases e with ⟨_, _, _, _⟩; rfl⟩
          unfold wavaStateClosed
          rw [hDp4Eq dst]
          cases dp2 dst with
          | none => rfl
          | some entry =>
              rcases entry with ⟨_, _, _, _⟩
              rfl
        · have hConvF :
              (((s0 :: rest).all (fun s => (dp2 s).isSome) &&
                rest.all (fun s => decide (pot2 s == pot1 s + mu))) = false) := by
            rw [← hRange]; exact Bool.eq_false_iff.mpr hConv
          dsimp only [dp1, pot1, dp2, pot2, mu] at hConvF
          simp only [hConvF, Bool.false_eq_true, ↓reduceIte]
          refine ⟨Or.inr ⟨trivial, trivial⟩, dp4, by rw [hRun4]; rfl, 0, ?_⟩
          intro dst
          change wavaStateClosed dp4 dst = wavaStateClosed dp4 dst ∧
                 dp4 dst =
                   match dp4 dst with
                   | none => none
                   | some (c, orig, bits, tie) => some (c + 0, orig, bits, tie)
          refine ⟨rfl, ?_⟩
          cases dp4 dst with
          | none => rfl
          | some entry =>
              rcases entry with ⟨_, _, _, _⟩
              dsimp only
              rw [Int.add_zero]

/-! ### 4. Tie-Aware ACS, Native Traceback Tie-Bit Correspondence & Circular ML Certification (Theorem 52) -/

private theorem list_snoc_inj_local {α : Type} :
    ∀ {xs ys : List α} {a b : α}, xs ++ [a] = ys ++ [b] → xs = ys ∧ a = b
  | [], [], a, b, h => by
      simp only [List.nil_append, List.cons.injEq] at h
      exact ⟨rfl, h.1⟩
  | [], _ :: _, _, _, h => by
      have hL := congrArg List.length h
      simp at hL
  | _ :: _, [], _, _, h => by
      have hL := congrArg List.length h
      simp at hL
  | x :: xr, y :: yr, a, b, h => by
      simp only [List.cons_append, List.cons.injEq] at h
      rcases list_snoc_inj_local h.2 with ⟨hRest, hLast⟩
      exact ⟨by rw [h.1, hRest], hLast⟩

private theorem nodup_snoc_inv_local {α : Type} :
    ∀ {xs : List α} {a : α}, (xs ++ [a]).Nodup → xs.Nodup ∧ ¬(a ∈ xs)
  | [], _, _ => ⟨List.Pairwise.nil, fun h => nomatch h⟩
  | x :: xr, a, hNd => by
      simp only [List.cons_append, List.nodup_cons, List.mem_append, List.mem_singleton] at hNd
      rcases hNd with ⟨hxNot, hSub⟩
      rcases nodup_snoc_inv_local hSub with ⟨hXrNd, haNotXr⟩
      refine ⟨List.nodup_cons.mpr ⟨fun hxIn => hxNot (Or.inl hxIn), hXrNd⟩, ?_⟩
      intro haIn
      rcases List.mem_cons.mp haIn with rfl | haXr
      · exact hxNot (Or.inr rfl)
      · exact haNotXr haXr

private def SingleSourceTieInv {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (sStart : Fin S) (t0 steps : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Bool)) : Prop :=
  AcyclicDpValid nextSt branchCost
    (fun s => if s == sStart then some 0 else none) t0 steps
    (fun s => dropAcsTie (dp s)) ∧
  ∀ (dst : Fin S) (cBest : Int) (orig : Fin S) (pBest : List Bool) (tie : Bool),
    dp dst = some (cBest, orig, pBest, tie) →
    (tie = false →
      ∀ bits : List Bool,
        bits.length = steps →
        trellisEndState nextSt sStart bits = dst →
        bits ≠ pBest →
        cBest < trellisPathCost nextSt branchCost t0 sStart bits) ∧
    (tie = true →
      ∃ pTwin : List Bool,
        pTwin.length = steps ∧
        trellisEndState nextSt sStart pTwin = dst ∧
        pTwin ≠ pBest ∧
        trellisPathCost nextSt branchCost t0 sStart pTwin = cBest)

private theorem trellisAcsStepTie_preserves_singleSource {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (sStart : Fin S) (t0 steps : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Bool))
    (hInv : SingleSourceTieInv nextSt branchCost sStart t0 steps dp) :
    SingleSourceTieInv nextSt branchCost sStart t0 (steps + 1)
      (trellisAcsStepTie nextSt branchCost (t0 + steps) dp) := by
  rcases hInv with ⟨hDpValid, hTiePrev⟩
  have hNextValid :
      AcyclicDpValid nextSt branchCost
        (fun s => if s == sStart then some 0 else none) t0 (steps + 1)
        (fun s => dropAcsTie (trellisAcsStepTie nextSt branchCost (t0 + steps) dp s)) := by
    have hEqFn :
        (fun s => dropAcsTie (trellisAcsStepTie nextSt branchCost (t0 + steps) dp s)) =
          trellisAcsStep nextSt branchCost (t0 + steps) (fun s => dropAcsTie (dp s)) := by
      funext dst
      exact dropAcsTie_step nextSt branchCost (t0 + steps) dp dst
    rw [hEqFn]
    exact trellisAcsStep_preserves nextSt branchCost
      (fun s => if s == sStart then some 0 else none) t0 steps (fun s => dropAcsTie (dp s)) hDpValid
  refine ⟨hNextValid, ?_⟩
  intro dst cBest orig pBest tie hRes
  let tCur := t0 + steps
  let tryEdge (src : Fin S) (b : Bool) : Option (Int × Fin S × List Bool × Bool) :=
    if nextSt src b == dst then
      match dp src with
      | none => none
      | some (cPrev, oPrev, pPrev, tiePrev) =>
          some (cPrev + branchCost tCur src b, oPrev, pPrev ++ [b], tiePrev)
    else none
  have hEdgeMeta : ∀ (src : Fin S) (b : Bool) (c : Int) (o : Fin S) (p : List Bool) (tf : Bool),
      tryEdge src b = some (c, o, p, tf) →
      ∃ (cPrev : Int) (pPrev : List Bool),
        nextSt src b = dst ∧
        dp src = some (cPrev, sStart, pPrev, tf) ∧
        o = sStart ∧
        p = pPrev ++ [b] ∧
        c = cPrev + branchCost tCur src b ∧
        pPrev.length = steps ∧
        trellisEndState nextSt sStart pPrev = src ∧
        cPrev = trellisPathCost nextSt branchCost t0 sStart pPrev ∧
        p.length = steps + 1 ∧
        trellisEndState nextSt sStart p = dst ∧
        c = trellisPathCost nextSt branchCost t0 sStart p := by
    intro src b c o p tf hTe
    dsimp only [tryEdge] at hTe
    by_cases hNxt : nextSt src b == dst
    · simp only [hNxt, ↓reduceIte] at hTe
      have hNxtEq : nextSt src b = dst := beq_iff_eq.mp hNxt
      cases hSrc : dp src with
      | none => rw [hSrc] at hTe; nomatch hTe
      | some entry =>
          rcases entry with ⟨cPrev, oPrev, pPrev, tPrev⟩
          rw [hSrc] at hTe
          injection hTe with hTuple
          rcases Prod.mk.inj hTuple with ⟨hC, hR1⟩
          rcases Prod.mk.inj hR1 with ⟨hO, hR2⟩
          rcases Prod.mk.inj hR2 with ⟨hP, hTf⟩
          subst hC; subst hO; subst hP; subst hTf
          have hDropSrc : dropAcsTie (dp src) = some (cPrev, oPrev, pPrev) := by
            rw [hSrc]; rfl
          rcases ((hDpValid src).2 cPrev oPrev pPrev hDropSrc).1 with
            ⟨v0, hInit0, hLenPrev, hEndPrev, hCostPrev⟩
          have hoEq : oPrev = sStart ∧ v0 = 0 := by
            by_cases hs : oPrev == sStart
            · simp only [hs, ↓reduceIte, Option.some.injEq] at hInit0
              exact ⟨beq_iff_eq.mp hs, hInit0.symm⟩
            · simp [hs] at hInit0
          rcases hoEq with ⟨hoPrevEq, hv0Eq⟩
          rw [hoPrevEq] at hSrc hEndPrev hCostPrev
          rw [hv0Eq] at hCostPrev
          simp only [Int.zero_add] at hCostPrev
          have hLenP : (pPrev ++ [b]).length = steps + 1 := by simp [hLenPrev]
          have hEndP : trellisEndState nextSt sStart (pPrev ++ [b]) = dst := by
            rw [trellisEndState_append, hEndPrev]
            simp [trellisEndState, hNxtEq]
          have hCostP : cPrev + branchCost tCur src b =
              trellisPathCost nextSt branchCost t0 sStart (pPrev ++ [b]) := by
            rw [trellisPathCost_append, hLenPrev, hEndPrev]
            simp only [trellisPathCost]
            dsimp only [tCur]
            omega
          exact ⟨cPrev, pPrev, hNxtEq, by rw [hoPrevEq], hoPrevEq, rfl, rfl,
                 hLenPrev, hEndPrev, hCostPrev, hLenP, hEndP, hCostP⟩
    · simp [hNxt] at hTe
  have hDistinctEdges : ∀ (e1 e2 : Fin S × Bool)
      (c1 : Int) (o1 : Fin S) (p1 : List Bool) (t1 : Bool)
      (c2 : Int) (o2 : Fin S) (p2 : List Bool) (t2 : Bool),
      e1 ≠ e2 →
      tryEdge e1.1 e1.2 = some (c1, o1, p1, t1) →
      tryEdge e2.1 e2.2 = some (c2, o2, p2, t2) →
      p1 ≠ p2 := by
    intro e1 e2 c1 o1 p1 t1 c2 o2 p2 t2 hNe hTe1 hTe2 hPEq
    rcases hEdgeMeta e1.1 e1.2 c1 o1 p1 t1 hTe1 with
      ⟨_, pPrev1, _, _, _, rfl, _, _, hEnd1, _, _, _, _⟩
    rcases hEdgeMeta e2.1 e2.2 c2 o2 p2 t2 hTe2 with
      ⟨_, pPrev2, _, _, _, rfl, _, _, hEnd2, _, _, _, _⟩
    rcases list_snoc_inj_local hPEq with ⟨hPrefEq, hBitEq⟩
    have hSrcEq : e1.1 = e2.1 := by
      rw [← hEnd1, ← hEnd2, hPrefEq]
    apply hNe
    cases e1; cases e2
    dsimp only at hSrcEq hBitEq
    subst hSrcEq; subst hBitEq; rfl
  have hEdgeTwin : ∀ (e : Fin S × Bool) (c : Int) (o : Fin S) (p : List Bool),
      tryEdge e.1 e.2 = some (c, o, p, true) →
      ∃ pTwin : List Bool,
        pTwin.length = steps + 1 ∧
        trellisEndState nextSt sStart pTwin = dst ∧
        pTwin ≠ p ∧
        trellisPathCost nextSt branchCost t0 sStart pTwin = c := by
    intro e c o p hTe
    rcases hEdgeMeta e.1 e.2 c o p true hTe with
      ⟨cPrev, pPrev, hNxtEq, hSrc, _, rfl, rfl, hLenPrev, _, _, _, _, _⟩
    rcases (hTiePrev e.1 cPrev sStart pPrev true hSrc).2 rfl with
      ⟨twPrev, hTwLen, hTwEnd, hTwNe, hTwCost⟩
    refine ⟨twPrev ++ [e.2], by simp [hTwLen], ?_, ?_, ?_⟩
    · rw [trellisEndState_append, hTwEnd]
      simp [trellisEndState, hNxtEq]
    · intro hEq
      exact hTwNe (list_snoc_inj_local hEq).1
    · rw [trellisPathCost_append, hTwLen, hTwEnd, hTwCost]
      simp only [trellisPathCost]
      dsimp only [tCur]
      omega
  let EdgeFoldInv (seen : List (Fin S × Bool))
      (acc : Option (Int × Fin S × List Bool × Bool)) : Prop :=
    (acc = none → ∀ e ∈ seen, tryEdge e.1 e.2 = none) ∧
    (∀ (c : Int) (o : Fin S) (p : List Bool) (tf : Bool),
      acc = some (c, o, p, tf) →
      o = sStart ∧
      p.length = steps + 1 ∧
      trellisEndState nextSt sStart p = dst ∧
      c = trellisPathCost nextSt branchCost t0 sStart p ∧
      (∀ e ∈ seen, ∀ (rc : Int) (ro : Fin S) (rp : List Bool) (rt : Bool),
        tryEdge e.1 e.2 = some (rc, ro, rp, rt) → c ≤ rc) ∧
      (∃ eWin ∈ seen, ∃ tOrig : Bool,
        tryEdge eWin.1 eWin.2 = some (c, sStart, p, tOrig) ∧
        (tf = false →
          tOrig = false ∧
          ∀ e ∈ seen, e ≠ eWin → ∀ (rc : Int) (ro : Fin S) (rp : List Bool) (rt : Bool),
            tryEdge e.1 e.2 = some (rc, ro, rp, rt) → c < rc)) ∧
      (tf = true →
        ∃ pTwin : List Bool,
          pTwin.length = steps + 1 ∧
          trellisEndState nextSt sStart pTwin = dst ∧
          pTwin ≠ p ∧
          trellisPathCost nextSt branchCost t0 sStart pTwin = c))
  have hStepOneEdge : ∀ (seen : List (Fin S × Bool))
      (acc : Option (Int × Fin S × List Bool × Bool)) (eNew : Fin S × Bool),
      ¬(eNew ∈ seen) →
      EdgeFoldInv seen acc →
      EdgeFoldInv (seen ++ [eNew]) (optMinOriginPathTie acc (tryEdge eNew.1 eNew.2)) := by
    intro seen acc eNew hNotSeen hAccInv
    rcases hAccInv with ⟨hAccNone, hAccSome⟩
    cases hAcc : acc with
    | none =>
        cases hNew : tryEdge eNew.1 eNew.2 with
        | none =>
            constructor
            · intro _ e he
              rcases List.mem_append.mp he with heOld | heSing
              · exact hAccNone hAcc e heOld
              · simp only [List.mem_singleton] at heSing
                subst heSing; exact hNew
            · intro _ _ _ _ h
              nomatch h
        | some rNew =>
            rcases rNew with ⟨cb, ob, pb, tb⟩
            rcases hEdgeMeta eNew.1 eNew.2 cb ob pb tb hNew with
              ⟨_, _, _, _, hobEq, _, _, _, _, _, hLenB, hEndB, hCostB⟩
            rw [hobEq] at hNew
            constructor
            · intro h; nomatch h
            · intro c o p tf hEq
              dsimp only [optMinOriginPathTie] at hEq
              injection hEq with hTuple
              rcases Prod.mk.inj hTuple with ⟨hcEq, hR1⟩
              rcases Prod.mk.inj hR1 with ⟨hoEq2, hR2⟩
              rcases Prod.mk.inj hR2 with ⟨hpEq, htfEq⟩
              rw [← hcEq, ← hoEq2, ← hpEq, ← htfEq]
              refine ⟨hobEq, hLenB, hEndB, hCostB, ?_, ?_, ?_⟩
              · intro e he rc ro rp rt hTe
                rcases List.mem_append.mp he with heOld | heSing
                · rw [hAccNone hAcc e heOld] at hTe; nomatch hTe
                · simp only [List.mem_singleton] at heSing
                  rw [heSing, hNew] at hTe
                  injection hTe with hT
                  rcases Prod.mk.inj hT with ⟨hrcEq, _⟩
                  omega
              · refine ⟨eNew, List.mem_append_right seen (List.mem_singleton.mpr rfl), tb, hNew, ?_⟩
                intro hTbFalse
                refine ⟨hTbFalse, ?_⟩
                intro e he hNe rc ro rp rt hTe
                rcases List.mem_append.mp he with heOld | heSing
                · rw [hAccNone hAcc e heOld] at hTe; nomatch hTe
                · simp only [List.mem_singleton] at heSing
                  exact False.elim (hNe heSing)
              · intro hTbTrue
                rw [hTbTrue] at hNew
                exact hEdgeTwin eNew cb sStart pb hNew
    | some rOld =>
        rcases rOld with ⟨ca, oa, pa, ta⟩
        rcases hAccSome ca oa pa ta hAcc with
          ⟨hoaEq, hLenA, hEndA, hCostA, hMinA, ⟨eWinA, hWinAMem, tOrigA, hTeWinA, hStrictA⟩, hTwinA⟩
        cases hNew : tryEdge eNew.1 eNew.2 with
        | none =>
            constructor
            · intro h; nomatch h
            · intro c o p tf hEq
              dsimp only [optMinOriginPathTie] at hEq
              injection hEq with hTuple
              rcases Prod.mk.inj hTuple with ⟨hcEq, hR1⟩
              rcases Prod.mk.inj hR1 with ⟨hoEq2, hR2⟩
              rcases Prod.mk.inj hR2 with ⟨hpEq, htfEq⟩
              rw [← hcEq, ← hoEq2, ← hpEq, ← htfEq]
              refine ⟨hoaEq, hLenA, hEndA, hCostA, ?_, ?_, hTwinA⟩
              · intro e he rc ro rp rt hTe
                rcases List.mem_append.mp he with heOld | heSing
                · exact hMinA e heOld rc ro rp rt hTe
                · simp only [List.mem_singleton] at heSing
                  rw [heSing, hNew] at hTe; nomatch hTe
              · refine ⟨eWinA, List.mem_append_left [eNew] hWinAMem, tOrigA, hTeWinA, ?_⟩
                intro hTaFalse
                rcases hStrictA hTaFalse with ⟨hOrigF, hStrOld⟩
                refine ⟨hOrigF, ?_⟩
                intro e he hNe rc ro rp rt hTe
                rcases List.mem_append.mp he with heOld | heSing
                · exact hStrOld e heOld hNe rc ro rp rt hTe
                · simp only [List.mem_singleton] at heSing
                  rw [heSing, hNew] at hTe; nomatch hTe
        | some rNew =>
            rcases rNew with ⟨cb, ob, pb, tb⟩
            rcases hEdgeMeta eNew.1 eNew.2 cb ob pb tb hNew with
              ⟨_, _, _, _, hobEq, _, _, _, _, _, hLenB, hEndB, hCostB⟩
            rw [hobEq] at hNew
            by_cases hLt1 : ca < cb
            · constructor
              · intro h
                dsimp only [optMinOriginPathTie] at h
                simp [hLt1] at h
              · intro c o p tf hEq
                dsimp only [optMinOriginPathTie] at hEq
                simp only [hLt1, ↓reduceIte, Option.some.injEq] at hEq
                rcases Prod.mk.inj hEq with ⟨hcEq, hR1⟩
                rcases Prod.mk.inj hR1 with ⟨hoEq2, hR2⟩
                rcases Prod.mk.inj hR2 with ⟨hpEq, htfEq⟩
                rw [← hcEq, ← hoEq2, ← hpEq, ← htfEq]
                refine ⟨hoaEq, hLenA, hEndA, hCostA, ?_, ?_, hTwinA⟩
                · intro e he rc ro rp rt hTe
                  rcases List.mem_append.mp he with heOld | heSing
                  · exact hMinA e heOld rc ro rp rt hTe
                  · simp only [List.mem_singleton] at heSing
                    rw [heSing, hNew] at hTe
                    injection hTe with hT
                    rcases Prod.mk.inj hT with ⟨hrcEq, _⟩
                    omega
                · refine ⟨eWinA, List.mem_append_left [eNew] hWinAMem, tOrigA, hTeWinA, ?_⟩
                  intro hTaFalse
                  rcases hStrictA hTaFalse with ⟨hOrigF, hStrOld⟩
                  refine ⟨hOrigF, ?_⟩
                  intro e he hNe rc ro rp rt hTe
                  rcases List.mem_append.mp he with heOld | heSing
                  · exact hStrOld e heOld hNe rc ro rp rt hTe
                  · simp only [List.mem_singleton] at heSing
                    rw [heSing, hNew] at hTe
                    injection hTe with hT
                    rcases Prod.mk.inj hT with ⟨hrcEq, _⟩
                    omega
            · by_cases hLt2 : cb < ca
              · constructor
                · intro h
                  dsimp only [optMinOriginPathTie] at h
                  simp [hLt1, hLt2] at h
                · intro c o p tf hEq
                  dsimp only [optMinOriginPathTie] at hEq
                  simp only [hLt1, hLt2, ↓reduceIte, Option.some.injEq] at hEq
                  rcases Prod.mk.inj hEq with ⟨hcEq, hR1⟩
                  rcases Prod.mk.inj hR1 with ⟨hoEq2, hR2⟩
                  rcases Prod.mk.inj hR2 with ⟨hpEq, htfEq⟩
                  rw [← hcEq, ← hoEq2, ← hpEq, ← htfEq]
                  refine ⟨hobEq, hLenB, hEndB, hCostB, ?_, ?_, ?_⟩
                  · intro e he rc ro rp rt hTe
                    rcases List.mem_append.mp he with heOld | heSing
                    · have hCaLe := hMinA e heOld rc ro rp rt hTe
                      omega
                    · simp only [List.mem_singleton] at heSing
                      rw [heSing, hNew] at hTe
                      injection hTe with hT
                      rcases Prod.mk.inj hT with ⟨hrcEq, _⟩
                      omega
                  · refine ⟨eNew, List.mem_append_right seen (List.mem_singleton.mpr rfl), tb, hNew, ?_⟩
                    intro hTbFalse
                    refine ⟨hTbFalse, ?_⟩
                    intro e he hNe rc ro rp rt hTe
                    rcases List.mem_append.mp he with heOld | heSing
                    · have hCaLe := hMinA e heOld rc ro rp rt hTe
                      omega
                    · simp only [List.mem_singleton] at heSing
                      exact False.elim (hNe heSing)
                  · intro hTbTrue
                    rw [hTbTrue] at hNew
                    exact hEdgeTwin eNew cb sStart pb hNew
              · constructor
                · intro h
                  dsimp only [optMinOriginPathTie] at h
                  simp [hLt1, hLt2] at h
                · intro c o p tf hEq
                  dsimp only [optMinOriginPathTie] at hEq
                  simp only [hLt1, hLt2, ↓reduceIte, Option.some.injEq] at hEq
                  rcases Prod.mk.inj hEq with ⟨hcEq, hR1⟩
                  rcases Prod.mk.inj hR1 with ⟨hoEq2, hR2⟩
                  rcases Prod.mk.inj hR2 with ⟨hpEq, htfEq⟩
                  rw [← hcEq, ← hoEq2, ← hpEq, ← htfEq]
                  refine ⟨hoaEq, hLenA, hEndA, hCostA, ?_, ?_, ?_⟩
                  · intro e he rc ro rp rt hTe
                    rcases List.mem_append.mp he with heOld | heSing
                    · exact hMinA e heOld rc ro rp rt hTe
                    · simp only [List.mem_singleton] at heSing
                      rw [heSing, hNew] at hTe
                      injection hTe with hT
                      rcases Prod.mk.inj hT with ⟨hrcEq, _⟩
                      omega
                  · refine ⟨eWinA, List.mem_append_left [eNew] hWinAMem, tOrigA, hTeWinA, ?_⟩
                    intro hFalse; cases hFalse
                  · intro _
                    have hWinNeNew : eNew ≠ eWinA := fun hEqE => hNotSeen (hEqE ▸ hWinAMem)
                    have hPbNePa : pb ≠ pa :=
                      hDistinctEdges eNew eWinA cb sStart pb tb ca sStart pa tOrigA
                        hWinNeNew hNew hTeWinA
                    exact ⟨pb, hLenB, hEndB, hPbNePa, by omega⟩
  have hFoldStates : ∀ (xs : List (Fin S)),
      xs.Nodup →
      EdgeFoldInv
        (xs.flatMap (fun s => [(s, false), (s, true)]))
        (xs.foldl
          (fun best src => optMinOriginPathTie (optMinOriginPathTie best (tryEdge src false)) (tryEdge src true))
          none) := by
    refine list_reverse_ind
      (fun xs =>
        xs.Nodup →
        EdgeFoldInv
          (xs.flatMap (fun s => [(s, false), (s, true)]))
          (xs.foldl
            (fun best src => optMinOriginPathTie (optMinOriginPathTie best (tryEdge src false)) (tryEdge src true))
            none))
      ?_ ?_
    · intro _
      exact ⟨(fun _ _ h => nomatch h), (fun _ _ _ _ h => nomatch h)⟩
    · intro xs src ih hNd
      rcases nodup_snoc_inv_local hNd with ⟨hXsNd, hSrcNotIn⟩
      have hPrev := ih hXsNd
      rw [List.flatMap_append, List.foldl_append]
      simp only [List.flatMap_cons, List.flatMap_nil, List.append_nil,
                 List.foldl_cons, List.foldl_nil]
      let seen0 := xs.flatMap (fun s => [(s, false), (s, true)])
      have hNotFalse : ¬((src, false) ∈ seen0) := by
        intro hm
        rw [List.mem_flatMap] at hm
        rcases hm with ⟨s, hsIn, hsPair⟩
        simp only [List.mem_cons, List.mem_nil_iff, or_false, Prod.mk.injEq] at hsPair
        rcases hsPair with ⟨rfl, _⟩ | ⟨rfl, _⟩ <;> exact hSrcNotIn hsIn
      have hMid := hStepOneEdge seen0 _ (src, false) hNotFalse hPrev
      have hNotTrue : ¬((src, true) ∈ seen0 ++ [(src, false)]) := by
        intro hm
        rcases List.mem_append.mp hm with hm0 | hm1
        · rw [List.mem_flatMap] at hm0
          rcases hm0 with ⟨s, hsIn, hsPair⟩
          simp only [List.mem_cons, List.mem_nil_iff, or_false, Prod.mk.injEq] at hsPair
          rcases hsPair with ⟨rfl, _⟩ | ⟨rfl, _⟩ <;> exact hSrcNotIn hsIn
        · simp at hm1
      have hCur := hStepOneEdge (seen0 ++ [(src, false)]) _ (src, true) hNotTrue hMid
      have hAssoc : (seen0 ++ [(src, false)]) ++ [(src, true)] =
          seen0 ++ [(src, false), (src, true)] := by simp
      rw [← hAssoc]
      exact hCur
  have hAll := hFoldStates (List.finRange S) (List.nodup_finRange S)
  have hResFold :
      (List.finRange S).foldl
        (fun best src => optMinOriginPathTie (optMinOriginPathTie best (tryEdge src false)) (tryEdge src true))
        none = some (cBest, orig, pBest, tie) := hRes
  rcases hAll.2 cBest orig pBest tie hResFold with
    ⟨_, _, _, _, _, ⟨eWin, _, tOrig, hTeWin, hStrictTieF⟩, hTwinTieT⟩
  refine ⟨?_, hTwinTieT⟩
  intro hTieF bits hBLen hBEnd hBNe
  rcases hStrictTieF hTieF with ⟨hTOrigF, hStrictOthers⟩
  rcases list_snoc_bool bits with rfl | ⟨pref, bLast, rfl⟩
  · simp at hBLen
  · rw [List.length_append, List.length_singleton] at hBLen
    have hPrefLen : pref.length = steps := by omega
    let src := trellisEndState nextSt sStart pref
    rw [trellisEndState_append] at hBEnd
    simp only [trellisEndState] at hBEnd
    have hInitStart : (if sStart == sStart then some (0 : Int) else none) = some 0 := by simp
    cases hSrcDp : dp src with
    | none =>
        have hDropNone : dropAcsTie (dp src) = none := by rw [hSrcDp]; rfl
        exact False.elim ((hDpValid src).1 hDropNone sStart 0 pref hInitStart hPrefLen rfl)
    | some entrySrc =>
        rcases entrySrc with ⟨cSrc, oSrc, pSrc, tSrc⟩
        have hDropSome : dropAcsTie (dp src) = some (cSrc, oSrc, pSrc) := by rw [hSrcDp]; rfl
        have hSrcLe := ((hDpValid src).2 cSrc oSrc pSrc hDropSome).2 sStart 0 pref hInitStart hPrefLen rfl
        simp only [Int.zero_add] at hSrcLe
        have hTeCand : tryEdge src bLast =
            some (cSrc + branchCost tCur src bLast, oSrc, pSrc ++ [bLast], tSrc) := by
          dsimp only [tryEdge]
          have hNxtB : (nextSt src bLast == dst) = true := beq_iff_eq.mpr hBEnd
          rw [hNxtB, hSrcDp]
          simp
        have hMemSeen : (src, bLast) ∈ (List.finRange S).flatMap (fun s => [(s, false), (s, true)]) := by
          rw [List.mem_flatMap]
          refine ⟨src, List.mem_finRange src, ?_⟩
          cases bLast <;> simp
        have hBitsCost : trellisPathCost nextSt branchCost t0 sStart (pref ++ [bLast]) =
            trellisPathCost nextSt branchCost t0 sStart pref + branchCost tCur src bLast := by
          rw [trellisPathCost_append, hPrefLen]
          simp only [trellisPathCost]
          dsimp only [tCur, src]
          omega
        by_cases hSameEdge : (src, bLast) = eWin
        · rw [← hSameEdge] at hTeWin
          rw [hTeCand] at hTeWin
          injection hTeWin with hTup
          rcases Prod.mk.inj hTup with ⟨hCEq, hR1⟩
          rcases Prod.mk.inj hR1 with ⟨hOEq, hR2⟩
          rcases Prod.mk.inj hR2 with ⟨hPEq, hTEq⟩
          rw [hTOrigF] at hTEq
          have hPrefNe : pref ≠ pSrc := by
            intro hEqP
            apply hBNe
            rw [hEqP, hPEq]
          rw [hOEq, hTEq] at hSrcDp
          have hStrictPrev := (hTiePrev src cSrc sStart pSrc false hSrcDp).1 rfl
            pref hPrefLen rfl hPrefNe
          rw [hBitsCost, ← hCEq]
          omega
        · have hLtEdge := hStrictOthers (src, bLast) hMemSeen hSameEdge
            (cSrc + branchCost tCur src bLast) oSrc (pSrc ++ [bLast]) tSrc hTeCand
          rw [hBitsCost]
          omega

private theorem trellisAcsRunTie_singleSource_valid {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (sStart : Fin S) :
    ∀ (steps t0 : Nat) (dp : Fin S → Option (Int × Fin S × List Bool × Bool)) (pastSteps : Nat),
      SingleSourceTieInv nextSt branchCost sStart t0 pastSteps dp →
      SingleSourceTieInv nextSt branchCost sStart t0 (pastSteps + steps)
        (trellisAcsRunTie nextSt branchCost (t0 + pastSteps) steps dp)
  | 0, _, dp, pastSteps, hInv => by
      simp only [Nat.add_zero, trellisAcsRunTie]
      exact hInv
  | steps + 1, t0, dp, pastSteps, hInv => by
      rw [trellisAcsRunTie]
      have hStep := trellisAcsStepTie_preserves_singleSource
        nextSt branchCost sStart t0 pastSteps dp hInv
      have hT : t0 + pastSteps + 1 = t0 + (pastSteps + 1) := by omega
      rw [hT]
      have hAdd : pastSteps + (steps + 1) = (pastSteps + 1) + steps := by omega
      rw [hAdd]
      exact trellisAcsRunTie_singleSource_valid nextSt branchCost sStart steps t0 _ (pastSteps + 1) hStep

private theorem trellisSingleSourceRunTie_spec {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (sStart dst : Fin S)
    (cBest : Int) (orig : Fin S) (pBest : List Bool) (tie : Bool)
    (hSome : trellisSingleSourceRunTie nextSt branchCost T sStart dst =
      some (cBest, orig, pBest, tie)) :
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
        trellisPathCost nextSt branchCost 0 sStart pTwin = cBest) := by
  let initActive : Fin S → Option Int := fun s => if s == sStart then some 0 else none
  let dp0Tie : Fin S → Option (Int × Fin S × List Bool × Bool) :=
    fun s => if s == sStart then some (0, s, [], false) else none
  have hDrop0 :
      (fun s => dropAcsTie (dp0Tie s)) =
        (fun s => match initActive s with | some v => some (v, s, []) | none => none) := by
    funext s
    dsimp only [dp0Tie, initActive]
    by_cases hs : s == sStart <;> simp [hs, dropAcsTie]
  have hValid0 : AcyclicDpValid nextSt branchCost initActive 0 0 (fun s => dropAcsTie (dp0Tie s)) := by
    rw [hDrop0]
    exact trellisAcsRun_from_init nextSt branchCost initActive 0 0
  have hInv0 : SingleSourceTieInv nextSt branchCost sStart 0 0 dp0Tie := by
    refine ⟨hValid0, ?_⟩
    intro d c o p tf hD
    dsimp only [dp0Tie] at hD
    by_cases hd : d == sStart
    · simp only [hd, ↓reduceIte, Option.some.injEq] at hD
      rcases Prod.mk.inj hD with ⟨hcEq, hR1⟩
      rcases Prod.mk.inj hR1 with ⟨_, hR2⟩
      rcases Prod.mk.inj hR2 with ⟨hpEq, htfEq⟩
      subst hcEq; subst hpEq; subst htfEq
      refine ⟨?_, fun h => nomatch h⟩
      intro _ bits hL _ hNe
      cases bits with
      | nil => exact False.elim (hNe rfl)
      | cons _ _ => simp at hL
    · simp [hd] at hD
  have hInvT := trellisAcsRunTie_singleSource_valid nextSt branchCost sStart T 0 dp0Tie 0 hInv0
  simp only [Nat.zero_add] at hInvT
  rcases hInvT with ⟨hDpT, hTieT⟩
  have hDropSome : dropAcsTie (trellisSingleSourceRunTie nextSt branchCost T sStart dst) =
      some (cBest, orig, pBest) := by
    rw [hSome]; rfl
  rcases ((hDpT dst).2 cBest orig pBest hDropSome).1 with ⟨v0, hInitOrig, hLenP, hEndP, hCostP⟩
  have hOrigEq : orig = sStart ∧ v0 = 0 := by
    dsimp only [initActive] at hInitOrig
    by_cases ho : orig == sStart
    · simp only [ho, ↓reduceIte, Option.some.injEq] at hInitOrig
      exact ⟨beq_iff_eq.mp ho, hInitOrig.symm⟩
    · simp [ho] at hInitOrig
  rcases hOrigEq with ⟨hoEqS, hv0Eq⟩
  rw [hoEqS] at hEndP hCostP hDropSome hSome
  rw [hv0Eq] at hCostP
  simp only [Int.zero_add] at hCostP
  have hMinAll : ∀ bits : List Bool,
      bits.length = T → trellisEndState nextSt sStart bits = dst →
      cBest ≤ trellisPathCost nextSt branchCost 0 sStart bits := by
    intro bits hBLen hBEnd
    have hInitS : initActive sStart = some 0 := by dsimp only [initActive]; simp
    have hLe := ((hDpT dst).2 cBest sStart pBest hDropSome).2 sStart 0 bits hInitS hBLen hBEnd
    omega
  rcases hTieT dst cBest sStart pBest tie hSome with ⟨hIfFalse, hIfTrue⟩
  refine ⟨hoEqS, hLenP, hEndP, hCostP, hMinAll, ?_, ?_⟩
  · constructor
    · exact hIfFalse
    · intro hStrict
      cases hTieVal : tie
      · rfl
      · rcases hIfTrue hTieVal with ⟨pTwin, hTwL, hTwE, hTwNe, hTwC⟩
        have hLt := hStrict pTwin hTwL hTwE hTwNe
        omega
  · constructor
    · exact hIfTrue
    · rintro ⟨pTwin, hTwL, hTwE, hTwNe, hTwC⟩
      cases hTieVal : tie
      · have hLt := hIfFalse hTieVal pTwin hTwL hTwE hTwNe
        omega
      · rfl

private theorem trellisSingleSourceRunTie_not_none {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (s0 : Fin S) (bits : List Bool)
    (hBL : bits.length = T)
    (hBE : trellisEndState nextSt s0 bits = s0) :
    trellisSingleSourceRunTie nextSt branchCost T s0 s0 ≠ none := by
  intro hNone
  let initActive : Fin S → Option Int := fun s => if s == s0 then some 0 else none
  let dp0Tie : Fin S → Option (Int × Fin S × List Bool × Bool) :=
    fun s => if s == s0 then some (0, s, [], false) else none
  have hSingleValid := trellisAcsRun_from_init nextSt branchCost initActive 0 T
  have hDropFn :
      (fun s => dropAcsTie (dp0Tie s)) =
        (fun s => match initActive s with | some v => some (v, s, []) | none => none) := by
    funext s
    dsimp only [dp0Tie, initActive]
    by_cases hs : s == s0 <;> simp [hs, dropAcsTie]
  have hFn := congrFun (dropAcsTie_run nextSt branchCost T 0 dp0Tie) s0
  change dropAcsTie (trellisSingleSourceRunTie nextSt branchCost T s0 s0) = _ at hFn
  rw [hNone, hDropFn] at hFn
  dsimp only [dropAcsTie] at hFn
  have hInitS0 : initActive s0 = some 0 := by dsimp only [initActive]; simp
  exact (hSingleValid s0).1 hFn.symm s0 0 bits hInitS0 hBL hBE

private theorem pairwise_map_local {α β : Type} {R : α → α → Prop} {Q : β → β → Prop}
    (f : α → β) (hImp : ∀ a b, R a b → Q (f a) (f b)) :
    ∀ {xs : List α}, xs.Pairwise R → (xs.map f).Pairwise Q
  | [], _ => List.Pairwise.nil
  | _ :: _, .cons hHead hTail =>
      List.Pairwise.cons
        (fun y hy => by
          rw [List.mem_map] at hy
          rcases hy with ⟨z, hz, rfl⟩
          exact hImp _ z (hHead z hz))
        (pairwise_map_local f hImp hTail)

private theorem finRange_pairwise_val_lt :
    ∀ n : Nat, (List.finRange n).Pairwise (fun u v => u.val < v.val)
  | 0 => List.Pairwise.nil
  | n + 1 => by
      rw [List.finRange_succ]
      refine List.Pairwise.cons ?_ ?_
      · intro y hy
        rw [List.mem_map] at hy
        rcases hy with ⟨z, _, rfl⟩
        exact Nat.succ_pos z.val
      · exact pairwise_map_local Fin.succ (fun _ _ h => Nat.succ_lt_succ h) (finRange_pairwise_val_lt n)

private theorem foldl_two_active {S β : Type}
    (valOf : S → Nat)
    (comb : Option β → Option β → Option β)
    (hNoneR : ∀ x : Option β, comb x none = x)
    (val : S → Option β)
    (p0 p1 : S)
    (hLt : valOf p0 < valOf p1)
    (hZero : ∀ s : S, s ≠ p0 → s ≠ p1 → val s = none) :
    ∀ (xs : List S),
      xs.Pairwise (fun u v => valOf u < valOf v) →
      ((¬(p0 ∈ xs) ∧ ¬(p1 ∈ xs)) →
        ∀ init : Option β, xs.foldl (fun acc s => comb acc (val s)) init = init) ∧
      ((¬(p0 ∈ xs) ∧ p1 ∈ xs) →
        ∀ init : Option β, xs.foldl (fun acc s => comb acc (val s)) init = comb init (val p1)) ∧
      ((p0 ∈ xs ∧ p1 ∈ xs) →
        ∀ init : Option β,
          xs.foldl (fun acc s => comb acc (val s)) init = comb (comb init (val p0)) (val p1))
  | [], _ => by
      refine ⟨fun _ _ => rfl, ?_, ?_⟩
      · intro ⟨_, hp1⟩; nomatch hp1
      · intro ⟨hp0, _⟩; nomatch hp0
  | x :: rest, hPw => by
      cases hPw with
      | cons hHeadLt hRestPw =>
          rcases foldl_two_active valOf comb hNoneR val p0 p1 hLt hZero rest hRestPw with
            ⟨ih00, ih01, ih11⟩
          have hNe01 : p0 ≠ p1 := fun hEq => Nat.ne_of_lt hLt (congrArg valOf hEq)
          refine ⟨?_, ?_, ?_⟩
          · intro ⟨hn0, hn1⟩ init
            have hx0 : x ≠ p0 := fun h => hn0 (h ▸ List.mem_cons_self)
            have hx1 : x ≠ p1 := fun h => hn1 (h ▸ List.mem_cons_self)
            have hr0 : ¬(p0 ∈ rest) := fun h => hn0 (List.mem_cons_of_mem x h)
            have hr1 : ¬(p1 ∈ rest) := fun h => hn1 (List.mem_cons_of_mem x h)
            simp only [List.foldl_cons, hZero x hx0 hx1, hNoneR]
            exact ih00 ⟨hr0, hr1⟩ init
          · intro ⟨hn0, hm1⟩ init
            have hx0 : x ≠ p0 := fun h => hn0 (h ▸ List.mem_cons_self)
            have hr0 : ¬(p0 ∈ rest) := fun h => hn0 (List.mem_cons_of_mem x h)
            rcases List.mem_cons.mp hm1 with hEq1 | hr1
            · rw [← hEq1] at hHeadLt ⊢
              have hr1Not : ¬(p1 ∈ rest) := fun hIn => Nat.lt_irrefl _ (hHeadLt p1 hIn)
              simp only [List.foldl_cons]
              exact ih00 ⟨hr0, hr1Not⟩ (comb init (val p1))
            · have hx1 : x ≠ p1 := fun hEq => by
                rw [hEq] at hHeadLt
                exact Nat.lt_irrefl _ (hHeadLt p1 hr1)
              simp only [List.foldl_cons, hZero x hx0 hx1, hNoneR]
              exact ih01 ⟨hr0, hr1⟩ init
          · intro ⟨hm0, hm1⟩ init
            rcases List.mem_cons.mp hm0 with hEq0 | hr0
            · rw [← hEq0] at hHeadLt hm1 ⊢
              have hr0Not : ¬(p0 ∈ rest) := fun hIn => Nat.lt_irrefl _ (hHeadLt p0 hIn)
              have hr1 : p1 ∈ rest := by
                rcases List.mem_cons.mp hm1 with hEq | hIn
                · exact False.elim (hNe01 hEq.symm)
                · exact hIn
              simp only [List.foldl_cons]
              exact ih01 ⟨hr0Not, hr1⟩ (comb init (val p0))
            · have hx0 : x ≠ p0 := fun hEq => by
                rw [hEq] at hHeadLt
                exact Nat.lt_irrefl _ (hHeadLt p0 hr0)
              have hx1 : x ≠ p1 := fun hEq => by
                rw [hEq] at hHeadLt
                exact Nat.lt_irrefl _ (Nat.lt_trans hLt (hHeadLt p0 hr0))
              have hr1 : p1 ∈ rest := by
                rcases List.mem_cons.mp hm1 with hEq | hIn
                · exact False.elim (hx1 hEq.symm)
                · exact hIn
              simp only [List.foldl_cons, hZero x hx0 hx1, hNoneR]
              exact ih11 ⟨hr0, hr1⟩ init

private theorem convNextFin_eq_iff (m : Nat) (hPos : 1 ≤ m)
    (src dst : Fin (2 ^ m)) (b : Bool) :
    convNextFin m src b = dst ↔
      b = convStateBit dst ∧ (src = convPredFin m dst false ∨ src = convPredFin m dst true) := by
  let half := 2 ^ (m - 1)
  have hHalfPos : 0 < half := Nat.two_pow_pos (m - 1)
  have hPow : 2 ^ m = 2 * half := by
    have hm : m = (m - 1) + 1 := (Nat.sub_add_cancel hPos).symm
    rw [hm, Nat.pow_succ]
    omega
  have hp0Val : (convPredFin m dst false).val = dst.val / 2 := by
    unfold convPredFin
    simp [hPos]
  have hp1Val : (convPredFin m dst true).val = dst.val / 2 + half := by
    unfold convPredFin
    simp [hPos, half]
  have hSrcLt : src.val < 2 * half := hPow ▸ src.isLt
  have hDstLt : dst.val < 2 * half := hPow ▸ dst.isLt
  let sv := src.val
  let dv := dst.val
  constructor
  · intro hEq
    have hVal : (2 * sv + (if b then 1 else 0)) % (2 * half) = dv := by
      have hV : (2 * sv + (if b then 1 else 0)) % (2 ^ m) = dv := congrArg Fin.val hEq
      rw [hPow] at hV
      exact hV
    let bNat := if b then 1 else 0
    have hbBound : bNat ≤ 1 := by dsimp only [bNat]; cases b <;> decide
    have hModSplit :
        (src.val < half ∧ 2 * src.val + bNat = dst.val) ∨
        (half ≤ src.val ∧ 2 * src.val + bNat - 2 * half = dst.val) := by
      by_cases hLtHalf : src.val < half
      · left
        have hLtM : 2 * src.val + bNat < 2 * half := by omega
        rw [Nat.mod_eq_of_lt hLtM] at hVal
        exact ⟨hLtHalf, hVal⟩
      · right
        have hGeM : 2 * half ≤ 2 * src.val + bNat := by omega
        have hSubLt : 2 * src.val + bNat - 2 * half < 2 * half := by omega
        have hModSub : (2 * src.val + bNat) % (2 * half) = 2 * src.val + bNat - 2 * half := by
          rw [Nat.mod_eq_sub_mod hGeM, Nat.mod_eq_of_lt hSubLt]
        rw [hModSub] at hVal
        exact ⟨by omega, hVal⟩
    rcases hModSplit with ⟨_, hEq0⟩ | ⟨_, hEq1⟩
    · have hbMod : dst.val % 2 = bNat := by omega
      have hbEq : b = convStateBit dst := by
        unfold convStateBit
        rw [hbMod]
        dsimp only [bNat]
        cases b <;> rfl
      have hSrcDiv : src.val = dst.val / 2 := by omega
      exact ⟨hbEq, Or.inl (Fin.ext (hSrcDiv.trans hp0Val.symm))⟩
    · have hbMod : dst.val % 2 = bNat := by omega
      have hbEq : b = convStateBit dst := by
        unfold convStateBit
        rw [hbMod]
        dsimp only [bNat]
        cases b <;> rfl
      have hSrcDiv : src.val = dst.val / 2 + half := by omega
      exact ⟨hbEq, Or.inr (Fin.ext (hSrcDiv.trans hp1Val.symm))⟩
  · rintro ⟨rfl, rfl | rfl⟩
    · apply Fin.ext
      let p0v := (convPredFin m dst false).val
      change (2 * p0v + (if convStateBit dst then 1 else 0)) % (2 ^ m) = dv
      have hp0Eq : p0v = dv / 2 := hp0Val
      have hbNat : (if convStateBit dst then 1 else 0) = dv % 2 := by
        unfold convStateBit
        change (if (dv % 2 == 1) = true then 1 else 0) = dv % 2
        have hRem : dv % 2 = 0 ∨ dv % 2 = 1 := by omega
        rcases hRem with h0 | h1
        · simp [h0]
        · simp [h1]
      rw [hp0Eq, hbNat, hPow]
      have hRecomp : 2 * (dv / 2) + dv % 2 = dv := by omega
      rw [hRecomp, Nat.mod_eq_of_lt hDstLt]
    · apply Fin.ext
      let p1v := (convPredFin m dst true).val
      change (2 * p1v + (if convStateBit dst then 1 else 0)) % (2 ^ m) = dv
      have hp1Eq : p1v = dv / 2 + half := hp1Val
      have hbNat : (if convStateBit dst then 1 else 0) = dv % 2 := by
        unfold convStateBit
        change (if (dv % 2 == 1) = true then 1 else 0) = dv % 2
        have hRem : dv % 2 = 0 ∨ dv % 2 = 1 := by omega
        rcases hRem with h0 | h1
        · simp [h0]
        · simp [h1]
      rw [hp1Eq, hbNat, hPow]
      have hRecomp : 2 * (dv / 2 + half) + dv % 2 = dv + 2 * half := by omega
      rw [hRecomp, Nat.add_mod_right, Nat.mod_eq_of_lt hDstLt]

private theorem convPredFin_lt (m : Nat) (hPos : 1 ≤ m) (dst : Fin (2 ^ m)) :
    (convPredFin m dst false).val < (convPredFin m dst true).val := by
  have hHalfPos : 0 < 2 ^ (m - 1) := Nat.two_pow_pos (m - 1)
  unfold convPredFin
  simp only [hPos, ↓reduceDIte, Bool.false_eq_true, ↓reduceIte]
  omega

private theorem convNativeTracebackRev_acc (m : Nat) :
    ∀ (revRows : List (Fin (2 ^ m) → Bool × Bool))
      (curS : Fin (2 ^ m)) (sfx : List Bool) (tAcc : Bool),
      convNativeTracebackRev m revRows curS sfx tAcc =
        let (orig, bits, tie) := convNativeTracebackRev m revRows curS [] false
        (orig, bits ++ sfx, tie || tAcc)
  | [], curS, sfx, tAcc => by
      simp [convNativeTracebackRev]
  | row :: olderRows, curS, sfx, tAcc => by
      dsimp only [convNativeTracebackRev]
      simp only [Bool.false_or]
      let wb := row curS
      let prevS := convPredFin m curS wb.1
      let bCur := convStateBit curS
      change convNativeTracebackRev m olderRows prevS (bCur :: sfx) (tAcc || wb.2) =
        let (orig, bits, tie) := convNativeTracebackRev m olderRows prevS [bCur] wb.2
        (orig, bits ++ sfx, tie || tAcc)
      rw [convNativeTracebackRev_acc m olderRows prevS (bCur :: sfx) (tAcc || wb.2),
          convNativeTracebackRev_acc m olderRows prevS [bCur] wb.2]
      rcases convNativeTracebackRev m olderRows prevS [] false with ⟨orig0, bits0, tie0⟩
      dsimp only
      have hBits : bits0 ++ (bCur :: sfx) = (bits0 ++ [bCur]) ++ sfx := by simp
      have hTie : (tie0 || (tAcc || wb.2)) = ((tie0 || wb.2) || tAcc) := by
        cases tie0 <;> cases tAcc <;> cases wb.2 <;> rfl
      rw [hBits, hTie]

private theorem convNativeTraceback_snoc (m : Nat)
    (rows : List (Fin (2 ^ m) → Bool × Bool))
    (lastRow : Fin (2 ^ m) → Bool × Bool)
    (dst : Fin (2 ^ m)) :
    convNativeTraceback m (rows ++ [lastRow]) dst =
      let (winBit, edgeTie) := lastRow dst
      let prevS := convPredFin m dst winBit
      let (orig, prefBits, prefTie) := convNativeTraceback m rows prevS
      (orig, prefBits ++ [convStateBit dst], prefTie || edgeTie) := by
  unfold convNativeTraceback
  rw [List.reverse_append]
  simp only [List.reverse_cons, List.reverse_nil, List.nil_append, List.singleton_append]
  dsimp only [convNativeTracebackRev]
  rw [convNativeTracebackRev_acc m rows.reverse (convPredFin m dst (lastRow dst).1)
      [convStateBit dst] (false || (lastRow dst).2)]
  simp only [Bool.false_or]

private def NativeTracebackSyncInv (m : Nat)
    (sStart : Fin (2 ^ m))
    (curMetric : Fin (2 ^ m) → Option Int)
    (pastRows : List (Fin (2 ^ m) → Bool × Bool))
    (dp : Fin (2 ^ m) → Option (Int × Fin (2 ^ m) × List Bool × Bool)) : Prop :=
  ∀ s : Fin (2 ^ m),
    (curMetric s = none → dp s = none) ∧
    (∀ c : Int,
      curMetric s = some c →
      let (origTb, bitsTb, tieTb) := convNativeTraceback m pastRows s
      origTb = sStart ∧ dp s = some (c, sStart, bitsTb, tieTb))

private theorem convNativeAcsStep_sync (m : Nat) (hPos : 1 ≤ m)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (sStart : Fin (2 ^ m))
    (t : Nat)
    (curMetric : Fin (2 ^ m) → Option Int)
    (pastRows : List (Fin (2 ^ m) → Bool × Bool))
    (dp : Fin (2 ^ m) → Option (Int × Fin (2 ^ m) × List Bool × Bool))
    (hInv : NativeTracebackSyncInv m sStart curMetric pastRows dp) :
    let (nxtMetric, wRow) := convNativeAcsStepWin m branchCost t curMetric
    NativeTracebackSyncInv m sStart nxtMetric (pastRows ++ [wRow])
      (trellisAcsStepTie (convNextFin m) branchCost t dp) := by
  dsimp only
  intro dst
  let bDst := convStateBit dst
  let p0 := convPredFin m dst false
  let p1 := convPredFin m dst true
  let edgeVal : Fin (2 ^ m) → Option (Int × Fin (2 ^ m) × List Bool × Bool) := fun src =>
    if convNextFin m src bDst == dst then
      match dp src with
      | none => none
      | some (cPrev, orig, pPrev, tiePrev) =>
          some (cPrev + branchCost t src bDst, orig, pPrev ++ [bDst], tiePrev)
    else
      none
  have hFoldStep :
      trellisAcsStepTie (convNextFin m) branchCost t dp dst =
        optMinOriginPathTie (edgeVal p0) (edgeVal p1) := by
    unfold trellisAcsStepTie
    have hFoldCongr : ∀ {α β : Type} (f g : β → α → β),
        (∀ acc x, f acc x = g acc x) →
        ∀ (xs : List α) (acc : β), xs.foldl f acc = xs.foldl g acc := by
      intro α β f g hfg xs
      induction xs with
      | nil => intro acc; rfl
      | cons x rest ih =>
          intro acc
          simp only [List.foldl_cons, hfg acc x]
          exact ih (g acc x)
    have hNoneR : ∀ x : Option (Int × Fin (2 ^ m) × List Bool × Bool),
        optMinOriginPathTie x none = x := by
      intro x; cases x <;> rfl
    have hZeroOther : ∀ s : Fin (2 ^ m), s ≠ p0 → s ≠ p1 → edgeVal s = none := by
      intro s hs0 hs1
      dsimp only [edgeVal]
      have hNe : (convNextFin m s bDst == dst) = false := by
        apply beq_false_of_ne
        intro hEq
        rcases (convNextFin_eq_iff m hPos s dst bDst).mp hEq with ⟨_, rfl | rfl⟩
        · exact hs0 rfl
        · exact hs1 rfl
      rw [hNe]
      rfl
    have hTwo :
        (List.finRange (2 ^ m)).foldl (fun best src => optMinOriginPathTie best (edgeVal src)) none =
          optMinOriginPathTie (edgeVal p0) (edgeVal p1) := by
      have hRaw := (foldl_two_active Fin.val optMinOriginPathTie hNoneR edgeVal p0 p1
        (convPredFin_lt m hPos dst) hZeroOther (List.finRange (2 ^ m))
        (finRange_pairwise_val_lt (2 ^ m))).2.2
        ⟨List.mem_finRange p0, List.mem_finRange p1⟩ none
      simpa [optMinOriginPathTie] using hRaw
    refine (hFoldCongr _ (fun best src => optMinOriginPathTie best (edgeVal src)) ?_
      (List.finRange (2 ^ m)) none).trans hTwo
    intro best src
    dsimp only [edgeVal]
    cases hb : bDst
    · have hTrueFalse : (convNextFin m src true == dst) = false := by
        apply beq_false_of_ne
        intro hEq
        have hb1 : true = bDst := ((convNextFin_eq_iff m hPos src dst true).mp hEq).1
        rw [hb] at hb1
        nomatch hb1
      simp only [hTrueFalse, Bool.false_eq_true, ↓reduceIte]
      rw [hNoneR]
      cases convNextFin m src false == dst <;> cases dp src <;> rfl
    · have hFalseFalse : (convNextFin m src false == dst) = false := by
        apply beq_false_of_ne
        intro hEq
        have hb1 : false = bDst := ((convNextFin_eq_iff m hPos src dst false).mp hEq).1
        rw [hb] at hb1
        nomatch hb1
      simp only [hFalseFalse, Bool.false_eq_true, ↓reduceIte]
      rw [hNoneR]
      cases convNextFin m src true == dst <;> cases dp src <;> rfl
  have hNxtP0 : (convNextFin m p0 bDst == dst) = true :=
    beq_iff_eq.mpr ((convNextFin_eq_iff m hPos p0 dst bDst).mpr ⟨rfl, Or.inl rfl⟩)
  have hNxtP1 : (convNextFin m p1 bDst == dst) = true :=
    beq_iff_eq.mpr ((convNextFin_eq_iff m hPos p1 dst bDst).mpr ⟨rfl, Or.inr rfl⟩)
  rw [hFoldStep, convNativeTraceback_snoc m pastRows (convNativeAcsStepWin m branchCost t curMetric).2 dst]
  dsimp only [convNativeAcsStepWin, edgeVal]
  rw [hNxtP0, hNxtP1]
  simp only [↓reduceIte]
  change (let c0? := match curMetric p0 with | none => none | some u0 => some (u0 + branchCost t p0 bDst)
          let c1? := match curMetric p1 with | none => none | some u1 => some (u1 + branchCost t p1 bDst)
          _)
  cases hM0 : curMetric p0 with
  | none =>
      have hDp0 := (hInv p0).1 hM0
      rw [hDp0]
      cases hM1 : curMetric p1 with
      | none =>
          have hDp1 := (hInv p1).1 hM1
          rw [hDp1]
          exact ⟨fun _ => rfl, (by intro _ h; cases h)⟩
      | some u1 =>
          have hSpec1 := (hInv p1).2 u1 hM1
          rcases hTb1 : convNativeTraceback m pastRows p1 with ⟨orig1, bits1, tie1⟩
          rw [hTb1] at hSpec1
          rcases hSpec1 with ⟨hOrig1, hDp1⟩
          rw [hDp1]
          refine ⟨(by intro h; cases h), ?_⟩
          intro c hSome
          injection hSome with hCEq
          subst hCEq
          change (let (orig, prefBits, prefTie) := convNativeTraceback m pastRows p1; _)
          rw [hTb1]
          dsimp only
          simp only [Bool.or_false]
          exact ⟨hOrig1, rfl⟩
  | some u0 =>
      have hSpec0 := (hInv p0).2 u0 hM0
      rcases hTb0 : convNativeTraceback m pastRows p0 with ⟨orig0, bits0, tie0⟩
      rw [hTb0] at hSpec0
      rcases hSpec0 with ⟨hOrig0, hDp0⟩
      rw [hDp0]
      cases hM1 : curMetric p1 with
      | none =>
          have hDp1 := (hInv p1).1 hM1
          rw [hDp1]
          refine ⟨(by intro h; cases h), ?_⟩
          intro c hSome
          injection hSome with hCEq
          subst hCEq
          change (let (orig, prefBits, prefTie) := convNativeTraceback m pastRows p0; _)
          rw [hTb0]
          dsimp only
          simp only [Bool.or_false]
          exact ⟨hOrig0, rfl⟩
      | some u1 =>
          have hSpec1 := (hInv p1).2 u1 hM1
          rcases hTb1 : convNativeTraceback m pastRows p1 with ⟨orig1, bits1, tie1⟩
          rw [hTb1] at hSpec1
          rcases hSpec1 with ⟨hOrig1, hDp1⟩
          rw [hDp1]
          let c0 := u0 + branchCost t (convPredFin m dst false) (convStateBit dst)
          let c1 := u1 + branchCost t (convPredFin m dst true) (convStateBit dst)
          change (((if c1 < c0 then (some c1, (true, false))
                    else if c0 < c1 then (some c0, (false, false))
                    else (some c0, (false, true))).1 = none → _) ∧
                  (∀ c : Int,
                    (if c1 < c0 then (some c1, (true, false))
                     else if c0 < c1 then (some c0, (false, false))
                     else (some c0, (false, true))).1 = some c →
                    let wb := (if c1 < c0 then (some c1, (true, false))
                               else if c0 < c1 then (some c0, (false, false))
                               else (some c0, (false, true))).2
                    let (orig, prefBits, prefTie) := convNativeTraceback m pastRows (convPredFin m dst wb.1)
                    orig = sStart ∧
                    optMinOriginPathTie (some (c0, sStart, bits0 ++ [bDst], tie0))
                                        (some (c1, sStart, bits1 ++ [bDst], tie1)) =
                      some (c, sStart, prefBits ++ [convStateBit dst], prefTie || wb.2)))
          by_cases h10 : c1 < c0
          · have hNot01 : ¬(c0 < c1) := by omega
            simp only [h10, hNot01, ↓reduceIte, optMinOriginPathTie]
            refine ⟨(by intro h; cases h), ?_⟩
            intro c hSome
            injection hSome with hCEq
            subst hCEq
            rw [hTb1]
            dsimp only
            simp only [Bool.or_false]
            exact ⟨hOrig1, rfl⟩
          · by_cases h01 : c0 < c1
            · simp only [h10, h01, ↓reduceIte, optMinOriginPathTie]
              refine ⟨(by intro h; cases h), ?_⟩
              intro c hSome
              injection hSome with hCEq
              subst hCEq
              rw [hTb0]
              dsimp only
              simp only [Bool.or_false]
              exact ⟨hOrig0, rfl⟩
            · simp only [h10, h01, ↓reduceIte, optMinOriginPathTie]
              refine ⟨(by intro h; cases h), ?_⟩
              intro c hSome
              injection hSome with hCEq
              subst hCEq
              rw [hTb0]
              dsimp only
              simp only [Bool.or_true]
              exact ⟨hOrig0, rfl⟩

private theorem convNativeAcsRunWin_sync (m : Nat) (hPos : 1 ≤ m)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (sStart : Fin (2 ^ m)) :
    ∀ (steps t : Nat)
      (curMetric : Fin (2 ^ m) → Option Int)
      (pastRows : List (Fin (2 ^ m) → Bool × Bool))
      (dp : Fin (2 ^ m) → Option (Int × Fin (2 ^ m) × List Bool × Bool)),
      NativeTracebackSyncInv m sStart curMetric pastRows dp →
      let (endMetric, newRows) := convNativeAcsRunWin m branchCost t steps curMetric
      newRows.length = steps ∧
      NativeTracebackSyncInv m sStart endMetric (pastRows ++ newRows)
        (trellisAcsRunTie (convNextFin m) branchCost t steps dp)
  | 0, _, curMetric, pastRows, dp, hInv => by
      dsimp only [convNativeAcsRunWin, trellisAcsRunTie]
      rw [List.append_nil]
      exact ⟨rfl, hInv⟩
  | steps + 1, t, curMetric, pastRows, dp, hInv => by
      dsimp only [convNativeAcsRunWin, trellisAcsRunTie]
      let stepPair := convNativeAcsStepWin m branchCost t curMetric
      have hStep := convNativeAcsStep_sync m hPos branchCost sStart t curMetric pastRows dp hInv
      have hRec := convNativeAcsRunWin_sync m hPos branchCost sStart steps (t + 1)
        stepPair.1 (pastRows ++ [stepPair.2])
        (trellisAcsStepTie (convNextFin m) branchCost t dp) hStep
      rcases hRun : convNativeAcsRunWin m branchCost (t + 1) steps stepPair.1 with
        ⟨endM, restRows⟩
      rw [hRun] at hRec
      dsimp only at hRec ⊢
      have hAssoc : (pastRows ++ [stepPair.2]) ++ restRows = pastRows ++ (stepPair.2 :: restRows) := by
        simp
      rw [← hAssoc]
      exact ⟨by simp [hRec.1], hRec.2⟩

private theorem convNativeForwardWin_spec (m : Nat) (hPos : 1 ≤ m)
    (branchCost : Nat → Fin (2 ^ m) → Bool → Int)
    (T : Nat) (sStart dst : Fin (2 ^ m)) :
    let (endMetric, winRows) := convNativeForwardWin m branchCost T sStart
    let (origTb, bitsTb, tieTb) := convNativeTraceback m winRows dst
    winRows.length = T ∧
    (endMetric dst = none →
      trellisSingleSourceRunTie (convNextFin m) branchCost T sStart dst = none) ∧
    (∀ cBest : Int,
      endMetric dst = some cBest →
      origTb = sStart ∧
      trellisSingleSourceRunTie (convNextFin m) branchCost T sStart dst =
        some (cBest, sStart, bitsTb, tieTb)) := by
  let initM : Fin (2 ^ m) → Option Int := fun s => if s == sStart then some 0 else none
  let initDp : Fin (2 ^ m) → Option (Int × Fin (2 ^ m) × List Bool × Bool) :=
    fun s => if s == sStart then some (0, s, [], false) else none
  have hInv0 : NativeTracebackSyncInv m sStart initM [] initDp := by
    intro s
    dsimp only [initM, initDp]
    by_cases hs : s == sStart
    · have hsEq : s = sStart := beq_iff_eq.mp hs
      subst hsEq
      simp only [hs, ↓reduceIte]
      refine ⟨(by intro h; cases h), ?_⟩
      intro c hSome
      injection hSome with hC
      subst hC
      exact ⟨rfl, rfl⟩
    · simp only [hs, Bool.false_eq_true, ↓reduceIte]
      exact ⟨fun _ => trivial, (by intro _ h; cases h)⟩
  have hSync := convNativeAcsRunWin_sync m hPos branchCost sStart T 0 initM [] initDp hInv0
  unfold convNativeForwardWin trellisSingleSourceRunTie
  change (let (endMetric, winRows) := convNativeAcsRunWin m branchCost 0 T initM; _)
  rcases hFwd : convNativeAcsRunWin m branchCost 0 T initM with ⟨endM, rows⟩
  rw [hFwd] at hSync
  dsimp only at hSync ⊢
  rw [List.nil_append] at hSync
  exact ⟨hSync.1, (hSync.2 dst).1, (hSync.2 dst).2⟩

private theorem convRunStates_eq_trellisEndState_convNextFin (m : Nat) :
    ∀ (bits : List Bool) (st : Fin (2 ^ m)),
      convRunStates (m + 1) st.val bits = (trellisEndState (convNextFin m) st bits).val
  | [], _ => rfl
  | b :: bs, st => by
      simp only [convRunStates, trellisEndState]
      have hStep : convNextState (m + 1) st.val b = (convNextFin m st b).val := by
        unfold convNextState convNextFin
        dsimp only
        have hSub : m + 1 - 1 = m := by omega
        have hSh1 : st.val <<< 1 = 2 * st.val := by simp [Nat.shiftLeft_eq]; omega
        have hShM : 1 <<< m = 2 ^ m := by simp [Nat.shiftLeft_eq]
        rw [hSub, hSh1, hShM]
      rw [← convRunStates_eq_trellisEndState_convNextFin m bs (convNextFin m st b), hStep]

/-- Theorem 52 (`wava_fixed_point_sound`):
    1. **Tie-Aware ACS Projection:** `trellisAcsRunTie` projects identically onto `trellisAcsRun`.
    2. **Single-Source Tie-Flag Exactness (`P2-02`):** `trellisSingleSourceRunTie` sets `tie = false`
       if and only if `pBest` is the strictly unique minimum-cost path from `sStart` to `dst`, and
       sets `tie = true` if and only if an equal-cost distinct twin path `pTwin != pBest` exists.
    3. **Pass-0 Unconstrained-Minimum & Cross-State Circular ML Certification
       (`src/viterbi/engine.cpp:2138-2355`):** Certifies unique tie-free circular ML codewords when
       `tie = false` and all `sOther != topSEnd` satisfy `pass0Norm + pass1End sOther > topDis` or
       have closed cost `> topDis`.
    4. **Native 2-Bit Survivor Traceback Tie-Bit Correspondence & `BOBCAT_V_TIE` Rejection
       (`src/viterbi/kernels_common.hpp:137-162`, `src/viterbi/engine.cpp:2312-2355, 2420`):**
       Native forward ACS (`convNativeForwardWin`) plus backward survivor traceback
       (`convNativeTraceback`) scanning `(wb & 2u) != 0u` reconstructs the exact
       `trellisSingleSourceRunTie` cost, origin, survivor bits, and tie flag; `wavaDetectCircularTie`
       detects every competing closed path of distance `<= topDis`, witnesses two distinct
       equal-distance closed circular codewords `p1 != p2` of cost `topDis` whenever a tie triggers
       at an optimal `topDis`, and forces `BOBCAT_V_TIE` (`hasTie = true`, `accepted = false`,
       `VerifiedTicket.issue? = none`, `OpStatus.errRejectedUnverified`) via `wavaApplyTieGate`. -/
theorem wava_fixed_point_sound :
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
            (softFinishStep mem staged prof gen vrTie).1 = OpStatus.errRejectedUnverified))))) := by
  have hGeneral3 :
      ∀ {S : Nat}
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
                cO ≤ topDis))) := by
    intro S nextSt branchCost T pass0Norm topDis pass1End topSEnd topBits hPass0Decomp
    have hPass0Valid :
        AcyclicDpValid nextSt branchCost (fun _ => some 0) 0 T
          (fun s => dropAcsTie (wavaPass0UnconstrainedTie nextSt branchCost T s)) := by
      have hFn :
          (fun s => dropAcsTie (wavaPass0UnconstrainedTie nextSt branchCost T s)) =
            trellisAcsRun nextSt branchCost 0 T (fun s => some (0, s, [])) :=
        dropAcsTie_run nextSt branchCost T 0 (fun s => some (0, s, [], false))
      rw [hFn]
      exact trellisAcsRun_from_init nextSt branchCost (fun _ => some 0) 0 T
    have hPass0Lb : ∀ (s0 : Fin S) (bits : List Bool),
        bits.length = T →
        trellisEndState nextSt s0 bits = s0 →
        ∃ (c0 : Int) (o0 : Fin S) (p0 : List Bool) (t0 : Bool),
          wavaPass0UnconstrainedTie nextSt branchCost T s0 = some (c0, o0, p0, t0) ∧
          pass0Norm + pass1End s0 ≤ trellisPathCost nextSt branchCost 0 s0 bits := by
      intro s0 bits hBLen hBEnd
      cases hP0 : wavaPass0UnconstrainedTie nextSt branchCost T s0 with
      | none =>
          have hDropNone : dropAcsTie (wavaPass0UnconstrainedTie nextSt branchCost T s0) = none := by
            rw [hP0]; rfl
          exact False.elim ((hPass0Valid s0).1 hDropNone s0 0 bits rfl hBLen hBEnd)
      | some entry0 =>
          rcases entry0 with ⟨c0, o0, p0, t0⟩
          have hDropSome : dropAcsTie (wavaPass0UnconstrainedTie nextSt branchCost T s0) =
              some (c0, o0, p0) := by rw [hP0]; rfl
          have hLe := ((hPass0Valid s0).2 c0 o0 p0 hDropSome).2 s0 0 bits rfl hBLen hBEnd
          have hC0Eq := hPass0Decomp s0 c0 o0 p0 t0 hP0
          exact ⟨c0, o0, p0, t0, rfl, by omega⟩
    refine ⟨?_, ?_, ?_⟩
    · intro hNonneg ⟨sMin, cMin, pMin, tieMin, hMinZero, hMinSome, hTopLeMin⟩ hTopLen hTopEnd
      have hDropMin : dropAcsTie (wavaPass0UnconstrainedTie nextSt branchCost T sMin) =
          some (cMin, sMin, pMin) := by rw [hMinSome]; rfl
      rcases ((hPass0Valid sMin).2 cMin sMin pMin hDropMin).1 with
        ⟨v0, hV0, _, _, hCostMin⟩
      injection hV0 with hV0Zero
      subst hV0Zero
      have hCMinDecomp := hPass0Decomp sMin cMin sMin pMin tieMin hMinSome
      have hMinPathEq : trellisPathCost nextSt branchCost 0 sMin pMin = pass0Norm := by omega
      rcases hPass0Lb topSEnd topBits hTopLen hTopEnd with ⟨_, _, _, _, _, hTopGe⟩
      have hEndNonnegTop := hNonneg topSEnd
      have hTopEq : trellisPathCost nextSt branchCost 0 topSEnd topBits = pass0Norm := by omega
      refine ⟨hTopEq, ?_⟩
      intro s0 bits hBLen hBEnd
      rcases hPass0Lb s0 bits hBLen hBEnd with ⟨_, _, _, _, _, hS0Ge⟩
      have hEndNonneg0 := hNonneg s0
      omega
    · intro hTopSingle hCross
      rcases trellisSingleSourceRunTie_spec nextSt branchCost T topSEnd topSEnd
          topDis topSEnd topBits false hTopSingle with
        ⟨_, hTopLen, hTopEnd, hTopCost, _, hStrictSameIff, _⟩
      have hStrictSame := hStrictSameIff.mp rfl
      refine ⟨hTopLen, hTopEnd, hTopCost.symm, ?_⟩
      intro s0 bits hBLen hBEnd hDiff
      by_cases hs0 : s0 = topSEnd
      · subst hs0
        have hBitsNe : bits ≠ topBits := by
          rcases hDiff with hNeS | hNeB
          · exact False.elim (hNeS rfl)
          · exact hNeB
        exact hStrictSame bits hBLen hBEnd hBitsNe
      · rcases hCross s0 hs0 with (hP0None | hP0Gt) | (hSingleNone | ⟨cO, oO, pO, tO, hOSome, hOGt⟩)
        · rcases hPass0Lb s0 bits hBLen hBEnd with ⟨_, _, _, _, hP0Some, _⟩
          rw [hP0None] at hP0Some
          nomatch hP0Some
        · rcases hPass0Lb s0 bits hBLen hBEnd with ⟨_, _, _, _, _, hLbS0⟩
          omega
        · exact False.elim (trellisSingleSourceRunTie_not_none nextSt branchCost T s0 bits hBLen hBEnd hSingleNone)
        · rcases trellisSingleSourceRunTie_spec nextSt branchCost T s0 s0 cO oO pO tO hOSome with
            ⟨hoOEq, _, _, _, hMinO, _, _⟩
          subst hoOEq
          have hLeO := hMinO bits hBLen hBEnd
          omega
    · intro hTopLen hTopEnd hTopCost sTwin bitsTwin hTwLen hTwEnd hTwDiff hTwLe
      have hSingleReach : ∀ (s0 : Fin S) (bits : List Bool),
          bits.length = T →
          trellisEndState nextSt s0 bits = s0 →
          ∃ (cO : Int) (pO : List Bool) (tO : Bool),
            trellisSingleSourceRunTie nextSt branchCost T s0 s0 = some (cO, s0, pO, tO) ∧
            cO ≤ trellisPathCost nextSt branchCost 0 s0 bits := by
        intro s0 bits hBL hBE
        cases hSing : trellisSingleSourceRunTie nextSt branchCost T s0 s0 with
        | none =>
            exact False.elim (trellisSingleSourceRunTie_not_none nextSt branchCost T s0 bits hBL hBE hSing)
        | some entryO =>
            rcases entryO with ⟨cO, oO, pO, tO⟩
            rcases trellisSingleSourceRunTie_spec nextSt branchCost T s0 s0 cO oO pO tO hSing with
              ⟨hoOEq, _, _, _, hMinO, _, _⟩
            subst hoOEq
            exact ⟨cO, pO, tO, rfl, hMinO bits hBL hBE⟩
      by_cases hSameS : sTwin = topSEnd
      · left
        subst hSameS
        have hTwNeBits : bitsTwin ≠ topBits := by
          rcases hTwDiff with hNeS | hNeB
          · exact False.elim (hNeS rfl)
          · exact hNeB
        rcases hSingleReach sTwin topBits hTopLen hTopEnd with ⟨cBest, pBest, tie, hSomeTop, hLeTop⟩
        rcases trellisSingleSourceRunTie_spec nextSt branchCost T sTwin sTwin
            cBest sTwin pBest tie hSomeTop with
          ⟨_, _, _, _, hMinAllTop, _, hTieTrueIff⟩
        refine ⟨rfl, cBest, pBest, tie, hSomeTop, ?_⟩
        by_cases hLtTop : cBest < topDis
        · exact Or.inl hLtTop
        · right
          have hEqTop : cBest = topDis := by omega
          refine ⟨hEqTop, ?_⟩
          apply hTieTrueIff.mpr
          by_cases hpEq : pBest = topBits
          · have hMinTw := hMinAllTop bitsTwin hTwLen hTwEnd
            exact ⟨bitsTwin, hTwLen, hTwEnd, hpEq ▸ hTwNeBits, by omega⟩
          · exact ⟨topBits, hTopLen, hTopEnd, Ne.symm hpEq, by omega⟩
      · right
        rcases hPass0Lb sTwin bitsTwin hTwLen hTwEnd with ⟨_, _, _, _, _, hLbTw⟩
        rcases hSingleReach sTwin bitsTwin hTwLen hTwEnd with ⟨cO, pO, tO, hOSome, hOLeTw⟩
        exact ⟨hSameS, by omega, cO, pO, tO, hOSome, by omega⟩
  refine ⟨?_, ?_, hGeneral3, ?_⟩
  · intro S nextSt branchCost T dp0 dst
    exact congrFun (dropAcsTie_run nextSt branchCost T 0 dp0) dst
  · intro S nextSt branchCost T sStart dst cBest orig pBest tie hSome
    exact trellisSingleSourceRunTie_spec nextSt branchCost T sStart dst cBest orig pBest tie hSome
  · intro m branchCost T hPos
    refine ⟨fun sStart dst => convNativeForwardWin_spec m hPos branchCost T sStart dst, ?_⟩
    intro pass0Norm topDis pass1End topSEnd topBits hmLeT hTopLen hTopEnd hTopCost hPass0Decomp
    refine ⟨?_, ?_⟩
    · intro sTwin bitsTwin hTwLen hTwEnd hTwDiff hTwLe
      have hTwinCases := (hGeneral3 (convNextFin m) branchCost T pass0Norm topDis pass1End
        topSEnd topBits hPass0Decomp).2.2 hTopLen hTopEnd hTopCost sTwin bitsTwin
        hTwLen hTwEnd hTwDiff hTwLe
      have hFwdTop := convNativeForwardWin_spec m hPos branchCost T topSEnd topSEnd
      rcases hFT : convNativeForwardWin m branchCost T topSEnd with ⟨endTop, winTop⟩
      try rw [hFT] at hFwdTop
      dsimp only at hFwdTop
      rcases hTbT : convNativeTraceback m winTop topSEnd with ⟨origTb, bitsTb, tieTb⟩
      try rw [hTbT] at hFwdTop
      dsimp only at hFwdTop
      rcases hTwinCases with ⟨_, cBest, pBest, tie, hSomeTop, hTieCond⟩ |
                             ⟨hNeTwin, hLbTwin, cO, pO, tO, hOSome, hOLe⟩
      · cases hEndTop : endTop topSEnd with
        | none =>
            have hNone := hFwdTop.2.1 hEndTop
            rw [hNone] at hSomeTop
            nomatch hSomeTop
        | some cTop =>
            have hEqSome := (hFwdTop.2.2 cTop hEndTop).2
            rw [hSomeTop] at hEqSome
            injection hEqSome with hTup
            rcases Prod.mk.inj hTup with ⟨hCEq, hR1⟩
            rcases Prod.mk.inj hR1 with ⟨_, hR2⟩
            rcases Prod.mk.inj hR2 with ⟨_, hTieEq⟩
            rcases trellisSingleSourceRunTie_spec (convNextFin m) branchCost T topSEnd topSEnd
                cBest topSEnd pBest tie hSomeTop with
              ⟨_, hBestLen, hBestEnd, hBestCost, _, _, _⟩
            refine ⟨?_, ?_⟩
            · intro initCert
              unfold wavaPostPassCertified wavaDetectCircularTie
              rw [hFT]
              dsimp only
              rw [hTbT, hEndTop]
              dsimp only
              rw [← hCEq, ← hTieEq]
              rcases hTieCond with hLt | ⟨hEq, hTTrue⟩
              · simp [hLt]
              · simp [hEq, hTTrue]
            · intro hOptAll
              have hGeBest := hOptAll topSEnd pBest hBestLen hBestEnd
              have hNotLtBest : ¬(cBest < topDis) := by omega
              rcases hTieCond with hLt | ⟨hEq, hTTrue⟩
              · exact False.elim (hNotLtBest hLt)
              · unfold wavaDetectCircularTie
                rw [hFT]
                dsimp only
                rw [hTbT, hEndTop]
                dsimp only
                rw [← hCEq, ← hTieEq]
                have hSameTrue : (decide (cBest = topDis) && tie) = true := by
                  simp [hEq, hTTrue]
                simp only [hSameTrue, ↓reduceIte]
      · rcases trellisSingleSourceRunTie_spec (convNextFin m) branchCost T sTwin sTwin
            cO sTwin pO tO hOSome with
          ⟨_, hpOLen, hpOEnd, hcOCost, _, _, _⟩
        have hDetOfEq : cO = topDis →
            wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd = true := by
          intro hcOEqTop
          have hAnyEqTrue :
              ((List.finRange (2 ^ m)).any fun sOther =>
                if sOther == topSEnd then false
                else if decide (pass0Norm + pass1End sOther ≤ topDis) then
                  match (convNativeForwardWin m branchCost T sOther).1 sOther with
                  | some cO => decide (cO = topDis)
                  | none => false
                else false) = true := by
            rw [List.any_eq_true]
            refine ⟨sTwin, List.mem_finRange sTwin, ?_⟩
            have hBeqF : (sTwin == topSEnd) = false := beq_false_of_ne hNeTwin
            have hDecLb : decide (pass0Norm + pass1End sTwin ≤ topDis) = true := decide_eq_true hLbTwin
            rw [hBeqF, hDecLb]
            simp only [Bool.false_eq_true, ↓reduceIte]
            have hFwdO := convNativeForwardWin_spec m hPos branchCost T sTwin sTwin
            rcases hFO : convNativeForwardWin m branchCost T sTwin with ⟨endO, winO⟩
            try rw [hFO] at hFwdO
            dsimp only at hFwdO ⊢
            rcases hTbO : convNativeTraceback m winO sTwin with ⟨origO, bitsO, tieO⟩
            try rw [hTbO] at hFwdO
            dsimp only at hFwdO
            cases hEndO : endO sTwin with
            | none =>
                have hNone := hFwdO.2.1 hEndO
                rw [hNone] at hOSome
                nomatch hOSome
            | some cValO =>
                have hEqO := (hFwdO.2.2 cValO hEndO).2
                rw [hOSome] at hEqO
                injection hEqO with hTupO
                rcases Prod.mk.inj hTupO with ⟨hCEqO, _⟩
                subst hCEqO
                exact decide_eq_true hcOEqTop
          unfold wavaDetectCircularTie
          rw [hFT]
          dsimp only
          rw [hTbT]
          dsimp only
          cases hEndTop : endTop topSEnd with
          | none =>
              dsimp only
              exact hAnyEqTrue
          | some cTop =>
              dsimp only
              by_cases hCond : (decide (cTop = topDis) && tieTb) = true
              · simp only [hCond, ↓reduceIte]
              · simp only [hCond]
                exact hAnyEqTrue
        refine ⟨?_, ?_⟩
        · intro initCert
          by_cases hcOLt : cO < topDis
          · apply Bool.eq_false_iff.mpr
            intro hPost
            unfold wavaPostPassCertified at hPost
            rw [hFT] at hPost
            dsimp only at hPost
            simp only [Bool.and_eq_true, Bool.not_eq_true'] at hPost
            have hSubF := hPost.1.2
            have hNotSub := Bool.eq_false_iff.mp hSubF
            apply hNotSub
            rw [List.any_eq_true]
            refine ⟨sTwin, List.mem_finRange sTwin, ?_⟩
            have hBeqF : (sTwin == topSEnd) = false := beq_false_of_ne hNeTwin
            have hDecLb : decide (pass0Norm + pass1End sTwin ≤ topDis) = true := decide_eq_true hLbTwin
            rw [hBeqF, hDecLb]
            simp only [Bool.false_eq_true, ↓reduceIte]
            have hFwdO := convNativeForwardWin_spec m hPos branchCost T sTwin sTwin
            rcases hFO : convNativeForwardWin m branchCost T sTwin with ⟨endO, winO⟩
            try rw [hFO] at hFwdO
            dsimp only at hFwdO ⊢
            rcases hTbO : convNativeTraceback m winO sTwin with ⟨origO, bitsO, tieO⟩
            try rw [hTbO] at hFwdO
            dsimp only at hFwdO
            cases hEndO : endO sTwin with
            | none =>
                have hNone := hFwdO.2.1 hEndO
                rw [hNone] at hOSome
                nomatch hOSome
            | some cValO =>
                have hEqO := (hFwdO.2.2 cValO hEndO).2
                rw [hOSome] at hEqO
                injection hEqO with hTupO
                rcases Prod.mk.inj hTupO with ⟨hCEqO, _⟩
                subst hCEqO
                exact decide_eq_true hcOLt
          · have hDet := hDetOfEq (by omega)
            unfold wavaPostPassCertified
            rw [hDet]
            simp
        · intro hOptAll
          have hGeO := hOptAll sTwin pO hpOLen hpOEnd
          exact hDetOfEq (by omega)
    · intro hOptAll hDetectTrue
      refine ⟨?_, ?_⟩
      · have hFwdTop := convNativeForwardWin_spec m hPos branchCost T topSEnd topSEnd
        unfold wavaDetectCircularTie at hDetectTrue
        rcases hFT : convNativeForwardWin m branchCost T topSEnd with ⟨endTop, winTop⟩
        try rw [hFT] at hFwdTop
        try rw [hFT] at hDetectTrue
        dsimp only at hFwdTop hDetectTrue
        rcases hTbT : convNativeTraceback m winTop topSEnd with ⟨origTb, bitsTb, tieTb⟩
        try rw [hTbT] at hFwdTop
        try rw [hTbT] at hDetectTrue
        dsimp only at hFwdTop hDetectTrue
        have hCrossExtract :
            ((List.finRange (2 ^ m)).any fun sOther =>
              if sOther == topSEnd then false
              else if decide (pass0Norm + pass1End sOther ≤ topDis) then
                match (convNativeForwardWin m branchCost T sOther).1 sOther with
                | some cO => decide (cO = topDis)
                | none => false
              else false) = true →
            ∃ (s1 s2 : Fin (2 ^ m)) (p1 p2 : List Bool),
              p1 ≠ p2 ∧
              p1.length = T ∧
              p2.length = T ∧
              trellisEndState (convNextFin m) s1 p1 = s1 ∧
              trellisEndState (convNextFin m) s2 p2 = s2 ∧
              trellisPathCost (convNextFin m) branchCost 0 s1 p1 = topDis ∧
              trellisPathCost (convNextFin m) branchCost 0 s2 p2 = topDis := by
          intro hAnyTrue
          rw [List.any_eq_true] at hAnyTrue
          rcases hAnyTrue with ⟨sOther, _, hOtherCond⟩
          by_cases hEqS : sOther == topSEnd
          · simp [hEqS] at hOtherCond
          · have hNeS : sOther ≠ topSEnd := fun h => hEqS (beq_iff_eq.mpr h)
            simp only [hEqS, Bool.false_eq_true, ↓reduceIte] at hOtherCond
            by_cases hLbOk : decide (pass0Norm + pass1End sOther ≤ topDis) = true
            · rw [hLbOk] at hOtherCond
              simp only [↓reduceIte] at hOtherCond
              have hFwdO := convNativeForwardWin_spec m hPos branchCost T sOther sOther
              rcases hFO : convNativeForwardWin m branchCost T sOther with ⟨endO, winO⟩
              try rw [hFO] at hFwdO
              try rw [hFO] at hOtherCond
              dsimp only at hFwdO hOtherCond
              rcases hTbO : convNativeTraceback m winO sOther with ⟨origO, bitsO, tieO⟩
              try rw [hTbO] at hFwdO
              dsimp only at hFwdO
              cases hEndO : endO sOther with
              | none =>
                  rw [hEndO] at hOtherCond
                  nomatch hOtherCond
              | some cO =>
                  rw [hEndO] at hOtherCond
                  have hcOLe : cO = topDis := of_decide_eq_true hOtherCond
                  have hOSome := (hFwdO.2.2 cO hEndO).2
                  rcases trellisSingleSourceRunTie_spec (convNextFin m) branchCost T sOther sOther
                      cO sOther bitsO tieO hOSome with
                    ⟨_, hOLen, hOEnd, hOCost, _, _, _⟩
                  have hOptO := hOptAll sOther bitsO hOLen hOEnd
                  have hcOEq : trellisPathCost (convNextFin m) branchCost 0 sOther bitsO = topDis := by omega
                  have hBitsNe : topBits ≠ bitsO := by
                    intro hEqBits
                    have hSubM : m + 1 - 1 = m := by omega
                    have hRunTop : convRunStates (m + 1) topSEnd.val topBits = topSEnd.val := by
                      rw [convRunStates_eq_trellisEndState_convNextFin m topBits topSEnd, hTopEnd]
                    have hRunO : convRunStates (m + 1) sOther.val bitsO = sOther.val := by
                      rw [convRunStates_eq_trellisEndState_convNextFin m bitsO sOther, hOEnd]
                    have hTbTop := (wava_trace_closed.1 (m + 1) topBits topSEnd.val
                      (by omega) (by omega) hRunTop).1
                    have hTbOEq := (wava_trace_closed.1 (m + 1) bitsO sOther.val
                      (by omega) (by omega) hRunO).1
                    rw [hEqBits, ← hTbOEq] at hTbTop
                    exact hNeS (Fin.ext hTbTop.symm)
                  exact ⟨topSEnd, sOther, topBits, bitsO, hBitsNe, hTopLen, hOLen,
                         hTopEnd, hOEnd, hTopCost, hcOEq⟩
            · have hLbF : decide (pass0Norm + pass1End sOther ≤ topDis) = false :=
                Bool.eq_false_iff.mpr hLbOk
              rw [hLbF] at hOtherCond
              nomatch hOtherCond
        cases hEndTop : endTop topSEnd with
        | none =>
            rw [hEndTop] at hDetectTrue
            dsimp only at hDetectTrue
            exact hCrossExtract hDetectTrue
        | some cTop =>
            rw [hEndTop] at hDetectTrue
            dsimp only at hDetectTrue
            cases hSameFlag : decide (cTop = topDis) && tieTb
            · simp only [hSameFlag, Bool.false_eq_true, ↓reduceIte] at hDetectTrue
              exact hCrossExtract hDetectTrue
            · have hSomeSing := (hFwdTop.2.2 cTop hEndTop).2
              rcases trellisSingleSourceRunTie_spec (convNextFin m) branchCost T topSEnd topSEnd
                  cTop topSEnd bitsTb tieTb hSomeSing with
                ⟨_, hTbLen, hTbEnd, hTbCost, _, _, hTieTrueIff⟩
              simp only [Bool.and_eq_true, decide_eq_true_eq] at hSameFlag
              rcases hSameFlag with ⟨hCTopEq, hTieTbTrue⟩
              rcases hTieTrueIff.mp hTieTbTrue with ⟨pTwin, hTwLen, hTwEnd, hTwNe, hTwCost⟩
              exact ⟨topSEnd, topSEnd, bitsTb, pTwin, Ne.symm hTwNe, hTbLen, hTwLen,
                     hTbEnd, hTwEnd, by omega, by omega⟩
      · intro mem staged prof gen vr
        have hGate :
            wavaApplyTieGate
              (wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd) vr =
            { vr with accepted := false, hasTie := true } := by
          rw [hDetectTrue]
          rfl
        dsimp only
        rw [hGate]
        have hIssNone :
            VerifiedTicket.issue? staged prof gen { vr with accepted := false, hasTie := true } = none := by
          unfold VerifiedTicket.issue?
          cases vr.winner with
          | none => rfl
          | some w =>
              cases vr.logPostRatio with
              | none => rfl
              | some q => rfl
        refine ⟨rfl, rfl, hIssNone, ?_⟩
        unfold softFinishStep
        rw [hIssNone]

/-! ### 5. FM0 / Miller Half-Symbol Bijection & Exact Min-Sum Trellis ML (Theorem 53) -/

private theorem fm0Decode_encode :
    ∀ (bits : List Bool) (l0 : Bool),
      fm0DecodeHalfPairs l0 (fm0Encode l0 bits) = some bits
  | [], _ => rfl
  | b :: bs, l0 => by
      simp only [fm0Encode, fm0Step, fm0DecodeHalfPairs, beq_self_eq_true, ↓reduceIte]
      have hBitRec : (!(xor (!l0) (xor (!l0) (!b)))) = b := by
        cases l0 <;> cases b <;> rfl
      rw [hBitRec, fm0Decode_encode bs (xor (!l0) (!b))]

private theorem fm0Encode_of_decode :
    ∀ (pairs : List (Bool × Bool)) (l0 : Bool) (bits : List Bool),
      fm0DecodeHalfPairs l0 pairs = some bits →
      fm0Encode l0 bits = pairs ∧ pairs.length = bits.length
  | [], _, bits, h => by
      simp only [fm0DecodeHalfPairs, Option.some.injEq] at h
      subst h
      exact ⟨rfl, rfl⟩
  | (a, d) :: rest, l0, bits, h => by
      unfold fm0DecodeHalfPairs at h
      by_cases ha : a == !l0
      · simp only [ha, ↓reduceIte] at h
        have haEq : a = !l0 := beq_iff_eq.mp ha
        cases hRec : fm0DecodeHalfPairs d rest with
        | none => rw [hRec] at h; nomatch h
        | some bs =>
            rw [hRec] at h
            simp only [Option.some.injEq] at h
            subst h
            rcases fm0Encode_of_decode rest d bs hRec with ⟨hEncRest, hLenRest⟩
            refine ⟨?_, by simp [hLenRest]⟩
            simp only [fm0Encode, fm0Step]
            have hD : xor (!l0) (!!(xor a d)) = d := by
              subst haEq
              cases l0 <;> cases d <;> rfl
            rw [hD, hEncRest, haEq]
      · simp [ha] at h

private theorem millerDecode_encode :
    ∀ (bits : List Bool) (l0 p0 : Bool),
      millerDecodeHalfPairs l0 p0 (millerEncode l0 p0 bits) = some bits
  | [], _, _ => rfl
  | b :: bs, l0, p0 => by
      simp only [millerEncode, millerStep, millerDecodeHalfPairs]
      let a := xor l0 ((!p0) && (!b))
      have hB : xor a (xor a b) = b := by
        cases a <;> cases b <;> rfl
      change (if a == xor l0 ((!p0) && (!(xor a (xor a b)))) then
                match millerDecodeHalfPairs (xor a b) (xor a (xor a b)) (millerEncode (xor a b) b bs) with
                | some r => some (xor a (xor a b) :: r)
                | none => none
              else none) = some (b :: bs)
      rw [hB, beq_self_eq_true, millerDecode_encode bs (xor a b) b]
      rfl

private theorem millerEncode_of_decode :
    ∀ (pairs : List (Bool × Bool)) (l0 p0 : Bool) (bits : List Bool),
      millerDecodeHalfPairs l0 p0 pairs = some bits →
      millerEncode l0 p0 bits = pairs ∧ pairs.length = bits.length
  | [], _, _, bits, h => by
      simp only [millerDecodeHalfPairs, Option.some.injEq] at h
      subst h
      exact ⟨rfl, rfl⟩
  | (a, d) :: rest, l0, p0, bits, h => by
      unfold millerDecodeHalfPairs at h
      dsimp only at h
      cases ha : (a == xor l0 ((!p0) && (!(xor a d))))
      · rw [ha] at h
        nomatch h
      · rw [ha] at h
        simp only [↓reduceIte] at h
        let b := xor a d
        have haEq : a = xor l0 ((!p0) && (!b)) := beq_iff_eq.mp ha
        cases hRec : millerDecodeHalfPairs d b rest with
        | none => rw [hRec] at h; nomatch h
        | some bs =>
            change (match millerDecodeHalfPairs d b rest with
                    | some bs => some (b :: bs)
                    | none => none) = some bits at h
            rw [hRec] at h
            simp only [Option.some.injEq] at h
            subst h
            rcases millerEncode_of_decode rest d b bs hRec with ⟨hEncRest, hLenRest⟩
            refine ⟨?_, by simp [hLenRest]⟩
            simp only [millerEncode, millerStep]
            have hD : xor (xor l0 ((!p0) && (!b))) b = d := by
              rw [← haEq]
              dsimp only [b]
              cases a <;> cases d <;> rfl
            rw [hD, hEncRest, ← haEq]

private theorem fm0_pathCost_eq :
    ∀ (bits : List Bool) (llrs : List (Int × Int)) (t : Nat) (st : Fin 2),
      bits.length = llrs.length - t →
      t ≤ llrs.length →
      trellisPathCost fm0NextFin (fm0BranchCost llrs) t st bits =
        halfSymbolDisagree (llrs.drop t) (fm0Encode (st.val == 1) bits)
  | [], llrs, t, _, hL, hLe => by
      simp only [List.length_nil] at hL
      have hDropNil : llrs.drop t = [] := by
        rw [← List.length_eq_zero_iff, List.length_drop]; omega
      rw [hDropNil]
      rfl
  | b :: bs, llrs, t, st, hL, hLe => by
      simp only [List.length_cons] at hL
      have htLt : t < llrs.length := by omega
      have hDropCons : llrs.drop t = llrs[t] :: llrs.drop (t + 1) :=
        List.drop_eq_getElem_cons htLt
      have hGetD : llrs.getD t (0, 0) = llrs[t] := by
        rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem htLt]; rfl
      rw [hDropCons, trellisPathCost, fm0Encode]
      rcases hPair : llrs[t] with ⟨la, ld⟩
      rcases hStep : fm0Step (st.val == 1) b with ⟨⟨a, d⟩, l1⟩
      have hHead : fm0BranchCost llrs t st b = llrBitDisagree la a + llrBitDisagree ld d := by
        unfold fm0BranchCost
        rw [hGetD, hPair, hStep]
      have hNextVal : ((fm0NextFin st b).val == 1) = l1 := by
        unfold fm0NextFin
        rw [hStep]
        cases l1 <;> rfl
      rw [hHead, halfSymbolDisagree,
          fm0_pathCost_eq bs llrs (t + 1) (fm0NextFin st b) (by omega) (by omega),
          hNextVal]

private theorem miller_pathCost_eq :
    ∀ (bits : List Bool) (llrs : List (Int × Int)) (t : Nat) (st : Fin 4),
      bits.length = llrs.length - t →
      t ≤ llrs.length →
      trellisPathCost millerNextFin (millerBranchCost llrs) t st bits =
        halfSymbolDisagree (llrs.drop t) (millerEncode (st.val / 2 == 1) (st.val % 2 == 1) bits)
  | [], llrs, t, _, hL, hLe => by
      simp only [List.length_nil] at hL
      have hDropNil : llrs.drop t = [] := by
        rw [← List.length_eq_zero_iff, List.length_drop]; omega
      rw [hDropNil]
      rfl
  | b :: bs, llrs, t, st, hL, hLe => by
      simp only [List.length_cons] at hL
      have htLt : t < llrs.length := by omega
      have hDropCons : llrs.drop t = llrs[t] :: llrs.drop (t + 1) :=
        List.drop_eq_getElem_cons htLt
      have hGetD : llrs.getD t (0, 0) = llrs[t] := by
        rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem htLt]; rfl
      rw [hDropCons, trellisPathCost, millerEncode]
      rcases hPair : llrs[t] with ⟨la, ld⟩
      rcases hStep : millerStep (st.val / 2 == 1) (st.val % 2 == 1) b with ⟨⟨a, d⟩, ⟨l1, p1⟩⟩
      have hHead : millerBranchCost llrs t st b = llrBitDisagree la a + llrBitDisagree ld d := by
        unfold millerBranchCost
        dsimp only
        rw [hGetD, hPair, hStep]
      have hNextLP :
          ((millerNextFin st b).val / 2 == 1) = l1 ∧
          ((millerNextFin st b).val % 2 == 1) = p1 := by
        unfold millerNextFin
        dsimp only
        rw [hStep]
        dsimp only
        cases l1 <;> cases p1 <;> simp
      rw [hHead, halfSymbolDisagree,
          miller_pathCost_eq bs llrs (t + 1) (millerNextFin st b) (by omega) (by omega),
          hNextLP.1, hNextLP.2]

private theorem trellisBestTerminal_optimal {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (st0 : Fin S) (T : Nat) :
    let initActive : Fin S → Option Int := fun s => if s == st0 then some 0 else none
    let dp0 : Fin S → Option (Int × Fin S × List Bool) := fun s =>
      match initActive s with
      | some v => some (v, s, [])
      | none => none
    let dpF := trellisAcsRun nextSt branchCost 0 T dp0
    ∃ (cBest : Int) (pBest : List Bool),
      trellisBestTerminal dpF = some (cBest, st0, pBest) ∧
      pBest.length = T ∧
      cBest = trellisPathCost nextSt branchCost 0 st0 pBest ∧
      (∀ bits : List Bool, bits.length = T →
        cBest ≤ trellisPathCost nextSt branchCost 0 st0 bits) := by
  intro initActive dp0 dpF
  have hValid := trellisAcsRun_from_init nextSt branchCost initActive 0 T
  change AcyclicDpValid nextSt branchCost initActive 0 T dpF at hValid
  let ValidTerm (r : Int × Fin S × List Bool) : Prop :=
    r.2.1 = st0 ∧ r.2.2.length = T ∧ r.1 = trellisPathCost nextSt branchCost 0 st0 r.2.2
  have hDpTerm : ∀ (s : Fin S) (r : Int × Fin S × List Bool), dpF s = some r → ValidTerm r := by
    intro s ⟨c, orig, p⟩ hSome
    rcases ((hValid s).2 c orig p hSome).1 with ⟨v0, hInit, hPLen, _, hPCost⟩
    dsimp only [initActive] at hInit
    by_cases hEq : orig == st0
    · simp only [hEq, ↓reduceIte, Option.some.injEq] at hInit
      subst hInit
      have hOrigEq : orig = st0 := beq_iff_eq.mp hEq
      subst orig
      dsimp only [ValidTerm]
      exact ⟨rfl, hPLen, by omega⟩
    · simp [hEq] at hInit
  have hFold : ∀ (xs : List (Fin S)),
      let res := xs.foldl (fun best s => optMinOriginPath best (dpF s)) none
      (res = none → ∀ s ∈ xs, dpF s = none) ∧
      (∀ r, res = some r →
        ValidTerm r ∧ ∀ s ∈ xs, ∀ rs, dpF s = some rs → r.1 ≤ rs.1) := by
    refine list_reverse_ind
      (fun xs =>
        let res := xs.foldl (fun best s => optMinOriginPath best (dpF s)) none
        (res = none → ∀ s ∈ xs, dpF s = none) ∧
        (∀ r, res = some r →
          ValidTerm r ∧ ∀ s ∈ xs, ∀ rs, dpF s = some rs → r.1 ≤ rs.1))
      ?_ ?_
    · exact ⟨(fun _ _ h => nomatch h), (fun _ h => nomatch h)⟩
    · intro xs s ih
      dsimp only at ih ⊢
      rw [List.foldl_append, List.foldl_cons, List.foldl_nil]
      let prev := xs.foldl (fun best u => optMinOriginPath best (dpF u)) none
      rcases optMinOriginPath_props ValidTerm prev (dpF s) with ⟨hNone, hSome, hVal⟩
      refine ⟨?_, ?_⟩
      · intro h0 u hu
        rcases hNone.mp h0 with ⟨hP0, hS0⟩
        simp only [List.mem_append, List.mem_singleton] at hu
        rcases hu with huOld | rfl
        · exact ih.1 hP0 u huOld
        · exact hS0
      · intro r hr
        have hVr : ValidTerm r := hVal (fun rp hPr => (ih.2 rp hPr).1) (hDpTerm s) r hr
        rcases hSome r hr with ⟨_, hLePrev, hLeS⟩
        refine ⟨hVr, ?_⟩
        intro u hu ru hDu
        simp only [List.mem_append, List.mem_singleton] at hu
        rcases hu with huOld | rfl
        · cases hPM : prev with
          | none =>
              have hN := ih.1 hPM u huOld
              rw [hN] at hDu; nomatch hDu
          | some rp =>
              have h1 := (ih.2 rp hPM).2 u huOld ru hDu
              have h2 := hLePrev rp hPM
              omega
        · exact hLeS ru hDu
  rcases hFold (List.finRange S) with ⟨hAllNone, hSomeMin⟩
  -- Witness path: replicate T false reaches some dst0 : Fin S
  let zeroBits := List.replicate T false
  let dst0 := trellisEndState nextSt st0 zeroBits
  cases hBest : trellisBestTerminal dpF with
  | none =>
      have hDstNone := hAllNone hBest dst0 (List.mem_finRange dst0)
      have hInit0 : initActive st0 = some 0 := by simp [initActive]
      exact False.elim ((hValid dst0).1 hDstNone st0 0 zeroBits hInit0 List.length_replicate rfl)
  | some r =>
      rcases r with ⟨cBest, oBest, pBest⟩
      rcases hSomeMin (cBest, oBest, pBest) hBest with ⟨⟨hOrigEq, hPLen, hPCost⟩, hLeAllS⟩
      dsimp only at hOrigEq hPLen hPCost
      subst oBest
      refine ⟨cBest, pBest, rfl, hPLen, hPCost, ?_⟩
      intro bits hBLen
      let dst := trellisEndState nextSt st0 bits
      have hInit0 : initActive st0 = some 0 := by simp [initActive]
      cases hDst : dpF dst with
      | none =>
          exact False.elim ((hValid dst).1 hDst st0 0 bits hInit0 hBLen rfl)
      | some rs =>
          rcases rs with ⟨cs, os, ps⟩
          have h1 := hLeAllS dst (List.mem_finRange dst) (cs, os, ps) hDst
          have h2 := ((hValid dst).2 cs os ps hDst).2 st0 0 bits hInit0 hBLen rfl
          dsimp only at h1
          omega

/-- Theorem 53 (`line_trellis_ml`):
    1. For any fixed prior level `l0`, `fm0Encode l0` and `fm0DecodeHalfPairs l0` form an exact
       length-preserving bijection between input bitstrings and legal FM0 half-symbol pair sequences.
    2. For any fixed prior state `(l0, p0)`, `millerEncode l0 p0` and `millerDecodeHalfPairs l0 p0`
       form an exact length-preserving bijection between input bitstrings and legal Miller
       half-symbol pair sequences.
    3. Exact min-sum Viterbi (`trellisAcsRun` + `trellisBestTerminal`) on the 2-state FM0 trellis
       and 4-state Miller trellis produces an input bitstring minimizing `halfSymbolDisagree` across
       all `2^T` length-`T` inputs. -/
theorem line_trellis_ml :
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
            halfSymbolDisagree llrs (millerEncode l0 p0 bits))) := by
  refine ⟨fun l0 bits => fm0Decode_encode bits l0,
          fun l0 pairs bits h => fm0Encode_of_decode pairs l0 bits h,
          fun l0 p0 bits => millerDecode_encode bits l0 p0,
          fun l0 p0 pairs bits h => millerEncode_of_decode pairs l0 p0 bits h,
          ?_, ?_⟩
  · intro l0 llrs
    let st0 : Fin 2 := if l0 then ⟨1, by decide⟩ else ⟨0, by decide⟩
    have hSt0 : (st0.val == 1) = l0 := by dsimp only [st0]; cases l0 <;> rfl
    rcases trellisBestTerminal_optimal fm0NextFin (fm0BranchCost llrs) st0 llrs.length with
      ⟨cBest, pBest, hTerm, hPLen, hPCost, hMin⟩
    have hDpEq : (fun s : Fin 2 =>
        match (if s == st0 then some (0 : Int) else none) with
        | some v => some (v, s, ([] : List Bool))
        | none => none) =
        (fun s : Fin 2 => if s == st0 then some ((0 : Int), s, ([] : List Bool)) else none) := by
      funext s; cases s == st0 <;> rfl
    rw [hDpEq] at hTerm
    have hCostBest : trellisPathCost fm0NextFin (fm0BranchCost llrs) 0 st0 pBest =
        halfSymbolDisagree llrs (fm0Encode l0 pBest) := by
      have h1 := fm0_pathCost_eq pBest llrs 0 st0 (by omega) (Nat.zero_le _)
      simp only [List.drop_zero, hSt0] at h1
      exact h1
    refine ⟨cBest, pBest, hTerm, hPLen, hPCost.trans hCostBest, ?_⟩
    intro bits hBLen
    have hCostBits : trellisPathCost fm0NextFin (fm0BranchCost llrs) 0 st0 bits =
        halfSymbolDisagree llrs (fm0Encode l0 bits) := by
      have h1 := fm0_pathCost_eq bits llrs 0 st0 (by omega) (Nat.zero_le _)
      simp only [List.drop_zero, hSt0] at h1
      exact h1
    rw [← hCostBest, ← hPCost, ← hCostBits]
    exact hMin bits hBLen
  · intro l0 p0 llrs
    let st0 : Fin 4 :=
      ⟨(if l0 then 2 else 0) + (if p0 then 1 else 0), by cases l0 <;> cases p0 <;> decide⟩
    have hSt0L : (st0.val / 2 == 1) = l0 := by dsimp only [st0]; cases l0 <;> cases p0 <;> decide
    have hSt0P : (st0.val % 2 == 1) = p0 := by dsimp only [st0]; cases l0 <;> cases p0 <;> decide
    rcases trellisBestTerminal_optimal millerNextFin (millerBranchCost llrs) st0 llrs.length with
      ⟨cBest, pBest, hTerm, hPLen, hPCost, hMin⟩
    have hDpEq : (fun s : Fin 4 =>
        match (if s == st0 then some (0 : Int) else none) with
        | some v => some (v, s, ([] : List Bool))
        | none => none) =
        (fun s : Fin 4 => if s == st0 then some ((0 : Int), s, ([] : List Bool)) else none) := by
      funext s; cases s == st0 <;> rfl
    rw [hDpEq] at hTerm
    have hCostBest : trellisPathCost millerNextFin (millerBranchCost llrs) 0 st0 pBest =
        halfSymbolDisagree llrs (millerEncode l0 p0 pBest) := by
      have h1 := miller_pathCost_eq pBest llrs 0 st0 (by omega) (Nat.zero_le _)
      simp only [List.drop_zero, hSt0L, hSt0P] at h1
      exact h1
    refine ⟨cBest, pBest, hTerm, hPLen, hPCost.trans hCostBest, ?_⟩
    intro bits hBLen
    have hCostBits : trellisPathCost millerNextFin (millerBranchCost llrs) 0 st0 bits =
        halfSymbolDisagree llrs (millerEncode l0 p0 bits) := by
      have h1 := miller_pathCost_eq bits llrs 0 st0 (by omega) (Nat.zero_le _)
      simp only [List.drop_zero, hSt0L, hSt0P] at h1
      exact h1
    rw [← hCostBest, ← hPCost, ← hCostBits]
    exact hMin bits hBLen

/-! ### Private Proof Helpers for `wava_second_path_gap_ml` -/

private theorem gap_trellisEndState_append {S : Nat} (nextSt : Fin S → Bool → Fin S) :
    ∀ (xs ys : List Bool) (s0 : Fin S),
      trellisEndState nextSt s0 (xs ++ ys) =
        trellisEndState nextSt (trellisEndState nextSt s0 xs) ys
  | [], _, _ => rfl
  | b :: bs, ys, s0 => gap_trellisEndState_append nextSt bs ys (nextSt s0 b)

private theorem gap_trellisPathCost_append {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    ∀ (xs ys : List Bool) (t : Nat) (s0 : Fin S),
      trellisPathCost nextSt branchCost t s0 (xs ++ ys) =
        trellisPathCost nextSt branchCost t s0 xs +
          trellisPathCost nextSt branchCost (t + xs.length) (trellisEndState nextSt s0 xs) ys
  | [], ys, t, s0 => by
      simp [trellisPathCost, trellisEndState]
  | b :: bs, ys, t, s0 => by
      simp only [List.cons_append, trellisPathCost, List.length_cons]
      rw [gap_trellisPathCost_append nextSt branchCost bs ys (t + 1) (nextSt s0 b)]
      have hT : (t + 1) + bs.length = t + (bs.length + 1) := by omega
      rw [hT]
      dsimp only [trellisEndState]
      omega

private theorem gap_list_snoc_bool :
    ∀ {xs : List Bool} {n : Nat}, xs.length = n + 1 →
      ∃ (init : List Bool) (last : Bool), xs = init ++ [last] ∧ init.length = n
  | [], _, h => nomatch h
  | [b], 0, _ => ⟨[], b, rfl, rfl⟩
  | [_], _ + 1, h => by simp at h
  | a :: b :: rest, 0, h => by simp at h
  | a :: b :: rest, n + 1, h => by
      have hTail : (b :: rest).length = n + 1 := by simpa using h
      rcases gap_list_snoc_bool hTail with ⟨initT, lastT, hEqT, hLenT⟩
      refine ⟨a :: initT, lastT, ?_, by simp [hLenT]⟩
      rw [hEqT, List.cons_append]

private theorem gap_list_snoc_inj {α : Type} :
    ∀ {xs ys : List α} {a b : α}, xs ++ [a] = ys ++ [b] → xs = ys ∧ a = b
  | [], [], a, b, h => by
      simp at h
      exact ⟨rfl, h⟩
  | [], y :: yr, a, b, h => by
      cases yr <;> simp at h
  | x :: xr, [], a, b, h => by
      cases xr <;> simp at h
  | x :: xr, y :: yr, a, b, h => by
      simp only [List.cons_append, List.cons.injEq] at h
      rcases gap_list_snoc_inj h.2 with ⟨rfl, rfl⟩
      exact ⟨h.1 ▸ rfl, rfl⟩

private theorem gapEntryToTie_optMinOriginPathGap {Orig : Type}
    (a b : Option (Int × Orig × List Bool × Option Nat)) :
    gapEntryToTie (optMinOriginPathGap a b) =
      optMinOriginPathTie (gapEntryToTie a) (gapEntryToTie b) := by
  cases a with
  | none => cases b <;> rfl
  | some va =>
      rcases va with ⟨ca, oa, pa, ga⟩
      cases b with
      | none => rfl
      | some vb =>
          rcases vb with ⟨cb, ob, pb, gb⟩
          unfold optMinOriginPathGap optMinOriginPathTie gapEntryToTie
          by_cases hLt1 : ca < cb
          · have hLe : ca ≤ cb := Int.le_of_lt hLt1
            have hPos : 0 < (cb - ca).toNat := by omega
            simp only [hLe, hLt1, ↓reduceIte]
            cases ga with
            | none =>
                dsimp only [optNatMin]
                have hF : (some (cb - ca).toNat == some 0) = false := by
                  cases hB : (some (cb - ca).toNat == some 0) with
                  | false => rfl
                  | true =>
                      have hEq := beq_iff_eq.mp hB
                      injection hEq with h0
                      omega
                rw [hF]; rfl
            | some g1 =>
                dsimp only [optNatMin]
                have hEqB : (some (min g1 (cb - ca).toNat) == some 0) = (some g1 == some 0) := by
                  by_cases hg0 : g1 = 0
                  · subst hg0; simp
                  · have hMinPos : 0 < min g1 (cb - ca).toNat := by omega
                    have hL : (some (min g1 (cb - ca).toNat) == some 0) = false :=
                      beq_eq_false_iff_ne.mpr (fun h => by injection h with hZ; omega)
                    have hR : (some g1 == some 0) = false :=
                      beq_eq_false_iff_ne.mpr (fun h => by injection h with hZ; omega)
                    rw [hL, hR]
                rw [hEqB]
          · by_cases hLt2 : cb < ca
            · have hNotLe : ¬(ca ≤ cb) := by omega
              have hPos : 0 < (ca - cb).toNat := by omega
              simp only [hNotLe, hLt1, hLt2, ↓reduceIte]
              cases gb with
              | none =>
                  dsimp only [optNatMin]
                  have hF : (some (ca - cb).toNat == some 0) = false :=
                    beq_eq_false_iff_ne.mpr (fun h => by injection h with hZ; omega)
                  rw [hF]; rfl
              | some g2 =>
                  dsimp only [optNatMin]
                  have hEqB : (some (min g2 (ca - cb).toNat) == some 0) = (some g2 == some 0) := by
                    by_cases hg0 : g2 = 0
                    · subst hg0; simp
                    · have hMinPos : 0 < min g2 (ca - cb).toNat := by omega
                      have hL : (some (min g2 (ca - cb).toNat) == some 0) = false :=
                        beq_eq_false_iff_ne.mpr (fun h => by injection h with hZ; omega)
                      have hR : (some g2 == some 0) = false :=
                        beq_eq_false_iff_ne.mpr (fun h => by injection h with hZ; omega)
                      rw [hL, hR]
                  rw [hEqB]
            · have hEqC : ca = cb := by omega
              subst hEqC
              simp only [Int.le_refl, hLt1, ↓reduceIte, Int.sub_self, Int.toNat_zero]
              cases ga with
              | none => rfl
              | some g1 =>
                  dsimp only [optNatMin]
                  have hM0 : min g1 0 = 0 := by omega
                  rw [hM0]; rfl

private theorem dropAcsGap_eq_dropAcsTie {Orig : Type}
    (x : Option (Int × Orig × List Bool × Option Nat)) :
    dropAcsGap x = dropAcsTie (gapEntryToTie x) := by
  cases x <;> rfl

private theorem gapEntryToTie_step {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (t : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Option Nat))
    (dst : Fin S) :
    gapEntryToTie (trellisAcsStepGap nextSt branchCost t dp dst) =
      trellisAcsStepTie nextSt branchCost t (fun s => gapEntryToTie (dp s)) dst := by
  unfold trellisAcsStepGap trellisAcsStepTie
  let stepG (best : Option (Int × Fin S × List Bool × Option Nat)) (src : Fin S) :=
    let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Option Nat) :=
      if nextSt src b == dst then
        match dp src with
        | none => none
        | some (cPrev, orig, pPrev, gapPrev) =>
            some (cPrev + branchCost t src b, orig, pPrev ++ [b], gapPrev)
      else none
    optMinOriginPathGap (optMinOriginPathGap best (tryBit false)) (tryBit true)
  let stepT (best : Option (Int × Fin S × List Bool × Bool)) (src : Fin S) :=
    let tryBit (b : Bool) : Option (Int × Fin S × List Bool × Bool) :=
      if nextSt src b == dst then
        match gapEntryToTie (dp src) with
        | none => none
        | some (cPrev, orig, pPrev, tiePrev) =>
            some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
      else none
    optMinOriginPathTie (optMinOriginPathTie best (tryBit false)) (tryBit true)
  have hTry : ∀ (src : Fin S) (b : Bool),
      gapEntryToTie
        (if nextSt src b == dst then
          match dp src with
          | none => none
          | some (cPrev, orig, pPrev, gapPrev) =>
              some (cPrev + branchCost t src b, orig, pPrev ++ [b], gapPrev)
        else none) =
      (if nextSt src b == dst then
        match gapEntryToTie (dp src) with
        | none => none
        | some (cPrev, orig, pPrev, tiePrev) =>
            some (cPrev + branchCost t src b, orig, pPrev ++ [b], tiePrev)
      else none) := by
    intro src b
    by_cases hEq : nextSt src b == dst
    · simp only [hEq, ↓reduceIte]
      cases dp src <;> rfl
    · simp only [hEq, Bool.false_eq_true, ↓reduceIte]; rfl
  have hFold : ∀ (xs : List (Fin S)) (acc : Option (Int × Fin S × List Bool × Option Nat)),
      gapEntryToTie (xs.foldl stepG acc) = xs.foldl stepT (gapEntryToTie acc) := by
    intro xs
    induction xs with
    | nil => intro _; rfl
    | cons src rest ih =>
        intro acc
        simp only [List.foldl_cons]
        rw [ih (stepG acc src)]
        dsimp only [stepG, stepT]
        rw [gapEntryToTie_optMinOriginPathGap, gapEntryToTie_optMinOriginPathGap,
            hTry src false, hTry src true]
  exact hFold (List.finRange S) none

private theorem gapEntryToTie_run {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int) :
    ∀ (steps t : Nat) (dp : Fin S → Option (Int × Fin S × List Bool × Option Nat)) (dst : Fin S),
      gapEntryToTie (trellisAcsRunGap nextSt branchCost t steps dp dst) =
        trellisAcsRunTie nextSt branchCost t steps (fun s => gapEntryToTie (dp s)) dst
  | 0, _, _, _ => rfl
  | steps + 1, t, dp, dst => by
      simp only [trellisAcsRunGap, trellisAcsRunTie]
      rw [gapEntryToTie_run nextSt branchCost steps (t + 1) (trellisAcsStepGap nextSt branchCost t dp) dst]
      have hFn :
          (fun s => gapEntryToTie (trellisAcsStepGap nextSt branchCost t dp s)) =
            trellisAcsStepTie nextSt branchCost t (fun s => gapEntryToTie (dp s)) :=
        funext (gapEntryToTie_step nextSt branchCost t dp)
      rw [hFn]

/-! ### Disjoint-Pool Second-Path Gap Abstraction -/

private def GapPoolValid {Orig : Type}
    (Pool : Orig → List Bool → Int → Prop)
    (entry : Option (Int × Orig × List Bool × Option Nat)) : Prop :=
  (entry = none → ∀ o p c, ¬Pool o p c) ∧
  (∀ (cBest : Int) (oWin : Orig) (pWin : List Bool) (gOpt : Option Nat),
    entry = some (cBest, oWin, pWin, gOpt) →
    Pool oWin pWin cBest ∧
    (∀ (o : Orig) (p : List Bool) (c : Int),
      Pool o p c →
      cBest ≤ c ∧
      ((o ≠ oWin ∨ p ≠ pWin) →
        ∃ g : Nat, gOpt = some g ∧ cBest + Int.ofNat g ≤ c)) ∧
    (∀ g : Nat,
      gOpt = some g →
      ∃ (oAlt : Orig) (pAlt : List Bool) (cAlt : Int),
        Pool oAlt pAlt cAlt ∧
        (oAlt ≠ oWin ∨ pAlt ≠ pWin) ∧
        cAlt = cBest + Int.ofNat g))

private theorem optMinOriginPathGap_disjoint_pool {Orig : Type}
    {PoolA PoolB : Orig → List Bool → Int → Prop}
    {entryA entryB : Option (Int × Orig × List Bool × Option Nat)}
    (hDisj : ∀ o p ca cb, PoolA o p ca → PoolB o p cb → False)
    (hA : GapPoolValid PoolA entryA)
    (hB : GapPoolValid PoolB entryB) :
    GapPoolValid (fun o p c => PoolA o p c ∨ PoolB o p c)
      (optMinOriginPathGap entryA entryB) := by
  cases hEa : entryA with
  | none =>
      rw [hEa] at hA
      dsimp only [optMinOriginPathGap]
      refine ⟨?_, ?_⟩
      · intro hN o p c hOr
        rcases hOr with hPa | hPb
        · exact hA.1 rfl o p c hPa
        · exact hB.1 hN o p c hPb
      · intro cBest oWin pWin gOpt hSome
        rcases hB.2 cBest oWin pWin gOpt hSome with ⟨hWinB, hAllB, hAttB⟩
        refine ⟨Or.inr hWinB, ?_, ?_⟩
        · intro o p c hOr
          rcases hOr with hPa | hPb
          · exact False.elim (hA.1 rfl o p c hPa)
          · exact hAllB o p c hPb
        · intro g hg
          rcases hAttB g hg with ⟨oAlt, pAlt, cAlt, hPb, hNe, hEq⟩
          exact ⟨oAlt, pAlt, cAlt, Or.inr hPb, hNe, hEq⟩
  | some va =>
      rcases va with ⟨ca, oa, pa, ga⟩
      cases hEb : entryB with
      | none =>
          rw [hEb] at hB
          dsimp only [optMinOriginPathGap]
          refine ⟨(by intro h; cases h), ?_⟩
          intro cBest oWin pWin gOpt hSome
          rcases hA.2 cBest oWin pWin gOpt (by rw [hEa]; exact hSome) with ⟨hWinA, hAllA, hAttA⟩
          refine ⟨Or.inl hWinA, ?_, ?_⟩
          · intro o p c hOr
            rcases hOr with hPa | hPb
            · exact hAllA o p c hPa
            · exact False.elim (hB.1 rfl o p c hPb)
          · intro g hg
            rcases hAttA g hg with ⟨oAlt, pAlt, cAlt, hPa, hNe, hEq⟩
            exact ⟨oAlt, pAlt, cAlt, Or.inl hPa, hNe, hEq⟩
      | some vb =>
          rcases vb with ⟨cb, ob, pb, gb⟩
          rcases hA.2 ca oa pa ga hEa with ⟨hWinA, hAllA, hAttA⟩
          rcases hB.2 cb ob pb gb hEb with ⟨hWinB, hAllB, hAttB⟩
          have hDiffAB : ob ≠ oa ∨ pb ≠ pa := by
            by_cases hEo : ob = oa
            · by_cases hEp : pb = pa
              · subst hEo; subst hEp
                exact False.elim (hDisj ob pb ca cb hWinA hWinB)
              · exact Or.inr hEp
            · exact Or.inl hEo
          have hDiffBA : oa ≠ ob ∨ pa ≠ pb := by
            rcases hDiffAB with h1 | h2
            · exact Or.inl h1.symm
            · exact Or.inr h2.symm
          unfold optMinOriginPathGap
          by_cases hLe : ca ≤ cb
          · simp only [hLe, ↓reduceIte]
            refine ⟨(by intro h; cases h), ?_⟩
            intro cBest oWin pWin gOpt hSome
            injection hSome with hT
            rcases Prod.mk.inj hT with ⟨hC, hT1⟩
            rcases Prod.mk.inj hT1 with ⟨hO, hT2⟩
            rcases Prod.mk.inj hT2 with ⟨hP, hG⟩
            subst hC; subst hO; subst hP; subst hG
            let dNat := (cb - ca).toNat
            have hCbEq : cb = ca + Int.ofNat dNat := by
              dsimp only [dNat]; simp only [Int.ofNat_eq_natCast]; omega
            refine ⟨Or.inl hWinA, ?_, ?_⟩
            · intro o p c hOr
              rcases hOr with hPa | hPb
              · rcases hAllA o p c hPa with ⟨hCaLe, hGapA⟩
                refine ⟨hCaLe, ?_⟩
                intro hNe
                rcases hGapA hNe with ⟨gaVal, hGaEq, hGaLe⟩
                rw [hGaEq]
                dsimp only [optNatMin]
                refine ⟨min gaVal dNat, rfl, ?_⟩
                have hMinLe : min gaVal dNat ≤ gaVal := Nat.min_le_left _ _
                have hIntLe : Int.ofNat (min gaVal dNat) ≤ Int.ofNat gaVal := Int.ofNat_le.mpr hMinLe
                omega
              · rcases hAllB o p c hPb with ⟨hCbLe, _⟩
                refine ⟨Int.le_trans hLe hCbLe, ?_⟩
                intro _
                cases ga with
                | none =>
                    dsimp only [optNatMin]
                    exact ⟨dNat, rfl, by omega⟩
                | some gaVal =>
                    dsimp only [optNatMin]
                    have hMinLe : min gaVal dNat ≤ dNat := Nat.min_le_right _ _
                    have hIntLe : Int.ofNat (min gaVal dNat) ≤ Int.ofNat dNat := Int.ofNat_le.mpr hMinLe
                    exact ⟨min gaVal dNat, rfl, by omega⟩
            · intro g hg
              cases hGa : ga with
              | none =>
                  rw [hGa] at hg
                  dsimp only [optNatMin] at hg
                  injection hg with hGEq
                  subst hGEq
                  exact ⟨ob, pb, cb, Or.inr hWinB, hDiffAB, hCbEq⟩
              | some gaVal =>
                  rw [hGa] at hg
                  dsimp only [optNatMin] at hg
                  injection hg with hGEq
                  by_cases hCmp : gaVal ≤ dNat
                  · have hMinL : min gaVal dNat = gaVal := Nat.min_eq_left hCmp
                    have hgEqGa : g = gaVal := by rw [← hGEq, hMinL]
                    subst hgEqGa
                    rcases hAttA g hGa with ⟨oAlt, pAlt, cAlt, hPa, hNe, hEq⟩
                    exact ⟨oAlt, pAlt, cAlt, Or.inl hPa, hNe, hEq⟩
                  · have hMinR : min gaVal dNat = dNat := Nat.min_eq_right (by omega)
                    have hgEqD : g = dNat := by rw [← hGEq, hMinR]
                    subst hgEqD
                    exact ⟨ob, pb, cb, Or.inr hWinB, hDiffAB, hCbEq⟩
          · simp only [hLe, ↓reduceIte]
            have hLt : cb < ca := by omega
            refine ⟨(by intro h; cases h), ?_⟩
            intro cBest oWin pWin gOpt hSome
            injection hSome with hT
            rcases Prod.mk.inj hT with ⟨hC, hT1⟩
            rcases Prod.mk.inj hT1 with ⟨hO, hT2⟩
            rcases Prod.mk.inj hT2 with ⟨hP, hG⟩
            subst hC; subst hO; subst hP; subst hG
            let dNat := (ca - cb).toNat
            have hCaEq : ca = cb + Int.ofNat dNat := by
              dsimp only [dNat]; simp only [Int.ofNat_eq_natCast]; omega
            refine ⟨Or.inr hWinB, ?_, ?_⟩
            · intro o p c hOr
              rcases hOr with hPa | hPb
              · rcases hAllA o p c hPa with ⟨hCaLe, _⟩
                refine ⟨Int.le_trans (Int.le_of_lt hLt) hCaLe, ?_⟩
                intro _
                cases gb with
                | none =>
                    dsimp only [optNatMin]
                    exact ⟨dNat, rfl, by omega⟩
                | some gbVal =>
                    dsimp only [optNatMin]
                    have hMinLe : min gbVal dNat ≤ dNat := Nat.min_le_right _ _
                    have hIntLe : Int.ofNat (min gbVal dNat) ≤ Int.ofNat dNat := Int.ofNat_le.mpr hMinLe
                    exact ⟨min gbVal dNat, rfl, by omega⟩
              · rcases hAllB o p c hPb with ⟨hCbLe, hGapB⟩
                refine ⟨hCbLe, ?_⟩
                intro hNe
                rcases hGapB hNe with ⟨gbVal, hGbEq, hGbLe⟩
                rw [hGbEq]
                dsimp only [optNatMin]
                refine ⟨min gbVal dNat, rfl, ?_⟩
                have hMinLe : min gbVal dNat ≤ gbVal := Nat.min_le_left _ _
                have hIntLe : Int.ofNat (min gbVal dNat) ≤ Int.ofNat gbVal := Int.ofNat_le.mpr hMinLe
                omega
            · intro g hg
              cases hGb : gb with
              | none =>
                  rw [hGb] at hg
                  dsimp only [optNatMin] at hg
                  injection hg with hGEq
                  subst hGEq
                  exact ⟨oa, pa, ca, Or.inl hWinA, hDiffBA, hCaEq⟩
              | some gbVal =>
                  rw [hGb] at hg
                  dsimp only [optNatMin] at hg
                  injection hg with hGEq
                  by_cases hCmp : gbVal ≤ dNat
                  · have hMinL : min gbVal dNat = gbVal := Nat.min_eq_left hCmp
                    have hgEqGb : g = gbVal := by rw [← hGEq, hMinL]
                    subst hgEqGb
                    rcases hAttB g hGb with ⟨oAlt, pAlt, cAlt, hPb, hNe, hEq⟩
                    exact ⟨oAlt, pAlt, cAlt, Or.inr hPb, hNe, hEq⟩
                  · have hMinR : min gbVal dNat = dNat := Nat.min_eq_right (by omega)
                    have hgEqD : g = dNat := by rw [← hGEq, hMinR]
                    subst hgEqD
                    exact ⟨oa, pa, ca, Or.inl hWinA, hDiffBA, hCaEq⟩

private def PathPoolAt {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initPot : Fin S → Option Int)
    (t0 steps : Nat) (dst : Fin S)
    (s0 : Fin S) (bits : List Bool) (c : Int) : Prop :=
  ∃ v0 : Int,
    initPot s0 = some v0 ∧
    bits.length = steps ∧
    trellisEndState nextSt s0 bits = dst ∧
    c = v0 + trellisPathCost nextSt branchCost t0 s0 bits

private def EdgePoolAt {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initPot : Fin S → Option Int)
    (t0 steps : Nat) (dst src : Fin S) (b : Bool)
    (s0 : Fin S) (bits : List Bool) (c : Int) : Prop :=
  nextSt src b = dst ∧
  ∃ (pPrev : List Bool) (cPrev : Int),
    bits = pPrev ++ [b] ∧
    PathPoolAt nextSt branchCost initPot t0 steps src s0 pPrev cPrev ∧
    c = cPrev + branchCost (t0 + steps) src b

private theorem trellisAcsStepGap_preserves {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initPot : Fin S → Option Int)
    (t0 steps : Nat)
    (dp : Fin S → Option (Int × Fin S × List Bool × Option Nat))
    (hInv : ∀ s : Fin S, GapPoolValid (PathPoolAt nextSt branchCost initPot t0 steps s) (dp s)) :
    ∀ dst : Fin S,
      GapPoolValid (PathPoolAt nextSt branchCost initPot t0 (steps + 1) dst)
        (trellisAcsStepGap nextSt branchCost (t0 + steps) dp dst) := by
  intro dst
  let tCur := t0 + steps
  let tryEdge (src : Fin S) (b : Bool) : Option (Int × Fin S × List Bool × Option Nat) :=
    if nextSt src b == dst then
      match dp src with
      | none => none
      | some (cPrev, orig, pPrev, gapPrev) =>
          some (cPrev + branchCost tCur src b, orig, pPrev ++ [b], gapPrev)
    else none
  have hEdgeValid : ∀ (src : Fin S) (b : Bool),
      GapPoolValid (EdgePoolAt nextSt branchCost initPot t0 steps dst src b) (tryEdge src b) := by
    intro src b
    dsimp only [tryEdge]
    by_cases hEqB : nextSt src b == dst
    · have hNextEq : nextSt src b = dst := beq_iff_eq.mp hEqB
      simp only [hEqB, ↓reduceIte]
      rcases hInv src with ⟨hNoneSrc, hSomeSrc⟩
      cases hDpSrc : dp src with
      | none =>
          refine ⟨?_, (by intro _ _ _ _ h; cases h)⟩
          intro _ o p c ⟨_, pPrev, cPrev, _, hPoolPrev, _⟩
          exact hNoneSrc hDpSrc o pPrev cPrev hPoolPrev
      | some vSrc =>
          rcases vSrc with ⟨cPrev, oWin, pPrev, gPrev⟩
          rcases hSomeSrc cPrev oWin pPrev gPrev hDpSrc with ⟨hWinPrev, hAllPrev, hAttPrev⟩
          refine ⟨(by intro h; cases h), ?_⟩
          intro cBest oW pW gO hEqSome
          injection hEqSome with hT
          rcases Prod.mk.inj hT with ⟨hC, hT1⟩
          rcases Prod.mk.inj hT1 with ⟨hO, hT2⟩
          rcases Prod.mk.inj hT2 with ⟨hP, hG⟩
          subst hC; subst hO; subst hP; subst hG
          refine ⟨⟨hNextEq, pPrev, cPrev, rfl, hWinPrev, rfl⟩, ?_, ?_⟩
          · intro o p c ⟨_, p0, c0, hpEq, hPool0, hcEq⟩
            rcases hAllPrev o p0 c0 hPool0 with ⟨hLe0, hGap0⟩
            dsimp only [tCur] at hcEq ⊢
            refine ⟨by omega, ?_⟩
            intro hNeExt
            have hNe0 : o ≠ oWin ∨ p0 ≠ pPrev := by
              rcases hNeExt with hNo | hNp
              · exact Or.inl hNo
              · exact Or.inr (fun hEqP => hNp (by rw [hpEq, hEqP]))
            rcases hGap0 hNe0 with ⟨gVal, hgEq, hgLe⟩
            exact ⟨gVal, hgEq, by omega⟩
          · intro g hg
            rcases hAttPrev g hg with ⟨oAlt, pAlt, cAlt, hPoolAlt, hNeAlt, hEqAlt⟩
            refine ⟨oAlt, pAlt ++ [b], cAlt + branchCost tCur src b,
              ⟨hNextEq, pAlt, cAlt, rfl, hPoolAlt, rfl⟩, ?_, by omega⟩
            rcases hNeAlt with hNo | hNp
            · exact Or.inl hNo
            · exact Or.inr (fun hEqApp => hNp (gap_list_snoc_inj hEqApp).1)
    · simp only [hEqB, Bool.false_eq_true, ↓reduceIte]
      refine ⟨?_, (by intro _ _ _ _ h; cases h)⟩
      intro _ o p c ⟨hNextEq, _⟩
      have : (nextSt src b == dst) = true := beq_iff_eq.mpr hNextEq
      exact hEqB this
  have hEdgeDisj : ∀ (src1 : Fin S) (b1 : Bool) (src2 : Fin S) (b2 : Bool),
      (src1 ≠ src2 ∨ b1 ≠ b2) →
      ∀ o p c1 c2,
        EdgePoolAt nextSt branchCost initPot t0 steps dst src1 b1 o p c1 →
        EdgePoolAt nextSt branchCost initPot t0 steps dst src2 b2 o p c2 →
        False := by
    intro src1 b1 src2 b2 hNeEdge o p c1 c2 hE1 hE2
    rcases hE1 with ⟨_, p1, _, hp1, hPool1, _⟩
    rcases hE2 with ⟨_, p2, _, hp2, hPool2, _⟩
    rw [hp1] at hp2
    rcases gap_list_snoc_inj hp2.symm with ⟨hPEq, hBEq⟩
    subst hPEq; subst hBEq
    rcases hPool1 with ⟨_, _, _, hEnd1, _⟩
    rcases hPool2 with ⟨_, _, _, hEnd2, _⟩
    have hSrcEq : src1 = src2 := hEnd1.symm.trans hEnd2
    rcases hNeEdge with hNs | hNb
    · exact hNs hSrcEq
    · exact hNb rfl
  let stepFold (best : Option (Int × Fin S × List Bool × Option Nat)) (src : Fin S) :=
    optMinOriginPathGap (optMinOriginPathGap best (tryEdge src false)) (tryEdge src true)
  have hFoldPool : ∀ (srcs : List (Fin S)) (visited : List (Fin S))
      (acc : Option (Int × Fin S × List Bool × Option Nat)),
      srcs.Nodup →
      (∀ x ∈ srcs, x ∉ visited) →
      GapPoolValid
        (fun o p c => ∃ s ∈ visited, ∃ b : Bool,
          EdgePoolAt nextSt branchCost initPot t0 steps dst s b o p c)
        acc →
      GapPoolValid
        (fun o p c => ∃ s ∈ visited ++ srcs, ∃ b : Bool,
          EdgePoolAt nextSt branchCost initPot t0 steps dst s b o p c)
        (srcs.foldl stepFold acc) := by
    intro srcs
    induction srcs with
    | nil =>
        intro visited acc _ _ hAcc
        simpa using hAcc
    | cons src rest ih =>
        intro visited acc hNd hDisjVis hAcc
        rw [List.nodup_cons] at hNd
        have hSrcNotVis : src ∉ visited := hDisjVis src List.mem_cons_self
        have hAccF := optMinOriginPathGap_disjoint_pool
          (by
            intro o p ca cb ⟨sV, hsV, bV, hEV⟩ hEF
            have hNeS : sV ≠ src := fun hEq => hSrcNotVis (hEq ▸ hsV)
            exact hEdgeDisj sV bV src false (Or.inl hNeS) o p ca cb hEV hEF)
          hAcc (hEdgeValid src false)
        have hAccFT := optMinOriginPathGap_disjoint_pool
          (by
            intro o p ca cb hPrev hET
            rcases hPrev with ⟨sV, hsV, bV, hEV⟩ | hEF
            · have hNeS : sV ≠ src := fun hEq => hSrcNotVis (hEq ▸ hsV)
              exact hEdgeDisj sV bV src true (Or.inl hNeS) o p ca cb hEV hET
            · exact hEdgeDisj src false src true (Or.inr (by decide)) o p ca cb hEF hET)
          hAccF (hEdgeValid src true)
        -- Equivalently rewrite pool predicate of `hAccFT` to `s ∈ visited ++ [src]`
        have hEquivPool : ∀ (Pool1 Pool2 : Fin S → List Bool → Int → Prop)
            (e : Option (Int × Fin S × List Bool × Option Nat)),
            (∀ o p c, Pool1 o p c ↔ Pool2 o p c) →
            GapPoolValid Pool1 e → GapPoolValid Pool2 e := by
          intro P1 P2 e hIff ⟨hN1, hS1⟩
          refine ⟨fun hN o p c hP2 => hN1 hN o p c ((hIff o p c).mpr hP2), ?_⟩
          intro cB oW pW gO hSm
          rcases hS1 cB oW pW gO hSm with ⟨hW, hAll, hAtt⟩
          refine ⟨(hIff oW pW cB).mp hW, ?_, ?_⟩
          · intro o p c hP2
            exact hAll o p c ((hIff o p c).mpr hP2)
          · intro g hg
            rcases hAtt g hg with ⟨oA, pA, cA, hPA, hNe, hEq⟩
            exact ⟨oA, pA, cA, (hIff oA pA cA).mp hPA, hNe, hEq⟩
        have hAccNext : GapPoolValid
            (fun o p c => ∃ s ∈ visited ++ [src], ∃ b : Bool,
              EdgePoolAt nextSt branchCost initPot t0 steps dst s b o p c)
            (stepFold acc src) := by
          apply hEquivPool _ _ _ _ hAccFT
          intro o p c
          constructor
          · rintro ((⟨s, hs, b, hE⟩ | hEF) | hET)
            · exact ⟨s, List.mem_append_left [src] hs, b, hE⟩
            · exact ⟨src, List.mem_append_right visited (@List.mem_singleton_self _ src), false, hEF⟩
            · exact ⟨src, List.mem_append_right visited (@List.mem_singleton_self _ src), true, hET⟩
          · rintro ⟨s, hs, b, hE⟩
            rcases List.mem_append.mp hs with hsV | hsS
            · exact Or.inl (Or.inl ⟨s, hsV, b, hE⟩)
            · rcases List.mem_singleton.mp hsS with rfl
              cases b with
              | false => exact Or.inl (Or.inr hE)
              | true => exact Or.inr hE
        have hDisjRest : ∀ x ∈ rest, x ∉ visited ++ [src] := by
          intro x hx hIn
          rcases List.mem_append.mp hIn with hxV | hxS
          · exact hDisjVis x (List.mem_cons_of_mem src hx) hxV
          · rcases List.mem_singleton.mp hxS with rfl
            exact hNd.1 hx
        simp only [List.foldl_cons]
        have hRec := ih (visited ++ [src]) (stepFold acc src) hNd.2 hDisjRest hAccNext
        simpa only [List.append_assoc, List.singleton_append] using hRec
  have hEmpty : GapPoolValid
      (fun o p c => ∃ s ∈ ([] : List (Fin S)), ∃ b : Bool,
        EdgePoolAt nextSt branchCost initPot t0 steps dst s b o p c)
      none := by
    refine ⟨?_, (by intro _ _ _ _ h; cases h)⟩
    intro _ _ _ _ ⟨_, hs, _⟩
    nomatch hs
  have hAllEdges := hFoldPool (List.finRange S) [] none (List.nodup_finRange S)
    (fun _ _ h => nomatch h) hEmpty
  simp only [List.nil_append] at hAllEdges
  -- Bijection between union of all `EdgePoolAt` and `PathPoolAt ... (steps + 1) dst`
  have hPoolIff : ∀ o p c,
      (∃ s ∈ List.finRange S, ∃ b : Bool,
        EdgePoolAt nextSt branchCost initPot t0 steps dst s b o p c) ↔
      PathPoolAt nextSt branchCost initPot t0 (steps + 1) dst o p c := by
    intro o p c
    constructor
    · rintro ⟨src, _, b, hNextEq, pPrev, cPrev, rfl, ⟨v0, hInit0, hLenPrev, hEndPrev, rfl⟩, rfl⟩
      refine ⟨v0, hInit0, by simp [hLenPrev], ?_, ?_⟩
      · rw [gap_trellisEndState_append, hEndPrev]; exact hNextEq
      · rw [gap_trellisPathCost_append, hLenPrev, hEndPrev]
        dsimp only [trellisPathCost, tCur]
        omega
    · rintro ⟨v0, hInit0, hLen1, hEnd1, hc1⟩
      rcases gap_list_snoc_bool hLen1 with ⟨pPrev, bLast, rfl, hLenPrev⟩
      let src := trellisEndState nextSt o pPrev
      have hNextEq : nextSt src bLast = dst := by
        rw [gap_trellisEndState_append] at hEnd1
        exact hEnd1
      refine ⟨src, List.mem_finRange src, bLast, hNextEq, pPrev,
        v0 + trellisPathCost nextSt branchCost t0 o pPrev, rfl,
        ⟨v0, hInit0, hLenPrev, rfl, rfl⟩, ?_⟩
      rw [gap_trellisPathCost_append, hLenPrev] at hc1
      dsimp only [trellisPathCost, src, tCur] at hc1 ⊢
      omega
  rcases hAllEdges with ⟨hN, hS⟩
  unfold trellisAcsStepGap
  refine ⟨fun hNone o p c hP => hN hNone o p c ((hPoolIff o p c).mpr hP), ?_⟩
  intro cB oW pW gO hSm
  rcases hS cB oW pW gO hSm with ⟨hW, hAll, hAtt⟩
  refine ⟨(hPoolIff oW pW cB).mp hW, ?_, ?_⟩
  · intro o p c hP
    exact hAll o p c ((hPoolIff o p c).mpr hP)
  · intro g hg
    rcases hAtt g hg with ⟨oA, pA, cA, hPA, hNe, hEq⟩
    exact ⟨oA, pA, cA, (hPoolIff oA pA cA).mp hPA, hNe, hEq⟩

private theorem trellisAcsRunGap_preserves {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initPot : Fin S → Option Int) :
    ∀ (steps rem t0 : Nat) (dp : Fin S → Option (Int × Fin S × List Bool × Option Nat)),
      (∀ s : Fin S, GapPoolValid (PathPoolAt nextSt branchCost initPot t0 steps s) (dp s)) →
      ∀ dst : Fin S,
        GapPoolValid (PathPoolAt nextSt branchCost initPot t0 (steps + rem) dst)
          (trellisAcsRunGap nextSt branchCost (t0 + steps) rem dp dst)
  | steps, 0, t0, dp, hInv, dst => by
      simp only [Nat.add_zero, trellisAcsRunGap]
      exact hInv dst
  | steps, rem + 1, t0, dp, hInv, dst => by
      simp only [trellisAcsRunGap]
      have hNext := trellisAcsStepGap_preserves nextSt branchCost initPot t0 steps dp hInv
      have hRec := trellisAcsRunGap_preserves nextSt branchCost initPot (steps + 1) rem t0
        (trellisAcsStepGap nextSt branchCost (t0 + steps) dp) hNext dst
      have hT : t0 + (steps + 1) = (t0 + steps) + 1 := by omega
      have hS : (steps + 1) + rem = steps + (rem + 1) := by omega
      rw [hT, hS] at hRec
      exact hRec

private theorem trellisAcsRunGap_from_init {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (initPot : Fin S → Option Int)
    (t0 steps : Nat) (dst : Fin S) :
    GapPoolValid (PathPoolAt nextSt branchCost initPot t0 steps dst)
      (trellisAcsRunGap nextSt branchCost t0 steps
        (fun s => Option.map (fun v0 => (v0, s, [], none)) (initPot s)) dst) := by
  have hBase : ∀ s : Fin S,
      GapPoolValid (PathPoolAt nextSt branchCost initPot t0 0 s)
        (Option.map (fun v0 => (v0, s, [], none)) (initPot s)) := by
    intro s
    cases hInit : initPot s with
    | none =>
        dsimp only [Option.map]
        refine ⟨?_, (by intro _ _ _ _ h; cases h)⟩
        intro _ s0 bits _ ⟨v0, hv0, hLen, hEnd, _⟩
        cases bits with
        | nil =>
            dsimp only [trellisEndState] at hEnd
            subst hEnd
            rw [hInit] at hv0; cases hv0
        | cons _ _ => nomatch hLen
    | some vS =>
        dsimp only [Option.map]
        refine ⟨(by intro h; cases h), ?_⟩
        intro cB oW pW gO hSm
        injection hSm with hT
        rcases Prod.mk.inj hT with ⟨hC, hT1⟩
        rcases Prod.mk.inj hT1 with ⟨hO, hT2⟩
        rcases Prod.mk.inj hT2 with ⟨hP, hG⟩
        subst hC; subst hO; subst hP; subst hG
        refine ⟨⟨vS, hInit, rfl, rfl, by simp [trellisPathCost]⟩, ?_, by intro _ h; cases h⟩
        intro s0 bits c ⟨v0, hv0, hLen, hEnd, hcEq⟩
        cases bits with
        | cons _ _ => nomatch hLen
        | nil =>
            dsimp only [trellisEndState, trellisPathCost] at hEnd hcEq
            subst hEnd
            rw [hInit] at hv0
            injection hv0 with hvEq
            subst hvEq
            refine ⟨by omega, ?_⟩
            intro hNe
            rcases hNe with h1 | h2
            · exact False.elim (h1 rfl)
            · exact False.elim (h2 rfl)
  have hRun := trellisAcsRunGap_preserves nextSt branchCost initPot 0 steps t0
    (fun s => Option.map (fun v0 => (v0, s, [], none)) (initPot s)) hBase dst
  simpa only [Nat.zero_add, Nat.add_zero] using hRun

private theorem wavaStateDiagLbGap_sound {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (pot : Fin S → Int) (u : Fin S)
    (bits : List Bool) (hLen : bits.length = T)
    (hClosed : trellisEndState nextSt u bits = u) :
    ∃ lb : Int,
      wavaStateDiagLbGap pot (wavaPassRunGap nextSt branchCost T pot) u = some lb ∧
      lb ≤ trellisPathCost nextSt branchCost 0 u bits := by
  have hValid := trellisAcsRunGap_from_init nextSt branchCost (fun s => some (pot s)) 0 T u
  dsimp only [Option.map] at hValid
  have hInPool : PathPoolAt nextSt branchCost (fun s => some (pot s)) 0 T u
      u bits (pot u + trellisPathCost nextSt branchCost 0 u bits) :=
    ⟨pot u, rfl, hLen, hClosed, rfl⟩
  unfold wavaStateDiagLbGap wavaPassRunGap
  cases hDp : trellisAcsRunGap nextSt branchCost 0 T (fun s => some (pot s, s, [], none)) u with
  | none =>
      exact False.elim (hValid.1 hDp u bits _ hInPool)
  | some entry =>
      rcases entry with ⟨cBest, orig, pBest, gapOpt⟩
      rcases hValid.2 cBest orig pBest gapOpt hDp with ⟨_, hAll, _⟩
      rcases hAll u bits (pot u + trellisPathCost nextSt branchCost 0 u bits) hInPool with ⟨hLe, hGap⟩
      by_cases hOrig : orig == u
      · simp only [hOrig, ↓reduceIte]
        exact ⟨cBest - pot u, rfl, by omega⟩
      · simp only [hOrig, Bool.false_eq_true, ↓reduceIte]
        have hNeU : u ≠ orig := fun hEq => by
          have : (orig == u) = true := beq_iff_eq.mpr hEq.symm
          exact hOrig this
        rcases hGap (Or.inl hNeU) with ⟨g, hgEq, hgLe⟩
        rw [hgEq]
        exact ⟨cBest - pot u + Int.ofNat g, rfl, by omega⟩

private theorem wavaMultiPassDiagLbGap_sound {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (pot0 : Fin S → Int) (morePots : List (Fin S → Int))
    (u : Fin S) (bits : List Bool) (hLen : bits.length = T)
    (hClosed : trellisEndState nextSt u bits = u) :
    ∃ lbEnv : Int,
      wavaMultiPassDiagLbGap nextSt branchCost T pot0 morePots u = some lbEnv ∧
      lbEnv ≤ trellisPathCost nextSt branchCost 0 u bits := by
  unfold wavaMultiPassDiagLbGap
  have hFold : ∀ (ps : List (Fin S → Int)) (acc : Option Int),
      (∃ lb : Int, acc = some lb ∧ lb ≤ trellisPathCost nextSt branchCost 0 u bits) →
      ∃ lbEnd : Int,
        ps.foldl (fun a pot =>
          wavaDiagLbMax a (wavaStateDiagLbGap pot (wavaPassRunGap nextSt branchCost T pot) u)) acc =
          some lbEnd ∧
        lbEnd ≤ trellisPathCost nextSt branchCost 0 u bits := by
    intro ps
    induction ps with
    | nil => intro acc hAcc; exact hAcc
    | cons pot rest ih =>
        intro acc ⟨lbA, hAccEq, hLbALe⟩
        rcases wavaStateDiagLbGap_sound nextSt branchCost T pot u bits hLen hClosed with ⟨lbP, hPEq, hLbPLe⟩
        simp only [List.foldl_cons, hAccEq, hPEq, wavaDiagLbMax]
        apply ih (some (max lbA lbP))
        refine ⟨max lbA lbP, rfl, ?_⟩
        by_cases hCmp : lbA ≤ lbP
        · have : max lbA lbP = lbP := Int.max_eq_right hCmp
          rw [this]; exact hLbPLe
        · have : max lbA lbP = lbA := Int.max_eq_left (by omega)
          rw [this]; exact hLbALe
  exact hFold morePots _ (wavaStateDiagLbGap_sound nextSt branchCost T pot0 u bits hLen hClosed)

private theorem wavaGapCertifiesUniqueCircularMl_sound {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (potStar pot0 : Fin S → Int)
    (morePots : List (Fin S → Int))
    (sStar : Fin S) (pStar : List Bool) (cStar : Int)
    (hCert : wavaGapCertifiesUniqueCircularMl nextSt branchCost T potStar pot0 morePots sStar pStar cStar = true) :
    pStar.length = T ∧
    trellisEndState nextSt sStar pStar = sStar ∧
    trellisPathCost nextSt branchCost 0 sStar pStar = cStar ∧
    ∀ (u : Fin S) (bits : List Bool),
      bits.length = T →
      trellisEndState nextSt u bits = u →
      (u ≠ sStar ∨ bits ≠ pStar) →
      cStar < trellisPathCost nextSt branchCost 0 u bits := by
  unfold wavaGapCertifiesUniqueCircularMl at hCert
  rcases Bool.and_eq_true_iff.mp hCert with ⟨hSame, hOthers⟩
  unfold wavaSameStateUniqueGap at hSame
  have hValidStar := trellisAcsRunGap_from_init nextSt branchCost (fun s => some (potStar s)) 0 T sStar
  dsimp only [Option.map] at hValidStar
  unfold wavaPassRunGap at hSame
  cases hDpStar : trellisAcsRunGap nextSt branchCost 0 T (fun s => some (potStar s, s, [], none)) sStar with
  | none => rw [hDpStar] at hSame; cases hSame
  | some entryS =>
      rcases entryS with ⟨cBest, orig, pBest, gapOpt⟩
      rw [hDpStar] at hSame
      cases gapOpt with
      | none => cases hSame
      | some gStar =>
          dsimp only at hSame
          rcases Bool.and_eq_true_iff.mp hSame with ⟨hSame12, hGPosB⟩
          rcases Bool.and_eq_true_iff.mp hSame12 with ⟨hSame1, hCostEqB⟩
          rcases Bool.and_eq_true_iff.mp hSame1 with ⟨hOrigEqB, hPathEqB⟩
          have hOrigEq : orig = sStar := beq_iff_eq.mp hOrigEqB
          have hPathEq : pBest = pStar := beq_iff_eq.mp hPathEqB
          have hCostEq : cBest - potStar sStar = cStar := of_decide_eq_true hCostEqB
          have hGPos : 0 < gStar := of_decide_eq_true hGPosB
          subst hOrigEq; subst hPathEq
          rcases hValidStar.2 cBest orig pBest (some gStar) hDpStar with ⟨⟨vWin, hvWin, hLenStar, hEndStar, hcBestEq⟩, hAllStar, _⟩
          injection hvWin with hvEq
          subst hvEq
          have hcStarVal : trellisPathCost nextSt branchCost 0 orig pBest = cStar := by omega
          refine ⟨hLenStar, hEndStar, hcStarVal, ?_⟩
          intro u bits hLenU hClosedU hDiff
          by_cases hu : u = orig
          · subst hu
            have hNeBits : bits ≠ pBest := by
              rcases hDiff with h1 | h2
              · exact False.elim (h1 rfl)
              · exact h2
            have hInPoolU : PathPoolAt nextSt branchCost (fun s => some (potStar s)) 0 T u
                u bits (potStar u + trellisPathCost nextSt branchCost 0 u bits) :=
              ⟨potStar u, rfl, hLenU, hClosedU, rfl⟩
            rcases (hAllStar u bits _ hInPoolU).2 (Or.inr hNeBits) with ⟨g2, hg2Eq, hg2Le⟩
            injection hg2Eq with hgEq
            subst hgEq
            simp only [Int.ofNat_eq_natCast] at hg2Le
            omega
          · have hAllFn := List.all_eq_true.mp hOthers u (List.mem_finRange u)
            have hBeqF : (u == orig) = false := beq_eq_false_iff_ne.mpr hu
            rw [hBeqF] at hAllFn
            simp only [Bool.false_eq_true, ↓reduceIte] at hAllFn
            rcases wavaMultiPassDiagLbGap_sound nextSt branchCost T pot0 morePots u bits hLenU hClosedU
              with ⟨lbU, hLbUEq, hLbULe⟩
            rw [hLbUEq] at hAllFn
            dsimp only [wavaDiagLbExceeds] at hAllFn
            have hLtLb : cStar < lbU := of_decide_eq_true hAllFn
            omega

/-! ### Theorem 66 (`wava_second_path_gap_ml`) -/

theorem wava_second_path_gap_ml :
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
       wavaPostPassCertified m branchCost T pass0Norm topDis pass1End topSEnd true = true)) := by
  refine ⟨?_, ?_, ?_, ?_⟩
  · -- Clause 1: Commutation with `trellisAcsRunTie`, `trellisAcsRun`, `wavaPassRunTie`, `trellisSingleSourceRunTie`
    intro S nextSt branchCost T dp0 pot sStart dst
    have hTie := gapEntryToTie_run nextSt branchCost T 0 dp0 dst
    have hDrop : dropAcsGap (trellisAcsRunGap nextSt branchCost 0 T dp0 dst) =
        trellisAcsRun nextSt branchCost 0 T (fun s => dropAcsGap (dp0 s)) dst := by
      rw [dropAcsGap_eq_dropAcsTie, hTie, (wava_fixed_point_sound).1]
      have hFn : (fun s => dropAcsTie (gapEntryToTie (dp0 s))) = (fun s => dropAcsGap (dp0 s)) :=
        funext (fun s => (dropAcsGap_eq_dropAcsTie (dp0 s)).symm)
      rw [hFn]
    have hWava : gapEntryToTie (wavaPassRunGap nextSt branchCost T pot dst) =
        wavaPassRunTie nextSt branchCost T pot dst := by
      unfold wavaPassRunGap wavaPassRunTie
      rw [gapEntryToTie_run]
      rfl
    have hSing : gapEntryToTie (trellisSingleSourceRunGap nextSt branchCost T sStart dst) =
        trellisSingleSourceRunTie nextSt branchCost T sStart dst := by
      unfold trellisSingleSourceRunGap trellisSingleSourceRunTie
      rw [gapEntryToTie_run]
      have hInit : (fun s : Fin S =>
          gapEntryToTie (if s == sStart then some (0, s, [], (none : Option Nat)) else none)) =
          (fun s : Fin S => if s == sStart then some (0, s, [], false) else none) := by
        funext s
        by_cases hs : s == sStart <;> simp [hs, gapEntryToTie]
      rw [hInit]
    exact ⟨hTie, hDrop, hWava, hSing⟩
  · -- Clause 2: Path-distinct `1T`-pass WAVA second-path gap invariant & attainment
    intro S nextSt branchCost t0 steps initPot dst
    dsimp only
    rcases trellisAcsRunGap_from_init nextSt branchCost initPot t0 steps dst with ⟨hNone, hSome⟩
    refine ⟨?_, ?_⟩
    · intro hDpNone s0 v0 bits hv0 hLen hEnd
      exact hNone hDpNone s0 bits (v0 + trellisPathCost nextSt branchCost t0 s0 bits)
        ⟨v0, hv0, hLen, hEnd, rfl⟩
    · intro cBest winOrig pBest gapOpt hDpSome
      rcases hSome cBest winOrig pBest gapOpt hDpSome with ⟨hWinPool, hAllPool, hAttPool⟩
      refine ⟨hWinPool, ?_, ?_⟩
      · intro s0 v0 bits hv0 hLen hEnd
        exact hAllPool s0 bits (v0 + trellisPathCost nextSt branchCost t0 s0 bits)
          ⟨v0, hv0, hLen, hEnd, rfl⟩
      · intro g hg
        rcases hAttPool g hg with ⟨sAlt, pAlt, cAlt, ⟨vAlt, hvAlt, hLenAlt, hEndAlt, hcAlt⟩, hNe, hEqC⟩
        exact ⟨sAlt, vAlt, pAlt, hvAlt, hLenAlt, hEndAlt, hNe, by omega⟩
  · -- Clause 3: Per-state forced-start diagonal lower bound & multi-pass envelope
    intro S nextSt branchCost T pot0 morePots u bits hLen hClosed
    exact ⟨wavaStateDiagLbGap_sound nextSt branchCost T pot0 u bits hLen hClosed,
           wavaMultiPassDiagLbGap_sound nextSt branchCost T pot0 morePots u bits hLen hClosed⟩
  · -- Clause 4: Global Circular-ML Optimality Certificate & Native `stmt_52` Bridge
    refine ⟨@wavaGapCertifiesUniqueCircularMl_sound, ?_⟩
    intro m branchCost T potStar pot0 morePots pass0Norm pass1End topSEnd topBits topDis hm hCert
    rcases wavaGapCertifiesUniqueCircularMl_sound (convNextFin m) branchCost T potStar pot0 morePots
      topSEnd topBits topDis hCert with ⟨hTopLen, hTopEnd, hTopCost, hStrictMl⟩
    have hNatSpec := ((wava_fixed_point_sound).2.2.2 m branchCost T hm).1
    have hSingSpec := (wava_fixed_point_sound).2.1 (convNextFin m) branchCost T
    -- Analyze `convNativeForwardWin m branchCost T topSEnd` at `topSEnd`
    have hTopFwdSpec := hNatSpec topSEnd topSEnd
    dsimp only at hTopFwdSpec
    rcases hFwdTop : convNativeForwardWin m branchCost T topSEnd with ⟨endTop, winTop⟩
    rw [hFwdTop] at hTopFwdSpec
    rcases hTbTop : convNativeTraceback m winTop topSEnd with ⟨origTb, bitsTb, tieTb⟩
    rw [hTbTop] at hTopFwdSpec
    dsimp only at hTopFwdSpec
    have hTopSame :
        (match endTop topSEnd with
         | some cTop => decide (cTop = topDis) && tieTb
         | none => false) = false ∧
        (match endTop topSEnd with
         | some cTop => decide (cTop < topDis)
         | none => false) = false := by
      cases hEndTop : endTop topSEnd with
      | none => simp
      | some cTop =>
          have hSingEq := (hTopFwdSpec.2.2 cTop hEndTop).2
          rcases hSingSpec topSEnd topSEnd cTop topSEnd bitsTb tieTb hSingEq with
            ⟨_, hTbLen, hTbEnd, hcTopVal, hOptTop, _, hTieIff⟩
          have hcTopLe : cTop ≤ topDis := by
            rw [← hTopCost]
            exact hOptTop topBits hTopLen hTopEnd
          have hBitsEq : bitsTb = topBits := by
            by_cases hEqB : bitsTb = topBits
            · exact hEqB
            · have hGt := hStrictMl topSEnd bitsTb hTbLen hTbEnd (Or.inr hEqB)
              omega
          subst hBitsEq
          have hcTopEq : cTop = topDis := by rw [hcTopVal, hTopCost]
          subst hcTopEq
          have hTieF : tieTb = false := by
            cases hT : tieTb with
            | false => rfl
            | true =>
                rcases hTieIff.mp hT with ⟨pTwin, hTwinLen, hTwinEnd, hTwinNe, hTwinCost⟩
                have hGt := hStrictMl topSEnd pTwin hTwinLen hTwinEnd (Or.inr hTwinNe)
                omega
          simp [hTieF]
    have hOtherGt : ∀ sOther : Fin (2 ^ m),
        sOther ≠ topSEnd →
        ∀ cO : Int, (convNativeForwardWin m branchCost T sOther).1 sOther = some cO →
        topDis < cO := by
      intro sOther hNeS cO hEndO
      have hOFwd := hNatSpec sOther sOther
      dsimp only at hOFwd
      rcases hFwdO : convNativeForwardWin m branchCost T sOther with ⟨endO, winO⟩
      rw [hFwdO] at hOFwd hEndO
      rcases hTbO : convNativeTraceback m winO sOther with ⟨oO, bO, tO⟩
      rw [hTbO] at hOFwd
      dsimp only at hOFwd hEndO
      have hSingO := (hOFwd.2.2 cO hEndO).2
      rcases hSingSpec sOther sOther cO sOther bO tO hSingO with
        ⟨_, hbOLen, hbOEnd, hcOVal, _, _, _⟩
      have hGt := hStrictMl sOther bO hbOLen hbOEnd (Or.inl hNeS)
      omega
    have hAnyPredFalse : ∀ (pred : Int → Bool),
        (∀ cO : Int, topDis < cO → pred cO = false) →
        (List.finRange (2 ^ m)).any (fun sOther =>
          if sOther == topSEnd then false
          else if decide (pass0Norm + pass1End sOther ≤ topDis) then
            match (convNativeForwardWin m branchCost T sOther).1 sOther with
            | some cO => pred cO
            | none => false
          else false) = false := by
      intro pred hPred
      cases hAny : (List.finRange (2 ^ m)).any (fun sOther =>
          if sOther == topSEnd then false
          else if decide (pass0Norm + pass1End sOther ≤ topDis) then
            match (convNativeForwardWin m branchCost T sOther).1 sOther with
            | some cO => pred cO
            | none => false
          else false) with
      | false => rfl
      | true =>
          rcases List.any_eq_true.mp hAny with ⟨sOther, _, hsT⟩
          by_cases hsEq : sOther == topSEnd
          · simp [hsEq] at hsT
          · have hNeS : sOther ≠ topSEnd := fun h => hsEq (beq_iff_eq.mpr h)
            simp only [hsEq, Bool.false_eq_true, ↓reduceIte] at hsT
            by_cases hGd : decide (pass0Norm + pass1End sOther ≤ topDis) = true
            · simp only [hGd, ↓reduceIte] at hsT
              cases hFO : convNativeForwardWin m branchCost T sOther with
              | mk endO winO =>
                  have hEndFn : (convNativeForwardWin m branchCost T sOther).1 = endO := by rw [hFO]
                  rw [hFO] at hsT
                  dsimp only at hsT
                  cases hEO : endO sOther with
                  | none => rw [hEO] at hsT; cases hsT
                  | some cO =>
                      rw [hEO] at hsT
                      dsimp only at hsT
                      have hGt := hOtherGt sOther hNeS cO (by rw [hEndFn]; exact hEO)
                      rw [hPred cO hGt] at hsT
                      cases hsT
            · simp [hGd] at hsT
    have hDetFalse : wavaDetectCircularTie m branchCost T pass0Norm topDis pass1End topSEnd = false := by
      unfold wavaDetectCircularTie
      rw [hFwdTop]
      dsimp only
      rw [hTbTop]
      dsimp only
      have hS1 := hTopSame.1
      have hEqF : ∀ (f : Fin (2 ^ m) → Bool),
          (∀ sOther : Fin (2 ^ m), f sOther =
            if sOther == topSEnd then false
            else if decide (pass0Norm + pass1End sOther ≤ topDis) then
              match (convNativeForwardWin m branchCost T sOther).1 sOther with
              | some cO => decide (cO = topDis)
              | none => false
            else false) →
          (List.finRange (2 ^ m)).any f = false := by
        intro f hf
        have hFun : f = fun sOther =>
            if sOther == topSEnd then false
            else if decide (pass0Norm + pass1End sOther ≤ topDis) then
              match (convNativeForwardWin m branchCost T sOther).1 sOther with
              | some cO => decide (cO = topDis)
              | none => false
            else false := funext hf
        rw [hFun]
        exact hAnyPredFalse (fun cO => decide (cO = topDis)) (fun _ hGt => decide_eq_false (by omega))
      cases hET : endTop topSEnd with
      | none =>
          dsimp only
          exact hEqF _ (fun _ => rfl)
      | some cTop =>
          rw [hET] at hS1
          dsimp only at hS1 ⊢
          simp only [hS1, Bool.false_eq_true, ↓reduceIte]
          exact hEqF _ (fun _ => rfl)
    have hPostTrue : wavaPostPassCertified m branchCost T pass0Norm topDis pass1End topSEnd true = true := by
      unfold wavaPostPassCertified
      rw [hFwdTop, hDetFalse]
      dsimp only
      simp only [Bool.and_eq_true, Bool.not_eq_true']
      refine ⟨⟨⟨trivial, hTopSame.2⟩, ?_⟩, trivial⟩
      have hLtF : ∀ (f : Fin (2 ^ m) → Bool),
          (∀ sOther : Fin (2 ^ m), f sOther =
            if sOther == topSEnd then false
            else if decide (pass0Norm + pass1End sOther ≤ topDis) then
              match (convNativeForwardWin m branchCost T sOther).1 sOther with
              | some cO => decide (cO < topDis)
              | none => false
            else false) →
          (List.finRange (2 ^ m)).any f = false := by
        intro f hf
        have hFun : f = fun sOther =>
            if sOther == topSEnd then false
            else if decide (pass0Norm + pass1End sOther ≤ topDis) then
              match (convNativeForwardWin m branchCost T sOther).1 sOther with
              | some cO => decide (cO < topDis)
              | none => false
            else false := funext hf
        rw [hFun]
        exact hAnyPredFalse (fun cO => decide (cO < topDis)) (fun _ hGt => decide_eq_false (by omega))
      exact hLtF _ (fun _ => rfl)
    exact ⟨hDetFalse, hPostTrue⟩

end BobcatBounds
