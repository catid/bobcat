/-
  BobcatBounds/CyclicRS.lean
  Cyclic Reed-Solomon Theorems (Section 6.3):
    09 `rs_roots_distinct`
    10 `rs_systematic_shortening`
    11 `rs_modified_syndromes`
    12 `bm_prefix_minimal`
    13 `ribm_scaled_equivalence`
    14 `bm_locator_exact`
    15 `chien_simple_roots`
    16 `forney_magnitude_exact`
    17 `rs_decode_radius`
    18 `rs_decode_transport`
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

/-! ### 7. Finite XOR Fold Helpers & Theorem 12 (`bm_prefix_minimal`) -/

private theorem foldl_xor_init {α : Type} (f : α → BitVec 8) (xs : List α) (init : BitVec 8) :
    xs.foldl (fun acc x => acc ^^^ f x) init =
      init ^^^ xs.foldl (fun acc x => acc ^^^ f x) 0#8 := by
  induction xs generalizing init with
  | nil => simp
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [ih (init ^^^ f x), ih (f x), BitVec.xor_assoc]

private theorem foldl_xor_congr {α : Type} (f g : α → BitVec 8) (xs : List α)
    (h : ∀ x ∈ xs, f x = g x) :
    xs.foldl (fun acc x => acc ^^^ f x) 0#8 =
      xs.foldl (fun acc x => acc ^^^ g x) 0#8 := by
  induction xs with
  | nil => rfl
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [foldl_xor_init f rest (f x), foldl_xor_init g rest (g x),
        h x List.mem_cons_self, ih (fun y hy => h y (List.mem_cons_of_mem x hy))]

private theorem foldl_xor_zero {α : Type} (f : α → BitVec 8) (xs : List α)
    (h : ∀ x ∈ xs, f x = 0#8) :
    xs.foldl (fun acc x => acc ^^^ f x) 0#8 = 0#8 := by
  induction xs with
  | nil => rfl
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [h x List.mem_cons_self, ih (fun y hy => h y (List.mem_cons_of_mem x hy))]

private theorem foldl_xor_add {α : Type} (f g : α → BitVec 8) (xs : List α) :
    xs.foldl (fun acc x => acc ^^^ (f x ^^^ g x)) 0#8 =
      xs.foldl (fun acc x => acc ^^^ f x) 0#8 ^^^
      xs.foldl (fun acc x => acc ^^^ g x) 0#8 := by
  induction xs with
  | nil => simp
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [foldl_xor_init (fun y => f y ^^^ g y) rest (f x ^^^ g x),
        foldl_xor_init f rest (f x), foldl_xor_init g rest (g x), ih]
    exact bv_xor_xor_comm _ _ _ _

private theorem foldl_xor_scale_left {α : Type} (m16 : BitVec 16) (c : BitVec 8)
    (f : α → BitVec 8) (xs : List α) :
    xs.foldl (fun acc x => acc ^^^ gf8Mul m16 c (f x)) 0#8 =
      gf8Mul m16 c (xs.foldl (fun acc x => acc ^^^ f x) 0#8) := by
  induction xs with
  | nil => simp [gf8Mul_zero_right]
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [foldl_xor_init (fun y => gf8Mul m16 c (f y)) rest (gf8Mul m16 c (f x)),
        foldl_xor_init f rest (f x), ih, gf8Mul_xor_right]

private theorem foldl_xor_scale_right {α : Type} (m16 : BitVec 16) (c : BitVec 8)
    (f : α → BitVec 8) (xs : List α) :
    xs.foldl (fun acc x => acc ^^^ gf8Mul m16 (f x) c) 0#8 =
      gf8Mul m16 (xs.foldl (fun acc x => acc ^^^ f x) 0#8) c := by
  induction xs with
  | nil => simp [gf8Mul_zero_left]
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [foldl_xor_init (fun y => gf8Mul m16 (f y) c) rest (gf8Mul m16 (f x) c),
        foldl_xor_init f rest (f x), ih, gf8Mul_xor_left]

private theorem foldl_xor_swap {α β : Type} (f : α → β → BitVec 8) (xs : List α) (ys : List β) :
    xs.foldl (fun acc u => acc ^^^ ys.foldl (fun a v => a ^^^ f u v) 0#8) 0#8 =
      ys.foldl (fun acc v => acc ^^^ xs.foldl (fun a u => a ^^^ f u v) 0#8) 0#8 := by
  induction xs with
  | nil =>
    symm
    exact foldl_xor_zero _ ys (fun _ _ => rfl)
  | cons x rest ih =>
    simp only [List.foldl_cons, BitVec.zero_xor]
    rw [foldl_xor_init (fun u => ys.foldl (fun a v => a ^^^ f u v) 0#8) rest _, ih]
    have hrhs :
        ys.foldl (fun acc v => acc ^^^ rest.foldl (fun a u => a ^^^ f u v) (f x v)) 0#8 =
          ys.foldl (fun acc v => acc ^^^ (f x v ^^^ rest.foldl (fun a u => a ^^^ f u v) 0#8)) 0#8 := by
      apply foldl_xor_congr
      intro v _
      exact foldl_xor_init (fun u => f u v) rest (f x v)
    rw [hrhs, foldl_xor_add]

private theorem poly8Shift_length (m : Nat) (P : Poly8) :
    (poly8Shift m P).length = m + P.length := by
  unfold poly8Shift
  simp

private theorem poly8Shift_coeff_lt :
    ∀ (m : Nat) (P : Poly8) {j : Nat}, j < m → poly8Coeff (poly8Shift m P) j = 0#8
  | 0, _, _, hj => by omega
  | k + 1, P, 0, _ => rfl
  | k + 1, P, j + 1, hj => poly8Shift_coeff_lt k P (by omega)

private theorem poly8Shift_coeff_add :
    ∀ (m : Nat) (P : Poly8) (t : Nat), poly8Coeff (poly8Shift m P) (m + t) = poly8Coeff P t
  | 0, P, t => by simp [poly8Shift]
  | k + 1, P, t => by
      have h : k + 1 + t = (k + t) + 1 := by omega
      rw [h]
      exact poly8Shift_coeff_add k P t

private theorem rsBmDiscrepancy_ext (m16 : BitVec 16) (C : Poly8) {L1 L2 : Nat}
    (s : List (BitVec 8)) (i : Nat) (hL : L1 ≤ L2) (hlen : C.length ≤ L1 + 1) :
    rsBmDiscrepancy m16 C L2 s i = rsBmDiscrepancy m16 C L1 s i := by
  have hstep : ∀ d, rsBmDiscrepancy m16 C (L1 + d) s i = rsBmDiscrepancy m16 C L1 s i := by
    intro d
    induction d with
    | zero => rfl
    | succ t ih =>
      unfold rsBmDiscrepancy at ih ⊢
      have hsucc : L1 + (t + 1) + 1 = (L1 + t + 1) + 1 := by omega
      rw [hsucc, List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil,
          poly8Coeff_high_zero C (L1 + t + 1) (by omega), gf8Mul_zero_left, BitVec.xor_zero]
      exact ih
  have heq : L2 = L1 + (L2 - L1) := by omega
  rw [heq]
  exact hstep (L2 - L1)

private theorem rsBmDiscrepancy_add (m16 : BitVec 16) (P Q : Poly8) (L : Nat)
    (s : List (BitVec 8)) (i : Nat) :
    rsBmDiscrepancy m16 (poly8Add P Q) L s i =
      rsBmDiscrepancy m16 P L s i ^^^ rsBmDiscrepancy m16 Q L s i := by
  unfold rsBmDiscrepancy
  rw [← foldl_xor_add]
  apply foldl_xor_congr
  intro j _
  rw [poly8Coeff_add, gf8Mul_xor_left]

private theorem rsBmDiscrepancy_scale (m16 : BitVec 16) (c : BitVec 8) (P : Poly8) (L : Nat)
    (s : List (BitVec 8)) (i : Nat) :
    rsBmDiscrepancy m16 (poly8Scale m16 c P) L s i =
      gf8Mul m16 c (rsBmDiscrepancy m16 P L s i) := by
  unfold rsBmDiscrepancy
  rw [← foldl_xor_scale_left]
  apply foldl_xor_congr
  intro j _
  rw [poly8Coeff_scale, gf8Mul_assoc]

private theorem rsBmDiscrepancy_shift (m16 : BitVec 16) (m : Nat) (B : Poly8) (LB Lnew : Nat)
    (s : List (BitVec 8)) (i : Nat)
    (hBlen : B.length ≤ LB + 1) (hLle : m + LB ≤ Lnew) (_hmi : m ≤ i) :
    rsBmDiscrepancy m16 (poly8Shift m B) Lnew s i =
      rsBmDiscrepancy m16 B LB s (i - m) := by
  have hshLen : (poly8Shift m B).length ≤ m + LB + 1 := by
    rw [poly8Shift_length]; omega
  rw [rsBmDiscrepancy_ext m16 (poly8Shift m B) s i hLle hshLen]
  unfold rsBmDiscrepancy
  have hsplit : List.range (m + LB + 1) =
      List.range m ++ (List.range (LB + 1)).map (fun t => m + t) := by
    have hadd : m + LB + 1 = m + (LB + 1) := by omega
    rw [hadd, List.range_add]
  rw [hsplit, List.foldl_append]
  have hhead0 :
      (List.range m).foldl
        (fun acc j => acc ^^^ gf8Mul m16 (poly8Coeff (poly8Shift m B) j) (s.getD (i - j) 0#8))
        0#8 = 0#8 := by
    apply foldl_xor_zero
    intro j hj
    rw [poly8Shift_coeff_lt m B (List.mem_range.mp hj), gf8Mul_zero_left]
  rw [hhead0, List.foldl_map]
  apply foldl_xor_congr
  intro t _
  rw [poly8Shift_coeff_add]
  have hsub : i - (m + t) = i - m - t := (Nat.sub_sub i m t).symm
  rw [hsub]

/-- Massey's Two-Recurrence Lower Bound (`Massey 1969, Lemma 1`):
    if `(C, L)` generates prefix `k` (`L <= k`) and fails at `k`, then any `(C', L')` generating
    prefix `k + 1` satisfies `k + 1 - L <= L'`. -/
private theorem massey_two_recurrence_lb
    (m16 : BitVec 16) (s : List (BitVec 8)) (k : Nat)
    (C : Poly8) (L : Nat)
    (hGenC : RsLfsrGenerates m16 s k C L)
    (hLk : L ≤ k)
    (hFail : rsBmDiscrepancy m16 C L s k ≠ 0#8)
    (C' : Poly8) (L' : Nat)
    (hGenC' : RsLfsrGenerates m16 s (k + 1) C' L') :
    k + 1 - L ≤ L' := by
  by_cases hge : k + 1 - L ≤ L'
  · exact hge
  · have hsumLe : L + L' ≤ k := by omega
    let term := fun (u v : Nat) =>
      gf8Mul m16 (poly8Coeff C u) (gf8Mul m16 (poly8Coeff C' v) (s.getD (k - (u + v)) 0#8))
    have hOuterU :
        (List.range (L + 1)).foldl
          (fun acc u => acc ^^^ (List.range (L' + 1)).foldl (fun a v => a ^^^ term u v) 0#8)
          0#8 = 0#8 := by
      apply foldl_xor_zero
      intro u hu
      have huLe : u ≤ L := by have := List.mem_range.mp hu; omega
      have hInner :
          (List.range (L' + 1)).foldl (fun a v => a ^^^ term u v) 0#8 =
            gf8Mul m16 (poly8Coeff C u) (rsBmDiscrepancy m16 C' L' s (k - u)) := by
        dsimp only [term]
        rw [foldl_xor_scale_left]
        congr 1
        unfold rsBmDiscrepancy
        apply foldl_xor_congr
        intro v _
        rw [Nat.sub_sub]
      rw [hInner, hGenC'.2.2 (k - u) (by omega) (by omega), gf8Mul_zero_right]
    have hOuterV :
        (List.range (L' + 1)).foldl
          (fun acc v => acc ^^^ (List.range (L + 1)).foldl (fun a u => a ^^^ term u v) 0#8)
          0#8 = rsBmDiscrepancy m16 C L s k := by
      have hInnerV : ∀ v,
          (List.range (L + 1)).foldl (fun a u => a ^^^ term u v) 0#8 =
            gf8Mul m16 (poly8Coeff C' v) (rsBmDiscrepancy m16 C L s (k - v)) := by
        intro v
        have hswapMul : ∀ u,
            term u v =
              gf8Mul m16 (poly8Coeff C' v) (gf8Mul m16 (poly8Coeff C u) (s.getD ((k - v) - u) 0#8)) := by
          intro u
          dsimp only [term]
          rw [← gf8Mul_assoc, gf8Mul_comm m16 (poly8Coeff C u) (poly8Coeff C' v), gf8Mul_assoc]
          have hsub : k - (u + v) = (k - v) - u := by
            rw [Nat.add_comm, ← Nat.sub_sub]
          rw [hsub]
        rw [foldl_xor_congr _ _ _ (fun u _ => hswapMul u), foldl_xor_scale_left]
        rfl
      rw [foldl_xor_congr _ _ _ (fun v _ => hInnerV v)]
      rw [List.range_succ_eq_map, List.foldl_cons, BitVec.zero_xor,
          foldl_xor_init _ ((List.range L').map Nat.succ) _]
      rw [hGenC'.1, Nat.sub_zero, gf8Mul_one_left]
      have hTail0 :
          ((List.range L').map Nat.succ).foldl
            (fun acc v => acc ^^^ gf8Mul m16 (poly8Coeff C' v) (rsBmDiscrepancy m16 C L s (k - v)))
            0#8 = 0#8 := by
        apply foldl_xor_zero
        intro v hv
        rcases List.mem_map.mp hv with ⟨t, ht, rfl⟩
        have htLt : t < L' := List.mem_range.mp ht
        rw [hGenC.2.2 (k - (t + 1)) (by omega) (by omega), gf8Mul_zero_right]
      rw [hTail0, BitVec.xor_zero]
    have hSwap := foldl_xor_swap term (List.range (L + 1)) (List.range (L' + 1))
    rw [hOuterU, hOuterV] at hSwap
    exact False.elim (hFail hSwap.symm)

private theorem rsBmPrefix_full_invariant
    {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (s : List (BitVec 8)) (k : Nat) :
    let st := rsBmPrefix m16 s k
    st.L ≤ k ∧
    st.b ≠ 0#8 ∧
    1 ≤ st.m ∧
    RsLfsrGenerates m16 s k st.C st.L ∧
    (∀ (C' : Poly8) (L' : Nat), RsLfsrGenerates m16 s k C' L' → st.L ≤ L') ∧
    ((st.L = 0 ∧ st.B = [1#8] ∧ st.b = 1#8 ∧ st.m = k + 1) ∨
     (0 < st.L ∧
      ∃ kPrev LPrev : Nat,
        RsLfsrGenerates m16 s kPrev st.B LPrev ∧
        LPrev ≤ kPrev ∧
        rsBmDiscrepancy m16 st.B LPrev s kPrev = st.b ∧
        k = kPrev + st.m ∧
        LPrev + st.L = kPrev + 1)) := by
  induction k with
  | zero =>
    dsimp only [rsBmPrefix, rsBmInit]
    refine ⟨Nat.le_refl 0, by decide, Nat.le_refl 1, ?_, ?_, Or.inl ⟨rfl, rfl, rfl, rfl⟩⟩
    · refine ⟨rfl, Nat.le_refl 1, fun _ _ hi => by omega⟩
    · intro _ L' _; exact Nat.zero_le L'
  | succ k ih =>
    dsimp only [rsBmPrefix] at ih ⊢
    generalize rsBmPrefix m16 s k = st at ih ⊢
    rcases ih with ⟨hLk, hbNz, hmPos, hGenC, hMin, hBackup⟩
    let d := rsBmDiscrepancy m16 st.C st.L s k
    by_cases hd0 : d = 0#8
    · have hStep : rsBmStep m16 s k st = { st with m := st.m + 1 } := by
        unfold rsBmStep
        dsimp only
        rw [beq_iff_eq.mpr hd0]
        rfl
      rw [hStep]
      dsimp only
      have hGenNext : RsLfsrGenerates m16 s (k + 1) st.C st.L := by
        refine ⟨hGenC.1, hGenC.2.1, ?_⟩
        intro i hLi hiLt
        by_cases hik : i < k
        · exact hGenC.2.2 i hLi hik
        · have hieq : i = k := by omega
          subst i
          exact hd0
      have hMinNext : ∀ C' L', RsLfsrGenerates m16 s (k + 1) C' L' → st.L ≤ L' := by
        intro C' L' hG'
        exact hMin C' L' ⟨hG'.1, hG'.2.1, fun i hLi hik => hG'.2.2 i hLi (by omega)⟩
      refine ⟨by omega, hbNz, by omega, hGenNext, hMinNext, ?_⟩
      rcases hBackup with ⟨hL0, hB1, hb1, hmEq⟩ | ⟨hLpos, kPrev, LPrev, hGenB, hLPk, hDiscB, hkEq, hSumEq⟩
      · exact Or.inl ⟨hL0, hB1, hb1, by omega⟩
      · exact Or.inr ⟨hLpos, kPrev, LPrev, hGenB, hLPk, hDiscB, by omega, hSumEq⟩
    · have hbeqF : (d == 0#8) = false := beq_false_of_ne hd0
      let coef := gf8Mul m16 d (gf8Inv m16 st.b)
      let cNext := poly8Add st.C (poly8Scale m16 coef (poly8Shift st.m st.B))
      have hcNext0 : poly8Coeff cNext 0 = 1#8 := by
        dsimp only [cNext]
        rw [poly8Coeff_add, hGenC.1, poly8Coeff_scale,
            poly8Shift_coeff_lt st.m st.B (by omega : 0 < st.m), gf8Mul_zero_right, BitVec.xor_zero]
      have hMinBoth : ∀ C' L', RsLfsrGenerates m16 s (k + 1) C' L' →
          st.L ≤ L' ∧ k + 1 - st.L ≤ L' := by
        intro C' L' hG'
        refine ⟨hMin C' L' ⟨hG'.1, hG'.2.1, fun i hLi hik => hG'.2.2 i hLi (by omega)⟩, ?_⟩
        exact massey_two_recurrence_lb m16 s k st.C st.L hGenC hLk hd0 C' L' hG'
      have hinvB : gf8Mul m16 (gf8Inv m16 st.b) st.b = 1#8 := by
        rw [gf8Mul_comm, gf8_inv_valid_of_mem (validRSModulus_mem hm) st.b hbNz]
      have hcoefB : gf8Mul m16 coef st.b = d := by
        dsimp only [coef]
        rw [gf8Mul_assoc, hinvB, gf8Mul_one_right]
      by_cases hJump : 2 * st.L ≤ k
      · have hStep : rsBmStep m16 s k st =
            { C := cNext, B := st.C, L := k + 1 - st.L, m := 1, b := d } := by
          unfold rsBmStep
          change (if (d == 0#8) = true then _ else _) = _
          rw [hbeqF]
          simp only [Bool.false_eq_true, ↓reduceIte, hJump]
          rfl
        rw [hStep]
        dsimp only
        have hLleNew : st.L ≤ k + 1 - st.L := by omega
        have hLnewPos : 0 < k + 1 - st.L := by omega
        have hGenNext : RsLfsrGenerates m16 s (k + 1) cNext (k + 1 - st.L) := by
          rcases hBackup with ⟨hL0, hB1, _hb1, hmEq⟩ | ⟨_hLpos, kPrev, LPrev, hGenB, _hLPk, hDiscB, hkEq, hSumEq⟩
          · have hcLen : cNext.length ≤ (k + 1 - st.L) + 1 := by
              apply poly8Add_length_le _ _ (by have := hGenC.2.1; omega)
              have hBLen : st.B.length = 1 := by rw [hB1]; rfl
              simp only [poly8Scale, List.length_map, poly8Shift_length, hBLen]
              omega
            exact ⟨hcNext0, hcLen, fun i hLi hiLt => by omega⟩
          · have hmLP : st.m + LPrev = k + 1 - st.L := by omega
            have hcLen : cNext.length ≤ (k + 1 - st.L) + 1 := by
              apply poly8Add_length_le _ _ (by have := hGenC.2.1; omega)
              simp only [poly8Scale, List.length_map, poly8Shift_length]
              have := hGenB.2.1
              omega
            refine ⟨hcNext0, hcLen, ?_⟩
            intro i hLi hiLt
            dsimp only [cNext]
            rw [rsBmDiscrepancy_add, rsBmDiscrepancy_ext m16 st.C s i hLleNew hGenC.2.1,
                rsBmDiscrepancy_scale,
                rsBmDiscrepancy_shift m16 st.m st.B LPrev (k + 1 - st.L) s i hGenB.2.1 (by omega) (by omega)]
            by_cases hik : i < k
            · rw [hGenC.2.2 i (by omega) hik,
                  hGenB.2.2 (i - st.m) (by omega) (by omega),
                  gf8Mul_zero_right, BitVec.xor_zero]
            · have hieq : i = k := by omega
              subst i
              have hsub : k - st.m = kPrev := by omega
              rw [hsub, hDiscB, hcoefB]
              exact BitVec.xor_self
        refine ⟨by omega, hd0, Nat.le_refl 1, hGenNext,
                fun C' L' hG' => (hMinBoth C' L' hG').2,
                Or.inr ⟨hLnewPos, k, st.L, hGenC, hLk, rfl, rfl, by omega⟩⟩
      · have hStep : rsBmStep m16 s k st = { st with C := cNext, m := st.m + 1 } := by
          unfold rsBmStep
          change (if (d == 0#8) = true then _ else _) = _
          rw [hbeqF]
          simp only [Bool.false_eq_true, ↓reduceIte, hJump]
          rfl
        rw [hStep]
        dsimp only
        rcases hBackup with ⟨hL0, _, _, _⟩ | ⟨hLpos, kPrev, LPrev, hGenB, hLPk, hDiscB, hkEq, hSumEq⟩
        · omega
        · have hmLP : st.m + LPrev ≤ st.L := by omega
          have hcLen : cNext.length ≤ st.L + 1 := by
            apply poly8Add_length_le _ _ hGenC.2.1
            simp only [poly8Scale, List.length_map, poly8Shift_length]
            have := hGenB.2.1
            omega
          have hGenNext : RsLfsrGenerates m16 s (k + 1) cNext st.L := by
            refine ⟨hcNext0, hcLen, ?_⟩
            intro i hLi hiLt
            dsimp only [cNext]
            rw [rsBmDiscrepancy_add, rsBmDiscrepancy_scale,
                rsBmDiscrepancy_shift m16 st.m st.B LPrev st.L s i hGenB.2.1 hmLP (by omega)]
            by_cases hik : i < k
            · rw [hGenC.2.2 i hLi hik,
                  hGenB.2.2 (i - st.m) (by omega) (by omega),
                  gf8Mul_zero_right, BitVec.xor_zero]
            · have hieq : i = k := by omega
              subst i
              have hsub : k - st.m = kPrev := by omega
              rw [hsub, hDiscB, hcoefB]
              exact BitVec.xor_self
          refine ⟨by omega, hbNz, by omega, hGenNext,
                  fun C' L' hG' => (hMinBoth C' L' hG').1,
                  Or.inr ⟨hLpos, kPrev, LPrev, hGenB, hLPk, hDiscB, by omega, hSumEq⟩⟩

/-- Theorem 12 (`bm_prefix_minimal`):
    After processing any `k` syndrome samples, the normalized Berlekamp-Massey state `rsBmPrefix`
    has span `L <= k`, nonzero backup discrepancy `b != 0`, connection polynomial `C` with constant
    term `1` and degree `<= L` annihilating all samples `[L, k)`, and minimal span `L` among all
    valid LFSRs generating prefix `k`. -/
theorem bm_prefix_minimal
    {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (s : List (BitVec 8)) (k : Nat) :
    let st := rsBmPrefix m16 s k
    st.L ≤ k ∧
    st.b ≠ 0#8 ∧
    RsLfsrGenerates m16 s k st.C st.L ∧
    (∀ (C' : Poly8) (L' : Nat), RsLfsrGenerates m16 s k C' L' → st.L ≤ L') := by
  rcases rsBmPrefix_full_invariant hm s k with ⟨hLk, hbNz, _hm, hGen, hMin, _⟩
  exact ⟨hLk, hbNz, hGen, hMin⟩

/-! ### 8. Theorem 13: `ribm_scaled_equivalence` & 49-Byte Fast Layout -/

private theorem poly8Scale_one (m16 : BitVec 16) (P : Poly8) :
    poly8Scale m16 1#8 P = P := by
  unfold poly8Scale
  simp [gf8Mul_one_left]

private theorem poly8Scale_comp (m16 : BitVec 16) (a b : BitVec 8) (P : Poly8) :
    poly8Scale m16 a (poly8Scale m16 b P) = poly8Scale m16 (gf8Mul m16 a b) P := by
  unfold poly8Scale
  rw [List.map_map]
  apply List.map_congr_left
  intro x _
  dsimp only [Function.comp_apply]
  exact (gf8Mul_assoc m16 a b x).symm

private theorem poly8Scale_add (m16 : BitVec 16) (c : BitVec 8) (P Q : Poly8) :
    poly8Add (poly8Scale m16 c P) (poly8Scale m16 c Q) = poly8Scale m16 c (poly8Add P Q) := by
  induction P generalizing Q with
  | nil => simp [poly8Scale, poly8Add]
  | cons a ps ih =>
    cases Q with
    | nil => simp [poly8Scale, poly8Add]
    | cons b qs =>
      simp only [poly8Scale, List.map_cons, poly8Add, ← gf8Mul_xor_right]
      exact congrArg _ (ih qs)

private theorem poly8Scale_shift (m16 : BitVec 16) (c : BitVec 8) (m : Nat) (P : Poly8) :
    poly8Shift m (poly8Scale m16 c P) = poly8Scale m16 c (poly8Shift m P) := by
  induction m with
  | zero => simp [poly8Shift]
  | succ k ih =>
    simp only [poly8Shift, List.replicate_succ, List.cons_append]
    change 0#8 :: poly8Shift k (poly8Scale m16 c P) =
           gf8Mul m16 c 0#8 :: poly8Scale m16 c (poly8Shift k P)
    rw [gf8Mul_zero_right, ih]

private theorem poly8Mul_scale_right_eq (m16 : BitVec 16) (P Q : Poly8) (c : BitVec 8) :
    poly8Mul m16 P (poly8Scale m16 c Q) = poly8Scale m16 c (poly8Mul m16 P Q) := by
  induction P with
  | nil => rfl
  | cons a ps ih =>
    simp only [poly8Mul]
    have h1 : poly8Scale m16 a (poly8Scale m16 c Q) = poly8Scale m16 c (poly8Scale m16 a Q) := by
      rw [poly8Scale_comp, poly8Scale_comp, gf8Mul_comm m16 a c]
    have h2 : (0#8 :: poly8Scale m16 c (poly8Mul m16 ps Q)) =
        poly8Scale m16 c (0#8 :: poly8Mul m16 ps Q) := by
      change 0#8 :: poly8Scale m16 c (poly8Mul m16 ps Q) =
             gf8Mul m16 c 0#8 :: poly8Scale m16 c (poly8Mul m16 ps Q)
      rw [gf8Mul_zero_right]
    rw [h1, ih, h2, poly8Scale_add]

private theorem poly8ModZr_scale_eq (m16 : BitVec 16) (r : Nat) (c : BitVec 8) (P : Poly8) :
    poly8ModZr r (poly8Scale m16 c P) = poly8Scale m16 c (poly8ModZr r P) := by
  unfold poly8ModZr poly8Scale
  rw [List.map_map]
  apply List.map_congr_left
  intro d _
  exact poly8Coeff_scale m16 c P d

private theorem rsBmDiscrepancy_congr (m16 : BitVec 16) (P Q : Poly8) (L : Nat)
    (s : List (BitVec 8)) (i : Nat)
    (hEq : ∀ d, poly8Coeff P d = poly8Coeff Q d) :
    rsBmDiscrepancy m16 P L s i = rsBmDiscrepancy m16 Q L s i := by
  unfold rsBmDiscrepancy
  apply foldl_xor_congr
  intro j _
  rw [hEq j]

private theorem poly8Shift_coeff_congr (m : Nat) (P Q : Poly8)
    (hEq : ∀ d, poly8Coeff P d = poly8Coeff Q d) (d : Nat) :
    poly8Coeff (poly8Shift m P) d = poly8Coeff (poly8Shift m Q) d := by
  by_cases hlt : d < m
  · rw [poly8Shift_coeff_lt m P hlt, poly8Shift_coeff_lt m Q hlt]
  · have hd : d = m + (d - m) := by omega
    rw [hd, poly8Shift_coeff_add, poly8Shift_coeff_add, hEq (d - m)]

private theorem rsInvFreeBmPrefix_invariant
    {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (s : List (BitVec 8)) (k : Nat) :
    let st := rsBmPrefix m16 s k
    let uf := rsInvFreeBmPrefix m16 s k
    ∃ (α β : BitVec 8),
      α ≠ 0#8 ∧
      β ≠ 0#8 ∧
      uf.L = st.L ∧
      uf.m = st.m ∧
      uf.b = gf8Mul m16 β st.b ∧
      (∀ d : Nat, poly8Coeff uf.C d = gf8Mul m16 α (poly8Coeff st.C d)) ∧
      (∀ d : Nat, poly8Coeff uf.B d = gf8Mul m16 β (poly8Coeff st.B d)) := by
  have hmem := validRSModulus_mem hm
  induction k with
  | zero =>
    dsimp only [rsBmPrefix, rsInvFreeBmPrefix, rsBmInit, rsInvFreeBmInit]
    refine ⟨1#8, 1#8, by decide, by decide, rfl, rfl, ?_, ?_, ?_⟩
    · simp [gf8Mul_one_left]
    · intro d; simp [gf8Mul_one_left]
    · intro d; simp [gf8Mul_one_left]
  | succ k ih =>
    dsimp only [rsBmPrefix, rsInvFreeBmPrefix] at ih ⊢
    have hstBm := bm_prefix_minimal hm s k
    dsimp only at hstBm
    generalize rsBmPrefix m16 s k = st at ih hstBm ⊢
    generalize rsInvFreeBmPrefix m16 s k = uf at ih ⊢
    rcases ih with ⟨α, β, hα, hβ, hLeq, hmEq, hbEq, hCeq, hBeq⟩
    have hstbNz : st.b ≠ 0#8 := hstBm.2.1
    let dst := rsBmDiscrepancy m16 st.C st.L s k
    let duf := rsBmDiscrepancy m16 uf.C uf.L s k
    have hdufEq : duf = gf8Mul m16 α dst := by
      dsimp only [duf, dst]
      rw [hLeq,
          rsBmDiscrepancy_congr m16 uf.C (poly8Scale m16 α st.C) st.L s k
            (fun d => by rw [hCeq d, poly8Coeff_scale]),
          rsBmDiscrepancy_scale]
    let αNext := gf8Mul m16 (gf8Mul m16 β st.b) α
    have hufbNz : gf8Mul m16 β st.b ≠ 0#8 := by
      intro h0
      rcases (gf8Mul_eq_zero_iff hmem β st.b).mp h0 with rfl | h0'
      · exact hβ rfl
      · exact hstbNz h0'
    have hαNextNz : αNext ≠ 0#8 := by
      intro h0
      rcases (gf8Mul_eq_zero_iff hmem _ α).mp h0 with h1 | rfl
      · exact hufbNz h1
      · exact hα rfl
    let cNextUf := poly8Add (poly8Scale m16 uf.b uf.C) (poly8Scale m16 duf (poly8Shift uf.m uf.B))
    by_cases hdst0 : dst = 0#8
    · have hduf0 : duf = 0#8 := by rw [hdufEq, hdst0, gf8Mul_zero_right]
      have hStStep : rsBmStep m16 s k st = { st with m := st.m + 1 } := by
        unfold rsBmStep; dsimp only; rw [beq_iff_eq.mpr hdst0]; rfl
      have hUfBne : (duf != 0#8) = false := by simp [hduf0]
      have hUfStep : rsInvFreeBmStep m16 s k uf = { uf with C := cNextUf, m := uf.m + 1 } := by
        unfold rsInvFreeBmStep
        change (if ((duf != 0#8) && decide (2 * uf.L ≤ k)) = true then _ else _) = _
        rw [hUfBne]; rfl
      rw [hStStep, hUfStep]
      dsimp only
      refine ⟨αNext, β, hαNextNz, hβ, hLeq, by omega, hbEq, ?_, hBeq⟩
      intro d
      dsimp only [cNextUf, αNext]
      rw [poly8Coeff_add, poly8Coeff_scale, poly8Coeff_scale, hduf0, gf8Mul_zero_left,
          BitVec.xor_zero, hbEq, hCeq d, ← gf8Mul_assoc]
    · have hdufNz : duf ≠ 0#8 := by
        rw [hdufEq]
        intro h0
        rcases (gf8Mul_eq_zero_iff hmem α dst).mp h0 with rfl | h0'
        · exact hα rfl
        · exact hdst0 h0'
      let coef := gf8Mul m16 dst (gf8Inv m16 st.b)
      let cNextSt := poly8Add st.C (poly8Scale m16 coef (poly8Shift st.m st.B))
      have hcNextScale : ∀ d : Nat, poly8Coeff cNextUf d = gf8Mul m16 αNext (poly8Coeff cNextSt d) := by
        intro d
        dsimp only [cNextUf, cNextSt]
        rw [poly8Coeff_add, poly8Coeff_add, poly8Coeff_scale, poly8Coeff_scale, poly8Coeff_scale,
            hbEq, hCeq d, hmEq,
            poly8Shift_coeff_congr st.m uf.B (poly8Scale m16 β st.B)
              (fun t => by rw [hBeq t, poly8Coeff_scale]) d,
            poly8Scale_shift, poly8Coeff_scale, hdufEq, gf8Mul_xor_right]
        congr 1
        · dsimp only [αNext]; rw [← gf8Mul_assoc]
        · have hbinv : gf8Mul m16 st.b (gf8Inv m16 st.b) = 1#8 :=
            gf8_inv_valid_of_mem hmem st.b hstbNz
          have hScEq :
              gf8Mul m16 (gf8Mul m16 α dst) β = gf8Mul m16 αNext coef := by
            dsimp only [αNext, coef]
            calc
              gf8Mul m16 (gf8Mul m16 α dst) β
                  = gf8Mul m16 (gf8Mul m16 (gf8Mul m16 α β) dst) 1#8 := by
                    rw [gf8Mul_one_right, gf8Mul_assoc, gf8Mul_comm m16 dst β, ← gf8Mul_assoc]
              _ = gf8Mul m16 (gf8Mul m16 (gf8Mul m16 α β) dst) (gf8Mul m16 st.b (gf8Inv m16 st.b)) := by
                    rw [hbinv]
              _ = gf8Mul m16 (gf8Mul m16 (gf8Mul m16 β st.b) α) (gf8Mul m16 dst (gf8Inv m16 st.b)) := by
                    have hc1 : gf8Mul m16 (gf8Mul m16 β st.b) α = gf8Mul m16 (gf8Mul m16 α β) st.b := by
                      rw [gf8Mul_comm m16 _ α, ← gf8Mul_assoc]
                    rw [hc1, gf8Mul_assoc m16 (gf8Mul m16 α β) st.b,
                        ← gf8Mul_assoc m16 st.b dst (gf8Inv m16 st.b),
                        gf8Mul_comm m16 st.b dst,
                        gf8Mul_assoc m16 dst st.b (gf8Inv m16 st.b),
                        ← gf8Mul_assoc m16 (gf8Mul m16 α β)]
          rw [← gf8Mul_assoc, hScEq, gf8Mul_assoc]
      have hbeqSt : (dst == 0#8) = false := beq_false_of_ne hdst0
      have hbneUf : (duf != 0#8) = true := bne_iff_ne.mpr hdufNz
      by_cases hJump : 2 * st.L ≤ k
      · have hJumpUf : 2 * uf.L ≤ k := by rw [hLeq]; exact hJump
        have hStStep : rsBmStep m16 s k st =
            { C := cNextSt, B := st.C, L := k + 1 - st.L, m := 1, b := dst } := by
          unfold rsBmStep; simp [dst, hbeqSt, hJump, coef, cNextSt]
        have hUfStep : rsInvFreeBmStep m16 s k uf =
            { C := cNextUf, B := uf.C, L := k + 1 - uf.L, m := 1, b := duf } := by
          unfold rsInvFreeBmStep; simp [duf, hbneUf, hJumpUf, cNextUf]
        rw [hStStep, hUfStep]
        exact ⟨αNext, α, hαNextNz, hα, by rw [hLeq], rfl, hdufEq, hcNextScale, hCeq⟩
      · have hJumpUf : ¬(2 * uf.L ≤ k) := by rw [hLeq]; exact hJump
        have hStStep : rsBmStep m16 s k st = { st with C := cNextSt, m := st.m + 1 } := by
          unfold rsBmStep
          change (if (dst == 0#8) = true then _ else _) = _
          rw [hbeqSt]; simp only [Bool.false_eq_true, ↓reduceIte, hJump]; rfl
        have hUfStep : rsInvFreeBmStep m16 s k uf = { uf with C := cNextUf, m := uf.m + 1 } := by
          unfold rsInvFreeBmStep
          change (if ((duf != 0#8) && decide (2 * uf.L ≤ k)) = true then _ else _) = _
          rw [hbneUf]; simp only [Bool.true_and, decide_eq_false hJumpUf, Bool.false_eq_true, ↓reduceIte]; rfl
        rw [hStStep, hUfStep]
        dsimp only
        exact ⟨αNext, β, hαNextNz, hβ, hLeq, by omega, hbEq, hcNextScale, hBeq⟩

/-- Theorem 13 (`ribm_scaled_equivalence`):
    At every syndrome prefix `k` (including full `rsInvFreeBmRun` with C++'s unconditional
    `b * V ^ d * W` update even on `d = 0`, `B2-25`), the division-free recurrence maintains a
    nonzero projective scale `scale = uf.C_0 != 0`, identical span `uf.L = st.L` and shift `uf.m = st.m`
    as normalized Berlekamp-Massey, identically scaled connection, total locator, and syndrome
    evaluator polynomials, and identical Chien roots; furthermore, under the Section 3.2 fast-layout
    capacity guard `r <= 32 /\ uf.L <= degBound <= 16`, C++'s 49-byte packed vector
    `rsFast49Pack r omegaUf uf.C` (`B2-24`) stores `omegaUf` in bytes `0..31` and `uf.C` in bytes
    `32..48`, and its post-kernel `Gamma * C` convolution (`engine_common.inl:658-673`) recovers
    `scale * lambdaNorm` with identical Chien root positions. -/
theorem ribm_scaled_equivalence
    {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (n fcr prim r : Nat)
    (y : List (BitVec 8))
    (erasures : List Nat)
    (s : List (BitVec 8)) (k : Nat) :
    let st := rsBmPrefix m16 s k
    let uf := rsInvFreeBmPrefix m16 s k
    let scale := poly8Coeff uf.C 0
    let gamma := rsLocatorPoly m16 n prim erasures
    let S := rsSyndromePoly m16 fcr prim r y
    let lambdaNorm := poly8Mul m16 gamma st.C
    let lambdaUf := poly8Mul m16 gamma uf.C
    let omegaNorm := poly8ModZr r (poly8Mul m16 S lambdaNorm)
    let omegaUf := poly8ModZr r (poly8Mul m16 S lambdaUf)
    scale ≠ 0#8 ∧
    uf.L = st.L ∧
    uf.m = st.m ∧
    (∀ d : Nat, poly8Coeff uf.C d = gf8Mul m16 scale (poly8Coeff st.C d)) ∧
    (∀ d : Nat, poly8Coeff lambdaUf d = gf8Mul m16 scale (poly8Coeff lambdaNorm d)) ∧
    omegaUf = poly8Scale m16 scale omegaNorm ∧
    rsChienRoots m16 n prim lambdaUf = rsChienRoots m16 n prim lambdaNorm ∧
    (∀ degBound : Nat, r ≤ 32 → uf.L ≤ degBound → degBound ≤ 16 →
      let vec49 := rsFast49Pack r omegaUf uf.C
      let cFast := rsFast49ExtractLoc degBound vec49
      let lambdaPost := poly8Mul m16 gamma cFast
      vec49.length = 49 ∧
      rsFast49ExtractEval r vec49 = omegaUf ∧
      cFast = poly8ModZr (degBound + 1) uf.C ∧
      cFast = poly8Scale m16 scale (poly8ModZr (degBound + 1) st.C) ∧
      (∀ d : Nat, poly8Coeff lambdaPost d = gf8Mul m16 scale (poly8Coeff lambdaNorm d)) ∧
      (∀ z : BitVec 8, poly8Eval m16 lambdaPost z = gf8Mul m16 scale (poly8Eval m16 lambdaNorm z)) ∧
      rsChienRoots m16 n prim lambdaPost = rsChienRoots m16 n prim lambdaNorm) := by
  have hmem := validRSModulus_mem hm
  dsimp only
  let st := rsBmPrefix m16 s k
  let uf := rsInvFreeBmPrefix m16 s k
  rcases rsInvFreeBmPrefix_invariant hm s k with ⟨α, _β, hα, _hβ, hLeq, hmEq, _hbEq, hCeq, _hBeq⟩
  have hBm := bm_prefix_minimal hm s k
  dsimp only at hBm
  have hst0 : poly8Coeff st.C 0 = 1#8 := hBm.2.2.1.1
  have hstLen : st.C.length ≤ st.L + 1 := hBm.2.2.1.2.1
  have hScaleEq : poly8Coeff uf.C 0 = α := by
    rw [hCeq 0, hst0, gf8Mul_one_right]
  rw [hScaleEq]
  let gamma := rsLocatorPoly m16 n prim erasures
  let S := rsSyndromePoly m16 fcr prim r y
  let lambdaNorm := poly8Mul m16 gamma st.C
  let lambdaUf := poly8Mul m16 gamma uf.C
  have hLamCoeff : ∀ d : Nat, poly8Coeff lambdaUf d = gf8Mul m16 α (poly8Coeff lambdaNorm d) := by
    intro d
    dsimp only [lambdaUf, lambdaNorm]
    have hCongr := poly8Mul_coeff_congr_right m16 gamma uf.C (poly8Scale m16 α st.C) d
      (fun m _ => by rw [hCeq m, poly8Coeff_scale]) d (Nat.le_refl d)
    rw [hCongr, poly8Mul_scale_right_eq, poly8Coeff_scale]
  let omegaNorm := poly8ModZr r (poly8Mul m16 S lambdaNorm)
  let omegaUf := poly8ModZr r (poly8Mul m16 S lambdaUf)
  have hOmEq : omegaUf = poly8Scale m16 α omegaNorm := by
    dsimp only [omegaUf, omegaNorm]
    rw [← poly8ModZr_scale_eq]
    apply poly8ModZr_congr
    intro d _
    have hCongr := poly8Mul_coeff_congr_right m16 S lambdaUf (poly8Scale m16 α lambdaNorm) d
      (fun m _ => by rw [hLamCoeff m, poly8Coeff_scale]) d (Nat.le_refl d)
    rw [hCongr, poly8Mul_scale_right_eq]
  have hChienEq : ∀ (lam : Poly8),
      (∀ z : BitVec 8, poly8Eval m16 lam z = gf8Mul m16 α (poly8Eval m16 lambdaNorm z)) →
      rsChienRoots m16 n prim lam = rsChienRoots m16 n prim lambdaNorm := by
    intro lam hEval
    unfold rsChienRoots
    congr 1
    funext j
    rw [hEval]
    by_cases hz : poly8Eval m16 lambdaNorm (gf8Inv m16 (rsWireLoc m16 n prim j)) = 0#8
    · rw [hz, gf8Mul_zero_right]
    · have hNz : gf8Mul m16 α (poly8Eval m16 lambdaNorm (gf8Inv m16 (rsWireLoc m16 n prim j))) ≠ 0#8 := by
        intro h0
        rcases (gf8Mul_eq_zero_iff hmem α _).mp h0 with rfl | h1
        · exact hα rfl
        · exact hz h1
      rw [beq_false_of_ne hNz, beq_false_of_ne hz]
  have hLamUfEval : ∀ z : BitVec 8, poly8Eval m16 lambdaUf z = gf8Mul m16 α (poly8Eval m16 lambdaNorm z) := by
    intro z
    rw [poly8Eval_congr m16 lambdaUf (poly8Scale m16 α lambdaNorm) z
          (fun d => by rw [hLamCoeff d, poly8Coeff_scale]),
        poly8Eval_scale]
  refine ⟨hα, hLeq, hmEq, hCeq, hLamCoeff, hOmEq, hChienEq lambdaUf hLamUfEval, ?_⟩
  intro degBound hr32 hLDeg hd16
  let vec49 := rsFast49Pack r omegaUf uf.C
  let cFast := rsFast49ExtractLoc degBound vec49
  let lambdaPost := poly8Mul m16 gamma cFast
  have hlen49 : vec49.length = 49 := by
    dsimp only [vec49, rsFast49Pack]; simp
  have hOmLen : omegaUf.length = r := by
    dsimp only [omegaUf, poly8ModZr]; simp
  have hEvalProj : rsFast49ExtractEval r vec49 = omegaUf := by
    apply List.ext_getElem
    · simp [rsFast49ExtractEval, vec49, rsFast49Pack, hOmLen, hr32]
    · intro d _ h2
      have hdLtR : d < r := by rw [hOmLen] at h2; exact h2
      have hdLt32 : d < 32 := Nat.lt_of_lt_of_le hdLtR hr32
      simp only [rsFast49ExtractEval, vec49, rsFast49Pack, List.getElem_take]
      rw [List.getElem_append_left (by simp [hdLt32])]
      simp only [List.getElem_map, List.getElem_range, hdLtR, ↓reduceIte]
      unfold poly8Coeff
      rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem h2]
      rfl
  have hLocProj : cFast = poly8ModZr (degBound + 1) uf.C := by
    apply List.ext_getElem
    · simp [cFast, rsFast49ExtractLoc, vec49, rsFast49Pack, poly8ModZr]; omega
    · intro d _ h2
      have hdLt17 : d < 17 := by simp [poly8ModZr] at h2; omega
      simp only [cFast, rsFast49ExtractLoc, vec49, rsFast49Pack, poly8ModZr,
                 List.getElem_take, List.getElem_drop, List.getElem_map, List.getElem_range]
      rw [List.getElem_append_right (by simp)]
      simp only [List.length_map, List.length_range, Nat.add_sub_cancel_left,
                 List.getElem_map, List.getElem_range]
  have hLocScaled : cFast = poly8Scale m16 α (poly8ModZr (degBound + 1) st.C) := by
    rw [hLocProj, ← poly8ModZr_scale_eq]
    apply poly8ModZr_congr
    intro d _
    rw [hCeq d, poly8Coeff_scale]
  have hcFastCoeff : ∀ d : Nat, poly8Coeff cFast d = gf8Mul m16 α (poly8Coeff st.C d) := by
    intro d
    rw [hLocScaled, poly8Coeff_scale]
    congr 1
    by_cases hdLt : d < degBound + 1
    · unfold poly8ModZr
      have hMapLt : d < ((List.range (degBound + 1)).map (poly8Coeff st.C)).length := by simp [hdLt]
      change ((List.range (degBound + 1)).map (poly8Coeff st.C)).getD d 0#8 = poly8Coeff st.C d
      rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hMapLt]
      simp
    · have h1 : poly8Coeff (poly8ModZr (degBound + 1) st.C) d = 0#8 :=
        poly8Coeff_high_zero _ d (by simp [poly8ModZr]; omega)
      have hStLDeg : st.L ≤ degBound := hLeq ▸ hLDeg
      have h2 : poly8Coeff st.C d = 0#8 :=
        poly8Coeff_high_zero st.C d (by omega)
      rw [h1, h2]
  have hLamPostCoeff : ∀ d : Nat, poly8Coeff lambdaPost d = gf8Mul m16 α (poly8Coeff lambdaNorm d) := by
    intro d
    dsimp only [lambdaPost, lambdaNorm]
    have hCongr := poly8Mul_coeff_congr_right m16 gamma cFast (poly8Scale m16 α st.C) d
      (fun m _ => by rw [hcFastCoeff m, poly8Coeff_scale]) d (Nat.le_refl d)
    rw [hCongr, poly8Mul_scale_right_eq, poly8Coeff_scale]
  have hLamPostEval : ∀ z : BitVec 8, poly8Eval m16 lambdaPost z = gf8Mul m16 α (poly8Eval m16 lambdaNorm z) := by
    intro z
    rw [poly8Eval_congr m16 lambdaPost (poly8Scale m16 α lambdaNorm) z
          (fun d => by rw [hLamPostCoeff d, poly8Coeff_scale]),
        poly8Eval_scale]
  exact ⟨hlen49, hEvalProj, hLocProj, hLocScaled, hLamPostCoeff, hLamPostEval,
         hChienEq lambdaPost hLamPostEval⟩

/-! ### 9. Theorem 14: `bm_locator_exact` -/

private theorem poly8Eval_eq_range_sum (m16 : BitVec 16) :
    ∀ (P : Poly8) (M : Nat), P.length ≤ M → ∀ (z : BitVec 8),
      (List.range M).foldl (fun acc m => acc ^^^ gf8Mul m16 (poly8Coeff P m) (gf8Pow m16 z m)) 0#8 =
        poly8Eval m16 P z
  | [], M, _, _ => by
      simp only [poly8Eval]
      apply foldl_xor_zero
      intro m _
      simp [poly8Coeff_nil, gf8Mul_zero_left]
  | a :: ps, 0, hlen, _ => by simp at hlen
  | a :: ps, M + 1, hlen, z => by
      simp only [List.length_cons, Nat.add_le_add_iff_right] at hlen
      rw [List.range_succ_eq_map, List.foldl_cons, BitVec.zero_xor,
          foldl_xor_init _ ((List.range M).map Nat.succ) _]
      simp only [poly8Coeff_cons_zero, gf8Pow_zero, gf8Mul_one_right, poly8Eval]
      congr 1
      rw [List.foldl_map]
      have hshift :
          (List.range M).foldl
            (fun acc m => acc ^^^ gf8Mul m16 (poly8Coeff (a :: ps) (m + 1)) (gf8Pow m16 z (m + 1)))
            0#8 =
          (List.range M).foldl
            (fun acc m => acc ^^^ gf8Mul m16 z (gf8Mul m16 (poly8Coeff ps m) (gf8Pow m16 z m)))
            0#8 := by
        apply foldl_xor_congr
        intro m _
        simp only [poly8Coeff_cons_succ, gf8Pow]
        rw [← gf8Mul_assoc, gf8Mul_comm m16 (poly8Coeff ps m) z, gf8Mul_assoc]
      rw [hshift, foldl_xor_scale_left, poly8Eval_eq_range_sum m16 ps M hlen z]

private def poly8RootProd (m16 : BitVec 16) : List (BitVec 8) → Poly8
  | [] => [1#8]
  | r :: rs => poly8Mul m16 [r, 1#8] (poly8RootProd m16 rs)

private theorem poly8RootProd_length (m16 : BitVec 16) (roots : List (BitVec 8)) :
    (poly8RootProd m16 roots).length = roots.length + 1 := by
  have hadd_len : ∀ (u v : Poly8), (poly8Add u v).length = max u.length v.length := by
    intro u
    induction u with
    | nil => intro v; simp [poly8Add]
    | cons a us ih =>
      intro v
      cases v with
      | nil => simp [poly8Add]
      | cons b vs => simp only [poly8Add, List.length_cons, ih vs]; omega
  induction roots with
  | nil => rfl
  | cons r rs ih =>
    simp only [poly8RootProd, poly8Mul, poly8Scale, List.length_map, List.length_cons,
               List.length_nil, hadd_len, ih]
    omega

private theorem poly8RootProd_eval_zero_iff {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (roots : List (BitVec 8)) (z : BitVec 8) :
    poly8Eval m16 (poly8RootProd m16 roots) z = 0#8 ↔ z ∈ roots := by
  have hmem := validRSModulus_mem hm
  induction roots with
  | nil =>
    simp [poly8RootProd, poly8Eval, gf8Mul_zero_right]
  | cons r rs ih =>
    simp only [poly8RootProd, poly8Eval_mul, gf8Mul_eq_zero_iff hmem, List.mem_cons]
    have hlin : (poly8Eval m16 [r, 1#8] z = 0#8) ↔ z = r := by
      simp only [poly8Eval, gf8Mul_zero_right, BitVec.xor_zero, gf8Mul_one_right]
      constructor
      · intro h0
        calc
          z = 0#8 ^^^ z := by simp
          _ = (r ^^^ z) ^^^ z := by rw [← h0]
          _ = r := by rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
      · rintro rfl; exact BitVec.xor_self
    rw [hlin]
    exact or_congr_right ih

/-- Exact constructive root division over `Poly8`: if `P(X^{-1}) = 0` (`X != 0`) and
    `P.length <= m + 1`, then `P` factors in `Poly8` as `[1, X] * Q` with `Q.length <= m`. -/
private theorem poly8_factor_reciprocal_root {m16 : BitVec 16} (hm : ValidRSModulus m16)
    (X : BitVec 8) (hX : X ≠ 0#8) :
    ∀ (m : Nat) (P : Poly8),
      P.length ≤ m + 1 →
      poly8Eval m16 P (gf8Inv m16 X) = 0#8 →
      ∃ Q : Poly8,
        Q.length ≤ m ∧
        (∀ idx, poly8Coeff P idx = poly8Coeff (poly8Mul m16 [1#8, X] Q) idx)
  | 0, [], _, _ =>
      ⟨[], Nat.le_refl 0, fun idx => by simp [poly8Coeff_nil, poly8Coeff_mul_nil_right]⟩
  | 0, [a], _, hev => by
      simp only [poly8Eval, gf8Mul_zero_right, BitVec.xor_zero] at hev
      subst hev
      refine ⟨[], Nat.le_refl 0, fun idx => ?_⟩
      rw [poly8Coeff_mul_nil_right]
      cases idx <;> simp [poly8Coeff_cons_zero, poly8Coeff_cons_succ, poly8Coeff_nil]
  | 0, _ :: _ :: _, hlen, _ => by simp at hlen
  | m + 1, [], _, _ =>
      ⟨[], Nat.zero_le _, fun idx => by simp [poly8Coeff_nil, poly8Coeff_mul_nil_right]⟩
  | m + 1, a :: ps, hlen, hev => by
      simp only [List.length_cons, Nat.add_le_add_iff_right] at hlen
      have hinv : gf8Mul m16 X (gf8Inv m16 X) = 1#8 :=
        gf8_inv_valid_of_mem (validRSModulus_mem hm) X hX
      let ps' := poly8Add ps [gf8Mul m16 a X]
      have hps'Len : ps'.length ≤ m + 1 :=
        poly8Add_length_le ps [gf8Mul m16 a X] hlen (by simp)
      have hps'Ev : poly8Eval m16 ps' (gf8Inv m16 X) = 0#8 := by
        simp only [poly8Eval] at hev
        have hmulX : gf8Mul m16 X (a ^^^ gf8Mul m16 (gf8Inv m16 X) (poly8Eval m16 ps (gf8Inv m16 X))) = 0#8 := by
          rw [hev, gf8Mul_zero_right]
        rw [gf8Mul_xor_right, ← gf8Mul_assoc, hinv, gf8Mul_one_left, gf8Mul_comm m16 X a] at hmulX
        dsimp only [ps']
        rw [poly8Eval_add]
        simp only [poly8Eval, gf8Mul_zero_right, BitVec.xor_zero]
        rw [BitVec.xor_comm]
        exact hmulX
      rcases poly8_factor_reciprocal_root hm X hX m ps' hps'Len hps'Ev with ⟨qs, hqsLen, hqsEq⟩
      refine ⟨a :: qs, by simp [hqsLen], ?_⟩
      intro idx
      cases idx with
      | zero =>
        rw [(poly8Coeff_mul_cons_right m16 [1#8, X] a qs).1]
        simp [poly8Coeff_cons_zero, gf8Mul_one_right]
      | succ t =>
        rw [poly8Coeff_cons_succ, (poly8Coeff_mul_cons_right m16 [1#8, X] a qs).2 t, ← hqsEq t]
        dsimp only [ps']
        rw [poly8Coeff_add]
        cases t with
        | zero =>
          simp only [poly8Coeff_cons_succ, poly8Coeff_cons_zero, gf8Mul_comm m16 a X]
          rw [BitVec.xor_comm (poly8Coeff ps 0), ← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor]
        | succ s =>
          simp [poly8Coeff_cons_succ, poly8Coeff_nil, gf8Mul_zero_right]

private theorem rsLocatorPoly_coeff_zero (m16 : BitVec 16) (n prim : Nat) (L : List Nat) :
    poly8Coeff (rsLocatorPoly m16 n prim L) 0 = 1#8 := by
  induction L with
  | nil => rfl
  | cons u us ih =>
    simp only [rsLocatorPoly]
    rw [poly8Coeff_mul_comm, (poly8Coeff_mul_cons_right m16 _ 1#8 _).1, ih, gf8Mul_one_left]

private theorem rsLocatorPoly_lead_nonzero
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (L : List Nat) (hbounds : ∀ u ∈ L, u < n) :
    poly8Coeff (rsLocatorPoly m16 n prim L) L.length ≠ 0#8 := by
  have hmem := validRSModulus_mem hv.1
  induction L with
  | nil => simp [rsLocatorPoly, poly8Coeff_cons_zero]
  | cons u us ih =>
    simp only [rsLocatorPoly, List.length_cons]
    rw [poly8Coeff_mul_comm,
        (poly8Coeff_mul_cons_right m16 (rsLocatorPoly m16 n prim us) 1#8 [rsWireLoc m16 n prim u]).2 us.length,
        poly8Coeff_high_zero (rsLocatorPoly m16 n prim us) (us.length + 1)
          (by rw [rsLocatorPoly_length]; exact Nat.le_refl _),
        gf8Mul_zero_right, BitVec.zero_xor,
        poly8Coeff_mul_comm m16 (rsLocatorPoly m16 n prim us) [rsWireLoc m16 n prim u] us.length,
        poly8Mul_singleton_left_coeff, poly8Coeff_scale]
    have hxu : rsWireLoc m16 n prim u ≠ 0#8 :=
      (rs_roots_distinct hv).1 u (hbounds u List.mem_cons_self)
    have hus := ih (fun v hvIn => hbounds v (List.mem_cons_of_mem u hvIn))
    intro h0
    rcases (gf8Mul_eq_zero_iff hmem _ _).mp h0 with hx0 | hq0
    · exact hxu hx0
    · exact hus hq0

private theorem poly8_eq_of_length_and_coeff (P Q : Poly8)
    (hlen : P.length = Q.length)
    (hcoeff : ∀ idx, poly8Coeff P idx = poly8Coeff Q idx) :
    P = Q := by
  apply List.ext_getElem hlen
  intro idx h1 h2
  have hc := hcoeff idx
  unfold poly8Coeff at hc
  rw [List.getD_eq_getElem?_getD, List.getD_eq_getElem?_getD,
      List.getElem?_eq_getElem h1, List.getElem?_eq_getElem h2] at hc
  exact hc

private theorem rsUnknownErrorSum_eq_errLocs_fold
    {m16 : BitVec 16} (n fcr prim : Nat)
    (err : List (BitVec 8)) (erasures errLocs : List Nat)
    (hnodup : errLocs.Nodup)
    (herrSub : ∀ u ∈ errLocs, u < n ∧ u ∉ erasures)
    (herrSupp : ∀ j, j < n → j ∉ erasures → err.getD j 0#8 ≠ 0#8 → j ∈ errLocs)
    (i : Nat) :
    let e := erasures.length
    let gamma := rsLocatorPoly m16 n prim erasures
    rsUnknownErrorSum m16 n fcr prim err erasures i =
      errLocs.foldl
        (fun acc u =>
          let xu := rsWireLoc m16 n prim u
          let wu := gf8Mul m16 (err.getD u 0#8)
                      (gf8Mul m16 (gf8Pow m16 xu (fcr + e)) (poly8Eval m16 gamma (gf8Inv m16 xu)))
          acc ^^^ gf8Mul m16 wu (gf8Pow m16 xu i))
        0#8 := by
  dsimp only
  let e := erasures.length
  let gamma := rsLocatorPoly m16 n prim erasures
  let f := fun (u : Nat) =>
    let xu := rsWireLoc m16 n prim u
    let wu := gf8Mul m16 (err.getD u 0#8)
                (gf8Mul m16 (gf8Pow m16 xu (fcr + e)) (poly8Eval m16 gamma (gf8Inv m16 xu)))
    gf8Mul m16 wu (gf8Pow m16 xu i)
  unfold rsUnknownErrorSum
  dsimp only
  -- Rewrite range fold into filtered fold over `errLocs`
  have hRangeEq :
      (List.range n).foldl
        (fun acc j =>
          if decide (j ∈ erasures) then acc
          else
            acc ^^^ gf8Mul m16 (err.getD j 0#8)
              (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + e + i))
                          (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim j)))))
        0#8 =
      (List.range n).foldl (fun acc j => acc ^^^ (if decide (j ∈ errLocs) then f j else 0#8)) 0#8 := by
    have hgen : ∀ xs : List Nat, (∀ j ∈ xs, j < n) →
        xs.foldl
          (fun acc j =>
            if decide (j ∈ erasures) then acc
            else
              acc ^^^ gf8Mul m16 (err.getD j 0#8)
                (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + e + i))
                            (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim j)))))
          0#8 =
        xs.foldl (fun acc j => acc ^^^ (if decide (j ∈ errLocs) then f j else 0#8)) 0#8 := by
      intro xs
      induction xs with
      | nil => intro _; rfl
      | cons j rest ih =>
        intro hlt
        have hjLt : j < n := hlt j List.mem_cons_self
        have hrest := ih (fun y hy => hlt y (List.mem_cons_of_mem j hy))
        simp only [List.foldl_cons, BitVec.zero_xor]
        by_cases hjEr : j ∈ erasures
        · have hjNotLoc : j ∉ errLocs := fun hIn => (herrSub j hIn).2 hjEr
          simp only [hjEr, decide_true, ↓reduceIte, hjNotLoc, decide_false, Bool.false_eq_true]
          exact hrest
        · simp only [hjEr, decide_false, Bool.false_eq_true, ↓reduceIte]
          let termJ := gf8Mul m16 (err.getD j 0#8)
            (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim j) (fcr + e + i))
                        (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim j))))
          have htermEq : termJ = if decide (j ∈ errLocs) then f j else 0#8 := by
            by_cases hjLoc : j ∈ errLocs
            · simp only [hjLoc, decide_true, ↓reduceIte]
              dsimp only [termJ, f]
              let xj := rsWireLoc m16 n prim j
              rw [gf8Pow_add m16 xj (fcr + e) i]
              rw [gf8Mul_assoc m16 (err.getD j 0#8),
                  gf8Mul_assoc m16 (gf8Pow m16 xj (fcr + e)) (gf8Pow m16 xj i),
                  gf8Mul_comm m16 (gf8Pow m16 xj i) (poly8Eval m16 gamma (gf8Inv m16 xj)),
                  ← gf8Mul_assoc m16 (gf8Pow m16 xj (fcr + e)),
                  ← gf8Mul_assoc m16 (err.getD j 0#8)]
            · simp only [hjLoc, decide_false, Bool.false_eq_true, ↓reduceIte]
              have herr0 : err.getD j 0#8 = 0#8 := by
                by_cases hnz : err.getD j 0#8 = 0#8
                · exact hnz
                · exact False.elim (hjLoc (herrSupp j hjLt hjEr hnz))
              dsimp only [termJ]
              rw [herr0, gf8Mul_zero_left]
          -- Pull head out via `foldl_xor_init` on RHS and LHS!
          have hlhsInit : ∀ (ys : List Nat) (init : BitVec 8),
              ys.foldl
                (fun acc u =>
                  if decide (u ∈ erasures) then acc
                  else
                    acc ^^^ gf8Mul m16 (err.getD u 0#8)
                      (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim u) (fcr + e + i))
                                  (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim u)))))
                init =
              init ^^^
                ys.foldl
                  (fun acc u =>
                    if decide (u ∈ erasures) then acc
                    else
                      acc ^^^ gf8Mul m16 (err.getD u 0#8)
                        (gf8Mul m16 (gf8Pow m16 (rsWireLoc m16 n prim u) (fcr + e + i))
                                    (poly8Eval m16 gamma (gf8Inv m16 (rsWireLoc m16 n prim u)))))
                  0#8 := by
            intro ys
            induction ys with
            | nil => intro init; simp
            | cons u ur ihu =>
              intro init
              simp only [List.foldl_cons]
              by_cases huEr : u ∈ erasures
              · simp only [huEr, decide_true, ↓reduceIte]
                exact ihu init
              · simp only [huEr, decide_false, Bool.false_eq_true, ↓reduceIte]
                rw [ihu (init ^^^ _), ihu (0#8 ^^^ _), BitVec.zero_xor, BitVec.xor_assoc]
          rw [hlhsInit rest termJ,
              foldl_xor_init (fun u => if decide (u ∈ errLocs) then f u else 0#8) rest _,
              htermEq, hrest]
    exact hgen (List.range n) (fun j hj => List.mem_range.mp hj)
  rw [hRangeEq]
  -- Now match `(List.range n)` restricted to `errLocs` with `errLocs.foldl` (both Nodup!)
  have hFilterEq :
      (List.range n).foldl (fun acc j => acc ^^^ (if decide (j ∈ errLocs) then f j else 0#8)) 0#8 =
        ((List.range n).filter (fun j => decide (j ∈ errLocs))).foldl (fun acc j => acc ^^^ f j) 0#8 := by
    have hgen : ∀ xs : List Nat,
        xs.foldl (fun acc j => acc ^^^ (if decide (j ∈ errLocs) then f j else 0#8)) 0#8 =
          (xs.filter (fun j => decide (j ∈ errLocs))).foldl (fun acc j => acc ^^^ f j) 0#8 := by
      intro xs
      induction xs with
      | nil => rfl
      | cons x rest ih =>
        simp only [List.foldl_cons, BitVec.zero_xor, List.filter_cons]
        by_cases hx : x ∈ errLocs
        · simp only [hx, decide_true, ↓reduceIte, List.foldl_cons, BitVec.zero_xor]
          rw [foldl_xor_init _ rest (f x), foldl_xor_init f _ (f x), ih]
        · simp only [hx, decide_false, Bool.false_eq_true, ↓reduceIte]
          exact ih
    exact hgen (List.range n)
  rw [hFilterEq]
  have hPermXor : ∀ (as bs : List Nat),
      as.Nodup → bs.Nodup → (∀ x, x ∈ as ↔ x ∈ bs) →
      as.foldl (fun acc u => acc ^^^ f u) 0#8 = bs.foldl (fun acc u => acc ^^^ f u) 0#8 := by
    intro as
    induction as with
    | nil =>
      intro bs _ _ hiff
      cases bs with
      | nil => rfl
      | cons b _ => cases (hiff b).mpr List.mem_cons_self
    | cons a rest ih =>
      intro bs hndA hndB hiff
      rcases List.nodup_cons.mp hndA with ⟨haNotIn, hndRest⟩
      have haInB : a ∈ bs := (hiff a).mp List.mem_cons_self
      have hErase : ∀ (ys : List Nat), ys.Nodup → a ∈ ys →
          ys.foldl (fun acc u => acc ^^^ f u) 0#8 =
            f a ^^^ (ys.erase a).foldl (fun acc u => acc ^^^ f u) 0#8 := by
        intro ys
        induction ys with
        | nil => intro _ hm; cases hm
        | cons y yr ihy =>
          intro hndY hmY
          rcases List.nodup_cons.mp hndY with ⟨_, hndYr⟩
          by_cases hya : y == a
          · have heq : y = a := beq_iff_eq.mp hya
            subst heq
            simp only [List.foldl_cons, BitVec.zero_xor, List.erase_cons_head]
            exact foldl_xor_init f yr (f y)
          · have hne : y ≠ a := fun h => hya (beq_iff_eq.mpr h)
            have haYr : a ∈ yr := by
              rcases List.mem_cons.mp hmY with rfl | hin
              · exact False.elim (hne rfl)
              · exact hin
            simp only [List.foldl_cons, BitVec.zero_xor]
            rw [List.erase_cons_tail hya, List.foldl_cons, BitVec.zero_xor,
                foldl_xor_init f yr (f y), foldl_xor_init f (yr.erase a) (f y),
                ihy hndYr haYr]
            rw [← BitVec.xor_assoc, BitVec.xor_comm (f y) (f a), BitVec.xor_assoc]
      simp only [List.foldl_cons, BitVec.zero_xor]
      rw [foldl_xor_init f rest (f a), hErase bs hndB haInB]
      congr 1
      apply ih (bs.erase a) hndRest (hndB.erase a)
      intro x
      constructor
      · intro hxRest
        have hxa : x ≠ a := fun h => haNotIn (h ▸ hxRest)
        exact (List.mem_erase_of_ne hxa).mpr ((hiff x).mp (List.mem_cons_of_mem a hxRest))
      · intro hxEr
        have hxa : x ≠ a := fun h => hndB.not_mem_erase (h ▸ hxEr)
        rcases List.mem_cons.mp ((hiff x).mpr (List.mem_of_mem_erase hxEr)) with rfl | hIn
        · exact False.elim (hxa rfl)
        · exact hIn
  apply hPermXor _ errLocs ((List.nodup_range).filter _) hnodup
  intro x
  simp only [List.mem_filter, List.mem_range, decide_eq_true_eq]
  exact ⟨fun h => h.2, fun hx => ⟨(herrSub x hx).1, hx⟩⟩

/-- Theorem 14 (`bm_locator_exact`):
    With at least `2 * t` modified syndrome samples (`2 * t + e <= n - k`, where `t = |errLocs|`
    is the exact duplicate-free set of nonzero unknown error coordinates outside `erasures`),
    normalized Berlekamp-Massey returns exact span `bm.L = t` and exact monic unknown-error
    locator polynomial `bm.C = \prod_{u \in errLocs} (1 + X_u z)`. -/
theorem bm_locator_exact
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (cw err : List (BitVec 8))
    (hcw_len : cw.length = n)
    (herr_len : err.length = n)
    (hcw_syn : ∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8)
    (erasures : List Nat)
    (her_bounds : ∀ u ∈ erasures, u < n)
    (errLocs : List Nat)
    (herr_nodup : errLocs.Nodup)
    (herr_valid : ∀ u ∈ errLocs, u < n ∧ u ∉ erasures ∧ err.getD u 0#8 ≠ 0#8)
    (herr_complete : ∀ j, j < n → j ∉ erasures → err.getD j 0#8 ≠ 0#8 → j ∈ errLocs)
    (hradius : 2 * errLocs.length + erasures.length ≤ n - k) :
    let r := n - k
    let y := List.zipWith (· ^^^ ·) cw err
    let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
    let bm := rsBmRun m16 modSyn
    bm.L = errLocs.length ∧
    bm.C = rsLocatorPoly m16 n prim errLocs := by
  dsimp only
  let r := n - k
  let e := erasures.length
  let t := errLocs.length
  let y := List.zipWith (· ^^^ ·) cw err
  let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
  let bm := rsBmRun m16 modSyn
  let gamma := rsLocatorPoly m16 n prim erasures
  let sigTrue := rsLocatorPoly m16 n prim errLocs
  have hm : ValidRSModulus m16 := hv.1
  have hmem := validRSModulus_mem hm
  have he_le : e ≤ r := by omega
  rcases rs_modified_syndromes hv cw err hcw_len herr_len hcw_syn erasures he_le with
    ⟨hmod_len, hmod_val⟩
  let wCoeff := fun (u : Nat) =>
    let xu := rsWireLoc m16 n prim u
    gf8Mul m16 (err.getD u 0#8)
      (gf8Mul m16 (gf8Pow m16 xu (fcr + e)) (poly8Eval m16 gamma (gf8Inv m16 xu)))
  have hmod_formula : ∀ idx, idx < r - e →
      modSyn.getD idx 0#8 =
        errLocs.foldl (fun acc u => acc ^^^ gf8Mul m16 (wCoeff u) (gf8Pow m16 (rsWireLoc m16 n prim u) idx)) 0#8 := by
    intro idx hidx
    rw [hmod_val idx hidx]
    exact rsUnknownErrorSum_eq_errLocs_fold n fcr prim err erasures errLocs herr_nodup
      (fun u hu => ⟨(herr_valid u hu).1, (herr_valid u hu).2.1⟩) herr_complete idx
  -- Key discrepancy identity for ANY `(C, L)` with `C.length <= L + 1` and `L <= i < r - e`:
  have hDiscEval : ∀ (C : Poly8) (L i : Nat),
      C.length ≤ L + 1 → L ≤ i → i < r - e →
      rsBmDiscrepancy m16 C L modSyn i =
        errLocs.foldl
          (fun acc u =>
            let xu := rsWireLoc m16 n prim u
            acc ^^^ gf8Mul m16 (gf8Mul m16 (wCoeff u) (gf8Pow m16 xu i))
                               (poly8Eval m16 C (gf8Inv m16 xu)))
          0#8 := by
    intro C L i hCLen hLi hiLt
    unfold rsBmDiscrepancy
    have hexp :
        (List.range (L + 1)).foldl
          (fun acc j => acc ^^^ gf8Mul m16 (poly8Coeff C j) (modSyn.getD (i - j) 0#8))
          0#8 =
        (List.range (L + 1)).foldl
          (fun acc j =>
            acc ^^^ errLocs.foldl
              (fun a u =>
                a ^^^ gf8Mul m16 (poly8Coeff C j)
                        (gf8Mul m16 (wCoeff u) (gf8Pow m16 (rsWireLoc m16 n prim u) (i - j))))
              0#8)
          0#8 := by
      apply foldl_xor_congr
      intro j hj
      have hjLe : j ≤ L := by have := List.mem_range.mp hj; omega
      rw [hmod_formula (i - j) (by omega), ← foldl_xor_scale_left]
    rw [hexp, foldl_xor_swap]
    apply foldl_xor_congr
    intro u hu
    let xu := rsWireLoc m16 n prim u
    have hxuNz : xu ≠ 0#8 := (rs_roots_distinct hv).1 u (herr_valid u hu).1
    have hinvXu : gf8Mul m16 xu (gf8Inv m16 xu) = 1#8 :=
      gf8_inv_valid_of_mem hmem xu hxuNz
    have hpowSplit : ∀ j ≤ L,
        gf8Pow m16 xu i = gf8Mul m16 (gf8Pow m16 xu (i - j)) (gf8Pow m16 xu j) := by
      intro j hjLe
      have hadd : (i - j) + j = i := by omega
      rw [← gf8Pow_add, hadd]
    have hpowInv : ∀ j : Nat, gf8Mul m16 (gf8Pow m16 xu j) (gf8Pow m16 (gf8Inv m16 xu) j) = 1#8 := by
      intro j
      induction j with
      | zero => simp [gf8Pow, gf8Mul_one_left]
      | succ s ih =>
        simp only [gf8Pow]
        calc
          gf8Mul m16 (gf8Mul m16 xu (gf8Pow m16 xu s))
                     (gf8Mul m16 (gf8Inv m16 xu) (gf8Pow m16 (gf8Inv m16 xu) s))
              = gf8Mul m16 (gf8Mul m16 xu (gf8Inv m16 xu))
                           (gf8Mul m16 (gf8Pow m16 xu s) (gf8Pow m16 (gf8Inv m16 xu) s)) := by
                rw [gf8Mul_assoc, ← gf8Mul_assoc m16 (gf8Pow m16 xu s),
                    gf8Mul_comm m16 (gf8Pow m16 xu s) (gf8Inv m16 xu),
                    gf8Mul_assoc m16 (gf8Inv m16 xu), ← gf8Mul_assoc m16 xu]
          _ = 1#8 := by rw [hinvXu, ih, gf8Mul_one_left]
    have hpowMinus : ∀ j ≤ L,
        gf8Pow m16 xu (i - j) = gf8Mul m16 (gf8Pow m16 xu i) (gf8Pow m16 (gf8Inv m16 xu) j) := by
      intro j hjLe
      calc
        gf8Pow m16 xu (i - j)
            = gf8Mul m16 (gf8Pow m16 xu (i - j)) 1#8 := (gf8Mul_one_right _ _).symm
        _ = gf8Mul m16 (gf8Pow m16 xu (i - j))
              (gf8Mul m16 (gf8Pow m16 xu j) (gf8Pow m16 (gf8Inv m16 xu) j)) := by rw [hpowInv j]
        _ = gf8Mul m16 (gf8Mul m16 (gf8Pow m16 xu (i - j)) (gf8Pow m16 xu j))
              (gf8Pow m16 (gf8Inv m16 xu) j) := (gf8Mul_assoc _ _ _ _).symm
        _ = gf8Mul m16 (gf8Pow m16 xu i) (gf8Pow m16 (gf8Inv m16 xu) j) := by rw [← hpowSplit j hjLe]
    have htermRewrite : ∀ j ∈ List.range (L + 1),
        gf8Mul m16 (poly8Coeff C j) (gf8Mul m16 (wCoeff u) (gf8Pow m16 xu (i - j))) =
          gf8Mul m16 (gf8Mul m16 (wCoeff u) (gf8Pow m16 xu i))
                     (gf8Mul m16 (poly8Coeff C j) (gf8Pow m16 (gf8Inv m16 xu) j)) := by
      intro j hj
      have hjLe : j ≤ L := by have := List.mem_range.mp hj; omega
      rw [hpowMinus j hjLe]
      -- `(C_j) * (w_u * (x_u^i * x_u^{-j})) = (w_u * x_u^i) * (C_j * x_u^{-j})`
      rw [← gf8Mul_assoc m16 (wCoeff u), gf8Mul_comm m16 (poly8Coeff C j),
          gf8Mul_assoc m16 (gf8Mul m16 (wCoeff u) (gf8Pow m16 xu i)),
          gf8Mul_comm m16 _ (poly8Coeff C j)]
    rw [foldl_xor_congr _ _ _ htermRewrite, foldl_xor_scale_left,
        poly8Eval_eq_range_sum m16 C (L + 1) hCLen (gf8Inv m16 xu)]
  -- Step 1: `(sigTrue, t)` generates `modSyn` across all `modSyn.length = r - e` samples
  have hTrueGen : RsLfsrGenerates m16 modSyn modSyn.length sigTrue t := by
    refine ⟨rsLocatorPoly_coeff_zero m16 n prim errLocs, ?_, ?_⟩
    · rw [rsLocatorPoly_length]; exact Nat.le_refl _
    · intro i hti hiLt
      rw [hmod_len] at hiLt
      rw [hDiscEval sigTrue t i (by rw [rsLocatorPoly_length]; exact Nat.le_refl _) hti hiLt]
      apply foldl_xor_zero
      intro u hu
      rw [rsLocatorPoly_eval_zero_of_mem hm n prim errLocs hu, gf8Mul_zero_right]
  -- By Theorem 12 (`bm_prefix_minimal`), `bm.L <= t` and `bm` generates `modSyn`!
  have hBmSpec := bm_prefix_minimal hm modSyn modSyn.length
  have hBmLeT : bm.L ≤ t := hBmSpec.2.2.2 sigTrue t hTrueGen
  have hBmGen : RsLfsrGenerates m16 modSyn (r - e) bm.C bm.L := by
    have h := hBmSpec.2.2.1
    rw [hmod_len] at h
    dsimp only [r, e, bm, rsBmRun]
    rw [hmod_len]
    exact h
  -- Step 2: Lagrange interpolation proves `bm.C` vanishes at `X_u^{-1}` for EVERY `u \in errLocs`!
  have hBmVanishes : ∀ u ∈ errLocs,
      poly8Eval m16 bm.C (gf8Inv m16 (rsWireLoc m16 n prim u)) = 0#8 := by
    intro u hu
    have htPos : 1 ≤ t := List.length_pos_of_mem hu
    let rootsU := (errLocs.erase u).map (rsWireLoc m16 n prim)
    let Ru := poly8RootProd m16 rootsU
    have hRuLen : Ru.length = t := by
      dsimp only [Ru, rootsU]
      rw [poly8RootProd_length, List.length_map]
      have her := List.length_erase_of_mem hu
      omega
    -- Weighted sum of `bm` discrepancies over `m = 0 .. t - 1` is `0`!
    have hLagrange0 :
        (List.range t).foldl
          (fun acc m => acc ^^^ gf8Mul m16 (poly8Coeff Ru m) (rsBmDiscrepancy m16 bm.C bm.L modSyn (bm.L + m)))
          0#8 = 0#8 := by
      apply foldl_xor_zero
      intro m hmRange
      have hmLt : m < t := List.mem_range.mp hmRange
      rw [hBmGen.2.2 (bm.L + m) (by omega) (by omega), gf8Mul_zero_right]
    -- Expand `rsBmDiscrepancy` inside `hLagrange0` and swap `m` and `v \in errLocs`!
    have hLagrangeExpand :
        (List.range t).foldl
          (fun acc m => acc ^^^ gf8Mul m16 (poly8Coeff Ru m) (rsBmDiscrepancy m16 bm.C bm.L modSyn (bm.L + m)))
          0#8 =
        errLocs.foldl
          (fun acc v =>
            let xv := rsWireLoc m16 n prim v
            acc ^^^ gf8Mul m16
                      (gf8Mul m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv bm.L))
                                  (poly8Eval m16 bm.C (gf8Inv m16 xv)))
                      (poly8Eval m16 Ru xv))
          0#8 := by
      have h1 :
          (List.range t).foldl
            (fun acc m => acc ^^^ gf8Mul m16 (poly8Coeff Ru m) (rsBmDiscrepancy m16 bm.C bm.L modSyn (bm.L + m)))
            0#8 =
          (List.range t).foldl
            (fun acc m =>
              acc ^^^ errLocs.foldl
                (fun a v =>
                  let xv := rsWireLoc m16 n prim v
                  a ^^^ gf8Mul m16 (poly8Coeff Ru m)
                          (gf8Mul m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv (bm.L + m)))
                                      (poly8Eval m16 bm.C (gf8Inv m16 xv))))
                0#8)
            0#8 := by
        apply foldl_xor_congr
        intro m hmR
        have hmLt : m < t := List.mem_range.mp hmR
        rw [hDiscEval bm.C bm.L (bm.L + m) hBmGen.2.1 (by omega) (by omega),
            ← foldl_xor_scale_left]
      rw [h1, foldl_xor_swap]
      apply foldl_xor_congr
      intro v _
      let xv := rsWireLoc m16 n prim v
      let cv := gf8Mul m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv bm.L))
                           (poly8Eval m16 bm.C (gf8Inv m16 xv))
      have htermV : ∀ m ∈ List.range t,
          gf8Mul m16 (poly8Coeff Ru m)
            (gf8Mul m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv (bm.L + m)))
                        (poly8Eval m16 bm.C (gf8Inv m16 xv))) =
          gf8Mul m16 cv (gf8Mul m16 (poly8Coeff Ru m) (gf8Pow m16 xv m)) := by
        intro m _
        dsimp only [cv]
        rw [gf8Pow_add m16 xv bm.L m]
        -- `(Ru_m) * ((w_v * (xv^L * xv^m)) * C(xv^{-1})) = ((w_v * xv^L) * C(xv^{-1})) * (Ru_m * xv^m)`
        rw [← gf8Mul_assoc m16 (wCoeff v) (gf8Pow m16 xv bm.L) (gf8Pow m16 xv m),
            gf8Mul_assoc m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv bm.L)) (gf8Pow m16 xv m),
            gf8Mul_comm m16 (gf8Pow m16 xv m) (poly8Eval m16 bm.C (gf8Inv m16 xv)),
            ← gf8Mul_assoc m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv bm.L)),
            ← gf8Mul_assoc m16 (poly8Coeff Ru m),
            gf8Mul_comm m16 (poly8Coeff Ru m),
            gf8Mul_assoc]
      rw [foldl_xor_congr _ _ _ htermV, foldl_xor_scale_left,
          poly8Eval_eq_range_sum m16 Ru t (by rw [hRuLen]; exact Nat.le_refl t) xv]
    -- Every `v != u` in `errLocs` has `Ru(xv) = 0`, leaving ONLY the `u` term!
    have hSingleTerm :
        errLocs.foldl
          (fun acc v =>
            let xv := rsWireLoc m16 n prim v
            acc ^^^ gf8Mul m16
                      (gf8Mul m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv bm.L))
                                  (poly8Eval m16 bm.C (gf8Inv m16 xv)))
                      (poly8Eval m16 Ru xv))
          0#8 =
        let xu := rsWireLoc m16 n prim u
        gf8Mul m16
          (gf8Mul m16 (gf8Mul m16 (wCoeff u) (gf8Pow m16 xu bm.L))
                      (poly8Eval m16 bm.C (gf8Inv m16 xu)))
          (poly8Eval m16 Ru xu) := by
      have hCollapse : ∀ (xs : List Nat), xs.Nodup →
          (∀ v ∈ xs, v ≠ u → poly8Eval m16 Ru (rsWireLoc m16 n prim v) = 0#8) →
          xs.foldl
            (fun acc v =>
              let xv := rsWireLoc m16 n prim v
              acc ^^^ gf8Mul m16
                        (gf8Mul m16 (gf8Mul m16 (wCoeff v) (gf8Pow m16 xv bm.L))
                                    (poly8Eval m16 bm.C (gf8Inv m16 xv)))
                        (poly8Eval m16 Ru xv))
            0#8 =
          (if decide (u ∈ xs) then
            let xu := rsWireLoc m16 n prim u
            gf8Mul m16
              (gf8Mul m16 (gf8Mul m16 (wCoeff u) (gf8Pow m16 xu bm.L))
                          (poly8Eval m16 bm.C (gf8Inv m16 xu)))
              (poly8Eval m16 Ru xu)
           else 0#8) := by
        intro xs
        induction xs with
        | nil => intros; simp
        | cons x rest ih =>
          intro hnd hzeroOther
          rcases List.nodup_cons.mp hnd with ⟨hxNotIn, hndRest⟩
          simp only [List.foldl_cons, BitVec.zero_xor]
          rw [foldl_xor_init _ rest _,
              ih hndRest (fun v hv hne => hzeroOther v (List.mem_cons_of_mem x hv) hne)]
          by_cases hxu : x = u
          · subst hxu
            simp [hxNotIn]
          · have hux : u ≠ x := Ne.symm hxu
            rw [hzeroOther x List.mem_cons_self hxu, gf8Mul_zero_right, BitVec.zero_xor]
            simp [List.mem_cons, hux]
      have hOther0 : ∀ v ∈ errLocs, v ≠ u → poly8Eval m16 Ru (rsWireLoc m16 n prim v) = 0#8 := by
        intro v hv hne
        have hvEr : v ∈ errLocs.erase u := (List.mem_erase_of_ne hne).mpr hv
        have hxvIn : rsWireLoc m16 n prim v ∈ rootsU :=
          List.mem_map_of_mem (f := rsWireLoc m16 n prim) hvEr
        exact (poly8RootProd_eval_zero_iff hm rootsU _).mpr hxvIn
      rw [hCollapse errLocs herr_nodup hOther0]
      simp [hu]
    rw [hLagrangeExpand, hSingleTerm] at hLagrange0
    dsimp only at hLagrange0
    let xu := rsWireLoc m16 n prim u
    have huLt : u < n := (herr_valid u hu).1
    have hxuNz : xu ≠ 0#8 := (rs_roots_distinct hv).1 u huLt
    have hRuNz : poly8Eval m16 Ru xu ≠ 0#8 := by
      intro h0
      have hIn := (poly8RootProd_eval_zero_iff hm rootsU xu).mp h0
      rcases List.mem_map.mp hIn with ⟨v, hvEr, hxvEq⟩
      have hvIn : v ∈ errLocs := List.mem_of_mem_erase hvEr
      have hvNeU : v ≠ u := fun h => (List.Nodup.not_mem_erase herr_nodup) (h ▸ hvEr)
      exact (rs_roots_distinct hv).2.1 v (herr_valid v hvIn).1 u huLt hvNeU hxvEq
    have hwNz : wCoeff u ≠ 0#8 := by
      dsimp only [wCoeff]
      have hduNz : err.getD u 0#8 ≠ 0#8 := (herr_valid u hu).2.2
      have hpowNz : gf8Pow m16 xu (fcr + e) ≠ 0#8 := gf8Pow_nonzero hm xu hxuNz _
      have hgamNz : poly8Eval m16 gamma (gf8Inv m16 xu) ≠ 0#8 := by
        intro h0
        exact (herr_valid u hu).2.1
          ((rsLocatorPoly_eval_eq_zero_iff hv erasures her_bounds huLt).mp h0)
      intro h0
      rcases (gf8Mul_eq_zero_iff hmem _ _).mp h0 with h1 | h2
      · exact hduNz h1
      · rcases (gf8Mul_eq_zero_iff hmem _ _).mp h2 with h3 | h4
        · exact hpowNz h3
        · exact hgamNz h4
    have hpowLNz : gf8Pow m16 xu bm.L ≠ 0#8 := gf8Pow_nonzero hm xu hxuNz bm.L
    rcases (gf8Mul_eq_zero_iff hmem _ _).mp hLagrange0 with hLeft0 | hRu0
    · rcases (gf8Mul_eq_zero_iff hmem _ _).mp hLeft0 with hW0 | hC0
      · rcases (gf8Mul_eq_zero_iff hmem _ _).mp hW0 with hw0 | hp0
        · exact False.elim (hwNz hw0)
        · exact False.elim (hpowLNz hp0)
      · exact hC0
    · exact False.elim (hRuNz hRu0)
  -- Step 3: Iterated root division across `errLocs` forces `bm.L = t` and `bm.C = sigTrue`!
  have hFactorAll :
      ∀ (locs : List Nat), locs.Nodup → (∀ u ∈ locs, u < n) →
      ∀ (C : Poly8) (L : Nat),
        C.length ≤ L + 1 →
        L ≤ locs.length →
        poly8Coeff C 0 = 1#8 →
        (∀ u ∈ locs, poly8Eval m16 C (gf8Inv m16 (rsWireLoc m16 n prim u)) = 0#8) →
        L = locs.length ∧ (∀ idx, poly8Coeff C idx = poly8Coeff (rsLocatorPoly m16 n prim locs) idx) := by
    intro locs
    induction locs with
    | nil =>
      intro _ _ C L hCLen hLle hC0 _
      simp only [List.length_nil] at hLle
      have hL0 : L = 0 := by omega
      subst hL0
      refine ⟨rfl, ?_⟩
      intro idx
      cases idx with
      | zero => rw [hC0]; rfl
      | succ d =>
        simp only [rsLocatorPoly]
        rw [poly8Coeff_high_zero C (d + 1) (by omega),
            poly8Coeff_high_zero [1#8] (d + 1) (by simp)]
    | cons u us ih =>
      intro hnd hbounds C L hCLen hLle hC0 hroots
      rcases List.nodup_cons.mp hnd with ⟨huNotIn, hndUs⟩
      have huLt : u < n := hbounds u List.mem_cons_self
      let xu := rsWireLoc m16 n prim u
      have hxuNz : xu ≠ 0#8 := (rs_roots_distinct hv).1 u huLt
      have hCu0 : poly8Eval m16 C (gf8Inv m16 xu) = 0#8 := hroots u List.mem_cons_self
      cases L with
      | zero =>
        rcases poly8_factor_reciprocal_root hm xu hxuNz 0 C hCLen hCu0 with ⟨Q, hQLen, hQEq⟩
        have hQNil : Q = [] := List.eq_nil_of_length_eq_zero (by omega)
        subst hQNil
        have hbad := hQEq 0
        rw [hC0, poly8Coeff_mul_nil_right] at hbad
        cases hbad
      | succ L' =>
        simp only [List.length_cons, Nat.add_le_add_iff_right] at hLle
        rcases poly8_factor_reciprocal_root hm xu hxuNz (L' + 1) C hCLen hCu0 with ⟨Q, hQLen, hQEq⟩
        have hQ0 : poly8Coeff Q 0 = 1#8 := by
          have hc0 := hQEq 0
          rw [hC0, poly8Coeff_mul_comm, (poly8Coeff_mul_cons_right m16 Q 1#8 [xu]).1,
              gf8Mul_one_left] at hc0
          exact hc0.symm
        have hQRoots : ∀ v ∈ us, poly8Eval m16 Q (gf8Inv m16 (rsWireLoc m16 n prim v)) = 0#8 := by
          intro v hvIn
          have hvLt : v < n := hbounds v (List.mem_cons_of_mem u hvIn)
          have hvu : v ≠ u := fun h => huNotIn (h ▸ hvIn)
          have hCv0 : poly8Eval m16 (poly8Mul m16 [1#8, xu] Q) (gf8Inv m16 (rsWireLoc m16 n prim v)) = 0#8 := by
            rw [← poly8Eval_congr m16 C _ _ hQEq]
            exact hroots v (List.mem_cons_of_mem u hvIn)
          rw [poly8Eval_mul] at hCv0
          have hfacNz : poly8Eval m16 [1#8, xu] (gf8Inv m16 (rsWireLoc m16 n prim v)) ≠ 0#8 := by
            have hfeq : poly8Eval m16 [1#8, xu] (gf8Inv m16 (rsWireLoc m16 n prim v)) =
                (1#8 ^^^ gf8Mul m16 xu (gf8Inv m16 (rsWireLoc m16 n prim v))) := by
              simp [poly8Eval, gf8Mul_zero_right, gf8Mul_comm]
            rw [hfeq]
            intro h0
            exact hvu ((rsLocatorFactor_eq_zero_iff hv huLt hvLt).mp h0)
          rcases (gf8Mul_eq_zero_iff hmem _ _).mp hCv0 with hf0 | hq0
          · exact False.elim (hfacNz hf0)
          · exact hq0
        rcases ih hndUs (fun v hvIn => hbounds v (List.mem_cons_of_mem u hvIn))
            Q L' hQLen hLle hQ0 hQRoots with ⟨hL'Eq, hQCoeff⟩
        refine ⟨congrArg (· + 1) hL'Eq, ?_⟩
        intro idx
        rw [hQEq idx]
        simp only [rsLocatorPoly]
        exact poly8Mul_coeff_congr_right m16 [1#8, xu] Q (rsLocatorPoly m16 n prim us)
          idx (fun m _ => hQCoeff m) idx (Nat.le_refl idx)
  rcases hFactorAll errLocs herr_nodup (fun u hu => (herr_valid u hu).1)
      bm.C bm.L hBmGen.2.1 hBmLeT hBmGen.1 hBmVanishes with ⟨hBmLEq, hBmCoeffEq⟩
  refine ⟨hBmLEq, ?_⟩
  apply poly8_eq_of_length_and_coeff bm.C sigTrue
  · have hLe1 : bm.C.length ≤ t + 1 := by
      have h := hBmGen.2.1
      rw [hBmLEq] at h
      exact h
    have hLeadNz : poly8Coeff bm.C t ≠ 0#8 := by
      rw [hBmCoeffEq t]
      exact rsLocatorPoly_lead_nonzero hv errLocs (fun u hu => (herr_valid u hu).1)
    have hGt : t < bm.C.length := by
      by_cases hle : bm.C.length ≤ t
      · exact False.elim (hLeadNz (poly8Coeff_high_zero bm.C t hle))
      · omega
    have hSigLen : sigTrue.length = t + 1 := rsLocatorPoly_length m16 n prim errLocs
    omega
  · exact hBmCoeffEq

/-! ### 10. Theorem 17: `rs_decode_radius` -/

private theorem rsLocatorPoly_append_coeff (m16 : BitVec 16) (n prim : Nat)
    (L1 L2 : List Nat) (d : Nat) :
    poly8Coeff (poly8Mul m16 (rsLocatorPoly m16 n prim L1) (rsLocatorPoly m16 n prim L2)) d =
      poly8Coeff (rsLocatorPoly m16 n prim (L1 ++ L2)) d := by
  induction L1 generalizing d with
  | nil =>
    simp only [rsLocatorPoly, List.nil_append]
    rw [poly8Mul_singleton_left_coeff, poly8Coeff_scale, gf8Mul_one_left]
  | cons u us ih =>
    simp only [rsLocatorPoly, List.cons_append]
    rw [← poly8Coeff_mul_assoc]
    exact poly8Mul_coeff_congr_right m16 [1#8, rsWireLoc m16 n prim u] _ _
      d (fun t _ => ih t) d (Nat.le_refl d)

private theorem poly8DerivAux_coeff :
    ∀ (idx : Nat) (p : Poly8) (d : Nat),
      poly8Coeff (poly8DerivAux idx p) d =
        if (idx + d) % 2 == 1 then poly8Coeff p d else 0#8
  | _, [], _ => by simp [poly8DerivAux, poly8Coeff_nil]
  | idx, a :: ps, 0 => by
      simp only [poly8DerivAux, Nat.add_zero, poly8Coeff_cons_zero]
  | idx, _ :: ps, d + 1 => by
      simp only [poly8DerivAux, poly8Coeff_cons_succ]
      rw [poly8DerivAux_coeff (idx + 1) ps d]
      have hadd : idx + 1 + d = idx + (d + 1) := by omega
      rw [hadd]

private theorem poly8Deriv_eval_congr (m16 : BitVec 16) (p q : Poly8) (z : BitVec 8)
    (h : ∀ d, poly8Coeff p d = poly8Coeff q d) :
    poly8Eval m16 (poly8Deriv p) z = poly8Eval m16 (poly8Deriv q) z := by
  apply poly8Eval_congr m16
  intro d
  have h1 : ∀ r : Poly8,
      poly8Coeff (poly8Deriv r) d = if (1 + d) % 2 == 1 then poly8Coeff r (d + 1) else 0#8 := by
    intro r
    cases r with
    | nil => simp [poly8Deriv, poly8Coeff_nil]
    | cons _ rs =>
      simp only [poly8Deriv, poly8Coeff_cons_succ]
      exact poly8DerivAux_coeff 1 rs d
  rw [h1 p, h1 q, h (d + 1)]

private theorem nodup_length_eq_of_iff {α : Type} [DecidableEq α] :
    ∀ (as bs : List α), as.Nodup → bs.Nodup → (∀ x, x ∈ as ↔ x ∈ bs) → as.length = bs.length
  | [], bs, _, _, hiff => by
      cases bs with
      | nil => rfl
      | cons b _ => cases (hiff b).mpr List.mem_cons_self
  | a :: rest, bs, hndA, hndB, hiff => by
      rcases List.nodup_cons.mp hndA with ⟨haNotIn, hndRest⟩
      have haInB : a ∈ bs := (hiff a).mp List.mem_cons_self
      have hRestLen := nodup_length_eq_of_iff rest (bs.erase a) hndRest (hndB.erase a) (by
        intro x
        constructor
        · intro hxR
          have hxa : x ≠ a := fun h => haNotIn (h ▸ hxR)
          exact (List.mem_erase_of_ne hxa).mpr ((hiff x).mp (List.mem_cons_of_mem a hxR))
        · intro hxE
          have hxa : x ≠ a := fun h => hndB.not_mem_erase (h ▸ hxE)
          rcases List.mem_cons.mp ((hiff x).mpr (List.mem_of_mem_erase hxE)) with rfl | hIn
          · exact False.elim (hxa rfl)
          · exact hIn)
      have hBPos : 1 ≤ bs.length := List.length_pos_of_mem haInB
      have hErLen := List.length_erase_of_mem haInB
      simp only [List.length_cons]
      omega

private theorem rsOutsideDiffCount_eq_filter_length
    (cw err : List (BitVec 8)) (n : Nat) (erasures : List Nat)
    (hcw_len : cw.length = n) (herr_len : err.length = n) :
    let y := List.zipWith (· ^^^ ·) cw err
    rsOutsideDiffCount y cw n erasures =
      ((List.range n).filter (fun j => !decide (j ∈ erasures) && (err.getD j 0#8 != 0#8))).length := by
  dsimp only
  unfold rsOutsideDiffCount
  rw [List.countP_eq_length_filter]
  congr 1
  apply List.filter_congr
  intro j hj
  have hjLt : j < n := List.mem_range.mp hj
  have hget : (List.zipWith (· ^^^ ·) cw err).getD j 0#8 = cw.getD j 0#8 ^^^ err.getD j 0#8 := by
    have hcwLt : j < cw.length := by omega
    have herrLt : j < err.length := by omega
    have hzipLt : j < (List.zipWith (· ^^^ ·) cw err).length := by simp [hcw_len, herr_len, hjLt]
    rw [List.getD_eq_getElem?_getD, List.getD_eq_getElem?_getD, List.getD_eq_getElem?_getD,
        List.getElem?_eq_getElem hzipLt, List.getElem?_eq_getElem hcwLt, List.getElem?_eq_getElem herrLt]
    simp
  rw [hget]
  have hneqIff : ((cw.getD j 0#8 ^^^ err.getD j 0#8) != cw.getD j 0#8) = (err.getD j 0#8 != 0#8) := by
    by_cases he0 : err.getD j 0#8 = 0#8
    · rw [he0, BitVec.xor_zero]; simp
    · have hne1 : (cw.getD j 0#8 ^^^ err.getD j 0#8) ≠ cw.getD j 0#8 := by
        intro heq
        apply he0
        calc
          err.getD j 0#8 = cw.getD j 0#8 ^^^ (cw.getD j 0#8 ^^^ err.getD j 0#8) := by
            rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor]
          _ = cw.getD j 0#8 ^^^ cw.getD j 0#8 := by rw [heq]
          _ = 0#8 := BitVec.xor_self
      rw [bne_iff_ne.mpr hne1, bne_iff_ne.mpr he0]
  rw [hneqIff]

private theorem rsDecodeHard_recovers_codeword
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (cw err : List (BitVec 8))
    (hcw_len : cw.length = n)
    (herr_len : err.length = n)
    (hcw_syn : ∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8)
    (erasures : List Nat)
    (her_nodup : erasures.Nodup)
    (her_bounds : ∀ u ∈ erasures, u < n)
    (hradius : 2 * rsOutsideDiffCount (List.zipWith (· ^^^ ·) cw err) cw n erasures + erasures.length ≤ n - k) :
    rsDecodeHard m16 n k fcr prim (List.zipWith (· ^^^ ·) cw err) erasures = some cw := by
  let r := n - k
  let e := erasures.length
  let y := List.zipWith (· ^^^ ·) cw err
  let errLocs := (List.range n).filter (fun j => !decide (j ∈ erasures) && (err.getD j 0#8 != 0#8))
  have hy_len : y.length = n := by dsimp only [y]; simp [hcw_len, herr_len]
  have ht_eq : rsOutsideDiffCount y cw n erasures = errLocs.length :=
    rsOutsideDiffCount_eq_filter_length cw err n erasures hcw_len herr_len
  have hrad_t : 2 * errLocs.length + e ≤ r := by rw [← ht_eq]; exact hradius
  have he_le : e ≤ r := by omega
  have herr_nodup : errLocs.Nodup := (List.nodup_range).filter _
  have herr_valid : ∀ u ∈ errLocs, u < n ∧ u ∉ erasures ∧ err.getD u 0#8 ≠ 0#8 := by
    intro u hu
    simp only [errLocs, List.mem_filter, List.mem_range, Bool.and_eq_true,
               Bool.not_eq_true', decide_eq_false_iff_not, bne_iff_ne] at hu
    exact ⟨hu.1, hu.2.1, hu.2.2⟩
  have herr_complete : ∀ j, j < n → j ∉ erasures → err.getD j 0#8 ≠ 0#8 → j ∈ errLocs := by
    intro j hj hjNotEr hnz
    simp only [errLocs, List.mem_filter, List.mem_range, Bool.and_eq_true,
               Bool.not_eq_true', decide_eq_false_iff_not, bne_iff_ne]
    exact ⟨hj, hjNotEr, hnz⟩
  rcases bm_locator_exact hv cw err hcw_len herr_len hcw_syn erasures her_bounds
      errLocs herr_nodup herr_valid herr_complete hrad_t with ⟨hBmL, hBmC⟩
  unfold rsDecodeHard
  dsimp only
  have hGuard1 :
      ((y.length == n) && decide (erasures.length ≤ n - k) && decide erasures.Nodup &&
        erasures.all (fun u => decide (u < n))) = true := by
    simp only [Bool.and_eq_true, beq_iff_eq, decide_eq_true_eq, List.all_eq_true]
    exact ⟨⟨⟨hy_len, he_le⟩, her_nodup⟩, fun u hu => her_bounds u hu⟩
  rw [hGuard1]; simp only [↓reduceIte]
  let modSyn := rsModifiedSyndromes m16 fcr prim r y erasures
  let bm := rsBmRun m16 modSyn
  have hGuard2 : decide (2 * bm.L + erasures.length ≤ n - k) = true :=
    decide_eq_true (by dsimp only [bm, modSyn]; rw [hBmL]; exact hrad_t)
  rw [hGuard2]; simp only [↓reduceIte]
  let gamma := rsLocatorPoly m16 n prim erasures
  let lambda := poly8Mul m16 gamma bm.C
  let activeLocs := erasures ++ errLocs
  let lamTrue := poly8Scale m16 1#8 (rsLocatorPoly m16 n prim activeLocs)
  have hact_nodup : activeLocs.Nodup := by
    rw [List.nodup_append]
    refine ⟨her_nodup, herr_nodup, ?_⟩
    intro a ha b hb hab
    subst hab
    exact (herr_valid a hb).2.1 ha
  have hact_bounds : ∀ u ∈ activeLocs, u < n := by
    intro u hu
    rcases List.mem_append.mp hu with h1 | h2
    · exact her_bounds u h1
    · exact (herr_valid u h2).1
  have hact_len : activeLocs.length = bm.L + e := by
    dsimp only [activeLocs, bm, modSyn, e]
    rw [List.length_append, hBmL, Nat.add_comm]
  have hLamCoeff : ∀ d, poly8Coeff lambda d = poly8Coeff lamTrue d := by
    intro d
    dsimp only [lambda, lamTrue, gamma, activeLocs, bm, modSyn]
    rw [hBmC, poly8Scale_one]
    exact rsLocatorPoly_append_coeff m16 n prim erasures errLocs d
  have hChienSpec := chien_simple_roots hv activeLocs hact_nodup hact_bounds 1#8 (by decide)
  let roots := rsChienRoots m16 n prim lambda
  have hRootsIff : ∀ j, j ∈ roots ↔ j ∈ activeLocs := by
    intro j
    simp only [roots, rsChienRoots, List.mem_filter, List.mem_range, beq_iff_eq]
    constructor
    · rintro ⟨hjLt, hev0⟩
      rw [poly8Eval_congr m16 lambda lamTrue _ hLamCoeff] at hev0
      exact (hChienSpec.1 j hjLt).mp hev0
    · intro hjIn
      have hjLt := hact_bounds j hjIn
      refine ⟨hjLt, ?_⟩
      rw [poly8Eval_congr m16 lambda lamTrue _ hLamCoeff]
      exact (hChienSpec.1 j hjLt).mpr hjIn
  have hRootsNodup : roots.Nodup := (List.nodup_range).filter _
  have hRootsLen : roots.length = bm.L + erasures.length := by
    rw [nodup_length_eq_of_iff roots activeLocs hRootsNodup hact_nodup hRootsIff]
    exact hact_len
  have hGuard3 :
      ((roots.length == bm.L + erasures.length) &&
       erasures.all (fun u => decide (u ∈ roots)) &&
       roots.all (fun j =>
         poly8Eval m16 (poly8Deriv lambda) (gf8Inv m16 (rsWireLoc m16 n prim j)) != 0#8)) = true := by
    simp only [Bool.and_eq_true, beq_iff_eq, List.all_eq_true, decide_eq_true_eq, bne_iff_ne]
    refine ⟨⟨hRootsLen, fun u hu => (hRootsIff u).mpr (List.mem_append_left _ hu)⟩, ?_⟩
    intro j hjRoots
    rw [poly8Deriv_eval_congr m16 lambda lamTrue _ hLamCoeff]
    exact hChienSpec.2 j ((hRootsIff j).mp hjRoots)
  change (if ((roots.length == bm.L + erasures.length) &&
              erasures.all (fun u => decide (u ∈ roots)) &&
              roots.all (fun j =>
                poly8Eval m16 (poly8Deriv lambda) (gf8Inv m16 (rsWireLoc m16 n prim j)) != 0#8)) = true
          then _ else none) = some cw
  rw [hGuard3]; simp only [↓reduceIte]
  let omega := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) lambda)
  let omegaTrue := poly8ModZr r (poly8Mul m16 (rsSyndromePoly m16 fcr prim r y) lamTrue)
  have hOmegaEq : omega = omegaTrue := by
    apply poly8ModZr_congr
    intro d _
    exact poly8Mul_coeff_congr_right m16 _ lambda lamTrue d (fun m _ => hLamCoeff m) d (Nat.le_refl d)
  have herrSuppAct : ∀ idx, idx < n → idx ∉ activeLocs → err.getD idx 0#8 = 0#8 := by
    intro idx hidx hnotAct
    by_cases hnz : err.getD idx 0#8 = 0#8
    · exact hnz
    · have hnotEr : idx ∉ erasures := fun h => hnotAct (List.mem_append_left _ h)
      exact False.elim (hnotAct (List.mem_append_right _ (herr_complete idx hidx hnotEr hnz)))
  have hForney := forney_magnitude_exact hv cw err hcw_len herr_len hcw_syn
    activeLocs hact_nodup hact_bounds (by rw [hact_len]; dsimp only [bm, modSyn, e]; rw [hBmL]; omega)
    herrSuppAct 1#8 (by decide)
  let corr := (List.range n).map (fun j =>
    if decide (j ∈ roots) then
      y.getD j 0#8 ^^^ rsForneyMagnitude m16 n fcr prim omega lambda j
    else
      y.getD j 0#8)
  have hCorrEqCw : corr = cw := by
    apply List.ext_getElem
    · simp [corr, hcw_len]
    · intro j h1 h2
      have hjLt : j < n := by rw [hcw_len] at h2; exact h2
      simp only [corr, List.getElem_map, List.getElem_range]
      have hyGet : y.getD j 0#8 = cw[j]'h2 ^^^ err.getD j 0#8 := by
        have hyLt : j < y.length := by rw [hy_len]; exact hjLt
        have herrLt : j < err.length := by rw [herr_len]; exact hjLt
        rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hyLt,
            List.getD_eq_getElem?_getD, List.getElem?_eq_getElem herrLt]
        simp [y]
      by_cases hjR : j ∈ roots
      · simp only [hjR, decide_true, ↓reduceIte]
        have hjAct : j ∈ activeLocs := (hRootsIff j).mp hjR
        have hMagEq : rsForneyMagnitude m16 n fcr prim omega lambda j =
            rsForneyMagnitude m16 n fcr prim omegaTrue lamTrue j := by
          unfold rsForneyMagnitude
          dsimp only
          rw [hOmegaEq, poly8Deriv_eval_congr m16 lambda lamTrue _ hLamCoeff]
        rw [hMagEq, hForney j hjAct, hyGet, BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
      · simp only [hjR, decide_false, Bool.false_eq_true, ↓reduceIte]
        have hjNotAct : j ∉ activeLocs := fun h => hjR ((hRootsIff j).mpr h)
        rw [hyGet, herrSuppAct j hjLt hjNotAct, BitVec.xor_zero]
  change (if ((List.range r).all (fun i => rsSyndrome m16 fcr prim corr i == 0#8) &&
              decide (2 * rsOutsideDiffCount y corr n erasures + erasures.length ≤ r)) = true
          then some corr else none) = some cw
  rw [hCorrEqCw]
  have hGuard4 :
      ((List.range r).all (fun i => rsSyndrome m16 fcr prim cw i == 0#8) &&
       decide (2 * rsOutsideDiffCount y cw n erasures + erasures.length ≤ r)) = true := by
    simp only [Bool.and_eq_true, List.all_eq_true, List.mem_range, beq_iff_eq, decide_eq_true_eq]
    exact ⟨fun i hi => hcw_syn i hi, hradius⟩
  rw [hGuard4]; rfl

/-- Theorem 17 (`rs_decode_radius`):
    Within the mixed error-erasure correction domain `2 * t + e <= n - k`, the specified Section 3.2
    BM/Chien/Forney decoder `rsDecodeHard` returns `some cw`, and no distinct valid codeword `cw'`
    lies within the same mixed radius `2 * t' + e <= n - k` of the received vector `y`. -/
theorem rs_decode_radius
    {m16 : BitVec 16} {n k fcr prim : Nat}
    (hv : ValidRSParams m16 n k fcr prim)
    (cw err : List (BitVec 8))
    (hcw_len : cw.length = n)
    (herr_len : err.length = n)
    (hcw_syn : ∀ i, i < n - k → rsSyndrome m16 fcr prim cw i = 0#8)
    (erasures : List Nat)
    (her_nodup : erasures.Nodup)
    (her_bounds : ∀ u ∈ erasures, u < n)
    (hradius : 2 * rsOutsideDiffCount (List.zipWith (· ^^^ ·) cw err) cw n erasures + erasures.length ≤ n - k) :
    let y := List.zipWith (· ^^^ ·) cw err
    rsDecodeHard m16 n k fcr prim y erasures = some cw ∧
    (∀ cw' : List (BitVec 8),
      cw'.length = n →
      (∀ i, i < n - k → rsSyndrome m16 fcr prim cw' i = 0#8) →
      2 * rsOutsideDiffCount y cw' n erasures + erasures.length ≤ n - k →
      cw' = cw) := by
  dsimp only
  let y := List.zipWith (· ^^^ ·) cw err
  have hDecCw := rsDecodeHard_recovers_codeword hv cw err hcw_len herr_len hcw_syn
    erasures her_nodup her_bounds hradius
  refine ⟨hDecCw, ?_⟩
  intro cw' hcw'_len hcw'_syn hrad'
  let err' := List.zipWith (· ^^^ ·) cw' y
  have hy_len : y.length = n := by dsimp only [y]; simp [hcw_len, herr_len]
  have herr'_len : err'.length = n := by dsimp only [err']; simp [hcw'_len, hy_len]
  have hzipEq : List.zipWith (· ^^^ ·) cw' err' = y := by
    apply List.ext_getElem
    · simp [err', hcw'_len, hy_len]
    · intro j h1 h2
      simp only [err', List.getElem_zipWith]
      rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor]
  have hDecCw' := rsDecodeHard_recovers_codeword hv cw' err' hcw'_len herr'_len hcw'_syn
    erasures her_nodup her_bounds (by rw [hzipEq]; exact hrad')
  rw [hzipEq] at hDecCw'
  have hSome : some cw' = some cw := hDecCw'.symm.trans hDecCw
  exact Option.some.inj hSome

/-! ### 11. Theorem 18: `rs_decode_transport` -/

private theorem rsTransport_pow
    (mS mT : BitVec 16) (phi : BitVec 8 → BitVec 8)
    (h1 : phi 1#8 = 1#8)
    (hMul : ∀ a b, phi (gf8Mul mS a b) = gf8Mul mT (phi a) (phi b))
    (x : BitVec 8) (e : Nat) :
    phi (gf8Pow mS x e) = gf8Pow mT (phi x) e := by
  induction e with
  | zero => exact h1
  | succ k ih =>
    simp only [gf8Pow]
    rw [hMul, ih]

private theorem rsTransport_inv
    (mS mT : BitVec 16) (phi : BitVec 8 → BitVec 8)
    (h1 : phi 1#8 = 1#8)
    (hMul : ∀ a b, phi (gf8Mul mS a b) = gf8Mul mT (phi a) (phi b))
    (x : BitVec 8) :
    phi (gf8Inv mS x) = gf8Inv mT (phi x) := by
  rw [gf8Inv_eq_pow254, gf8Inv_eq_pow254]
  exact rsTransport_pow mS mT phi h1 hMul x 254

private theorem rsTransport_getD
    (phi : BitVec 8 → BitVec 8) (h0 : phi 0#8 = 0#8)
    (xs : List (BitVec 8)) (d : Nat) :
    (xs.map phi).getD d 0#8 = phi (xs.getD d 0#8) := by
  induction xs generalizing d with
  | nil => simp [h0]
  | cons a rest ih =>
    cases d with
    | zero => rfl
    | succ k => exact ih k

private theorem rsTransport_poly8Add
    (phi : BitVec 8 → BitVec 8)
    (hAdd : ∀ a b, phi (a ^^^ b) = phi a ^^^ phi b) :
    ∀ (p q : Poly8), (poly8Add p q).map phi = poly8Add (p.map phi) (q.map phi)
  | [], q => by simp [poly8Add]
  | p, [] => by cases p <;> simp [poly8Add]
  | a :: ps, b :: qs => by
      simp only [poly8Add, List.map_cons, hAdd]
      exact congrArg _ (rsTransport_poly8Add phi hAdd ps qs)

private theorem rsTransport_poly8Scale
    (mS mT : BitVec 16) (phi : BitVec 8 → BitVec 8)
    (hMul : ∀ a b, phi (gf8Mul mS a b) = gf8Mul mT (phi a) (phi b))
    (c : BitVec 8) (p : Poly8) :
    (poly8Scale mS c p).map phi = poly8Scale mT (phi c) (p.map phi) := by
  unfold poly8Scale
  rw [List.map_map, List.map_map]
  apply List.map_congr_left
  intro b _
  exact hMul c b

private theorem rsTransport_poly8Mul
    (mS mT : BitVec 16) (phi : BitVec 8 → BitVec 8)
    (h0 : phi 0#8 = 0#8)
    (hAdd : ∀ a b, phi (a ^^^ b) = phi a ^^^ phi b)
    (hMul : ∀ a b, phi (gf8Mul mS a b) = gf8Mul mT (phi a) (phi b)) :
    ∀ (p q : Poly8), (poly8Mul mS p q).map phi = poly8Mul mT (p.map phi) (q.map phi)
  | [], _ => rfl
  | a :: ps, q => by
      simp only [poly8Mul, List.map_cons]
      rw [rsTransport_poly8Add phi hAdd, rsTransport_poly8Scale mS mT phi hMul]
      congr 1
      simp only [List.map_cons, h0, rsTransport_poly8Mul mS mT phi h0 hAdd hMul ps q]

private theorem rsTransport_poly8Eval
    (mS mT : BitVec 16) (phi : BitVec 8 → BitVec 8)
    (h0 : phi 0#8 = 0#8)
    (hAdd : ∀ a b, phi (a ^^^ b) = phi a ^^^ phi b)
    (hMul : ∀ a b, phi (gf8Mul mS a b) = gf8Mul mT (phi a) (phi b)) :
    ∀ (p : Poly8) (z : BitVec 8), phi (poly8Eval mS p z) = poly8Eval mT (p.map phi) (phi z)
  | [], _ => h0
  | a :: ps, z => by
      simp only [poly8Eval, List.map_cons]
      rw [hAdd, hMul, rsTransport_poly8Eval mS mT phi h0 hAdd hMul ps z]

private theorem rsTransport_poly8Deriv
    (phi : BitVec 8 → BitVec 8) (h0 : phi 0#8 = 0#8) (p : Poly8) :
    (poly8Deriv p).map phi = poly8Deriv (p.map phi) := by
  have haux : ∀ (idx : Nat) (q : Poly8),
      (poly8DerivAux idx q).map phi = poly8DerivAux idx (q.map phi) := by
    intro idx q
    induction q generalizing idx with
    | nil => rfl
    | cons c qs ih =>
      simp only [poly8DerivAux, List.map_cons, ih (idx + 1)]
      congr 1
      cases idx % 2 == 1 <;> simp [h0]
  cases p with
  | nil => rfl
  | cons _ ps => exact haux 1 ps

private theorem rsTransport_poly8ModZr
    (phi : BitVec 8 → BitVec 8) (h0 : phi 0#8 = 0#8) (r : Nat) (p : Poly8) :
    (poly8ModZr r p).map phi = poly8ModZr r (p.map phi) := by
  unfold poly8ModZr poly8Coeff
  rw [List.map_map]
  apply List.map_congr_left
  intro d _
  exact (rsTransport_getD phi h0 p d).symm

private theorem rsTransport_poly8Shift
    (phi : BitVec 8 → BitVec 8) (h0 : phi 0#8 = 0#8) (m : Nat) (p : Poly8) :
    (poly8Shift m p).map phi = poly8Shift m (p.map phi) := by
  unfold poly8Shift
  rw [List.map_append, List.map_replicate, h0]

/-- General RS field-isomorphism transport lemma: any additive & multiplicative bijection `phi`
    preserving `0` and `1` and mapping `rsBeta mS primS` to `rsBeta mT primT` commutes with
    `rsEncode` and `rsDecodeHard` (preserving erasure indices and status). -/
theorem rs_transport_general
    (mS mT : BitVec 16)
    (phi : BitVec 8 → BitVec 8)
    (h0 : phi 0#8 = 0#8)
    (h1 : phi 1#8 = 1#8)
    (hAdd : ∀ a b, phi (a ^^^ b) = phi a ^^^ phi b)
    (hMul : ∀ a b, phi (gf8Mul mS a b) = gf8Mul mT (phi a) (phi b))
    (hInj : ∀ a b, phi a = phi b → a = b)
    (n k fcr primS primT : Nat)
    (hBeta : phi (rsBeta mS primS) = rsBeta mT primT)
    (msg y : List (BitVec 8))
    (erasures : List Nat) :
    let r := n - k
    (rsEncode mS fcr primS r msg).map phi = rsEncode mT fcr primT r (msg.map phi) ∧
    rsDecodeHard mT n k fcr primT (y.map phi) erasures =
      (rsDecodeHard mS n k fcr primS y erasures).map (List.map phi) := by
  dsimp only
  let r := n - k
  have hWireLoc : ∀ (len j : Nat), phi (rsWireLoc mS len primS j) = rsWireLoc mT len primT j := by
    intro len j
    unfold rsWireLoc
    rw [rsTransport_pow mS mT phi h1 hMul, hBeta]
  have hGenRoot : ∀ i : Nat, phi (rsGenRoot mS fcr primS i) = rsGenRoot mT fcr primT i := by
    intro i
    unfold rsGenRoot
    rw [rsTransport_pow mS mT phi h1 hMul, hBeta]
  have hZipXor : ∀ u v : List (BitVec 8),
      (List.zipWith (· ^^^ ·) u v).map phi = List.zipWith (· ^^^ ·) (u.map phi) (v.map phi) := by
    intro u
    induction u with
    | nil => intro v; simp
    | cons a us ih =>
      intro v
      cases v with
      | nil => simp
      | cons b vs => simp [List.zipWith_cons_cons, hAdd, ih vs]
  have hGenPoly : (rsGenPolyDesc mS fcr primS r).map phi = rsGenPolyDesc mT fcr primT r := by
    unfold rsGenPolyDesc
    have hstep : ∀ m,
        ((List.range m).foldl
          (fun g i =>
            List.zipWith (· ^^^ ·) (g ++ [0#8])
              (0#8 :: g.map (fun c => gf8Mul mS c (rsGenRoot mS fcr primS i))))
          [1#8]).map phi =
        (List.range m).foldl
          (fun g i =>
            List.zipWith (· ^^^ ·) (g ++ [0#8])
              (0#8 :: g.map (fun c => gf8Mul mT c (rsGenRoot mT fcr primT i))))
          [1#8] := by
      intro m
      induction m with
      | zero => simp [h1]
      | succ s ih =>
        simp only [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
        rw [hZipXor, List.map_append]
        simp only [List.map_cons, List.map_nil, h0, List.map_map]
        rw [← ih]
        congr 2
        rw [List.map_map]
        apply List.map_congr_left
        intro c _
        simp only [Function.comp_apply, hMul, hGenRoot]
    exact hstep r
  have hLfsrStep : ∀ (gTail reg : List (BitVec 8)) (sym : BitVec 8),
      (rsLfsrStep mS gTail reg sym).map phi =
        rsLfsrStep mT (gTail.map phi) (reg.map phi) (phi sym) := by
    intro gTail reg sym
    unfold rsLfsrStep
    dsimp only
    rw [rsTransport_getD phi h0 reg 0, ← hAdd]
    let fb := sym ^^^ reg.getD 0 0#8
    have hzip : ∀ (sh gs : List (BitVec 8)),
        (List.zipWith (fun rByte gByte => rByte ^^^ gf8Mul mS fb gByte) sh gs).map phi =
          List.zipWith (fun rByte gByte => rByte ^^^ gf8Mul mT (phi fb) gByte) (sh.map phi) (gs.map phi) := by
      intro sh
      induction sh with
      | nil => intro gs; simp
      | cons a as iha =>
        intro gs
        cases gs with
        | nil => simp
        | cons b bs => simp [List.zipWith_cons_cons, hAdd, hMul, iha bs]
    rw [hzip ((reg.drop 1) ++ [0#8]) gTail, List.map_append, List.map_drop,
        List.map_cons, List.map_nil, h0]
  have hParity : (rsParityDesc mS fcr primS r msg).map phi =
      rsParityDesc mT fcr primT r (msg.map phi) := by
    unfold rsParityDesc
    have hgt : ((rsGenPolyDesc mS fcr primS r).drop 1).map phi =
        (rsGenPolyDesc mT fcr primT r).drop 1 := by
      rw [List.map_drop, hGenPoly]
    rw [← hgt]
    let gTail := (rsGenPolyDesc mS fcr primS r).drop 1
    have hfold : ∀ (ms : List (BitVec 8)) (reg : List (BitVec 8)),
        (ms.foldl (rsLfsrStep mS gTail) reg).map phi =
          (ms.map phi).foldl (rsLfsrStep mT (gTail.map phi)) (reg.map phi) := by
      intro ms
      induction ms with
      | nil => intro reg; rfl
      | cons sym rest ih =>
        intro reg
        simp only [List.map_cons, List.foldl_cons]
        rw [ih (rsLfsrStep mS gTail reg sym), hLfsrStep]
    rw [hfold msg (List.replicate r 0#8), List.map_replicate, h0]
  have hEncode : (rsEncode mS fcr primS r msg).map phi =
      rsEncode mT fcr primT r (msg.map phi) := by
    unfold rsEncode
    rw [List.map_append, hParity]
  refine ⟨hEncode, ?_⟩
  -- Transport `rsSyndrome`
  have hSyndrome : ∀ (w : List (BitVec 8)) (i : Nat),
      phi (rsSyndrome mS fcr primS w i) = rsSyndrome mT fcr primT (w.map phi) i := by
    intro w i
    unfold rsSyndrome
    dsimp only
    rw [List.length_map]
    have hfold : ∀ (xs : List Nat) (acc : BitVec 8),
        phi (xs.foldl
          (fun a j => a ^^^ gf8Mul mS (w.getD j 0#8) (gf8Pow mS (rsWireLoc mS w.length primS j) (fcr + i)))
          acc) =
        xs.foldl
          (fun a j => a ^^^ gf8Mul mT ((w.map phi).getD j 0#8) (gf8Pow mT (rsWireLoc mT w.length primT j) (fcr + i)))
          (phi acc) := by
      intro xs
      induction xs with
      | nil => intro acc; rfl
      | cons j rest ih =>
        intro acc
        simp only [List.foldl_cons]
        rw [ih, hAdd, hMul, rsTransport_getD phi h0 w j,
            rsTransport_pow mS mT phi h1 hMul, hWireLoc]
    rw [hfold (List.range w.length) 0#8, h0]
  have hSynPoly : ∀ w : List (BitVec 8),
      (rsSyndromePoly mS fcr primS r w).map phi = rsSyndromePoly mT fcr primT r (w.map phi) := by
    intro w
    unfold rsSyndromePoly
    rw [List.map_map]
    apply List.map_congr_left
    intro i _; exact hSyndrome w i
  have hLocPoly : ∀ (len : Nat) (L : List Nat),
      (rsLocatorPoly mS len primS L).map phi = rsLocatorPoly mT len primT L := by
    intro len L
    induction L with
    | nil => simp [rsLocatorPoly, h1]
    | cons u us ih =>
      simp only [rsLocatorPoly]
      rw [rsTransport_poly8Mul mS mT phi h0 hAdd hMul, ih]
      simp [h1, hWireLoc]
  have hModSyn : (rsModifiedSyndromes mS fcr primS r y erasures).map phi =
      rsModifiedSyndromes mT fcr primT r (y.map phi) erasures := by
    unfold rsModifiedSyndromes
    dsimp only
    rw [List.length_map, List.map_drop, rsTransport_poly8ModZr phi h0,
        rsTransport_poly8Mul mS mT phi h0 hAdd hMul, hSynPoly, hLocPoly]
  have hBeq0 : ∀ x : BitVec 8, (phi x == 0#8) = (x == 0#8) := by
    intro x
    by_cases hx : x = 0#8
    · subst hx; simp [h0]
    · have hpx : phi x ≠ 0#8 := fun hp => hx (hInj x 0#8 (hp.trans h0.symm))
      rw [beq_false_of_ne hpx, beq_false_of_ne hx]
  have hDisc : ∀ (C : Poly8) (L : Nat) (s : List (BitVec 8)) (i : Nat),
      phi (rsBmDiscrepancy mS C L s i) =
        rsBmDiscrepancy mT (C.map phi) L (s.map phi) i := by
    intro C L s i
    unfold rsBmDiscrepancy poly8Coeff
    have hfold : ∀ (xs : List Nat) (acc : BitVec 8),
        phi (xs.foldl (fun a j => a ^^^ gf8Mul mS (C.getD j 0#8) (s.getD (i - j) 0#8)) acc) =
          xs.foldl (fun a j => a ^^^ gf8Mul mT ((C.map phi).getD j 0#8) ((s.map phi).getD (i - j) 0#8)) (phi acc) := by
      intro xs
      induction xs with
      | nil => intro acc; rfl
      | cons j rest ih =>
        intro acc
        simp only [List.foldl_cons]
        rw [ih, hAdd, hMul, rsTransport_getD phi h0 C j, rsTransport_getD phi h0 s (i - j)]
    rw [hfold (List.range (L + 1)) 0#8, h0]
  -- Transport `rsBmPrefix` & `rsBmRun`
  have hBmPrefix : ∀ (s : List (BitVec 8)) (step : Nat),
      let stS := rsBmPrefix mS s step
      let stT := rsBmPrefix mT (s.map phi) step
      stT.C = stS.C.map phi ∧
      stT.B = stS.B.map phi ∧
      stT.L = stS.L ∧
      stT.m = stS.m ∧
      stT.b = phi stS.b := by
    intro s step
    induction step with
    | zero =>
      dsimp only [rsBmPrefix, rsBmInit]
      exact ⟨by simp [h1], by simp [h1], rfl, rfl, h1.symm⟩
    | succ idx ih =>
      dsimp only [rsBmPrefix] at ih ⊢
      generalize rsBmPrefix mS s idx = stS at ih ⊢
      generalize rsBmPrefix mT (s.map phi) idx = stT at ih ⊢
      rcases ih with ⟨hC, hB, hL, hm, hb⟩
      unfold rsBmStep
      have hdEq : rsBmDiscrepancy mT stT.C stT.L (s.map phi) idx =
          phi (rsBmDiscrepancy mS stS.C stS.L s idx) := by
        rw [hC, hL, hDisc]
      change (let dT := rsBmDiscrepancy mT stT.C stT.L (s.map phi) idx
              let dS := rsBmDiscrepancy mS stS.C stS.L s idx
              _)
      dsimp only
      rw [hdEq, hBeq0]
      cases (rsBmDiscrepancy mS stS.C stS.L s idx == 0#8)
      · simp only [Bool.false_eq_true, ↓reduceIte]
        have hcNextEq :
            poly8Add stT.C
              (poly8Scale mT (gf8Mul mT (phi (rsBmDiscrepancy mS stS.C stS.L s idx)) (gf8Inv mT stT.b))
                             (poly8Shift stT.m stT.B)) =
            (poly8Add stS.C
              (poly8Scale mS (gf8Mul mS (rsBmDiscrepancy mS stS.C stS.L s idx) (gf8Inv mS stS.b))
                             (poly8Shift stS.m stS.B))).map phi := by
          rw [rsTransport_poly8Add phi hAdd, rsTransport_poly8Scale mS mT phi hMul,
              hMul, rsTransport_inv mS mT phi h1 hMul, rsTransport_poly8Shift phi h0,
              hC, hB, hm, hb]
        rw [hL]
        split
        · exact ⟨hcNextEq, hC, rfl, rfl, rfl⟩
        · dsimp only
          exact ⟨hcNextEq, hB, rfl, by omega, hb⟩
      · simp only [↓reduceIte]
        exact ⟨hC, hB, hL, by omega, hb⟩
  -- Unfold `rsDecodeHard` on both sides and compare step by step
  unfold rsDecodeHard
  simp only [List.length_map]
  split
  · let modSynS := rsModifiedSyndromes mS fcr primS r y erasures
    let bmS := rsBmRun mS modSynS
    let bmT := rsBmRun mT (rsModifiedSyndromes mT fcr primT r (y.map phi) erasures)
    have hBmRel : bmT.C = bmS.C.map phi ∧ bmT.L = bmS.L := by
      dsimp only [bmT, bmS, rsBmRun]
      rw [← hModSyn, List.length_map]
      rcases hBmPrefix modSynS modSynS.length with ⟨hC, _, hL, _, _⟩
      exact ⟨hC, hL⟩
    change (if decide (2 * bmT.L + erasures.length ≤ n - k) then _ else none) =
           Option.map (List.map phi) (if decide (2 * bmS.L + erasures.length ≤ n - k) then _ else none)
    rw [hBmRel.2]
    split
    · let lamS := poly8Mul mS (rsLocatorPoly mS n primS erasures) bmS.C
      let lamT := poly8Mul mT (rsLocatorPoly mT n primT erasures) bmT.C
      have hLam : lamT = lamS.map phi := by
        dsimp only [lamT, lamS]
        rw [hBmRel.1, ← hLocPoly n erasures, rsTransport_poly8Mul mS mT phi h0 hAdd hMul]
      let omS := poly8ModZr r (poly8Mul mS (rsSyndromePoly mS fcr primS r y) lamS)
      let omT := poly8ModZr r (poly8Mul mT (rsSyndromePoly mT fcr primT r (y.map phi)) lamT)
      have hOm : omT = omS.map phi := by
        dsimp only [omT, omS]
        rw [hLam, ← hSynPoly y, ← rsTransport_poly8Mul mS mT phi h0 hAdd hMul,
            ← rsTransport_poly8ModZr phi h0]
      have hChienEq : rsChienRoots mT n primT lamT = rsChienRoots mS n primS lamS := by
        unfold rsChienRoots
        apply List.filter_congr
        intro j _
        rw [hLam, ← hWireLoc n j, ← rsTransport_inv mS mT phi h1 hMul,
            ← rsTransport_poly8Eval mS mT phi h0 hAdd hMul, hBeq0]
      have hDerivCheck : ∀ j : Nat,
          (poly8Eval mT (poly8Deriv lamT) (gf8Inv mT (rsWireLoc mT n primT j)) != 0#8) =
          (poly8Eval mS (poly8Deriv lamS) (gf8Inv mS (rsWireLoc mS n primS j)) != 0#8) := by
        intro j
        rw [hLam, ← rsTransport_poly8Deriv phi h0, ← hWireLoc n j,
            ← rsTransport_inv mS mT phi h1 hMul,
            ← rsTransport_poly8Eval mS mT phi h0 hAdd hMul]
        cases hEq0 : (poly8Eval mS (poly8Deriv lamS) (gf8Inv mS (rsWireLoc mS n primS j)) == 0#8)
        · have h1' : (phi (poly8Eval mS (poly8Deriv lamS) (gf8Inv mS (rsWireLoc mS n primS j))) == 0#8) = false := by
            rw [hBeq0]; exact hEq0
          simp only [bne, hEq0, h1']
        · have h1' : (phi (poly8Eval mS (poly8Deriv lamS) (gf8Inv mS (rsWireLoc mS n primS j))) == 0#8) = true := by
            rw [hBeq0]; exact hEq0
          simp only [bne, hEq0, h1']
      let rootsS := rsChienRoots mS n primS lamS
      let rootsT := rsChienRoots mT n primT lamT
      have hGuardRoots :
          ((rootsT.length == bmS.L + erasures.length) &&
           erasures.all (fun u => decide (u ∈ rootsT)) &&
           rootsT.all (fun j =>
             poly8Eval mT (poly8Deriv lamT) (gf8Inv mT (rsWireLoc mT n primT j)) != 0#8)) =
          ((rootsS.length == bmS.L + erasures.length) &&
           erasures.all (fun u => decide (u ∈ rootsS)) &&
           rootsS.all (fun j =>
             poly8Eval mS (poly8Deriv lamS) (gf8Inv mS (rsWireLoc mS n primS j)) != 0#8)) := by
        simp only [rootsT, rootsS, hChienEq]
        congr 2; funext j; exact hDerivCheck j
      change (if ((rootsT.length == bmS.L + erasures.length) &&
                  erasures.all (fun u => decide (u ∈ rootsT)) &&
                  rootsT.all (fun j =>
                    poly8Eval mT (poly8Deriv lamT) (gf8Inv mT (rsWireLoc mT n primT j)) != 0#8))
              then _ else none) =
             Option.map (List.map phi)
               (if ((rootsS.length == bmS.L + erasures.length) &&
                    erasures.all (fun u => decide (u ∈ rootsS)) &&
                    rootsS.all (fun j =>
                      poly8Eval mS (poly8Deriv lamS) (gf8Inv mS (rsWireLoc mS n primS j)) != 0#8))
                then _ else none)
      rw [hGuardRoots]
      split
      · have hForneyTr : ∀ j : Nat,
            rsForneyMagnitude mT n fcr primT omT lamT j =
              phi (rsForneyMagnitude mS n fcr primS omS lamS j) := by
          intro j
          unfold rsForneyMagnitude
          dsimp only
          rw [hOm, hLam, ← rsTransport_poly8Deriv phi h0, ← hWireLoc n j,
              ← rsTransport_inv mS mT phi h1 hMul,
              ← rsTransport_pow mS mT phi h1 hMul,
              ← rsTransport_inv mS mT phi h1 hMul,
              ← rsTransport_poly8Eval mS mT phi h0 hAdd hMul,
              ← rsTransport_poly8Eval mS mT phi h0 hAdd hMul,
              ← rsTransport_inv mS mT phi h1 hMul,
              ← hMul, ← hMul, ← hMul]
        let corrS := (List.range n).map (fun j =>
          if decide (j ∈ rootsS) then
            y.getD j 0#8 ^^^ rsForneyMagnitude mS n fcr primS omS lamS j
          else
            y.getD j 0#8)
        let corrT := (List.range n).map (fun j =>
          if decide (j ∈ rootsT) then
            (y.map phi).getD j 0#8 ^^^ rsForneyMagnitude mT n fcr primT omT lamT j
          else
            (y.map phi).getD j 0#8)
        have hCorrMap : corrT = corrS.map phi := by
          dsimp only [corrT, corrS]
          rw [List.map_map]
          apply List.map_congr_left
          intro j _
          simp only [Function.comp_apply, rootsT, rootsS, hChienEq]
          rw [rsTransport_getD phi h0 y j, hForneyTr j]
          split
          · exact (hAdd _ _).symm
          · rfl
        have hOutDiff : rsOutsideDiffCount (y.map phi) corrT n erasures =
            rsOutsideDiffCount y corrS n erasures := by
          rw [hCorrMap]
          unfold rsOutsideDiffCount
          rw [List.countP_eq_length_filter, List.countP_eq_length_filter]
          congr 1
          apply List.filter_congr
          intro j _
          rw [rsTransport_getD phi h0 y j, rsTransport_getD phi h0 corrS j]
          congr 1
          by_cases heq : y.getD j 0#8 = corrS.getD j 0#8
          · rw [heq]; simp
          · have hpNe : phi (y.getD j 0#8) ≠ phi (corrS.getD j 0#8) :=
              fun hp => heq (hInj _ _ hp)
            rw [bne_iff_ne.mpr hpNe, bne_iff_ne.mpr heq]
        have hSynAll :
            (List.range r).all (fun i => rsSyndrome mT fcr primT corrT i == 0#8) =
            (List.range r).all (fun i => rsSyndrome mS fcr primS corrS i == 0#8) := by
          rw [hCorrMap]
          congr 1; funext i
          rw [← hSyndrome corrS i, hBeq0]
        change (if ((List.range r).all (fun i => rsSyndrome mT fcr primT corrT i == 0#8) &&
                    decide (2 * rsOutsideDiffCount (y.map phi) corrT n erasures + erasures.length ≤ r))
                then some corrT else none) =
               Option.map (List.map phi)
                 (if ((List.range r).all (fun i => rsSyndrome mS fcr primS corrS i == 0#8) &&
                      decide (2 * rsOutsideDiffCount y corrS n erasures + erasures.length ≤ r))
                  then some corrS else none)
        rw [hSynAll, hOutDiff, hCorrMap]
        split <;> rfl
      · rfl
    · rfl
  · rfl

/-- Theorem 18 (`rs_decode_transport`):
    Transporting wire bytes, generator roots, unit, and error magnitudes along any representation
    isomorphism `gf8Transport s t` commutes with `rsEncode` and `rsDecodeHard` (including erasure
    coordinates and failure/success status); in particular, `decode187 = phi_inv ∘ decode11D ∘ phi`
    and `encode187 = phi_inv ∘ encode11D ∘ phi` for CCSDS `0x187` (`prim = 11`) transported to
    `0x11D` (`prim = 146`) at equal `fcr`, while a default QR `0x11D` generator (`prim = 1`) does
    not match the transported root (`rsBeta kMod11D 146 != rsBeta kMod11D 1`). -/
theorem rs_decode_transport
    (n k fcr : Nat)
    (msg y : List (BitVec 8))
    (erasures : List Nat) :
    let phi := gf8Transport .poly187 .poly11D
    let phiInv := gf8Transport .poly11D .poly187
    let r := n - k
    phi (rsBeta kMod187 11) = rsBeta kMod11D 146 ∧
    phi (rsBeta kMod187 11) ≠ rsBeta kMod11D 1 ∧
    (rsEncode kMod187 fcr 11 r msg).map phi = rsEncode kMod11D fcr 146 r (msg.map phi) ∧
    (rsEncode kMod11D fcr 146 r (msg.map phi)).map phiInv = rsEncode kMod187 fcr 11 r msg ∧
    rsDecodeHard kMod11D n k fcr 146 (y.map phi) erasures =
      (rsDecodeHard kMod187 n k fcr 11 y erasures).map (List.map phi) ∧
    (rsDecodeHard kMod11D n k fcr 146 (y.map phi) erasures).map (List.map phiInv) =
      rsDecodeHard kMod187 n k fcr 11 y erasures := by
  dsimp only
  let phi := gf8Transport .poly187 .poly11D
  let phiInv := gf8Transport .poly11D .poly187
  have h0 : phi 0#8 = 0#8 := by
    unfold phi gf8Transport reprForward reprInverse
    simp [gfniQwordLane_zero]
  have h1 : phi 1#8 = 1#8 := (gf8_transport_groupoid .poly187 .poly11D .poly187 0#8 0#8).2.1
  have hAdd : ∀ a b, phi (a ^^^ b) = phi a ^^^ phi b :=
    fun a b => (gf8_transport_groupoid .poly187 .poly11D .poly187 a b).1
  have hMul : ∀ a b, phi (gf8Mul kMod187 a b) = gf8Mul kMod11D (phi a) (phi b) :=
    fun a b => (gf8_transport_groupoid .poly187 .poly11D .poly187 a b).2.2.1
  have hLeftInv : ∀ x, phiInv (phi x) = x :=
    fun x => (gf8_transport_groupoid .poly187 .poly11D .poly187 x 0#8).2.2.2.1
  have hInj : ∀ a b, phi a = phi b → a = b := by
    intro a b hab
    have h := congrArg phiInv hab
    rw [hLeftInv a, hLeftInv b] at h
    exact h
  have hBeta : phi (rsBeta kMod187 11) = rsBeta kMod11D 146 :=
    (gf8_transport_groupoid .poly187 .poly11D .poly187 0#8 0#8).2.2.2.2.2.2.2.2.2
  have hNotQr : phi (rsBeta kMod187 11) ≠ rsBeta kMod11D 1 := by
    rw [hBeta]
    have h146eq : rsBeta kMod11D 146 = gf8Pow kMod11D (rsBeta kMod11D 1) 146 := by
      unfold rsBeta; rw [gf8Pow_mul]
    have h1eq : rsBeta kMod11D 1 = gf8Pow kMod11D (rsBeta kMod11D 1) 1 := by
      rw [gf8Pow_one]
    rw [h146eq, h1eq]
    exact rsBeta_pow_inj (Or.inl rfl) (by decide : 1 < 255) (by decide : Nat.gcd 1 255 = 1)
      (by decide : (146 : Nat) ≠ 1) (by decide) (by decide)
  rcases rs_transport_general kMod187 kMod11D phi h0 h1 hAdd hMul hInj n k fcr 11 146 hBeta msg y erasures with
    ⟨hEnc, hDec⟩
  have hMapInv : ∀ ws : List (BitVec 8), (ws.map phi).map phiInv = ws := by
    intro ws
    rw [List.map_map]
    conv => rhs; rw [← List.map_id ws]
    apply List.map_congr_left
    intro x _; exact hLeftInv x
  have hEncInv : (rsEncode kMod11D fcr 146 (n - k) (msg.map phi)).map phiInv =
      rsEncode kMod187 fcr 11 (n - k) msg := by
    rw [← hEnc, hMapInv]
  have hDecInv : (rsDecodeHard kMod11D n k fcr 146 (y.map phi) erasures).map (List.map phiInv) =
      rsDecodeHard kMod187 n k fcr 11 y erasures := by
    rw [hDec]
    cases rsDecodeHard kMod187 n k fcr 11 y erasures with
    | none => rfl
    | some corr => simp [hMapInv]
  exact ⟨hBeta, hNotQr, hEnc, hEncInv, hDec, hDecInv⟩

end BobcatBounds
