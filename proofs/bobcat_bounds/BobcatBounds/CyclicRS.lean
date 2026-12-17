/-
  BobcatBounds/CyclicRS.lean
  Cyclic Reed-Solomon Theorems (Section 6.3):
    09 `rs_roots_distinct`        (M1 mandatory)
    10 `rs_systematic_shortening` (M1 mandatory)
    11 `rs_modified_syndromes`    (M1 mandatory)
    15 `chien_simple_roots`       (Early-M2 bonus)
    16 `forney_magnitude_exact`   (Early-M2 bonus)
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures
import BobcatBounds.GF8

namespace BobcatBounds

set_option maxRecDepth 200000
set_option maxHeartbeats 800000

/-! ### 1. Field & Power Helpers for `ValidRSModulus` -/

private theorem validRSModulus_mem {m16 : BitVec 16} (hm : ValidRSModulus m16) :
    m16 ∈ kGf8AllModuli := by
  rcases hm with rfl | rfl | rfl <;> simp [kGf8AllModuli, kMod11D, kMod12D, kMod187]

private theorem gf8Pow_zero (m16 : BitVec 16) (x : BitVec 8) :
    gf8Pow m16 x 0 = 1#8 := rfl

private theorem gf8Pow_one (m16 : BitVec 16) (x : BitVec 8) :
    gf8Pow m16 x 1 = x := by
  simp [gf8Pow, gf8Mul_one_right]

private theorem gf8Pow_succ_right (m16 : BitVec 16) (x : BitVec 8) (e : Nat) :
    gf8Pow m16 x (e + 1) = gf8Mul m16 (gf8Pow m16 x e) x := by
  rw [gf8Pow_add, gf8Pow_one]

private theorem gf8Pow_mul (m16 : BitVec 16) (x : BitVec 8) (a b : Nat) :
    gf8Pow m16 (gf8Pow m16 x a) b = gf8Pow m16 x (a * b) := by
  induction b with
  | zero => simp [gf8Pow]
  | succ k ih =>
    have hmul : a * (k + 1) = a + a * k := by
      rw [Nat.mul_succ, Nat.add_comm]
    simp only [gf8Pow, ih]
    rw [hmul, gf8Pow_add]

private theorem gf8Pow_nonzero {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (x : BitVec 8) (hx : x ≠ 0#8) (e : Nat) :
    gf8Pow m16 x e ≠ 0#8 := by
  have hmem := validRSModulus_mem hm
  induction e with
  | zero => intro h; cases h
  | succ k ih =>
    intro h0
    simp only [gf8Pow] at h0
    rcases (gf8Mul_eq_zero_iff hmem x (gf8Pow m16 x k)).mp h0 with rfl | hk0
    · exact hx rfl
    · exact ih hk0

private theorem gf8Pow_255_eq_one {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (x : BitVec 8) (hx : x ≠ 0#8) :
    gf8Pow m16 x 255 = 1#8 := by
  have hmem := validRSModulus_mem hm
  change gf8Mul m16 x (gf8Pow m16 x 254) = 1#8
  rw [← gf8Inv_eq_pow254]
  exact gf8_inv_valid_of_mem hmem x hx

private theorem gf8Pow_mod255 {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (x : BitVec 8) (hx : x ≠ 0#8) (e : Nat) :
    gf8Pow m16 x e = gf8Pow m16 x (e % 255) := by
  have hdiv : e = 255 * (e / 255) + e % 255 := (Nat.div_add_mod e 255).symm
  conv => lhs; rw [hdiv]
  rw [gf8Pow_add]
  have h255q : ∀ q, gf8Pow m16 x (255 * q) = 1#8 := by
    intro q
    induction q with
    | zero => rfl
    | succ k ih =>
      have hsp : 255 * (k + 1) = 255 * k + 255 := by omega
      rw [hsp, gf8Pow_add, ih, gf8Mul_one_left, gf8Pow_255_eq_one hm x hx]
  rw [h255q (e / 255), gf8Mul_one_left]

private theorem gf8_mul_cancel_left {m16 : BitVec 16} (hm : ValidRSModulus m16)
    {a b c : BitVec 8} (ha : a ≠ 0#8) (h : gf8Mul m16 a b = gf8Mul m16 a c) :
    b = c := by
  have hinv := gf8_inv_valid_of_mem (validRSModulus_mem hm) a ha
  calc
    b = gf8Mul m16 1#8 b := (gf8Mul_one_left m16 b).symm
    _ = gf8Mul m16 (gf8Mul m16 (gf8Inv m16 a) a) b := by rw [gf8Mul_comm m16 (gf8Inv m16 a) a, hinv]
    _ = gf8Mul m16 (gf8Inv m16 a) (gf8Mul m16 a b) := gf8Mul_assoc m16 _ _ _
    _ = gf8Mul m16 (gf8Inv m16 a) (gf8Mul m16 a c) := by rw [h]
    _ = gf8Mul m16 (gf8Mul m16 (gf8Inv m16 a) a) c := (gf8Mul_assoc m16 _ _ _).symm
    _ = gf8Mul m16 1#8 c := by rw [gf8Mul_comm m16 (gf8Inv m16 a) a, hinv]
    _ = c := gf8Mul_one_left m16 c

/-! ### 2. Theorem 09: `rs_roots_distinct` -/

private theorem gf8Mul_02_eq_mulX {m16 : BitVec 16} (hm : ValidRSModulus m16) (x : BitVec 8) :
    gf8Mul m16 0x02#8 x = gf8MulX (m16.truncate 8) x := by
  have hb : (List.range 8).all (fun i =>
      gf8Mul m16 0x02#8 (bvBasis 8 i) == gf8MulX (m16.truncate 8) (bvBasis 8 i)) = true := by
    rcases hm with rfl | rfl | rfl <;> decide
  exact f2_linear_eq_of_basis
    (gf8Mul m16 0x02#8)
    (gf8MulX (m16.truncate 8))
    (gf8Mul_zero_right m16 0x02#8)
    (gf8MulX_zero (m16.truncate 8))
    (gf8Mul_xor_right m16 0x02#8)
    (gf8MulX_xor (m16.truncate 8))
    (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
    x

private def checkOrder255Loop (lo : BitVec 8) : Nat → BitVec 8 → Bool
  | 0, _ => true
  | fuel + 1, cur => (cur != 1#8) && checkOrder255Loop lo fuel (gf8MulX lo cur)

private theorem checkOrder255Loop_spec {m16 : BitVec 16} (hm : ValidRSModulus m16) :
    ∀ (fuel start : Nat),
      checkOrder255Loop (m16.truncate 8) fuel (gf8Pow m16 0x02#8 start) = true →
      ∀ k, k < fuel → gf8Pow m16 0x02#8 (start + k) ≠ 1#8 := by
  intro fuel
  induction fuel with
  | zero => intro _ _ _ hk; omega
  | succ f ih =>
    intro start hloop k hk
    simp only [checkOrder255Loop, Bool.and_eq_true, bne_iff_ne] at hloop
    by_cases hk0 : k = 0
    · subst hk0
      simp only [Nat.add_zero]
      exact hloop.1
    · have hnext : gf8MulX (m16.truncate 8) (gf8Pow m16 0x02#8 start) = gf8Pow m16 0x02#8 (start + 1) := by
        rw [← gf8Mul_02_eq_mulX hm]
        rfl
      rw [hnext] at hloop
      have hsub := ih (start + 1) hloop.2 (k - 1) (by omega)
      have heq : start + 1 + (k - 1) = start + k := by omega
      rw [heq] at hsub
      exact hsub

private theorem prim02_order_255 {m16 : BitVec 16} (hm : ValidRSModulus m16)
    {d : Nat} (hd1 : 1 ≤ d) (hd255 : d < 255) :
    gf8Pow m16 0x02#8 d ≠ 1#8 := by
  have hcheck : checkOrder255Loop (m16.truncate 8) 254 (gf8Pow m16 0x02#8 1) = true := by
    rcases hm with rfl | rfl | rfl <;> decide
  have h := checkOrder255Loop_spec hm 254 1 hcheck (d - 1) (by omega)
  have heq : 1 + (d - 1) = d := by omega
  rw [heq] at h
  exact h

/-- Carmichael `\lambda(255) = \mathrm{lcm}(2, 4, 16) = 16`, so `p^15 mod 255` is the modular
    inverse of every `p` coprime to `255`. -/
private def pow15Mod255 (p : Nat) : Nat :=
  let p2 := (p * p) % 255
  let p3 := (p2 * p) % 255
  let p6 := (p3 * p3) % 255
  let p7 := (p6 * p) % 255
  let p14 := (p7 * p7) % 255
  (p14 * p) % 255

private theorem check_coprime255_inv :
    (List.range 255).all (fun p =>
      !(Nat.gcd p 255 == 1) || ((pow15Mod255 p * p) % 255 == 1)) = true := by
  decide

private theorem coprime255_mul_mod_ne_zero
    {prim d : Nat} (hp_lt : prim < 255) (hcop : Nat.gcd prim 255 = 1)
    (hd1 : 1 ≤ d) (hd255 : d < 255) :
    (prim * d) % 255 ≠ 0 := by
  have hall := of_range_all check_coprime255_inv prim hp_lt
  have hgcd_b : (Nat.gcd prim 255 == 1) = true := beq_iff_eq.mpr hcop
  rw [hgcd_b] at hall
  simp only [Bool.not_true, Bool.false_or, beq_iff_eq] at hall
  intro hmod0
  let inv := pow15Mod255 prim
  have hd_mod : d % 255 = 0 := by
    calc
      d % 255 = (1 * d) % 255 := by simp
      _ = (((inv * prim) % 255) * d) % 255 := by rw [hall]
      _ = ((inv * prim) * d) % 255 := by rw [Nat.mod_mul_mod]
      _ = (inv * (prim * d)) % 255 := by rw [Nat.mul_assoc]
      _ = 0 := by rw [Nat.mul_mod inv (prim * d) 255, hmod0]; simp
  have hd_eq : d % 255 = d := Nat.mod_eq_of_lt hd255
  omega

private theorem rsBeta_nonzero {m16 : BitVec 16} (hm : ValidRSModulus m16) (prim : Nat) :
    rsBeta m16 prim ≠ 0#8 :=
  gf8Pow_nonzero hm 0x02#8 (by decide) prim

private theorem rsBeta_pow_inj {m16 : BitVec 16} (hm : ValidRSModulus m16)
    {prim : Nat} (hp_lt : prim < 255) (hcop : Nat.gcd prim 255 = 1)
    {a b : Nat} (hab_ne : a ≠ b) (hdiff1 : a - b < 255) (hdiff2 : b - a < 255) :
    gf8Pow m16 (rsBeta m16 prim) a ≠ gf8Pow m16 (rsBeta m16 prim) b := by
  have hstep : ∀ {u v : Nat}, u < v → v - u < 255 →
      gf8Pow m16 (rsBeta m16 prim) u ≠ gf8Pow m16 (rsBeta m16 prim) v := by
    intro u v huv hv_lt heq
    have hv_split : v = u + (v - u) := by omega
    rw [hv_split, gf8Pow_add] at heq
    have hpu_nz : gf8Pow m16 (rsBeta m16 prim) u ≠ 0#8 :=
      gf8Pow_nonzero hm (rsBeta m16 prim) (rsBeta_nonzero hm prim) u
    have heq1 : 1#8 = gf8Pow m16 (rsBeta m16 prim) (v - u) := by
      apply gf8_mul_cancel_left hm hpu_nz
      rw [gf8Mul_one_right]
      exact heq
    unfold rsBeta at heq1
    rw [gf8Pow_mul, gf8Pow_mod255 hm 0x02#8 (by decide)] at heq1
    have hmod_nz := coprime255_mul_mod_ne_zero hp_lt hcop (by omega : 1 ≤ v - u) hv_lt
    have hmod_lt : (prim * (v - u)) % 255 < 255 := Nat.mod_lt _ (by decide)
    exact prim02_order_255 hm (by omega) hmod_lt heq1.symm
  by_cases hlt : a < b
  · exact hstep hlt hdiff2
  · have hgt : b < a := by omega
    exact fun h => hstep hgt hdiff1 h.symm

/-- Theorem 09 (`rs_roots_distinct`):
    For every valid RS parameter tuple `(m16, n, k, fcr, prim)`, all wire coordinate powers
    `X_j` (`0 <= j < n`) are nonzero and pairwise distinct, and all `r = n - k` generator roots
    `\beta^{fcr + i}` (`0 <= i < n - k`) are nonzero and pairwise distinct. -/
theorem rs_roots_distinct
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim) :
    (∀ j, j < n → rsWireLoc m16 n prim j ≠ 0#8) ∧
    (∀ j1, j1 < n → ∀ j2, j2 < n → j1 ≠ j2 → rsWireLoc m16 n prim j1 ≠ rsWireLoc m16 n prim j2) ∧
    (∀ i, i < n - k → rsGenRoot m16 fcr prim i ≠ 0#8) ∧
    (∀ i1, i1 < n - k → ∀ i2, i2 < n - k → i1 ≠ i2 →
      rsGenRoot m16 fcr prim i1 ≠ rsGenRoot m16 fcr prim i2) := by
  rcases hv with ⟨hm, _hk1, _hkn, _hn255, _hfcr, _hp1, hp255, hcop⟩
  refine ⟨?_, ?_, ?_, ?_⟩
  · intro j _hj
    exact gf8Pow_nonzero hm (rsBeta m16 prim) (rsBeta_nonzero hm prim) (n - 1 - j)
  · intro j1 hj1 j2 hj2 hne
    unfold rsWireLoc
    exact rsBeta_pow_inj hm hp255 hcop (by omega) (by omega) (by omega)
  · intro i _hi
    exact gf8Pow_nonzero hm (rsBeta m16 prim) (rsBeta_nonzero hm prim) (fcr + i)
  · intro i1 hi1 i2 hi2 hne
    unfold rsGenRoot
    exact rsBeta_pow_inj hm hp255 hcop (by omega) (by omega) (by omega)

/-! ### 3. Theorem 10: `rs_systematic_shortening` -/

private theorem rsHorner_foldl_acc (m16 : BitVec 16) (w : List (BitVec 8)) (z init : BitVec 8) :
    w.foldl (fun acc b => gf8Mul m16 acc z ^^^ b) init =
      gf8Mul m16 init (gf8Pow m16 z w.length) ^^^ rsHorner m16 w z := by
  induction w generalizing init with
  | nil =>
    simp [rsHorner, gf8Pow, gf8Mul_one_right]
  | cons a ws ih =>
    unfold rsHorner
    simp only [List.foldl_cons, List.length_cons]
    rw [ih (gf8Mul m16 init z ^^^ a), ih (gf8Mul m16 0#8 z ^^^ a)]
    simp only [gf8Mul_zero_left, BitVec.zero_xor, gf8Mul_xor_left, gf8Mul_assoc]
    rw [show gf8Mul m16 z (gf8Pow m16 z ws.length) = gf8Pow m16 z (ws.length + 1) from rfl]
    rw [BitVec.xor_assoc]

private theorem rsHorner_append (m16 : BitVec 16) (u v : List (BitVec 8)) (z : BitVec 8) :
    rsHorner m16 (u ++ v) z =
      gf8Mul m16 (rsHorner m16 u z) (gf8Pow m16 z v.length) ^^^ rsHorner m16 v z := by
  unfold rsHorner
  rw [List.foldl_append]
  exact rsHorner_foldl_acc m16 v z (rsHorner m16 u z)

private theorem rsHorner_cons (m16 : BitVec 16) (a : BitVec 8) (ws : List (BitVec 8)) (z : BitVec 8) :
    rsHorner m16 (a :: ws) z = gf8Mul m16 a (gf8Pow m16 z ws.length) ^^^ rsHorner m16 ws z := by
  change rsHorner m16 ([a] ++ ws) z = _
  rw [rsHorner_append]
  simp [rsHorner, gf8Mul_zero_left]

private theorem rsHorner_replicate_zero (m16 : BitVec 16) (r : Nat) (z : BitVec 8) :
    rsHorner m16 (List.replicate r 0#8) z = 0#8 := by
  induction r with
  | zero => rfl
  | succ k ih =>
    simp only [List.replicate_succ]
    rw [rsHorner_cons, gf8Mul_zero_left, BitVec.zero_xor, ih]

private theorem rsHorner_zipWith_xor (m16 : BitVec 16) :
    ∀ (u v : List (BitVec 8)) (z : BitVec 8),
      u.length = v.length →
      rsHorner m16 (List.zipWith (· ^^^ ·) u v) z = rsHorner m16 u z ^^^ rsHorner m16 v z
  | [], [], _, _ => by simp [rsHorner]
  | _ :: _, [], _, h => by simp at h
  | [], _ :: _, _, h => by simp at h
  | a :: us, b :: vs, z, h => by
      simp only [List.length_cons, Nat.add_right_cancel_iff] at h
      have hlen : (List.zipWith (· ^^^ ·) us vs).length = us.length := by
        simp [h]
      simp only [List.zipWith_cons_cons]
      rw [rsHorner_cons, rsHorner_cons, rsHorner_cons, hlen, ← h,
          rsHorner_zipWith_xor m16 us vs z h, gf8Mul_xor_left]
      exact bv_xor_xor_comm _ _ _ _

private theorem rsHorner_map_mul_right (m16 : BitVec 16) (u : List (BitVec 8)) (c z : BitVec 8) :
    rsHorner m16 (u.map (fun b => gf8Mul m16 b c)) z = gf8Mul m16 (rsHorner m16 u z) c := by
  induction u with
  | nil => simp [rsHorner, gf8Mul_zero_left]
  | cons a us ih =>
    simp only [List.map_cons]
    rw [rsHorner_cons, rsHorner_cons, List.length_map, ih, gf8Mul_xor_left]
    congr 1
    rw [gf8Mul_assoc, gf8Mul_comm m16 c (gf8Pow m16 z us.length), ← gf8Mul_assoc]

private theorem rsHorner_map_mul_left (m16 : BitVec 16) (u : List (BitVec 8)) (c z : BitVec 8) :
    rsHorner m16 (u.map (fun b => gf8Mul m16 c b)) z = gf8Mul m16 c (rsHorner m16 u z) := by
  have hmap : u.map (fun b => gf8Mul m16 c b) = u.map (fun b => gf8Mul m16 b c) := by
    apply List.map_congr_left
    intro b _; exact gf8Mul_comm m16 c b
  rw [hmap, rsHorner_map_mul_right, gf8Mul_comm]

private theorem list_getD_append_left {α : Type} (u v : List α) (d : α) (j : Nat) (hj : j < u.length) :
    (u ++ v).getD j d = u.getD j d := by
  simp [List.getD, List.getElem?_append_left hj]

private theorem list_getD_append_singleton {α : Type} (u : List α) (b d : α) :
    (u ++ [b]).getD u.length d = b := by
  simp [List.getD]

private theorem list_reverse_ind {α : Type} {P : List α → Prop}
    (hnil : P []) (hsnoc : ∀ (xs : List α) (x : α), P xs → P (xs ++ [x])) (ys : List α) :
    P ys := by
  have hrev : ∀ zs : List α, P zs.reverse := by
    intro zs
    induction zs with
    | nil => exact hnil
    | cons x rest ih =>
      simp only [List.reverse_cons]
      exact hsnoc rest.reverse x ih
  have h := hrev ys.reverse
  rw [List.reverse_reverse] at h
  exact h

/-- Exact equivalence between `rsSyndrome` and descending Horner evaluation at `\rho_i`. -/
private theorem rsSyndrome_eq_horner (m16 : BitVec 16) (fcr prim : Nat)
    (y : List (BitVec 8)) (i : Nat) :
    rsSyndrome m16 fcr prim y i = rsHorner m16 y (rsGenRoot m16 fcr prim i) := by
  let rho := rsGenRoot m16 fcr prim i
  have hpow_comm : ∀ (n j : Nat),
      gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + i) = gf8Pow m16 rho (n - 1 - j) := by
    intro n j
    unfold rsWireLoc
    dsimp only [rho]
    unfold rsGenRoot
    rw [gf8Pow_mul, gf8Pow_mul, Nat.mul_comm]
  unfold rsSyndrome
  dsimp only
  have hconv :
      (List.range y.length).foldl
        (fun acc j => acc ^^^ gf8Mul m16 (y.getD j 0#8) (gf8Pow m16 (rsWireLoc m16 y.length prim j) (fcr + i)))
        0#8 =
      (List.range y.length).foldl
        (fun acc j => acc ^^^ gf8Mul m16 (y.getD j 0#8) (gf8Pow m16 rho (y.length - 1 - j)))
        0#8 := by
    congr 1
    funext acc j
    rw [hpow_comm]
  rw [hconv]
  refine @list_reverse_ind (BitVec 8)
    (fun w =>
      (List.range w.length).foldl
        (fun acc j => acc ^^^ gf8Mul m16 (w.getD j 0#8) (gf8Pow m16 rho (w.length - 1 - j)))
        0#8 = rsHorner m16 w rho)
    rfl ?_ y
  intro ys b ih
  rw [rsHorner_append]
  simp only [List.length_append, List.length_cons, List.length_nil]
  rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
  have hscale :
      ∀ m, m ≤ ys.length →
        (List.range m).foldl
          (fun acc j => acc ^^^ gf8Mul m16 ((ys ++ [b]).getD j 0#8) (gf8Pow m16 rho ((ys.length + 1) - 1 - j)))
          0#8 =
        gf8Mul m16
          ((List.range m).foldl
            (fun acc j => acc ^^^ gf8Mul m16 (ys.getD j 0#8) (gf8Pow m16 rho (ys.length - 1 - j)))
            0#8)
          rho := by
    intro m hm
    induction m with
    | zero => simp [gf8Mul_zero_left]
    | succ t iht =>
      simp only [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
      rw [iht (by omega), gf8Mul_xor_left]
      congr 1
      rw [list_getD_append_left ys [b] 0#8 t (by omega)]
      have hexp : (ys.length + 1) - 1 - t = (ys.length - 1 - t) + 1 := by omega
      rw [hexp, gf8Pow_succ_right, gf8Mul_assoc]
  rw [hscale ys.length (Nat.le_refl ys.length), ih]
  rw [list_getD_append_singleton]
  have hzero : (ys.length + 1) - 1 - ys.length = 0 := by omega
  rw [hzero, gf8Pow_zero, gf8Mul_one_right]
  have hb_horner : rsHorner m16 [b] rho = b := by
    simp [rsHorner, gf8Mul_zero_left]
  rw [hb_horner, gf8Pow_one]

private theorem rsGenPolyDesc_spec (m16 : BitVec 16) (fcr prim r : Nat) :
    let g := rsGenPolyDesc m16 fcr prim r
    g.length = r + 1 ∧
    g.getD 0 0#8 = 1#8 ∧
    g = 1#8 :: g.drop 1 ∧
    (∀ i, i < r → rsHorner m16 g (rsGenRoot m16 fcr prim i) = 0#8) := by
  unfold rsGenPolyDesc
  induction r with
  | zero =>
    dsimp only [List.range_zero, List.foldl_nil]
    refine ⟨rfl, rfl, rfl, fun _ hi => by omega⟩
  | succ m ih =>
    rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
    let gm := (List.range m).foldl
      (fun g i =>
        List.zipWith (· ^^^ ·) (g ++ [0#8]) (0#8 :: g.map (fun c => gf8Mul m16 c (rsGenRoot m16 fcr prim i))))
      [1#8]
    change (let gNext := List.zipWith (· ^^^ ·) (gm ++ [0#8])
              (0#8 :: gm.map (fun c => gf8Mul m16 c (rsGenRoot m16 fcr prim m)))
            gNext.length = m + 1 + 1 ∧
            gNext.getD 0 0#8 = 1#8 ∧
            gNext = 1#8 :: gNext.drop 1 ∧
            (∀ i, i < m + 1 → rsHorner m16 gNext (rsGenRoot m16 fcr prim i) = 0#8))
    dsimp only at ih
    rcases ih with ⟨hlen_m, _h0_m, hcons_m, hroots_m⟩
    have hgm_len : gm.length = m + 1 := hlen_m
    let rootM := rsGenRoot m16 fcr prim m
    let shifted := gm ++ [0#8]
    let scaled := 0#8 :: gm.map (fun c => gf8Mul m16 c rootM)
    have hsh_len : shifted.length = m + 2 := by simp [shifted, hgm_len]
    have hsc_len : scaled.length = m + 2 := by simp [scaled, hgm_len]
    have hnext_len : (List.zipWith (· ^^^ ·) shifted scaled).length = m + 2 := by
      simp [hsh_len, hsc_len]
    have hnext_head :
        List.zipWith (· ^^^ ·) shifted scaled =
          1#8 :: (List.zipWith (· ^^^ ·) shifted scaled).drop 1 := by
      have hgm_cons : gm = 1#8 :: gm.drop 1 := hcons_m
      dsimp only [shifted, scaled]
      rw [hgm_cons]
      simp
    have hnext_get0 : (List.zipWith (· ^^^ ·) shifted scaled).getD 0 0#8 = 1#8 := by
      rw [hnext_head]; rfl
    refine ⟨hnext_len, hnext_get0, hnext_head, ?_⟩
    intro i hi
    let z := rsGenRoot m16 fcr prim i
    rw [rsHorner_zipWith_xor m16 shifted scaled z (by rw [hsh_len, hsc_len])]
    have hsh_ev : rsHorner m16 shifted z = gf8Mul m16 (rsHorner m16 gm z) z := by
      dsimp only [shifted]
      rw [rsHorner_append]
      simp [rsHorner, gf8Pow_one, gf8Mul_zero_left]
    have hsc_ev : rsHorner m16 scaled z = gf8Mul m16 (rsHorner m16 gm z) rootM := by
      dsimp only [scaled]
      rw [rsHorner_cons, gf8Mul_zero_left, BitVec.zero_xor, rsHorner_map_mul_right]
    rw [hsh_ev, hsc_ev]
    by_cases him : i < m
    · rw [hroots_m i him, gf8Mul_zero_left, gf8Mul_zero_left, BitVec.xor_self]
    · have hieq : i = m := by omega
      have hzeq : z = rootM := by dsimp only [z, rootM]; rw [hieq]
      rw [hzeq, BitVec.xor_self]

private theorem rsLfsrStep_length (m16 : BitVec 16) (gTail reg : List (BitVec 8)) (sym : BitVec 8)
    {r : Nat} (hg : gTail.length = r) (hreg : reg.length = r) :
    (rsLfsrStep m16 gTail reg sym).length = r := by
  unfold rsLfsrStep
  cases r with
  | zero =>
    have hg0 : gTail = [] := List.eq_nil_of_length_eq_zero hg
    subst hg0; simp
  | succ m =>
    cases reg with
    | nil => simp at hreg
    | cons r0 rs =>
      simp at hreg
      simp [hreg, hg]

private theorem rsLfsrStep_zero_reg (m16 : BitVec 16) (gTail : List (BitVec 8))
    {r : Nat} (hg : gTail.length = r) :
    rsLfsrStep m16 gTail (List.replicate r 0#8) 0#8 = List.replicate r 0#8 := by
  unfold rsLfsrStep
  have hrep : ∀ (k : Nat) (gs : List (BitVec 8)),
      gs.length = k →
      List.zipWith (fun rByte gByte => rByte ^^^ gf8Mul m16 0#8 gByte) (List.replicate k 0#8) gs =
        List.replicate k 0#8 := by
    intro k
    induction k with
    | zero => intro gs hgs; simp [List.eq_nil_of_length_eq_zero hgs]
    | succ t ih =>
      intro gs hgs
      cases gs with
      | nil => simp at hgs
      | cons g0 grest =>
        simp only [List.length_cons, Nat.add_right_cancel_iff] at hgs
        rw [List.replicate_succ, List.zipWith_cons_cons, gf8Mul_zero_left, BitVec.xor_zero]
        congr 1
        exact ih grest hgs
  cases r with
  | zero =>
    simp [List.eq_nil_of_length_eq_zero hg]
  | succ m =>
    have hfb : (0#8 ^^^ (List.replicate (m + 1) 0#8).getD 0 0#8) = 0#8 := by
      simp [List.replicate_succ, List.getD]
    have hsh : ((List.replicate (m + 1) 0#8).drop 1) ++ [0#8] = List.replicate (m + 1) 0#8 := by
      have hcomm : ∀ n, List.replicate n 0#8 ++ [0#8] = 0#8 :: List.replicate n 0#8 := by
        intro n
        induction n with
        | zero => rfl
        | succ t iht => simp [List.replicate_succ, iht]
      simp [List.replicate_succ, hcomm m]
    dsimp only
    rw [hfb, hsh]
    exact hrep (m + 1) gTail hg

private theorem rsLfsrStep_horner_at_root (m16 : BitVec 16) (fcr prim r : Nat)
    (reg : List (BitVec 8)) (sym : BitVec 8)
    (hreg : reg.length = r) {i : Nat} (hi : i < r) :
    let gTail := (rsGenPolyDesc m16 fcr prim r).drop 1
    let rho := rsGenRoot m16 fcr prim i
    rsHorner m16 (rsLfsrStep m16 gTail reg sym) rho =
      gf8Mul m16 (rsHorner m16 reg rho) rho ^^^ gf8Mul m16 sym (gf8Pow m16 rho r) := by
  dsimp only
  let g := rsGenPolyDesc m16 fcr prim r
  let gTail := g.drop 1
  let rho := rsGenRoot m16 fcr prim i
  rcases rsGenPolyDesc_spec m16 fcr prim r with ⟨hg_len, _hg0, hg_cons, hg_roots⟩
  have hgt_len : gTail.length = r := by
    dsimp only [gTail, g]; simp [hg_len]
  have hgt_eval : rsHorner m16 gTail rho = gf8Pow m16 rho r := by
    have hr0 := hg_roots i hi
    have hg_cons' : g = 1#8 :: gTail := hg_cons
    change rsHorner m16 g rho = 0#8 at hr0
    rw [hg_cons', rsHorner_cons] at hr0
    change gf8Mul m16 1#8 (gf8Pow m16 rho gTail.length) ^^^ rsHorner m16 gTail rho = 0#8 at hr0
    rw [hgt_len, gf8Mul_one_left] at hr0
    calc
      rsHorner m16 gTail rho = 0#8 ^^^ rsHorner m16 gTail rho := by simp
      _ = (gf8Pow m16 rho r ^^^ rsHorner m16 gTail rho) ^^^ rsHorner m16 gTail rho := by rw [← hr0]
      _ = gf8Pow m16 rho r := by rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
  cases r with
  | zero => omega
  | succ m =>
    cases reg with
    | nil => simp at hreg
    | cons r0 regRest =>
      simp only [List.length_cons, Nat.add_right_cancel_iff] at hreg
      unfold rsLfsrStep
      dsimp only
      let fb := sym ^^^ r0
      let shifted := regRest ++ [0#8]
      have hsh_len : shifted.length = m + 1 := by simp [shifted, hreg]
      have hzip_eq : ∀ (sh gs : List (BitVec 8)),
          List.zipWith (fun rByte gByte => rByte ^^^ gf8Mul m16 fb gByte) sh gs =
            List.zipWith (· ^^^ ·) sh (gs.map (fun gByte => gf8Mul m16 fb gByte)) := by
        intro sh gs
        induction gs generalizing sh with
        | nil => cases sh <;> rfl
        | cons g0 grest ih =>
          cases sh with
          | nil => rfl
          | cons s0 ss =>
            simp only [List.zipWith_cons_cons, List.map_cons]
            congr 1
            exact ih ss
      change rsHorner m16
        (List.zipWith (fun rByte gByte => rByte ^^^ gf8Mul m16 fb gByte) shifted gTail) rho =
        gf8Mul m16 (rsHorner m16 (r0 :: regRest) rho) rho ^^^ gf8Mul m16 sym (gf8Pow m16 rho (m + 1))
      rw [hzip_eq shifted gTail]
      rw [rsHorner_zipWith_xor m16 shifted (gTail.map (fun gByte => gf8Mul m16 fb gByte)) rho
            (by simp [hsh_len, hgt_len])]
      rw [rsHorner_map_mul_left, hgt_eval]
      have hsh_ev : rsHorner m16 shifted rho = gf8Mul m16 (rsHorner m16 regRest rho) rho := by
        dsimp only [shifted]
        rw [rsHorner_append]
        simp [rsHorner, gf8Pow_one, gf8Mul_zero_left]
      rw [hsh_ev, rsHorner_cons, hreg]
      dsimp only [fb]
      rw [gf8Mul_xor_left, gf8Mul_xor_left, gf8Mul_assoc, ← gf8Pow_succ_right]
      ac_rfl

private theorem rsParityDesc_spec (m16 : BitVec 16) (fcr prim r : Nat) (msg : List (BitVec 8)) :
    (rsParityDesc m16 fcr prim r msg).length = r ∧
    (∀ i, i < r →
      rsHorner m16 (rsParityDesc m16 fcr prim r msg) (rsGenRoot m16 fcr prim i) =
        gf8Mul m16 (rsHorner m16 msg (rsGenRoot m16 fcr prim i))
                   (gf8Pow m16 (rsGenRoot m16 fcr prim i) r)) := by
  let gTail := (rsGenPolyDesc m16 fcr prim r).drop 1
  have hgt_len : gTail.length = r := by
    have hlen := (rsGenPolyDesc_spec m16 fcr prim r).1
    dsimp only [gTail] at hlen ⊢
    simp [hlen]
  unfold rsParityDesc
  refine @list_reverse_ind (BitVec 8)
    (fun w =>
      (w.foldl (rsLfsrStep m16 ((rsGenPolyDesc m16 fcr prim r).drop 1)) (List.replicate r 0#8)).length = r ∧
      ∀ i, i < r →
        rsHorner m16
          (w.foldl (rsLfsrStep m16 ((rsGenPolyDesc m16 fcr prim r).drop 1)) (List.replicate r 0#8))
          (rsGenRoot m16 fcr prim i) =
        gf8Mul m16 (rsHorner m16 w (rsGenRoot m16 fcr prim i)) (gf8Pow m16 (rsGenRoot m16 fcr prim i) r))
    ?_ ?_ msg
  · refine ⟨by simp, fun i _ => ?_⟩
    rw [List.foldl_nil, rsHorner_replicate_zero]
    simp [rsHorner, gf8Mul_zero_left]
  · intro ms sym ih
    rw [List.foldl_append, List.foldl_cons, List.foldl_nil]
    refine ⟨rsLfsrStep_length m16 gTail _ sym hgt_len ih.1, ?_⟩
    intro i hi
    let rho := rsGenRoot m16 fcr prim i
    rw [rsLfsrStep_horner_at_root m16 fcr prim r _ sym ih.1 hi]
    rw [ih.2 i hi, rsHorner_append]
    simp only [List.length_cons, List.length_nil, Nat.zero_add, gf8Pow_one]
    have hsym : rsHorner m16 [sym] rho = sym := by simp [rsHorner, gf8Mul_zero_left]
    rw [hsym, gf8Mul_xor_left]
    congr 1
    rw [gf8Mul_assoc, gf8Mul_comm m16 (gf8Pow m16 rho r) rho, ← gf8Mul_assoc]

/-- Theorem 10 (`rs_systematic_shortening`):
    Systematic LFSR division encoding preserves the message prefix, produces exact length
    `msg.length + r` (`r = n - k`), has zero syndromes at all `r` generator roots, and commutes
    with leading virtual zero extension and truncation (`pad` leading `0x00` bytes). -/
theorem rs_systematic_shortening
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (_hv : ValidRSParams m16 n k fcr prim)
    (msg : List (BitVec 8)) (pad : Nat) :
    let r := n - k
    let cw := rsEncode m16 fcr prim r msg
    cw.length = msg.length + r ∧
    cw.take msg.length = msg ∧
    (∀ i, i < r → rsSyndrome m16 fcr prim cw i = 0#8) ∧
    rsParityDesc m16 fcr prim r (List.replicate pad 0#8 ++ msg) = rsParityDesc m16 fcr prim r msg ∧
    rsEncode m16 fcr prim r (List.replicate pad 0#8 ++ msg) = List.replicate pad 0#8 ++ cw ∧
    (rsEncode m16 fcr prim r (List.replicate pad 0#8 ++ msg)).drop pad = cw := by
  dsimp only
  let r := n - k
  rcases rsParityDesc_spec m16 fcr prim r msg with ⟨hpar_len, hpar_eval⟩
  have hcw_len : (rsEncode m16 fcr prim r msg).length = msg.length + r := by
    unfold rsEncode; simp [hpar_len]
  have hcw_take : (rsEncode m16 fcr prim r msg).take msg.length = msg := by
    unfold rsEncode; simp
  have hcw_syn : ∀ i, i < r → rsSyndrome m16 fcr prim (rsEncode m16 fcr prim r msg) i = 0#8 := by
    intro i hi
    rw [rsSyndrome_eq_horner]
    unfold rsEncode
    rw [rsHorner_append, hpar_len, hpar_eval i hi, BitVec.xor_self]
  have hpad_par :
      rsParityDesc m16 fcr prim r (List.replicate pad 0#8 ++ msg) =
        rsParityDesc m16 fcr prim r msg := by
    unfold rsParityDesc
    rw [List.foldl_append]
    let gTail := (rsGenPolyDesc m16 fcr prim r).drop 1
    have hgt_len : gTail.length = r := by
      have hlen := (rsGenPolyDesc_spec m16 fcr prim r).1
      dsimp only [gTail] at hlen ⊢
      simp [hlen]
    have hzeros : ∀ p,
        (List.replicate p 0#8).foldl (rsLfsrStep m16 gTail) (List.replicate r 0#8) =
          List.replicate r 0#8 := by
      intro p
      induction p with
      | zero => rfl
      | succ t ih =>
        simp only [List.replicate_succ, List.foldl_cons]
        rw [rsLfsrStep_zero_reg m16 gTail hgt_len, ih]
    rw [hzeros pad]
  have hpad_enc :
      rsEncode m16 fcr prim r (List.replicate pad 0#8 ++ msg) =
        List.replicate pad 0#8 ++ rsEncode m16 fcr prim r msg := by
    unfold rsEncode
    rw [hpad_par, List.append_assoc]
  have hpad_drop :
      (rsEncode m16 fcr prim r (List.replicate pad 0#8 ++ msg)).drop pad =
        rsEncode m16 fcr prim r msg := by
    rw [hpad_enc]
    simp
  exact ⟨hcw_len, hcw_take, hcw_syn, hpad_par, hpad_enc, hpad_drop⟩

/-! ### 4. Ascending-Degree `Poly8` Algebra & Theorem 11 (`rs_modified_syndromes`) -/

private theorem poly8Coeff_nil (d : Nat) : poly8Coeff [] d = 0#8 := by
  simp [poly8Coeff]

private theorem poly8Coeff_cons_zero (a : BitVec 8) (ps : Poly8) :
    poly8Coeff (a :: ps) 0 = a := rfl

private theorem poly8Coeff_cons_succ (a : BitVec 8) (ps : Poly8) (d : Nat) :
    poly8Coeff (a :: ps) (d + 1) = poly8Coeff ps d := rfl

private theorem poly8Coeff_add (p q : Poly8) (d : Nat) :
    poly8Coeff (poly8Add p q) d = poly8Coeff p d ^^^ poly8Coeff q d := by
  induction p generalizing q d with
  | nil =>
    simp [poly8Add, poly8Coeff_nil]
  | cons a ps ih =>
    cases q with
    | nil =>
      simp [poly8Add, poly8Coeff_nil]
    | cons b qs =>
      cases d with
      | zero => rfl
      | succ m => exact ih qs m

private theorem poly8Coeff_scale (m16 : BitVec 16) (c : BitVec 8) (p : Poly8) (d : Nat) :
    poly8Coeff (poly8Scale m16 c p) d = gf8Mul m16 c (poly8Coeff p d) := by
  induction p generalizing d with
  | nil => simp [poly8Scale, poly8Coeff_nil, gf8Mul_zero_right]
  | cons a ps ih =>
    cases d with
    | zero => rfl
    | succ m => exact ih m

private theorem poly8Add_length_le {r : Nat} (p q : Poly8)
    (hp : p.length ≤ r) (hq : q.length ≤ r) :
    (poly8Add p q).length ≤ r := by
  have hadd_len : ∀ (u v : Poly8), (poly8Add u v).length = max u.length v.length := by
    intro u
    induction u with
    | nil => intro v; simp [poly8Add]
    | cons a us ih =>
      intro v
      cases v with
      | nil => simp [poly8Add]
      | cons b vs =>
        simp only [poly8Add, List.length_cons, ih vs]
        omega
  rw [hadd_len]
  omega

private theorem poly8Coeff_mul_nil_right (m16 : BitVec 16) (p : Poly8) (d : Nat) :
    poly8Coeff (poly8Mul m16 p []) d = 0#8 := by
  induction p generalizing d with
  | nil => simp [poly8Mul, poly8Coeff_nil]
  | cons a ps ih =>
    simp only [poly8Mul, poly8Scale, List.map_nil, poly8Add]
    cases d with
    | zero => rfl
    | succ m => exact ih m

private theorem poly8Coeff_mul_cons_right (m16 : BitVec 16) (p : Poly8) (c : BitVec 8) (qs : Poly8) :
    poly8Coeff (poly8Mul m16 p (c :: qs)) 0 = gf8Mul m16 c (poly8Coeff p 0) ∧
    (∀ d, poly8Coeff (poly8Mul m16 p (c :: qs)) (d + 1) =
            gf8Mul m16 c (poly8Coeff p (d + 1)) ^^^ poly8Coeff (poly8Mul m16 p qs) d) := by
  induction p with
  | nil =>
    refine ⟨by simp [poly8Mul, poly8Coeff_nil, gf8Mul_zero_right], fun _ => ?_⟩
    simp [poly8Mul, poly8Coeff_nil, gf8Mul_zero_right]
  | cons a ps ih =>
    refine ⟨?_, ?_⟩
    · simp [poly8Mul, poly8Scale, poly8Add, poly8Coeff, gf8Mul_comm]
    · intro d
      change poly8Coeff
        (poly8Add (gf8Mul m16 a c :: poly8Scale m16 a qs) (0#8 :: poly8Mul m16 ps (c :: qs))) (d + 1) = _
      rw [poly8Coeff_add]
      cases d with
      | zero =>
        simp only [poly8Coeff_cons_succ, ih.1]
        rw [poly8Coeff_scale]
        change gf8Mul m16 a (poly8Coeff qs 0) ^^^ gf8Mul m16 c (poly8Coeff ps 0) =
               gf8Mul m16 c (poly8Coeff ps 0) ^^^
                 poly8Coeff (poly8Add (poly8Scale m16 a qs) (0#8 :: poly8Mul m16 ps qs)) 0
        rw [poly8Coeff_add, poly8Coeff_scale, poly8Coeff_cons_zero, BitVec.xor_zero]
        exact BitVec.xor_comm _ _
      | succ m =>
        simp only [poly8Coeff_cons_succ, ih.2 m]
        rw [poly8Coeff_scale]
        change gf8Mul m16 a (poly8Coeff qs (m + 1)) ^^^
                 (gf8Mul m16 c (poly8Coeff ps (m + 1)) ^^^ poly8Coeff (poly8Mul m16 ps qs) m) =
               gf8Mul m16 c (poly8Coeff ps (m + 1)) ^^^
                 poly8Coeff (poly8Add (poly8Scale m16 a qs) (0#8 :: poly8Mul m16 ps qs)) (m + 1)
        rw [poly8Coeff_add, poly8Coeff_scale, poly8Coeff_cons_succ]
        ac_rfl

private theorem poly8Coeff_mul_comm (m16 : BitVec 16) (p q : Poly8) (d : Nat) :
    poly8Coeff (poly8Mul m16 p q) d = poly8Coeff (poly8Mul m16 q p) d := by
  induction p generalizing d with
  | nil =>
    simp [poly8Mul, poly8Coeff_nil, poly8Coeff_mul_nil_right]
  | cons a ps ih =>
    simp only [poly8Mul]
    rw [poly8Coeff_add, poly8Coeff_scale]
    cases d with
    | zero =>
      rw [poly8Coeff_cons_zero, BitVec.xor_zero, (poly8Coeff_mul_cons_right m16 q a ps).1]
    | succ m =>
      rw [poly8Coeff_cons_succ, ih m, (poly8Coeff_mul_cons_right m16 q a ps).2 m]

private theorem poly8Eval_add (m16 : BitVec 16) (p q : Poly8) (z : BitVec 8) :
    poly8Eval m16 (poly8Add p q) z = poly8Eval m16 p z ^^^ poly8Eval m16 q z := by
  induction p generalizing q with
  | nil => simp [poly8Add, poly8Eval]
  | cons a ps ih =>
    cases q with
    | nil => simp [poly8Add, poly8Eval]
    | cons b qs =>
      simp only [poly8Add, poly8Eval, ih qs, gf8Mul_xor_right]
      exact bv_xor_xor_comm _ _ _ _

private theorem poly8Eval_scale (m16 : BitVec 16) (c : BitVec 8) (p : Poly8) (z : BitVec 8) :
    poly8Eval m16 (poly8Scale m16 c p) z = gf8Mul m16 c (poly8Eval m16 p z) := by
  induction p with
  | nil => simp [poly8Scale, poly8Eval, gf8Mul_zero_right]
  | cons a ps ih =>
    change poly8Eval m16 (gf8Mul m16 c a :: poly8Scale m16 c ps) z =
           gf8Mul m16 c (a ^^^ gf8Mul m16 z (poly8Eval m16 ps z))
    simp only [poly8Eval, ih, gf8Mul_xor_right]
    congr 1
    rw [← gf8Mul_assoc, gf8Mul_comm m16 z c, gf8Mul_assoc]

private theorem poly8Eval_mul (m16 : BitVec 16) (p q : Poly8) (z : BitVec 8) :
    poly8Eval m16 (poly8Mul m16 p q) z = gf8Mul m16 (poly8Eval m16 p z) (poly8Eval m16 q z) := by
  induction p with
  | nil => simp [poly8Mul, poly8Eval, gf8Mul_zero_left]
  | cons a ps ih =>
    simp only [poly8Mul, poly8Eval, poly8Eval_add, poly8Eval_scale, BitVec.zero_xor, ih]
    rw [gf8Mul_xor_left, gf8Mul_assoc]

private theorem rsLocatorPoly_length (m16 : BitVec 16) (n prim : Nat) (L : List Nat) :
    (rsLocatorPoly m16 n prim L).length = L.length + 1 := by
  have hadd_len : ∀ (u v : Poly8), (poly8Add u v).length = max u.length v.length := by
    intro u
    induction u with
    | nil => intro v; simp [poly8Add]
    | cons a us ih =>
      intro v
      cases v with
      | nil => simp [poly8Add]
      | cons b vs =>
        simp only [poly8Add, List.length_cons, ih vs]
        omega
  induction L with
  | nil => rfl
  | cons u us ih =>
    simp only [rsLocatorPoly, poly8Mul]
    rw [hadd_len]
    simp only [poly8Scale, List.length_map, List.length_cons, hadd_len, List.length_nil, ih]
    omega

private theorem rsLocatorPoly_eval_zero_of_mem {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (n prim : Nat) (L : List Nat) {j : Nat} (hmem : j ∈ L) :
    poly8Eval m16 (rsLocatorPoly m16 n prim L) (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8 := by
  induction L with
  | nil => cases hmem
  | cons u us ih =>
    simp only [rsLocatorPoly, poly8Eval_mul]
    rcases List.mem_cons.mp hmem with rfl | htail
    · have hx_nz : rsWireLoc m16 n prim j ≠ 0#8 :=
        gf8Pow_nonzero hm (rsBeta m16 prim) (rsBeta_nonzero hm prim) (n - 1 - j)
      have hfac : poly8Eval m16 [1#8, rsWireLoc m16 n prim j] (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8 := by
        simp only [poly8Eval, gf8Mul_zero_right, BitVec.xor_zero]
        rw [gf8Mul_comm, gf8_inv_valid_of_mem (validRSModulus_mem hm) _ hx_nz, BitVec.xor_self]
      rw [hfac, gf8Mul_zero_left]
    · rw [ih htail, gf8Mul_zero_right]

/-- Single-source geometric convolution identity:
    if `poly8Coeff p m = \alpha * X^m` for all `m <= deg + i` (`X \ne 0`) and `q.length <= deg + 1`,
    then coefficient `deg + i` of `p * q` equals `\alpha * X^{deg + i} * q(X^{-1})`. -/
private theorem poly8Mul_geom_coeff {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (p q : Poly8) (α X : BitVec 8) (hX : X ≠ 0#8) :
    ∀ (deg i : Nat),
      q.length ≤ deg + 1 →
      (∀ m, m ≤ deg + i → poly8Coeff p m = gf8Mul m16 α (gf8Pow m16 X m)) →
      poly8Coeff (poly8Mul m16 p q) (deg + i) =
        gf8Mul m16 α (gf8Mul m16 (gf8Pow m16 X (deg + i)) (poly8Eval m16 q (gf8Inv m16 X))) := by
  induction q with
  | nil =>
    intro deg i _ _
    rw [poly8Coeff_mul_nil_right]
    simp [poly8Eval, gf8Mul_zero_right]
  | cons c qs ih =>
    intro deg i hqlen hp
    have hinv : gf8Mul m16 X (gf8Inv m16 X) = 1#8 :=
      gf8_inv_valid_of_mem (validRSModulus_mem hm) X hX
    cases deg with
    | zero =>
      simp only [List.length_cons, Nat.add_le_add_iff_right, Nat.le_zero_eq] at hqlen
      have hqs_nil : qs = [] := List.eq_nil_of_length_eq_zero hqlen
      subst hqs_nil
      simp only [Nat.zero_add, poly8Eval, gf8Mul_zero_right, BitVec.xor_zero]
      cases i with
      | zero =>
        rw [(poly8Coeff_mul_cons_right m16 p c []).1, hp 0 (Nat.le_refl 0)]
        rw [gf8Mul_comm m16 c, gf8Mul_assoc]
      | succ t =>
        rw [(poly8Coeff_mul_cons_right m16 p c []).2 t, poly8Coeff_mul_nil_right, BitVec.xor_zero,
            hp (t + 1) (by omega)]
        rw [gf8Mul_comm m16 c, gf8Mul_assoc]
    | succ d =>
      simp only [List.length_cons, Nat.add_le_add_iff_right] at hqlen
      have hidx : d + 1 + i = (d + i) + 1 := by omega
      rw [hidx, (poly8Coeff_mul_cons_right m16 p c qs).2 (d + i)]
      rw [hp (d + i + 1) (by omega)]
      rw [ih d i hqlen (fun m hm_le => hp m (by omega))]
      have hpow_step :
          gf8Pow m16 X (d + i) = gf8Mul m16 (gf8Pow m16 X (d + 1 + i)) (gf8Inv m16 X) := by
        calc
          gf8Pow m16 X (d + i) = gf8Mul m16 (gf8Pow m16 X (d + i)) 1#8 := (gf8Mul_one_right _ _).symm
          _ = gf8Mul m16 (gf8Pow m16 X (d + i)) (gf8Mul m16 X (gf8Inv m16 X)) := by rw [hinv]
          _ = gf8Mul m16 (gf8Mul m16 (gf8Pow m16 X (d + i)) X) (gf8Inv m16 X) := (gf8Mul_assoc _ _ _ _).symm
          _ = gf8Mul m16 (gf8Pow m16 X (d + 1 + i)) (gf8Inv m16 X) := by
                rw [← gf8Pow_succ_right, hidx]
      rw [← hidx, hpow_step]
      simp only [poly8Eval]
      rw [gf8Mul_xor_right m16 (gf8Pow m16 X (d + 1 + i)), gf8Mul_xor_right m16 α]
      congr 1
      · rw [gf8Mul_comm m16 c, gf8Mul_assoc, gf8Mul_comm m16 (gf8Pow m16 X (d + 1 + i)) c,
            ← gf8Mul_assoc]
      · rw [gf8Mul_assoc m16 (gf8Pow m16 X (d + 1 + i))]

private theorem poly8Mul_add_left_coeff (m16 : BitVec 16) (p1 p2 q : Poly8) (d : Nat) :
    poly8Coeff (poly8Mul m16 (poly8Add p1 p2) q) d =
      poly8Coeff (poly8Mul m16 p1 q) d ^^^ poly8Coeff (poly8Mul m16 p2 q) d := by
  induction q generalizing d with
  | nil =>
    simp [poly8Coeff_mul_nil_right]
  | cons c qs ih =>
    cases d with
    | zero =>
      rw [(poly8Coeff_mul_cons_right m16 _ c qs).1,
          (poly8Coeff_mul_cons_right m16 p1 c qs).1,
          (poly8Coeff_mul_cons_right m16 p2 c qs).1,
          poly8Coeff_add, gf8Mul_xor_right]
    | succ m =>
      rw [(poly8Coeff_mul_cons_right m16 _ c qs).2 m,
          (poly8Coeff_mul_cons_right m16 p1 c qs).2 m,
          (poly8Coeff_mul_cons_right m16 p2 c qs).2 m,
          poly8Coeff_add, gf8Mul_xor_right, ih m]
      exact bv_xor_xor_comm _ _ _ _

private theorem rsSyndrome_zipWith_xor (m16 : BitVec 16) (fcr prim : Nat)
    (cw err : List (BitVec 8)) (hlen : cw.length = err.length) (i : Nat) :
    rsSyndrome m16 fcr prim (List.zipWith (· ^^^ ·) cw err) i =
      rsSyndrome m16 fcr prim cw i ^^^ rsSyndrome m16 fcr prim err i := by
  rw [rsSyndrome_eq_horner, rsSyndrome_eq_horner, rsSyndrome_eq_horner]
  exact rsHorner_zipWith_xor m16 cw err (rsGenRoot m16 fcr prim i) hlen

private def rsSingleGeomPoly (m16 : BitVec 16) (r : Nat) (α X : BitVec 8) : Poly8 :=
  (List.range r).map (fun t => gf8Mul m16 α (gf8Pow m16 X t))

private theorem rsSingleGeomPoly_coeff (m16 : BitVec 16) {r t : Nat} (ht : t < r) (α X : BitVec 8) :
    poly8Coeff (rsSingleGeomPoly m16 r α X) t = gf8Mul m16 α (gf8Pow m16 X t) := by
  unfold poly8Coeff rsSingleGeomPoly
  have hlen : t < ((List.range r).map (fun m => gf8Mul m16 α (gf8Pow m16 X m))).length := by
    simp [ht]
  rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hlen]
  simp

private theorem rsSyndromePoly_decomp_coeff (m16 : BitVec 16) (fcr prim r : Nat)
    (err : List (BitVec 8)) {t : Nat} (ht : t < r) :
    let n := err.length
    let sumPoly :=
      (List.range n).foldl
        (fun acc j =>
          let xj := rsWireLoc m16 n prim j
          let αj := gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)
          poly8Add acc (rsSingleGeomPoly m16 r αj xj))
        []
    poly8Coeff (rsSyndromePoly m16 fcr prim r err) t = poly8Coeff sumPoly t := by
  dsimp only
  let n := err.length
  unfold rsSyndromePoly poly8Coeff
  have hlen : t < ((List.range r).map (rsSyndrome m16 fcr prim err)).length := by simp [ht]
  rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hlen]
  simp only [List.getElem_map, List.getElem_range, Option.getD_some]
  unfold rsSyndrome
  dsimp only
  have hfold : ∀ m, m ≤ n →
      (List.range m).foldl
        (fun acc j =>
          acc ^^^ gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + t)))
        0#8 =
      poly8Coeff
        ((List.range m).foldl
          (fun acc j =>
            let xj := rsWireLoc m16 n prim j
            let αj := gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)
            poly8Add acc (rsSingleGeomPoly m16 r αj xj))
          [])
        t := by
    intro m hm
    induction m with
    | zero => simp [poly8Coeff_nil]
    | succ s ih =>
      simp only [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
      rw [poly8Coeff_add, ← ih (by omega), rsSingleGeomPoly_coeff m16 ht]
      rw [gf8Mul_assoc, ← gf8Pow_add]
  exact hfold n (Nat.le_refl n)

private theorem poly8Mul_coeff_congr_left (m16 : BitVec 16) (p1 p2 q : Poly8) (B : Nat)
    (heq : ∀ m, m ≤ B → poly8Coeff p1 m = poly8Coeff p2 m) :
    ∀ d, d ≤ B → poly8Coeff (poly8Mul m16 p1 q) d = poly8Coeff (poly8Mul m16 p2 q) d := by
  induction q with
  | nil =>
    intro d _; simp [poly8Coeff_mul_nil_right]
  | cons c qs ih =>
    intro d hd
    cases d with
    | zero =>
      rw [(poly8Coeff_mul_cons_right m16 p1 c qs).1,
          (poly8Coeff_mul_cons_right m16 p2 c qs).1,
          heq 0 (Nat.zero_le B)]
    | succ t =>
      rw [(poly8Coeff_mul_cons_right m16 p1 c qs).2 t,
          (poly8Coeff_mul_cons_right m16 p2 c qs).2 t,
          heq (t + 1) hd, ih t (by omega)]

private theorem poly8Mul_coeff_congr_right (m16 : BitVec 16) (p q1 q2 : Poly8) (B : Nat)
    (heq : ∀ m, m ≤ B → poly8Coeff q1 m = poly8Coeff q2 m) :
    ∀ d, d ≤ B → poly8Coeff (poly8Mul m16 p q1) d = poly8Coeff (poly8Mul m16 p q2) d := by
  intro d hd
  rw [poly8Coeff_mul_comm m16 p q1 d, poly8Coeff_mul_comm m16 p q2 d]
  exact poly8Mul_coeff_congr_left m16 q1 q2 p B heq d hd

/-- Theorem 11 (`rs_modified_syndromes`):
    For valid RS parameters (`r = n - k`), any codeword `cw` of length `n` with zero syndromes,
    any additive error vector `err` of length `n`, received word `y = cw \oplus err`, and any
    declared erasure list `erasures` of length `e <= r`, `rsModifiedSyndromes` has length `r - e`
    and sample `i` (`0 <= i < r - e`) equals the sum over unknown error positions `j \notin E`
    of `\Delta_j X_j^{fcr + e + i} \Gamma(X_j^{-1})`. -/
theorem rs_modified_syndromes
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (cw err : List (BitVec 8))
    (hcw_len : cw.length = n)
    (herr_len : err.length = n)
    (hcw_syn : ∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8)
    (erasures : List Nat)
    (he_le : erasures.length ≤ n - k) :
    let r := n - k
    let e := erasures.length
    let y := List.zipWith (· ^^^ ·) cw err
    let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
    modSyn.length = r - e ∧
    (∀ i, i < r - e → modSyn.getD i 0#8 = rsUnknownErrorSum m16 n fcr prim err erasures i) := by
  dsimp only
  let r := n - k
  let e := erasures.length
  let y := List.zipWith (· ^^^ ·) cw err
  have hm : ValidRSModulus m16 := hv.1
  have hy_len : y.length = n := by dsimp only [y]; simp [hcw_len, herr_len]
  have hmod_len : (rsModifiedSyndromes m16 fcr prim r y erasures).length = r - e := by
    unfold rsModifiedSyndromes poly8ModZr
    simp [e]
  refine ⟨hmod_len, ?_⟩
  intro i hi
  have hei_lt : e + i < r := by omega
  have hsyn_eq : rsSyndromePoly m16 fcr prim r y = rsSyndromePoly m16 fcr prim r err := by
    unfold rsSyndromePoly
    apply List.map_congr_left
    intro t ht
    have ht_lt : t < r := List.mem_range.mp ht
    rw [rsSyndrome_zipWith_xor m16 fcr prim cw err (by rw [hcw_len, herr_len]) t,
        hcw_syn t ht_lt, BitVec.zero_xor]
  unfold rsModifiedSyndromes
  dsimp only
  rw [hy_len, hsyn_eq]
  let gamma := rsLocatorPoly m16 n prim erasures
  have hgamma_len : gamma.length = e + 1 := rsLocatorPoly_length m16 n prim erasures
  have hdrop_get :
      ((poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r err) gamma)).drop e).getD i 0#8 =
        poly8Coeff (poly8Mul m16 (rsSyndromePoly m16 fcr prim r err) gamma) (e + i) := by
    unfold poly8ModZr
    have h1 : i < (((List.range r).map
        (poly8Coeff (poly8Mul m16 (rsSyndromePoly m16 fcr prim r err) gamma))).drop e).length := by
      simp [r, e, hi]
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem h1]
    simp
  rw [hdrop_get]
  let sumPoly :=
    (List.range n).foldl
      (fun acc j =>
        let xj := rsWireLoc m16 n prim j
        let αj := gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)
        poly8Add acc (rsSingleGeomPoly m16 r αj xj))
      []
  have hcongr := poly8Mul_coeff_congr_left m16 (rsSyndromePoly m16 fcr prim r err) sumPoly gamma (e + i)
    (fun m hm_le => by
      have h := rsSyndromePoly_decomp_coeff m16 fcr prim r err (by omega : m < r)
      dsimp only at h
      rw [herr_len] at h
      exact h)
    (e + i) (Nat.le_refl _)
  rw [hcongr]
  unfold rsUnknownErrorSum
  change poly8Coeff (poly8Mul m16 sumPoly gamma) (e + i) =
    (List.range n).foldl
      (fun acc j =>
        if decide (j ∈ erasures) then acc
        else
          acc ^^^ gf8Mul m16 (err.getD j 0#8)
            (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + e + i))
                        (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim j)))))
      0#8
  have hstep : ∀ m, m ≤ n →
      poly8Coeff
        (poly8Mul m16
          ((List.range m).foldl
            (fun acc j =>
              let xj := rsWireLoc m16 n prim j
              let αj := gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)
              poly8Add acc (rsSingleGeomPoly m16 r αj xj))
            [])
          gamma)
        (e + i) =
      (List.range m).foldl
        (fun acc j =>
          if decide (j ∈ erasures) then acc
          else
            acc ^^^ gf8Mul m16 (err.getD j 0#8)
              (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + e + i))
                          (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim j)))))
        0#8 := by
    intro m hm_le
    induction m with
    | zero => simp [poly8Mul, poly8Coeff_nil]
    | succ s ih =>
      simp only [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
      rw [poly8Mul_add_left_coeff, ih (by omega)]
      let xs := rsWireLoc m16 n prim s
      let αs := gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr)
      have hxs_nz : xs ≠ 0#8 := (rs_roots_distinct hv).1 s (by omega)
      have hgeom := poly8Mul_geom_coeff hm (rsSingleGeomPoly m16 r αs xs) gamma αs xs hxs_nz e i
        (by rw [hgamma_len]; exact Nat.le_refl _)
        (fun t ht_le => rsSingleGeomPoly_coeff m16 (by omega : t < r) αs xs)
      change _ ^^^ poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r αs xs) gamma) (e + i) = _
      rw [hgeom]
      by_cases hmem : s ∈ erasures
      · have hev0 : poly8Eval m16 gamma (gf8Inv m16 xs) = 0#8 :=
          rsLocatorPoly_eval_zero_of_mem hm n prim erasures hmem
        simp [hmem, hev0, gf8Mul_zero_right]
      · simp only [hmem, decide_false, Bool.false_eq_true, ↓reduceIte]
        congr 1
        dsimp only [αs]
        rw [gf8Mul_assoc, ← gf8Mul_assoc m16 (gf8Pow m16 xs fcr), ← gf8Pow_add]
        have hadd : fcr + (e + i) = fcr + e + i := by omega
        rw [hadd]
  exact hstep n (Nat.le_refl n)

/-! ### 5. Formal Derivative & Theorem 15 (`chien_simple_roots`) -/

private theorem poly8DerivAux_add_self (qs : Poly8) :
    ∀ idx : Nat, poly8Add qs (poly8DerivAux idx qs) = poly8DerivAux (idx + 1) qs := by
  induction qs with
  | nil => intro _; rfl
  | cons c rest ih =>
    intro idx
    simp only [poly8DerivAux, poly8Add, ih (idx + 1)]
    congr 1
    by_cases hodd : idx % 2 = 1
    · have h1 : (idx % 2 == 1) = true := beq_iff_eq.mpr hodd
      have h2 : ((idx + 1) % 2 == 1) = false := beq_false_of_ne (by omega)
      rw [h1, h2]
      simp
    · have h1 : (idx % 2 == 1) = false := beq_false_of_ne hodd
      have h2 : ((idx + 1) % 2 == 1) = true := beq_iff_eq.mpr (by omega)
      rw [h1, h2]
      simp

private theorem poly8Deriv_cons_eval (m16 : BitVec 16) (a : BitVec 8) (ps : Poly8) (z : BitVec 8) :
    poly8Eval m16 (poly8Deriv (a :: ps)) z =
      poly8Eval m16 ps z ^^^ gf8Mul m16 z (poly8Eval m16 (poly8Deriv ps) z) := by
  cases ps with
  | nil =>
    simp [poly8Deriv, poly8DerivAux, poly8Eval, gf8Mul_zero_right]
  | cons b qs =>
    change poly8Eval m16 (b :: poly8DerivAux 2 qs) z =
           poly8Eval m16 (b :: qs) z ^^^ gf8Mul m16 z (poly8Eval m16 (poly8DerivAux 1 qs) z)
    rw [← poly8DerivAux_add_self qs 1]
    simp only [poly8Eval, poly8Eval_add, gf8Mul_xor_right]
    rw [BitVec.xor_assoc]

private theorem poly8DerivAux_add (p q : Poly8) :
    ∀ idx : Nat, poly8DerivAux idx (poly8Add p q) = poly8Add (poly8DerivAux idx p) (poly8DerivAux idx q) := by
  induction p generalizing q with
  | nil => intro _; simp [poly8Add, poly8DerivAux]
  | cons a ps ih =>
    intro idx
    cases q with
    | nil => simp [poly8Add, poly8DerivAux]
    | cons b qs =>
      simp only [poly8Add, poly8DerivAux, ih qs (idx + 1)]
      congr 1
      cases idx % 2 == 1 <;> simp

private theorem poly8Deriv_add_eval (m16 : BitVec 16) (p q : Poly8) (z : BitVec 8) :
    poly8Eval m16 (poly8Deriv (poly8Add p q)) z =
      poly8Eval m16 (poly8Deriv p) z ^^^ poly8Eval m16 (poly8Deriv q) z := by
  cases p with
  | nil => simp [poly8Add, poly8Deriv, poly8Eval]
  | cons a ps =>
    cases q with
    | nil => simp [poly8Add, poly8Deriv, poly8Eval]
    | cons b qs =>
      simp only [poly8Add, poly8Deriv]
      rw [poly8DerivAux_add ps qs 1, poly8Eval_add]

private theorem poly8DerivAux_scale (m16 : BitVec 16) (c : BitVec 8) (p : Poly8) :
    ∀ idx : Nat, poly8DerivAux idx (poly8Scale m16 c p) = poly8Scale m16 c (poly8DerivAux idx p) := by
  induction p with
  | nil => intro _; rfl
  | cons a ps ih =>
    intro idx
    change (if idx % 2 == 1 then gf8Mul m16 c a else 0#8) :: poly8DerivAux (idx + 1) (poly8Scale m16 c ps) =
           gf8Mul m16 c (if idx % 2 == 1 then a else 0#8) :: poly8Scale m16 c (poly8DerivAux (idx + 1) ps)
    rw [ih (idx + 1)]
    congr 1
    cases idx % 2 == 1 <;> simp [gf8Mul_zero_right]

private theorem poly8Deriv_scale (m16 : BitVec 16) (c : BitVec 8) (p : Poly8) :
    poly8Deriv (poly8Scale m16 c p) = poly8Scale m16 c (poly8Deriv p) := by
  cases p with
  | nil => rfl
  | cons a ps => exact poly8DerivAux_scale m16 c ps 1

/-- Characteristic-2 Leibniz rule: `(p * q)'(z) = p(z) * q'(z) \oplus p'(z) * q(z)`. -/
private theorem poly8Deriv_mul_eval (m16 : BitVec 16) (p q : Poly8) (z : BitVec 8) :
    poly8Eval m16 (poly8Deriv (poly8Mul m16 p q)) z =
      gf8Mul m16 (poly8Eval m16 p z) (poly8Eval m16 (poly8Deriv q) z) ^^^
      gf8Mul m16 (poly8Eval m16 (poly8Deriv p) z) (poly8Eval m16 q z) := by
  induction p with
  | nil =>
    simp [poly8Mul, poly8Deriv, poly8Eval, gf8Mul_zero_left]
  | cons a ps ih =>
    simp only [poly8Mul]
    rw [poly8Deriv_add_eval, poly8Deriv_scale, poly8Eval_scale, poly8Deriv_cons_eval, ih,
        poly8Eval_mul]
    simp only [poly8Eval]
    rw [poly8Deriv_cons_eval, gf8Mul_xor_left, gf8Mul_xor_left, gf8Mul_xor_right]
    have h1 : gf8Mul m16 z (gf8Mul m16 (poly8Eval m16 ps z) (poly8Eval m16 (poly8Deriv q) z)) =
              gf8Mul m16 (gf8Mul m16 z (poly8Eval m16 ps z)) (poly8Eval m16 (poly8Deriv q) z) :=
      (gf8Mul_assoc m16 _ _ _).symm
    have h2 : gf8Mul m16 z (gf8Mul m16 (poly8Eval m16 (poly8Deriv ps) z) (poly8Eval m16 q z)) =
              gf8Mul m16 (gf8Mul m16 z (poly8Eval m16 (poly8Deriv ps) z)) (poly8Eval m16 q z) :=
      (gf8Mul_assoc m16 _ _ _).symm
    rw [h1, h2]
    ac_rfl

private theorem rsLocatorFactor_eq_zero_iff
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    {u j : Nat} (hu : u < n) (hj : j < n) :
    (1#8 ^^^ gf8Mul m16 (rsWireLoc m16 n prim u) (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8) ↔
      j = u := by
  have hm := hv.1
  have hroots := rs_roots_distinct hv
  have hxj_nz := hroots.1 j hj
  have hinv := gf8_inv_valid_of_mem (validRSModulus_mem hm) (rsWireLoc m16 n prim j) hxj_nz
  constructor
  · intro h0
    have hprod1 : gf8Mul m16 (rsWireLoc m16 n prim u) (gf8Inv m16 (rsWireLoc m16 n prim j)) = 1#8 := by
      calc
        gf8Mul m16 (rsWireLoc m16 n prim u) (gf8Inv m16 (rsWireLoc m16 n prim j))
            = 1#8 ^^^ (1#8 ^^^ gf8Mul m16 (rsWireLoc m16 n prim u) (gf8Inv m16 (rsWireLoc m16 n prim j))) := by
                rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor]
        _ = 1#8 ^^^ 0#8 := by rw [h0]
        _ = 1#8 := by simp
    have hx_eq : rsWireLoc m16 n prim u = rsWireLoc m16 n prim j := by
      calc
        rsWireLoc m16 n prim u
            = gf8Mul m16 (rsWireLoc m16 n prim u) 1#8 := (gf8Mul_one_right _ _).symm
        _ = gf8Mul m16 (rsWireLoc m16 n prim u)
              (gf8Mul m16 (gf8Inv m16 (rsWireLoc m16 n prim j)) (rsWireLoc m16 n prim j)) := by
                rw [gf8Mul_comm m16 (gf8Inv m16 _) _, hinv]
        _ = gf8Mul m16
              (gf8Mul m16 (rsWireLoc m16 n prim u) (gf8Inv m16 (rsWireLoc m16 n prim j)))
              (rsWireLoc m16 n prim j) := (gf8Mul_assoc _ _ _ _).symm
        _ = rsWireLoc m16 n prim j := by rw [hprod1, gf8Mul_one_left]
    by_cases hju : j = u
    · exact hju
    · exact False.elim (hroots.2.1 j hj u hu hju hx_eq.symm)
  · rintro rfl
    rw [hinv, BitVec.xor_self]

private theorem rsLocatorPoly_eval_eq_zero_iff
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (L : List Nat) (hL_bounds : ∀ u ∈ L, u < n)
    {j : Nat} (hj : j < n) :
    poly8Eval m16 (rsLocatorPoly m16 n prim L) (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8 ↔
      j ∈ L := by
  have hmem_mod := validRSModulus_mem hv.1
  induction L with
  | nil =>
    simp [rsLocatorPoly, poly8Eval, gf8Mul_zero_right]
  | cons u us ih =>
    simp only [rsLocatorPoly, poly8Eval_mul, gf8Mul_eq_zero_iff hmem_mod, List.mem_cons]
    have hu_lt : u < n := hL_bounds u List.mem_cons_self
    have hfac : poly8Eval m16 [1#8, rsWireLoc m16 n prim u] (gf8Inv m16 (rsWireLoc m16 n prim j)) =
        (1#8 ^^^ gf8Mul m16 (rsWireLoc m16 n prim u) (gf8Inv m16 (rsWireLoc m16 n prim j))) := by
      simp [poly8Eval, gf8Mul_zero_right, gf8Mul_comm]
    have hih := ih (fun v hv_mem => hL_bounds v (List.mem_cons_of_mem u hv_mem))
    rw [hfac, rsLocatorFactor_eq_zero_iff hv hu_lt hj]
    exact or_congr_right hih

/-- Closed-form derivative of `rsLocatorPoly` at `X_j^{-1}` (`j \in L`, `L.Nodup`):
    `(\prod_{u \in L} (1 + X_u z))'(X_j^{-1}) = X_j * \prod_{u \in L.erase j} (1 + X_u X_j^{-1})`. -/
private theorem rsLocatorPoly_deriv_at_inv
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (L : List Nat) (hnodup : L.Nodup) (hbounds : ∀ u ∈ L, u < n)
    {j : Nat} (hmem : j ∈ L) :
    let xj := rsWireLoc m16 n prim j
    poly8Eval m16 (poly8Deriv (rsLocatorPoly m16 n prim L)) (gf8Inv m16 xj) =
      gf8Mul m16 xj (poly8Eval m16 (rsLocatorPoly m16 n prim (L.erase j)) (gf8Inv m16 xj)) := by
  dsimp only
  induction L with
  | nil => cases hmem
  | cons u us ih =>
    rw [List.nodup_cons] at hnodup
    rcases hnodup with ⟨_hu_not_mem, hus_nodup⟩
    have hus_bounds : ∀ v ∈ us, v < n := fun v hv_in => hbounds v (List.mem_cons_of_mem u hv_in)
    have hj_lt : j < n := hbounds j hmem
    let xj := rsWireLoc m16 n prim j
    let xu := rsWireLoc m16 n prim u
    simp only [rsLocatorPoly]
    rw [poly8Deriv_mul_eval]
    have hlin_ev : poly8Eval m16 [1#8, xu] (gf8Inv m16 xj) = 1#8 ^^^ gf8Mul m16 xu (gf8Inv m16 xj) := by
      simp [poly8Eval, gf8Mul_zero_right, gf8Mul_comm]
    have hlin_der : poly8Eval m16 (poly8Deriv [1#8, xu]) (gf8Inv m16 xj) = xu := by
      simp [poly8Deriv, poly8DerivAux, poly8Eval, gf8Mul_zero_right]
    rw [hlin_ev, hlin_der]
    by_cases hju : j = u
    · subst hju
      have herase : (j :: us).erase j = us := by simp
      rw [herase]
      have hfac0 : (1#8 ^^^ gf8Mul m16 xj (gf8Inv m16 xj)) = 0#8 :=
        (rsLocatorFactor_eq_zero_iff hv hj_lt hj_lt).mpr rfl
      rw [hfac0, gf8Mul_zero_left, BitVec.zero_xor]
    · have hj_in_us : j ∈ us := by
        rcases List.mem_cons.mp hmem with rfl | hin
        · exact False.elim (hju rfl)
        · exact hin
      have hneq_beq : (u == j) = false := beq_false_of_ne (Ne.symm hju)
      have herase : (u :: us).erase j = u :: (us.erase j) := by
        simp [hneq_beq]
      rw [herase]
      simp only [rsLocatorPoly, poly8Eval_mul]
      change _ = gf8Mul m16 xj (gf8Mul m16 (poly8Eval m16 [1#8, xu] (gf8Inv m16 xj))
                  (poly8Eval m16 (rsLocatorPoly m16 n prim (us.erase j)) (gf8Inv m16 xj)))
      rw [hlin_ev]
      have hQ0 : poly8Eval m16 (rsLocatorPoly m16 n prim us) (gf8Inv m16 xj) = 0#8 :=
        rsLocatorPoly_eval_zero_of_mem hv.1 n prim us hj_in_us
      rw [hQ0, gf8Mul_zero_right, BitVec.xor_zero, ih hus_nodup hus_bounds hj_in_us]
      change gf8Mul m16 (1#8 ^^^ gf8Mul m16 xu (gf8Inv m16 xj))
               (gf8Mul m16 xj (poly8Eval m16 (rsLocatorPoly m16 n prim (us.erase j)) (gf8Inv m16 xj))) = _
      rw [← gf8Mul_assoc, gf8Mul_comm m16 _ xj, gf8Mul_assoc]

/-- Theorem 15 (`chien_simple_roots`):
    For valid RS parameters, duplicate-free active locator set `activeLocs` (`erasures \cup errors`)
    with `u < n`, and any nonzero common BM/RIBM scale `scale`, the scaled locator polynomial
    `\Lambda(z) = scale * \prod_{u \in activeLocs} (1 + X_u z)` vanishes on transmitted reciprocal
    positions `X_j^{-1}` (`0 <= j < n`) if and only if `j \in activeLocs`, and every located root
    is simple (`\Lambda'(X_j^{-1}) \ne 0`). -/
theorem chien_simple_roots
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (activeLocs : List Nat)
    (hnodup : activeLocs.Nodup)
    (hbounds : ∀ u ∈ activeLocs, u < n)
    (scale : BitVec 8) (hscale : scale ≠ 0#8) :
    let lambda := poly8Scale m16 scale (rsLocatorPoly m16 n prim activeLocs)
    (∀ j, j < n →
      (poly8Eval m16 lambda (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8 ↔ j ∈ activeLocs)) ∧
    (∀ j, j ∈ activeLocs →
      poly8Eval m16 (poly8Deriv lambda) (gf8Inv m16 (rsWireLoc m16 n prim j)) ≠ 0#8) := by
  dsimp only
  have hmem_mod := validRSModulus_mem hv.1
  refine ⟨?_, ?_⟩
  · intro j hj
    rw [poly8Eval_scale, gf8Mul_eq_zero_iff hmem_mod]
    constructor
    · rintro (rfl | h0)
      · exact False.elim (hscale rfl)
      · exact (rsLocatorPoly_eval_eq_zero_iff hv activeLocs hbounds hj).mp h0
    · intro hmem
      exact Or.inr ((rsLocatorPoly_eval_eq_zero_iff hv activeLocs hbounds hj).mpr hmem)
  · intro j hmem
    have hj_lt : j < n := hbounds j hmem
    rw [poly8Deriv_scale, poly8Eval_scale, rsLocatorPoly_deriv_at_inv hv activeLocs hnodup hbounds hmem]
    have hxj_nz : rsWireLoc m16 n prim j ≠ 0#8 := (rs_roots_distinct hv).1 j hj_lt
    have hj_not_in_erase : j ∉ activeLocs.erase j :=
      List.Nodup.not_mem_erase hnodup
    have herase_bounds : ∀ u ∈ activeLocs.erase j, u < n :=
      fun u hu => hbounds u (List.mem_of_mem_erase hu)
    have hdel_nz :
        poly8Eval m16 (rsLocatorPoly m16 n prim (activeLocs.erase j))
          (gf8Inv m16 (rsWireLoc m16 n prim j)) ≠ 0#8 := by
      intro h0
      exact hj_not_in_erase ((rsLocatorPoly_eval_eq_zero_iff hv (activeLocs.erase j) herase_bounds hj_lt).mp h0)
    intro h0
    rcases (gf8Mul_eq_zero_iff hmem_mod _ _).mp h0 with rfl | h1
    · exact hscale rfl
    · rcases (gf8Mul_eq_zero_iff hmem_mod _ _).mp h1 with hxj0 | hdel0
      · exact hxj_nz hxj0
      · exact hdel_nz hdel0

/-! ### 6. Theorem 16: `forney_magnitude_exact` -/

private theorem poly8Eval_congr (m16 : BitVec 16) :
    ∀ (p q : Poly8) (z : BitVec 8),
      (∀ d, poly8Coeff p d = poly8Coeff q d) →
      poly8Eval m16 p z = poly8Eval m16 q z
  | [], [], _, _ => rfl
  | a :: ps, [], z, h => by
      have ha : a = 0#8 := h 0
      subst ha
      have hps := poly8Eval_congr m16 ps [] z (fun d => h (d + 1))
      simp [poly8Eval, hps, gf8Mul_zero_right]
  | [], b :: qs, z, h => by
      have hb : 0#8 = b := h 0
      subst hb
      have hqs := poly8Eval_congr m16 [] qs z (fun d => h (d + 1))
      simp [poly8Eval, ← hqs, gf8Mul_zero_right]
  | a :: ps, b :: qs, z, h => by
      have hab : a = b := h 0
      subst hab
      simp only [poly8Eval]
      rw [poly8Eval_congr m16 ps qs z (fun d => h (d + 1))]

private theorem poly8Coeff_high_zero :
    ∀ (p : Poly8) (d : Nat), p.length ≤ d → poly8Coeff p d = 0#8
  | [], _, _ => poly8Coeff_nil _
  | _ :: _, 0, h => by simp at h
  | _ :: ps, d + 1, h => poly8Coeff_high_zero ps d (by simp at h; omega)

private theorem poly8ModZr_eval_of_length_le (m16 : BitVec 16) {r : Nat} (p : Poly8)
    (hlen : p.length ≤ r) (z : BitVec 8) :
    poly8Eval m16 (poly8ModZr r p) z = poly8Eval m16 p z := by
  apply poly8Eval_congr m16
  intro d
  unfold poly8ModZr
  by_cases hd : d < r
  · have hmap_lt : d < ((List.range r).map (poly8Coeff p)).length := by simp [hd]
    change ((List.range r).map (poly8Coeff p)).getD d 0#8 = poly8Coeff p d
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hmap_lt]
    simp
  · rw [poly8Coeff_high_zero _ d (by simp; omega), poly8Coeff_high_zero p d (by omega)]

private theorem poly8ModZr_congr {r : Nat} {p q : Poly8}
    (h : ∀ d, d < r → poly8Coeff p d = poly8Coeff q d) :
    poly8ModZr r p = poly8ModZr r q := by
  unfold poly8ModZr
  apply List.map_congr_left
  intro d hd
  exact h d (List.mem_range.mp hd)

private theorem poly8Coeff_mul_scale_right (m16 : BitVec 16) (p q : Poly8) (c : BitVec 8) (d : Nat) :
    poly8Coeff (poly8Mul m16 p (poly8Scale m16 c q)) d =
      poly8Coeff (poly8Scale m16 c (poly8Mul m16 p q)) d := by
  induction q generalizing d with
  | nil =>
    rw [poly8Coeff_scale]
    simp [poly8Scale, poly8Coeff_mul_nil_right, gf8Mul_zero_right]
  | cons b qs ih =>
    rw [poly8Coeff_scale]
    cases d with
    | zero =>
      simp only [poly8Scale, List.map_cons]
      rw [(poly8Coeff_mul_cons_right m16 p (gf8Mul m16 c b) _).1,
          (poly8Coeff_mul_cons_right m16 p b qs).1, gf8Mul_assoc]
    | succ m =>
      simp only [poly8Scale, List.map_cons]
      rw [(poly8Coeff_mul_cons_right m16 p (gf8Mul m16 c b) _).2 m,
          (poly8Coeff_mul_cons_right m16 p b qs).2 m,
          gf8Mul_xor_right, gf8Mul_assoc]
      congr 1
      have hi := ih m
      rw [poly8Coeff_scale] at hi
      exact hi

private theorem poly8Coeff_shift_mul_left (m16 : BitVec 16) (A B : Poly8) (t : Nat) :
    poly8Coeff (poly8Mul m16 A B) t = poly8Coeff (poly8Mul m16 (0#8 :: A) B) (t + 1) := by
  simp only [poly8Mul, poly8Scale]
  have hzero_map : ∀ xs : Poly8, poly8Coeff (xs.map (fun b => gf8Mul m16 0#8 b)) (t + 1) = 0#8 := by
    intro xs
    change poly8Coeff (poly8Scale m16 0#8 xs) (t + 1) = 0#8
    rw [poly8Coeff_scale, gf8Mul_zero_left]
  rw [poly8Coeff_add, hzero_map, BitVec.zero_xor, poly8Coeff_cons_succ]

private theorem poly8Coeff_mul_assoc (m16 : BitVec 16) (p u v : Poly8) (d : Nat) :
    poly8Coeff (poly8Mul m16 p (poly8Mul m16 u v)) d =
      poly8Coeff (poly8Mul m16 (poly8Mul m16 p u) v) d := by
  induction u generalizing d with
  | nil =>
    have hpu_zero : ∀ t, poly8Coeff (poly8Mul m16 p []) t = 0#8 := poly8Coeff_mul_nil_right m16 p
    rw [show poly8Mul m16 [] v = [] from rfl, poly8Coeff_mul_nil_right]
    rw [poly8Mul_coeff_congr_left m16 (poly8Mul m16 p []) [] v d
          (fun t _ => by rw [hpu_zero, poly8Coeff_nil]) d (Nat.le_refl d)]
    simp [poly8Mul, poly8Coeff_nil]
  | cons a us ih =>
    have hadd_r : ∀ (A B1 B2 : Poly8) (t : Nat),
        poly8Coeff (poly8Mul m16 A (poly8Add B1 B2)) t =
          poly8Coeff (poly8Mul m16 A B1) t ^^^ poly8Coeff (poly8Mul m16 A B2) t := by
      intro A B1 B2 t
      rw [poly8Coeff_mul_comm m16 A (poly8Add B1 B2) t,
          poly8Mul_add_left_coeff,
          poly8Coeff_mul_comm m16 B1 A t,
          poly8Coeff_mul_comm m16 B2 A t]
    simp only [poly8Mul]
    rw [hadd_r, poly8Coeff_mul_scale_right]
    cases d with
    | zero =>
      rw [(poly8Coeff_mul_cons_right m16 p 0#8 _).1, gf8Mul_zero_left, BitVec.xor_zero,
          poly8Coeff_scale]
      cases v with
      | nil => simp [poly8Coeff_mul_nil_right, gf8Mul_zero_right]
      | cons v0 vs =>
        rw [(poly8Coeff_mul_cons_right m16 p v0 vs).1,
            (poly8Coeff_mul_cons_right m16 _ v0 vs).1,
            (poly8Coeff_mul_cons_right m16 p a us).1]
        rw [← gf8Mul_assoc, gf8Mul_comm m16 a v0, gf8Mul_assoc]
    | succ m =>
      rw [(poly8Coeff_mul_cons_right m16 p 0#8 _).2 m, gf8Mul_zero_left, BitVec.zero_xor,
          ih m, poly8Coeff_scale]
      have hscale_l : ∀ (A B : Poly8) (c : BitVec 8) (t : Nat),
          gf8Mul m16 c (poly8Coeff (poly8Mul m16 A B) t) =
            poly8Coeff (poly8Mul m16 (poly8Scale m16 c A) B) t := by
        intro A B c t
        rw [poly8Coeff_mul_comm m16 A B t, ← poly8Coeff_scale,
            ← poly8Coeff_mul_scale_right, poly8Coeff_mul_comm]
      rw [hscale_l p v a (m + 1), poly8Coeff_shift_mul_left m16 (poly8Mul m16 p us) v m,
          ← poly8Mul_add_left_coeff]
      apply poly8Mul_coeff_congr_left m16 _ _ v (m + 1) _ (m + 1) (Nat.le_refl _)
      intro t _
      rw [poly8Coeff_add, poly8Coeff_scale]
      cases t with
      | zero =>
        simp [poly8Coeff_cons_zero, (poly8Coeff_mul_cons_right m16 p a us).1]
      | succ s =>
        simp [poly8Coeff_cons_succ, (poly8Coeff_mul_cons_right m16 p a us).2 s]

private theorem rsLocatorPoly_erase_factor (m16 : BitVec 16) (n prim : Nat)
    (L : List Nat) {u : Nat} (hmem : u ∈ L) (d : Nat) :
    poly8Coeff (rsLocatorPoly m16 n prim L) d =
      poly8Coeff (poly8Mul m16 [1#8, rsWireLoc m16 n prim u] (rsLocatorPoly m16 n prim (L.erase u))) d := by
  induction L generalizing d with
  | nil => cases hmem
  | cons v vs ih =>
    by_cases hvu : v == u
    · have heq : v = u := beq_iff_eq.mp hvu
      subst heq
      simp [rsLocatorPoly]
    · have hvu_false : (v == u) = false := Bool.eq_false_iff.mpr hvu
      have hvu_ne : v ≠ u := fun h => hvu (beq_iff_eq.mpr h)
      have hu_in_vs : u ∈ vs := by
        rcases List.mem_cons.mp hmem with rfl | hin
        · exact False.elim (hvu_ne rfl)
        · exact hin
      have herase : (v :: vs).erase u = v :: (vs.erase u) := by
        simp [hvu_false]
      rw [herase]
      simp only [rsLocatorPoly]
      let fv : Poly8 := [1#8, rsWireLoc m16 n prim v]
      let fu : Poly8 := [1#8, rsWireLoc m16 n prim u]
      let Q  : Poly8 := rsLocatorPoly m16 n prim (vs.erase u)
      calc
        poly8Coeff (poly8Mul m16 fv (rsLocatorPoly m16 n prim vs)) d
            = poly8Coeff (poly8Mul m16 fv (poly8Mul m16 fu Q)) d :=
                poly8Mul_coeff_congr_right m16 fv _ _ d (fun t _ => ih hu_in_vs t) d (Nat.le_refl d)
        _ = poly8Coeff (poly8Mul m16 (poly8Mul m16 fv fu) Q) d :=
              poly8Coeff_mul_assoc m16 fv fu Q d
        _ = poly8Coeff (poly8Mul m16 (poly8Mul m16 fu fv) Q) d :=
              poly8Mul_coeff_congr_left m16 _ _ Q d (fun t _ => poly8Coeff_mul_comm m16 fv fu t) d (Nat.le_refl d)
        _ = poly8Coeff (poly8Mul m16 fu (poly8Mul m16 fv Q)) d :=
              (poly8Coeff_mul_assoc m16 fu fv Q d).symm

/-- Cancellation `( \sum_{t=0}^{r-1} \alpha X^t z^t ) * (1 + X z) \equiv \alpha (mod z^r)`. -/
private theorem rsSingleGeomPoly_cancel_linear (m16 : BitVec 16) {r d : Nat} (hd : d < r)
    (α X : BitVec 8) :
    poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r α X) [1#8, X]) d =
      poly8Coeff [α] d := by
  let G := rsSingleGeomPoly m16 r α X
  cases d with
  | zero =>
    rw [(poly8Coeff_mul_cons_right m16 G 1#8 [X]).1, gf8Mul_one_left]
    dsimp only [G]
    rw [rsSingleGeomPoly_coeff m16 hd α X, gf8Pow_zero, gf8Mul_one_right, poly8Coeff_cons_zero]
  | succ m =>
    rw [(poly8Coeff_mul_cons_right m16 G 1#8 [X]).2 m, gf8Mul_one_left]
    have h1 : poly8Coeff G (m + 1) = gf8Mul m16 α (gf8Pow m16 X (m + 1)) :=
      rsSingleGeomPoly_coeff m16 hd α X
    have h2 : poly8Coeff (poly8Mul m16 G [X]) m = gf8Mul m16 α (gf8Pow m16 X (m + 1)) := by
      cases m with
      | zero =>
        rw [(poly8Coeff_mul_cons_right m16 G X []).1,
            rsSingleGeomPoly_coeff m16 (by omega : 0 < r) α X,
            gf8Pow_zero, gf8Mul_one_right, gf8Pow_one, gf8Mul_comm]
      | succ s =>
        rw [(poly8Coeff_mul_cons_right m16 G X []).2 s, poly8Coeff_mul_nil_right, BitVec.xor_zero,
            rsSingleGeomPoly_coeff m16 (by omega : s + 1 < r) α X,
            gf8Mul_comm m16 X, gf8Mul_assoc, ← gf8Pow_succ_right]
    rw [h1, h2, BitVec.xor_self, poly8Coeff_cons_succ, poly8Coeff_nil]

private theorem poly8Mul_singleton_left_coeff (m16 : BitVec 16) (α : BitVec 8) (q : Poly8) (d : Nat) :
    poly8Coeff (poly8Mul m16 [α] q) d = poly8Coeff (poly8Scale m16 α q) d := by
  simp only [poly8Mul]
  cases q with
  | nil =>
    cases d <;> simp [poly8Scale, poly8Add, poly8Coeff_cons_zero, poly8Coeff_cons_succ, poly8Coeff_nil]
  | cons b qs =>
    simp only [poly8Scale, List.map_cons, poly8Add, BitVec.xor_zero]
    cases d with
    | zero => rfl
    | succ m =>
      change poly8Coeff (poly8Add (poly8Scale m16 α qs) []) m = _
      cases qs <;> rfl

/-- Theorem 16 (`forney_magnitude_exact`):
    Under valid RS parameters (`r = n - k`), for any codeword `cw` of length `n` with zero
    syndromes, any additive error vector `err` of length `n` whose nonzero entries lie inside a
    duplicate-free located set `activeLocs` (`|activeLocs| <= r`, `u < n`), any nonzero common
    BM/RIBM scale `scale`, scaled locator `\Lambda(z) = scale * \prod_{u \in activeLocs} (1 + X_u z)`,
    and evaluator `\Omega(z) = (S(z) * \Lambda(z)) mod z^r`, the Section 3.2 Forney formula
    `rsForneyMagnitude` returns the exact additive error `err[j]` at every `j \in activeLocs`
    (including `0x00` on clean declared erasures). -/
theorem forney_magnitude_exact
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (cw err : List (BitVec 8))
    (hcw_len : cw.length = n)
    (herr_len : err.length = n)
    (hcw_syn : ∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8)
    (activeLocs : List Nat)
    (hnodup : activeLocs.Nodup)
    (hbounds : ∀ u ∈ activeLocs, u < n)
    (hlen_le : activeLocs.length ≤ n - k)
    (herr_supp : ∀ idx, idx < n → idx ∉ activeLocs → err.getD idx 0#8 = 0#8)
    (scale : BitVec 8) (hscale : scale ≠ 0#8) :
    let r := n - k
    let y := List.zipWith (· ^^^ ·) cw err
    let lambda := poly8Scale m16 scale (rsLocatorPoly m16 n prim activeLocs)
    let omega := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) lambda)
    ∀ j, j ∈ activeLocs →
      rsForneyMagnitude m16 n fcr prim omega lambda j = err.getD j 0#8 := by
  dsimp only
  let r := n - k
  let y := List.zipWith (· ^^^ ·) cw err
  let loc := rsLocatorPoly m16 n prim activeLocs
  let lambda := poly8Scale m16 scale loc
  let omega := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) lambda)
  have hm : ValidRSModulus m16 := hv.1
  have hmem_mod := validRSModulus_mem hm
  have hsyn_eq : rsSyndromePoly m16 fcr prim r y = rsSyndromePoly m16 fcr prim r err := by
    unfold rsSyndromePoly
    apply List.map_congr_left
    intro t ht
    rw [rsSyndrome_zipWith_xor m16 fcr prim cw err (by rw [hcw_len, herr_len]) t,
        hcw_syn t (List.mem_range.mp ht), BitVec.zero_xor]
  -- Partial-fraction numerator polynomial of degree `< r` (`length <= r`):
  let pfrac :=
    (List.range n).foldl
      (fun acc s =>
        if decide (s ∈ activeLocs) then
          let xs := rsWireLoc m16 n prim s
          let αs := gf8Mul m16 scale (gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr))
          poly8Add acc (poly8Scale m16 αs (rsLocatorPoly m16 n prim (activeLocs.erase s)))
        else acc)
      []
  have homega_eq_pfrac : omega = poly8ModZr r pfrac := by
    dsimp only [omega, lambda]
    rw [hsyn_eq]
    apply poly8ModZr_congr
    intro d hd
    rw [poly8Coeff_mul_scale_right, poly8Coeff_scale]
    let sumPoly :=
      (List.range n).foldl
        (fun acc s =>
          let xs := rsWireLoc m16 n prim s
          let αs := gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr)
          poly8Add acc (rsSingleGeomPoly m16 r αs xs))
        []
    have hcongr := poly8Mul_coeff_congr_left m16 (rsSyndromePoly m16 fcr prim r err) sumPoly loc d
      (fun m hm_le => by
        have h := rsSyndromePoly_decomp_coeff m16 fcr prim r err (by omega : m < r)
        dsimp only at h
        rw [herr_len] at h
        exact h)
      d (Nat.le_refl d)
    rw [hcongr]
    have hfold_coeff : ∀ m, m ≤ n →
        gf8Mul m16 scale
          (poly8Coeff
            (poly8Mul m16
              ((List.range m).foldl
                (fun acc s =>
                  let xs := rsWireLoc m16 n prim s
                  let αs := gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr)
                  poly8Add acc (rsSingleGeomPoly m16 r αs xs))
                [])
              loc)
            d) =
        poly8Coeff
          ((List.range m).foldl
            (fun acc s =>
              if decide (s ∈ activeLocs) then
                let xs := rsWireLoc m16 n prim s
                let αs := gf8Mul m16 scale (gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr))
                poly8Add acc (poly8Scale m16 αs (rsLocatorPoly m16 n prim (activeLocs.erase s)))
              else acc)
            [])
          d := by
      intro m hm_le
      induction m with
      | zero => simp [poly8Mul, poly8Coeff_nil, gf8Mul_zero_right]
      | succ s ih =>
        simp only [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
        rw [poly8Mul_add_left_coeff, gf8Mul_xor_right, ih (by omega)]
        let xs := rsWireLoc m16 n prim s
        let βs := gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr)
        by_cases hs_in : s ∈ activeLocs
        · simp only [hs_in, decide_true, ↓reduceIte, poly8Coeff_add]
          congr 1
          let Qs := rsLocatorPoly m16 n prim (activeLocs.erase s)
          have hfac_loc :
              poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r βs xs) loc) d =
                poly8Coeff (poly8Scale m16 βs Qs) d := by
            calc
              poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r βs xs) loc) d
                  = poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r βs xs)
                      (poly8Mul m16 [1#8, xs] Qs)) d :=
                      poly8Mul_coeff_congr_right m16 _ loc _ d
                        (fun t _ => rsLocatorPoly_erase_factor m16 n prim activeLocs hs_in t) d (Nat.le_refl d)
              _ = poly8Coeff (poly8Mul m16 (poly8Mul m16 (rsSingleGeomPoly m16 r βs xs) [1#8, xs]) Qs) d :=
                    poly8Coeff_mul_assoc m16 _ _ _ d
              _ = poly8Coeff (poly8Mul m16 [βs] Qs) d :=
                    poly8Mul_coeff_congr_left m16 _ [βs] Qs d
                      (fun t ht => rsSingleGeomPoly_cancel_linear m16 (by omega : t < r) βs xs) d (Nat.le_refl d)
              _ = poly8Coeff (poly8Scale m16 βs Qs) d :=
                    poly8Mul_singleton_left_coeff m16 βs Qs d
          change gf8Mul m16 scale (poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r βs xs) loc) d) = _
          rw [hfac_loc, poly8Coeff_scale, poly8Coeff_scale]
          exact (gf8Mul_assoc m16 scale βs (poly8Coeff Qs d)).symm
        · simp only [hs_in, decide_false, Bool.false_eq_true, ↓reduceIte]
          have herr0 : err.getD s 0#8 = 0#8 := herr_supp s (by omega) hs_in
          have hβ0 : βs = 0#8 := by dsimp only [βs]; rw [herr0, gf8Mul_zero_left]
          have hG0 : ∀ t, t ≤ d → poly8Coeff (rsSingleGeomPoly m16 r βs xs) t = poly8Coeff [] t := by
            intro t ht
            rw [rsSingleGeomPoly_coeff m16 (by omega : t < r) βs xs, hβ0, gf8Mul_zero_left, poly8Coeff_nil]
          have hmul0 := poly8Mul_coeff_congr_left m16 (rsSingleGeomPoly m16 r βs xs) [] loc d hG0 d (Nat.le_refl d)
          change _ ^^^ gf8Mul m16 scale (poly8Coeff (poly8Mul m16 (rsSingleGeomPoly m16 r βs xs) loc) d) = _
          rw [hmul0]
          simp [poly8Mul, poly8Coeff_nil, gf8Mul_zero_right]
    exact hfold_coeff n (Nat.le_refl n)
  have hpfrac_len : pfrac.length ≤ r := by
    have hlen_step : ∀ m,
        ((List.range m).foldl
          (fun acc s =>
            if decide (s ∈ activeLocs) then
              let xs := rsWireLoc m16 n prim s
              let αs := gf8Mul m16 scale (gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr))
              poly8Add acc (poly8Scale m16 αs (rsLocatorPoly m16 n prim (activeLocs.erase s)))
            else acc)
          []).length ≤ r := by
      intro m
      induction m with
      | zero => simp
      | succ s ih =>
        rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
        by_cases hs_in : s ∈ activeLocs
        · simp only [hs_in, decide_true, ↓reduceIte]
          apply poly8Add_length_le _ _ ih
          simp only [poly8Scale, List.length_map, rsLocatorPoly_length]
          have herase_len : (activeLocs.erase s).length + 1 = activeLocs.length := by
            have h := List.length_erase_of_mem hs_in
            have hpos : 1 ≤ activeLocs.length := List.length_pos_of_mem hs_in
            omega
          omega
        · simp only [hs_in, decide_false, Bool.false_eq_true, ↓reduceIte]
          exact ih
    exact hlen_step n
  intro j hj_in
  have hj_lt : j < n := hbounds j hj_in
  let xj := rsWireLoc m16 n prim j
  let xjInv := gf8Inv m16 xj
  -- Evaluate `omega` at `xjInv`: every `s != j` in `pfrac` vanishes because `j \in activeLocs.erase s`!
  have homega_eval :
      poly8Eval m16 omega xjInv =
        gf8Mul m16 (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)))
          (poly8Eval m16 (rsLocatorPoly m16 n prim (activeLocs.erase j)) xjInv) := by
    rw [homega_eq_pfrac, poly8ModZr_eval_of_length_le m16 pfrac hpfrac_len xjInv]
    let targetVal :=
      gf8Mul m16 (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)))
        (poly8Eval m16 (rsLocatorPoly m16 n prim (activeLocs.erase j)) xjInv)
    have heval_step : ∀ m, m ≤ n →
        poly8Eval m16
          ((List.range m).foldl
            (fun acc s =>
              if decide (s ∈ activeLocs) then
                let xs := rsWireLoc m16 n prim s
                let αs := gf8Mul m16 scale (gf8Mul m16 (err.getD s 0#8) (gf8Pow m16 xs fcr))
                poly8Add acc (poly8Scale m16 αs (rsLocatorPoly m16 n prim (activeLocs.erase s)))
              else acc)
            [])
          xjInv =
        (if j < m then targetVal else 0#8) := by
      intro m hm_le
      induction m with
      | zero => simp [poly8Eval]
      | succ s ih =>
        rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
        by_cases hs_in : s ∈ activeLocs
        · simp only [hs_in, decide_true, ↓reduceIte, poly8Eval_add, ih (by omega), poly8Eval_scale]
          by_cases hsj : s = j
          · subst hsj
            have hlt1 : ¬(s < s) := Nat.lt_irrefl s
            have hlt2 : s < s + 1 := Nat.lt_succ_self s
            simp [hlt1, hlt2, targetVal, xj]
          · have hj_in_er : j ∈ activeLocs.erase s :=
              (List.mem_erase_of_ne (Ne.symm hsj)).mpr hj_in
            have hQ0 : poly8Eval m16 (rsLocatorPoly m16 n prim (activeLocs.erase s)) xjInv = 0#8 :=
              rsLocatorPoly_eval_zero_of_mem hm n prim (activeLocs.erase s) hj_in_er
            rw [hQ0, gf8Mul_zero_right, BitVec.xor_zero]
            by_cases hjm : j < s
            · have hjm1 : j < s + 1 := by omega
              simp [hjm, hjm1]
            · have hjm1 : ¬(j < s + 1) := by omega
              simp [hjm, hjm1]
        · simp only [hs_in, decide_false, Bool.false_eq_true, ↓reduceIte, ih (by omega)]
          have hsj : s ≠ j := fun h => hs_in (h ▸ hj_in)
          by_cases hjm : j < s
          · have hjm1 : j < s + 1 := by omega
            simp [hjm, hjm1]
          · have hjm1 : ¬(j < s + 1) := by omega
            simp [hjm, hjm1]
    rw [heval_step n (Nat.le_refl n)]
    simp [hj_lt, targetVal]
  -- Evaluate `den = \Lambda'(X_j^{-1})` and confirm `den \ne 0`
  have hden_nz : poly8Eval m16 (poly8Deriv lambda) xjInv ≠ 0#8 :=
    (chien_simple_roots hv activeLocs hnodup hbounds scale hscale).2 j hj_in
  have hden_eval :
      poly8Eval m16 (poly8Deriv lambda) xjInv =
        gf8Mul m16 scale (gf8Mul m16 xj (poly8Eval m16 (rsLocatorPoly m16 n prim (activeLocs.erase j)) xjInv)) := by
    dsimp only [lambda, loc]
    rw [poly8Deriv_scale, poly8Eval_scale, rsLocatorPoly_deriv_at_inv hv activeLocs hnodup hbounds hj_in]
  unfold rsForneyMagnitude
  change gf8Mul m16 (gf8Mul m16 xj (gf8Inv m16 (gf8Pow m16 xj fcr)))
           (gf8Mul m16 (poly8Eval m16 omega xjInv) (gf8Inv m16 (poly8Eval m16 (poly8Deriv lambda) xjInv))) =
         err.getD j 0#8
  rw [← gf8Mul_assoc m16 (gf8Mul m16 xj (gf8Inv m16 (gf8Pow m16 xj fcr)))]
  have hxj_nz : xj ≠ 0#8 := (rs_roots_distinct hv).1 j hj_lt
  have hxfcr_nz : gf8Pow m16 xj fcr ≠ 0#8 := gf8Pow_nonzero hm xj hxj_nz fcr
  have hxfcr_inv : gf8Mul m16 (gf8Inv m16 (gf8Pow m16 xj fcr)) (gf8Pow m16 xj fcr) = 1#8 := by
    rw [gf8Mul_comm, gf8_inv_valid_of_mem hmem_mod _ hxfcr_nz]
  let Pj := poly8Eval m16 (rsLocatorPoly m16 n prim (activeLocs.erase j)) xjInv
  have hnum_eq_err_mul_den :
      gf8Mul m16 (gf8Mul m16 xj (gf8Inv m16 (gf8Pow m16 xj fcr))) (poly8Eval m16 omega xjInv) =
        gf8Mul m16 (err.getD j 0#8) (poly8Eval m16 (poly8Deriv lambda) xjInv) := by
    rw [homega_eval, hden_eval]
    change gf8Mul m16 (gf8Mul m16 xj (gf8Inv m16 (gf8Pow m16 xj fcr)))
             (gf8Mul m16 (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr))) Pj) =
           gf8Mul m16 (err.getD j 0#8) (gf8Mul m16 scale (gf8Mul m16 xj Pj))
    -- Rearrange `(xj * xjFcrInv) * ((scale * (dj * xjFcr)) * Pj)` using `(xjFcrInv * xjFcr) = 1`
    have hmid :
        gf8Mul m16 (gf8Inv m16 (gf8Pow m16 xj fcr))
          (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr))) =
        gf8Mul m16 (err.getD j 0#8) scale := by
      calc
        gf8Mul m16 (gf8Inv m16 (gf8Pow m16 xj fcr))
            (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr)))
            = gf8Mul m16 (gf8Inv m16 (gf8Pow m16 xj fcr))
                (gf8Mul m16 (gf8Pow m16 xj fcr) (gf8Mul m16 (err.getD j 0#8) scale)) := by
                  congr 1
                  rw [← gf8Mul_assoc, gf8Mul_comm m16 scale (err.getD j 0#8),
                      gf8Mul_comm m16 _ (gf8Pow m16 xj fcr), ← gf8Mul_assoc]
        _ = gf8Mul m16 (gf8Mul m16 (gf8Inv m16 (gf8Pow m16 xj fcr)) (gf8Pow m16 xj fcr))
              (gf8Mul m16 (err.getD j 0#8) scale) := (gf8Mul_assoc _ _ _ _).symm
        _ = gf8Mul m16 (err.getD j 0#8) scale := by rw [hxfcr_inv, gf8Mul_one_left]
    calc
      gf8Mul m16 (gf8Mul m16 xj (gf8Inv m16 (gf8Pow m16 xj fcr)))
          (gf8Mul m16 (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr))) Pj)
          = gf8Mul m16 xj
              (gf8Mul m16
                (gf8Mul m16 (gf8Inv m16 (gf8Pow m16 xj fcr))
                  (gf8Mul m16 scale (gf8Mul m16 (err.getD j 0#8) (gf8Pow m16 xj fcr))))
                Pj) := by
                rw [gf8Mul_assoc m16 xj, ← gf8Mul_assoc m16 (gf8Inv m16 (gf8Pow m16 xj fcr))]
      _ = gf8Mul m16 xj (gf8Mul m16 (gf8Mul m16 (err.getD j 0#8) scale) Pj) := by rw [hmid]
      _ = gf8Mul m16 (gf8Mul m16 (err.getD j 0#8) scale) (gf8Mul m16 xj Pj) := by
            rw [← gf8Mul_assoc, gf8Mul_comm m16 xj (gf8Mul m16 (err.getD j 0#8) scale), gf8Mul_assoc]
      _ = gf8Mul m16 (err.getD j 0#8) (gf8Mul m16 scale (gf8Mul m16 xj Pj)) := gf8Mul_assoc _ _ _ _
  rw [hnum_eq_err_mul_den, gf8Mul_assoc,
      gf8_inv_valid_of_mem hmem_mod _ hden_nz, gf8Mul_one_right]

end BobcatBounds
