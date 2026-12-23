import BobcatBounds.Defs
import BobcatBounds.Fixtures
import BobcatBounds.GF8
import BobcatBounds.Verify
import BobcatBounds.OSD

/-!
  BobcatBounds/TPC.lean — `BOBCAT_2.0` Turbo Product Code (`eBCH` Chase-Pyndiah + Dual-Tail VTC)
  and QR Model 2 Multi-Block De-Interleaving & Atomic Commit Proofs (`Theorems 67..71`):
    - 67 `ebch_t2_quadratic_locator_iff`
    - 68 `tpc_product_distance_36`
    - 69 `tpc_gray_syndrome_extrinsic_sound`
    - 70 `tpc_dual_tail_vtc_sound`
    - 71 `qr_model2_deinterleave_bijection_atomic`
-/

namespace BobcatBounds

set_option maxRecDepth 200000

/-! ### 1. `GF(2^7)` (`0x89`) & `GF(2^8)` (`0x11D`) Algebraic Helpers and Artin–Schreier Solvers -/

private theorem bv_xor_cancel_mid {w : Nat} (a b c : BitVec w) :
    (a ^^^ b) ^^^ (b ^^^ c) = a ^^^ c := by
  ext i
  simp only [BitVec.getElem_xor]
  cases a[i] <;> cases b[i] <;> cases c[i] <;> rfl

private theorem gf7MulX_zero_tpc : gf7MulX 0#7 = 0#7 := rfl

private theorem gf7MulX_xor_tpc (a b : BitVec 7) :
    gf7MulX (a ^^^ b) = gf7MulX a ^^^ gf7MulX b := by
  unfold gf7MulX
  rw [bvBitMask_eq_ite, bvBitMask_eq_ite, bvBitMask_eq_ite,
      bv_shiftLeft_xor, bv_ite_xor_bit, bv_xor_xor_comm]

private theorem gf7IterMulX_zero_tpc : ∀ k : Nat, gf7IterMulX k 0#7 = 0#7
  | 0 => rfl
  | k + 1 => by simp [gf7IterMulX, gf7IterMulX_zero_tpc k, gf7MulX_zero_tpc]

private theorem gf7IterMulX_xor_tpc :
    ∀ (k : Nat) (a b : BitVec 7),
      gf7IterMulX k (a ^^^ b) = gf7IterMulX k a ^^^ gf7IterMulX k b
  | 0, _, _ => rfl
  | k + 1, a, b => by
      simp only [gf7IterMulX, gf7IterMulX_xor_tpc k a b, gf7MulX_xor_tpc]

private theorem gf7MulAux_zero_left_tpc (b : BitVec 7) :
    ∀ k : Nat, gf7MulAux 0#7 b k = 0#7
  | 0 => rfl
  | k + 1 => by simp [gf7MulAux, gf7MulAux_zero_left_tpc b k, gf7IterMulX_zero_tpc]

private theorem gf7MulAux_zero_right_tpc (a : BitVec 7) :
    ∀ k : Nat, gf7MulAux a 0#7 k = 0#7
  | 0 => rfl
  | k + 1 => by simp [gf7MulAux, gf7MulAux_zero_right_tpc a k, bvBitMask_eq_ite]

private theorem gf7MulAux_xor_left_tpc (a1 a2 b : BitVec 7) :
    ∀ k : Nat, gf7MulAux (a1 ^^^ a2) b k = gf7MulAux a1 b k ^^^ gf7MulAux a2 b k
  | 0 => by simp [gf7MulAux]
  | k + 1 => by
      simp only [gf7MulAux, bvBitMask_eq_ite, gf7IterMulX_xor_tpc,
                 gf7MulAux_xor_left_tpc a1 a2 b k]
      cases b.getLsbD k
      · simp
      · simp only [↓reduceIte, bv_xor_xor_comm]

private theorem gf7MulAux_xor_right_tpc (a b1 b2 : BitVec 7) :
    ∀ k : Nat, gf7MulAux a (b1 ^^^ b2) k = gf7MulAux a b1 k ^^^ gf7MulAux a b2 k
  | 0 => by simp [gf7MulAux]
  | k + 1 => by
      simp only [gf7MulAux, bvBitMask_eq_ite, bv_ite_xor_bit,
                 gf7MulAux_xor_right_tpc a b1 b2 k, bv_xor_xor_comm]

private theorem gf7Mul_zero_left_tpc (b : BitVec 7) : gf7Mul 0#7 b = 0#7 :=
  gf7MulAux_zero_left_tpc b 7

private theorem gf7Mul_zero_right_tpc (a : BitVec 7) : gf7Mul a 0#7 = 0#7 :=
  gf7MulAux_zero_right_tpc a 7

private theorem gf7Mul_xor_left_tpc (a1 a2 b : BitVec 7) :
    gf7Mul (a1 ^^^ a2) b = gf7Mul a1 b ^^^ gf7Mul a2 b :=
  gf7MulAux_xor_left_tpc a1 a2 b 7

private theorem gf7Mul_xor_right_tpc (a b1 b2 : BitVec 7) :
    gf7Mul a (b1 ^^^ b2) = gf7Mul a b1 ^^^ gf7Mul a b2 :=
  gf7MulAux_xor_right_tpc a b1 b2 7

private theorem cert_gf7_comm_tpc :
    (List.range 7).all (fun i =>
      (List.range 7).all (fun j =>
        gf7Mul (bvBasis 7 i) (bvBasis 7 j) == gf7Mul (bvBasis 7 j) (bvBasis 7 i))) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_comm_tpc (a b : BitVec 7) : gf7Mul a b = gf7Mul b a :=
  f2_bilinear_eq_of_basis
    gf7Mul (fun x y => gf7Mul y x)
    gf7Mul_zero_left_tpc gf7Mul_zero_right_tpc
    gf7Mul_zero_right_tpc gf7Mul_zero_left_tpc
    gf7Mul_xor_left_tpc (fun x1 x2 y => gf7Mul_xor_right_tpc y x1 x2)
    gf7Mul_xor_right_tpc (fun x y1 y2 => gf7Mul_xor_left_tpc y1 y2 x)
    (fun i hi j hj =>
      beq_iff_eq.mp (of_range_all (of_range_all cert_gf7_comm_tpc i hi) j hj))
    a b

private theorem cert_gf7_assoc_tpc :
    (List.range 7).all (fun k =>
      (List.range 7).all (fun i =>
        (List.range 7).all (fun j =>
          gf7Mul (gf7Mul (bvBasis 7 i) (bvBasis 7 j)) (bvBasis 7 k) ==
            gf7Mul (bvBasis 7 i) (gf7Mul (bvBasis 7 j) (bvBasis 7 k))))) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_assoc_tpc (a b c : BitVec 7) :
    gf7Mul (gf7Mul a b) c = gf7Mul a (gf7Mul b c) := by
  have hBasisC : ∀ k, k < 7 →
      gf7Mul (gf7Mul a b) (bvBasis 7 k) = gf7Mul a (gf7Mul b (bvBasis 7 k)) := by
    intro k hk
    exact f2_bilinear_eq_of_basis
      (fun x y => gf7Mul (gf7Mul x y) (bvBasis 7 k))
      (fun x y => gf7Mul x (gf7Mul y (bvBasis 7 k)))
      (fun _ => by simp [gf7Mul_zero_left_tpc])
      (fun _ => by simp [gf7Mul_zero_left_tpc])
      (fun _ => by simp [gf7Mul_zero_right_tpc, gf7Mul_zero_left_tpc])
      (fun _ => by simp [gf7Mul_zero_left_tpc, gf7Mul_zero_right_tpc])
      (fun _ _ _ => by simp [gf7Mul_xor_left_tpc])
      (fun _ _ _ => by simp [gf7Mul_xor_left_tpc])
      (fun _ _ _ => by simp [gf7Mul_xor_right_tpc, gf7Mul_xor_left_tpc])
      (fun _ _ _ => by simp [gf7Mul_xor_left_tpc, gf7Mul_xor_right_tpc])
      (fun i hi j hj =>
        beq_iff_eq.mp (of_range_all (of_range_all (of_range_all cert_gf7_assoc_tpc k hk) i hi) j hj))
      a b
  exact f2_linear_eq_of_basis
    (fun z => gf7Mul (gf7Mul a b) z)
    (fun z => gf7Mul a (gf7Mul b z))
    (by simp [gf7Mul_zero_right_tpc])
    (by simp [gf7Mul_zero_right_tpc])
    (fun _ _ => by simp [gf7Mul_xor_right_tpc])
    (fun _ _ => by simp [gf7Mul_xor_right_tpc])
    hBasisC
    c

private theorem cert_gf7_one_right_tpc :
    (List.range 7).all (fun i => gf7Mul (bvBasis 7 i) 1#7 == bvBasis 7 i) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_one_right_tpc (a : BitVec 7) : gf7Mul a 1#7 = a :=
  f2_linear_eq_of_basis
    (fun x => gf7Mul x 1#7) (fun x => x)
    (gf7Mul_zero_left_tpc 1#7) rfl
    (fun x1 x2 => gf7Mul_xor_left_tpc x1 x2 1#7) (fun _ _ => rfl)
    (fun i hi => beq_iff_eq.mp (of_range_all cert_gf7_one_right_tpc i hi))
    a

private theorem gf7Mul_one_left_tpc (a : BitVec 7) : gf7Mul 1#7 a = a := by
  rw [gf7Mul_comm_tpc, gf7Mul_one_right_tpc]

private theorem gf7Pow_add_tpc (x : BitVec 7) :
    ∀ e1 e2 : Nat, gf7Pow x (e1 + e2) = gf7Mul (gf7Pow x e1) (gf7Pow x e2)
  | 0, _ => by simp [gf7Pow, gf7Mul_one_left_tpc]
  | e1 + 1, e2 => by
      rw [Nat.succ_add, gf7Pow, gf7Pow, gf7Pow_add_tpc x e1 e2, gf7Mul_assoc_tpc]

private def gf7InvFast_tpc (a : BitVec 7) : BitVec 7 :=
  let a2 := gf7Mul a a
  let a4 := gf7Mul a2 a2
  let a8 := gf7Mul a4 a4
  let a16 := gf7Mul a8 a8
  let a32 := gf7Mul a16 a16
  let a64 := gf7Mul a32 a32
  gf7Mul a64 (gf7Mul a32 (gf7Mul a16 (gf7Mul a8 (gf7Mul a4 a2))))

private theorem gf7InvFast_eq_pow126 (a : BitVec 7) :
    gf7InvFast_tpc a = gf7Pow a 126 := by
  unfold gf7InvFast_tpc
  have h1 : gf7Pow a 1 = a := by change gf7Mul a 1#7 = a; exact gf7Mul_one_right_tpc a
  have h2 : gf7Mul a a = gf7Pow a 2 := by
    have := gf7Pow_add_tpc a 1 1; rw [h1] at this; exact this.symm
  have h4 : gf7Mul (gf7Pow a 2) (gf7Pow a 2) = gf7Pow a 4 := (gf7Pow_add_tpc a 2 2).symm
  have h8 : gf7Mul (gf7Pow a 4) (gf7Pow a 4) = gf7Pow a 8 := (gf7Pow_add_tpc a 4 4).symm
  have h16 : gf7Mul (gf7Pow a 8) (gf7Pow a 8) = gf7Pow a 16 := (gf7Pow_add_tpc a 8 8).symm
  have h32 : gf7Mul (gf7Pow a 16) (gf7Pow a 16) = gf7Pow a 32 := (gf7Pow_add_tpc a 16 16).symm
  have h64 : gf7Mul (gf7Pow a 32) (gf7Pow a 32) = gf7Pow a 64 := (gf7Pow_add_tpc a 32 32).symm
  dsimp only
  rw [h2, h4, h8, h16, h32, h64,
      ← gf7Pow_add_tpc, ← gf7Pow_add_tpc, ← gf7Pow_add_tpc,
      ← gf7Pow_add_tpc, ← gf7Pow_add_tpc]

private theorem cert_gf7_inv_tpc :
    (List.range 128).all (fun n =>
      n == 0 || (gf7Mul (BitVec.ofNat 7 n) (gf7InvFast_tpc (BitVec.ofNat 7 n)) == 1#7)) = true :=
  @Eq.refl Bool true

private theorem gf7Mul_inv_right_tpc {a : BitVec 7} (ha : a ≠ 0#7) :
    gf7Mul a (gf7Inv a) = 1#7 := by
  unfold gf7Inv
  rw [beq_false_of_ne ha]
  simp only [Bool.false_eq_true, ↓reduceIte, ← gf7InvFast_eq_pow126]
  have hAll := of_range_all cert_gf7_inv_tpc a.toNat a.isLt
  have hEqBv : BitVec.ofNat 7 a.toNat = a := BitVec.eq_of_toNat_eq (by simp)
  rw [hEqBv] at hAll
  have hNz : (a.toNat == 0) = false :=
    beq_false_of_ne (fun h0 => ha (BitVec.eq_of_toNat_eq h0))
  rw [hNz, Bool.false_or] at hAll
  exact beq_iff_eq.mp hAll

private theorem gf7_no_zero_divisors_tpc {a b : BitVec 7} (h : gf7Mul a b = 0#7) :
    a = 0#7 ∨ b = 0#7 := by
  by_cases ha : a = 0#7
  · exact Or.inl ha
  · right
    have hInv := gf7Mul_inv_right_tpc ha
    calc b = gf7Mul 1#7 b := (gf7Mul_one_left_tpc b).symm
      _ = gf7Mul (gf7Mul (gf7Inv a) a) b := by rw [gf7Mul_comm_tpc (gf7Inv a) a, hInv]
      _ = gf7Mul (gf7Inv a) (gf7Mul a b) := gf7Mul_assoc_tpc _ _ _
      _ = gf7Mul (gf7Inv a) 0#7 := by rw [h]
      _ = 0#7 := gf7Mul_zero_right_tpc _

private theorem mem_11D_moduli : (0x11D#16 : BitVec 16) ∈ kGf8AllModuli := by
  decide

private theorem gf8Mul_inv_right_11D {a : BitVec 8} (ha : a ≠ 0#8) :
    gf8Mul 0x11D#16 a (gf8Inv 0x11D#16 a) = 1#8 := by
  rcases (gf8_mul_inverse 0x11D#16 mem_11D_moduli).2.2.2.2 a ha with ⟨hInvEq, hMul1⟩
  rw [hInvEq]
  exact hMul1

private theorem gf8_no_zero_divisors_11D {a b : BitVec 8}
    (h : gf8Mul 0x11D#16 a b = 0#8) : a = 0#8 ∨ b = 0#8 :=
  (gf8Mul_eq_zero_iff mem_11D_moduli a b).mp h

private theorem gf7_sq_xor (a b : BitVec 7) :
    gf7Mul (a ^^^ b) (a ^^^ b) = gf7Mul a a ^^^ gf7Mul b b := by
  rw [gf7Mul_xor_left_tpc, gf7Mul_xor_right_tpc, gf7Mul_xor_right_tpc,
      gf7Mul_comm_tpc b a, bv_xor_cancel_mid]

private theorem gf8_sq_xor_11D (a b : BitVec 8) :
    gf8Mul 0x11D#16 (a ^^^ b) (a ^^^ b) =
      gf8Mul 0x11D#16 a a ^^^ gf8Mul 0x11D#16 b b := by
  rw [gf8Mul_xor_left, gf8Mul_xor_right, gf8Mul_xor_right,
      gf8Mul_comm 0x11D#16 b a, bv_xor_cancel_mid]

private def gf7TraceFast (x : BitVec 7) : BitVec 7 :=
  let x2 := gf7Mul x x
  let x4 := gf7Mul x2 x2
  let x8 := gf7Mul x4 x4
  let x16 := gf7Mul x8 x8
  let x32 := gf7Mul x16 x16
  let x64 := gf7Mul x32 x32
  0#7 ^^^ x ^^^ x2 ^^^ x4 ^^^ x8 ^^^ x16 ^^^ x32 ^^^ x64

private theorem gf7TraceElem_eq_fast (x : BitVec 7) :
    gf7TraceElem x = gf7TraceFast x := by
  unfold gf7TraceElem gf7TraceFast
  have h1 : gf7Pow x 1 = x := by change gf7Mul x 1#7 = x; exact gf7Mul_one_right_tpc x
  have h2 : gf7Mul x x = gf7Pow x 2 := by
    change gf7Mul x x = gf7Pow x (1 + 1); rw [gf7Pow_add_tpc, h1]
  have h4 : gf7Mul (gf7Pow x 2) (gf7Pow x 2) = gf7Pow x 4 :=
    (gf7Pow_add_tpc x 2 2).symm
  have h8 : gf7Mul (gf7Pow x 4) (gf7Pow x 4) = gf7Pow x 8 :=
    (gf7Pow_add_tpc x 4 4).symm
  have h16 : gf7Mul (gf7Pow x 8) (gf7Pow x 8) = gf7Pow x 16 :=
    (gf7Pow_add_tpc x 8 8).symm
  have h32 : gf7Mul (gf7Pow x 16) (gf7Pow x 16) = gf7Pow x 32 :=
    (gf7Pow_add_tpc x 16 16).symm
  have h64 : gf7Mul (gf7Pow x 32) (gf7Pow x 32) = gf7Pow x 64 :=
    (gf7Pow_add_tpc x 32 32).symm
  have hR7 : List.range 7 = [0, 1, 2, 3, 4, 5, 6] := rfl
  rw [hR7]
  dsimp only [List.foldl]
  change 0#7 ^^^ gf7Pow x 1 ^^^ gf7Pow x 2 ^^^ gf7Pow x 4 ^^^
         gf7Pow x 8 ^^^ gf7Pow x 16 ^^^ gf7Pow x 32 ^^^ gf7Pow x 64 = _
  rw [h1, h2, h4, h8, h16, h32, h64]

private theorem gf7Pow_two_k_xor :
    ∀ (k : Nat) (a b : BitVec 7),
      gf7Pow (a ^^^ b) (1 <<< k) = gf7Pow a (1 <<< k) ^^^ gf7Pow b (1 <<< k)
  | 0, a, b => by
      change gf7Mul (a ^^^ b) 1#7 = gf7Mul a 1#7 ^^^ gf7Mul b 1#7
      rw [gf7Mul_one_right_tpc, gf7Mul_one_right_tpc, gf7Mul_one_right_tpc]
  | k + 1, a, b => by
      have hShift : 1 <<< (k + 1) = (1 <<< k) + (1 <<< k) := by
        rw [Nat.shiftLeft_eq, Nat.shiftLeft_eq, Nat.pow_succ]
        omega
      rw [hShift, gf7Pow_add_tpc, gf7Pow_add_tpc, gf7Pow_add_tpc,
          gf7Pow_two_k_xor k a b, gf7_sq_xor]

private theorem gf7TraceElem_zero : gf7TraceElem 0#7 = 0#7 := by
  rw [gf7TraceElem_eq_fast]; rfl

private theorem gf7TraceElem_xor (a b : BitVec 7) :
    gf7TraceElem (a ^^^ b) = gf7TraceElem a ^^^ gf7TraceElem b := by
  unfold gf7TraceElem
  have hFold : ∀ (ks : List Nat) (accA accB : BitVec 7),
      ks.foldl (fun acc k => acc ^^^ gf7Pow (a ^^^ b) (1 <<< k)) (accA ^^^ accB) =
        ks.foldl (fun acc k => acc ^^^ gf7Pow a (1 <<< k)) accA ^^^
        ks.foldl (fun acc k => acc ^^^ gf7Pow b (1 <<< k)) accB := by
    intro ks
    induction ks with
    | nil => intro _ _; rfl
    | cons k kr ih =>
        intro accA accB
        simp only [List.foldl_cons, gf7Pow_two_k_xor k a b]
        rw [← ih (accA ^^^ gf7Pow a (1 <<< k)) (accB ^^^ gf7Pow b (1 <<< k)), bv_xor_xor_comm]
  exact hFold (List.range 7) 0#7 0#7

private theorem cert_gf7_trace_basis :
    (List.range 7).all (fun k =>
      gf7TraceFast (bvBasis 7 k) == (if k == 0 then 1#7 else 0#7)) = true :=
  @Eq.refl Bool true

private theorem gf7TraceElem_eq_lsb0 (x : BitVec 7) :
    gf7TraceElem x = (if x.getLsbD 0 then 1#7 else 0#7) := by
  apply f2_linear_eq_of_basis
    gf7TraceElem
    (fun v => if v.getLsbD 0 then 1#7 else 0#7)
    gf7TraceElem_zero
    (by simp)
    gf7TraceElem_xor
    (fun a b => bv_ite_xor_bit a b 0 1#7)
  intro k hk
  rw [gf7TraceElem_eq_fast]
  have hB := beq_iff_eq.mp (of_range_all cert_gf7_trace_basis k hk)
  rw [hB]
  cases k with
  | zero => rfl
  | succ k' =>
      have hBitF : (bvBasis 7 (k' + 1)).getLsbD 0 = false := by
        unfold bvBasis
        simp
      rw [hBitF]
      rfl

private theorem gf7Trace_eq_lsb0 (x : BitVec 7) :
    gf7Trace x = x.getLsbD 0 := by
  unfold gf7Trace
  rw [gf7TraceElem_eq_lsb0 x]
  cases x.getLsbD 0 <;> rfl

private theorem cert_gf7_trace_sq_basis :
    (List.range 7).all (fun k =>
      let b := bvBasis 7 k
      gf7TraceFast (gf7Mul b b) == gf7TraceFast b) = true :=
  @Eq.refl Bool true

private theorem gf7TraceElem_sq (x : BitVec 7) :
    gf7TraceElem (gf7Mul x x) = gf7TraceElem x :=
  f2_linear_eq_of_basis
    (fun v => gf7TraceElem (gf7Mul v v))
    gf7TraceElem
    (by rw [gf7Mul_zero_left_tpc, gf7TraceElem_zero])
    gf7TraceElem_zero
    (fun a b => by rw [gf7_sq_xor, gf7TraceElem_xor])
    gf7TraceElem_xor
    (fun k hk => by
      rw [gf7TraceElem_eq_fast, gf7TraceElem_eq_fast]
      exact beq_iff_eq.mp (of_range_all cert_gf7_trace_sq_basis k hk))
    x

private theorem gf7ArtinRootZ0_zero : gf7ArtinRootZ0 0#7 = 0#7 := rfl

private theorem gf7ArtinRootZ0_xor (a b : BitVec 7) :
    gf7ArtinRootZ0 (a ^^^ b) = gf7ArtinRootZ0 a ^^^ gf7ArtinRootZ0 b := by
  unfold gf7ArtinRootZ0
  have hFold : ∀ (ks : List (Fin 7)) (accA accB : BitVec 7),
      ks.foldl (fun acc k => if (a ^^^ b).getLsbD k.val then acc ^^^ kGf7ArtinBasis k else acc)
        (accA ^^^ accB) =
      ks.foldl (fun acc k => if a.getLsbD k.val then acc ^^^ kGf7ArtinBasis k else acc) accA ^^^
      ks.foldl (fun acc k => if b.getLsbD k.val then acc ^^^ kGf7ArtinBasis k else acc) accB := by
    intro ks
    induction ks with
    | nil => intro _ _; rfl
    | cons k kr ih =>
        intro accA accB
        simp only [List.foldl_cons]
        have hBit : (a ^^^ b).getLsbD k.val = xor (a.getLsbD k.val) (b.getLsbD k.val) := BitVec.getLsbD_xor
        cases ha : a.getLsbD k.val <;> cases hb : b.getLsbD k.val
        · have h0 : (a ^^^ b).getLsbD k.val = false := by rw [hBit, ha, hb]; rfl
          simp only [h0, Bool.false_eq_true, ↓reduceIte]
          exact ih accA accB
        · have h1 : (a ^^^ b).getLsbD k.val = true := by rw [hBit, ha, hb]; rfl
          simp only [h1, Bool.false_eq_true, ↓reduceIte]
          rw [BitVec.xor_assoc accA accB (kGf7ArtinBasis k)]
          exact ih accA (accB ^^^ kGf7ArtinBasis k)
        · have h1 : (a ^^^ b).getLsbD k.val = true := by rw [hBit, ha, hb]; rfl
          simp only [h1, Bool.false_eq_true, ↓reduceIte]
          have hSw : accA ^^^ accB ^^^ kGf7ArtinBasis k = (accA ^^^ kGf7ArtinBasis k) ^^^ accB := by
            rw [BitVec.xor_assoc, BitVec.xor_comm accB (kGf7ArtinBasis k), ← BitVec.xor_assoc]
          rw [hSw]
          exact ih (accA ^^^ kGf7ArtinBasis k) accB
        · have h0 : (a ^^^ b).getLsbD k.val = false := by rw [hBit, ha, hb]; rfl
          simp only [h0, Bool.false_eq_true, ↓reduceIte]
          have hSw : accA ^^^ accB = (accA ^^^ kGf7ArtinBasis k) ^^^ (accB ^^^ kGf7ArtinBasis k) := by
            rw [bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
          rw [hSw]
          exact ih (accA ^^^ kGf7ArtinBasis k) (accB ^^^ kGf7ArtinBasis k)
  exact hFold (List.finRange 7) 0#7 0#7

private theorem cert_gf7_artin_basis :
    (List.range 7).all (fun k =>
      let b := bvBasis 7 k
      let z := gf7ArtinRootZ0 b
      (!(z.getLsbD 0)) &&
      ((gf7Mul z z ^^^ z) == (if b.getLsbD 0 then b ^^^ 1#7 else b))) = true :=
  @Eq.refl Bool true

private theorem gf7ArtinRootZ0_spec (c : BitVec 7) :
    (gf7ArtinRootZ0 c).getLsbD 0 = false ∧
    (gf7Mul (gf7ArtinRootZ0 c) (gf7ArtinRootZ0 c) ^^^ gf7ArtinRootZ0 c) =
      (if gf7Trace c then c ^^^ 1#7 else c) := by
  have hLsb : (if (gf7ArtinRootZ0 c).getLsbD 0 then 1#7 else 0#7) = 0#7 := by
    apply f2_linear_eq_of_basis
      (fun v => if (gf7ArtinRootZ0 v).getLsbD 0 then 1#7 else 0#7)
      (fun _ => 0#7)
      rfl rfl
      (fun a b => by rw [gf7ArtinRootZ0_xor]; exact bv_ite_xor_bit _ _ 0 1#7)
      (fun _ _ => rfl)
    intro k hk
    have hRow := (Bool.and_eq_true _ _).mp (of_range_all cert_gf7_artin_basis k hk)
    cases hBit : (gf7ArtinRootZ0 (bvBasis 7 k)).getLsbD 0 with
    | false => rfl
    | true => rw [hBit] at hRow; nomatch hRow.1
  have hBit0 : (gf7ArtinRootZ0 c).getLsbD 0 = false := by
    cases hb : (gf7ArtinRootZ0 c).getLsbD 0 with
    | false => rfl
    | true => rw [hb] at hLsb; nomatch hLsb
  refine ⟨hBit0, ?_⟩
  rw [gf7Trace_eq_lsb0 c]
  have hEqFn : (if c.getLsbD 0 then c ^^^ 1#7 else c) =
      (c ^^^ (if c.getLsbD 0 then 1#7 else 0#7)) := by
    cases c.getLsbD 0 <;> simp
  rw [hEqFn]
  exact f2_linear_eq_of_basis
    (fun v => gf7Mul (gf7ArtinRootZ0 v) (gf7ArtinRootZ0 v) ^^^ gf7ArtinRootZ0 v)
    (fun v => v ^^^ (if v.getLsbD 0 then 1#7 else 0#7))
    rfl rfl
    (fun a b => by
      rw [gf7ArtinRootZ0_xor, gf7_sq_xor, bv_xor_xor_comm])
    (fun a b => by
      rw [bv_ite_xor_bit a b 0 1#7, bv_xor_xor_comm])
    (fun k hk => by
      have hRow := (Bool.and_eq_true _ _).mp (of_range_all cert_gf7_artin_basis k hk)
      have hEq := beq_iff_eq.mp hRow.2
      rw [hEq]
      cases (bvBasis 7 k).getLsbD 0 <;> simp)
    c

-- Analogous 8-basis F2-linear Artin-Schreier + Trace lemmas over GF(2^8) (`0x11D`)
private theorem gf8Pow_add_11D (x : BitVec 8) :
    ∀ e1 e2 : Nat, gf8Pow 0x11D#16 x (e1 + e2) =
      gf8Mul 0x11D#16 (gf8Pow 0x11D#16 x e1) (gf8Pow 0x11D#16 x e2)
  | 0, _ => by simp [gf8Pow, gf8Mul_one_left]
  | e1 + 1, e2 => by
      rw [Nat.succ_add, gf8Pow, gf8Pow, gf8Pow_add_11D x e1 e2,
          (gf8_mul_inverse 0x11D#16 mem_11D_moduli).1]

private def gf8TraceFast11D (x : BitVec 8) : BitVec 8 :=
  let x2 := gf8Mul 0x11D#16 x x
  let x4 := gf8Mul 0x11D#16 x2 x2
  let x8 := gf8Mul 0x11D#16 x4 x4
  let x16 := gf8Mul 0x11D#16 x8 x8
  let x32 := gf8Mul 0x11D#16 x16 x16
  let x64 := gf8Mul 0x11D#16 x32 x32
  let x128 := gf8Mul 0x11D#16 x64 x64
  x ^^^ x2 ^^^ x4 ^^^ x8 ^^^ x16 ^^^ x32 ^^^ x64 ^^^ x128

private theorem gf8TraceByte_11D_eq_fast (x : BitVec 8) :
    gf8TraceByte 0x11D#16 x = gf8TraceFast11D x := rfl

private theorem gf8TraceByte_11D_zero : gf8TraceByte 0x11D#16 0#8 = 0#8 := rfl

private theorem gf8IterSq_11D_xor :
    ∀ (k : Nat) (a b : BitVec 8),
      gf8IterSq 0x11D#16 k (a ^^^ b) =
        gf8IterSq 0x11D#16 k a ^^^ gf8IterSq 0x11D#16 k b
  | 0, _, _ => rfl
  | k + 1, a, b => by
      simp only [gf8IterSq, gf8IterSq_11D_xor k a b, gf8_sq_xor_11D]

private theorem gf8TraceByte_11D_xor (a b : BitVec 8) :
    gf8TraceByte 0x11D#16 (a ^^^ b) =
      gf8TraceByte 0x11D#16 a ^^^ gf8TraceByte 0x11D#16 b := by
  have hFoldEq : ∀ x : BitVec 8,
      gf8TraceByte 0x11D#16 x =
        (List.range 8).foldl (fun acc k => acc ^^^ gf8IterSq 0x11D#16 k x) 0#8 := by
    intro x
    have hR8 : List.range 8 = [0, 1, 2, 3, 4, 5, 6, 7] := rfl
    rw [hR8]
    dsimp only [List.foldl]
    rw [BitVec.zero_xor]
    rfl
  rw [hFoldEq (a ^^^ b), hFoldEq a, hFoldEq b]
  have hFold : ∀ (ks : List Nat) (accA accB : BitVec 8),
      ks.foldl (fun acc k => acc ^^^ gf8IterSq 0x11D#16 k (a ^^^ b)) (accA ^^^ accB) =
        ks.foldl (fun acc k => acc ^^^ gf8IterSq 0x11D#16 k a) accA ^^^
        ks.foldl (fun acc k => acc ^^^ gf8IterSq 0x11D#16 k b) accB := by
    intro ks
    induction ks with
    | nil => intro _ _; rfl
    | cons k kr ih =>
        intro accA accB
        simp only [List.foldl_cons, gf8IterSq_11D_xor k a b]
        rw [← ih (accA ^^^ gf8IterSq 0x11D#16 k a)
                 (accB ^^^ gf8IterSq 0x11D#16 k b), bv_xor_xor_comm]
  exact hFold (List.range 8) 0#8 0#8

private theorem cert_gf8_trace_11D_basis :
    (List.range 8).all (fun k =>
      gf8TraceFast11D (bvBasis 8 k) == (if k == 5 then 1#8 else 0#8)) = true :=
  @Eq.refl Bool true

private theorem gf8TraceByte_11D_eq_lsb5 (x : BitVec 8) :
    gf8TraceByte 0x11D#16 x = (if x.getLsbD 5 then 1#8 else 0#8) := by
  apply f2_linear_eq_of_basis
    (gf8TraceByte 0x11D#16)
    (fun v => if v.getLsbD 5 then 1#8 else 0#8)
    gf8TraceByte_11D_zero
    (by simp)
    gf8TraceByte_11D_xor
    (fun a b => bv_ite_xor_bit a b 5 1#8)
  intro k hk
  rw [gf8TraceByte_11D_eq_fast]
  have hB := beq_iff_eq.mp (of_range_all cert_gf8_trace_11D_basis k hk)
  rw [hB]
  have hBit : (bvBasis 8 k).getLsbD 5 = (k == 5) := by
    unfold bvBasis
    rcases ( by omega : k = 0 ∨ k = 1 ∨ k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 ) with
      rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> rfl
  rw [hBit]

private theorem gf8Trace11D_eq_lsb5 (x : BitVec 8) :
    gf8Trace11D x = x.getLsbD 5 := by
  unfold gf8Trace11D
  rw [gf8TraceByte_11D_eq_lsb5 x]
  cases x.getLsbD 5 <;> rfl

private theorem cert_gf8_trace_sq_11D_basis :
    (List.range 8).all (fun k =>
      let b := bvBasis 8 k
      gf8TraceFast11D (gf8Mul 0x11D#16 b b) == gf8TraceFast11D b) = true :=
  @Eq.refl Bool true

private theorem gf8TraceByte_11D_sq (x : BitVec 8) :
    gf8TraceByte 0x11D#16 (gf8Mul 0x11D#16 x x) = gf8TraceByte 0x11D#16 x :=
  f2_linear_eq_of_basis
    (fun v => gf8TraceByte 0x11D#16 (gf8Mul 0x11D#16 v v))
    (gf8TraceByte 0x11D#16)
    (by rw [gf8Mul_zero_left, gf8TraceByte_11D_zero])
    gf8TraceByte_11D_zero
    (fun a b => by rw [gf8_sq_xor_11D, gf8TraceByte_11D_xor])
    gf8TraceByte_11D_xor
    (fun k hk => by
      rw [gf8TraceByte_11D_eq_fast, gf8TraceByte_11D_eq_fast]
      exact beq_iff_eq.mp (of_range_all cert_gf8_trace_sq_11D_basis k hk))
    x

private theorem gf8ArtinRootZ0_11D_zero : gf8ArtinRootZ0_11D 0#8 = 0#8 := rfl

private theorem gf8ArtinRootZ0_11D_xor (a b : BitVec 8) :
    gf8ArtinRootZ0_11D (a ^^^ b) = gf8ArtinRootZ0_11D a ^^^ gf8ArtinRootZ0_11D b := by
  unfold gf8ArtinRootZ0_11D
  have hFold : ∀ (ks : List (Fin 8)) (accA accB : BitVec 8),
      ks.foldl (fun acc k => if (a ^^^ b).getLsbD k.val then acc ^^^ kGf8ArtinBasis11D k else acc)
        (accA ^^^ accB) =
      ks.foldl (fun acc k => if a.getLsbD k.val then acc ^^^ kGf8ArtinBasis11D k else acc) accA ^^^
      ks.foldl (fun acc k => if b.getLsbD k.val then acc ^^^ kGf8ArtinBasis11D k else acc) accB := by
    intro ks
    induction ks with
    | nil => intro _ _; rfl
    | cons k kr ih =>
        intro accA accB
        simp only [List.foldl_cons]
        have hBit : (a ^^^ b).getLsbD k.val = xor (a.getLsbD k.val) (b.getLsbD k.val) := BitVec.getLsbD_xor
        cases ha : a.getLsbD k.val <;> cases hb : b.getLsbD k.val
        · have h0 : (a ^^^ b).getLsbD k.val = false := by rw [hBit, ha, hb]; rfl
          simp only [h0, Bool.false_eq_true, ↓reduceIte]
          exact ih accA accB
        · have h1 : (a ^^^ b).getLsbD k.val = true := by rw [hBit, ha, hb]; rfl
          simp only [h1, Bool.false_eq_true, ↓reduceIte]
          rw [BitVec.xor_assoc accA accB (kGf8ArtinBasis11D k)]
          exact ih accA (accB ^^^ kGf8ArtinBasis11D k)
        · have h1 : (a ^^^ b).getLsbD k.val = true := by rw [hBit, ha, hb]; rfl
          simp only [h1, Bool.false_eq_true, ↓reduceIte]
          have hSw : accA ^^^ accB ^^^ kGf8ArtinBasis11D k =
              (accA ^^^ kGf8ArtinBasis11D k) ^^^ accB := by
            rw [BitVec.xor_assoc, BitVec.xor_comm accB (kGf8ArtinBasis11D k), ← BitVec.xor_assoc]
          rw [hSw]
          exact ih (accA ^^^ kGf8ArtinBasis11D k) accB
        · have h0 : (a ^^^ b).getLsbD k.val = false := by rw [hBit, ha, hb]; rfl
          simp only [h0, Bool.false_eq_true, ↓reduceIte]
          have hSw : accA ^^^ accB =
              (accA ^^^ kGf8ArtinBasis11D k) ^^^ (accB ^^^ kGf8ArtinBasis11D k) := by
            rw [bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
          rw [hSw]
          exact ih (accA ^^^ kGf8ArtinBasis11D k) (accB ^^^ kGf8ArtinBasis11D k)
  exact hFold (List.finRange 8) 0#8 0#8

private theorem cert_gf8_artin_11D_basis :
    (List.range 8).all (fun k =>
      let b := bvBasis 8 k
      let z := gf8ArtinRootZ0_11D b
      (!(z.getLsbD 0)) &&
      ((gf8Mul 0x11D#16 z z ^^^ z) == (if b.getLsbD 5 then b ^^^ 0x20#8 else b))) = true :=
  @Eq.refl Bool true

private theorem gf8ArtinRootZ0_11D_spec (c : BitVec 8) :
    (gf8ArtinRootZ0_11D c).getLsbD 0 = false ∧
    (gf8Mul 0x11D#16 (gf8ArtinRootZ0_11D c) (gf8ArtinRootZ0_11D c) ^^^ gf8ArtinRootZ0_11D c) =
      (if gf8Trace11D c then c ^^^ 0x20#8 else c) := by
  have hLsb : (if (gf8ArtinRootZ0_11D c).getLsbD 0 then 1#8 else 0#8) = 0#8 := by
    apply f2_linear_eq_of_basis
      (fun v => if (gf8ArtinRootZ0_11D v).getLsbD 0 then 1#8 else 0#8)
      (fun _ => 0#8)
      rfl rfl
      (fun a b => by rw [gf8ArtinRootZ0_11D_xor]; exact bv_ite_xor_bit _ _ 0 1#8)
      (fun _ _ => rfl)
    intro k hk
    have hRow := (Bool.and_eq_true _ _).mp (of_range_all cert_gf8_artin_11D_basis k hk)
    cases hBit : (gf8ArtinRootZ0_11D (bvBasis 8 k)).getLsbD 0 with
    | false => rfl
    | true => rw [hBit] at hRow; nomatch hRow.1
  have hBit0 : (gf8ArtinRootZ0_11D c).getLsbD 0 = false := by
    cases hb : (gf8ArtinRootZ0_11D c).getLsbD 0 with
    | false => rfl
    | true => rw [hb] at hLsb; nomatch hLsb
  refine ⟨hBit0, ?_⟩
  rw [gf8Trace11D_eq_lsb5 c]
  have hEqFn : (if c.getLsbD 5 then c ^^^ 0x20#8 else c) =
      (c ^^^ (if c.getLsbD 5 then 0x20#8 else 0#8)) := by
    cases c.getLsbD 5 <;> simp
  rw [hEqFn]
  exact f2_linear_eq_of_basis
    (fun v => gf8Mul 0x11D#16 (gf8ArtinRootZ0_11D v) (gf8ArtinRootZ0_11D v) ^^^ gf8ArtinRootZ0_11D v)
    (fun v => v ^^^ (if v.getLsbD 5 then 0x20#8 else 0#8))
    rfl rfl
    (fun a b => by
      rw [gf8ArtinRootZ0_11D_xor, gf8_sq_xor_11D, bv_xor_xor_comm])
    (fun a b => by
      rw [bv_ite_xor_bit a b 5 0x20#8, bv_xor_xor_comm])
    (fun k hk => by
      have hRow := (Bool.and_eq_true _ _).mp (of_range_all cert_gf8_artin_11D_basis k hk)
      have hEq := beq_iff_eq.mp hRow.2
      rw [hEq]
      cases (bvBasis 8 k).getLsbD 5 <;> simp)
    c

-- Universal characteristic-2 ring algebra over BitVec w
private structure Char2FieldOps (w : Nat) where
  mul : BitVec w → BitVec w → BitVec w
  inv : BitVec w → BitVec w
  one : BitVec w
  one_ne_zero : one ≠ 0#w
  mul_comm : ∀ a b, mul a b = mul b a
  mul_assoc : ∀ a b c, mul (mul a b) c = mul a (mul b c)
  mul_xor_left : ∀ a b c, mul (a ^^^ b) c = mul a c ^^^ mul b c
  mul_xor_right : ∀ a b c, mul a (b ^^^ c) = mul a b ^^^ mul a c
  mul_one_left : ∀ a, mul one a = a
  mul_one_right : ∀ a, mul a one = a
  mul_zero_left : ∀ a, mul 0#w a = 0#w
  mul_zero_right : ∀ a, mul a 0#w = 0#w
  mul_inv_right : ∀ a, a ≠ 0#w → mul a (inv a) = one
  no_zero_div : ∀ a b, mul a b = 0#w → a = 0#w ∨ b = 0#w

private def gf7FieldOps : Char2FieldOps 7 where
  mul := gf7Mul
  inv := gf7Inv
  one := 1#7
  one_ne_zero := by decide
  mul_comm := gf7Mul_comm_tpc
  mul_assoc := gf7Mul_assoc_tpc
  mul_xor_left := gf7Mul_xor_left_tpc
  mul_xor_right := gf7Mul_xor_right_tpc
  mul_one_left := gf7Mul_one_left_tpc
  mul_one_right := gf7Mul_one_right_tpc
  mul_zero_left := gf7Mul_zero_left_tpc
  mul_zero_right := gf7Mul_zero_right_tpc
  mul_inv_right := fun _ ha => gf7Mul_inv_right_tpc ha
  no_zero_div := fun _ _ h => gf7_no_zero_divisors_tpc h

private def gf8FieldOps11D : Char2FieldOps 8 where
  mul := gf8Mul 0x11D#16
  inv := gf8Inv 0x11D#16
  one := 1#8
  one_ne_zero := by decide
  mul_comm := gf8Mul_comm 0x11D#16
  mul_assoc := (gf8_mul_inverse 0x11D#16 mem_11D_moduli).1
  mul_xor_left := gf8Mul_xor_left 0x11D#16
  mul_xor_right := gf8Mul_xor_right 0x11D#16
  mul_one_left := gf8Mul_one_left 0x11D#16
  mul_one_right := gf8Mul_one_right 0x11D#16
  mul_zero_left := gf8Mul_zero_left 0x11D#16
  mul_zero_right := gf8Mul_zero_right 0x11D#16
  mul_inv_right := fun _ ha => gf8Mul_inv_right_11D ha
  no_zero_div := fun _ _ h => gf8_no_zero_divisors_11D h

private def fCube {w : Nat} (F : Char2FieldOps w) (x : BitVec w) : BitVec w :=
  F.mul x (F.mul x x)

private theorem gf7Pow3_eq_fCube (x : BitVec 7) :
    gf7Pow x 3 = fCube gf7FieldOps x := by
  change gf7Mul x (gf7Mul x (gf7Mul x 1#7)) = gf7Mul x (gf7Mul x x)
  rw [gf7Mul_one_right_tpc]

private theorem gf8Pow3_eq_fCube (x : BitVec 8) :
    gf8Pow 0x11D#16 x 3 = fCube gf8FieldOps11D x := by
  change gf8Mul 0x11D#16 x (gf8Mul 0x11D#16 x (gf8Mul 0x11D#16 x 1#8)) =
    gf8Mul 0x11D#16 x (gf8Mul 0x11D#16 x x)
  rw [gf8Mul_one_right]

private theorem fCube_ne_zero {w : Nat} (F : Char2FieldOps w) {x : BitVec w} (hx : x ≠ 0#w) :
    fCube F x ≠ 0#w := by
  intro h0
  rcases F.no_zero_div x (F.mul x x) h0 with h1 | h2
  · exact hx h1
  · rcases F.no_zero_div x x h2 with h3 | h4 <;> exact hx (by assumption)

private theorem fSq_xor {w : Nat} (F : Char2FieldOps w) (a b : BitVec w) :
    F.mul (a ^^^ b) (a ^^^ b) = F.mul a a ^^^ F.mul b b := by
  rw [F.mul_xor_left, F.mul_xor_right, F.mul_xor_right,
      F.mul_comm b a, bv_xor_cancel_mid]

private theorem fCube_xor_disc {w : Nat} (F : Char2FieldOps w) (a b : BitVec w) :
    fCube F (a ^^^ b) ^^^ (fCube F a ^^^ fCube F b) =
      F.mul (F.mul a b) (a ^^^ b) := by
  unfold fCube
  rw [fSq_xor F a b, F.mul_xor_left, F.mul_xor_right, F.mul_xor_right]
  have h1 : F.mul a (F.mul b b) = F.mul (F.mul a b) b := (F.mul_assoc a b b).symm
  have h2 : F.mul b (F.mul a a) = F.mul (F.mul a b) a := by
    calc F.mul b (F.mul a a) = F.mul (F.mul a a) b := F.mul_comm b (F.mul a a)
      _ = F.mul a (F.mul a b) := F.mul_assoc a a b
      _ = F.mul (F.mul a b) a := F.mul_comm a (F.mul a b)
  rw [h1, h2, F.mul_xor_right (F.mul a b) a b]
  generalize F.mul a (F.mul a a) = ca
  generalize F.mul b (F.mul b b) = cb
  generalize F.mul (F.mul a b) a = m1
  generalize F.mul (F.mul a b) b = m2
  ext i
  simp only [BitVec.getElem_xor]
  cases ca[i] <;> cases cb[i] <;> cases m1[i] <;> cases m2[i] <;> rfl

private theorem fCube_four_sum_factor {w : Nat} (F : Char2FieldOps w) (a b c : BitVec w) :
    fCube F a ^^^ fCube F b ^^^ fCube F c ^^^ fCube F (a ^^^ b ^^^ c) =
      F.mul (a ^^^ b) (F.mul (a ^^^ c) (b ^^^ c)) := by
  let u := a ^^^ b
  have hcd : c ^^^ (a ^^^ b ^^^ c) = u := by
    dsimp only [u]
    ext i
    simp only [BitVec.getElem_xor]
    cases a[i] <;> cases b[i] <;> cases c[i] <;> rfl
  have hPair1 : fCube F a ^^^ fCube F b = fCube F u ^^^ F.mul (F.mul a b) u := by
    have hD := fCube_xor_disc F a b
    dsimp only [u]
    generalize fCube F (a ^^^ b) = cu at hD ⊢
    generalize fCube F a ^^^ fCube F b = cab at hD ⊢
    generalize F.mul (F.mul a b) (a ^^^ b) = m at hD ⊢
    rw [← hD]
    ext i
    simp only [BitVec.getElem_xor]
    cases cu[i] <;> cases cab[i] <;> rfl
  have hPair2 : fCube F c ^^^ fCube F (a ^^^ b ^^^ c) =
      fCube F u ^^^ F.mul (F.mul c (a ^^^ b ^^^ c)) u := by
    have hD := fCube_xor_disc F c (a ^^^ b ^^^ c)
    rw [hcd] at hD
    generalize fCube F u = cu at hD ⊢
    generalize fCube F c ^^^ fCube F (a ^^^ b ^^^ c) = ccd at hD ⊢
    generalize F.mul (F.mul c (a ^^^ b ^^^ c)) u = m at hD ⊢
    rw [← hD]
    ext i
    simp only [BitVec.getElem_xor]
    cases cu[i] <;> cases ccd[i] <;> rfl
  have hAssoc4 :
      (fCube F a ^^^ fCube F b ^^^ fCube F c ^^^ fCube F (a ^^^ b ^^^ c)) =
      ((fCube F a ^^^ fCube F b) ^^^ (fCube F c ^^^ fCube F (a ^^^ b ^^^ c))) := by
    rw [← BitVec.xor_assoc (fCube F a ^^^ fCube F b)]
  rw [hAssoc4, hPair1, hPair2, bv_xor_xor_comm, BitVec.xor_self, BitVec.zero_xor,
      ← F.mul_xor_left]
  have huc : a ^^^ b ^^^ c = u ^^^ c := rfl
  rw [huc, F.mul_xor_right c u c]
  have hExpand : F.mul (a ^^^ c) (b ^^^ c) =
      F.mul a b ^^^ (F.mul c u ^^^ F.mul c c) := by
    have hcab : F.mul c u = F.mul c a ^^^ F.mul c b := F.mul_xor_right c a b
    rw [F.mul_xor_left, F.mul_xor_right, F.mul_xor_right, F.mul_comm a c, hcab]
    generalize F.mul a b = x1
    generalize F.mul c a = x2
    generalize F.mul c b = x3
    generalize F.mul c c = x4
    ext i
    simp only [BitVec.getElem_xor]
    cases x1[i] <;> cases x2[i] <;> cases x3[i] <;> cases x4[i] <;> rfl
  rw [← hExpand]
  exact F.mul_comm (F.mul (a ^^^ c) (b ^^^ c)) u

private theorem fQuad_subst {w : Nat} (F : Char2FieldOps w) (s1 D z : BitVec w)
    (hs1 : s1 ≠ 0#w) :
    (F.mul (F.mul s1 z) (F.mul s1 z) ^^^ F.mul s1 (F.mul s1 z) ^^^ F.mul D (F.inv s1) = 0#w) ↔
      (F.mul z z ^^^ z = F.mul D (F.inv (fCube F s1))) := by
  let s1Sq := F.mul s1 s1
  have hs1SqNz : s1Sq ≠ 0#w := fun h0 => by
    rcases F.no_zero_div s1 s1 h0 with h | h <;> exact hs1 h
  have hCubeInv : F.mul s1Sq (F.mul D (F.inv (fCube F s1))) = F.mul D (F.inv s1) := by
    have hCubeEq : F.mul (fCube F s1) (F.mul (F.inv s1Sq) (F.inv s1)) = F.one := by
      unfold fCube
      calc F.mul (F.mul s1 s1Sq) (F.mul (F.inv s1Sq) (F.inv s1))
          = F.mul s1 (F.mul (F.mul s1Sq (F.inv s1Sq)) (F.inv s1)) := by
              rw [F.mul_assoc, ← F.mul_assoc s1Sq (F.inv s1Sq) (F.inv s1)]
        _ = F.mul s1 (F.mul F.one (F.inv s1)) := by rw [F.mul_inv_right s1Sq hs1SqNz]
        _ = F.mul s1 (F.inv s1) := by rw [F.mul_one_left]
        _ = F.one := F.mul_inv_right s1 hs1
    have hInvCube : F.inv (fCube F s1) = F.mul (F.inv s1Sq) (F.inv s1) := by
      have hRight := F.mul_inv_right (fCube F s1) (fCube_ne_zero F hs1)
      calc F.inv (fCube F s1)
          = F.mul F.one (F.inv (fCube F s1)) := (F.mul_one_left _).symm
        _ = F.mul (F.mul (F.mul (F.inv s1Sq) (F.inv s1)) (fCube F s1)) (F.inv (fCube F s1)) := by
              rw [F.mul_comm (F.mul (F.inv s1Sq) (F.inv s1)) (fCube F s1), hCubeEq]
        _ = F.mul (F.mul (F.inv s1Sq) (F.inv s1)) F.one := by
              rw [F.mul_assoc, hRight]
        _ = F.mul (F.inv s1Sq) (F.inv s1) := F.mul_one_right _
    rw [hInvCube]
    calc F.mul s1Sq (F.mul D (F.mul (F.inv s1Sq) (F.inv s1)))
        = F.mul D (F.mul (F.mul s1Sq (F.inv s1Sq)) (F.inv s1)) := by
            rw [← F.mul_assoc s1Sq D _, F.mul_comm s1Sq D, F.mul_assoc D s1Sq _,
                ← F.mul_assoc s1Sq (F.inv s1Sq) (F.inv s1)]
      _ = F.mul D (F.mul F.one (F.inv s1)) := by rw [F.mul_inv_right s1Sq hs1SqNz]
      _ = F.mul D (F.inv s1) := by rw [F.mul_one_left]
  have hTerm1 : F.mul (F.mul s1 z) (F.mul s1 z) = F.mul s1Sq (F.mul z z) := by
    dsimp only [s1Sq]
    rw [F.mul_assoc s1 z (F.mul s1 z), ← F.mul_assoc z s1 z, F.mul_comm z s1,
        F.mul_assoc s1 z z, ← F.mul_assoc s1 s1 (F.mul z z)]
  have hTerm2 : F.mul s1 (F.mul s1 z) = F.mul s1Sq z := (F.mul_assoc s1 s1 z).symm
  rw [hTerm1, hTerm2, ← hCubeInv, ← F.mul_xor_right, ← F.mul_xor_right]
  constructor
  · intro h0
    rcases F.no_zero_div s1Sq _ h0 with hBad | hDiff0
    · exact False.elim (hs1SqNz hBad)
    · have hT := congrArg (· ^^^ F.mul D (F.inv (fCube F s1))) hDiff0
      rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
      exact hT
  · intro hEq
    rw [hEq, BitVec.xor_self, F.mul_zero_right]

/-! ### 2. Theorem 67 (`ebch_t2_quadratic_locator_iff`) -/

/-- Theorem 67 (`ebch_t2_quadratic_locator_iff`):
    Exact algebraic soundness of the `t = 2` `eBCH(128, 113, 6)` (`GF(2^7)`, `0x89`,
    `g(x) = 0x4377`) and `eBCH(256, 239, 6)` (`GF(2^8)`, `0x11D`, `g(x) = 0x16F63`) quadratic
    error-locator and canonical `z_0 = 0` Artin-Schreier trace/root solver:
    1. **Generator Roots & Field Inverses:** `0x4377` vanishes at `alpha^1, alpha^3` in `GF(2^7)`,
       `0x16F63` vanishes at `alpha^1, alpha^3` in `GF(2^8)` (`0x11D`), and `gf7Inv` / `gf8Inv`
       are exact multiplicative inverses with non-zero cubes on all non-zero field elements.
    2. **Canonical `z_0 = 0` Artin-Schreier `F_2`-Linearity:** `gf7ArtinTraceMap` and
       `gf8ArtinTraceMap11D` are `F_2`-linear (`f(a ^^^ b) = (f(a).1 ^^^ f(b).1, xor f(a).2 f(b).2)`),
       normalized to `z.getLsbD 0 = false`, compute exact absolute field traces, and solve
       `z^2 ^^^ z = c` whenever `Tr(c) = false`.
    3. **Normalized Quadratic `x = S_1 * z` Iff Trace Zero:** For all `S_1 != 0` and
       `D = S_1^3 ^^^ S_3 != 0`, `x = S_1 * z` solves `x^2 + S_1 * x + D / S_1 = 0` iff
       `z^2 ^^^ z = D * S_1^{-3}`, which admits two distinct roots `{S_1 * z, S_1 * (z ^^^ 1)}`
       in `GF(2^m)` iff `Tr(D * S_1^{-3}) = false`.
    4. **`p_all` `t = 1` vs `t = 2` Syndrome Discrimination:** Single non-zero-locator errors
       satisfy `ebchIsT1Syn = true ∧ ebchIsT2Syn = false`, while every distinct non-zero 2-error
       pair `a != b` (`p_all = false`) satisfies `ebchIsT1Syn = false ∧ ebchIsT2Syn = true` with
       `{a, b}` solving `ebchQuadEval`. -/
theorem ebch_t2_quadratic_locator_iff :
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
       ebchQuadEval8 s1 s3 b = 0#8)) := by
  have hQuad7 : ∀ s1 s3 : BitVec 7, s1 ≠ 0#7 →
      (∀ z : BitVec 7,
        ebchQuadEval7 s1 s3 (gf7Mul s1 z) = 0#7 ↔ (gf7Mul z z ^^^ z = ebchNormC7 s1 s3)) ∧
      ((∃ x1 x2 : BitVec 7,
         x1 ≠ x2 ∧ ebchQuadEval7 s1 s3 x1 = 0#7 ∧ ebchQuadEval7 s1 s3 x2 = 0#7) ↔
        gf7Trace (ebchNormC7 s1 s3) = false) := by
    intro s1 s3 hs1
    have hSubst : ∀ z : BitVec 7,
        ebchQuadEval7 s1 s3 (gf7Mul s1 z) = 0#7 ↔ (gf7Mul z z ^^^ z = ebchNormC7 s1 s3) := by
      intro z
      unfold ebchQuadEval7 ebchNormC7
      rw [gf7Pow3_eq_fCube s1]
      exact fQuad_subst gf7FieldOps s1 (ebchDisc7 s1 s3) z hs1
    refine ⟨hSubst, ?_⟩
    constructor
    · rintro ⟨x1, _, _, hx1, _⟩
      let z1 := gf7Mul (gf7Inv s1) x1
      have hx1Eq : gf7Mul s1 z1 = x1 := by
        dsimp only [z1]
        rw [← gf7Mul_assoc_tpc, gf7Mul_inv_right_tpc hs1, gf7Mul_one_left_tpc]
      rw [← hx1Eq] at hx1
      have hz1 := (hSubst z1).mp hx1
      unfold gf7Trace
      rw [← hz1, gf7TraceElem_xor, gf7TraceElem_sq, BitVec.xor_self]
      rfl
    · intro hTrFalse
      let c := ebchNormC7 s1 s3
      let z0 := gf7ArtinRootZ0 c
      have hSpec := gf7ArtinRootZ0_spec c
      dsimp only [c, z0] at hSpec ⊢
      rw [hTrFalse] at hSpec
      simp only [Bool.false_eq_true, ↓reduceIte] at hSpec
      let x1 := gf7Mul s1 z0
      let x2 := gf7Mul s1 (z0 ^^^ 1#7)
      have hxNe : x1 ≠ x2 := by
        intro hEq
        have hDiff : gf7Mul s1 (z0 ^^^ (z0 ^^^ 1#7)) = 0#7 := by
          rw [gf7Mul_xor_right_tpc]
          change x1 ^^^ x2 = 0#7
          rw [hEq, BitVec.xor_self]
        rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor, gf7Mul_one_right_tpc] at hDiff
        exact hs1 hDiff
      have hz2 : gf7Mul (z0 ^^^ 1#7) (z0 ^^^ 1#7) ^^^ (z0 ^^^ 1#7) = c := by
        rw [gf7_sq_xor, gf7Mul_one_right_tpc, bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
        exact hSpec.2
      exact ⟨x1, x2, hxNe, (hSubst z0).mpr hSpec.2, (hSubst (z0 ^^^ 1#7)).mpr hz2⟩
  have hQuad8 : ∀ s1 s3 : BitVec 8, s1 ≠ 0#8 →
      (∀ z : BitVec 8,
        ebchQuadEval8 s1 s3 (gf8Mul 0x11D#16 s1 z) = 0#8 ↔
          (gf8Mul 0x11D#16 z z ^^^ z = ebchNormC8 s1 s3)) ∧
      ((∃ x1 x2 : BitVec 8,
         x1 ≠ x2 ∧ ebchQuadEval8 s1 s3 x1 = 0#8 ∧ ebchQuadEval8 s1 s3 x2 = 0#8) ↔
        gf8Trace11D (ebchNormC8 s1 s3) = false) := by
    intro s1 s3 hs1
    have hSubst : ∀ z : BitVec 8,
        ebchQuadEval8 s1 s3 (gf8Mul 0x11D#16 s1 z) = 0#8 ↔
          (gf8Mul 0x11D#16 z z ^^^ z = ebchNormC8 s1 s3) := by
      intro z
      unfold ebchQuadEval8 ebchNormC8
      rw [gf8Pow3_eq_fCube s1]
      exact fQuad_subst gf8FieldOps11D s1 (ebchDisc8 s1 s3) z hs1
    refine ⟨hSubst, ?_⟩
    constructor
    · rintro ⟨x1, _, _, hx1, _⟩
      let z1 := gf8Mul 0x11D#16 (gf8Inv 0x11D#16 s1) x1
      have hx1Eq : gf8Mul 0x11D#16 s1 z1 = x1 := by
        dsimp only [z1]
        rw [← (gf8_mul_inverse 0x11D#16 mem_11D_moduli).1, gf8Mul_inv_right_11D hs1, gf8Mul_one_left]
      rw [← hx1Eq] at hx1
      have hz1 := (hSubst z1).mp hx1
      unfold gf8Trace11D
      rw [← hz1, gf8TraceByte_11D_xor, gf8TraceByte_11D_sq, BitVec.xor_self]
      rfl
    · intro hTrFalse
      let c := ebchNormC8 s1 s3
      let z0 := gf8ArtinRootZ0_11D c
      have hSpec := gf8ArtinRootZ0_11D_spec c
      dsimp only [c, z0] at hSpec ⊢
      rw [hTrFalse] at hSpec
      simp only [Bool.false_eq_true, ↓reduceIte] at hSpec
      let x1 := gf8Mul 0x11D#16 s1 z0
      let x2 := gf8Mul 0x11D#16 s1 (z0 ^^^ 1#8)
      have hxNe : x1 ≠ x2 := by
        intro hEq
        have hDiff : gf8Mul 0x11D#16 s1 (z0 ^^^ (z0 ^^^ 1#8)) = 0#8 := by
          rw [gf8Mul_xor_right]
          change x1 ^^^ x2 = 0#8
          rw [hEq, BitVec.xor_self]
        rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor, gf8Mul_one_right] at hDiff
        exact hs1 hDiff
      have hz2 : gf8Mul 0x11D#16 (z0 ^^^ 1#8) (z0 ^^^ 1#8) ^^^ (z0 ^^^ 1#8) = c := by
        rw [gf8_sq_xor_11D, gf8Mul_one_right, bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
        exact hSpec.2
      exact ⟨x1, x2, hxNe, (hSubst z0).mpr hSpec.2, (hSubst (z0 ^^^ 1#8)).mpr hz2⟩
  refine ⟨⟨rfl, rfl, rfl, rfl⟩, ⟨?_, ?_⟩, ⟨?_, ?_, ?_, ?_⟩, ⟨?_, ?_⟩, ⟨?_, ?_, ?_, ?_⟩⟩
  · intro a ha
    rw [gf7Pow3_eq_fCube]
    exact ⟨gf7Mul_inv_right_tpc ha, fCube_ne_zero gf7FieldOps ha⟩
  · intro a ha
    rw [gf8Pow3_eq_fCube]
    exact ⟨gf8Mul_inv_right_11D ha, fCube_ne_zero gf8FieldOps11D ha⟩
  · intro a b
    unfold gf7ArtinTraceMap
    rw [gf7ArtinRootZ0_xor, BitVec.getLsbD_xor]
  · intro c
    rcases gf7ArtinRootZ0_spec c with ⟨h0, hEq⟩
    refine ⟨(gf7Trace_eq_lsb0 c).symm, h0, fun hTrF => ?_⟩
    rw [hTrF] at hEq
    simpa using hEq
  · intro a b
    unfold gf8ArtinTraceMap11D
    rw [gf8ArtinRootZ0_11D_xor, BitVec.getLsbD_xor]
  · intro c
    rcases gf8ArtinRootZ0_11D_spec c with ⟨h0, hEq⟩
    refine ⟨(gf8Trace11D_eq_lsb5 c).symm, h0, fun hTrF => ?_⟩
    rw [hTrF] at hEq
    simpa using hEq
  · intro s1 s3 hs1 _; exact hQuad7 s1 s3 hs1
  · intro s1 s3 hs1 _; exact hQuad8 s1 s3 hs1
  · intro a ha
    unfold ebchIsT1Syn7 ebchIsT2Syn7 ebchDisc7
    rw [BitVec.xor_self, bne_iff_ne.mpr ha]
    exact ⟨rfl, rfl⟩
  · intro a b ha hb hab
    have hs1 : a ^^^ b ≠ 0#7 := fun h0 => hab (by
      have hT := congrArg (· ^^^ b) h0
      rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
      exact hT)
    have hDiscEq : ebchDisc7 (a ^^^ b) (gf7Pow a 3 ^^^ gf7Pow b 3) = gf7Mul (gf7Mul a b) (a ^^^ b) := by
      unfold ebchDisc7
      rw [gf7Pow3_eq_fCube, gf7Pow3_eq_fCube, gf7Pow3_eq_fCube]
      exact fCube_xor_disc gf7FieldOps a b
    have hDiscNz : ebchDisc7 (a ^^^ b) (gf7Pow a 3 ^^^ gf7Pow b 3) ≠ 0#7 := by
      rw [hDiscEq]
      intro h0
      rcases gf7_no_zero_divisors_tpc h0 with hab0 | hs0
      · rcases gf7_no_zero_divisors_tpc hab0 with h1 | h2
        · exact ha h1
        · exact hb h2
      · exact hs1 hs0
    have hEvalRoot : ∀ x y : BitVec 7, x ^^^ y ≠ 0#7 →
        ebchQuadEval7 (x ^^^ y) (gf7Pow x 3 ^^^ gf7Pow y 3) x = 0#7 := by
      intro x y hxy
      unfold ebchQuadEval7 ebchDisc7
      rw [gf7Pow3_eq_fCube, gf7Pow3_eq_fCube, gf7Pow3_eq_fCube,
          fCube_xor_disc gf7FieldOps x y]
      change gf7Mul x x ^^^ gf7Mul (x ^^^ y) x ^^^
        gf7Mul (gf7Mul (gf7Mul x y) (x ^^^ y)) (gf7Inv (x ^^^ y)) = 0#7
      rw [gf7Mul_assoc_tpc (gf7Mul x y) (x ^^^ y) (gf7Inv (x ^^^ y)),
          gf7Mul_inv_right_tpc hxy, gf7Mul_one_right_tpc,
          gf7Mul_xor_left_tpc x y x, gf7Mul_comm_tpc y x]
      rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor, BitVec.xor_self]
    have hRootA : ebchQuadEval7 (a ^^^ b) (gf7Pow a 3 ^^^ gf7Pow b 3) a = 0#7 :=
      hEvalRoot a b hs1
    have hRootB : ebchQuadEval7 (a ^^^ b) (gf7Pow a 3 ^^^ gf7Pow b 3) b = 0#7 := by
      have hComm1 : a ^^^ b = b ^^^ a := BitVec.xor_comm a b
      have hComm3 : gf7Pow a 3 ^^^ gf7Pow b 3 = gf7Pow b 3 ^^^ gf7Pow a 3 := BitVec.xor_comm _ _
      rw [hComm1, hComm3]
      exact hEvalRoot b a (hComm1 ▸ hs1)
    have hTrF : gf7Trace (ebchNormC7 (a ^^^ b) (gf7Pow a 3 ^^^ gf7Pow b 3)) = false :=
      (hQuad7 (a ^^^ b) (gf7Pow a 3 ^^^ gf7Pow b 3) hs1).2.mp ⟨a, b, hab, hRootA, hRootB⟩
    refine ⟨rfl, ?_, hRootA, hRootB⟩
    unfold ebchIsT2Syn7
    rw [bne_iff_ne.mpr hs1, bne_iff_ne.mpr hDiscNz, hTrF]
    rfl
  · intro a ha
    unfold ebchIsT1Syn8 ebchIsT2Syn8 ebchDisc8
    rw [BitVec.xor_self, bne_iff_ne.mpr ha]
    exact ⟨rfl, rfl⟩
  · intro a b ha hb hab
    have hs1 : a ^^^ b ≠ 0#8 := fun h0 => hab (by
      have hT := congrArg (· ^^^ b) h0
      rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
      exact hT)
    have hDiscEq : ebchDisc8 (a ^^^ b) (gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3) =
        gf8Mul 0x11D#16 (gf8Mul 0x11D#16 a b) (a ^^^ b) := by
      unfold ebchDisc8
      rw [gf8Pow3_eq_fCube, gf8Pow3_eq_fCube, gf8Pow3_eq_fCube]
      exact fCube_xor_disc gf8FieldOps11D a b
    have hDiscNz : ebchDisc8 (a ^^^ b) (gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3) ≠ 0#8 := by
      rw [hDiscEq]
      intro h0
      rcases gf8_no_zero_divisors_11D h0 with hab0 | hs0
      · rcases gf8_no_zero_divisors_11D hab0 with h1 | h2
        · exact ha h1
        · exact hb h2
      · exact hs1 hs0
    have hEvalRoot : ∀ x y : BitVec 8, x ^^^ y ≠ 0#8 →
        ebchQuadEval8 (x ^^^ y) (gf8Pow 0x11D#16 x 3 ^^^ gf8Pow 0x11D#16 y 3) x = 0#8 := by
      intro x y hxy
      unfold ebchQuadEval8 ebchDisc8
      rw [gf8Pow3_eq_fCube, gf8Pow3_eq_fCube, gf8Pow3_eq_fCube,
          fCube_xor_disc gf8FieldOps11D x y]
      change gf8Mul 0x11D#16 x x ^^^ gf8Mul 0x11D#16 (x ^^^ y) x ^^^
        gf8Mul 0x11D#16 (gf8Mul 0x11D#16 (gf8Mul 0x11D#16 x y) (x ^^^ y))
          (gf8Inv 0x11D#16 (x ^^^ y)) = 0#8
      rw [(gf8_mul_inverse 0x11D#16 mem_11D_moduli).1 (gf8Mul 0x11D#16 x y) (x ^^^ y) _,
          gf8Mul_inv_right_11D hxy, gf8Mul_one_right,
          gf8Mul_xor_left 0x11D#16 x y x, gf8Mul_comm 0x11D#16 y x]
      rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor, BitVec.xor_self]
    have hRootA : ebchQuadEval8 (a ^^^ b) (gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3) a = 0#8 :=
      hEvalRoot a b hs1
    have hRootB : ebchQuadEval8 (a ^^^ b) (gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3) b = 0#8 := by
      have hComm1 : a ^^^ b = b ^^^ a := BitVec.xor_comm a b
      have hComm3 : gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3 =
          gf8Pow 0x11D#16 b 3 ^^^ gf8Pow 0x11D#16 a 3 := BitVec.xor_comm _ _
      rw [hComm1, hComm3]
      exact hEvalRoot b a (hComm1 ▸ hs1)
    have hTrF : gf8Trace11D (ebchNormC8 (a ^^^ b) (gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3)) = false :=
      (hQuad8 (a ^^^ b) (gf8Pow 0x11D#16 a 3 ^^^ gf8Pow 0x11D#16 b 3) hs1).2.mp
        ⟨a, b, hab, hRootA, hRootB⟩
    refine ⟨rfl, ?_, hRootA, hRootB⟩
    unfold ebchIsT2Syn8
    rw [bne_iff_ne.mpr hs1, bne_iff_ne.mpr hDiscNz, hTrF]
    rfl

/-! ### 3. Theorem 68 (`tpc_product_distance_36`) -/

private theorem foldl_cond_const_eq_mul_filter {α : Type} (p : α → Bool) (c : Nat) :
    ∀ (xs : List α) (base : Nat),
      xs.foldl (fun acc x => acc + if p x then c else 0) base =
        base + c * (xs.filter p).length
  | [], base => by simp
  | x :: xr, base => by
      simp only [List.foldl_cons, List.filter]
      cases p x
      · simp only [Bool.false_eq_true, ↓reduceIte, Nat.add_zero]
        exact foldl_cond_const_eq_mul_filter p c xr base
      · simp only [↓reduceIte, List.length_cons, Nat.mul_succ]
        rw [foldl_cond_const_eq_mul_filter p c xr (base + c)]
        omega

private theorem foldl_le_foldl_nat {α : Type} (f g : α → Nat) :
    ∀ (xs : List α) (b1 b2 : Nat),
      b1 ≤ b2 → (∀ x ∈ xs, f x ≤ g x) →
      xs.foldl (fun acc x => acc + f x) b1 ≤ xs.foldl (fun acc x => acc + g x) b2
  | [], _, _, hb, _ => hb
  | x :: xr, b1, b2, hb, hfg => by
      simp only [List.foldl_cons]
      have hx := hfg x List.mem_cons_self
      exact foldl_le_foldl_nat f g xr (b1 + f x) (b2 + g x) (by omega)
        (fun y hy => hfg y (List.mem_cons_of_mem x hy))

private theorem nodup_map_inj_local {α β : Type} (f : α → β)
    (hInj : ∀ a b, f a = f b → a = b) :
    ∀ (xs : List α), xs.Nodup → (xs.map f).Nodup
  | [], _ => List.Pairwise.nil
  | x :: xr, h => by
      rw [List.nodup_cons] at h
      rw [List.map_cons, List.nodup_cons]
      refine ⟨?_, nodup_map_inj_local f hInj xr h.2⟩
      intro hm
      rw [List.mem_map] at hm
      rcases hm with ⟨y, hy, hEq⟩
      exact h.1 (hInj y x hEq ▸ hy)

private theorem finRange_nodup_local : ∀ n : Nat, (List.finRange n).Nodup
  | 0 => List.Pairwise.nil
  | n + 1 => by
      rw [List.finRange_succ, List.nodup_cons]
      refine ⟨?_, ?_⟩
      · intro hMem
        rw [List.mem_map] at hMem
        rcases hMem with ⟨j, _, hjEq⟩
        have hVal := congrArg Fin.val hjEq
        simp at hVal
      · exact nodup_map_inj_local Fin.succ
          (fun a b h => Fin.ext (Nat.succ.inj (congrArg Fin.val h)))
          (List.finRange n) (finRange_nodup_local n)

private theorem nodup_filter_local {α : Type} (p : α → Bool) :
    ∀ (xs : List α), xs.Nodup → (xs.filter p).Nodup
  | [], _ => List.Pairwise.nil
  | x :: xr, h => by
      rw [List.nodup_cons] at h
      simp only [List.filter]
      cases p x
      · exact nodup_filter_local p xr h.2
      · rw [List.nodup_cons]
        exact ⟨fun hm => h.1 (List.mem_filter.mp hm).1, nodup_filter_local p xr h.2⟩

private theorem foldl_xor_filter_bv {α : Type} {w : Nat} (f : α → BitVec w) (p : α → Bool) :
    ∀ (xs : List α) (acc : BitVec w),
      xs.foldl (fun a x => if p x then a ^^^ f x else a) acc =
        (xs.filter p).foldl (fun a x => a ^^^ f x) acc
  | [], _ => rfl
  | x :: xr, acc => by
      simp only [List.foldl_cons, List.filter]
      cases p x <;> simp [foldl_xor_filter_bv f p xr]

private theorem foldl_parity_eq_odd_len {α : Type} (p : α → Bool) :
    ∀ (xs : List α) (acc : Bool),
      xs.foldl (fun a x => if p x then xor a true else a) acc =
        xor acc ((xs.filter p).length % 2 == 1)
  | [], acc => by simp
  | x :: xr, acc => by
      simp only [List.foldl_cons, List.filter]
      cases p x
      · simp only [Bool.false_eq_true, ↓reduceIte]
        exact foldl_parity_eq_odd_len p xr acc
      · simp only [↓reduceIte, List.length_cons]
        rw [foldl_parity_eq_odd_len p xr (xor acc true)]
        have hMod : (((xr.filter p).length + 1) % 2 == 1) = !((xr.filter p).length % 2 == 1) := by
          generalize (xr.filter p).length = L
          cases hM : L % 2 with
          | zero =>
              have h1 : (L + 1) % 2 = 1 := by omega
              rw [h1]; rfl
          | succ r =>
              have hr1 : r = 0 := by omega
              subst hr1
              have h0 : (L + 1) % 2 = 0 := by omega
              rw [h0]; rfl
        rw [hMod]
        cases acc <;> cases ((xr.filter p).length % 2 == 1) <;> rfl

private theorem ebchSyndrome_xor {n w : Nat} (loc loc3 : Fin n → BitVec w)
    (u v : Fin n → Bool) :
    ebchSyndrome loc loc3 (tpcVecXor u v) =
      let su := ebchSyndrome loc loc3 u
      let sv := ebchSyndrome loc loc3 v
      (su.1 ^^^ sv.1, su.2.1 ^^^ sv.2.1, xor su.2.2 sv.2.2) := by
  unfold ebchSyndrome tpcVecXor
  have hBv : ∀ (fn : Fin n → BitVec w) (xs : List (Fin n)) (a b : BitVec w),
      xs.foldl (fun acc j => if xor (u j) (v j) then acc ^^^ fn j else acc) (a ^^^ b) =
        xs.foldl (fun acc j => if u j then acc ^^^ fn j else acc) a ^^^
        xs.foldl (fun acc j => if v j then acc ^^^ fn j else acc) b := by
    intro fn xs
    induction xs with
    | nil => intro _ _; rfl
    | cons j jr ih =>
        intro a b
        simp only [List.foldl_cons]
        have hXFF : xor false false = false := rfl
        have hXFT : xor false true = true := rfl
        have hXTF : xor true false = true := rfl
        have hXTT : xor true true = false := rfl
        cases u j <;> cases v j
        · rw [hXFF]; simp only [Bool.false_eq_true, ↓reduceIte]; exact ih a b
        · rw [hXFT]; simp only [Bool.false_eq_true, ↓reduceIte]
          rw [BitVec.xor_assoc a b (fn j)]
          exact ih a (b ^^^ fn j)
        · rw [hXTF]; simp only [Bool.false_eq_true, ↓reduceIte]
          have hSw : a ^^^ b ^^^ fn j = (a ^^^ fn j) ^^^ b := by
            rw [BitVec.xor_assoc, BitVec.xor_comm b (fn j), ← BitVec.xor_assoc]
          rw [hSw]
          exact ih (a ^^^ fn j) b
        · rw [hXTT]; simp only [Bool.false_eq_true, ↓reduceIte]
          have hSw : a ^^^ b = (a ^^^ fn j) ^^^ (b ^^^ fn j) := by
            rw [bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
          rw [hSw]
          exact ih (a ^^^ fn j) (b ^^^ fn j)
  have hPar : ∀ (xs : List (Fin n)) (a b : Bool),
      xs.foldl (fun acc j => if xor (u j) (v j) then xor acc true else acc) (xor a b) =
        xor (xs.foldl (fun acc j => if u j then xor acc true else acc) a)
            (xs.foldl (fun acc j => if v j then xor acc true else acc) b) := by
    intro xs
    induction xs with
    | nil => intro _ _; rfl
    | cons j jr ih =>
        intro a b
        simp only [List.foldl_cons]
        have hXFF : xor false false = false := rfl
        have hXFT : xor false true = true := rfl
        have hXTF : xor true false = true := rfl
        have hXTT : xor true true = false := rfl
        cases u j <;> cases v j
        · rw [hXFF]; simp only [Bool.false_eq_true, ↓reduceIte]; exact ih a b
        · rw [hXFT]; simp only [Bool.false_eq_true, ↓reduceIte]
          rw [← ih a (xor b true)]; cases a <;> cases b <;> rfl
        · rw [hXTF]; simp only [Bool.false_eq_true, ↓reduceIte]
          rw [← ih (xor a true) b]; cases a <;> cases b <;> rfl
        · rw [hXTT]; simp only [Bool.false_eq_true, ↓reduceIte]
          rw [← ih (xor a true) (xor b true)]; cases a <;> cases b <;> rfl
  dsimp only
  have h1 := hBv loc (List.finRange n) 0#w 0#w
  have h2 := hBv loc3 (List.finRange n) 0#w 0#w
  have h3 := hPar (List.finRange n) false false
  have h0w : (0#w ^^^ 0#w) = 0#w := BitVec.xor_self
  have h0b : xor false false = false := rfl
  rw [h0w] at h1 h2
  rw [h0b] at h3
  rw [h1, h2, h3]

private theorem ebch_t2_min_weight_ge_6 {n w : Nat} (F : Char2FieldOps w)
    (loc loc3 : Fin n → BitVec w)
    (hLocInj : ∀ i j : Fin n, loc i = loc j → i = j)
    (hLoc3 : ∀ j : Fin n, loc3 j = fCube F (loc j))
    (word : Fin n → Bool)
    (hSyn : ebchSyndrome loc loc3 word = (0#w, 0#w, false))
    (hNz : ∃ j : Fin n, word j = true) :
    6 ≤ tpcVecWeight word := by
  unfold ebchSyndrome at hSyn
  rcases Prod.mk.inj hSyn with ⟨hS1, hRest⟩
  rcases Prod.mk.inj hRest with ⟨hS3, hPar⟩
  let supp := (List.finRange n).filter (fun j => word j)
  have hNd : supp.Nodup := nodup_filter_local (fun j => word j) (List.finRange n) (finRange_nodup_local n)
  rw [foldl_xor_filter_bv loc (fun j => word j)] at hS1
  rw [foldl_xor_filter_bv loc3 (fun j => word j)] at hS3
  change supp.foldl (fun a x => a ^^^ loc x) 0#w = 0#w at hS1
  change supp.foldl (fun a x => a ^^^ loc3 x) 0#w = 0#w at hS3
  rw [foldl_parity_eq_odd_len (fun j => word j)] at hPar
  have hFalseXor : ∀ b : Bool, xor false b = b := fun b => by cases b <;> rfl
  rw [hFalseXor] at hPar
  have hEven : supp.length % 2 = 0 := by
    cases hM : supp.length % 2 with
    | zero => rfl
    | succ r =>
        have hr0 : r = 0 := by omega
        subst hr0
        change (supp.length % 2 == 1) = false at hPar
        rw [hM] at hPar
        nomatch hPar
  change 6 ≤ supp.length
  by_cases hGe6 : 6 ≤ supp.length
  · exact hGe6
  · exfalso
    have hCases : supp.length = 0 ∨ supp.length = 2 ∨ supp.length = 4 := by omega
    rcases hCases with h0 | h2 | h4
    · rcases hNz with ⟨j0, hj0⟩
      have hMem : j0 ∈ supp := List.mem_filter.mpr ⟨List.mem_finRange j0, hj0⟩
      cases hs : supp with
      | nil => rw [hs] at hMem; nomatch hMem
      | cons _ _ => rw [hs] at h0; simp at h0
    · cases hs : supp with
      | nil => rw [hs] at h2; simp at h2
      | cons j1 r1 =>
          cases r1 with
          | nil => rw [hs] at h2; simp at h2
          | cons j2 r2 =>
              cases r2 with
              | cons _ _ => rw [hs] at h2; simp at h2
              | nil =>
                  rw [hs] at hNd hS1
                  rw [List.nodup_cons] at hNd
                  have hNe12 : j1 ≠ j2 := fun hEq => hNd.1 (by simp [hEq])
                  simp only [List.foldl_cons, List.foldl_nil, BitVec.zero_xor] at hS1
                  have hLocEq : loc j1 = loc j2 := by
                    have hT := congrArg (· ^^^ loc j2) hS1
                    rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
                    exact hT
                  exact hNe12 (hLocInj j1 j2 hLocEq)
    · cases hs : supp with
      | nil => rw [hs] at h4; simp at h4
      | cons j1 r1 =>
          cases r1 with
          | nil => rw [hs] at h4; simp at h4
          | cons j2 r2 =>
              cases r2 with
              | nil => rw [hs] at h4; simp at h4
              | cons j3 r3 =>
                  cases r3 with
                  | nil => rw [hs] at h4; simp at h4
                  | cons j4 r4 =>
                      cases r4 with
                      | cons _ _ => rw [hs] at h4; simp at h4
                      | nil =>
                          rw [hs] at hNd hS1 hS3
                          rw [List.nodup_cons] at hNd
                          rcases hNd with ⟨hNot1, hNd2⟩
                          rw [List.nodup_cons] at hNd2
                          rcases hNd2 with ⟨hNot2, _⟩
                          have hNe12 : loc j1 ≠ loc j2 := fun h => hNot1 (by simp [hLocInj _ _ h])
                          have hNe13 : loc j1 ≠ loc j3 := fun h => hNot1 (by simp [hLocInj _ _ h])
                          have hNe23 : loc j2 ≠ loc j3 := fun h => hNot2 (by simp [hLocInj _ _ h])
                          simp only [List.foldl_cons, List.foldl_nil, BitVec.zero_xor] at hS1 hS3
                          rw [hLoc3 j1, hLoc3 j2, hLoc3 j3, hLoc3 j4] at hS3
                          have hJ4Eq : loc j4 = loc j1 ^^^ loc j2 ^^^ loc j3 := by
                            have hT := congrArg (· ^^^ loc j4) hS1
                            rw [BitVec.xor_assoc _ (loc j4) (loc j4), BitVec.xor_self,
                                BitVec.xor_zero, BitVec.zero_xor] at hT
                            exact hT.symm
                          rw [hJ4Eq, fCube_four_sum_factor F (loc j1) (loc j2) (loc j3)] at hS3
                          have hNz12 : loc j1 ^^^ loc j2 ≠ 0#w := fun h0 => hNe12 (by
                            have hT := congrArg (· ^^^ loc j2) h0
                            rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
                            exact hT)
                          have hNz13 : loc j1 ^^^ loc j3 ≠ 0#w := fun h0 => hNe13 (by
                            have hT := congrArg (· ^^^ loc j3) h0
                            rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
                            exact hT)
                          have hNz23 : loc j2 ^^^ loc j3 ≠ 0#w := fun h0 => hNe23 (by
                            have hT := congrArg (· ^^^ loc j3) h0
                            rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero, BitVec.zero_xor] at hT
                            exact hT)
                          rcases F.no_zero_div _ _ hS3 with hA | hBC
                          · exact hNz12 hA
                          · rcases F.no_zero_div _ _ hBC with hB | hC
                            · exact hNz13 hB
                            · exact hNz23 hC

-- O(127) and O(255) low-depth linear walkers certifying primitive order of 0x02 in GF(2^7) and GF(2^8)
private def gf7AlphaWalkNonOne : Nat → BitVec 7 → Bool
  | 0, _ => true
  | rem + 1, cur => (cur != 1#7) && gf7AlphaWalkNonOne rem (gf7Mul 0x02#7 cur)

private theorem gf7AlphaWalkNonOne_spec :
    ∀ (rem e : Nat),
      gf7AlphaWalkNonOne rem (gf7Pow 0x02#7 e) = true →
      ∀ k : Nat, k < rem → gf7Pow 0x02#7 (e + k) ≠ 1#7
  | 0, _, _, _, hk => by omega
  | rem + 1, e, hW, 0, _ => by
      rw [gf7AlphaWalkNonOne, Bool.and_eq_true] at hW
      rw [Nat.add_zero]
      exact bne_iff_ne.mp hW.1
  | rem + 1, e, hW, k + 1, hk => by
      rw [gf7AlphaWalkNonOne, Bool.and_eq_true] at hW
      have hStep : gf7Mul 0x02#7 (gf7Pow 0x02#7 e) = gf7Pow 0x02#7 (e + 1) := rfl
      rw [hStep] at hW
      have hEqAdd : e + (k + 1) = (e + 1) + k := by omega
      rw [hEqAdd]
      exact gf7AlphaWalkNonOne_spec rem (e + 1) hW.2 k (by omega)

private theorem cert_gf7_alpha_walk : gf7AlphaWalkNonOne 126 0x02#7 = true :=
  @Eq.refl Bool true

private theorem gf7Pow_alpha_ne_zero_tpc : ∀ e : Nat, gf7Pow 0x02#7 e ≠ 0#7
  | 0 => by decide
  | e + 1 => fun h0 => by
      rcases gf7_no_zero_divisors_tpc h0 with h2 | hRest
      · nomatch h2
      · exact gf7Pow_alpha_ne_zero_tpc e hRest

private theorem ebch128Loc_inj (i j : Fin 128) (hEq : ebch128Loc i = ebch128Loc j) : i = j := by
  have hPow1 : gf7Pow 0x02#7 1 = 0x02#7 := gf7Mul_one_right_tpc 0x02#7
  have hWalk := gf7AlphaWalkNonOne_spec 126 1 (by rw [hPow1]; exact cert_gf7_alpha_walk)
  have hNot1 : ∀ d : Nat, 0 < d → d < 127 → gf7Pow 0x02#7 d ≠ 1#7 := by
    intro d hd0 hd127
    have hdEq : d = 1 + (d - 1) := by omega
    rw [hdEq]
    exact hWalk (d - 1) (by omega)
  unfold ebch128Loc at hEq
  by_cases hi : i.val < 127 <;> by_cases hj : j.val < 127
  · simp only [hi, hj, ↓reduceIte] at hEq
    apply Fin.ext
    by_cases hlt : i.val < j.val
    · exfalso
      have hSub : j.val = i.val + (j.val - i.val) := by omega
      rw [hSub, gf7Pow_add_tpc] at hEq
      have hMul1 : gf7Mul (gf7Inv (gf7Pow 0x02#7 i.val)) (gf7Pow 0x02#7 i.val) = 1#7 := by
        rw [gf7Mul_comm_tpc]; exact gf7Mul_inv_right_tpc (gf7Pow_alpha_ne_zero_tpc i.val)
      have hT := congrArg (gf7Mul (gf7Inv (gf7Pow 0x02#7 i.val)) ·) hEq
      rw [← gf7Mul_assoc_tpc, hMul1, gf7Mul_one_left_tpc] at hT
      exact hNot1 (j.val - i.val) (by omega) (by omega) hT.symm
    · by_cases hgt : j.val < i.val
      · exfalso
        have hSub : i.val = j.val + (i.val - j.val) := by omega
        rw [hSub, gf7Pow_add_tpc] at hEq
        have hMul1 : gf7Mul (gf7Inv (gf7Pow 0x02#7 j.val)) (gf7Pow 0x02#7 j.val) = 1#7 := by
          rw [gf7Mul_comm_tpc]; exact gf7Mul_inv_right_tpc (gf7Pow_alpha_ne_zero_tpc j.val)
        have hT := congrArg (gf7Mul (gf7Inv (gf7Pow 0x02#7 j.val)) ·) hEq
        rw [← gf7Mul_assoc_tpc, hMul1, gf7Mul_one_left_tpc] at hT
        exact hNot1 (i.val - j.val) (by omega) (by omega) hT
      · omega
  · simp only [hi, hj, ↓reduceIte] at hEq
    exact False.elim (gf7Pow_alpha_ne_zero_tpc i.val hEq)
  · simp only [hi, hj, ↓reduceIte] at hEq
    exact False.elim (gf7Pow_alpha_ne_zero_tpc j.val hEq.symm)
  · apply Fin.ext; omega

private def gf8AlphaWalkNonOne11D : Nat → BitVec 8 → Bool
  | 0, _ => true
  | rem + 1, cur => (cur != 1#8) && gf8AlphaWalkNonOne11D rem (gf8Mul 0x11D#16 0x02#8 cur)

private theorem gf8AlphaWalkNonOne11D_spec :
    ∀ (rem e : Nat),
      gf8AlphaWalkNonOne11D rem (gf8Pow 0x11D#16 0x02#8 e) = true →
      ∀ k : Nat, k < rem → gf8Pow 0x11D#16 0x02#8 (e + k) ≠ 1#8
  | 0, _, _, _, hk => by omega
  | rem + 1, e, hW, 0, _ => by
      rw [gf8AlphaWalkNonOne11D, Bool.and_eq_true] at hW
      rw [Nat.add_zero]
      exact bne_iff_ne.mp hW.1
  | rem + 1, e, hW, k + 1, hk => by
      rw [gf8AlphaWalkNonOne11D, Bool.and_eq_true] at hW
      have hStep : gf8Mul 0x11D#16 0x02#8 (gf8Pow 0x11D#16 0x02#8 e) =
          gf8Pow 0x11D#16 0x02#8 (e + 1) := rfl
      rw [hStep] at hW
      have hEqAdd : e + (k + 1) = (e + 1) + k := by omega
      rw [hEqAdd]
      exact gf8AlphaWalkNonOne11D_spec rem (e + 1) hW.2 k (by omega)

private theorem cert_gf8_alpha_walk_lo : gf8AlphaWalkNonOne11D 127 0x02#8 = true :=
  @Eq.refl Bool true

private theorem cert_gf8_alpha_128_val :
    (let a2 := gf8Mul 0x11D#16 0x02#8 0x02#8
     let a4 := gf8Mul 0x11D#16 a2 a2
     let a8 := gf8Mul 0x11D#16 a4 a4
     let a16 := gf8Mul 0x11D#16 a8 a8
     let a32 := gf8Mul 0x11D#16 a16 a16
     let a64 := gf8Mul 0x11D#16 a32 a32
     let a128 := gf8Mul 0x11D#16 a64 a64
     gf8AlphaWalkNonOne11D 127 a128) = true :=
  @Eq.refl Bool true

private theorem gf8Pow_alpha_ne_zero_11D : ∀ e : Nat, gf8Pow 0x11D#16 0x02#8 e ≠ 0#8
  | 0 => by decide
  | e + 1 => fun h0 => by
      rcases gf8_no_zero_divisors_11D h0 with h2 | hRest
      · nomatch h2
      · exact gf8Pow_alpha_ne_zero_11D e hRest

private theorem ebch256Loc_inj (i j : Fin 256) (hEq : ebch256Loc i = ebch256Loc j) : i = j := by
  have hPow1 : gf8Pow 0x11D#16 0x02#8 1 = 0x02#8 := gf8Mul_one_right 0x11D#16 0x02#8
  have hPow128 :
      (let a2 := gf8Mul 0x11D#16 0x02#8 0x02#8
       let a4 := gf8Mul 0x11D#16 a2 a2
       let a8 := gf8Mul 0x11D#16 a4 a4
       let a16 := gf8Mul 0x11D#16 a8 a8
       let a32 := gf8Mul 0x11D#16 a16 a16
       let a64 := gf8Mul 0x11D#16 a32 a32
       gf8Mul 0x11D#16 a64 a64) = gf8Pow 0x11D#16 0x02#8 128 := by
    have h2 : gf8Mul 0x11D#16 0x02#8 0x02#8 = gf8Pow 0x11D#16 0x02#8 2 := by
      have := gf8Pow_add_11D 0x02#8 1 1; rw [hPow1] at this; exact this.symm
    have h4 := (gf8Pow_add_11D 0x02#8 2 2).symm
    have h8 := (gf8Pow_add_11D 0x02#8 4 4).symm
    have h16 := (gf8Pow_add_11D 0x02#8 8 8).symm
    have h32 := (gf8Pow_add_11D 0x02#8 16 16).symm
    have h64 := (gf8Pow_add_11D 0x02#8 32 32).symm
    have h128 := (gf8Pow_add_11D 0x02#8 64 64).symm
    dsimp only
    rw [h2, h4, h8, h16, h32, h64, h128]
  have hWalkLo := gf8AlphaWalkNonOne11D_spec 127 1 (by rw [hPow1]; exact cert_gf8_alpha_walk_lo)
  have hWalkHi := gf8AlphaWalkNonOne11D_spec 127 128
    (by rw [← hPow128]; exact cert_gf8_alpha_128_val)
  have hNot1 : ∀ d : Nat, 0 < d → d < 255 → gf8Pow 0x11D#16 0x02#8 d ≠ 1#8 := by
    intro d hd0 hd255
    by_cases hLo : d < 128
    · have hdEq : d = 1 + (d - 1) := by omega
      rw [hdEq]; exact hWalkLo (d - 1) (by omega)
    · have hdEq : d = 128 + (d - 128) := by omega
      rw [hdEq]; exact hWalkHi (d - 128) (by omega)
  have hAssoc := (gf8_mul_inverse 0x11D#16 mem_11D_moduli).1
  unfold ebch256Loc at hEq
  by_cases hi : i.val < 255 <;> by_cases hj : j.val < 255
  · simp only [hi, hj, ↓reduceIte] at hEq
    apply Fin.ext
    by_cases hlt : i.val < j.val
    · exfalso
      have hSub : j.val = i.val + (j.val - i.val) := by omega
      rw [hSub, gf8Pow_add_11D] at hEq
      have hMul1 : gf8Mul 0x11D#16 (gf8Inv 0x11D#16 (gf8Pow 0x11D#16 0x02#8 i.val))
          (gf8Pow 0x11D#16 0x02#8 i.val) = 1#8 := by
        rw [gf8Mul_comm]; exact gf8Mul_inv_right_11D (gf8Pow_alpha_ne_zero_11D i.val)
      have hT := congrArg (gf8Mul 0x11D#16 (gf8Inv 0x11D#16 (gf8Pow 0x11D#16 0x02#8 i.val)) ·) hEq
      rw [← hAssoc, hMul1, gf8Mul_one_left] at hT
      exact hNot1 (j.val - i.val) (by omega) (by omega) hT.symm
    · by_cases hgt : j.val < i.val
      · exfalso
        have hSub : i.val = j.val + (i.val - j.val) := by omega
        rw [hSub, gf8Pow_add_11D] at hEq
        have hMul1 : gf8Mul 0x11D#16 (gf8Inv 0x11D#16 (gf8Pow 0x11D#16 0x02#8 j.val))
            (gf8Pow 0x11D#16 0x02#8 j.val) = 1#8 := by
          rw [gf8Mul_comm]; exact gf8Mul_inv_right_11D (gf8Pow_alpha_ne_zero_11D j.val)
        have hT := congrArg (gf8Mul 0x11D#16 (gf8Inv 0x11D#16 (gf8Pow 0x11D#16 0x02#8 j.val)) ·) hEq
        rw [← hAssoc, hMul1, gf8Mul_one_left] at hT
        exact hNot1 (i.val - j.val) (by omega) (by omega) hT
      · omega
  · simp only [hi, hj, ↓reduceIte] at hEq
    exact False.elim (gf8Pow_alpha_ne_zero_11D i.val hEq)
  · simp only [hi, hj, ↓reduceIte] at hEq
    exact False.elim (gf8Pow_alpha_ne_zero_11D j.val hEq.symm)
  · apply Fin.ext; omega

/-- Theorem 68 (`tpc_product_distance_36`):
    1. **General 2D Product-Code Minimum Distance:** Whenever every nonzero row codeword in `Cr` has
       Hamming weight `>= dr` and every nonzero column codeword in `Cc` has Hamming weight `>= dc`,
       every nonzero 2D product codeword `W` (`Cr` on all rows, `Cc` on all columns) satisfies
       `dr * dc <= tpcArrayWeight W`; if `Cr` and `Cc` are `F_2`-linear, any two distinct product
       codewords `W1 != W2` satisfy `dr * dc <= tpcArrayDist W1 W2`.
    2. **`eBCH(128, 113, 6)` and `eBCH(256, 239, 6)` Linearity & Minimum Distance `>= 6`:**
       Both `ebch128T2Codeword` and `ebch256T2Codeword` are `F_2`-linear and every nonzero
       component codeword has Hamming weight `>= 6`.
    3. **`d_prod >= 36` on `eBCH(128, 113, 6)^2` and `eBCH(256, 239, 6)^2`:**
       Every nonzero 2D product codeword has total Hamming weight `>= 36`, and every pair of
       distinct 2D product codewords `W1 != W2` has Hamming distance `tpcArrayDist W1 W2 >= 36`. -/
theorem tpc_product_distance_36 :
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
       36 ≤ tpcArrayDist W1 W2)) := by
  have hGeneral :
      ∀ {nc nr : Nat}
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
           dr * dc ≤ tpcArrayDist W1 W2) := by
    intro nc nr Cr Cc dr dc hDr hDc
    have hWt : ∀ W : Fin nc → Fin nr → Bool,
        (∀ i : Fin nc, Cr (W i)) →
        (∀ j : Fin nr, Cc (fun i => W i j)) →
        (∃ (i : Fin nc) (j : Fin nr), W i j = true) →
        dr * dc ≤ tpcArrayWeight W := by
      intro W hRows hCols ⟨i0, j0, hTrue⟩
      have hColWt : dc ≤ tpcVecWeight (fun i => W i j0) :=
        hDc (fun i => W i j0) (hCols j0) ⟨i0, hTrue⟩
      unfold tpcArrayWeight sumFinNat
      have hRowLb : ∀ i ∈ List.finRange nc,
          (if W i j0 then dr else 0) ≤ tpcVecWeight (W i) := by
        intro i _
        cases hBij : W i j0
        · exact Nat.zero_le _
        · exact hDr (W i) (hRows i) ⟨j0, hBij⟩
      have hFoldLe := foldl_le_foldl_nat
        (fun i => if W i j0 then dr else 0) (fun i => tpcVecWeight (W i))
        (List.finRange nc) 0 0 (Nat.le_refl 0) hRowLb
      rw [foldl_cond_const_eq_mul_filter (fun i => W i j0) dr (List.finRange nc) 0,
          Nat.zero_add] at hFoldLe
      exact Nat.le_trans (Nat.mul_le_mul_left dr hColWt) hFoldLe
    refine ⟨hWt, ?_⟩
    intro hLinR hLinC W1 W2 hR1 hC1 hR2 hC2 hNe
    have hExDiff : ∃ (i : Fin nc) (j : Fin nr), tpcArrayXor W1 W2 i j = true := by
      by_cases hEx : ∃ (i : Fin nc) (j : Fin nr), W1 i j ≠ W2 i j
      · rcases hEx with ⟨i, j, hij⟩
        refine ⟨i, j, ?_⟩
        unfold tpcArrayXor
        cases h1 : W1 i j <;> cases h2 : W2 i j
        · exact False.elim (hij (h1.trans h2.symm))
        · rfl
        · rfl
        · exact False.elim (hij (h1.trans h2.symm))
      · exfalso
        apply hNe
        funext i j
        cases h1 : W1 i j <;> cases h2 : W2 i j
        · rfl
        · exact False.elim (hEx ⟨i, j, by rw [h1, h2]; decide⟩)
        · exact False.elim (hEx ⟨i, j, by rw [h1, h2]; decide⟩)
        · rfl
    exact hWt (tpcArrayXor W1 W2)
      (fun i => hLinR (W1 i) (W2 i) (hR1 i) (hR2 i))
      (fun j => hLinC (fun i => W1 i j) (fun i => W2 i j) (hC1 j) (hC2 j))
      hExDiff
  have hLin128 : ∀ u v : Fin 128 → Bool,
      ebch128T2Codeword u → ebch128T2Codeword v → ebch128T2Codeword (tpcVecXor u v) := by
    intro u v hu hv
    unfold ebch128T2Codeword at hu hv ⊢
    rw [ebchSyndrome_xor, hu, hv]
    rfl
  have hMin128 : ∀ v : Fin 128 → Bool,
      ebch128T2Codeword v → (∃ j : Fin 128, v j = true) → 6 ≤ tpcVecWeight v :=
    fun v hCw hNz => ebch_t2_min_weight_ge_6 gf7FieldOps ebch128Loc ebch128Loc3
      ebch128Loc_inj (fun j => gf7Pow3_eq_fCube (ebch128Loc j)) v hCw hNz
  have hLin256 : ∀ u v : Fin 256 → Bool,
      ebch256T2Codeword u → ebch256T2Codeword v → ebch256T2Codeword (tpcVecXor u v) := by
    intro u v hu hv
    unfold ebch256T2Codeword at hu hv ⊢
    rw [ebchSyndrome_xor, hu, hv]
    rfl
  have hMin256 : ∀ v : Fin 256 → Bool,
      ebch256T2Codeword v → (∃ j : Fin 256, v j = true) → 6 ≤ tpcVecWeight v :=
    fun v hCw hNz => ebch_t2_min_weight_ge_6 gf8FieldOps11D ebch256Loc ebch256Loc3
      ebch256Loc_inj (fun j => gf8Pow3_eq_fCube (ebch256Loc j)) v hCw hNz
  exact ⟨@hGeneral, ⟨hLin128, hMin128, hLin256, hMin256⟩,
         ⟨(hGeneral ebch128T2Codeword ebch128T2Codeword 6 6 hMin128 hMin128).2 hLin128 hLin128,
          (hGeneral ebch256T2Codeword ebch256T2Codeword 6 6 hMin256 hMin256).2 hLin256 hLin256⟩⟩

/-! ### 4. Theorem 69 (`tpc_gray_syndrome_extrinsic_sound`) -/

private theorem tpcFlipBitAt_invol {n : Nat} (word : Fin n → Bool) (p : Fin n) :
    tpcFlipBitAt (tpcFlipBitAt word p) p = word := by
  funext j
  unfold tpcFlipBitAt
  by_cases hj : j == p
  · simp [hj]
  · simp [hj]

private theorem tpcFlipBitAt_comm {n : Nat} (word : Fin n → Bool) (p1 p2 : Fin n) :
    tpcFlipBitAt (tpcFlipBitAt word p1) p2 = tpcFlipBitAt (tpcFlipBitAt word p2) p1 := by
  funext j
  unfold tpcFlipBitAt
  cases j == p1 <;> cases j == p2 <;> rfl

private theorem ebchSyndrome_flipBitAt {n w : Nat} (loc loc3 : Fin n → BitVec w)
    (word : Fin n → Bool) (p : Fin n) :
    ebchSyndrome loc loc3 (tpcFlipBitAt word p) =
      ebchSyndromeStep loc loc3 (ebchSyndrome loc loc3 word) p := by
  unfold ebchSyndrome ebchSyndromeStep tpcFlipBitAt
  have hBv : ∀ (fn : Fin n → BitVec w) (xs : List (Fin n)),
      xs.Nodup →
      ∀ acc : BitVec w,
        xs.foldl (fun a j => if (if j == p then !word j else word j) then a ^^^ fn j else a) acc =
          if p ∈ xs then
            xs.foldl (fun a j => if word j then a ^^^ fn j else a) acc ^^^ fn p
          else
            xs.foldl (fun a j => if word j then a ^^^ fn j else a) acc := by
    intro fn xs
    induction xs with
    | nil => intro _ acc; simp
    | cons j jr ih =>
        intro hNd acc
        rw [List.nodup_cons] at hNd
        simp only [List.foldl_cons]
        have hShiftAcc : ∀ (ys : List (Fin n)) (base delta : BitVec w),
            ys.foldl (fun a q => if word q then a ^^^ fn q else a) (base ^^^ delta) =
              ys.foldl (fun a q => if word q then a ^^^ fn q else a) base ^^^ delta := by
          intro ys
          induction ys with
          | nil => intro _ _; rfl
          | cons q qr ihq =>
              intro base delta
              simp only [List.foldl_cons]
              cases word q
              · simp only [Bool.false_eq_true, ↓reduceIte]; exact ihq base delta
              · simp only [↓reduceIte]
                rw [BitVec.xor_assoc base delta (fn q), BitVec.xor_comm delta (fn q),
                    ← BitVec.xor_assoc base (fn q) delta, ihq (base ^^^ fn q) delta]
        by_cases hjp : j == p
        · have hjEq : j = p := beq_iff_eq.mp hjp
          subst hjEq
          have hNotIn : j ∉ jr := hNd.1
          have hMemCons : j ∈ j :: jr := List.mem_cons_self
          simp only [hjp, ↓reduceIte, ih hNd.2, hNotIn, hMemCons]
          cases word j
          · simp only [Bool.not_false, Bool.false_eq_true, ↓reduceIte]
            exact hShiftAcc jr acc (fn j)
          · simp only [Bool.not_true, Bool.false_eq_true, ↓reduceIte]
            rw [hShiftAcc jr acc (fn j), BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
        · have hNe : p ≠ j := fun hEq => hjp (beq_iff_eq.mpr hEq.symm)
          have hMemIff : (p ∈ j :: jr) ↔ (p ∈ jr) := by
            simp [List.mem_cons, hNe]
          simp only [hjp, Bool.false_eq_true, ↓reduceIte, ih hNd.2, hMemIff]
  have hPar : ∀ (xs : List (Fin n)),
      xs.Nodup →
      ∀ acc : Bool,
        xs.foldl (fun a j => if (if j == p then !word j else word j) then xor a true else a) acc =
          if p ∈ xs then
            xor (xs.foldl (fun a j => if word j then xor a true else a) acc) true
          else
            xs.foldl (fun a j => if word j then xor a true else a) acc := by
    intro xs
    induction xs with
    | nil => intro _ acc; simp
    | cons j jr ih =>
        intro hNd acc
        rw [List.nodup_cons] at hNd
        simp only [List.foldl_cons]
        have hShiftPar : ∀ (ys : List (Fin n)) (base : Bool),
            ys.foldl (fun a q => if word q then xor a true else a) (xor base true) =
              xor (ys.foldl (fun a q => if word q then xor a true else a) base) true := by
          intro ys
          induction ys with
          | nil => intro _; rfl
          | cons q qr ihq =>
              intro base
              simp only [List.foldl_cons]
              cases word q
              · simp only [Bool.false_eq_true, ↓reduceIte]; exact ihq base
              · simp only [↓reduceIte]; exact ihq (xor base true)
        by_cases hjp : j == p
        · have hjEq : j = p := beq_iff_eq.mp hjp
          subst hjEq
          have hNotIn : j ∉ jr := hNd.1
          have hMemCons : j ∈ j :: jr := List.mem_cons_self
          simp only [hjp, ↓reduceIte, ih hNd.2, hNotIn, hMemCons]
          cases word j
          · simp only [Bool.not_false, Bool.false_eq_true, ↓reduceIte]
            exact hShiftPar jr acc
          · simp only [Bool.not_true, Bool.false_eq_true, ↓reduceIte]
            rw [hShiftPar jr acc]
            cases jr.foldl (fun a q => if word q then xor a true else a) acc <;> rfl
        · have hNe : p ≠ j := fun hEq => hjp (beq_iff_eq.mpr hEq.symm)
          have hMemIff : (p ∈ j :: jr) ↔ (p ∈ jr) := by
            simp [List.mem_cons, hNe]
          simp only [hjp, Bool.false_eq_true, ↓reduceIte, ih hNd.2, hMemIff]
  have hNd := finRange_nodup_local n
  have hMem : p ∈ List.finRange n := List.mem_finRange p
  rw [hBv loc _ hNd 0#w, hBv loc3 _ hNd 0#w, hPar _ hNd false]
  simp only [hMem, ↓reduceIte]

private theorem cert_gray4_props :
    ((List.range 16).all (fun m =>
      (List.finRange 16).any (fun s => tpcGray4 s == BitVec.ofNat 4 m))) &&
    ((List.range 15).all (fun s =>
      if h : s < 15 then
        let step : Fin 15 := ⟨s, h⟩
        let g0 := tpcGray4 ⟨s, by omega⟩
        let g1 := tpcGray4 ⟨s + 1, by omega⟩
        let k := tpcGrayStepBit step
        (g1 == (g0 ^^^ (1#4 <<< k.val))) &&
        (List.finRange 4).all (fun b =>
          g1.getLsbD b.val == (if b == k then !(g0.getLsbD b.val) else g0.getLsbD b.val))
      else true)) = true :=
  @Eq.refl Bool true

private theorem tpcApplyChaseMask4_flip {n : Nat}
    (base : Fin n → Bool) (lrp : Fin 4 → Fin n) (m0 m1 : BitVec 4) (k : Fin 4)
    (hBits : ∀ b : Fin 4, m1.getLsbD b.val = (if b == k then !(m0.getLsbD b.val) else m0.getLsbD b.val)) :
    tpcApplyChaseMask4 base lrp m1 = tpcFlipBitAt (tpcApplyChaseMask4 base lrp m0) (lrp k) := by
  unfold tpcApplyChaseMask4
  have hFold : ∀ (bs : List (Fin 4)),
      bs.Nodup →
      ∀ w : Fin n → Bool,
        bs.foldl (fun acc b => if m1.getLsbD b.val then tpcFlipBitAt acc (lrp b) else acc) w =
          if k ∈ bs then
            tpcFlipBitAt
              (bs.foldl (fun acc b => if m0.getLsbD b.val then tpcFlipBitAt acc (lrp b) else acc) w)
              (lrp k)
          else
            bs.foldl (fun acc b => if m0.getLsbD b.val then tpcFlipBitAt acc (lrp b) else acc) w := by
    intro bs
    induction bs with
    | nil => intro _ w; simp
    | cons b br ih =>
        intro hNd w
        rw [List.nodup_cons] at hNd
        simp only [List.foldl_cons, hBits b]
        have hPushFlip : ∀ (ys : List (Fin 4)) (w0 : Fin n → Bool) (p : Fin n),
            ys.foldl (fun acc q => if m0.getLsbD q.val then tpcFlipBitAt acc (lrp q) else acc)
              (tpcFlipBitAt w0 p) =
            tpcFlipBitAt
              (ys.foldl (fun acc q => if m0.getLsbD q.val then tpcFlipBitAt acc (lrp q) else acc) w0)
              p := by
          intro ys
          induction ys with
          | nil => intro _ _; rfl
          | cons q qr ihq =>
              intro w0 p
              simp only [List.foldl_cons]
              cases m0.getLsbD q.val
              · simp only [Bool.false_eq_true, ↓reduceIte]; exact ihq w0 p
              · simp only [↓reduceIte]
                rw [tpcFlipBitAt_comm w0 p (lrp q), ihq (tpcFlipBitAt w0 (lrp q)) p]
        by_cases hbk : b == k
        · have hbEq : b = k := beq_iff_eq.mp hbk
          subst hbEq
          have hNotIn : b ∉ br := hNd.1
          have hMemCons : b ∈ b :: br := List.mem_cons_self
          simp only [hbk, ↓reduceIte, ih hNd.2, hNotIn, hMemCons]
          cases m0.getLsbD b.val
          · simp only [Bool.not_false, Bool.false_eq_true, ↓reduceIte]
            exact hPushFlip br w (lrp b)
          · simp only [Bool.not_true, Bool.false_eq_true, ↓reduceIte]
            rw [hPushFlip br w (lrp b), tpcFlipBitAt_invol]
        · have hNe : k ≠ b := fun hEq => hbk (beq_iff_eq.mpr hEq.symm)
          have hMemIff : (k ∈ b :: br) ↔ (k ∈ br) := by
            simp [List.mem_cons, hNe]
          simp only [hbk, Bool.false_eq_true, ↓reduceIte, ih hNd.2, hMemIff]
  rw [hFold (List.finRange 4) (finRange_nodup_local 4) base]
  simp only [List.mem_finRange k, ↓reduceIte]

/-- Theorem 69 (`tpc_gray_syndrome_extrinsic_sound`):
    1. **16-Step `tpcGray4` Completeness & Single-Bit Step Flip:** `tpcGray4` starts at `0#4`,
       surjects onto all `16` 4-bit Chase masks `BitVec 4`, and each transition `step -> step + 1`
       flips the unique bit `tpcGrayStepBit step`.
    2. **Incremental Gray-Walk Syndrome Exactness:** Flipping any single coordinate `p` updates
       `ebchSyndrome` by `ebchSyndromeStep`, and all `16` states `s : Fin 16` of
       `tpcGrayWalkSyndrome` equal the direct full-word syndromes `ebchSyndrome` of the Chase-masked
       test words `tpcApplyChaseMask4 base lrp (tpcGray4 s)`.
    3. **Clamped Two-Polarity Integer Pyndiah Extrinsic & `int16_t` Non-Overflow:** Both
       `tpcPyndiahExtrinsic` and `tpcPyndiahExtrinsicTdiv` lie in `[-eMax, eMax]`, agree identically
       whenever `mWin <= mComp` and `0 <= alphaQ3`, and adding single-axis or dual-axis (`eRow + eCol`)
       extrinsics (`eMax <= 4096`) to any Q8 channel LLR `lCh in [-2048, 2048]` stays strictly inside
       `[-10240, 10240] subset [-32767, 32767]` without `int16_t` overflow. -/
theorem tpc_gray_syndrome_extrinsic_sound :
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
       (-32767 : Int) ≤ lCh + eRow + eCol ∧ lCh + eRow + eCol ≤ 32767)) := by
  have hGrayP := (Bool.and_eq_true _ _).mp cert_gray4_props
  have hStepSpec : ∀ step : Fin 15,
      tpcGray4 ⟨step.val + 1, by omega⟩ =
        tpcGray4 ⟨step.val, by omega⟩ ^^^ (1#4 <<< (tpcGrayStepBit step).val) ∧
      ∀ b : Fin 4,
        (tpcGray4 ⟨step.val + 1, by omega⟩).getLsbD b.val =
          (if b == tpcGrayStepBit step then
             !((tpcGray4 ⟨step.val, by omega⟩).getLsbD b.val)
           else
             (tpcGray4 ⟨step.val, by omega⟩).getLsbD b.val) := by
    intro step
    have hRow := of_range_all hGrayP.2 step.val step.isLt
    simp only [step.isLt, ↓reduceDIte] at hRow
    rcases (Bool.and_eq_true _ _).mp hRow with ⟨hXor, hAllB⟩
    rw [List.all_eq_true] at hAllB
    exact ⟨beq_iff_eq.mp hXor, fun b => beq_iff_eq.mp (hAllB b (List.mem_finRange b))⟩
  have hClampBounds : ∀ (x : Int) (eMax : Nat),
      -Int.ofNat eMax ≤ tpcClampInt x (-Int.ofNat eMax) (Int.ofNat eMax) ∧
      tpcClampInt x (-Int.ofNat eMax) (Int.ofNat eMax) ≤ Int.ofNat eMax := by
    intro x eMax
    unfold tpcClampInt
    have hCast : Int.ofNat eMax = (eMax : Int) := rfl
    rw [hCast]
    have hm1 : min (eMax : Int) x ≤ (eMax : Int) := by
      change (if (eMax : Int) ≤ x then (eMax : Int) else x) ≤ (eMax : Int)
      split <;> omega
    generalize min (eMax : Int) x = m1 at hm1 ⊢
    change -(eMax : Int) ≤ (if -(eMax : Int) ≤ m1 then m1 else -(eMax : Int)) ∧
           (if -(eMax : Int) ≤ m1 then m1 else -(eMax : Int)) ≤ (eMax : Int)
    split <;> omega
  refine ⟨⟨rfl, ?_, fun step => (hStepSpec step).1⟩,
          ⟨fun loc loc3 word p => ebchSyndrome_flipBitAt loc loc3 word p, ?_⟩,
          ⟨?_, ?_⟩⟩
  · intro mask
    have hAny := of_range_all hGrayP.1 mask.toNat mask.isLt
    rw [List.any_eq_true] at hAny
    rcases hAny with ⟨s, _, hsEq⟩
    have hBvEq : BitVec.ofNat 4 mask.toNat = mask := BitVec.eq_of_toNat_eq (by simp)
    exact ⟨s, (beq_iff_eq.mp hsEq).trans hBvEq⟩
  · intro n w loc loc3 base lrp s
    have hInd : ∀ m : Nat, (hm : m < 16) →
        tpcGrayWalkSyndrome loc loc3 base lrp m =
          ebchSyndrome loc loc3 (tpcApplyChaseMask4 base lrp (tpcGray4 ⟨m, hm⟩)) := by
      intro m
      induction m with
      | zero =>
          intro _
          have hG0 : tpcGray4 ⟨0, by decide⟩ = 0#4 := rfl
          have hMask0 : tpcApplyChaseMask4 base lrp 0#4 = base := rfl
          change ebchSyndrome loc loc3 base =
            ebchSyndrome loc loc3 (tpcApplyChaseMask4 base lrp (tpcGray4 ⟨0, by decide⟩))
          rw [hG0, hMask0]
      | succ m ih =>
          intro hm16
          have hm15 : m < 15 := by omega
          simp only [tpcGrayWalkSyndrome, hm15, ↓reduceDIte]
          rw [ih (by omega), ← ebchSyndrome_flipBitAt,
              ← tpcApplyChaseMask4_flip base lrp
                  (tpcGray4 ⟨m, by omega⟩) (tpcGray4 ⟨m + 1, hm16⟩)
                  (tpcGrayStepBit ⟨m, hm15⟩) (hStepSpec ⟨m, hm15⟩).2]
    exact hInd s.val s.isLt
  · intro mComp mWin alphaQ3 lIn eMax
    have hB1 := hClampBounds (((mComp - mWin) * alphaQ3) / 8 - lIn) eMax
    have hB2 := hClampBounds (Int.tdiv ((mComp - mWin) * alphaQ3) 8 - lIn) eMax
    refine ⟨hB1.1, hB1.2, hB2.1, hB2.2, ?_⟩
    intro hWinLe hAlphaNonneg
    unfold tpcPyndiahExtrinsic tpcPyndiahExtrinsicTdiv
    have hProdNonneg : 0 ≤ (mComp - mWin) * alphaQ3 :=
      Int.mul_nonneg (by omega) hAlphaNonneg
    have hDivEq : ((mComp - mWin) * alphaQ3) / 8 = Int.tdiv ((mComp - mWin) * alphaQ3) 8 := by
      cases hp : (mComp - mWin) * alphaQ3 with
      | ofNat n => rfl
      | negSucc k => rw [hp] at hProdNonneg; omega
    rw [hDivEq]
  · intro lCh mC1 mW1 a1 l1 mC2 mW2 a2 l2 eMax hLo hHi hEMax
    have hEMaxI : Int.ofNat eMax ≤ 4096 := Int.ofNat_le.mpr hEMax
    have hR : -Int.ofNat eMax ≤ tpcPyndiahExtrinsicTdiv mC1 mW1 a1 l1 eMax ∧
              tpcPyndiahExtrinsicTdiv mC1 mW1 a1 l1 eMax ≤ Int.ofNat eMax :=
      hClampBounds (Int.tdiv ((mC1 - mW1) * a1) 8 - l1) eMax
    have hC : -Int.ofNat eMax ≤ tpcPyndiahExtrinsicTdiv mC2 mW2 a2 l2 eMax ∧
              tpcPyndiahExtrinsicTdiv mC2 mW2 a2 l2 eMax ≤ Int.ofNat eMax :=
      hClampBounds (Int.tdiv ((mC2 - mW2) * a2) 8 - l2) eMax
    generalize tpcPyndiahExtrinsicTdiv mC1 mW1 a1 l1 eMax = eR at hR ⊢
    generalize tpcPyndiahExtrinsicTdiv mC2 mW2 a2 l2 eMax = eC at hC ⊢
    generalize Int.ofNat eMax = M at hEMaxI hR hC
    omega

/-! ### 5. Theorem 70 (`tpc_dual_tail_vtc_sound`) -/

private theorem filter_foldl_mono_nat {α : Type} (f : α → Nat) (p1 p2 : α → Bool) :
    ∀ (xs : List α) (b1 b2 : Nat),
      b1 ≤ b2 →
      (∀ x ∈ xs, p1 x = true → p2 x = true) →
      (xs.filter p1).foldl (fun acc x => acc + f x) b1 ≤
        (xs.filter p2).foldl (fun acc x => acc + f x) b2
  | [], _, _, hb, _ => hb
  | x :: xr, b1, b2, hb, hImp => by
      simp only [List.filter]
      cases hp1 : p1 x
      · cases hp2 : p2 x
        · exact filter_foldl_mono_nat f p1 p2 xr b1 b2 hb
            (fun y hy => hImp y (List.mem_cons_of_mem x hy))
        · simp only [List.foldl_cons]
          exact filter_foldl_mono_nat f p1 p2 xr b1 (b2 + f x) (by omega)
            (fun y hy => hImp y (List.mem_cons_of_mem x hy))
      · have hp2 : p2 x = true := hImp x List.mem_cons_self hp1
        rw [hp2]
        simp only [List.foldl_cons]
        exact filter_foldl_mono_nat f p1 p2 xr (b1 + f x) (b2 + f x) (by omega)
          (fun y hy => hImp y (List.mem_cons_of_mem x hy))

private theorem q16RatMassEnclosed_mono_mass (s : Q16RatScale) (unitDen m1 m2 : Nat)
    (hi : Option Int) (hle : m1 ≤ m2)
    (hEnc : q16RatMassEnclosed s unitDen m2 none hi) :
    q16RatMassEnclosed s unitDen m1 none hi := by
  unfold q16RatMassEnclosed at hEnc ⊢
  refine ⟨hEnc.1, trivial, ?_⟩
  have hHi := hEnc.2.2
  cases hi with
  | none =>
      dsimp only at hHi ⊢
      omega
  | some qHi =>
      dsimp only at hHi ⊢
      exact Nat.le_trans (Nat.mul_le_mul_right (s.den qHi) hle) hHi

/-- Theorem 70 (`tpc_dual_tail_vtc_sound`):
    End-to-end verification soundness of `BOBCAT_MODEL_SIGN + BOBCAT_TAIL_ANALYTIC` on 2D `eBCH`
    Turbo Product Codes (`d_prod >= 36`):
    1. **Minimum-Distance Competing-Mass Dominance:** Whenever every distinct valid product
       codeword `j != w` (`inProdCode j = true`) lies at array Hamming distance `>= 36` from
       `codewords w`, true competing product-code likelihood mass is bounded above by the
       `dist >= 36` shell mass (`tpcCompetingMass candMass w inProdCode <= tpcCompetingMass candMass w distGe36`),
       and any Q16 upper bound enclosing the `dist >= 36` shell encloses true competing product-code mass.
    2. **Order-36 Analytic Q16 Log-DP Tail Enclosure:** Under `ValidQ16RatLogAddScale s` (`s.den 0 <= s.num 0`),
       `osdLogDpRunHiWith kLogAddCeilQ16 36` upper-encloses `osdMassDpRun 36` at order `36`.
    3. **Sign-Model $P_{\mathrm{FA}}(H_0) \le 2^{-F}$, Posterior Odds $\ge 2^b$, and `VerifiedTicket`
       Commit Gate:** Preserves the universal Neyman-Pearson / Markov false-alarm guarantee
       `2 ^ F * npFalseAlarmMass ... <= sumFinNat p0`, certifies `acceptOddsBits b (candMass w) (nullMass + tpcCompetingMass candMass w inProdCode)`
       whenever `winLo - acc >= b * 65536` against `lseFoldHiWith kLogAddCeilQ16 [some nullHi, some tailHi] = some acc`,
       and enforces `VerifiedTicket.issue?` on `softFinishStep = .ok`. -/
theorem tpc_dual_tail_vtc_sound :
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
         vr.hasTie = false)) := by
  have hDom :
      ∀ {nc nr M : Nat}
        (codewords : Fin M → (Fin nc → Fin nr → Bool))
        (candMass : Fin M → Nat)
        (w : Fin M)
        (inProdCode : Fin M → Bool),
        (∀ j : Fin M, j ≠ w → inProdCode j = true →
          36 ≤ tpcArrayDist (codewords w) (codewords j)) →
        tpcCompetingMass candMass w inProdCode ≤
          tpcCompetingMass candMass w
            (fun j => decide (36 ≤ tpcArrayDist (codewords w) (codewords j))) := by
    intro nc nr M codewords candMass w inProdCode hDist36
    unfold tpcCompetingMass
    apply filter_foldl_mono_nat candMass
      (fun j => (j != w) && inProdCode j)
      (fun j => (j != w) && decide (36 ≤ tpcArrayDist (codewords w) (codewords j)))
      (List.finRange M) 0 0 (Nat.le_refl 0)
    intro j _ h1
    rcases (Bool.and_eq_true _ _).mp h1 with ⟨hNeB, hProd⟩
    rw [hNeB, Bool.true_and]
    exact decide_eq_true (hDist36 j (bne_iff_ne.mp hNeB) hProd)
  refine ⟨?_, ?_, ⟨?_, ?_, ?_⟩⟩
  · intro nc nr M codewords candMass w inProdCode hDist36
    have hLe := hDom codewords candMass w inProdCode hDist36
    refine ⟨hLe, ?_⟩
    intro s unitDen shellMass uHi hShellLe hEnc
    exact q16RatMassEnclosed_mono_mass s unitDen _ shellMass uHi (Nat.le_trans hLe hShellLe) hEnc
  · intro s hValid h0Le stepDen pivots hStepPos hPivots
    exact (osd_byte_dp_tail_conservative.2.2 s hValid h0Le 35 36 stepDen
      (by decide) hStepPos pivots hPivots).1 36
  · intro L N F J sDen hLooks hSDen p0 hP0 stat scoreLo extraGate hScore hNull
    exact np_pfa_bound_log2 F J sDen hLooks hSDen p0 hP0 stat scoreLo extraGate hScore hNull
  · intro nc nr M s hValid codewords candMass w inProdCode unitDen b nullMass
      winLo nullHi tailHi hUnitPos hTotPos hDist36 hWin hNull hTailEnc
    have hLe := hDom codewords candMass w inProdCode hDist36
    have hOmittedEnc :
        q16RatMassEnclosed s unitDen (tpcCompetingMass candMass w inProdCode) none (some tailHi) :=
      q16RatMassEnclosed_mono_mass s unitDen _ _ (some tailHi) hLe hTailEnc
    let cand1 : Fin 1 → Nat := fun _ => candMass w
    let w0 : Fin 1 := ⟨0, by decide⟩
    have hSum1 : sumFinNat cand1 = candMass w := by
      change (List.finRange 1).foldl (fun acc _ => acc + candMass w) 0 = candMass w
      have hFr1 : List.finRange 1 = [w0] := rfl
      rw [hFr1]
      simp
    have hTot1 : 0 < nullMass + sumFinNat cand1 + tpcCompetingMass candMass w inProdCode := by
      rw [hSum1]; exact hTotPos
    have hRiv1 : (List.finRange 1).filter (· != w0) = [] := rfl
    rcases posterior_tail_conservative.2 s hValid unitDen b nullMass
        (tpcCompetingMass candMass w inProdCode) cand1 w0 hUnitPos hTot1
        winLo nullHi (fun _ => none) (some tailHi) hWin hNull
        (fun j hj => False.elim (hj (Fin.ext (by omega))))
        hOmittedEnc with
      ⟨acc, hFoldAcc, hDenAcc, _, hOddsAcc⟩
    rw [hRiv1] at hFoldAcc hDenAcc hOddsAcc
    simp only [List.foldl_nil, Nat.add_zero, List.map_nil, List.nil_append] at hFoldAcc hDenAcc hOddsAcc
    exact ⟨acc, hFoldAcc, hDenAcc, hOddsAcc⟩
  · intro mem staged expectedProfile expectedGen vr finalMem hStep
    rcases verified_commit_required mem staged expectedProfile expectedGen vr finalMem hStep with
      ⟨ticket, _, _, hIss, hPay, _, _, _, _, _, _, _, hAcc, hH0, hNp, hFo, hCh, hTb, hTie⟩
    exact ⟨ticket, hIss, hPay, hAcc, hH0, hNp, hFo, hCh, hTb, hTie⟩

/-! ### 6. Theorem 71 (`qr_model2_deinterleave_bijection_atomic`) -/

private theorem mul_add_div_local :
    ∀ (q B r : Nat), r < B → (q * B + r) / B = q
  | 0, B, r, hr => by simp [Nat.div_eq_of_lt hr]
  | q + 1, B, r, hr => by
      have hPos : 0 < B := by omega
      have hEq : (q + 1) * B + r = (q * B + r) + B := by
        rw [Nat.succ_mul, Nat.add_assoc, Nat.add_comm B r, ← Nat.add_assoc]
      rw [hEq, Nat.add_div_right _ hPos, mul_add_div_local q B r hr]

private theorem mul_add_mod_local (q B r : Nat) (hr : r < B) :
    (q * B + r) % B = r := by
  have hDiv := mul_add_div_local q B r hr
  have hId := Nat.div_add_mod (q * B + r) B
  rw [hDiv, Nat.mul_comm B q] at hId
  omega

private theorem div_lt_of_lt_mul_local (a k B : Nat) (hLt : a < k * B) : a / B < k := by
  by_cases hPos : 0 < B
  · by_cases hGe : k ≤ a / B
    · exfalso
      have h1 : k * B ≤ (a / B) * B := Nat.mul_le_mul_right B hGe
      have h2 : (a / B) * B ≤ a := by
        have hId := Nat.div_add_mod a B
        rw [Nat.mul_comm B (a / B)] at hId
        omega
      omega
    · omega
  · have hB0 : B = 0 := by omega
    subst hB0
    simp at hLt

private theorem lt_mul_of_lt_of_lt (c k B r : Nat) (hc : c < k) (hr : r < B) :
    c * B + r < k * B := by
  have hLe : c + 1 ≤ k := by omega
  calc c * B + r < c * B + B := by omega
    _ = (c + 1) * B := (Nat.succ_mul c B).symm
    _ ≤ k * B := Nat.mul_le_mul_right B hLe

private theorem qr_tot_eq (g1 k1 g2 k2 ec : Nat) :
    g1 * (k1 + ec) + g2 * (k2 + ec) = (g1 * k1 + g2 * k2) + ec * (g1 + g2) := by
  rw [Nat.left_distrib g1 k1 ec, Nat.left_distrib g2 k2 ec,
      Nat.left_distrib ec g1 g2, Nat.mul_comm ec g1, Nat.mul_comm ec g2]
  omega

private theorem qr_dataTot_cases (g1 k1 g2 k2 : Nat) (hSpec : g2 = 0 ∨ k2 = k1 + 1) :
    (g2 = 0 ∧ g1 * k1 + g2 * k2 = k1 * (g1 + g2)) ∨
    (k2 = k1 + 1 ∧ g1 * k1 + g2 * k2 = k1 * (g1 + g2) + g2) := by
  rcases hSpec with rfl | rfl
  · left
    refine ⟨rfl, ?_⟩
    rw [Nat.zero_mul, Nat.add_zero, Nat.add_zero, Nat.mul_comm g1 k1]
  · right
    refine ⟨rfl, ?_⟩
    rw [Nat.left_distrib g2 k1 1, Nat.mul_one, Nat.left_distrib k1 g1 g2,
        Nat.mul_comm g1 k1, Nat.mul_comm g2 k1, Nat.add_assoc]

private theorem zip_range_all_dataLen (kExp profileTag baseIdx : Nat) :
    ∀ (blks : List QrStagedBlock) (off : Nat),
      (((List.range blks.length).map (· + off)).zip blks).all
        (fun (i, b) => qrBlockTicketValid kExp profileTag (baseIdx + i) b) = true →
      (blks.flatMap QrStagedBlock.dataBytes).length = blks.length * kExp ∧
      ∀ blk ∈ blks,
        blk.dataBytes.length = kExp ∧
        blk.ticketSlot.issued = true ∧
        blk.ticketSlot.consumed = false ∧
        blk.ticketSlot.profileTag = profileTag ∧
        blk.report.accepted = true ∧
        blk.report.h0Evaluated = true ∧
        blk.report.npPass = true ∧
        blk.report.forneyPass = true ∧
        blk.report.checksPass = true ∧
        blk.report.tailBound = true ∧
        blk.report.hasTie = false
  | [], _, _ => ⟨by simp, fun _ h => nomatch h⟩
  | b :: br, off, hAll => by
      rw [List.length_cons, List.range_succ_eq_map, List.map_cons, List.map_map] at hAll
      have hShiftComp : (((· + off) ∘ Nat.succ) : Nat → Nat) = (· + (off + 1)) := by
        funext i; dsimp only [Function.comp]; omega
      rw [hShiftComp, Nat.zero_add, List.zip_cons_cons, List.all_cons, Bool.and_eq_true] at hAll
      rcases hAll with ⟨hHead, hTail⟩
      rcases zip_range_all_dataLen kExp profileTag baseIdx br (off + 1) hTail with ⟨hLenBr, hPropsBr⟩
      unfold qrBlockTicketValid at hHead
      rcases (Bool.and_eq_true _ _).mp hHead with ⟨hDLen, hValOk⟩
      have hbLen : b.dataBytes.length = kExp := of_decide_eq_true hDLen
      have hSlotProps :
          b.ticketSlot.issued = true ∧
          b.ticketSlot.consumed = false ∧
          b.ticketSlot.profileTag = profileTag ∧
          b.report.accepted = true ∧
          b.report.h0Evaluated = true ∧
          b.report.npPass = true ∧
          b.report.forneyPass = true ∧
          b.report.checksPass = true ∧
          b.report.tailBound = true ∧
          b.report.hasTie = false := by
        have hOk := beq_iff_eq.mp hValOk
        unfold VerifiedTicketSlot.validateSoft at hOk
        split at hOk
        · rename_i hCond
          simp only [Bool.and_eq_true, Bool.not_eq_true', decide_eq_true_eq] at hCond
          rcases hCond with
            ⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨hIss, hCons⟩, _⟩, _⟩, _⟩, _⟩, hProf⟩, _⟩, hAcc⟩, _⟩, hTie⟩, hH0⟩, hNp⟩, hFo⟩, hCh⟩, hTb⟩
          exact ⟨hIss, hCons, hProf, hAcc, hH0, hNp, hFo, hCh, hTb, hTie⟩
        · nomatch hOk
      refine ⟨?_, ?_⟩
      · rw [List.flatMap_cons, List.length_append, hbLen, hLenBr, List.length_cons, Nat.succ_mul]
        omega
      · intro blk hMem
        rcases List.mem_cons.mp hMem with rfl | hInBr
        · exact ⟨hbLen, hSlotProps⟩
        · exact hPropsBr blk hInBr

/-- Theorem 71 (`qr_model2_deinterleave_bijection_atomic`):
    1. **ISO/IEC 18004 Section 8.6 QR Model 2 Interleave / De-Interleave Bijection:**
       For every valid QR Model 2 block schedule `(g1, k1, g2, k2, ec)` (`1 <= g1`,
       `g2 = 0 ∨ k2 = k1 + 1`), `qrModel2Deinterleave` and `qrModel2Interleave` are exact
       two-sided inverses between unpadded per-block codewords `(G1, G2)` and the flat
       `(g1 * (k1 + ec) + g2 * (k2 + ec))`-byte stream.
    2. **Two-Phase Atomic Multi-Block Commit (`qrModel2AtomicCommit`):**
       - On any failure (`st != .ok`), `callerOut` and every `VerifiedTicketSlot` remain untouched;
       - `st = .ok` holds iff `g1Blocks.length = g1`, `g2Blocks.length = g2`, `g1 + g2 <= looks`,
         and every one of the `g1 + g2` block `VerifiedTicketSlot` checks passes;
       - On `st = .ok`, exact `g1 * k1 + g2 * k2` data bytes are committed, all `g1 + g2` ticket
         slots are marked `consumed = true`, and every committed block carries an issued, unconsumed,
         tie-free accepted VTC report (`H0, NP, Forney, Checks, TailBound`). -/
theorem qr_model2_deinterleave_bijection_atomic :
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
          blk.report.hasTie = false))) := by
  refine ⟨?_, ?_⟩
  · intro g1 k1 g2 k2 ec hg1 hSpec
    have hBPos : 0 < g1 + g2 := by omega
    have hTotEq := qr_tot_eq g1 k1 g2 k2 ec
    have hDataCases := qr_dataTot_cases g1 k1 g2 k2 hSpec
    have hDataGe : k1 * (g1 + g2) ≤ g1 * k1 + g2 * k2 := by
      rcases hDataCases with ⟨_, hEq⟩ | ⟨_, hEq⟩ <;> omega
    refine ⟨?_, ?_⟩
    · intro G1 G2
      refine ⟨?_, ?_⟩
      · intro b1 c1
        have hb1B : b1.val < g1 + g2 := by omega
        unfold qrModel2Deinterleave qrModel2Interleave
        dsimp only
        by_cases hc1 : c1.val < k1
        · have hPosLtK1 : c1.val * (g1 + g2) + b1.val < k1 * (g1 + g2) :=
            lt_mul_of_lt_of_lt c1.val k1 (g1 + g2) b1.val hc1 hb1B
          have hPosLtTot : c1.val * (g1 + g2) + b1.val < g1 * (k1 + ec) + g2 * (k2 + ec) := by omega
          have hDiv : (c1.val * (g1 + g2) + b1.val) / (g1 + g2) = c1.val :=
            mul_add_div_local c1.val (g1 + g2) b1.val hb1B
          have hMod : (c1.val * (g1 + g2) + b1.val) % (g1 + g2) = b1.val :=
            mul_add_mod_local c1.val (g1 + g2) b1.val hb1B
          simp only [hc1, ↓reduceIte]
          simp only [hPosLtTot, ↓reduceDIte]
          simp only [hBPos, hPosLtK1, ↓reduceIte]
          simp only [hMod, b1.isLt, hDiv, c1.isLt, ↓reduceDIte]
        · have hEColLt : c1.val - k1 < ec := by omega
          have hOffLt : (c1.val - k1) * (g1 + g2) + b1.val < ec * (g1 + g2) :=
            lt_mul_of_lt_of_lt (c1.val - k1) ec (g1 + g2) b1.val hEColLt hb1B
          have hPosLtTot :
              (g1 * k1 + g2 * k2) + (c1.val - k1) * (g1 + g2) + b1.val <
                g1 * (k1 + ec) + g2 * (k2 + ec) := by omega
          have hNotLtK1 :
              ¬((g1 * k1 + g2 * k2) + (c1.val - k1) * (g1 + g2) + b1.val < k1 * (g1 + g2)) := by omega
          have hNotLtData :
              ¬((g1 * k1 + g2 * k2) + (c1.val - k1) * (g1 + g2) + b1.val < g1 * k1 + g2 * k2) := by omega
          have hSubEq :
              (g1 * k1 + g2 * k2) + (c1.val - k1) * (g1 + g2) + b1.val - (g1 * k1 + g2 * k2) =
                (c1.val - k1) * (g1 + g2) + b1.val := by omega
          have hDiv : ((c1.val - k1) * (g1 + g2) + b1.val) / (g1 + g2) = c1.val - k1 :=
            mul_add_div_local (c1.val - k1) (g1 + g2) b1.val hb1B
          have hMod : ((c1.val - k1) * (g1 + g2) + b1.val) % (g1 + g2) = b1.val :=
            mul_add_mod_local (c1.val - k1) (g1 + g2) b1.val hb1B
          have hK1Add : k1 + (c1.val - k1) = c1.val := by omega
          simp only [hc1, ↓reduceIte]
          simp only [hPosLtTot, ↓reduceDIte]
          simp only [hBPos, hNotLtK1, hNotLtData, ↓reduceIte]
          simp only [hSubEq, hMod, b1.isLt, hDiv, hK1Add, c1.isLt, ↓reduceDIte]
      · intro b2 c2
        have hg2Pos : 0 < g2 := Nat.lt_of_le_of_lt (Nat.zero_le _) b2.isLt
        have hk2Eq : k2 = k1 + 1 ∧ g1 * k1 + g2 * k2 = k1 * (g1 + g2) + g2 := by
          rcases hDataCases with ⟨hg20, _⟩ | hOk
          · omega
          · exact hOk
        have hRemLtB : g1 + b2.val < g1 + g2 := by omega
        have hNotRemG1 : ¬(g1 + b2.val < g1) := by omega
        have hRemSub : g1 + b2.val - g1 = b2.val := by omega
        unfold qrModel2Deinterleave qrModel2Interleave
        dsimp only
        by_cases hc2k1 : c2.val < k1
        · have hAssocPos : c2.val * (g1 + g2) + g1 + b2.val = c2.val * (g1 + g2) + (g1 + b2.val) := by
            omega
          have hPosLtK1 : c2.val * (g1 + g2) + (g1 + b2.val) < k1 * (g1 + g2) :=
            lt_mul_of_lt_of_lt c2.val k1 (g1 + g2) (g1 + b2.val) hc2k1 hRemLtB
          have hPosLtK1' : c2.val * (g1 + g2) + g1 + b2.val < k1 * (g1 + g2) := by omega
          have hPosLtTot : c2.val * (g1 + g2) + g1 + b2.val < g1 * (k1 + ec) + g2 * (k2 + ec) := by omega
          have hDiv : (c2.val * (g1 + g2) + g1 + b2.val) / (g1 + g2) = c2.val := by
            rw [hAssocPos]; exact mul_add_div_local c2.val (g1 + g2) (g1 + b2.val) hRemLtB
          have hMod : (c2.val * (g1 + g2) + g1 + b2.val) % (g1 + g2) = g1 + b2.val := by
            rw [hAssocPos]; exact mul_add_mod_local c2.val (g1 + g2) (g1 + b2.val) hRemLtB
          simp only [hc2k1, ↓reduceIte]
          simp only [hPosLtTot, ↓reduceDIte]
          simp only [hBPos, hPosLtK1', ↓reduceIte]
          simp only [hMod, hNotRemG1, hRemSub, b2.isLt, hDiv, c2.isLt, ↓reduceDIte]
        · by_cases hc2k2 : c2.val < k2
          · have hc2EqK1 : c2.val = k1 := by omega
            have hPosEq : k1 * (g1 + g2) + (c2.val - k1) * g2 + b2.val = k1 * (g1 + g2) + b2.val := by
              rw [hc2EqK1, Nat.sub_self, Nat.zero_mul, Nat.add_zero]
            have hNotLtK1 : ¬(k1 * (g1 + g2) + b2.val < k1 * (g1 + g2)) := by omega
            have hLtData : k1 * (g1 + g2) + b2.val < g1 * k1 + g2 * k2 := by omega
            have hLtTot : k1 * (g1 + g2) + b2.val < g1 * (k1 + ec) + g2 * (k2 + ec) := by omega
            have hSubB2 : k1 * (g1 + g2) + b2.val - k1 * (g1 + g2) = b2.val := by omega
            have hk1Lt : k1 < k2 + ec := by omega
            simp only [hc2k1, hc2k2, ↓reduceIte]
            simp only [hPosEq, hLtTot, ↓reduceDIte]
            simp only [hBPos, hNotLtK1, hLtData, ↓reduceIte]
            simp only [hSubB2, b2.isLt, hk1Lt, ↓reduceDIte]
            have hc2FinEq : (⟨k1, hk1Lt⟩ : Fin (k2 + ec)) = c2 := Fin.ext hc2EqK1.symm
            rw [hc2FinEq]
          · have hEColLt : c2.val - k2 < ec := by omega
            have hOffLt : (c2.val - k2) * (g1 + g2) + (g1 + b2.val) < ec * (g1 + g2) :=
              lt_mul_of_lt_of_lt (c2.val - k2) ec (g1 + g2) (g1 + b2.val) hEColLt hRemLtB
            have hPosLtTot :
                (g1 * k1 + g2 * k2) + (c2.val - k2) * (g1 + g2) + g1 + b2.val <
                  g1 * (k1 + ec) + g2 * (k2 + ec) := by omega
            have hNotLtK1 :
                ¬((g1 * k1 + g2 * k2) + (c2.val - k2) * (g1 + g2) + g1 + b2.val < k1 * (g1 + g2)) := by
              omega
            have hNotLtData :
                ¬((g1 * k1 + g2 * k2) + (c2.val - k2) * (g1 + g2) + g1 + b2.val < g1 * k1 + g2 * k2) := by
              omega
            have hSubEq :
                (g1 * k1 + g2 * k2) + (c2.val - k2) * (g1 + g2) + g1 + b2.val - (g1 * k1 + g2 * k2) =
                  (c2.val - k2) * (g1 + g2) + (g1 + b2.val) := by omega
            have hDiv : ((c2.val - k2) * (g1 + g2) + (g1 + b2.val)) / (g1 + g2) = c2.val - k2 :=
              mul_add_div_local (c2.val - k2) (g1 + g2) (g1 + b2.val) hRemLtB
            have hMod : ((c2.val - k2) * (g1 + g2) + (g1 + b2.val)) % (g1 + g2) = g1 + b2.val :=
              mul_add_mod_local (c2.val - k2) (g1 + g2) (g1 + b2.val) hRemLtB
            have hK2Add : k2 + (c2.val - k2) = c2.val := by omega
            simp only [hc2k1, hc2k2, ↓reduceIte]
            simp only [hPosLtTot, ↓reduceDIte]
            simp only [hBPos, hNotLtK1, hNotLtData, ↓reduceIte]
            simp only [hSubEq, hMod, hNotRemG1, hRemSub, b2.isLt, hDiv, hK2Add, c2.isLt, ↓reduceDIte]
    · intro stream idx
      unfold qrModel2Interleave qrModel2Deinterleave
      dsimp only
      simp only [hBPos, ↓reduceIte]
      by_cases hReg1 : idx.val < k1 * (g1 + g2)
      · simp only [hReg1, ↓reduceIte]
        have hColLtK1 : idx.val / (g1 + g2) < k1 :=
          div_lt_of_lt_mul_local idx.val k1 (g1 + g2) hReg1
        have hModLtB : idx.val % (g1 + g2) < g1 + g2 := Nat.mod_lt idx.val hBPos
        have hRecomp : (idx.val / (g1 + g2)) * (g1 + g2) + idx.val % (g1 + g2) = idx.val := by
          have hId := Nat.div_add_mod idx.val (g1 + g2)
          rw [Nat.mul_comm (g1 + g2) (idx.val / (g1 + g2))] at hId
          exact hId
        by_cases hr1 : idx.val % (g1 + g2) < g1
        · have hc1 : idx.val / (g1 + g2) < k1 + ec := by omega
          simp only [hr1, hc1, hColLtK1, ↓reduceDIte, ↓reduceIte]
          simp only [hRecomp, idx.isLt, ↓reduceDIte]
        · have hr2 : idx.val % (g1 + g2) - g1 < g2 := by omega
          have hc2 : idx.val / (g1 + g2) < k2 + ec := by
            rcases hDataCases with ⟨hg20, _⟩ | ⟨hk2Eq, _⟩ <;> omega
          have hRecomp2 :
              (idx.val / (g1 + g2)) * (g1 + g2) + g1 + (idx.val % (g1 + g2) - g1) = idx.val := by
            omega
          simp only [hr1, hr2, hc2, hColLtK1, ↓reduceDIte, ↓reduceIte]
          simp only [hRecomp2, idx.isLt, ↓reduceDIte]
      · simp only [hReg1, ↓reduceIte]
        by_cases hReg2 : idx.val < g1 * k1 + g2 * k2
        · simp only [hReg2, ↓reduceIte]
          have hk2Spec : k2 = k1 + 1 ∧ g1 * k1 + g2 * k2 = k1 * (g1 + g2) + g2 := by
            rcases hDataCases with ⟨_, hEq0⟩ | hOk
            · omega
            · exact hOk
          have hb2 : idx.val - k1 * (g1 + g2) < g2 := by omega
          have hk1LtK2 : k1 < k2 := by omega
          have hk1LtTot : k1 < k2 + ec := by omega
          have hk1NotLt : ¬(k1 < k1) := Nat.lt_irrefl k1
          have hRecomp :
              k1 * (g1 + g2) + (k1 - k1) * g2 + (idx.val - k1 * (g1 + g2)) = idx.val := by
            rw [Nat.sub_self, Nat.zero_mul, Nat.add_zero]; omega
          simp only [hb2, hk1LtTot, hk1NotLt, hk1LtK2, ↓reduceDIte, ↓reduceIte]
          simp only [hRecomp, idx.isLt, ↓reduceDIte]
        · simp only [hReg2, ↓reduceIte]
          have hEcOffLt : idx.val - (g1 * k1 + g2 * k2) < ec * (g1 + g2) := by
            have hIdx := idx.isLt; omega
          have hEColLt : (idx.val - (g1 * k1 + g2 * k2)) / (g1 + g2) < ec :=
            div_lt_of_lt_mul_local (idx.val - (g1 * k1 + g2 * k2)) ec (g1 + g2) hEcOffLt
          have hModLtB : (idx.val - (g1 * k1 + g2 * k2)) % (g1 + g2) < g1 + g2 :=
            Nat.mod_lt (idx.val - (g1 * k1 + g2 * k2)) hBPos
          have hEcRecomp :
              ((idx.val - (g1 * k1 + g2 * k2)) / (g1 + g2)) * (g1 + g2) +
                (idx.val - (g1 * k1 + g2 * k2)) % (g1 + g2) =
                idx.val - (g1 * k1 + g2 * k2) := by
            have hId := Nat.div_add_mod (idx.val - (g1 * k1 + g2 * k2)) (g1 + g2)
            rw [Nat.mul_comm (g1 + g2) ((idx.val - (g1 * k1 + g2 * k2)) / (g1 + g2))] at hId
            exact hId
          generalize hQ : (idx.val - (g1 * k1 + g2 * k2)) / (g1 + g2) = eCol at hEColLt hEcRecomp ⊢
          generalize hR : (idx.val - (g1 * k1 + g2 * k2)) % (g1 + g2) = eRem at hModLtB hEcRecomp ⊢
          by_cases hr1 : eRem < g1
          · have he1 : k1 + eCol < k1 + ec := by omega
            have hNotK1 : ¬(k1 + eCol < k1) := by omega
            have hSubK1 : k1 + eCol - k1 = eCol := by omega
            have hRecomp : (g1 * k1 + g2 * k2) + eCol * (g1 + g2) + eRem = idx.val := by omega
            simp only [hr1, he1, hNotK1, hSubK1, ↓reduceDIte, ↓reduceIte]
            simp only [hRecomp, idx.isLt, ↓reduceDIte]
          · have hr2 : eRem - g1 < g2 := by omega
            have he2 : k2 + eCol < k2 + ec := by omega
            have hk2GeK1 : k1 ≤ k2 := by
              rcases hDataCases with ⟨hg20, _⟩ | ⟨hk2Eq, _⟩ <;> omega
            have hNotK1 : ¬(k2 + eCol < k1) := by omega
            have hNotK2 : ¬(k2 + eCol < k2) := by omega
            have hSubK2 : k2 + eCol - k2 = eCol := by omega
            have hRecomp :
                (g1 * k1 + g2 * k2) + eCol * (g1 + g2) + g1 + (eRem - g1) = idx.val := by omega
            simp only [hr1, hr2, he2, hNotK1, hNotK2, hSubK2, ↓reduceDIte, ↓reduceIte]
            simp only [hRecomp, idx.isLt, ↓reduceDIte]
  · intro g1 k1 g2 k2 looks profileTag g1Blocks g2Blocks callerOut
    let allBlocks := g1Blocks ++ g2Blocks
    let indexedChecks :=
      ((List.range g1Blocks.length).zip g1Blocks).map (fun (i, b) => (i, k1, b)) ++
      ((List.range g2Blocks.length).zip g2Blocks).map (fun (i, b) => (g1 + i, k2, b))
    let hdrOk :=
      decide (g1Blocks.length = g1) &&
      decide (g2Blocks.length = g2) &&
      decide (g1 + g2 ≤ looks)
    let chkOk := indexedChecks.all (fun (idx, kExp, blk) => qrBlockTicketValid kExp profileTag idx blk)
    cases hHdr : hdrOk with
    | false =>
        have hCommit : qrModel2AtomicCommit g1 k1 g2 k2 looks profileTag g1Blocks g2Blocks callerOut =
            (OpStatus.errInvalidArg, callerOut, allBlocks.map QrStagedBlock.ticketSlot) := by
          unfold qrModel2AtomicCommit
          dsimp only [hdrOk] at hHdr
          simp only [hHdr, Bool.not_false, ↓reduceIte]
          rfl
        rw [hCommit]
        dsimp only
        refine ⟨fun _ => ⟨rfl, rfl⟩, ⟨fun h => OpStatus.noConfusion h, ?_⟩, fun h => OpStatus.noConfusion h⟩
        rintro ⟨h1, h2, h3, _⟩
        dsimp only [hdrOk] at hHdr
        rw [decide_eq_true h1, decide_eq_true h2, decide_eq_true h3] at hHdr
        nomatch hHdr
    | true =>
        have hHdrProps : g1Blocks.length = g1 ∧ g2Blocks.length = g2 ∧ g1 + g2 ≤ looks := by
          dsimp only [hdrOk] at hHdr
          simp only [Bool.and_eq_true, decide_eq_true_eq] at hHdr
          exact ⟨hHdr.1.1, hHdr.1.2, hHdr.2⟩
        cases hChk : chkOk with
        | false =>
            have hCommit : qrModel2AtomicCommit g1 k1 g2 k2 looks profileTag g1Blocks g2Blocks callerOut =
                (OpStatus.errRejectedUnverified, callerOut, allBlocks.map QrStagedBlock.ticketSlot) := by
              unfold qrModel2AtomicCommit
              dsimp only [hdrOk] at hHdr
              dsimp only [chkOk, indexedChecks] at hChk
              simp only [hHdr, hChk, Bool.not_true, Bool.not_false, Bool.false_eq_true, ↓reduceIte]
              rfl
            rw [hCommit]
            dsimp only
            refine ⟨fun _ => ⟨rfl, rfl⟩, ⟨fun h => OpStatus.noConfusion h, ?_⟩, fun h => OpStatus.noConfusion h⟩
            rintro ⟨_, _, _, hT⟩
            dsimp only [chkOk, indexedChecks] at hChk
            rw [hT] at hChk
            nomatch hChk
        | true =>
            have hCommit : qrModel2AtomicCommit g1 k1 g2 k2 looks profileTag g1Blocks g2Blocks callerOut =
                (OpStatus.ok, allBlocks.flatMap QrStagedBlock.dataBytes,
                 allBlocks.map (fun b => { b.ticketSlot with consumed := true })) := by
              unfold qrModel2AtomicCommit
              dsimp only [hdrOk] at hHdr
              dsimp only [chkOk, indexedChecks] at hChk
              simp only [hHdr, hChk, Bool.not_true, Bool.false_eq_true, ↓reduceIte]
              rfl
            rw [hCommit]
            dsimp only
            refine ⟨fun hNe => False.elim (hNe rfl),
                    ⟨fun _ => ⟨hHdrProps.1, hHdrProps.2.1, hHdrProps.2.2, hChk⟩, fun _ => rfl⟩,
                    ?_⟩
            intro _
            dsimp only [chkOk, indexedChecks] at hChk
            rw [List.all_append, Bool.and_eq_true] at hChk
            have hMapAll1 :
                (((List.range g1Blocks.length).map (· + 0)).zip g1Blocks).all
                  (fun (i, b) => qrBlockTicketValid k1 profileTag (0 + i) b) = true := by
              have hIdRange : (List.range g1Blocks.length).map (· + 0) = List.range g1Blocks.length := by
                simp
              rw [hIdRange]
              have h1 := hChk.1
              rw [List.all_map] at h1
              simpa [Function.comp] using h1
            have hMapAll2 :
                (((List.range g2Blocks.length).map (· + 0)).zip g2Blocks).all
                  (fun (i, b) => qrBlockTicketValid k2 profileTag (g1 + i) b) = true := by
              have hIdRange : (List.range g2Blocks.length).map (· + 0) = List.range g2Blocks.length := by
                simp
              rw [hIdRange]
              have h2 := hChk.2
              rw [List.all_map] at h2
              simpa [Function.comp] using h2
            rcases zip_range_all_dataLen k1 profileTag 0 g1Blocks 0 hMapAll1 with ⟨hLen1, hProps1⟩
            rcases zip_range_all_dataLen k2 profileTag g1 g2Blocks 0 hMapAll2 with ⟨hLen2, hProps2⟩
            refine ⟨rfl, ?_, ?_, ?_, ?_⟩
            · dsimp only [allBlocks]
              rw [List.flatMap_append, List.length_append, hLen1, hLen2, hHdrProps.1, hHdrProps.2.1]
            · dsimp only [allBlocks]
              rw [List.length_map, List.length_append, hHdrProps.1, hHdrProps.2.1]
            · intro slot hSlot
              rw [List.mem_map] at hSlot
              rcases hSlot with ⟨_, _, rfl⟩
              rfl
            · intro blk hMem
              change blk ∈ g1Blocks ++ g2Blocks at hMem
              rw [List.mem_append] at hMem
              rcases hMem with hM1 | hM2
              · exact (hProps1 blk hM1).2
              · exact (hProps2 blk hM2).2

end BobcatBounds
