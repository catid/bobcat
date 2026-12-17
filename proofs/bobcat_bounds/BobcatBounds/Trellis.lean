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

private theorem cert_pocsag32_edges :
    syndromeCutSectionEdges kPocsag32PermutedCols = 14972 :=
  @Eq.refl Nat 14972

private theorem cert_bt15_edges :
    syndromeCutSectionEdges kBt15PermutedCols = 220 :=
  @Eq.refl Nat 220

/-- Enumerate all `2^m` binary bitlists of exact length `m`. -/
private def allBoolLists : Nat → List (List Bool)
  | 0 => [[]]
  | m + 1 =>
      (allBoolLists m).map (false :: ·) ++
      (allBoolLists m).map (true :: ·)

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
    3. `gf2InSpan cols s` decides exact `GF(2)` column-span membership, `gf2BasisOfCols cols` is
       `GF(2)`-linearly independent of rank `gf2RankCols cols`, and the pinned `Section 3.3`
       permuted column orders achieve exact section edge totals `14,972` (`POCSAG32`) and `220`
       (`BT15`). -/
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
    syndromeCutSectionEdges kPocsag32PermutedCols = 14972 ∧
    syndromeCutSectionEdges kBt15PermutedCols = 220 := by
  have hCutIff : ∀ bits : List Bool,
      syndromeCutPathCheck [] cols 0 bits = true ↔
        (bits.length = cols.length ∧ directColsSyndrome cols bits = 0) :=
    fun bits => syndromeCutPathCheck_iff cols [] 0 bits (inColSpan_zero [])
  -- Non-empty finite valid path list via filter over allBoolLists cols.length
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
          cert_pocsag32_edges, cert_bt15_edges⟩
  · intro bits hLen hSyn0
    apply hBestLe bits
    dsimp only [validPaths]
    rw [List.mem_filter]
    exact ⟨(allBoolLists_mem_iff cols.length bits).mpr hLen, (hCutIff bits).mpr ⟨hLen, hSyn0⟩⟩
  · intro coeff hLen hSyn0
    rcases gf2BasisOfCols_spec cols with ⟨ps, hEch, _⟩
    unfold gf2RankCols at hLen
    exact echelon_indep hEch coeff hLen (fun q _ => by rw [hSyn0, Nat.zero_testBit])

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

/-- Theorem 50 (`viterbi_list_partition`):
    1. **Acyclic ACS Optimality:** On any finite `S`-state acyclic trellis, `trellisAcsRun` returns
       `none` on unreachable states and returns a valid `steps`-bit path attaining the global minimum
       cumulative `v0 + trellisPathCost` for every reachable state `dst : Fin S`.
    2. **Disjoint Exhaustive Last-Deviation Split:** Every subspace `(base, freeLen)`
       (`freeLen <= base.length`) partitions exhaustively into `{base}` and the `freeLen` child
       subspaces `lastDevChildren base freeLen`, with `{base}` disjoint from every child and all
       child subspaces pairwise disjoint.
    3. **First-`L` Cheapest Frontier Invariant:** Whenever `popped` (`L` popped valid paths in
       nondecreasing cost order) and `frontierLbs` (lower-bounding every remaining unpopped path)
       satisfy `cPop <= lb` for all `cPop` in `popped` and `lb` in `frontierLbs`, every popped path
       is no costlier than every remaining unpopped path. -/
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
    (∀ (Path : Type) (cost : Path → Int)
       (popped : List Path) (frontier : List (Int × (Path → Prop))),
      popped.Pairwise (fun p1 p2 => cost p1 ≤ cost p2) →
      (∀ p ∈ popped, ∀ node ∈ frontier, cost p ≤ node.1) →
      (∀ node ∈ frontier, ∀ q : Path, node.2 q → node.1 ≤ cost q) →
      ∀ p ∈ popped, ∀ (q : Path) (node : Int × (Path → Prop)),
        node ∈ frontier → node.2 q → cost p ≤ cost q) := by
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
  · intro Path cost popped frontier _ hPopLeLb hLbLePath p hp q node hNode hInNode
    exact Int.le_trans (hPopLeLb p hp node hNode) (hLbLePath node hNode q hInNode)

/-! ### 3. Circular Tail-Biting Survivor Closure & Bounded WAVA Passes (Theorem 51) -/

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

private theorem wavaBoundedPasses_counts {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) :
    ∀ (rem : Nat) (initPot : Fin S → Int),
      let (pExec, sExec, _) := wavaBoundedPasses nextSt branchCost T rem initPot
      pExec = rem ∧ sExec = rem * T
  | 0, _ => by simp [wavaBoundedPasses]
  | 1, _ => by simp [wavaBoundedPasses]
  | rem + 2, initPot => by
      unfold wavaBoundedPasses
      have hNe : (rem + 1 == 0) = false := beq_false_of_ne (by omega)
      simp only [hNe, Bool.false_eq_true, ↓reduceIte]
      let dpPass := trellisAcsRun nextSt branchCost 0 T (fun s => some (initPot s, s, []))
      let nextPot : Fin S → Int := fun s =>
        match dpPass s with
        | some (c, _, _) => c
        | none => initPot s
      have hSub := wavaBoundedPasses_counts nextSt branchCost T (rem + 1) nextPot
      change 1 + (wavaBoundedPasses nextSt branchCost T (rem + 1) nextPot).1 = rem + 2 ∧
             T + (wavaBoundedPasses nextSt branchCost T (rem + 1) nextPot).2.1 = (rem + 2) * T
      rcases hMatch : wavaBoundedPasses nextSt branchCost T (rem + 1) nextPot with ⟨pR, sR, dpF⟩
      rw [hMatch] at hSub
      dsimp only at hSub ⊢
      rw [hSub.1, hSub.2]
      simp only [Nat.add_mul, Nat.one_mul]
      omega

/-- Theorem 51 (`wava_trace_closed`):
    1. **Closed Survivor Circular Re-Encoding:** Whenever `1 <= K - 1 <= bits.length` (e.g., `K = 9`,
       `8 <= T`), any survivor path `bits` traced from an initial shift-register state `s0` back to
       the same terminal state `convRunStates K s0 bits = s0` satisfies `s0 = tailBitingInitState K bits`
       and re-encodes circularly (`convRunStates K (tailBitingInitState K bits) bits = tailBitingInitState K bits`).
    2. **Four-Pass `4 * T` Complexity Cap:** Every WAVA run with `maxPasses <= 4` (including `K = 9`)
       executes at most `4` passes of exact length `T` (`steps = passes * T <= 4 * T`). -/
theorem wava_trace_closed :
    (∀ (K : Nat) (bits : List Bool) (s0 : Nat),
      1 ≤ K - 1 →
      K - 1 ≤ bits.length →
      convRunStates K s0 bits = s0 →
      s0 = tailBitingInitState K bits ∧
      convRunStates K (tailBitingInitState K bits) bits = tailBitingInitState K bits) ∧
    (∀ {S : Nat} (nextSt : Fin S → Bool → Fin S)
       (branchCost : Nat → Fin S → Bool → Int)
       (T maxPasses : Nat) (initPot : Fin S → Int),
      maxPasses ≤ 4 →
      let (passes, steps, _) := wavaBoundedPasses nextSt branchCost T maxPasses initPot
      passes = maxPasses ∧ passes ≤ 4 ∧ steps = passes * T ∧ steps ≤ 4 * T) := by
  constructor
  · intro K bits s0 hMemPos hLenGe hClosed
    have hBitsNe : bits ≠ [] := by
      intro hNil; rw [hNil] at hLenGe; simp at hLenGe; omega
    let m := K - 1
    let pref := bits.take (bits.length - m)
    let suff := bits.drop (bits.length - m)
    have hSplit : bits = pref ++ suff := (List.take_append_drop (bits.length - m) bits).symm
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
  · intro S nextSt branchCost T maxPasses initPot hMax4
    have hCnt := wavaBoundedPasses_counts nextSt branchCost T maxPasses initPot
    rcases hW : wavaBoundedPasses nextSt branchCost T maxPasses initPot with ⟨pExec, sExec, dpF⟩
    rw [hW] at hCnt
    dsimp only at hCnt ⊢
    rcases hCnt with ⟨rfl, rfl⟩
    exact ⟨rfl, hMax4, rfl, Nat.mul_le_mul_right T hMax4⟩

/-! ### 4. WAVA Potential Shift Fixed-Point Soundness (Theorem 52) -/

/-- Theorem 52 (`wava_fixed_point_sound`):
    If one `T`-step forward ACS pass from initial state potentials `v : Fin S → Int` maps every
    state's optimal value to `v s + lambda` (`dpPass s = some (v s + lambda, _, _)` for all `s`)
    and at some state `sStar : Fin S` a minimizing survivor `pStar` closes (`orig = sStar`),
    then `pStar` is a valid circular codeword of exact path cost `lambda`, and **no** circular
    codeword `(s0, bits)` of length `T` has path cost strictly less than `lambda`. -/
theorem wava_fixed_point_sound {S : Nat}
    (nextSt : Fin S → Bool → Fin S)
    (branchCost : Nat → Fin S → Bool → Int)
    (T : Nat) (v : Fin S → Int) (lambda : Int)
    (sStar : Fin S) (pStar : List Bool)
    (hShiftAll : ∀ s : Fin S,
      ∃ (orig : Fin S) (p : List Bool),
        trellisAcsRun nextSt branchCost 0 T (fun st => some (v st, st, [])) s =
          some (v s + lambda, orig, p))
    (hClosedStar :
      trellisAcsRun nextSt branchCost 0 T (fun st => some (v st, st, [])) sStar =
        some (v sStar + lambda, sStar, pStar)) :
    pStar.length = T ∧
    trellisEndState nextSt sStar pStar = sStar ∧
    trellisPathCost nextSt branchCost 0 sStar pStar = lambda ∧
    (∀ (s0 : Fin S) (bits : List Bool),
      bits.length = T →
      trellisEndState nextSt s0 bits = s0 →
      lambda ≤ trellisPathCost nextSt branchCost 0 s0 bits) := by
  have hDpValid := trellisAcsRun_from_init nextSt branchCost (fun s => some (v s)) 0 T
  dsimp only at hDpValid
  rcases ((hDpValid sStar).2 (v sStar + lambda) sStar pStar hClosedStar).1 with
    ⟨v0, hV0Eq, hPLen, hPEnd, hPCost⟩
  injection hV0Eq with hVEq
  subst hVEq
  have hCostEq : trellisPathCost nextSt branchCost 0 sStar pStar = lambda := by omega
  refine ⟨hPLen, hPEnd, hCostEq, ?_⟩
  intro s0 bits hBLen hBEnd
  rcases hShiftAll s0 with ⟨orig0, p0, hS0Some⟩
  have hLe := ((hDpValid s0).2 (v s0 + lambda) orig0 p0 hS0Some).2 s0 (v s0) bits rfl hBLen hBEnd
  omega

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

end BobcatBounds
