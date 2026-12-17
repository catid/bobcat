/-
  BobcatBounds/GF8.lean
  Theorems 01..08 (Section 6.2):
    01 `gf8_moduli_irreducible`
    02 `gf8_mul_inverse`
    03 `gfni_affine_rows`
    04 `gf8_forward_maps`
    05 `gf8_inverse_maps`
    06 `ccsds_trace_dual`
    07 `ccsds_dual_gfni`
    08 `gf8_transport_groupoid`
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures

namespace BobcatBounds

set_option maxRecDepth 200000
set_option maxHeartbeats 800000

/-! ### 1. Reusable F_2-Linear & F_2-Bilinear Basis-Lift Machinery -/

theorem bv_xor_xor_comm {w : Nat} (a b c d : BitVec w) :
    (a ^^^ b) ^^^ (c ^^^ d) = (a ^^^ c) ^^^ (b ^^^ d) := by
  rw [BitVec.xor_assoc, ← BitVec.xor_assoc b c d, BitVec.xor_comm b c,
      BitVec.xor_assoc c b d, ← BitVec.xor_assoc]

private theorem bool_xor_xor_comm (a b c d : Bool) :
    xor (xor a b) (xor c d) = xor (xor a c) (xor b d) := by
  cases a <;> cases b <;> cases c <;> cases d <;> rfl

theorem bv_ite_xor_bit {w1 w2 : Nat} (a b : BitVec w1) (k : Nat) (M : BitVec w2) :
    (if (a ^^^ b).getLsbD k then M else 0#w2) =
      (if a.getLsbD k then M else 0#w2) ^^^ (if b.getLsbD k then M else 0#w2) := by
  simp only [BitVec.getLsbD_xor]
  cases a.getLsbD k <;> cases b.getLsbD k <;> simp

theorem bv_shiftLeft_xor {w : Nat} (a b : BitVec w) (k : Nat) :
    (a ^^^ b) <<< k = (a <<< k) ^^^ (b <<< k) := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_shiftLeft, BitVec.getLsbD_xor, hi, decide_true, Bool.true_and]
  cases a.getLsbD (i - k) <;> cases b.getLsbD (i - k) <;> cases decide (i < k) <;> rfl

theorem bv_and_xor {w : Nat} (a b M : BitVec w) :
    (a ^^^ b) &&& M = (a &&& M) ^^^ (b &&& M) := by
  apply BitVec.eq_of_getLsbD_eq
  intro i _hi
  simp only [BitVec.getLsbD_and, BitVec.getLsbD_xor]
  cases a.getLsbD i <;> cases b.getLsbD i <;> cases M.getLsbD i <;> rfl

theorem bv_zeroExtend_xor {w v : Nat} (a b : BitVec w) :
    (a ^^^ b).zeroExtend v = a.zeroExtend v ^^^ b.zeroExtend v := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp [hi]

theorem bv_truncate_xor {w v : Nat} (a b : BitVec w) :
    (a ^^^ b).truncate v = a.truncate v ^^^ b.truncate v := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp [hi]

private theorem nat_testBit_one (m : Nat) : (1 : Nat).testBit m = decide (m = 0) := by
  cases m with
  | zero => rfl
  | succ n =>
    rw [Nat.testBit_succ]
    simp

theorem bvBitMask_eq_ite {w : Nat} (v : BitVec w) (k : Nat) (outW : Nat) (M : BitVec outW) :
    bvBitMask v k outW &&& M = (if v.getLsbD k then M else 0#outW) := by
  unfold bvBitMask
  have hbit : (((v >>> k).zeroExtend outW) &&& 1#outW) = (if v.getLsbD k then 1#outW else 0#outW) := by
    apply BitVec.eq_of_getLsbD_eq
    intro i hi
    rw [BitVec.getLsbD_and]
    cases hvk : v.getLsbD k
    · by_cases hi0 : i = 0
      · subst hi0; simp [hi, hvk]
      · have h1 : (1#outW).getLsbD i = false := by
          rw [BitVec.getLsbD_ofNat, nat_testBit_one]; simp [hi, hi0]
        simp [h1]
    · by_cases hi0 : i = 0
      · subst hi0; simp [hi, hvk]
      · have h1 : (1#outW).getLsbD i = false := by
          rw [BitVec.getLsbD_ofNat, nat_testBit_one]; simp [hi, hi0]
        simp [h1]
  rw [hbit]
  cases v.getLsbD k
  · simp
  · simp only [↓reduceIte]
    have hones : (0#outW - 1#outW) = BitVec.allOnes outW := by
      apply BitVec.eq_of_toNat_eq
      cases outW with
      | zero => simp
      | succ n =>
        have hpos : 0 < 2 ^ (n + 1) := Nat.pow_pos (by decide)
        simp [BitVec.toNat_allOnes]
    rw [hones, BitVec.allOnes_and]

private theorem bvBasis_getLsbD {w : Nat} (k j : Nat) (hj : j < w) :
    (bvBasis w k).getLsbD j = decide (j = k) := by
  unfold bvBasis
  rw [BitVec.getLsbD_shiftLeft]
  simp only [hj, decide_true, Bool.true_and]
  by_cases hlt : j < k
  · have hne : j ≠ k := by omega
    simp [hlt, hne]
  · have hsub_lt : j - k < w := by omega
    change (!decide (j < k) && (BitVec.ofNat w 1).getLsbD (j - k)) = decide (j = k)
    rw [BitVec.getLsbD_ofNat, nat_testBit_one]
    simp only [hlt, decide_false, Bool.not_false, hsub_lt, decide_true, Bool.true_and]
    by_cases heq : j = k
    · subst heq; simp
    · have hnz : j - k ≠ 0 := by omega
      simp [heq, hnz]

private theorem bvPrefix_getLsbD {w : Nat} (x : BitVec w) (k j : Nat) (hj : j < w) :
    (bvPrefix w x k).getLsbD j = (decide (j < k) && x.getLsbD j) := by
  induction k with
  | zero => simp [bvPrefix]
  | succ m ih =>
    simp only [bvPrefix, BitVec.getLsbD_xor, ih]
    by_cases hjm : j < m
    · have hjm1 : j < m + 1 := by omega
      have hne : j ≠ m := by omega
      cases x.getLsbD m <;> simp [hjm, hjm1, hne, bvBasis_getLsbD m j hj]
    · by_cases heq : j = m
      · subst heq
        have hlt1 : j < j + 1 := by omega
        cases x.getLsbD j <;> simp [hlt1, bvBasis_getLsbD j j hj]
      · have hgt : ¬(j < m + 1) := by omega
        cases x.getLsbD m <;> simp [hjm, hgt, heq, bvBasis_getLsbD m j hj]

theorem bvPrefix_full {w : Nat} (x : BitVec w) : bvPrefix w x w = x := by
  apply BitVec.eq_of_getLsbD_eq
  intro j hj
  rw [bvPrefix_getLsbD x w j hj]
  simp [hj]

theorem f2_linear_eq_of_basis {w1 w2 : Nat}
    (f g : BitVec w1 → BitVec w2)
    (hf0 : f 0#w1 = 0#w2)
    (hg0 : g 0#w1 = 0#w2)
    (hfx : ∀ a b, f (a ^^^ b) = f a ^^^ f b)
    (hgx : ∀ a b, g (a ^^^ b) = g a ^^^ g b)
    (hbasis : ∀ i, i < w1 → f (bvBasis w1 i) = g (bvBasis w1 i)) :
    ∀ x : BitVec w1, f x = g x := by
  intro x
  have hpref : ∀ k, k ≤ w1 → f (bvPrefix w1 x k) = g (bvPrefix w1 x k) := by
    intro k hk
    induction k with
    | zero => simp [bvPrefix, hf0, hg0]
    | succ m ih =>
      simp only [bvPrefix, hfx, hgx]
      rw [ih (by omega)]
      cases x.getLsbD m with
      | false => simp [hf0, hg0]
      | true =>
        simp only [ite_true]
        rw [hbasis m (by omega)]
  have hfull := hpref w1 (Nat.le_refl w1)
  rw [bvPrefix_full] at hfull
  exact hfull

theorem f2_bilinear_eq_of_basis {w1 w2 w3 : Nat}
    (B1 B2 : BitVec w1 → BitVec w2 → BitVec w3)
    (h1_0l : ∀ y, B1 0#w1 y = 0#w3)
    (h2_0l : ∀ y, B2 0#w1 y = 0#w3)
    (h1_0r : ∀ x, B1 x 0#w2 = 0#w3)
    (h2_0r : ∀ x, B2 x 0#w2 = 0#w3)
    (h1_xl : ∀ a b y, B1 (a ^^^ b) y = B1 a y ^^^ B1 b y)
    (h2_xl : ∀ a b y, B2 (a ^^^ b) y = B2 a y ^^^ B2 b y)
    (h1_xr : ∀ x a b, B1 x (a ^^^ b) = B1 x a ^^^ B1 x b)
    (h2_xr : ∀ x a b, B2 x (a ^^^ b) = B2 x a ^^^ B2 x b)
    (hbasis : ∀ i, i < w1 → ∀ j, j < w2 → B1 (bvBasis w1 i) (bvBasis w2 j) = B2 (bvBasis w1 i) (bvBasis w2 j)) :
    ∀ (x : BitVec w1) (y : BitVec w2), B1 x y = B2 x y := by
  have hbasis_x : ∀ i, i < w1 → ∀ y : BitVec w2, B1 (bvBasis w1 i) y = B2 (bvBasis w1 i) y := by
    intro i hi
    exact f2_linear_eq_of_basis
      (fun y => B1 (bvBasis w1 i) y)
      (fun y => B2 (bvBasis w1 i) y)
      (h1_0r _) (h2_0r _) (h1_xr _) (h2_xr _)
      (fun j hj => hbasis i hi j hj)
  intro x y
  exact f2_linear_eq_of_basis
    (fun z => B1 z y)
    (fun z => B2 z y)
    (h1_0l y) (h2_0l y)
    (fun a b => h1_xl a b y) (fun a b => h2_xl a b y)
    (fun i hi => hbasis_x i hi y)
    x

theorem of_range_all {n : Nat} {p : Nat → Bool}
    (hall : (List.range n).all p = true) : ∀ i, i < n → p i = true := by
  intro i hi
  exact List.all_eq_true.mp hall i (List.mem_range.mpr hi)

/-! ### 2. Theorem 03: `gfni_affine_rows` (Placed First for 0-Blowup Linear Matrix Algebra) -/

private theorem ite_zero8_getElem (b : Bool) (c : BitVec 8) (k : Nat) (hk : k < 8) :
    (if b then c else 0#8)[k] = (b && c[k]) := by
  cases b <;> simp

private theorem packBits8_getLsbD (f : Nat → Bool) (i : Fin 8) :
    (packBits8 f).getLsbD i.val = f i.val := by
  have hall : ∀ (b0 b1 b2 b3 b4 b5 b6 b7 : Bool) (k : Fin 8),
      (packBits8 (fun idx =>
        match idx with
        | 0 => b0 | 1 => b1 | 2 => b2 | 3 => b3
        | 4 => b4 | 5 => b5 | 6 => b6 | _ => b7)).getLsbD k.val =
      (match k.val with
        | 0 => b0 | 1 => b1 | 2 => b2 | 3 => b3
        | 4 => b4 | 5 => b5 | 6 => b6 | _ => b7) := by
    decide
  have heq_pack :
      packBits8 f =
      packBits8 (fun idx =>
        match idx with
        | 0 => f 0 | 1 => f 1 | 2 => f 2 | 3 => f 3
        | 4 => f 4 | 5 => f 5 | 6 => f 6 | _ => f 7) := rfl
  rw [heq_pack, hall (f 0) (f 1) (f 2) (f 3) (f 4) (f 5) (f 6) (f 7) i]
  rcases i with ⟨iv, hiv⟩
  have hcases : iv = 0 ∨ iv = 1 ∨ iv = 2 ∨ iv = 3 ∨ iv = 4 ∨ iv = 5 ∨ iv = 6 ∨ iv = 7 := by omega
  rcases hcases with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> rfl

private theorem gfniSection32Row_getLsbD (M : BitVec 64) (i : Fin 8) (k : Nat) (hk : k < 8) :
    (gfniSection32Row M i.val).getLsbD k = M.getLsbD ((7 - i.val) * 8 + k) := by
  unfold gfniSection32Row
  have hi : i.val < 8 := i.isLt
  have h56 : 56 - 8 * i.val = (7 - i.val) * 8 := by omega
  have h0xff : (0xFF#64).getLsbD k = true := by
    have hk_cases : k = 0 ∨ k = 1 ∨ k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 := by omega
    rcases hk_cases with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> decide
  rw [BitVec.truncate_eq_setWidth, BitVec.getLsbD_setWidth]
  simp only [hk, decide_true, Bool.true_and, BitVec.getLsbD_and, h0xff, Bool.and_true,
             BitVec.getLsbD_ushiftRight, h56]

private theorem gfniQwordBit_zero_eq_rowParity (M : BitVec 64) (x : BitVec 8) (i : Fin 8) :
    gfniQwordBit M 0#8 x i.val = byteParity (x &&& gfniSection32Row M i.val) := by
  unfold gfniQwordBit byteParity
  have h0 := gfniSection32Row_getLsbD M i 0 (by decide)
  have h1 := gfniSection32Row_getLsbD M i 1 (by decide)
  have h2 := gfniSection32Row_getLsbD M i 2 (by decide)
  have h3 := gfniSection32Row_getLsbD M i 3 (by decide)
  have h4 := gfniSection32Row_getLsbD M i 4 (by decide)
  have h5 := gfniSection32Row_getLsbD M i 5 (by decide)
  have h6 := gfniSection32Row_getLsbD M i 6 (by decide)
  have h7 := gfniSection32Row_getLsbD M i 7 (by decide)
  have himm : (0#8).getLsbD i.val = false := by simp
  simp only [himm, Bool.false_xor, BitVec.getLsbD_and, h0, h1, h2, h3, h4, h5, h6, h7]

private theorem byteParity_zero : byteParity 0#8 = false := by decide

private theorem byteParity_xor (a b : BitVec 8) :
    byteParity (a ^^^ b) = xor (byteParity a) (byteParity b) := by
  unfold byteParity
  simp only [BitVec.getLsbD_xor]
  rw [bool_xor_xor_comm (a.getLsbD 0) (b.getLsbD 0) (a.getLsbD 1) (b.getLsbD 1),
      bool_xor_xor_comm (a.getLsbD 2) (b.getLsbD 2) (a.getLsbD 3) (b.getLsbD 3),
      bool_xor_xor_comm (a.getLsbD 4) (b.getLsbD 4) (a.getLsbD 5) (b.getLsbD 5),
      bool_xor_xor_comm (a.getLsbD 6) (b.getLsbD 6) (a.getLsbD 7) (b.getLsbD 7)]
  rw [bool_xor_xor_comm (xor (a.getLsbD 0) (a.getLsbD 1)) (xor (b.getLsbD 0) (b.getLsbD 1))
                        (xor (a.getLsbD 2) (a.getLsbD 3)) (xor (b.getLsbD 2) (b.getLsbD 3)),
      bool_xor_xor_comm (xor (a.getLsbD 4) (a.getLsbD 5)) (xor (b.getLsbD 4) (b.getLsbD 5))
                        (xor (a.getLsbD 6) (a.getLsbD 7)) (xor (b.getLsbD 6) (b.getLsbD 7))]
  exact bool_xor_xor_comm _ _ _ _

/-- Theorem 03 (`gfni_affine_rows`):
    For every 64-bit matrix `M` and bytes `x, y`, the qword-lane GFNI affine instruction with
    immediate zero equals the eight parity rows of Section 3.2 and is linear over XOR. -/
theorem gfni_affine_rows (M : BitVec 64) (x y : BitVec 8) :
    gfniQwordLane M 0#8 x = gfniParityRows M x ∧
    (∀ i : Fin 8, (gfniQwordLane M 0#8 x).getLsbD i.val = byteParity (x &&& gfniSection32Row M i.val)) ∧
    gfniQwordLane M 0#8 (x ^^^ y) = gfniQwordLane M 0#8 x ^^^ gfniQwordLane M 0#8 y ∧
    gfniQwordLane M 0#8 0#8 = 0#8 := by
  have heq : ∀ z : BitVec 8, gfniQwordLane M 0#8 z = gfniParityRows M z := by
    intro z
    apply BitVec.eq_of_getLsbD_eq
    intro i hi
    let fi : Fin 8 := ⟨i, hi⟩
    change (packBits8 (gfniQwordBit M 0#8 z)).getLsbD fi.val =
           (packBits8 (fun r => byteParity (z &&& gfniSection32Row M r))).getLsbD fi.val
    rw [packBits8_getLsbD, packBits8_getLsbD]
    exact gfniQwordBit_zero_eq_rowParity M z fi
  have hbit : ∀ z : BitVec 8, ∀ i : Fin 8,
      (gfniQwordLane M 0#8 z).getLsbD i.val = byteParity (z &&& gfniSection32Row M i.val) := by
    intro z i
    rw [heq z]
    unfold gfniParityRows
    exact packBits8_getLsbD (fun r => byteParity (z &&& gfniSection32Row M r)) i
  refine ⟨heq x, hbit x, ?_, ?_⟩
  · apply BitVec.eq_of_getLsbD_eq
    intro i hi
    let fi : Fin 8 := ⟨i, hi⟩
    rw [BitVec.getLsbD_xor]
    change (gfniQwordLane M 0#8 (x ^^^ y)).getLsbD fi.val =
           xor ((gfniQwordLane M 0#8 x).getLsbD fi.val) ((gfniQwordLane M 0#8 y).getLsbD fi.val)
    rw [hbit (x ^^^ y) fi, hbit x fi, hbit y fi, bv_and_xor, byteParity_xor]
  · apply BitVec.eq_of_getLsbD_eq
    intro i hi
    let fi : Fin 8 := ⟨i, hi⟩
    change (gfniQwordLane M 0#8 0#8).getLsbD fi.val = (0#8).getLsbD fi.val
    rw [hbit 0#8 fi]
    simp [byteParity_zero]

theorem gfniQwordLane_zero (M : BitVec 64) : gfniQwordLane M 0#8 0#8 = 0#8 :=
  (gfni_affine_rows M 0#8 0#8).2.2.2

theorem gfniQwordLane_xor (M : BitVec 64) (x y : BitVec 8) :
    gfniQwordLane M 0#8 (x ^^^ y) = gfniQwordLane M 0#8 x ^^^ gfniQwordLane M 0#8 y :=
  (gfni_affine_rows M x y).2.2.1

theorem gfniQwordLane_mat_xor (A B : BitVec 64) (x : BitVec 8) :
    gfniQwordLane (A ^^^ B) 0#8 x = gfniQwordLane A 0#8 x ^^^ gfniQwordLane B 0#8 x := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  let fi : Fin 8 := ⟨i, hi⟩
  rw [BitVec.getLsbD_xor]
  change (gfniQwordLane (A ^^^ B) 0#8 x).getLsbD fi.val =
         xor ((gfniQwordLane A 0#8 x).getLsbD fi.val) ((gfniQwordLane B 0#8 x).getLsbD fi.val)
  rw [(gfni_affine_rows (A ^^^ B) x 0#8).2.1 fi,
      (gfni_affine_rows A x 0#8).2.1 fi,
      (gfni_affine_rows B x 0#8).2.1 fi]
  have hrow : gfniSection32Row (A ^^^ B) fi.val =
      gfniSection32Row A fi.val ^^^ gfniSection32Row B fi.val := by
    apply BitVec.eq_of_getLsbD_eq
    intro k hk
    rw [BitVec.getLsbD_xor, gfniSection32Row_getLsbD (A ^^^ B) fi k hk,
        gfniSection32Row_getLsbD A fi k hk, gfniSection32Row_getLsbD B fi k hk, BitVec.getLsbD_xor]
  have hand : x &&& (gfniSection32Row A fi.val ^^^ gfniSection32Row B fi.val) =
      (x &&& gfniSection32Row A fi.val) ^^^ (x &&& gfniSection32Row B fi.val) := by
    rw [BitVec.and_comm, bv_and_xor, BitVec.and_comm _ x, BitVec.and_comm _ x]
  rw [hrow, hand, byteParity_xor]

/-! ### 3. Commutative Ring, Fermat & Theorems 01–02 (`gf8_moduli_irreducible`, `gf8_mul_inverse`) -/

theorem gf8MulX_zero (lo : BitVec 8) : gf8MulX lo 0#8 = 0#8 := by
  unfold gf8MulX
  rw [bvBitMask_eq_ite]
  simp

theorem gf8MulX_xor (lo a b : BitVec 8) :
    gf8MulX lo (a ^^^ b) = gf8MulX lo a ^^^ gf8MulX lo b := by
  unfold gf8MulX
  rw [bvBitMask_eq_ite, bvBitMask_eq_ite, bvBitMask_eq_ite]
  rw [bv_shiftLeft_xor, bv_ite_xor_bit, bv_xor_xor_comm]

theorem gf8IterMulX_zero (lo : BitVec 8) (k : Nat) : gf8IterMulX lo k 0#8 = 0#8 := by
  induction k with
  | zero => rfl
  | succ m ih => simp [gf8IterMulX, ih, gf8MulX_zero]

theorem gf8IterMulX_xor (lo : BitVec 8) (k : Nat) (a b : BitVec 8) :
    gf8IterMulX lo k (a ^^^ b) = gf8IterMulX lo k a ^^^ gf8IterMulX lo k b := by
  induction k with
  | zero => rfl
  | succ m ih => simp [gf8IterMulX, ih, gf8MulX_xor]

theorem gf8IterMulX_add (lo : BitVec 8) (i j : Nat) (x : BitVec 8) :
    gf8IterMulX lo i (gf8IterMulX lo j x) = gf8IterMulX lo (i + j) x := by
  induction i with
  | zero => simp [gf8IterMulX]
  | succ m ih =>
    have hadd : m + 1 + j = (m + j) + 1 := by omega
    rw [hadd]
    simp [gf8IterMulX, ih]

theorem gf8IterMulX_comm (lo : BitVec 8) (i j : Nat) (x : BitVec 8) :
    gf8IterMulX lo i (gf8IterMulX lo j x) = gf8IterMulX lo j (gf8IterMulX lo i x) := by
  rw [gf8IterMulX_add, gf8IterMulX_add, Nat.add_comm]

private theorem gf8MulAux_zero_left (lo b : BitVec 8) (k : Nat) :
    gf8MulAux lo 0#8 b k = 0#8 := by
  induction k with
  | zero => rfl
  | succ m ih =>
    simp only [gf8MulAux, bvBitMask_eq_ite, ih, gf8IterMulX_zero]
    cases b.getLsbD m <;> simp

theorem gf8Mul_zero_left (m16 : BitVec 16) (b : BitVec 8) : gf8Mul m16 0#8 b = 0#8 :=
  gf8MulAux_zero_left (m16.truncate 8) b 8

private theorem gf8MulAux_zero_right (lo a : BitVec 8) (k : Nat) :
    gf8MulAux lo a 0#8 k = 0#8 := by
  induction k with
  | zero => rfl
  | succ m ih => simp [gf8MulAux, bvBitMask_eq_ite, ih]

theorem gf8Mul_zero_right (m16 : BitVec 16) (a : BitVec 8) : gf8Mul m16 a 0#8 = 0#8 :=
  gf8MulAux_zero_right (m16.truncate 8) a 8

private theorem gf8MulAux_xor_left (lo a1 a2 b : BitVec 8) (k : Nat) :
    gf8MulAux lo (a1 ^^^ a2) b k = gf8MulAux lo a1 b k ^^^ gf8MulAux lo a2 b k := by
  induction k with
  | zero => simp [gf8MulAux]
  | succ m ih =>
    simp only [gf8MulAux, bvBitMask_eq_ite, ih]
    cases b.getLsbD m with
    | false => simp
    | true =>
      simp only [ite_true, gf8IterMulX_xor]
      exact bv_xor_xor_comm _ _ _ _

theorem gf8Mul_xor_left (m16 : BitVec 16) (a1 a2 b : BitVec 8) :
    gf8Mul m16 (a1 ^^^ a2) b = gf8Mul m16 a1 b ^^^ gf8Mul m16 a2 b :=
  gf8MulAux_xor_left (m16.truncate 8) a1 a2 b 8

private theorem gf8MulAux_xor_right (lo a b1 b2 : BitVec 8) (k : Nat) :
    gf8MulAux lo a (b1 ^^^ b2) k = gf8MulAux lo a b1 k ^^^ gf8MulAux lo a b2 k := by
  induction k with
  | zero => simp [gf8MulAux]
  | succ m ih =>
    simp only [gf8MulAux, bvBitMask_eq_ite, ih, bv_ite_xor_bit]
    exact bv_xor_xor_comm _ _ _ _

theorem gf8Mul_xor_right (m16 : BitVec 16) (a b1 b2 : BitVec 8) :
    gf8Mul m16 a (b1 ^^^ b2) = gf8Mul m16 a b1 ^^^ gf8Mul m16 a b2 :=
  gf8MulAux_xor_right (m16.truncate 8) a b1 b2 8

private theorem gf8IterMulX_gf8MulAux (lo : BitVec 8) (j : Nat) (a b : BitVec 8) (k : Nat) :
    gf8IterMulX lo j (gf8MulAux lo a b k) = gf8MulAux lo (gf8IterMulX lo j a) b k := by
  induction k with
  | zero => simp [gf8MulAux, gf8IterMulX_zero]
  | succ m ih =>
    simp only [gf8MulAux, bvBitMask_eq_ite, gf8IterMulX_xor, ih]
    cases b.getLsbD m with
    | false => simp [gf8IterMulX_zero]
    | true => simp [gf8IterMulX_comm]

private theorem gf8IterMulX_gf8Mul (m16 : BitVec 16) (j : Nat) (a b : BitVec 8) :
    gf8IterMulX (m16.truncate 8) j (gf8Mul m16 a b) =
      gf8Mul m16 (gf8IterMulX (m16.truncate 8) j a) b :=
  gf8IterMulX_gf8MulAux (m16.truncate 8) j a b 8

private theorem gf8Mul_op_comm (m16 : BitVec 16) (x b c : BitVec 8) :
    gf8Mul m16 (gf8Mul m16 x b) c = gf8Mul m16 (gf8Mul m16 x c) b := by
  have haux : ∀ k,
      gf8MulAux (m16.truncate 8) (gf8Mul m16 x b) c k =
        gf8Mul m16 (gf8MulAux (m16.truncate 8) x c k) b := by
    intro k
    induction k with
    | zero => simp [gf8MulAux, gf8Mul_zero_left]
    | succ m ih =>
      simp only [gf8MulAux, bvBitMask_eq_ite, gf8Mul_xor_left, ih]
      cases c.getLsbD m with
      | false => simp [gf8Mul_zero_left]
      | true => simp [gf8IterMulX_gf8Mul]
  exact haux 8

private theorem gf8IterMulX_one_eq_basis (lo : BitVec 8) :
    ∀ i, i < 8 → gf8IterMulX lo i 1#8 = bvBasis 8 i := by
  intro i hi
  induction i with
  | zero => rfl
  | succ m ih =>
    have hm7 : m < 7 := by omega
    simp only [gf8IterMulX]
    rw [ih (by omega)]
    have hbit7 : (bvBasis 8 m).getLsbD 7 = false := by
      rw [bvBasis_getLsbD m 7 (by decide)]
      have hne : (7 : Nat) ≠ m := by omega
      simp [hne]
    unfold gf8MulX
    rw [bvBitMask_eq_ite, hbit7]
    simp only [Bool.false_eq_true, ↓reduceIte, BitVec.xor_zero]
    have hm_cases : m = 0 ∨ m = 1 ∨ m = 2 ∨ m = 3 ∨ m = 4 ∨ m = 5 ∨ m = 6 := by omega
    rcases hm_cases with rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> decide

theorem gf8Mul_one_left (m16 : BitVec 16) (b : BitVec 8) : gf8Mul m16 1#8 b = b := by
  unfold gf8Mul
  let lo := m16.truncate 8
  have haux : ∀ k, k ≤ 8 → gf8MulAux lo 1#8 b k = bvPrefix 8 b k := by
    intro k hk
    induction k with
    | zero => rfl
    | succ m ih =>
      simp only [gf8MulAux, bvBitMask_eq_ite, bvPrefix]
      rw [ih (by omega), gf8IterMulX_one_eq_basis lo m (by omega)]
  have h8 := haux 8 (Nat.le_refl 8)
  rw [bvPrefix_full] at h8
  exact h8

theorem gf8Mul_comm (m16 : BitVec 16) (a b : BitVec 8) : gf8Mul m16 a b = gf8Mul m16 b a := by
  calc
    gf8Mul m16 a b = gf8Mul m16 (gf8Mul m16 1#8 a) b := by rw [gf8Mul_one_left]
    _ = gf8Mul m16 (gf8Mul m16 1#8 b) a := gf8Mul_op_comm m16 1#8 a b
    _ = gf8Mul m16 b a := by rw [gf8Mul_one_left]

theorem gf8Mul_one_right (m16 : BitVec 16) (a : BitVec 8) : gf8Mul m16 a 1#8 = a := by
  rw [gf8Mul_comm, gf8Mul_one_left]

theorem gf8Mul_assoc (m16 : BitVec 16) (a b c : BitVec 8) :
    gf8Mul m16 (gf8Mul m16 a b) c = gf8Mul m16 a (gf8Mul m16 b c) := by
  calc
    gf8Mul m16 (gf8Mul m16 a b) c
        = gf8Mul m16 (gf8Mul m16 (gf8Mul m16 1#8 a) b) c := by rw [gf8Mul_one_left]
    _ = gf8Mul m16 (gf8Mul m16 (gf8Mul m16 1#8 b) a) c := by rw [gf8Mul_op_comm m16 1#8 a b]
    _ = gf8Mul m16 (gf8Mul m16 (gf8Mul m16 1#8 b) c) a := gf8Mul_op_comm m16 (gf8Mul m16 1#8 b) a c
    _ = gf8Mul m16 (gf8Mul m16 b c) a := by rw [gf8Mul_one_left]
    _ = gf8Mul m16 a (gf8Mul m16 b c) := gf8Mul_comm m16 _ _

theorem gf8Pow_add (m16 : BitVec 16) (x : BitVec 8) (a b : Nat) :
    gf8Pow m16 x (a + b) = gf8Mul m16 (gf8Pow m16 x a) (gf8Pow m16 x b) := by
  induction a with
  | zero => simp [gf8Pow, gf8Mul_one_left]
  | succ k ih =>
    have hsucc : k + 1 + b = (k + b) + 1 := by omega
    rw [hsucc]
    simp only [gf8Pow, ih, gf8Mul_assoc]

theorem gf8Inv_eq_pow254 (m16 : BitVec 16) (x : BitVec 8) :
    gf8Inv m16 x = gf8Pow m16 x 254 := by
  unfold gf8Inv
  have h1 : x = gf8Pow m16 x 1 := by simp [gf8Pow, gf8Mul_one_right]
  have step : ∀ {u v : BitVec 8} {a b : Nat},
      u = gf8Pow m16 x a → v = gf8Pow m16 x b → gf8Mul m16 u v = gf8Pow m16 x (a + b) := by
    intro u v a b hu hv
    rw [hu, hv, ← gf8Pow_add]
  have h2   := step h1 h1
  have h3   := step h2 h1
  have h6   := step h3 h3
  have h7   := step h6 h1
  have h14  := step h7 h7
  have h15  := step h14 h1
  have h30  := step h15 h15
  have h31  := step h30 h1
  have h62  := step h31 h31
  have h63  := step h62 h1
  have h126 := step h63 h63
  have h127 := step h126 h1
  exact step h127 h127

private theorem gf8Sq_xor (m16 : BitVec 16) (a b : BitVec 8) :
    gf8Mul m16 (a ^^^ b) (a ^^^ b) = gf8Mul m16 a a ^^^ gf8Mul m16 b b := by
  rw [gf8Mul_xor_left, gf8Mul_xor_right, gf8Mul_xor_right, gf8Mul_comm m16 b a]
  rw [BitVec.xor_assoc (gf8Mul m16 a a), ← BitVec.xor_assoc (gf8Mul m16 a b) (gf8Mul m16 a b),
      BitVec.xor_self, BitVec.zero_xor]

private theorem gf8IterSq_eq_pow2k (m16 : BitVec 16) (k : Nat) (z : BitVec 8) :
    gf8IterSq m16 k z = gf8Pow m16 z (2 ^ k) := by
  induction k with
  | zero => simp [gf8IterSq, gf8Pow, gf8Mul_one_right]
  | succ n ih =>
    simp only [gf8IterSq]
    rw [ih, ← gf8Pow_add]
    have hpow : 2 ^ n + 2 ^ n = 2 ^ (n + 1) := by omega
    rw [hpow]

/-- Depth-1 8x8 GFNI matrix product `(A * B)(x) = A(B(x))`. -/
private def gfniComposeMat (A B : BitVec 64) : BitVec 64 :=
  (List.range 8).foldl
    (fun acc i =>
      let rowByte : Nat :=
        (List.range 8).foldl
          (fun rAcc k =>
            let yk := gfniQwordLane A 0#8 (gfniQwordLane B 0#8 (bvBasis 8 k))
            rAcc ||| (if yk.getLsbD i then (1 <<< k) else 0))
          0
      acc ||| ((BitVec.ofNat 64 rowByte) <<< (56 - 8 * i)))
    0#64

private theorem gfni_compose_eq (A B : BitVec 64)
    (hb : (List.range 8).all (fun k =>
      gfniQwordLane A 0#8 (gfniQwordLane B 0#8 (bvBasis 8 k)) ==
        gfniQwordLane (gfniComposeMat A B) 0#8 (bvBasis 8 k)) = true)
    (x : BitVec 8) :
    gfniQwordLane A 0#8 (gfniQwordLane B 0#8 x) = gfniQwordLane (gfniComposeMat A B) 0#8 x := by
  exact f2_linear_eq_of_basis
    (fun z => gfniQwordLane A 0#8 (gfniQwordLane B 0#8 z))
    (gfniQwordLane (gfniComposeMat A B) 0#8)
    (by simp [gfniQwordLane_zero])
    (gfniQwordLane_zero _)
    (fun a b => by simp [gfniQwordLane_xor])
    (gfniQwordLane_xor _)
    (fun k hk => beq_iff_eq.mp (of_range_all hb k hk))
    x

private def gf8SqMat : BitVec 16 → BitVec 64
  | 0x011B#16 => 0x51d022f0946028c0#64
  | 0x011D#16 => 0xd1807250b4206840#64
  | 0x012D#16 => 0x11c03250a4b08860#64
  | _         => 0x719072c0e480c870#64

private theorem gf8Sq_eq_gfni {m16 : BitVec 16} (hm : m16 ∈ kGf8AllModuli) (z : BitVec 8) :
    gf8Mul m16 z z = gfniQwordLane (gf8SqMat m16) 0#8 z := by
  have hb : (List.range 8).all (fun i =>
      gf8Mul m16 (bvBasis 8 i) (bvBasis 8 i) ==
        gfniQwordLane (gf8SqMat m16) 0#8 (bvBasis 8 i)) = true := by
    simp only [kGf8AllModuli, List.mem_cons, List.not_mem_nil, or_false] at hm
    rcases hm with rfl | rfl | rfl | rfl <;> decide
  exact f2_linear_eq_of_basis
    (fun w => gf8Mul m16 w w)
    (gfniQwordLane (gf8SqMat m16) 0#8)
    (gf8Mul_zero_left m16 0#8)
    (gfniQwordLane_zero _)
    (gf8Sq_xor m16)
    (gfniQwordLane_xor _)
    (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
    z

private theorem gf8_fermat_one (m16 : BitVec 16) (hm : m16 ∈ kGf8AllModuli)
    (h12 : (List.range 8).all (fun k =>
      gfniQwordLane (gf8SqMat m16) 0#8 (gfniQwordLane (gf8SqMat m16) 0#8 (bvBasis 8 k)) ==
        gfniQwordLane (gfniComposeMat (gf8SqMat m16) (gf8SqMat m16)) 0#8 (bvBasis 8 k)) = true)
    (h24 : (List.range 8).all (fun k =>
      let m2 := gfniComposeMat (gf8SqMat m16) (gf8SqMat m16)
      gfniQwordLane m2 0#8 (gfniQwordLane m2 0#8 (bvBasis 8 k)) ==
        gfniQwordLane (gfniComposeMat m2 m2) 0#8 (bvBasis 8 k)) = true)
    (h48 : (List.range 8).all (fun k =>
      let m2 := gfniComposeMat (gf8SqMat m16) (gf8SqMat m16)
      let m4 := gfniComposeMat m2 m2
      gfniQwordLane m4 0#8 (gfniQwordLane m4 0#8 (bvBasis 8 k)) == bvBasis 8 k) = true)
    (x : BitVec 8) :
    gf8Pow m16 x 256 = x := by
  rw [show (256 : Nat) = 2 ^ 8 from rfl, ← gf8IterSq_eq_pow2k]
  let m1 := gf8SqMat m16
  let m2 := gfniComposeMat m1 m1
  let m4 := gfniComposeMat m2 m2
  have s1 : ∀ z, gf8Mul m16 z z = gfniQwordLane m1 0#8 z := gf8Sq_eq_gfni hm
  have s2 : ∀ z, gfniQwordLane m1 0#8 (gfniQwordLane m1 0#8 z) = gfniQwordLane m2 0#8 z :=
    gfni_compose_eq m1 m1 h12
  have s4 : ∀ z, gfniQwordLane m2 0#8 (gfniQwordLane m2 0#8 z) = gfniQwordLane m4 0#8 z :=
    gfni_compose_eq m2 m2 h24
  have s8 : ∀ z, gfniQwordLane m4 0#8 (gfniQwordLane m4 0#8 z) = z :=
    f2_linear_eq_of_basis
      (fun z => gfniQwordLane m4 0#8 (gfniQwordLane m4 0#8 z))
      (fun z => z)
      (by simp [gfniQwordLane_zero])
      rfl
      (fun a b => by simp [gfniQwordLane_xor])
      (fun _ _ => rfl)
      (fun k hk => beq_iff_eq.mp (of_range_all h48 k hk))
  change gf8Mul m16 (gf8IterSq m16 7 x) (gf8IterSq m16 7 x) = x
  simp only [gf8IterSq, s1, s2, s4]
  exact s8 x

private theorem gf8_fermat_all {m16 : BitVec 16} (hm : m16 ∈ kGf8AllModuli) (x : BitVec 8) :
    gf8Pow m16 x 256 = x := by
  simp only [kGf8AllModuli, List.mem_cons, List.not_mem_nil, or_false] at hm
  rcases hm with rfl | rfl | rfl | rfl
  · exact gf8_fermat_one kMod11B (by simp [kGf8AllModuli]) (by decide) (by decide) (by decide) x
  · exact gf8_fermat_one kMod11D (by simp [kGf8AllModuli]) (by decide) (by decide) (by decide) x
  · exact gf8_fermat_one kMod12D (by simp [kGf8AllModuli]) (by decide) (by decide) (by decide) x
  · exact gf8_fermat_one kMod187 (by simp [kGf8AllModuli]) (by decide) (by decide) (by decide) x

private def checkIdempotentOnly01 (m16 : BitVec 16) : Bool :=
  (List.range 256).all fun k =>
    let z := BitVec.ofNat 8 k
    if gf8Mul m16 z z == z then (z == 0#8 || z == 1#8) else true

private theorem checkIdem_11B : checkIdempotentOnly01 kMod11B = true := by decide
private theorem checkIdem_11D : checkIdempotentOnly01 kMod11D = true := by decide
private theorem checkIdem_12D : checkIdempotentOnly01 kMod12D = true := by decide
private theorem checkIdem_187 : checkIdempotentOnly01 kMod187 = true := by decide

theorem gf8_inv_valid_of_mem {m16 : BitVec 16} (hm : m16 ∈ kGf8AllModuli)
    (x : BitVec 8) (hx : x ≠ 0#8) :
    gf8Mul m16 x (gf8Inv m16 x) = 1#8 := by
  rw [gf8Inv_eq_pow254]
  let e := gf8Mul m16 x (gf8Pow m16 x 254)
  have hp1 : x = gf8Pow m16 x 1 := by simp [gf8Pow, gf8Mul_one_right]
  have hxe : gf8Mul m16 x e = x := by
    have he1 : e = gf8Pow m16 x 255 := by
      change gf8Mul m16 x (gf8Pow m16 x 254) = gf8Mul m16 x (gf8Pow m16 x 254)
      rfl
    calc
      gf8Mul m16 x e = gf8Mul m16 x (gf8Pow m16 x 255) := by rw [he1]
      _ = gf8Pow m16 x 256 := rfl
      _ = x := gf8_fermat_all hm x
  have he_sq : gf8Mul m16 e e = e := by
    calc
      gf8Mul m16 e e = gf8Mul m16 (gf8Mul m16 (gf8Pow m16 x 254) x) e := by
        dsimp only [e]; rw [gf8Mul_comm m16 x]
      _ = gf8Mul m16 (gf8Pow m16 x 254) (gf8Mul m16 x e) := gf8Mul_assoc m16 _ _ _
      _ = gf8Mul m16 (gf8Pow m16 x 254) x := by rw [hxe]
      _ = e := gf8Mul_comm m16 _ _
  have hidem : checkIdempotentOnly01 m16 = true := by
    simp only [kGf8AllModuli, List.mem_cons, List.not_mem_nil, or_false] at hm
    rcases hm with rfl | rfl | rfl | rfl
    · exact checkIdem_11B
    · exact checkIdem_11D
    · exact checkIdem_12D
    · exact checkIdem_187
  have he_lt : e.toNat < 256 := e.isLt
  have hhit := of_range_all hidem e.toNat he_lt
  dsimp only at hhit
  have h_ofNat : BitVec.ofNat 8 e.toNat = e := by
    apply BitVec.eq_of_toNat_eq
    simp
  rw [h_ofNat] at hhit
  have hbeq : (gf8Mul m16 e e == e) = true := beq_iff_eq.mpr he_sq
  rw [hbeq] at hhit
  simp only [↓reduceIte, Bool.or_eq_true, beq_iff_eq] at hhit
  rcases hhit with he0 | he1
  · rw [he0, gf8Mul_zero_right] at hxe
    exact False.elim (hx hxe.symm)
  · exact he1

/-- Theorem 02 (`gf8_mul_inverse`):
    For each listed modulus (`11B, 11D, 12D, 187`), byte multiplication is associative,
    commutative, and distributive with unit `1`, and every nonzero `x` has `x * x^254 = 1`. -/
theorem gf8_mul_inverse :
    ∀ m16 ∈ kGf8AllModuli,
      (∀ a b c : BitVec 8, gf8Mul m16 (gf8Mul m16 a b) c = gf8Mul m16 a (gf8Mul m16 b c)) ∧
      (∀ a b : BitVec 8, gf8Mul m16 a b = gf8Mul m16 b a) ∧
      (∀ a b c : BitVec 8, gf8Mul m16 a (b ^^^ c) = gf8Mul m16 a b ^^^ gf8Mul m16 a c) ∧
      (∀ a : BitVec 8, gf8Mul m16 1#8 a = a ∧ gf8Mul m16 a 1#8 = a) ∧
      (∀ x : BitVec 8, x ≠ 0#8 →
        gf8Inv m16 x = gf8Pow m16 x 254 ∧ gf8Mul m16 x (gf8Pow m16 x 254) = 1#8) := by
  intro m16 hm
  refine ⟨gf8Mul_assoc m16, gf8Mul_comm m16, gf8Mul_xor_right m16,
          fun a => ⟨gf8Mul_one_left m16 a, gf8Mul_one_right m16 a⟩, ?_⟩
  intro x hx
  have h254 := gf8Inv_eq_pow254 m16 x
  refine ⟨h254, ?_⟩
  rw [← h254]
  exact gf8_inv_valid_of_mem hm x hx

theorem gf8Mul_eq_zero_iff {m16 : BitVec 16} (hm : m16 ∈ kGf8AllModuli) (a b : BitVec 8) :
    gf8Mul m16 a b = 0#8 ↔ (a = 0#8 ∨ b = 0#8) := by
  constructor
  · intro hab
    by_cases ha : a = 0#8
    · exact Or.inl ha
    · right
      calc
        b = gf8Mul m16 1#8 b := (gf8Mul_one_left m16 b).symm
        _ = gf8Mul m16 (gf8Mul m16 (gf8Inv m16 a) a) b := by
            rw [gf8Mul_comm m16 (gf8Inv m16 a) a, gf8_inv_valid_of_mem hm a ha]
        _ = gf8Mul m16 (gf8Inv m16 a) (gf8Mul m16 a b) := gf8Mul_assoc m16 _ _ _
        _ = gf8Mul m16 (gf8Inv m16 a) 0#8 := by rw [hab]
        _ = 0#8 := gf8Mul_zero_right m16 _
  · rintro (rfl | rfl)
    · exact gf8Mul_zero_left m16 b
    · exact gf8Mul_zero_right m16 a

private theorem clmul8_zero_left (b : BitVec 8) : clmul8 0#8 b = 0#16 := by
  unfold clmul8
  have haux : ∀ k, clmul8Aux 0#16 b k = 0#16 := by
    intro k
    induction k with
    | zero => rfl
    | succ m ih =>
      simp only [clmul8Aux, bvBitMask_eq_ite, ih]
      cases b.getLsbD m <;> simp
  exact haux 8

private theorem clmul8_zero_right (a : BitVec 8) : clmul8 a 0#8 = 0#16 := by
  unfold clmul8
  have haux : ∀ k, clmul8Aux (a.zeroExtend 16) 0#8 k = 0#16 := by
    intro k
    induction k with
    | zero => rfl
    | succ m ih => simp [clmul8Aux, bvBitMask_eq_ite, ih]
  exact haux 8

private theorem clmul8_xor_left (a1 a2 b : BitVec 8) :
    clmul8 (a1 ^^^ a2) b = clmul8 a1 b ^^^ clmul8 a2 b := by
  unfold clmul8
  rw [bv_zeroExtend_xor]
  have haux : ∀ k, clmul8Aux (a1.zeroExtend 16 ^^^ a2.zeroExtend 16) b k =
      clmul8Aux (a1.zeroExtend 16) b k ^^^ clmul8Aux (a2.zeroExtend 16) b k := by
    intro k
    induction k with
    | zero => simp [clmul8Aux]
    | succ m ih =>
      simp only [clmul8Aux, bvBitMask_eq_ite, ih]
      cases b.getLsbD m with
      | false => simp
      | true =>
        simp only [ite_true, bv_shiftLeft_xor]
        exact bv_xor_xor_comm _ _ _ _
  exact haux 8

private theorem clmul8_xor_right (a b1 b2 : BitVec 8) :
    clmul8 a (b1 ^^^ b2) = clmul8 a b1 ^^^ clmul8 a b2 := by
  unfold clmul8
  have haux : ∀ k, clmul8Aux (a.zeroExtend 16) (b1 ^^^ b2) k =
      clmul8Aux (a.zeroExtend 16) b1 k ^^^ clmul8Aux (a.zeroExtend 16) b2 k := by
    intro k
    induction k with
    | zero => simp [clmul8Aux]
    | succ m ih =>
      simp only [clmul8Aux, bvBitMask_eq_ite, ih, bv_ite_xor_bit]
      exact bv_xor_xor_comm _ _ _ _
  exact haux 8

private theorem polyMod8_zero (m16 : BitVec 16) : polyMod8 m16 0#16 = 0#8 := by
  unfold polyMod8
  have haux : ∀ k, polyMod8Aux m16 k 0#16 = 0#16 := by
    intro k
    induction k with
    | zero => rfl
    | succ n ih => simp [polyMod8Aux, bvBitMask_eq_ite, ih]
  rw [haux 8]
  rfl

private theorem polyMod8_xor (m16 p q : BitVec 16) :
    polyMod8 m16 (p ^^^ q) = polyMod8 m16 p ^^^ polyMod8 m16 q := by
  unfold polyMod8
  have haux : ∀ k u v, polyMod8Aux m16 k (u ^^^ v) = polyMod8Aux m16 k u ^^^ polyMod8Aux m16 k v := by
    intro k
    induction k with
    | zero => intro u v; rfl
    | succ n ih =>
      intro u v
      simp only [polyMod8Aux, bvBitMask_eq_ite]
      have hcond : ((u ^^^ v) ^^^ (if (u ^^^ v).getLsbD (8 + n) then m16 <<< n else 0#16)) =
          (u ^^^ (if u.getLsbD (8 + n) then m16 <<< n else 0#16)) ^^^
          (v ^^^ (if v.getLsbD (8 + n) then m16 <<< n else 0#16)) := by
        rw [bv_ite_xor_bit]
        exact bv_xor_xor_comm _ _ _ _
      rw [hcond, ih]
  rw [haux 8 p q, bv_truncate_xor]

private def checkBasisClmulEqGf8Mul (m16 : BitVec 16) : Bool :=
  (List.range 8).all fun i =>
    (List.range 8).all fun j =>
      gf8Mul m16 (bvBasis 8 i) (bvBasis 8 j) == polyMod8 m16 (clmul8 (bvBasis 8 i) (bvBasis 8 j))

theorem gf8Mul_eq_polyMod8_clmul8 {m16 : BitVec 16} (hm : m16 ∈ kGf8AllModuli) (a b : BitVec 8) :
    gf8Mul m16 a b = polyMod8 m16 (clmul8 a b) := by
  have hcheck : checkBasisClmulEqGf8Mul m16 = true := by
    simp only [kGf8AllModuli, List.mem_cons, List.not_mem_nil, or_false] at hm
    rcases hm with rfl | rfl | rfl | rfl <;> decide
  exact f2_bilinear_eq_of_basis
    (gf8Mul m16)
    (fun x y => polyMod8 m16 (clmul8 x y))
    (gf8Mul_zero_left m16)
    (fun y => by rw [clmul8_zero_left, polyMod8_zero])
    (gf8Mul_zero_right m16)
    (fun x => by rw [clmul8_zero_right, polyMod8_zero])
    (gf8Mul_xor_left m16)
    (fun a1 a2 y => by rw [clmul8_xor_left, polyMod8_xor])
    (gf8Mul_xor_right m16)
    (fun x b1 b2 => by rw [clmul8_xor_right, polyMod8_xor])
    (fun i hi j hj => by
      have hi_ok := of_range_all hcheck i hi
      have hj_ok := of_range_all hi_ok j hj
      exact beq_iff_eq.mp hj_ok)
    a b

/-- Theorem 01 (`gf8_moduli_irreducible`):
    For each `11B, 11D, 12D, 187`, the degree-eight polynomial has no nontrivial divisor over `F_2`. -/
theorem gf8_moduli_irreducible :
    ∀ m16 ∈ kGf8AllModuli,
      (∀ a b : BitVec 8, a ≠ 0#8 → b ≠ 0#8 → clmul8 a b ≠ m16) ∧
      (∀ d : BitVec 8, 2 ≤ d.toNat → d.toNat < 32 → ∀ q : BitVec 8, clmul8 d q ≠ m16) := by
  intro m16 hm
  have hno_fac : ∀ a b : BitVec 8, a ≠ 0#8 → b ≠ 0#8 → clmul8 a b ≠ m16 := by
    intro a b ha hb hfac
    have hmodM : polyMod8 m16 m16 = 0#8 := by
      simp only [kGf8AllModuli, List.mem_cons, List.not_mem_nil, or_false] at hm
      rcases hm with rfl | rfl | rfl | rfl <;> decide
    have hmul0 : gf8Mul m16 a b = 0#8 := by
      rw [gf8Mul_eq_polyMod8_clmul8 hm a b, hfac, hmodM]
    rcases (gf8Mul_eq_zero_iff hm a b).mp hmul0 with rfl | rfl
    · exact ha rfl
    · exact hb rfl
  refine ⟨hno_fac, ?_⟩
  intro d hd2 _hd32 q hfac
  have hd_ne : d ≠ 0#8 := by
    intro h0; subst h0; simp at hd2
  by_cases hq : q = 0#8
  · subst hq
    rw [clmul8_zero_right] at hfac
    simp only [kGf8AllModuli, List.mem_cons, List.not_mem_nil, or_false] at hm
    rcases hm with rfl | rfl | rfl | rfl <;> cases hfac
  · exact hno_fac d q hd_ne hq hfac

/-! ### 4. Theorems 04 & 05: `gf8_forward_maps` and `gf8_inverse_maps` -/

private def checkForwardBasisHom (mSrc : BitVec 16) (mat : BitVec 64) : Bool :=
  (List.range 8).all fun i =>
    (List.range 8).all fun j =>
      let x := bvBasis 8 i
      let y := bvBasis 8 j
      gfniQwordLane mat 0#8 (gf8Mul mSrc x y) ==
        gf8Mul kMod11B (gfniQwordLane mat 0#8 x) (gfniQwordLane mat 0#8 y)

private theorem forward_mul_hom (mSrc : BitVec 16) (mat : BitVec 64)
    (hbasis : checkForwardBasisHom mSrc mat = true) (x y : BitVec 8) :
    gfniQwordLane mat 0#8 (gf8Mul mSrc x y) =
      gf8Mul kMod11B (gfniQwordLane mat 0#8 x) (gfniQwordLane mat 0#8 y) := by
  exact f2_bilinear_eq_of_basis
    (fun a b => gfniQwordLane mat 0#8 (gf8Mul mSrc a b))
    (fun a b => gf8Mul kMod11B (gfniQwordLane mat 0#8 a) (gfniQwordLane mat 0#8 b))
    (fun b => by rw [gf8Mul_zero_left, gfniQwordLane_zero])
    (fun b => by rw [gfniQwordLane_zero, gf8Mul_zero_left])
    (fun a => by rw [gf8Mul_zero_right, gfniQwordLane_zero])
    (fun a => by rw [gfniQwordLane_zero, gf8Mul_zero_right])
    (fun a1 a2 b => by rw [gf8Mul_xor_left, gfniQwordLane_xor])
    (fun a1 a2 b => by rw [gfniQwordLane_xor, gf8Mul_xor_left])
    (fun a b1 b2 => by rw [gf8Mul_xor_right, gfniQwordLane_xor])
    (fun a b1 b2 => by rw [gfniQwordLane_xor, gf8Mul_xor_right])
    (fun i hi j hj => by
      have hi_ok := of_range_all hbasis i hi
      have hj_ok := of_range_all hi_ok j hj
      exact beq_iff_eq.mp hj_ok)
    x y

/-- Theorem 04 (`gf8_forward_maps`):
    For each polynomial source (`11D, 12D, 187`) and all bytes `x, y`, its listed forward GFNI
    literal sends `1` to `1`, `2` to the specified AES root (`03, 09, 27`), and `x * y` to the
    AES (`11B`) product of the images. -/
theorem gf8_forward_maps (x y : BitVec 8) :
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
       gf8Mul kMod11B (gfniQwordLane kGfni187To11B 0#8 x) (gfniQwordLane kGfni187To11B 0#8 y)) := by
  refine ⟨⟨by decide, by decide, forward_mul_hom kMod11D kGfni11DTo11B (by decide) x y⟩,
          ⟨by decide, by decide, forward_mul_hom kMod12D kGfni12DTo11B (by decide) x y⟩,
          ⟨by decide, by decide, forward_mul_hom kMod187 kGfni187To11B (by decide) x y⟩⟩

private def checkTwoSidedInvBasis (mFwd mInv : BitVec 64) : Bool :=
  (List.range 8).all fun i =>
    let e := bvBasis 8 i
    (gfniQwordLane mInv 0#8 (gfniQwordLane mFwd 0#8 e) == e) &&
    (gfniQwordLane mFwd 0#8 (gfniQwordLane mInv 0#8 e) == e)

private theorem gfni_pair_inv (mFwd mInv : BitVec 64)
    (hbasis : checkTwoSidedInvBasis mFwd mInv = true) (x : BitVec 8) :
    gfniQwordLane mInv 0#8 (gfniQwordLane mFwd 0#8 x) = x ∧
    gfniQwordLane mFwd 0#8 (gfniQwordLane mInv 0#8 x) = x := by
  constructor
  · exact f2_linear_eq_of_basis
      (fun z => gfniQwordLane mInv 0#8 (gfniQwordLane mFwd 0#8 z))
      (fun z => z)
      (by simp [gfniQwordLane_zero])
      rfl
      (fun a b => by simp [gfniQwordLane_xor])
      (fun _ _ => rfl)
      (fun i hi => by
        have h := Bool.and_eq_true_iff.mp (of_range_all hbasis i hi)
        exact beq_iff_eq.mp h.1)
      x
  · exact f2_linear_eq_of_basis
      (fun z => gfniQwordLane mFwd 0#8 (gfniQwordLane mInv 0#8 z))
      (fun z => z)
      (by simp [gfniQwordLane_zero])
      rfl
      (fun a b => by simp [gfniQwordLane_xor])
      (fun _ _ => rfl)
      (fun i hi => by
        have h := Bool.and_eq_true_iff.mp (of_range_all hbasis i hi)
        exact beq_iff_eq.mp h.2)
      x

/-- Theorem 05 (`gf8_inverse_maps`):
    Both compositions of each listed forward/inverse GFNI pair (`11D`, `12D`, `187`, `187` dual,
    and `0102040810204080` identity) are identity on all bytes. -/
theorem gf8_inverse_maps (s : GF8WireRepr) (x : BitVec 8) :
    reprInverse s (reprForward s x) = x ∧
    reprForward s (reprInverse s x) = x ∧
    gfniQwordLane kGfniIdentity 0#8 x = x := by
  have hid : gfniQwordLane kGfniIdentity 0#8 x = x := by
    have hb : (List.range 8).all (fun i =>
        gfniQwordLane kGfniIdentity 0#8 (bvBasis 8 i) == bvBasis 8 i) = true := by decide
    exact f2_linear_eq_of_basis
      (gfniQwordLane kGfniIdentity 0#8)
      (fun z => z)
      (gfniQwordLane_zero _)
      rfl
      (gfniQwordLane_xor _)
      (fun _ _ => rfl)
      (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
      x
  cases s with
  | poly11D =>
    have hp := gfni_pair_inv kGfni11DTo11B kGfni11BTo11D (by decide) x
    exact ⟨hp.1, hp.2, hid⟩
  | poly12D =>
    have hp := gfni_pair_inv kGfni12DTo11B kGfni11BTo12D (by decide) x
    exact ⟨hp.1, hp.2, hid⟩
  | poly187 =>
    have hp := gfni_pair_inv kGfni187To11B kGfni11BTo187 (by decide) x
    exact ⟨hp.1, hp.2, hid⟩
  | dual187 =>
    have hp := gfni_pair_inv kGfniDualTo11B kGfni11BToDual (by decide) x
    exact ⟨hp.1, hp.2, hid⟩

/-! ### 5. Theorems 06, 07 & 08: CCSDS Trace Dual, Direct Dual-GFNI & Transport Groupoid -/

/-- Depth-1 GFNI representation of `gf8TraceByte kMod187`:
    `M_tr = I ^^^ M1 ^^^ M2 ^^^ M3 ^^^ M4 ^^^ M5 ^^^ M6 ^^^ M7`. -/
private def kMod187TraceMat : BitVec 64 :=
  let m1 := gf8SqMat kMod187
  let m2 := gfniComposeMat m1 m1
  let m3 := gfniComposeMat m1 m2
  let m4 := gfniComposeMat m2 m2
  let m5 := gfniComposeMat m1 m4
  let m6 := gfniComposeMat m2 m4
  let m7 := gfniComposeMat m3 m4
  kGfniIdentity ^^^ m1 ^^^ m2 ^^^ m3 ^^^ m4 ^^^ m5 ^^^ m6 ^^^ m7

private theorem gf8TraceByte_187_eq_gfni (z : BitVec 8) :
    gf8TraceByte kMod187 z = gfniQwordLane kMod187TraceMat 0#8 z := by
  let m1 := gf8SqMat kMod187
  let m2 := gfniComposeMat m1 m1
  let m3 := gfniComposeMat m1 m2
  let m4 := gfniComposeMat m2 m2
  let m5 := gfniComposeMat m1 m4
  let m6 := gfniComposeMat m2 m4
  let m7 := gfniComposeMat m3 m4
  have hsq : ∀ w, gf8Mul kMod187 w w = gfniQwordLane m1 0#8 w :=
    gf8Sq_eq_gfni (by simp [kGf8AllModuli])
  have h0 : gf8IterSq kMod187 0 z = gfniQwordLane kGfniIdentity 0#8 z :=
    ((gf8_inverse_maps .poly187 z).2.2).symm
  have h1 : gf8IterSq kMod187 1 z = gfniQwordLane m1 0#8 z := hsq z
  have h2 : gf8IterSq kMod187 2 z = gfniQwordLane m2 0#8 z := by
    change gf8Mul kMod187 (gf8IterSq kMod187 1 z) (gf8IterSq kMod187 1 z) = _
    rw [hsq, h1]; exact gfni_compose_eq m1 m1 (by decide) z
  have h3 : gf8IterSq kMod187 3 z = gfniQwordLane m3 0#8 z := by
    change gf8Mul kMod187 (gf8IterSq kMod187 2 z) (gf8IterSq kMod187 2 z) = _
    rw [hsq, h2]; exact gfni_compose_eq m1 m2 (by decide) z
  have h4 : gf8IterSq kMod187 4 z = gfniQwordLane m4 0#8 z := by
    change gf8Mul kMod187 (gf8IterSq kMod187 3 z) (gf8IterSq kMod187 3 z) = _
    rw [hsq, h3]
    have h13 : gfniQwordLane m1 0#8 (gfniQwordLane m3 0#8 z) = gfniQwordLane m4 0#8 z := by
      have hb : (List.range 8).all (fun k =>
          gfniQwordLane m1 0#8 (gfniQwordLane m3 0#8 (bvBasis 8 k)) ==
            gfniQwordLane m4 0#8 (bvBasis 8 k)) = true := by decide
      exact f2_linear_eq_of_basis
        (fun w => gfniQwordLane m1 0#8 (gfniQwordLane m3 0#8 w))
        (gfniQwordLane m4 0#8)
        (by simp [gfniQwordLane_zero]) (gfniQwordLane_zero _)
        (fun a b => by simp [gfniQwordLane_xor]) (gfniQwordLane_xor _)
        (fun k hk => beq_iff_eq.mp (of_range_all hb k hk)) z
    exact h13
  have h5 : gf8IterSq kMod187 5 z = gfniQwordLane m5 0#8 z := by
    change gf8Mul kMod187 (gf8IterSq kMod187 4 z) (gf8IterSq kMod187 4 z) = _
    rw [hsq, h4]; exact gfni_compose_eq m1 m4 (by decide) z
  have h6 : gf8IterSq kMod187 6 z = gfniQwordLane m6 0#8 z := by
    change gf8Mul kMod187 (gf8IterSq kMod187 5 z) (gf8IterSq kMod187 5 z) = _
    rw [hsq, h5]
    have h15 : gfniQwordLane m1 0#8 (gfniQwordLane m5 0#8 z) = gfniQwordLane m6 0#8 z := by
      have hb : (List.range 8).all (fun k =>
          gfniQwordLane m1 0#8 (gfniQwordLane m5 0#8 (bvBasis 8 k)) ==
            gfniQwordLane m6 0#8 (bvBasis 8 k)) = true := by decide
      exact f2_linear_eq_of_basis
        (fun w => gfniQwordLane m1 0#8 (gfniQwordLane m5 0#8 w))
        (gfniQwordLane m6 0#8)
        (by simp [gfniQwordLane_zero]) (gfniQwordLane_zero _)
        (fun a b => by simp [gfniQwordLane_xor]) (gfniQwordLane_xor _)
        (fun k hk => beq_iff_eq.mp (of_range_all hb k hk)) z
    exact h15
  have h7 : gf8IterSq kMod187 7 z = gfniQwordLane m7 0#8 z := by
    change gf8Mul kMod187 (gf8IterSq kMod187 6 z) (gf8IterSq kMod187 6 z) = _
    rw [hsq, h6]
    have h16 : gfniQwordLane m1 0#8 (gfniQwordLane m6 0#8 z) = gfniQwordLane m7 0#8 z := by
      have hb : (List.range 8).all (fun k =>
          gfniQwordLane m1 0#8 (gfniQwordLane m6 0#8 (bvBasis 8 k)) ==
            gfniQwordLane m7 0#8 (bvBasis 8 k)) = true := by decide
      exact f2_linear_eq_of_basis
        (fun w => gfniQwordLane m1 0#8 (gfniQwordLane m6 0#8 w))
        (gfniQwordLane m7 0#8)
        (by simp [gfniQwordLane_zero]) (gfniQwordLane_zero _)
        (fun a b => by simp [gfniQwordLane_xor]) (gfniQwordLane_xor _)
        (fun k hk => beq_iff_eq.mp (of_range_all hb k hk)) z
    exact h16
  unfold gf8TraceByte kMod187TraceMat
  rw [h0, h1, h2, h3, h4, h5, h6, h7]
  dsimp only [m1, m2, m3, m4, m5, m6, m7]
  simp only [gfniQwordLane_mat_xor]

/-- Depth-1 binary-power evaluation of `0x02^e` in `0x187` and `0x11D`. -/
private theorem pow02_187_table :
    gf8Pow kMod187 0x02#8 1   = 0x02#8 ∧
    gf8Pow kMod187 0x02#8 2   = 0x04#8 ∧
    gf8Pow kMod187 0x02#8 4   = 0x10#8 ∧
    gf8Pow kMod187 0x02#8 8   = 0x87#8 ∧
    gf8Pow kMod187 0x02#8 16  = 0x6f#8 ∧
    gf8Pow kMod187 0x02#8 32  = 0x1d#8 ∧
    gf8Pow kMod187 0x02#8 64  = 0xd6#8 ∧
    gf8Pow kMod187 0x02#8 128 = 0x34#8 := by
  have step : ∀ {a b : Nat} {ua ub : BitVec 8},
      gf8Pow kMod187 0x02#8 a = ua → gf8Pow kMod187 0x02#8 b = ub →
      gf8Pow kMod187 0x02#8 (a + b) = gf8Mul kMod187 ua ub := by
    intro a b ua ub ha hb; rw [gf8Pow_add, ha, hb]
  have p1   : gf8Pow kMod187 0x02#8 1   = 0x02#8 := by simp [gf8Pow, gf8Mul_one_right]
  have p2   : gf8Pow kMod187 0x02#8 2   = 0x04#8 := by change gf8Pow kMod187 0x02#8 (1 + 1) = _; rw [step p1 p1]; decide
  have p4   : gf8Pow kMod187 0x02#8 4   = 0x10#8 := by change gf8Pow kMod187 0x02#8 (2 + 2) = _; rw [step p2 p2]; decide
  have p8   : gf8Pow kMod187 0x02#8 8   = 0x87#8 := by change gf8Pow kMod187 0x02#8 (4 + 4) = _; rw [step p4 p4]; decide
  have p16  : gf8Pow kMod187 0x02#8 16  = 0x6f#8 := by change gf8Pow kMod187 0x02#8 (8 + 8) = _; rw [step p8 p8]; decide
  have p32  : gf8Pow kMod187 0x02#8 32  = 0x1d#8 := by change gf8Pow kMod187 0x02#8 (16 + 16) = _; rw [step p16 p16]; decide
  have p64  : gf8Pow kMod187 0x02#8 64  = 0xd6#8 := by change gf8Pow kMod187 0x02#8 (32 + 32) = _; rw [step p32 p32]; decide
  have p128 : gf8Pow kMod187 0x02#8 128 = 0x34#8 := by change gf8Pow kMod187 0x02#8 (64 + 64) = _; rw [step p64 p64]; decide
  exact ⟨p1, p2, p4, p8, p16, p32, p64, p128⟩

private theorem pow02_11D_table :
    gf8Pow kMod11D 0x02#8 106 = 0x34#8 ∧
    gf8Pow kMod11D 0x02#8 146 = 0x9a#8 := by
  have step : ∀ {a b : Nat} {ua ub : BitVec 8},
      gf8Pow kMod11D 0x02#8 a = ua → gf8Pow kMod11D 0x02#8 b = ub →
      gf8Pow kMod11D 0x02#8 (a + b) = gf8Mul kMod11D ua ub := by
    intro a b ua ub ha hb; rw [gf8Pow_add, ha, hb]
  have p1   : gf8Pow kMod11D 0x02#8 1   = 0x02#8 := by simp [gf8Pow, gf8Mul_one_right]
  have p2   : gf8Pow kMod11D 0x02#8 2   = 0x04#8 := by change gf8Pow kMod11D 0x02#8 (1 + 1) = _; rw [step p1 p1]; decide
  have p4   : gf8Pow kMod11D 0x02#8 4   = 0x10#8 := by change gf8Pow kMod11D 0x02#8 (2 + 2) = _; rw [step p2 p2]; decide
  have p8   : gf8Pow kMod11D 0x02#8 8   = 0x1d#8 := by change gf8Pow kMod11D 0x02#8 (4 + 4) = _; rw [step p4 p4]; decide
  have p16  : gf8Pow kMod11D 0x02#8 16  = 0x4c#8 := by change gf8Pow kMod11D 0x02#8 (8 + 8) = _; rw [step p8 p8]; decide
  have p32  : gf8Pow kMod11D 0x02#8 32  = 0x9d#8 := by change gf8Pow kMod11D 0x02#8 (16 + 16) = _; rw [step p16 p16]; decide
  have p64  : gf8Pow kMod11D 0x02#8 64  = 0x5f#8 := by change gf8Pow kMod11D 0x02#8 (32 + 32) = _; rw [step p32 p32]; decide
  have p128 : gf8Pow kMod11D 0x02#8 128 = 0x85#8 := by change gf8Pow kMod11D 0x02#8 (64 + 64) = _; rw [step p64 p64]; decide
  have p10  : gf8Pow kMod11D 0x02#8 10  = 0x74#8 := by change gf8Pow kMod11D 0x02#8 (8 + 2) = _; rw [step p8 p2]; decide
  have p42  : gf8Pow kMod11D 0x02#8 42  = 0xb5#8 := by change gf8Pow kMod11D 0x02#8 (32 + 10) = _; rw [step p32 p10]; decide
  have p106 : gf8Pow kMod11D 0x02#8 106 = 0x34#8 := by change gf8Pow kMod11D 0x02#8 (64 + 42) = _; rw [step p64 p42]; decide
  have p18  : gf8Pow kMod11D 0x02#8 18  = 0x2d#8 := by change gf8Pow kMod11D 0x02#8 (16 + 2) = _; rw [step p16 p2]; decide
  have p146 : gf8Pow kMod11D 0x02#8 146 = 0x9a#8 := by change gf8Pow kMod11D 0x02#8 (128 + 18) = _; rw [step p128 p18]; decide
  exact ⟨p106, p146⟩

private theorem gf8Pow_255_187 (z : BitVec 8) (hz : z ≠ 0#8) :
    gf8Pow kMod187 z 255 = 1#8 := by
  have hm : kMod187 ∈ kGf8AllModuli := by simp [kGf8AllModuli]
  change gf8Mul kMod187 z (gf8Pow kMod187 z 254) = 1#8
  rw [← gf8Inv_eq_pow254]
  exact gf8_inv_valid_of_mem hm z hz

private theorem gf8Pow_mod255_02_187 (e : Nat) :
    gf8Pow kMod187 0x02#8 e = gf8Pow kMod187 0x02#8 (e % 255) := by
  have hdiv : e = 255 * (e / 255) + e % 255 := (Nat.div_add_mod e 255).symm
  conv => lhs; rw [hdiv]
  rw [gf8Pow_add]
  have hmul255 : ∀ q, gf8Pow kMod187 0x02#8 (255 * q) = 1#8 := by
    intro q
    induction q with
    | zero => rfl
    | succ k ih =>
      have hsplit : 255 * (k + 1) = 255 * k + 255 := by omega
      rw [hsplit, gf8Pow_add, ih, gf8Mul_one_left]
      exact gf8Pow_255_187 0x02#8 (by decide)
  rw [hmul255 (e / 255), gf8Mul_one_left]

private def ccsdsTraceMultLiteral : Nat → BitVec 8
  | 0 => 0x6e#8
  | 1 => 0xb0#8
  | 2 => 0xf1#8
  | 3 => 0x2a#8
  | 4 => 0xf3#8
  | 5 => 0x8c#8
  | 6 => 0x4d#8
  | _ => 0x01#8

private theorem ccsdsTraceMult_eq (j : Fin 8) :
    gf8Pow kMod187 0x02#8 (117 * (7 - j.val)) = ccsdsTraceMultLiteral j.val := by
  rw [gf8Pow_mod255_02_187]
  rcases pow02_187_table with ⟨p1, p2, p4, p8, p16, p32, p64, p128⟩
  have step : ∀ {a b : Nat} {ua ub : BitVec 8},
      gf8Pow kMod187 0x02#8 a = ua → gf8Pow kMod187 0x02#8 b = ub →
      gf8Pow kMod187 0x02#8 (a + b) = gf8Mul kMod187 ua ub := by
    intro a b ua ub ha hb; rw [gf8Pow_add, ha, hb]
  rcases j with ⟨jv, hjv⟩
  dsimp only
  have hcases : jv = 0 ∨ jv = 1 ∨ jv = 2 ∨ jv = 3 ∨ jv = 4 ∨ jv = 5 ∨ jv = 6 ∨ jv = 7 := by omega
  rcases hcases with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl
  · change gf8Pow kMod187 0x02#8 (32 + (16 + (4 + 2))) = 0x6e#8
    rw [step p32 (step p16 (step p4 p2))]; decide
  · change gf8Pow kMod187 0x02#8 (128 + 64) = 0xb0#8
    rw [step p128 p64]; decide
  · change gf8Pow kMod187 0x02#8 (64 + (8 + (2 + 1))) = 0xf1#8
    rw [step p64 (step p8 (step p2 p1))]; decide
  · change gf8Pow kMod187 0x02#8 (128 + (64 + (16 + (4 + 1)))) = 0x2a#8
    rw [step p128 (step p64 (step p16 (step p4 p1)))]; decide
  · change gf8Pow kMod187 0x02#8 (64 + 32) = 0xf3#8
    rw [step p64 p32]; decide
  · change gf8Pow kMod187 0x02#8 (128 + (64 + (32 + (8 + 2)))) = 0x8c#8
    rw [step p128 (step p64 (step p32 (step p8 p2)))]; decide
  · change gf8Pow kMod187 0x02#8 (64 + (32 + (16 + (4 + 1)))) = 0x4d#8
    rw [step p64 (step p32 (step p16 (step p4 p1)))]; decide
  · rfl

private theorem ite_bool_xor_one8 (u v : Bool) :
    (if xor u v then 1#8 else 0#8) =
      (if u then 1#8 else 0#8) ^^^ (if v then 1#8 else 0#8) := by
  cases u <;> cases v <;> rfl

/-- Theorem 06 (`ccsds_trace_dual`):
    For every conventional `0x187` byte `x`, bit `j` (`0 <= j < 8`) of `F_c75bf2ef0d6b69fe(x)`
    equals `\mathrm{Tr}(x * \alpha^{117*(7-j)})` (matching Tal unit columns `[7b..8d]`), and
    `F_9460b3371c3edd9b` is its two-sided inverse. -/
theorem ccsds_trace_dual (x : BitVec 8) :
    (∀ j : Fin 8,
      gf8TraceByte kMod187 (gf8Mul kMod187 x (gf8Pow kMod187 0x02#8 (117 * (7 - j.val)))) =
        (if (ccsdsConvToDual x).getLsbD j.val then 1#8 else 0#8)) ∧
    (∀ j : Fin 8, ccsdsConvToDual (bvBasis 8 j.val) = kCcsdsTalUnitCols j) ∧
    ccsdsDualToConv (ccsdsConvToDual x) = x ∧
    ccsdsConvToDual (ccsdsDualToConv x) = x := by
  have hinv := gfni_pair_inv kGfni187ConvToDual kGfni187DualToConv (by decide) x
  have htal : ∀ j : Fin 8, ccsdsConvToDual (bvBasis 8 j.val) = kCcsdsTalUnitCols j := by
    decide
  refine ⟨?_, htal, hinv.1, hinv.2⟩
  intro j
  rw [ccsdsTraceMult_eq j, gf8TraceByte_187_eq_gfni]
  let cMult := ccsdsTraceMultLiteral j.val
  let lhsFn := fun z : BitVec 8 => gfniQwordLane kMod187TraceMat 0#8 (gf8Mul kMod187 z cMult)
  let rhsFn := fun z : BitVec 8 => if (ccsdsConvToDual z).getLsbD j.val then 1#8 else 0#8
  change lhsFn x = rhsFn x
  have hb_all : ∀ k : Fin 8,
      (List.range 8).all (fun i =>
        gfniQwordLane kMod187TraceMat 0#8 (gf8Mul kMod187 (bvBasis 8 i) (ccsdsTraceMultLiteral k.val)) ==
          (if (ccsdsConvToDual (bvBasis 8 i)).getLsbD k.val then 1#8 else 0#8)) = true := by
    decide
  have hb : (List.range 8).all (fun i => lhsFn (bvBasis 8 i) == rhsFn (bvBasis 8 i)) = true :=
    hb_all j
  exact f2_linear_eq_of_basis lhsFn rhsFn
    (by simp [lhsFn, gf8Mul_zero_left, gfniQwordLane_zero])
    (by simp [rhsFn, ccsdsConvToDual, gfniQwordLane_zero])
    (fun a b => by simp [lhsFn, gf8Mul_xor_left, gfniQwordLane_xor])
    (fun a b => by
      simp only [rhsFn, ccsdsConvToDual, gfniQwordLane_xor, BitVec.getLsbD_xor]
      exact ite_bool_xor_one8 _ _)
    (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
    x

/-- Theorem 07 (`ccsds_dual_gfni`):
    For all dual bytes `u, v`, direct dual-to-AES and AES-to-dual equal the two compositions,
    carry dual one `7b` to `1` (and `af` to `27`), and preserve Tal-inverse multiplication. -/
theorem ccsds_dual_gfni (u v : BitVec 8) :
    reprForward .dual187 u = reprForward .poly187 (ccsdsDualToConv u) ∧
    reprInverse .dual187 u = ccsdsConvToDual (reprInverse .poly187 u) ∧
    reprForward .dual187 kCcsdsDualOne = 0x01#8 ∧
    reprForward .dual187 kCcsdsDualAlpha = kRoot187In11B ∧
    reprForward .dual187 (ccsdsDualMul u v) =
      gf8Mul kMod11B (reprForward .dual187 u) (reprForward .dual187 v) := by
  have hcomp_fwd : ∀ z : BitVec 8, reprForward .dual187 z = reprForward .poly187 (ccsdsDualToConv z) := by
    have hb : (List.range 8).all (fun i =>
        reprForward .dual187 (bvBasis 8 i) == reprForward .poly187 (ccsdsDualToConv (bvBasis 8 i))) = true := by
      decide
    exact f2_linear_eq_of_basis
      (reprForward .dual187)
      (fun z => reprForward .poly187 (ccsdsDualToConv z))
      (gfniQwordLane_zero _)
      (by simp [reprForward, ccsdsDualToConv, gfniQwordLane_zero])
      (gfniQwordLane_xor _)
      (fun a b => by simp [reprForward, ccsdsDualToConv, gfniQwordLane_xor])
      (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
  have hcomp_inv : ∀ z : BitVec 8, reprInverse .dual187 z = ccsdsConvToDual (reprInverse .poly187 z) := by
    have hb : (List.range 8).all (fun i =>
        reprInverse .dual187 (bvBasis 8 i) == ccsdsConvToDual (reprInverse .poly187 (bvBasis 8 i))) = true := by
      decide
    exact f2_linear_eq_of_basis
      (reprInverse .dual187)
      (fun z => ccsdsConvToDual (reprInverse .poly187 z))
      (gfniQwordLane_zero _)
      (by simp [reprInverse, ccsdsConvToDual, gfniQwordLane_zero])
      (gfniQwordLane_xor _)
      (fun a b => by simp [reprInverse, ccsdsConvToDual, gfniQwordLane_xor])
      (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
  refine ⟨hcomp_fwd u, hcomp_inv u, by decide, by decide, ?_⟩
  rw [hcomp_fwd (ccsdsDualMul u v), hcomp_fwd u, hcomp_fwd v]
  unfold ccsdsDualMul
  rw [(ccsds_trace_dual (gf8Mul kMod187 (ccsdsDualToConv u) (ccsdsDualToConv v))).2.2.1]
  exact (gf8_forward_maps (ccsdsDualToConv u) (ccsdsDualToConv v)).2.2.2.2

private theorem reprForward_mul (s : GF8WireRepr) (x y : BitVec 8) :
    reprForward s (reprMul s x y) = gf8Mul kMod11B (reprForward s x) (reprForward s y) := by
  cases s with
  | poly11D => exact (gf8_forward_maps x y).1.2.2
  | poly12D => exact (gf8_forward_maps x y).2.1.2.2
  | poly187 => exact (gf8_forward_maps x y).2.2.2.2
  | dual187 => exact (ccsds_dual_gfni x y).2.2.2.2

private theorem reprForward_unit (s : GF8WireRepr) :
    reprForward s (reprUnit s) = 0x01#8 := by
  cases s with
  | poly11D => exact (gf8_forward_maps 0#8 0#8).1.1
  | poly12D => exact (gf8_forward_maps 0#8 0#8).2.1.1
  | poly187 => exact (gf8_forward_maps 0#8 0#8).2.2.1
  | dual187 => exact (ccsds_dual_gfni 0#8 0#8).2.2.1

private theorem reprInverse_mul (t : GF8WireRepr) (a b : BitVec 8) :
    reprInverse t (gf8Mul kMod11B a b) = reprMul t (reprInverse t a) (reprInverse t b) := by
  have h1 := (gf8_inverse_maps t (reprMul t (reprInverse t a) (reprInverse t b))).1
  rw [← h1]
  congr 1
  rw [reprForward_mul t (reprInverse t a) (reprInverse t b)]
  rw [(gf8_inverse_maps t a).2.1, (gf8_inverse_maps t b).2.1]

/-- Theorem 08 (`gf8_transport_groupoid`):
    For any of the four representations `s, t, u`, `\phi_{s,t} = F_t^{-1} \circ F_s` is an
    additive and multiplicative bijection preserving units, `\phi_{t,u} \circ \phi_{s,t} = \phi_{s,u}`,
    and `\phi_{187, 11D}` equals `F_9dc0f204a6fed4b8` sending `02` to `34 = 02^106` in `11D`
    (and CCSDS `prim = 11` root `\beta_{187}` to `\beta_{11D}` at `prim = 146`). -/
theorem gf8_transport_groupoid (s t u : GF8WireRepr) (x y : BitVec 8) :
    gf8Transport s t (x ^^^ y) = gf8Transport s t x ^^^ gf8Transport s t y ∧
    gf8Transport s t (reprUnit s) = reprUnit t ∧
    gf8Transport s t (reprMul s x y) = reprMul t (gf8Transport s t x) (gf8Transport s t y) ∧
    gf8Transport t s (gf8Transport s t x) = x ∧
    gf8Transport s s x = x ∧
    gf8Transport t u (gf8Transport s t x) = gf8Transport s u x ∧
    gf8Transport .poly187 .poly11D x = gfniQwordLane kGfni187To11D 0#8 x ∧
    gf8Transport .poly187 .poly11D 0x02#8 = 0x34#8 ∧
    gf8Pow kMod11D 0x02#8 106 = 0x34#8 ∧
    gf8Transport .poly187 .poly11D (rsBeta kMod187 11) = rsBeta kMod11D 146 := by
  have hxor : gf8Transport s t (x ^^^ y) = gf8Transport s t x ^^^ gf8Transport s t y := by
    unfold gf8Transport reprForward reprInverse
    rw [gfniQwordLane_xor, gfniQwordLane_xor]
  have hunit : gf8Transport s t (reprUnit s) = reprUnit t := by
    unfold gf8Transport
    rw [reprForward_unit s]
    have h0 := (gf8_inverse_maps t (reprUnit t)).1
    rw [reprForward_unit t] at h0
    exact h0
  have hmul : gf8Transport s t (reprMul s x y) = reprMul t (gf8Transport s t x) (gf8Transport s t y) := by
    unfold gf8Transport
    rw [reprForward_mul s x y, reprInverse_mul t (reprForward s x) (reprForward s y)]
  have hcomp : ∀ a b c : GF8WireRepr, ∀ z : BitVec 8,
      gf8Transport b c (gf8Transport a b z) = gf8Transport a c z := by
    intro a b c z
    unfold gf8Transport
    rw [(gf8_inverse_maps b (reprForward a z)).2.1]
  have hid : ∀ a : GF8WireRepr, ∀ z : BitVec 8, gf8Transport a a z = z := by
    intro a z
    unfold gf8Transport
    exact (gf8_inverse_maps a z).1
  have hinv : gf8Transport t s (gf8Transport s t x) = x := by
    rw [hcomp s t s x, hid s x]
  have h187_11d : gf8Transport .poly187 .poly11D x = gfniQwordLane kGfni187To11D 0#8 x := by
    have hb : (List.range 8).all (fun i =>
        gf8Transport .poly187 .poly11D (bvBasis 8 i) ==
          gfniQwordLane kGfni187To11D 0#8 (bvBasis 8 i)) = true := by
      decide
    exact f2_linear_eq_of_basis
      (gf8Transport .poly187 .poly11D)
      (gfniQwordLane kGfni187To11D 0#8)
      (by unfold gf8Transport reprForward reprInverse; simp [gfniQwordLane_zero])
      (gfniQwordLane_zero _)
      (fun a b => by unfold gf8Transport reprForward reprInverse; simp [gfniQwordLane_xor])
      (gfniQwordLane_xor _)
      (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
      x
  have hbeta11 : rsBeta kMod187 11 = 0xad#8 := by
    unfold rsBeta
    rcases pow02_187_table with ⟨p1, p2, _, p8, _, _, _, _⟩
    change gf8Pow kMod187 0x02#8 (8 + (2 + 1)) = 0xad#8
    rw [gf8Pow_add, gf8Pow_add, p8, p2, p1]; decide
  have hbeta146 : rsBeta kMod11D 146 = 0x9a#8 := pow02_11D_table.2
  have hbeta_tr : gf8Transport .poly187 .poly11D (rsBeta kMod187 11) = rsBeta kMod11D 146 := by
    rw [hbeta11, hbeta146]; decide
  exact ⟨hxor, hunit, hmul, hinv, hid s x, hcomp s t u x, h187_11d,
         by decide, pow02_11D_table.1, hbeta_tr⟩

end BobcatBounds
