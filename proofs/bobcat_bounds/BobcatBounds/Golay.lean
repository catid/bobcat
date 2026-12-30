/-
  BobcatBounds/Golay.lean
  M1 + Early-M2 M17 Extended Golay `(24,12)` & Turyn Soft-ML Theorems (Section 6.4):
    19 `golay_systematic_bijection` (M1 mandatory)
    20 `golay_spectrum_distance`    (M1 mandatory)
    21 `golay_doubly_even_self_dual`(M1 mandatory)
    22 `turyn_partition_bijective`  (M1 mandatory)
    23 `turyn_ml_optimal`           (M1 mandatory)
    24 `golay_bdd_exact`            (Early-M2 bonus)
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures
import BobcatBounds.GF8

namespace BobcatBounds

set_option maxRecDepth 200000
set_option maxHeartbeats 800000

/-! ### 1. Popcount Linearity, Subadditivity & Byte-Split Helpers -/

private theorem popcountAux_zero (w k : Nat) :
    bitVecPopcountAux (0#w) k = 0 := by
  induction k with
  | zero => rfl
  | succ n ih => simp [bitVecPopcountAux, ih]

theorem bitVecPopcount_zero (w : Nat) : bitVecPopcount (0#w) = 0 :=
  popcountAux_zero w w

private theorem popcountAux_xor_parity {w : Nat} (a b : BitVec w) (k : Nat) :
    bitVecPopcountAux (a ^^^ b) k % 2 = (bitVecPopcountAux a k + bitVecPopcountAux b k) % 2 := by
  induction k with
  | zero => rfl
  | succ n ih =>
    simp only [bitVecPopcountAux, BitVec.getLsbD_xor]
    cases a.getLsbD n <;> cases b.getLsbD n <;> simp <;> omega

theorem bitVecPopcount_xor_parity {w : Nat} (a b : BitVec w) :
    bitVecPopcount (a ^^^ b) % 2 = (bitVecPopcount a + bitVecPopcount b) % 2 :=
  popcountAux_xor_parity a b w

private theorem popcountAux_xor_le {w : Nat} (a b : BitVec w) (k : Nat) :
    bitVecPopcountAux (a ^^^ b) k ≤ bitVecPopcountAux a k + bitVecPopcountAux b k := by
  induction k with
  | zero => simp [bitVecPopcountAux]
  | succ n ih =>
    simp only [bitVecPopcountAux, BitVec.getLsbD_xor]
    cases a.getLsbD n <;> cases b.getLsbD n <;> simp <;> omega

theorem bitVecPopcount_xor_le {w : Nat} (a b : BitVec w) :
    bitVecPopcount (a ^^^ b) ≤ bitVecPopcount a + bitVecPopcount b :=
  popcountAux_xor_le a b w

private theorem parity23_zero : parity23 0#23 = false := by decide

private theorem parity23_xor (a b : BitVec 23) :
    parity23 (a ^^^ b) = xor (parity23 a) (parity23 b) := by
  unfold parity23
  have hp := bitVecPopcount_xor_parity a b
  have ha : bitVecPopcount a % 2 = 0 ∨ bitVecPopcount a % 2 = 1 := by omega
  have hb : bitVecPopcount b % 2 = 0 ∨ bitVecPopcount b % 2 = 1 := by omega
  rcases ha with h1 | h1 <;> rcases hb with h2 | h2
  · have hsum : (bitVecPopcount a + bitVecPopcount b) % 2 = 0 := by omega
    rw [hp, hsum, h1, h2]; rfl
  · have hsum : (bitVecPopcount a + bitVecPopcount b) % 2 = 1 := by omega
    rw [hp, hsum, h1, h2]; rfl
  · have hsum : (bitVecPopcount a + bitVecPopcount b) % 2 = 1 := by omega
    rw [hp, hsum, h1, h2]; rfl
  · have hsum : (bitVecPopcount a + bitVecPopcount b) % 2 = 0 := by omega
    rw [hp, hsum, h1, h2]; rfl

theorem dotF2_24_comm (u v : BitVec 24) : dotF2_24 u v = dotF2_24 v u := by
  unfold dotF2_24
  rw [BitVec.and_comm]

theorem dotF2_24_zero_right (u : BitVec 24) : dotF2_24 u 0#24 = false := by
  unfold dotF2_24
  simp [bitVecPopcount_zero]

theorem dotF2_24_zero_left (v : BitVec 24) : dotF2_24 0#24 v = false := by
  rw [dotF2_24_comm, dotF2_24_zero_right]

theorem dotF2_24_xor_right (u a b : BitVec 24) :
    dotF2_24 u (a ^^^ b) = xor (dotF2_24 u a) (dotF2_24 u b) := by
  unfold dotF2_24
  have hand : u &&& (a ^^^ b) = (u &&& a) ^^^ (u &&& b) := by
    rw [BitVec.and_comm, bv_and_xor, BitVec.and_comm a u, BitVec.and_comm b u]
  rw [hand]
  have hp := bitVecPopcount_xor_parity (u &&& a) (u &&& b)
  have ha : bitVecPopcount (u &&& a) % 2 = 0 ∨ bitVecPopcount (u &&& a) % 2 = 1 := by omega
  have hb : bitVecPopcount (u &&& b) % 2 = 0 ∨ bitVecPopcount (u &&& b) % 2 = 1 := by omega
  rcases ha with h1 | h1 <;> rcases hb with h2 | h2
  · have hs : (bitVecPopcount (u &&& a) + bitVecPopcount (u &&& b)) % 2 = 0 := by omega
    rw [hp, hs, h1, h2]; rfl
  · have hs : (bitVecPopcount (u &&& a) + bitVecPopcount (u &&& b)) % 2 = 1 := by omega
    rw [hp, hs, h1, h2]; rfl
  · have hs : (bitVecPopcount (u &&& a) + bitVecPopcount (u &&& b)) % 2 = 1 := by omega
    rw [hp, hs, h1, h2]; rfl
  · have hs : (bitVecPopcount (u &&& a) + bitVecPopcount (u &&& b)) % 2 = 0 := by omega
    rw [hp, hs, h1, h2]; rfl

theorem dotF2_24_xor_left (a b v : BitVec 24) :
    dotF2_24 (a ^^^ b) v = xor (dotF2_24 a v) (dotF2_24 b v) := by
  rw [dotF2_24_comm, dotF2_24_xor_right, dotF2_24_comm v a, dotF2_24_comm v b]

/-! ### 2. Theorem 19: `golay_systematic_bijection` -/

private theorem m17Cyc23_zero : m17Cyc23 0#12 = 0#23 := by decide

private theorem polyMod23By11Aux_xor (g23 : BitVec 23) (k : Nat) (u v : BitVec 23) :
    polyMod23By11Aux g23 k (u ^^^ v) = polyMod23By11Aux g23 k u ^^^ polyMod23By11Aux g23 k v := by
  induction k generalizing u v with
  | zero => rfl
  | succ n ih =>
    simp only [polyMod23By11Aux, bvBitMask_eq_ite]
    have hcond : ((u ^^^ v) ^^^ (if (u ^^^ v).getLsbD (11 + n) then g23 <<< n else 0#23)) =
        (u ^^^ (if u.getLsbD (11 + n) then g23 <<< n else 0#23)) ^^^
        (v ^^^ (if v.getLsbD (11 + n) then g23 <<< n else 0#23)) := by
      rw [bv_ite_xor_bit]
      exact bv_xor_xor_comm _ _ _ _
    rw [hcond, ih]

private theorem m17Cyc23_xor (m1 m2 : BitVec 12) :
    m17Cyc23 (m1 ^^^ m2) = m17Cyc23 m1 ^^^ m17Cyc23 m2 := by
  unfold m17Cyc23
  dsimp only
  rw [bv_zeroExtend_xor, bv_shiftLeft_xor, polyMod23By11Aux_xor, bv_and_xor]
  exact bv_xor_xor_comm _ _ _ _

private theorem shift1_or_bit_xor (a b : BitVec 23) (pa pb : Bool) :
    (((a ^^^ b).zeroExtend 24 <<< 1) ||| (if xor pa pb then 1#24 else 0#24)) =
      ((a.zeroExtend 24 <<< 1) ||| (if pa then 1#24 else 0#24)) ^^^
      ((b.zeroExtend 24 <<< 1) ||| (if pb then 1#24 else 0#24)) := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  by_cases hi0 : i = 0
  · subst hi0
    cases pa <;> cases pb <;> simp
  · have h1 : (1#24).getLsbD i = false := by
      rw [BitVec.getLsbD_ofNat]
      cases i with
      | zero => exact False.elim (hi0 rfl)
      | succ k => simp [Nat.testBit_succ]
    have hdec0 : decide (i = 0) = false := decide_eq_false hi0
    have hi23 : decide (i - 1 < 24) = true := decide_eq_true (by omega)
    cases pa <;> cases pb <;>
      (simp only [BitVec.getLsbD_or, BitVec.getLsbD_xor, BitVec.getLsbD_shiftLeft,
                  BitVec.zeroExtend_eq_setWidth, BitVec.getLsbD_setWidth, hi];
       cases a.getLsbD (i - 1) <;> cases b.getLsbD (i - 1) <;> simp [h1, hdec0, hi23])

theorem m17GolayEncode_zero : m17GolayEncode 0#12 = 0#24 := by decide

theorem m17GolayEncode_xor (m1 m2 : BitVec 12) :
    m17GolayEncode (m1 ^^^ m2) = m17GolayEncode m1 ^^^ m17GolayEncode m2 := by
  unfold m17GolayEncode
  dsimp only
  rw [m17Cyc23_xor, parity23_xor]
  exact shift1_or_bit_xor (m17Cyc23 m1) (m17Cyc23 m2) (parity23 (m17Cyc23 m1)) (parity23 (m17Cyc23 m2))

private theorem extractHi12_xor (a b : BitVec 24) :
    (a ^^^ b).extractLsb' 12 12 = a.extractLsb' 12 12 ^^^ b.extractLsb' 12 12 := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp [hi]

theorem m17GolayEncode_extractHi (m : BitVec 12) :
    (m17GolayEncode m).extractLsb' 12 12 = m := by
  have hb : (List.range 12).all (fun i =>
      (m17GolayEncode (bvBasis 12 i)).extractLsb' 12 12 == bvBasis 12 i) = true := by
    decide
  exact f2_linear_eq_of_basis
    (fun z => (m17GolayEncode z).extractLsb' 12 12)
    (fun z => z)
    (by decide)
    rfl
    (fun a b => by rw [m17GolayEncode_xor, extractHi12_xor])
    (fun _ _ => rfl)
    (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
    m

/-- Theorem 19 (`golay_systematic_bijection`):
    M17 Extended Golay `(24,12)` encoding is `F_2`-linear, extracts back to its exact 12 input
    bits (hence is injective on `BitVec 12`), maps `m = 1` to `0x0018eb`, and its twelve unit
    parity rows equal the pinned `libm17` table `kM17PinnedParityRow`. -/
theorem golay_systematic_bijection (m m1 m2 : BitVec 12) :
    m17GolayEncode 0#12 = 0#24 ∧
    m17GolayEncode (m1 ^^^ m2) = m17GolayEncode m1 ^^^ m17GolayEncode m2 ∧
    (m17GolayEncode m).extractLsb' 12 12 = m ∧
    (m17GolayEncode m1 = m17GolayEncode m2 → m1 = m2) ∧
    m17GolayEncode 0x001#12 = 0x0018eb#24 ∧
    (∀ j : Fin 12, (m17GolayEncode (bvBasis 12 j.val)).truncate 12 = kM17PinnedParityRow j) := by
  have hinj : m17GolayEncode m1 = m17GolayEncode m2 → m1 = m2 := by
    intro heq
    have h1 := m17GolayEncode_extractHi m1
    have h2 := m17GolayEncode_extractHi m2
    rw [heq] at h1
    exact h1.symm.trans h2
  have hrows : ∀ j : Fin 12, (m17GolayEncode (bvBasis 12 j.val)).truncate 12 = kM17PinnedParityRow j := by
    decide
  exact ⟨m17GolayEncode_zero, m17GolayEncode_xor m1 m2, m17GolayEncode_extractHi m,
         hinj, by decide, hrows⟩

/-! ### 3. Theorem 20: `golay_spectrum_distance` (64-Chunk Certified Histogram) -/

/-- Branchless SWAR popcount on `BitVec 8` and 3-byte sum on `BitVec 24` for fast kernel evaluation. -/
private def swarPop8 (b : BitVec 8) : Nat :=
  let value_1 := (b &&& 0x55#8) + ((b >>> 1) &&& 0x55#8)
  let value_2 := (value_1 &&& 0x33#8) + ((value_1 >>> 2) &&& 0x33#8)
  let v3 := (value_2 + (value_2 >>> 4)) &&& 0x0F#8
  v3.toNat

private def swarPop24 (v : BitVec 24) : Nat :=
  swarPop8 (v.truncate 8) +
  swarPop8 ((v >>> 8).truncate 8) +
  swarPop8 ((v >>> 16).truncate 8)

private theorem swarPop8_eq_popcount (b : BitVec 8) :
    swarPop8 b = bitVecPopcount b := by
  have hall : (List.range 256).all (fun k =>
      swarPop8 (BitVec.ofNat 8 k) == bitVecPopcount (BitVec.ofNat 8 k)) = true := by
    decide
  have hb_lt : b.toNat < 256 := b.isLt
  have hhit := of_range_all hall b.toNat hb_lt
  have h_of : BitVec.ofNat 8 b.toNat = b := by
    apply BitVec.eq_of_toNat_eq; simp
  change (swarPop8 (BitVec.ofNat 8 b.toNat) == bitVecPopcount (BitVec.ofNat 8 b.toNat)) = true at hhit
  rw [h_of] at hhit
  exact beq_iff_eq.mp hhit

private theorem popcountAux_split8 (v : BitVec 24) (base : Nat) (_hbase : base + 8 ≤ 24) :
    bitVecPopcountAux v (base + 8) =
      bitVecPopcountAux v base + bitVecPopcount ((v >>> base).truncate 8) := by
  unfold bitVecPopcount
  have hstep : ∀ k, k ≤ 8 →
      bitVecPopcountAux v (base + k) =
        bitVecPopcountAux v base + bitVecPopcountAux ((v >>> base).truncate 8) k := by
    intro k hk
    induction k with
    | zero => simp [bitVecPopcountAux]
    | succ n ih =>
      have hadd : base + (n + 1) = (base + n) + 1 := by omega
      rw [hadd]
      simp only [bitVecPopcountAux, ih (by omega)]
      have hbit : ((v >>> base).truncate 8).getLsbD n = v.getLsbD (base + n) := by
        have hn8 : n < 8 := by omega
        rw [BitVec.truncate_eq_setWidth, BitVec.getLsbD_setWidth]
        simp [hn8, Nat.add_comm base n]
      rw [hbit]
      omega
  exact hstep 8 (Nat.le_refl 8)

private theorem swarPop24_eq_popcount (v : BitVec 24) :
    swarPop24 v = bitVecPopcount v := by
  unfold swarPop24
  rw [swarPop8_eq_popcount, swarPop8_eq_popcount, swarPop8_eq_popcount]
  change bitVecPopcount (v.truncate 8) +
         bitVecPopcount ((v >>> 8).truncate 8) +
         bitVecPopcount ((v >>> 16).truncate 8) =
         bitVecPopcountAux v (16 + 8)
  rw [popcountAux_split8 v 16 (by decide)]
  change _ = (bitVecPopcountAux v (8 + 8)) + _
  rw [popcountAux_split8 v 8 (by decide)]
  change _ = ((bitVecPopcountAux v (0 + 8)) + _) + _
  rw [popcountAux_split8 v 0 (by decide)]
  have hv0 : (v >>> 0) = v := by simp
  rw [hv0]
  simp [bitVecPopcountAux]

/-- Direct branchless 12-row generator matrix encoder equal to `m17GolayEncode`. -/
private def m17FastGenRow : Nat → BitVec 24
  | 0  => 0x0018eb#24 | 1  => 0x00293e#24 | 2  => 0x004a97#24 | 3  => 0x008dc6#24
  | 4  => 0x010367#24 | 5  => 0x0206cd#24 | 6  => 0x040d99#24 | 7  => 0x0803da#24
  | 8  => 0x1007b4#24 | 9  => 0x200f68#24 | 10 => 0x40063b#24 | _  => 0x800c75#24

private def m17FastEncode (m : BitVec 12) : BitVec 24 :=
  (bvBitMask m 0  24 &&& m17FastGenRow 0)  ^^^
  (bvBitMask m 1  24 &&& m17FastGenRow 1)  ^^^
  (bvBitMask m 2  24 &&& m17FastGenRow 2)  ^^^
  (bvBitMask m 3  24 &&& m17FastGenRow 3)  ^^^
  (bvBitMask m 4  24 &&& m17FastGenRow 4)  ^^^
  (bvBitMask m 5  24 &&& m17FastGenRow 5)  ^^^
  (bvBitMask m 6  24 &&& m17FastGenRow 6)  ^^^
  (bvBitMask m 7  24 &&& m17FastGenRow 7)  ^^^
  (bvBitMask m 8  24 &&& m17FastGenRow 8)  ^^^
  (bvBitMask m 9  24 &&& m17FastGenRow 9)  ^^^
  (bvBitMask m 10 24 &&& m17FastGenRow 10) ^^^
  (bvBitMask m 11 24 &&& m17FastGenRow 11)

private theorem m17FastEncode_xor (a b : BitVec 12) :
    m17FastEncode (a ^^^ b) = m17FastEncode a ^^^ m17FastEncode b := by
  unfold m17FastEncode
  simp only [bvBitMask_eq_ite, bv_ite_xor_bit]
  ac_rfl

private theorem m17GolayEncode_eq_fast (m : BitVec 12) :
    m17GolayEncode m = m17FastEncode m := by
  have hb : (List.range 12).all (fun i =>
      m17GolayEncode (bvBasis 12 i) == m17FastEncode (bvBasis 12 i)) = true := by
    decide
  exact f2_linear_eq_of_basis
    m17GolayEncode m17FastEncode
    m17GolayEncode_zero (by decide)
    m17GolayEncode_xor m17FastEncode_xor
    (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
    m

/-- Packed 5-bin histogram `(c0, c8, c12, c16, c24, cOther)` over a 64-word chunk `c in 0..63`. -/
private def golayChunkHist64 (chunk : Nat) : Nat × Nat × Nat × Nat × Nat × Nat :=
  (List.range 64).foldl
    (fun (c0, c8, c12, c16, c24, cOther) off =>
      let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off)))
      if w == 0 then (c0 + 1, c8, c12, c16, c24, cOther)
      else if w == 8 then (c0, c8 + 1, c12, c16, c24, cOther)
      else if w == 12 then (c0, c8, c12 + 1, c16, c24, cOther)
      else if w == 16 then (c0, c8, c12, c16 + 1, c24, cOther)
      else if w == 24 then (c0, c8, c12, c16, c24 + 1, cOther)
      else (c0, c8, c12, c16, c24, cOther + 1))
    (0, 0, 0, 0, 0, 0)

private def golaySumChunks64 : Nat × Nat × Nat × Nat × Nat × Nat :=
  (List.range 64).foldl
    (fun (a0, a8, a12, a16, a24, aOth) c =>
      let (b0, b8, b12, b16, b24, bOth) := golayChunkHist64 c
      (a0 + b0, a8 + b8, a12 + b12, a16 + b16, a24 + b24, aOth + bOth))
    (0, 0, 0, 0, 0, 0)

private theorem golaySumChunks64_certified :
    golaySumChunks64 = (1, 759, 2576, 759, 1, 0) := by
  decide

private def fastWeightCountChunk (chunk w : Nat) : Nat :=
  (List.range 64).countP (fun off => swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) == w)

private def fastWeightCount64x64 (w : Nat) : Nat :=
  (List.range 64).foldl (fun acc c => acc + fastWeightCountChunk c w) 0

private theorem range_mul_split (chunks step : Nat) (p : Nat → Bool) :
    (List.range (chunks * step)).countP p =
      (List.range chunks).foldl
        (fun acc c => acc + (List.range step).countP (fun off => p (c * step + off)))
        0 := by
  induction chunks with
  | zero => simp
  | succ m ih =>
    have hmul : (m + 1) * step = m * step + step := Nat.succ_mul m step
    rw [hmul, List.range_add, List.countP_append, List.countP_map, ih]
    rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
    rfl

private theorem golayWeightCount_eq_fast64x64 (w : Nat) :
    golayWeightCount4096 w = fastWeightCount64x64 w := by
  unfold golayWeightCount4096 fastWeightCount64x64 fastWeightCountChunk
  have hcongr :
      (List.range 4096).countP (fun k => bitVecPopcount (m17GolayEncode (BitVec.ofNat 12 k)) == w) =
      (List.range (64 * 64)).countP (fun k => swarPop24 (m17FastEncode (BitVec.ofNat 12 k)) == w) := by
    change (List.range 4096).countP (fun k => bitVecPopcount (m17GolayEncode (BitVec.ofNat 12 k)) == w) =
           (List.range 4096).countP (fun k => swarPop24 (m17FastEncode (BitVec.ofNat 12 k)) == w)
    congr 1
    funext k
    rw [m17GolayEncode_eq_fast, swarPop24_eq_popcount]
  rw [hcongr]
  exact range_mul_split 64 64 (fun k => swarPop24 (m17FastEncode (BitVec.ofNat 12 k)) == w)

private theorem golayChunkHist64_counts (chunk : Nat) :
    golayChunkHist64 chunk =
      (fastWeightCountChunk chunk 0,
       fastWeightCountChunk chunk 8,
       fastWeightCountChunk chunk 12,
       fastWeightCountChunk chunk 16,
       fastWeightCountChunk chunk 24,
       (List.range 64).countP (fun off =>
         let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off)))
         !(w == 0 || w == 8 || w == 12 || w == 16 || w == 24))) := by
  unfold golayChunkHist64 fastWeightCountChunk
  have hgen : ∀ (xs : List Nat) (c0 c8 c12 c16 c24 cO : Nat),
      xs.foldl
        (fun (a0, a8, a12, a16, a24, aO) off =>
          let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off)))
          if w == 0 then (a0 + 1, a8, a12, a16, a24, aO)
          else if w == 8 then (a0, a8 + 1, a12, a16, a24, aO)
          else if w == 12 then (a0, a8, a12 + 1, a16, a24, aO)
          else if w == 16 then (a0, a8, a12, a16 + 1, a24, aO)
          else if w == 24 then (a0, a8, a12, a16, a24 + 1, aO)
          else (a0, a8, a12, a16, a24, aO + 1))
        (c0, c8, c12, c16, c24, cO) =
      (c0 + xs.countP (fun off => swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) == 0),
       c8 + xs.countP (fun off => swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) == 8),
       c12 + xs.countP (fun off => swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) == 12),
       c16 + xs.countP (fun off => swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) == 16),
       c24 + xs.countP (fun off => swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) == 24),
       cO + xs.countP (fun off =>
         let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off)))
         !(w == 0 || w == 8 || w == 12 || w == 16 || w == 24))) := by
    intro xs
    induction xs with
    | nil => intros; simp
    | cons off rest ih =>
      intro c0 c8 c12 c16 c24 cO
      simp only [List.foldl_cons, List.countP_cons]
      rw [ih]
      generalize swarPop24 (m17FastEncode (BitVec.ofNat 12 (chunk * 64 + off))) = v
      by_cases h0 : v = 0
      · subst h0
        simp only [Prod.mk.injEq]
        exact ⟨by simp; omega, by simp, by simp, by simp, by simp, by simp⟩
      · by_cases h8 : v = 8
        · subst h8
          simp only [Prod.mk.injEq]
          exact ⟨by simp, by simp; omega, by simp, by simp, by simp, by simp⟩
        · by_cases h12 : v = 12
          · subst h12
            simp only [Prod.mk.injEq]
            exact ⟨by simp, by simp, by simp; omega, by simp, by simp, by simp⟩
          · by_cases h16 : v = 16
            · subst h16
              simp only [Prod.mk.injEq]
              exact ⟨by simp, by simp, by simp, by simp; omega, by simp, by simp⟩
            · by_cases h24 : v = 24
              · subst h24
                simp only [Prod.mk.injEq]
                exact ⟨by simp, by simp, by simp, by simp, by simp; omega, by simp⟩
              · have hn0  : (v == 0)  = false := beq_false_of_ne h0
                have hn8  : (v == 8)  = false := beq_false_of_ne h8
                have hn12 : (v == 12) = false := beq_false_of_ne h12
                have hn16 : (v == 16) = false := beq_false_of_ne h16
                have hn24 : (v == 24) = false := beq_false_of_ne h24
                rw [hn0, hn8, hn12, hn16, hn24]
                simp only [Bool.false_eq_true, Bool.or_false, Bool.not_false, ↓reduceIte, Prod.mk.injEq]
                exact ⟨by omega, by omega, by omega, by omega, by omega, by omega⟩
  have h := hgen (List.range 64) 0 0 0 0 0 0
  simp only [Nat.zero_add] at h
  exact h

private theorem golaySumChunks64_eq_fast64x64 :
    golaySumChunks64 =
      (fastWeightCount64x64 0,
       fastWeightCount64x64 8,
       fastWeightCount64x64 12,
       fastWeightCount64x64 16,
       fastWeightCount64x64 24,
       (List.range 64).foldl
         (fun acc c => acc + (List.range 64).countP (fun off =>
           let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (c * 64 + off)))
           !(w == 0 || w == 8 || w == 12 || w == 16 || w == 24)))
         0) := by
  unfold golaySumChunks64 fastWeightCount64x64
  have hgen : ∀ n,
      (List.range n).foldl
        (fun (a0, a8, a12, a16, a24, aOth) c =>
          let (b0, b8, b12, b16, b24, bOth) := golayChunkHist64 c
          (a0 + b0, a8 + b8, a12 + b12, a16 + b16, a24 + b24, aOth + bOth))
        (0, 0, 0, 0, 0, 0) =
      ((List.range n).foldl (fun acc c => acc + fastWeightCountChunk c 0) 0,
       (List.range n).foldl (fun acc c => acc + fastWeightCountChunk c 8) 0,
       (List.range n).foldl (fun acc c => acc + fastWeightCountChunk c 12) 0,
       (List.range n).foldl (fun acc c => acc + fastWeightCountChunk c 16) 0,
       (List.range n).foldl (fun acc c => acc + fastWeightCountChunk c 24) 0,
       (List.range n).foldl
         (fun acc c => acc + (List.range 64).countP (fun off =>
           let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (c * 64 + off)))
           !(w == 0 || w == 8 || w == 12 || w == 16 || w == 24)))
         0) := by
    intro n
    induction n with
    | zero => rfl
    | succ k ih =>
      simp only [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
      rw [ih, golayChunkHist64_counts k]
      rfl
  exact hgen 64

private theorem fastWeightCount_at_pins :
    fastWeightCount64x64 0 = 1 ∧
    fastWeightCount64x64 8 = 759 ∧
    fastWeightCount64x64 12 = 2576 ∧
    fastWeightCount64x64 16 = 759 ∧
    fastWeightCount64x64 24 = 1 ∧
    (List.range 64).foldl
      (fun acc c => acc + (List.range 64).countP (fun off =>
        let w := swarPop24 (m17FastEncode (BitVec.ofNat 12 (c * 64 + off)))
        !(w == 0 || w == 8 || w == 12 || w == 16 || w == 24)))
      0 = 0 := by
  have h := golaySumChunks64_certified.symm.trans golaySumChunks64_eq_fast64x64
  injection h with h0 hrest1
  injection hrest1 with h8 hrest2
  injection hrest2 with h12 hrest3
  injection hrest3 with h16 hrest4
  injection hrest4 with h24 hOth
  exact ⟨h0.symm, h8.symm, h12.symm, h16.symm, h24.symm, hOth.symm⟩

private theorem foldl_sum_eq_zero_each :
    ∀ {n : Nat} {f : Nat → Nat},
      (List.range n).foldl (fun acc c => acc + f c) 0 = 0 →
      ∀ c, c < n → f c = 0 := by
  intro n f
  induction n with
  | zero => intro _ _ hc; omega
  | succ k ih =>
    rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
    intro hsum c hc
    have h0 : (List.range k).foldl (fun acc x => acc + f x) 0 = 0 ∧ f k = 0 := by omega
    by_cases hck : c < k
    · exact ih h0.1 c hck
    · have heq : c = k := by omega
      subst heq; exact h0.2

theorem m17_nonzero_weight_in_spectrum (m : BitVec 12) (hm : m ≠ 0#12) :
    let w := bitVecPopcount (m17GolayEncode m)
    w = 8 ∨ w = 12 ∨ w = 16 ∨ w = 24 := by
  dsimp only
  rw [m17GolayEncode_eq_fast, ← swarPop24_eq_popcount]
  have hk_lt : m.toNat < 4096 := m.isLt
  have hk_ne0 : m.toNat ≠ 0 := by
    intro h0; apply hm; exact BitVec.eq_of_toNat_eq h0
  let c := m.toNat / 64
  let off := m.toNat % 64
  have hc_lt : c < 64 := by omega
  have hoff_lt : off < 64 := by omega
  have hdecomp : c * 64 + off = m.toNat := by omega
  have h_of : BitVec.ofNat 12 m.toNat = m := by
    apply BitVec.eq_of_toNat_eq; simp
  -- Every word has `w in {0, 8, 12, 16, 24}`, and only `m = 0` has `w = 0` (since `c0 = 1` and `m = 0` has weight 0!)
  have hc_oth0 := foldl_sum_eq_zero_each fastWeightCount_at_pins.2.2.2.2.2 c hc_lt
  have hoff_not_oth := List.countP_eq_zero.mp hc_oth0 off (List.mem_range.mpr hoff_lt)
  dsimp only at hoff_not_oth
  rw [hdecomp, h_of] at hoff_not_oth
  have hw_not0 : swarPop24 (m17FastEncode m) ≠ 0 := by
    intro hw0
    rw [swarPop24_eq_popcount, ← m17GolayEncode_eq_fast] at hw0
    -- If weight of `m17GolayEncode m` is 0, every bit of `m17GolayEncode m` is false, hence its high 12 bits `= m` are 0!
    have hall0 : ∀ i, i < 24 → (m17GolayEncode m).getLsbD i = false := by
      have haux : ∀ k, bitVecPopcountAux (m17GolayEncode m) k = 0 →
          ∀ i, i < k → (m17GolayEncode m).getLsbD i = false := by
        intro k
        induction k with
        | zero => intro _ _ hi; omega
        | succ n ih =>
          simp only [bitVecPopcountAux]
          intro hsum i hi
          cases hbit : (m17GolayEncode m).getLsbD n
          · simp only [hbit, Bool.false_eq_true, ↓reduceIte, Nat.add_zero] at hsum
            by_cases hin : i < n
            · exact ih hsum i hin
            · have heq : i = n := by omega
              subst heq; exact hbit
          · simp [hbit] at hsum
      exact haux 24 hw0
    apply hm
    rw [← m17GolayEncode_extractHi m]
    apply BitVec.eq_of_getLsbD_eq
    intro j hj
    simp [hj, hall0 (12 + j) (by omega)]
  have hbeq0 : (swarPop24 (m17FastEncode m) == 0) = false := beq_false_of_ne hw_not0
  rw [hbeq0, Bool.false_or] at hoff_not_oth
  cases hb : (swarPop24 (m17FastEncode m) == 8 ||
              swarPop24 (m17FastEncode m) == 12 ||
              swarPop24 (m17FastEncode m) == 16 ||
              swarPop24 (m17FastEncode m) == 24)
  · rw [hb] at hoff_not_oth
    exact False.elim (hoff_not_oth rfl)
  · simp only [Bool.or_eq_true, beq_iff_eq] at hb
    rcases hb with ((h8 | h12) | h16) | h24
    · exact Or.inl h8
    · exact Or.inr (Or.inl h12)
    · exact Or.inr (Or.inr (Or.inl h16))
    · exact Or.inr (Or.inr (Or.inr h24))

/-- Theorem 20 (`golay_spectrum_distance`):
    Across all 4096 12-bit inputs, M17 Extended Golay `(24,12)` codeword weights equal
    `1, 759, 2576, 759, 1` at weights `0, 8, 12, 16, 24` and `0` at every other weight, and the
    exact minimum nonzero weight and pairwise codeword Hamming distance is `8`. -/
theorem golay_spectrum_distance :
    (∀ w : Nat, golayWeightCount4096 w = kGolayExpectedWeightCount w) ∧
    (∀ m : BitVec 12, m ≠ 0#12 → 8 ≤ bitVecPopcount (m17GolayEncode m)) ∧
    (∀ m1 m2 : BitVec 12, m1 ≠ m2 → 8 ≤ hammingDist24 (m17GolayEncode m1) (m17GolayEncode m2)) ∧
    bitVecPopcount (m17GolayEncode 0x001#12) = 8 := by
  have hmin_wt : ∀ m : BitVec 12, m ≠ 0#12 → 8 ≤ bitVecPopcount (m17GolayEncode m) := by
    intro m hm
    rcases m17_nonzero_weight_in_spectrum m hm with h | h | h | h <;> omega
  have hmin_dist : ∀ m1 m2 : BitVec 12, m1 ≠ m2 →
      8 ≤ hammingDist24 (m17GolayEncode m1) (m17GolayEncode m2) := by
    intro m1 m2 hne
    unfold hammingDist24
    rw [← m17GolayEncode_xor]
    apply hmin_wt (m1 ^^^ m2)
    intro hxor0
    have heq : m1 = m2 := by
      calc
        m1 = m1 ^^^ 0#12 := by simp
        _ = m1 ^^^ (m1 ^^^ m2) := by rw [← hxor0]
        _ = m2 := by rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor]
    exact hne heq
  refine ⟨?_, hmin_wt, hmin_dist, by decide⟩
  intro w
  rw [golayWeightCount_eq_fast64x64 w]
  unfold kGolayExpectedWeightCount
  by_cases hw0 : w = 0
  · subst hw0; simp [fastWeightCount_at_pins.1]
  · by_cases hw8 : w = 8
    · subst hw8; simp [fastWeightCount_at_pins.2.1]
    · by_cases hw12 : w = 12
      · subst hw12; simp [fastWeightCount_at_pins.2.2.1]
      · by_cases hw16 : w = 16
        · subst hw16; simp [fastWeightCount_at_pins.2.2.2.1]
        · by_cases hw24 : w = 24
          · subst hw24; simp [fastWeightCount_at_pins.2.2.2.2.1]
          · have hnot : (w == 0) = false ∧ (w == 8) = false ∧ (w == 12) = false ∧
                        (w == 16) = false ∧ (w == 24) = false :=
              ⟨beq_false_of_ne hw0, beq_false_of_ne hw8, beq_false_of_ne hw12,
               beq_false_of_ne hw16, beq_false_of_ne hw24⟩
            simp only [hnot.1, hnot.2.1, hnot.2.2.1, hnot.2.2.2.1, hnot.2.2.2.2,
                       Bool.false_eq_true, ↓reduceIte]
            -- Every codeword weight is in `{0, 8, 12, 16, 24}`, so `countP (== w)` is 0 on every chunk
            have hchunk0 : ∀ c, c < 64 → fastWeightCountChunk c w = 0 := by
              intro c hc
              unfold fastWeightCountChunk
              apply List.countP_eq_zero.mpr
              intro off _hoff
              simp only [Bool.not_eq_true]
              let m := BitVec.ofNat 12 (c * 64 + off)
              change (swarPop24 (m17FastEncode m) == w) = false
              rw [swarPop24_eq_popcount, ← m17GolayEncode_eq_fast]
              by_cases hm0 : m = 0#12
              · rw [hm0, m17GolayEncode_zero, bitVecPopcount_zero]
                exact beq_false_of_ne (Ne.symm hw0)
              · rcases m17_nonzero_weight_in_spectrum m hm0 with h | h | h | h <;>
                  (rw [h]; exact beq_false_of_ne (Ne.symm ‹_›))
            unfold fastWeightCount64x64
            have hfold0 : ∀ n, n ≤ 64 →
                (List.range n).foldl (fun acc c => acc + fastWeightCountChunk c w) 0 = 0 := by
              intro n hn
              induction n with
              | zero => rfl
              | succ k ih =>
                rw [List.range_succ, List.foldl_append, List.foldl_cons, List.foldl_nil]
                rw [ih (by omega), hchunk0 k (by omega)]
            exact hfold0 64 (Nat.le_refl 64)

/-! ### 4. Theorem 21: `golay_doubly_even_self_dual` -/

private def fastDotF2_24 (u v : BitVec 24) : Bool :=
  swarPop24 (u &&& v) % 2 == 1

private theorem fastDotF2_24_eq (u v : BitVec 24) : fastDotF2_24 u v = dotF2_24 u v := by
  unfold fastDotF2_24 dotF2_24
  rw [swarPop24_eq_popcount]

private theorem basis_rows_self_orthogonal :
    (List.range 12).all (fun i =>
      (List.range 12).all (fun j =>
        !fastDotF2_24 (m17FastEncode (bvBasis 12 i)) (m17FastEncode (bvBasis 12 j)))) = true := by
  decide

/-- Orthogonal `12x12` parity reconstruction `P^T * P = I_{12}` certified on 12 basis vectors! -/
private def m17ParityReconstruct (r : BitVec 12) : BitVec 12 :=
  let v24 := r.zeroExtend 24
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 0))  then (m17FastGenRow 0).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 1))  then (m17FastGenRow 1).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 2))  then (m17FastGenRow 2).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 3))  then (m17FastGenRow 3).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 4))  then (m17FastGenRow 4).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 5))  then (m17FastGenRow 5).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 6))  then (m17FastGenRow 6).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 7))  then (m17FastGenRow 7).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 8))  then (m17FastGenRow 8).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 9))  then (m17FastGenRow 9).truncate 12  else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 10)) then (m17FastGenRow 10).truncate 12 else 0#12) ^^^
  (if dotF2_24 v24 (m17FastEncode (bvBasis 12 11)) then (m17FastGenRow 11).truncate 12 else 0#12)

private theorem m17ParityReconstruct_id (r : BitVec 12) :
    m17ParityReconstruct r = r := by
  have hb : (List.range 12).all (fun i =>
      m17ParityReconstruct (bvBasis 12 i) == bvBasis 12 i) = true := by
    decide
  have hite_xor : ∀ (b1 b2 : Bool) (row : BitVec 12),
      (if xor b1 b2 then row else 0#12) = (if b1 then row else 0#12) ^^^ (if b2 then row else 0#12) := by
    intro b1 b2 row; cases b1 <;> cases b2 <;> simp
  exact f2_linear_eq_of_basis
    m17ParityReconstruct
    (fun z => z)
    (by unfold m17ParityReconstruct; simp [dotF2_24_zero_left])
    rfl
    (fun a b => by
      unfold m17ParityReconstruct
      dsimp only
      simp only [bv_zeroExtend_xor, dotF2_24_xor_left, hite_xor]
      ac_rfl)
    (fun _ _ => rfl)
    (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
    r

/-- Theorem 21 (`golay_doubly_even_self_dual`):
    Every M17 Extended Golay `(24,12)` codeword has Hamming weight divisible by `4`, and the
    `24`-bit vectors orthogonal over `F_2` to every codeword are precisely the codewords (`C^\perp = C`). -/
theorem golay_doubly_even_self_dual :
    (∀ m : BitVec 12, bitVecPopcount (m17GolayEncode m) % 4 = 0) ∧
    (∀ v : BitVec 24, IsOrthogonalToM17 v ↔ IsM17Codeword v) := by
  have hdiv4 : ∀ m : BitVec 12, bitVecPopcount (m17GolayEncode m) % 4 = 0 := by
    intro m
    by_cases hm0 : m = 0#12
    · rw [hm0, m17GolayEncode_zero, bitVecPopcount_zero]
    · rcases m17_nonzero_weight_in_spectrum m hm0 with h | h | h | h <;> omega
  have hcode_orth : ∀ m1 m2 : BitVec 12,
      dotF2_24 (m17GolayEncode m1) (m17GolayEncode m2) = false := by
    have hbasis_m2 : ∀ i, i < 12 → ∀ m2 : BitVec 12,
        dotF2_24 (m17GolayEncode (bvBasis 12 i)) (m17GolayEncode m2) = false := by
      intro i hi m2
      have hlin := f2_linear_eq_of_basis
        (fun z => if dotF2_24 (m17GolayEncode (bvBasis 12 i)) (m17GolayEncode z) then 1#1 else 0#1)
        (fun _ => 0#1)
        (by rw [m17GolayEncode_zero, dotF2_24_zero_right]; rfl)
        rfl
        (fun a b => by
          rw [m17GolayEncode_xor, dotF2_24_xor_right]
          cases dotF2_24 (m17GolayEncode (bvBasis 12 i)) (m17GolayEncode a) <;>
            cases dotF2_24 (m17GolayEncode (bvBasis 12 i)) (m17GolayEncode b) <;> rfl)
        (fun _ _ => rfl)
        (fun j hj => by
          have hij := of_range_all (of_range_all basis_rows_self_orthogonal i hi) j hj
          rw [fastDotF2_24_eq, ← m17GolayEncode_eq_fast, ← m17GolayEncode_eq_fast] at hij
          cases hdot : dotF2_24 (m17GolayEncode (bvBasis 12 i)) (m17GolayEncode (bvBasis 12 j))
          · rfl
          · rw [hdot] at hij; cases hij)
        m2
      cases hdot : dotF2_24 (m17GolayEncode (bvBasis 12 i)) (m17GolayEncode m2)
      · rfl
      · rw [hdot] at hlin; cases hlin
    intro m1 m2
    have hlin := f2_linear_eq_of_basis
      (fun z => if dotF2_24 (m17GolayEncode z) (m17GolayEncode m2) then 1#1 else 0#1)
      (fun _ => 0#1)
      (by rw [m17GolayEncode_zero, dotF2_24_zero_left]; rfl)
      rfl
      (fun a b => by
        rw [m17GolayEncode_xor, dotF2_24_xor_left]
        cases dotF2_24 (m17GolayEncode a) (m17GolayEncode m2) <;>
          cases dotF2_24 (m17GolayEncode b) (m17GolayEncode m2) <;> rfl)
      (fun _ _ => rfl)
      (fun i hi => by rw [hbasis_m2 i hi m2]; rfl)
      m1
    cases hdot : dotF2_24 (m17GolayEncode m1) (m17GolayEncode m2)
    · rfl
    · rw [hdot] at hlin; cases hlin
  refine ⟨hdiv4, ?_⟩
  intro v
  constructor
  · intro horth
    let m := v.extractLsb' 12 12
    let w := v ^^^ m17GolayEncode m
    have hw_hi : w.extractLsb' 12 12 = 0#12 := by
      dsimp only [w]
      rw [extractHi12_xor, m17GolayEncode_extractHi, BitVec.xor_self]
    let r := w.truncate 12
    have hw_eq_r : w = r.zeroExtend 24 := by
      apply BitVec.eq_of_getLsbD_eq
      intro k hk
      by_cases hk12 : k < 12
      · simp [r, BitVec.truncate_eq_setWidth, hk12, hk]
      · have hhi_bit : (w.extractLsb' 12 12).getLsbD (k - 12) = false := by
          rw [hw_hi]; simp
        have hextr : (w.extractLsb' 12 12).getLsbD (k - 12) = w.getLsbD k := by
          have hksub : k - 12 < 12 := by omega
          simp [hksub, show 12 + (k - 12) = k by omega]
        rw [hextr] at hhi_bit
        have hr_bit : (r.zeroExtend 24).getLsbD k = false := by
          have hkc : k = 12 ∨ k = 13 ∨ k = 14 ∨ k = 15 ∨ k = 16 ∨ k = 17 ∨
                     k = 18 ∨ k = 19 ∨ k = 20 ∨ k = 21 ∨ k = 22 ∨ k = 23 := by omega
          rcases hkc with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;>
            simp
        rw [hhi_bit, hr_bit]
    have hw_orth : ∀ j, j < 12 → dotF2_24 (r.zeroExtend 24) (m17FastEncode (bvBasis 12 j)) = false := by
      intro j _hj
      rw [← hw_eq_r, ← m17GolayEncode_eq_fast]
      dsimp only [w]
      rw [dotF2_24_xor_left, horth (bvBasis 12 j), hcode_orth m (bvBasis 12 j)]
      rfl
    have hr0 : r = 0#12 := by
      rw [← m17ParityReconstruct_id r]
      unfold m17ParityReconstruct
      dsimp only
      rw [hw_orth 0 (by decide), hw_orth 1 (by decide), hw_orth 2 (by decide),
          hw_orth 3 (by decide), hw_orth 4 (by decide), hw_orth 5 (by decide),
          hw_orth 6 (by decide), hw_orth 7 (by decide), hw_orth 8 (by decide),
          hw_orth 9 (by decide), hw_orth 10 (by decide), hw_orth 11 (by decide)]
      rfl
    have hw0 : w = 0#24 := by rw [hw_eq_r, hr0]; rfl
    refine ⟨m, ?_⟩
    calc
      m17GolayEncode m = m17GolayEncode m ^^^ 0#24 := by simp
      _ = m17GolayEncode m ^^^ (v ^^^ m17GolayEncode m) := by rw [← hw0]
      _ = v := by rw [BitVec.xor_comm v (m17GolayEncode m), ← BitVec.xor_assoc,
                      BitVec.xor_self, BitVec.zero_xor]
  · rintro ⟨m, rfl⟩ m2
    exact hcode_orth m m2

/-! ### 5. Theorem 22: `turyn_partition_bijective` -/

private theorem m17MsgToTuryn12_zero : m17MsgToTuryn12 0#12 = 0#12 := by decide

private theorem m17MsgToTuryn12_xor (a b : BitVec 12) :
    m17MsgToTuryn12 (a ^^^ b) = m17MsgToTuryn12 a ^^^ m17MsgToTuryn12 b := by
  unfold m17MsgToTuryn12
  simp only [bvBitMask_eq_ite, bv_ite_xor_bit]
  ac_rfl

private theorem finRange8_fold_expand {α : Type} (step : α → Fin 8 → α) (init : α) :
    (List.finRange 8).foldl step init =
      step (step (step (step (step (step (step (step init
        ⟨0, by decide⟩) ⟨1, by decide⟩) ⟨2, by decide⟩) ⟨3, by decide⟩)
        ⟨4, by decide⟩) ⟨5, by decide⟩) ⟨6, by decide⟩) ⟨7, by decide⟩ := rfl

private theorem finRange24_fold_expand {α : Type} (step : α → Fin 24 → α) (init : α) :
    (List.finRange 24).foldl step init =
      step (step (step (step (step (step (step (step
      (step (step (step (step (step (step (step (step
      (step (step (step (step (step (step (step (step init
        ⟨0, by decide⟩)  ⟨1, by decide⟩)  ⟨2, by decide⟩)  ⟨3, by decide⟩)
        ⟨4, by decide⟩)  ⟨5, by decide⟩)  ⟨6, by decide⟩)  ⟨7, by decide⟩)
        ⟨8, by decide⟩)  ⟨9, by decide⟩)  ⟨10, by decide⟩) ⟨11, by decide⟩)
        ⟨12, by decide⟩) ⟨13, by decide⟩) ⟨14, by decide⟩) ⟨15, by decide⟩)
        ⟨16, by decide⟩) ⟨17, by decide⟩) ⟨18, by decide⟩) ⟨19, by decide⟩)
        ⟨20, by decide⟩) ⟨21, by decide⟩) ⟨22, by decide⟩) ⟨23, by decide⟩ := rfl

private theorem depositOctet_xor (pos : Fin 8 → Nat) (a b : BitVec 8) :
    depositOctet pos (a ^^^ b) = depositOctet pos a ^^^ depositOctet pos b := by
  unfold depositOctet
  rw [finRange8_fold_expand, finRange8_fold_expand, finRange8_fold_expand]
  dsimp only
  simp only [BitVec.getLsbD_xor]
  have step : ∀ (acc1 acc2 : BitVec 24) (u v : Bool) (sh : Nat),
      (if xor u v then (acc1 ^^^ acc2) ^^^ (1#24 <<< sh) else (acc1 ^^^ acc2)) =
      (if u then acc1 ^^^ (1#24 <<< sh) else acc1) ^^^
      (if v then acc2 ^^^ (1#24 <<< sh) else acc2) := by
    intro acc1 acc2 u v sh
    cases u <;> cases v
    · rfl
    · simp only [Bool.false_xor, Bool.false_eq_true, ↓reduceIte]
      rw [BitVec.xor_assoc]
    · simp only [Bool.true_xor, Bool.not_false, Bool.false_eq_true, ↓reduceIte]
      ac_rfl
    · simp only [Bool.true_xor, Bool.not_true, Bool.false_eq_true, ↓reduceIte]
      rw [bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
  have s1 := step 0#24 0#24 (a.getLsbD 0) (b.getLsbD 0) (pos ⟨0, by decide⟩)
  simp only [BitVec.xor_self] at s1
  rw [s1,
      step _ _ (a.getLsbD 1) (b.getLsbD 1) (pos ⟨1, by decide⟩),
      step _ _ (a.getLsbD 2) (b.getLsbD 2) (pos ⟨2, by decide⟩),
      step _ _ (a.getLsbD 3) (b.getLsbD 3) (pos ⟨3, by decide⟩),
      step _ _ (a.getLsbD 4) (b.getLsbD 4) (pos ⟨4, by decide⟩),
      step _ _ (a.getLsbD 5) (b.getLsbD 5) (pos ⟨5, by decide⟩),
      step _ _ (a.getLsbD 6) (b.getLsbD 6) (pos ⟨6, by decide⟩),
      step _ _ (a.getLsbD 7) (b.getLsbD 7) (pos ⟨7, by decide⟩)]

private theorem turynSpan4_xor (gens : Fin 4 → BitVec 8) (a b : BitVec 4) :
    turynSpan4 gens (a ^^^ b) = turynSpan4 gens a ^^^ turynSpan4 gens b := by
  unfold turynSpan4
  rw [bv_ite_xor_bit a b 0, bv_ite_xor_bit a b 1, bv_ite_xor_bit a b 2, bv_ite_xor_bit a b 3]
  ac_rfl

private theorem unpackTuryn12_xor (u v : BitVec 12) :
    unpackTuryn12 (u ^^^ v) =
      let (tu, au, bu) := unpackTuryn12 u
      let (tv, av, bv) := unpackTuryn12 v
      (tu ^^^ tv, au ^^^ av, bu ^^^ bv) := by
  unfold unpackTuryn12
  apply Prod.ext
  · exact bv_truncate_xor u v
  · apply Prod.ext
    · apply BitVec.eq_of_getLsbD_eq; intro i hi; simp [hi]
    · apply BitVec.eq_of_getLsbD_eq; intro i hi; simp [hi]

private theorem turynMap12_zero : turynMap12 0#12 = 0#24 := by decide

private theorem turynMap12_xor (u v : BitVec 12) :
    turynMap12 (u ^^^ v) = turynMap12 u ^^^ turynMap12 v := by
  unfold turynMap12
  rw [unpackTuryn12_xor]
  rcases unpackTuryn12 u with ⟨tu, au, bu⟩
  rcases unpackTuryn12 v with ⟨tv, av, bv⟩
  dsimp only [turynMap, turynT, turynH, turynDepositOctets]
  rw [turynSpan4_xor, turynSpan4_xor, turynSpan4_xor]
  simp only [depositOctet_xor]
  ac_rfl

private theorem unpack_packTuryn12 (t a b : BitVec 4) :
    unpackTuryn12 (packTuryn12 t a b) = (t, a, b) := by
  apply Prod.ext
  · apply BitVec.eq_of_getLsbD_eq; intro i hi
    have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 := by omega
    rcases hic with rfl | rfl | rfl | rfl <;>
      simp [unpackTuryn12, packTuryn12, BitVec.truncate_eq_setWidth]
  · apply Prod.ext
    · apply BitVec.eq_of_getLsbD_eq; intro i hi
      have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 := by omega
      rcases hic with rfl | rfl | rfl | rfl <;>
        simp [unpackTuryn12, packTuryn12]
    · apply BitVec.eq_of_getLsbD_eq; intro i hi
      have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 := by omega
      rcases hic with rfl | rfl | rfl | rfl <;>
        simp [unpackTuryn12, packTuryn12]

/-- Theorem 22 (`turyn_partition_bijective`):
    The Turyn deposits `(t + a, t + b, t + a + b)` onto `(A0, A1, A2)` form an exact bijection
    from `T x H x H` (`(BitVec 4)^3`) onto the 4096-word M17 Extended Golay `(24,12)` image, and
    the three independent output-octet complement controls `(u0, u1, u2) : Bool^3` over the
    512 quotient triples `(BitVec 3)^3` bijectively reparameterize `T x H x H`. -/
theorem turyn_partition_bijective :
    (∀ tIdx aIdx bIdx : BitVec 4,
      m17GolayEncode (turynToM17Msg tIdx aIdx bIdx) = turynMap tIdx aIdx bIdx ∧
      m17MsgToTuryn (turynToM17Msg tIdx aIdx bIdx) = (tIdx, aIdx, bIdx)) ∧
    (∀ m : BitVec 12,
      let (tIdx, aIdx, bIdx) := m17MsgToTuryn m
      turynToM17Msg tIdx aIdx bIdx = m ∧
      turynMap tIdx aIdx bIdx = m17GolayEncode m) ∧
    (∀ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
      let ct := xor (xor u0 u1) u2
      let ca := xor u1 u2
      let cb := xor u0 u2
      turynComplementWord t3 a3 b3 u0 u1 u2 =
        turynMap (packQuotComplement t3 ct) (packQuotComplement a3 ca) (packQuotComplement b3 cb)) ∧
    (∀ tIdx aIdx bIdx : BitVec 4,
      ∃ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
        turynComplementWord t3 a3 b3 u0 u1 u2 = turynMap tIdx aIdx bIdx) := by
  -- 1. Certify on 12 basis vectors that `m17GolayEncode ((turynMap12 u).extractLsb' 12 12) = turynMap12 u`
  have h_in_code : ∀ u : BitVec 12,
      m17GolayEncode ((turynMap12 u).extractLsb' 12 12) = turynMap12 u := by
    have hb : (List.range 12).all (fun i =>
        m17FastEncode ((turynMap12 (bvBasis 12 i)).extractLsb' 12 12) ==
          turynMap12 (bvBasis 12 i)) = true := by
      decide
    exact f2_linear_eq_of_basis
      (fun u => m17GolayEncode ((turynMap12 u).extractLsb' 12 12))
      turynMap12
      (by rw [turynMap12_zero]; decide)
      turynMap12_zero
      (fun a b => by rw [turynMap12_xor, extractHi12_xor, m17GolayEncode_xor])
      turynMap12_xor
      (fun i hi => by
        rw [m17GolayEncode_eq_fast]
        exact beq_iff_eq.mp (of_range_all hb i hi))
  -- 2. Certify two-sided inverse between `u |-> (turynMap12 u).extractLsb' 12 12` and `m17MsgToTuryn12`
  -- on the 12 standard basis vectors (`0.1 ms` in kernel!)
  have h_left_inv12 : ∀ u : BitVec 12,
      m17MsgToTuryn12 ((turynMap12 u).extractLsb' 12 12) = u := by
    have hb : (List.range 12).all (fun i =>
        m17MsgToTuryn12 ((turynMap12 (bvBasis 12 i)).extractLsb' 12 12) == bvBasis 12 i) = true := by
      decide
    exact f2_linear_eq_of_basis
      (fun u => m17MsgToTuryn12 ((turynMap12 u).extractLsb' 12 12))
      (fun u => u)
      (by rw [turynMap12_zero]; decide)
      rfl
      (fun a b => by rw [turynMap12_xor, extractHi12_xor, m17MsgToTuryn12_xor])
      (fun _ _ => rfl)
      (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
  have h_right_inv12 : ∀ m : BitVec 12,
      (turynMap12 (m17MsgToTuryn12 m)).extractLsb' 12 12 = m := by
    have hb : (List.range 12).all (fun i =>
        (turynMap12 (m17MsgToTuryn12 (bvBasis 12 i))).extractLsb' 12 12 == bvBasis 12 i) = true := by
      decide
    exact f2_linear_eq_of_basis
      (fun m => (turynMap12 (m17MsgToTuryn12 m)).extractLsb' 12 12)
      (fun m => m)
      (by rw [m17MsgToTuryn12_zero, turynMap12_zero]; decide)
      rfl
      (fun a b => by rw [m17MsgToTuryn12_xor, turynMap12_xor, extractHi12_xor])
      (fun _ _ => rfl)
      (fun i hi => beq_iff_eq.mp (of_range_all hb i hi))
  have h_pack_unpack12 : ∀ u : BitVec 12,
      let (t, a, b) := unpackTuryn12 u
      packTuryn12 t a b = u := by
    intro u
    dsimp only [unpackTuryn12, packTuryn12]
    apply BitVec.eq_of_getLsbD_eq
    intro i hi
    have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 ∨ i = 4 ∨ i = 5 ∨ i = 6 ∨ i = 7 ∨
               i = 8 ∨ i = 9 ∨ i = 10 ∨ i = 11 := by omega
    rcases hic with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;>
      simp [BitVec.truncate_eq_setWidth]
  have h_comp_span :
      (∀ (q3 : BitVec 3) (c : Bool),
        turynT (packQuotComplement q3 c) = (turynT3 q3 ^^^ (if c then 0xff#8 else 0#8)) ∧
        turynH (packQuotComplement q3 c) = (turynH3 q3 ^^^ (if c then 0xff#8 else 0#8))) ∧
      (∀ idx : BitVec 4,
        let c := idx.getLsbD 3
        let q3 := (if c then idx ^^^ 0xF#4 else idx).truncate 3
        packQuotComplement q3 c = idx) := by
    constructor
    · decide
    · decide
  have h_comp_word : ∀ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
      let ct := xor (xor u0 u1) u2
      let ca := xor u1 u2
      let cb := xor u0 u2
      turynComplementWord t3 a3 b3 u0 u1 u2 =
        turynMap (packQuotComplement t3 ct) (packQuotComplement a3 ca) (packQuotComplement b3 cb) := by
    intro t3 a3 b3 u0 u1 u2
    dsimp only
    let ct := xor (xor u0 u1) u2
    let ca := xor u1 u2
    let cb := xor u0 u2
    unfold turynComplementWord turynMap
    dsimp only
    rw [(h_comp_span.1 t3 ct).1, (h_comp_span.1 a3 ca).2, (h_comp_span.1 b3 cb).2]
    have hff_self : ∀ a : BitVec 8, 255#8 ^^^ (a ^^^ 255#8) = a := fun a => by
      rw [BitVec.xor_comm 255#8, BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
    have hc0 : ((turynT3 t3 ^^^ (if ct then 0xff#8 else 0#8)) ^^^
                (turynH3 a3 ^^^ (if ca then 0xff#8 else 0#8))) =
               ((turynT3 t3 ^^^ turynH3 a3) ^^^ (if u0 then 0xff#8 else 0#8)) := by
      dsimp only [ct, ca]
      cases u0 <;> cases u1 <;> cases u2 <;>
        (simp only [Bool.true_xor, Bool.false_xor, Bool.not_true, Bool.not_false,
                    Bool.false_eq_true, ↓reduceIte, BitVec.xor_assoc, BitVec.xor_zero, hff_self];
         try ac_rfl)
    have hc1 : ((turynT3 t3 ^^^ (if ct then 0xff#8 else 0#8)) ^^^
                (turynH3 b3 ^^^ (if cb then 0xff#8 else 0#8))) =
               ((turynT3 t3 ^^^ turynH3 b3) ^^^ (if u1 then 0xff#8 else 0#8)) := by
      dsimp only [ct, cb]
      cases u0 <;> cases u1 <;> cases u2 <;>
        (simp only [Bool.true_xor, Bool.false_xor, Bool.not_true, Bool.not_false,
                    Bool.false_eq_true, ↓reduceIte, BitVec.xor_assoc, BitVec.xor_zero, hff_self];
         try ac_rfl)
    rw [hc0, hc1]
    congr 1
    dsimp only [cb]
    cases u0 <;> cases u2
    · simp
    · simp [BitVec.xor_assoc]
    · simp only [Bool.true_xor, Bool.not_false, ↓reduceIte, Bool.false_eq_true, BitVec.xor_zero]
      rw [bv_xor_xor_comm, BitVec.xor_self, BitVec.xor_zero]
    · simp only [Bool.true_xor, Bool.not_true, ↓reduceIte, Bool.false_eq_true, BitVec.xor_zero]
      ac_rfl
  refine ⟨?_, ?_, h_comp_word, ?_⟩
  · intro t a b
    let u := packTuryn12 t a b
    have hup : unpackTuryn12 u = (t, a, b) := unpack_packTuryn12 t a b
    have h1 := h_in_code u
    unfold turynMap12 at h1
    rw [hup] at h1
    have hli := h_left_inv12 u
    unfold turynMap12 at hli
    rw [hup] at hli
    change m17MsgToTuryn12 (turynToM17Msg t a b) = u at hli
    have hup2 : m17MsgToTuryn (turynToM17Msg t a b) = (t, a, b) := by
      unfold m17MsgToTuryn
      rw [hli, hup]
    exact ⟨h1, hup2⟩
  · intro m
    dsimp only
    let u := m17MsgToTuryn12 m
    have hri := h_right_inv12 m
    change (turynMap12 u).extractLsb' 12 12 = m at hri
    have hm17 : m17MsgToTuryn m = unpackTuryn12 u := rfl
    rw [hm17]
    rcases hup : unpackTuryn12 u with ⟨t, a, b⟩
    have hmap_eq : turynMap12 u = turynMap t a b := by
      unfold turynMap12; rw [hup]
    rw [hmap_eq] at hri
    change turynToM17Msg t a b = m at hri
    have h1 := h_in_code u
    rw [hmap_eq] at h1
    change m17GolayEncode (turynToM17Msg t a b) = turynMap t a b at h1
    rw [hri] at h1
    exact ⟨hri, h1.symm⟩
  · intro tIdx aIdx bIdx
    let ct := tIdx.getLsbD 3
    let ca := aIdx.getLsbD 3
    let cb := bIdx.getLsbD 3
    let t3 := (if ct then tIdx ^^^ 0xF#4 else tIdx).truncate 3
    let a3 := (if ca then aIdx ^^^ 0xF#4 else aIdx).truncate 3
    let b3 := (if cb then bIdx ^^^ 0xF#4 else bIdx).truncate 3
    let u0 := xor ct ca
    let u1 := xor ct cb
    let u2 := xor (xor ct ca) cb
    refine ⟨t3, a3, b3, u0, u1, u2, ?_⟩
    have hmat : xor (xor u0 u1) u2 = ct ∧ xor u1 u2 = ca ∧ xor u0 u2 = cb := by
      dsimp only [u0, u1, u2]
      cases ct <;> cases ca <;> cases cb <;> decide
    have ht : packQuotComplement t3 ct = tIdx := h_comp_span.2 tIdx
    have ha : packQuotComplement a3 ca = aIdx := h_comp_span.2 aIdx
    have hb : packQuotComplement b3 cb = bIdx := h_comp_span.2 bIdx
    have hcw := h_comp_word t3 a3 b3 u0 u1 u2
    dsimp only at hcw
    rw [hcw, hmat.1, hmat.2.1, hmat.2.2, ht, ha, hb]

/-! ### 6. Theorem 23: `turyn_ml_optimal` -/

private theorem bit_disagree_corr_identity (ell : Int) (b : Bool) :
    Int.ofNat ell.natAbs - 2 * llrBitDisagree ell b = (if b then -ell else ell) := by
  cases b
  · by_cases hn : ell < 0 <;> simp [llrBitDisagree, Int.ofNat_eq_natCast, hn] <;> omega
  · by_cases hp : ell > 0 <;> simp [llrBitDisagree, Int.ofNat_eq_natCast, hp] <;> omega

private theorem pack3_inj (d0 d1 d2 b0 b1 b2 : Bool)
    (h : ((if d0 then 1#3 else 0#3) ||| (if d1 then 2#3 else 0#3) ||| (if d2 then 4#3 else 0#3)) =
         ((if b0 then 1#3 else 0#3) ||| (if b1 then 2#3 else 0#3) ||| (if b2 then 4#3 else 0#3))) :
    d0 = b0 ∧ d1 = b1 ∧ d2 = b2 := by
  revert h
  cases d0 <;> cases d1 <;> cases d2 <;> cases b0 <;> cases b1 <;> cases b2 <;> decide

private theorem turynDeposit_bit_lookup :
    ∀ (x y z : BitVec 8) (j : Fin 8),
      (turynDepositOctets x y z).getLsbD (kTurynA0 j) = x.getLsbD j.val ∧
      (turynDepositOctets x y z).getLsbD (kTurynA1 j) = y.getLsbD j.val ∧
      (turynDepositOctets x y z).getLsbD (kTurynA2 j) = z.getLsbD j.val := by
  intro x y z j
  -- Bitwise evaluation at each of the 8 index positions
  have hbit_fn : ∀ k : Fin 8,
      (∀ u v w : BitVec 8,
        (turynDepositOctets u v w).getLsbD (kTurynA0 k) = u.getLsbD k.val ∧
        (turynDepositOctets u v w).getLsbD (kTurynA1 k) = v.getLsbD k.val ∧
        (turynDepositOctets u v w).getLsbD (kTurynA2 k) = w.getLsbD k.val) := by
    intro k u v w
    -- Linear in `(u, v, w) : BitVec 24`! Check on 24 basis bits via `f2_linear_eq_of_basis`!
    let pack24 := (u.zeroExtend 24) ||| ((v.zeroExtend 24) <<< 8) ||| ((w.zeroExtend 24) <<< 16)
    let dep24 := fun p : BitVec 24 =>
      turynDepositOctets (p.truncate 8) (p.extractLsb' 8 8) (p.extractLsb' 16 8)
    have hpack : dep24 pack24 = turynDepositOctets u v w := by
      dsimp only [dep24, pack24]
      congr 1
      · apply BitVec.eq_of_getLsbD_eq; intro i hi
        have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 ∨ i = 4 ∨ i = 5 ∨ i = 6 ∨ i = 7 := by omega
        rcases hic with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;>
          simp [BitVec.truncate_eq_setWidth]
      · apply BitVec.eq_of_getLsbD_eq; intro i hi
        have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 ∨ i = 4 ∨ i = 5 ∨ i = 6 ∨ i = 7 := by omega
        rcases hic with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> simp
      · apply BitVec.eq_of_getLsbD_eq; intro i hi
        have hic : i = 0 ∨ i = 1 ∨ i = 2 ∨ i = 3 ∨ i = 4 ∨ i = 5 ∨ i = 6 ∨ i = 7 := by omega
        rcases hic with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;> simp
    have hdep_xor : ∀ a b : BitVec 24, dep24 (a ^^^ b) = dep24 a ^^^ dep24 b := by
      intro a b
      dsimp only [dep24, turynDepositOctets]
      have ht1 : (a ^^^ b).truncate 8 = a.truncate 8 ^^^ b.truncate 8 := bv_truncate_xor a b
      have ht2 : (a ^^^ b).extractLsb' 8 8 = a.extractLsb' 8 8 ^^^ b.extractLsb' 8 8 := by
        apply BitVec.eq_of_getLsbD_eq; intro i hi; simp [hi]
      have ht3 : (a ^^^ b).extractLsb' 16 8 = a.extractLsb' 16 8 ^^^ b.extractLsb' 16 8 := by
        apply BitVec.eq_of_getLsbD_eq; intro i hi; simp [hi]
      rw [ht1, ht2, ht3, depositOctet_xor, depositOctet_xor, depositOctet_xor]
      ac_rfl
    have hbasis_all : ∀ idx : Fin 8,
        (List.range 24).all (fun b =>
          let p := bvBasis 24 b
          ((dep24 p).getLsbD (kTurynA0 idx) == (p.truncate 8).getLsbD idx.val) &&
          ((dep24 p).getLsbD (kTurynA1 idx) == (p.extractLsb' 8 8).getLsbD idx.val) &&
          ((dep24 p).getLsbD (kTurynA2 idx) == (p.extractLsb' 16 8).getLsbD idx.val)) = true := by
      decide
    have hlin3 := f2_linear_eq_of_basis
      (fun p =>
        (if (dep24 p).getLsbD (kTurynA0 k) then 1#3 else 0#3) |||
        (if (dep24 p).getLsbD (kTurynA1 k) then 2#3 else 0#3) |||
        (if (dep24 p).getLsbD (kTurynA2 k) then 4#3 else 0#3))
      (fun p =>
        (if (p.truncate 8).getLsbD k.val then 1#3 else 0#3) |||
        (if (p.extractLsb' 8 8).getLsbD k.val then 2#3 else 0#3) |||
        (if (p.extractLsb' 16 8).getLsbD k.val then 4#3 else 0#3))
      (by
        have hz24 : dep24 0#24 = 0#24 := by decide
        rw [hz24]; simp)
      (by simp)
      (fun a b => by
        rw [hdep_xor, BitVec.getLsbD_xor, BitVec.getLsbD_xor, BitVec.getLsbD_xor]
        cases (dep24 a).getLsbD (kTurynA0 k) <;> cases (dep24 b).getLsbD (kTurynA0 k) <;>
        cases (dep24 a).getLsbD (kTurynA1 k) <;> cases (dep24 b).getLsbD (kTurynA1 k) <;>
        cases (dep24 a).getLsbD (kTurynA2 k) <;> cases (dep24 b).getLsbD (kTurynA2 k) <;> decide)
      (fun a b => by
        have ht1 : ((a ^^^ b).truncate 8).getLsbD k.val =
            xor ((a.truncate 8).getLsbD k.val) ((b.truncate 8).getLsbD k.val) := by
          rw [bv_truncate_xor, BitVec.getLsbD_xor]
        have ht2 : ((a ^^^ b).extractLsb' 8 8).getLsbD k.val =
            xor ((a.extractLsb' 8 8).getLsbD k.val) ((b.extractLsb' 8 8).getLsbD k.val) := by
          simp [k.isLt]
        have ht3 : ((a ^^^ b).extractLsb' 16 8).getLsbD k.val =
            xor ((a.extractLsb' 16 8).getLsbD k.val) ((b.extractLsb' 16 8).getLsbD k.val) := by
          simp [k.isLt]
        rw [ht1, ht2, ht3]
        cases (a.truncate 8).getLsbD k.val <;> cases (b.truncate 8).getLsbD k.val <;>
        cases (a.extractLsb' 8 8).getLsbD k.val <;> cases (b.extractLsb' 8 8).getLsbD k.val <;>
        cases (a.extractLsb' 16 8).getLsbD k.val <;> cases (b.extractLsb' 16 8).getLsbD k.val <;> decide)
      (fun b hb => by
        have hok := of_range_all (hbasis_all k) b hb
        dsimp only at hok
        simp only [Bool.and_eq_true, beq_iff_eq] at hok
        rw [hok.1.1, hok.1.2, hok.2])
      pack24
    rw [hpack] at hlin3
    have hp_u : (pack24.truncate 8).getLsbD k.val = u.getLsbD k.val := by
      have hk := k.isLt
      have hkc : k.val = 0 ∨ k.val = 1 ∨ k.val = 2 ∨ k.val = 3 ∨ k.val = 4 ∨ k.val = 5 ∨ k.val = 6 ∨ k.val = 7 := by omega
      rcases hkc with h0 | h0 | h0 | h0 | h0 | h0 | h0 | h0 <;>
        (rw [h0]; simp [pack24, BitVec.truncate_eq_setWidth])
    have hp_v : (pack24.extractLsb' 8 8).getLsbD k.val = v.getLsbD k.val := by
      have hk := k.isLt
      have hkc : k.val = 0 ∨ k.val = 1 ∨ k.val = 2 ∨ k.val = 3 ∨ k.val = 4 ∨ k.val = 5 ∨ k.val = 6 ∨ k.val = 7 := by omega
      rcases hkc with h0 | h0 | h0 | h0 | h0 | h0 | h0 | h0 <;>
        (rw [h0]; simp [pack24])
    have hp_w : (pack24.extractLsb' 16 8).getLsbD k.val = w.getLsbD k.val := by
      have hk := k.isLt
      have hkc : k.val = 0 ∨ k.val = 1 ∨ k.val = 2 ∨ k.val = 3 ∨ k.val = 4 ∨ k.val = 5 ∨ k.val = 6 ∨ k.val = 7 := by omega
      rcases hkc with h0 | h0 | h0 | h0 | h0 | h0 | h0 | h0 <;>
        (rw [h0]; simp [pack24])
    rw [hp_u, hp_v, hp_w] at hlin3
    exact pack3_inj _ _ _ _ _ _ hlin3
  exact hbit_fn j x y z

private theorem octetSignedCorr_complement (llrs : Fin 24 → Int) (pos : Fin 8 → Nat)
    (oct : BitVec 8) (u : Bool) :
    octetSignedCorr llrs pos (oct ^^^ (if u then 0xff#8 else 0#8)) =
      if u then -octetSignedCorr llrs pos oct else octetSignedCorr llrs pos oct := by
  cases u with
  | false => simp
  | true =>
    simp only [↓reduceIte]
    unfold octetSignedCorr
    rw [finRange8_fold_expand, finRange8_fold_expand]
    have hff : ∀ k, k < 8 → (oct ^^^ 0xff#8).getLsbD k = !oct.getLsbD k := by
      intro k hk
      have hkc : k = 0 ∨ k = 1 ∨ k = 2 ∨ k = 3 ∨ k = 4 ∨ k = 5 ∨ k = 6 ∨ k = 7 := by omega
      rcases hkc with rfl | rfl | rfl | rfl | rfl | rfl | rfl | rfl <;>
        (rw [BitVec.getLsbD_xor]; cases oct.getLsbD _ <;> decide)
    have hflip : ∀ (b : Bool) (v : Int), (if !b then -v else v) = -(if b then -v else v) := by
      intro b v; cases b <;> simp
    dsimp only
    rw [hff 0 (by decide), hff 1 (by decide), hff 2 (by decide), hff 3 (by decide),
        hff 4 (by decide), hff 5 (by decide), hff 6 (by decide), hff 7 (by decide)]
    simp only [hflip]
    omega

private theorem turyn_disagree_decomp (llrs : Fin 24 → Int) (x y z : BitVec 8) :
    llrTotalAbs24 llrs - 2 * llrDisagree24 llrs (turynDepositOctets x y z) =
      octetSignedCorr llrs kTurynA0 x +
      octetSignedCorr llrs kTurynA1 y +
      octetSignedCorr llrs kTurynA2 z := by
  have h0 := turynDeposit_bit_lookup x y z ⟨0, by decide⟩
  have h1 := turynDeposit_bit_lookup x y z ⟨1, by decide⟩
  have h2 := turynDeposit_bit_lookup x y z ⟨2, by decide⟩
  have h3 := turynDeposit_bit_lookup x y z ⟨3, by decide⟩
  have h4 := turynDeposit_bit_lookup x y z ⟨4, by decide⟩
  have h5 := turynDeposit_bit_lookup x y z ⟨5, by decide⟩
  have h6 := turynDeposit_bit_lookup x y z ⟨6, by decide⟩
  have h7 := turynDeposit_bit_lookup x y z ⟨7, by decide⟩
  dsimp only [kTurynA0, kTurynA1, kTurynA2] at h0 h1 h2 h3 h4 h5 h6 h7
  unfold llrTotalAbs24 llrDisagree24 octetSignedCorr
  rw [finRange24_fold_expand, finRange24_fold_expand,
      finRange8_fold_expand, finRange8_fold_expand, finRange8_fold_expand]
  have hd : ∀ (n : Nat) (hn : n < 24), (if h : n < 24 then llrs ⟨n, h⟩ else 0) = llrs ⟨n, hn⟩ := by
    intro n hn
    split
    · rfl
    · next hnot => exact False.elim (hnot hn)
  dsimp only [kTurynA0, kTurynA1, kTurynA2]
  rw [hd 0 (by decide), hd 1 (by decide), hd 2 (by decide), hd 3 (by decide),
      hd 4 (by decide), hd 5 (by decide), hd 6 (by decide), hd 7 (by decide),
      hd 8 (by decide), hd 9 (by decide), hd 10 (by decide), hd 11 (by decide),
      hd 12 (by decide), hd 13 (by decide), hd 14 (by decide), hd 15 (by decide),
      hd 16 (by decide), hd 17 (by decide), hd 18 (by decide), hd 19 (by decide),
      hd 20 (by decide), hd 21 (by decide), hd 22 (by decide), hd 23 (by decide)]
  rw [h0.1, h0.2.1, h0.2.2, h1.1, h1.2.1, h1.2.2, h2.1, h2.2.1, h2.2.2, h3.1, h3.2.1, h3.2.2,
      h4.1, h4.2.1, h4.2.2, h5.1, h5.2.1, h5.2.2, h6.1, h6.2.1, h6.2.2, h7.1, h7.2.1, h7.2.2]
  have b0  := bit_disagree_corr_identity (llrs ⟨0, by decide⟩)  (x.getLsbD 0)
  have b1  := bit_disagree_corr_identity (llrs ⟨1, by decide⟩)  (x.getLsbD 1)
  have b2  := bit_disagree_corr_identity (llrs ⟨2, by decide⟩)  (y.getLsbD 0)
  have b3  := bit_disagree_corr_identity (llrs ⟨3, by decide⟩)  (x.getLsbD 2)
  have b4  := bit_disagree_corr_identity (llrs ⟨4, by decide⟩)  (y.getLsbD 5)
  have b5  := bit_disagree_corr_identity (llrs ⟨5, by decide⟩)  (x.getLsbD 3)
  have b6  := bit_disagree_corr_identity (llrs ⟨6, by decide⟩)  (x.getLsbD 4)
  have b7  := bit_disagree_corr_identity (llrs ⟨7, by decide⟩)  (x.getLsbD 5)
  have b8  := bit_disagree_corr_identity (llrs ⟨8, by decide⟩)  (y.getLsbD 4)
  have b9  := bit_disagree_corr_identity (llrs ⟨9, by decide⟩)  (y.getLsbD 1)
  have b10 := bit_disagree_corr_identity (llrs ⟨10, by decide⟩) (z.getLsbD 0)
  have b11 := bit_disagree_corr_identity (llrs ⟨11, by decide⟩) (x.getLsbD 6)
  have b12 := bit_disagree_corr_identity (llrs ⟨12, by decide⟩) (x.getLsbD 7)
  have b13 := bit_disagree_corr_identity (llrs ⟨13, by decide⟩) (y.getLsbD 7)
  have b14 := bit_disagree_corr_identity (llrs ⟨14, by decide⟩) (y.getLsbD 6)
  have b15 := bit_disagree_corr_identity (llrs ⟨15, by decide⟩) (z.getLsbD 4)
  have b16 := bit_disagree_corr_identity (llrs ⟨16, by decide⟩) (y.getLsbD 3)
  have b17 := bit_disagree_corr_identity (llrs ⟨17, by decide⟩) (z.getLsbD 1)
  have b18 := bit_disagree_corr_identity (llrs ⟨18, by decide⟩) (z.getLsbD 7)
  have b19 := bit_disagree_corr_identity (llrs ⟨19, by decide⟩) (y.getLsbD 2)
  have b20 := bit_disagree_corr_identity (llrs ⟨20, by decide⟩) (z.getLsbD 2)
  have b21 := bit_disagree_corr_identity (llrs ⟨21, by decide⟩) (z.getLsbD 3)
  have b22 := bit_disagree_corr_identity (llrs ⟨22, by decide⟩) (z.getLsbD 6)
  have b23 := bit_disagree_corr_identity (llrs ⟨23, by decide⟩) (z.getLsbD 5)
  simp only [Int.ofNat_eq_natCast] at b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 b10 b11 b12 b13 b14 b15 b16 b17 b18 b19 b20 b21 b22 b23 ⊢
  omega

private theorem foldl_max_ge_of_mem {α : Type} (f : α → Int) (xs : List α) (init : Int) :
    init ≤ xs.foldl (fun best x => max best (f x)) init ∧
    (∀ x ∈ xs, f x ≤ xs.foldl (fun best y => max best (f y)) init) := by
  induction xs generalizing init with
  | nil =>
    exact ⟨Int.le_refl init, fun _ h => False.elim (List.not_mem_nil h)⟩
  | cons a rest ih =>
    simp only [List.foldl_cons, List.mem_cons]
    have hstep := ih (max init (f a))
    have h1 : init ≤ max init (f a) := Int.le_max_left init (f a)
    have h2 : f a ≤ max init (f a) := Int.le_max_right init (f a)
    refine ⟨Int.le_trans h1 hstep.1, ?_⟩
    intro x hx
    rcases hx with rfl | hmem
    · exact Int.le_trans h2 hstep.1
    · exact hstep.2 x hmem

private theorem foldl_max_attained {α : Type} (f : α → Int) (xs : List α) (init : Int)
    (hnonempty : ∃ a ∈ xs, init ≤ f a) :
    ∃ x ∈ xs, f x = xs.foldl (fun best y => max best (f y)) init := by
  induction xs generalizing init with
  | nil =>
    rcases hnonempty with ⟨_, hmem, _⟩
    cases hmem
  | cons a rest ih =>
    simp only [List.foldl_cons, List.mem_cons]
    by_cases hrest : ∃ b ∈ rest, max init (f a) ≤ f b
    · rcases ih (max init (f a)) hrest with ⟨x, hxmem, hxeq⟩
      exact ⟨x, Or.inr hxmem, hxeq⟩
    · have hall_lt : ∀ b ∈ rest, f b < max init (f a) := by
        intro b hb
        by_cases hle : max init (f a) ≤ f b
        · exact False.elim (hrest ⟨b, hb, hle⟩)
        · omega
      have hconst : ∀ (ys : List α) (m : Int),
          (∀ b ∈ ys, f b ≤ m) → ys.foldl (fun best y => max best (f y)) m = m := by
        intro ys m hm
        induction ys generalizing m with
        | nil => rfl
        | cons y yrs ihy =>
          simp only [List.foldl_cons]
          have hy : f y ≤ m := hm y List.mem_cons_self
          have hmax : max m (f y) = m := by
            rw [Int.max_def]
            split <;> omega
          rw [hmax]
          exact ihy m (fun b hb => hm b (List.mem_cons_of_mem y hb))
      rw [hconst rest (max init (f a)) (fun b hb => Int.le_of_lt (hall_lt b hb))]
      rcases hnonempty with ⟨w, hwmem, hwle⟩
      cases hwmem with
      | head _ =>
        refine ⟨a, Or.inl rfl, ?_⟩
        rw [Int.max_def]; split <;> omega
      | tail _ hwrest =>
        have hwb := hall_lt w hwrest
        refine ⟨a, Or.inl rfl, ?_⟩
        rw [Int.max_def] at hwb ⊢
        split at hwb <;> split <;> omega

private theorem mem_allTurynTriples512 (t3 a3 b3 : BitVec 3) :
    (t3, a3, b3) ∈ allTurynTriples512 := by
  unfold allTurynTriples512
  rw [List.mem_flatMap]
  refine ⟨t3.toNat, List.mem_range.mpr t3.isLt, ?_⟩
  rw [List.mem_flatMap]
  refine ⟨a3.toNat, List.mem_range.mpr a3.isLt, ?_⟩
  rw [List.mem_map]
  refine ⟨b3.toNat, List.mem_range.mpr b3.isLt, ?_⟩
  have ht : BitVec.ofNat 3 t3.toNat = t3 := by apply BitVec.eq_of_toNat_eq; simp
  have ha : BitVec.ofNat 3 a3.toNat = a3 := by apply BitVec.eq_of_toNat_eq; simp
  have hb : BitVec.ofNat 3 b3.toNat = b3 := by apply BitVec.eq_of_toNat_eq; simp
  rw [ht, ha, hb]

private theorem turynMaxAbsCorr512_spec (llrs : Fin 24 → Int) :
    (∀ t3 a3 b3 : BitVec 3, turynTripleAbsCorr llrs t3 a3 b3 ≤ turynMaxAbsCorr512 llrs) ∧
    (∃ (t3 a3 b3 : BitVec 3), turynTripleAbsCorr llrs t3 a3 b3 = turynMaxAbsCorr512 llrs) := by
  have h1 : ∀ t3 a3 b3 : BitVec 3, turynTripleAbsCorr llrs t3 a3 b3 ≤ turynMaxAbsCorr512 llrs := by
    intro t3 a3 b3
    have hmem := mem_allTurynTriples512 t3 a3 b3
    unfold turynMaxAbsCorr512
    generalize allTurynTriples512 = xs at hmem
    exact (foldl_max_ge_of_mem (fun (t, a, b) => turynTripleAbsCorr llrs t a b) xs 0).2 (t3, a3, b3) hmem
  have h2 : ∃ (t3 a3 b3 : BitVec 3), turynTripleAbsCorr llrs t3 a3 b3 = turynMaxAbsCorr512 llrs := by
    have hmem0 := mem_allTurynTriples512 0#3 0#3 0#3
    have hge0 : (0 : Int) ≤ turynTripleAbsCorr llrs 0#3 0#3 0#3 := by
      unfold turynTripleAbsCorr
      dsimp only
      simp only [Int.ofNat_eq_natCast]
      omega
    unfold turynMaxAbsCorr512
    generalize allTurynTriples512 = xs at hmem0
    rcases foldl_max_attained (fun (t, a, b) => turynTripleAbsCorr llrs t a b) xs 0
      ⟨(0#3, 0#3, 0#3), hmem0, hge0⟩ with ⟨⟨t3, a3, b3⟩, _, heq⟩
    exact ⟨t3, a3, b3, heq⟩
  exact ⟨h1, h2⟩

/-- Theorem 23 (`turyn_ml_optimal`):
    For every signed integer `24`-vector `llrs`, the complement-reduced `512`-triple maximization
    `turynMaxAbsCorr512 llrs` attains the exact global minimum weighted LLR disagreement over all
    `4,096` M17 Extended Golay `(24,12)` codewords (`2 * D_min = sum |llrs| - C_max`), and a
    candidate `(t3, a3, b3, u0, u1, u2)` is an optimal ML codeword (preserving all optimal ties)
    if and only if its triple attains `turynMaxAbsCorr512 llrs` and each complement sign aligns
    with its block correlation (`(-1)^u_r * s_r = |s_r|`). -/
theorem turyn_ml_optimal (llrs : Fin 24 → Int) :
    (∀ m : BitVec 12,
      llrTotalAbs24 llrs - turynMaxAbsCorr512 llrs ≤ 2 * llrDisagree24 llrs (m17GolayEncode m)) ∧
    (∃ mStar : BitVec 12,
      2 * llrDisagree24 llrs (m17GolayEncode mStar) = llrTotalAbs24 llrs - turynMaxAbsCorr512 llrs ∧
      ∀ m : BitVec 12, llrDisagree24 llrs (m17GolayEncode mStar) ≤ llrDisagree24 llrs (m17GolayEncode m)) ∧
    (∀ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
      let w := turynComplementWord t3 a3 b3 u0 u1 u2
      let s0 := octetSignedCorr llrs kTurynA0 (turynT3 t3 ^^^ turynH3 a3)
      let s1 := octetSignedCorr llrs kTurynA1 (turynT3 t3 ^^^ turynH3 b3)
      let s2 := octetSignedCorr llrs kTurynA2 (turynT3 t3 ^^^ turynH3 a3 ^^^ turynH3 b3)
      (∀ m : BitVec 12, llrDisagree24 llrs w ≤ llrDisagree24 llrs (m17GolayEncode m)) ↔
        (turynTripleAbsCorr llrs t3 a3 b3 = turynMaxAbsCorr512 llrs ∧
         (if u0 then -s0 else s0) = Int.ofNat s0.natAbs ∧
         (if u1 then -s1 else s1) = Int.ofNat s1.natAbs ∧
         (if u2 then -s2 else s2) = Int.ofNat s2.natAbs)) := by
  have hword_corr : ∀ (t3 a3 b3 : BitVec 3) (u0 u1 u2 : Bool),
      let s0 := octetSignedCorr llrs kTurynA0 (turynT3 t3 ^^^ turynH3 a3)
      let s1 := octetSignedCorr llrs kTurynA1 (turynT3 t3 ^^^ turynH3 b3)
      let s2 := octetSignedCorr llrs kTurynA2 (turynT3 t3 ^^^ turynH3 a3 ^^^ turynH3 b3)
      llrTotalAbs24 llrs - 2 * llrDisagree24 llrs (turynComplementWord t3 a3 b3 u0 u1 u2) =
        (if u0 then -s0 else s0) + (if u1 then -s1 else s1) + (if u2 then -s2 else s2) := by
    intro t3 a3 b3 u0 u1 u2
    dsimp only [turynComplementWord]
    rw [turyn_disagree_decomp, octetSignedCorr_complement, octetSignedCorr_complement, octetSignedCorr_complement]
  have hsign_le_abs : ∀ (s : Int) (u : Bool), (if u then -s else s) ≤ Int.ofNat s.natAbs := by
    intro s u; simp only [Int.ofNat_eq_natCast]; cases u <;> omega
  have htriple_le_max : ∀ (t3 a3 b3 : BitVec 3),
      turynTripleAbsCorr llrs t3 a3 b3 ≤ turynMaxAbsCorr512 llrs :=
    (turynMaxAbsCorr512_spec llrs).1
  have hlower_all : ∀ m : BitVec 12,
      llrTotalAbs24 llrs - turynMaxAbsCorr512 llrs ≤ 2 * llrDisagree24 llrs (m17GolayEncode m) := by
    intro m
    have hm_pair := turyn_partition_bijective.2.1 m
    rcases hmt : m17MsgToTuryn m with ⟨t4, a4, b4⟩
    rw [hmt] at hm_pair
    have hm_eq : turynMap t4 a4 b4 = m17GolayEncode m := hm_pair.2
    rcases turyn_partition_bijective.2.2.2 t4 a4 b4 with ⟨t3, a3, b3, u0, u1, u2, hcw⟩
    rw [← hm_eq, ← hcw]
    have hwc := hword_corr t3 a3 b3 u0 u1 u2
    dsimp only at hwc
    have hs0 := hsign_le_abs (octetSignedCorr llrs kTurynA0 (turynT3 t3 ^^^ turynH3 a3)) u0
    have hs1 := hsign_le_abs (octetSignedCorr llrs kTurynA1 (turynT3 t3 ^^^ turynH3 b3)) u1
    have hs2 := hsign_le_abs (octetSignedCorr llrs kTurynA2 (turynT3 t3 ^^^ turynH3 a3 ^^^ turynH3 b3)) u2
    have htr := htriple_le_max t3 a3 b3
    have htr_def : turynTripleAbsCorr llrs t3 a3 b3 =
        Int.ofNat (octetSignedCorr llrs kTurynA0 (turynT3 t3 ^^^ turynH3 a3)).natAbs +
        Int.ofNat (octetSignedCorr llrs kTurynA1 (turynT3 t3 ^^^ turynH3 b3)).natAbs +
        Int.ofNat (octetSignedCorr llrs kTurynA2 (turynT3 t3 ^^^ turynH3 a3 ^^^ turynH3 b3)).natAbs := rfl
    generalize turynMaxAbsCorr512 llrs = cMax at htr ⊢
    generalize llrTotalAbs24 llrs = totAbs at hwc ⊢
    generalize llrDisagree24 llrs (turynComplementWord t3 a3 b3 u0 u1 u2) = dw at hwc ⊢
    omega
  rcases (turynMaxAbsCorr512_spec llrs).2 with ⟨t3S, a3S, b3S, hmaxEq⟩
  let s0S := octetSignedCorr llrs kTurynA0 (turynT3 t3S ^^^ turynH3 a3S)
  let s1S := octetSignedCorr llrs kTurynA1 (turynT3 t3S ^^^ turynH3 b3S)
  let s2S := octetSignedCorr llrs kTurynA2 (turynT3 t3S ^^^ turynH3 a3S ^^^ turynH3 b3S)
  let u0S : Bool := decide (s0S < 0)
  let u1S : Bool := decide (s1S < 0)
  let u2S : Bool := decide (s2S < 0)
  let ctS := xor (xor u0S u1S) u2S
  let caS := xor u1S u2S
  let cbS := xor u0S u2S
  let mStar := turynToM17Msg (packQuotComplement t3S ctS) (packQuotComplement a3S caS) (packQuotComplement b3S cbS)
  have hmStar_word : m17GolayEncode mStar = turynComplementWord t3S a3S b3S u0S u1S u2S := by
    dsimp only [mStar]
    rw [(turyn_partition_bijective.1 _ _ _).1]
    exact (turyn_partition_bijective.2.2.1 t3S a3S b3S u0S u1S u2S).symm
  have hsign_opt : ∀ (s : Int), (if decide (s < 0) then -s else s) = Int.ofNat s.natAbs := by
    intro s; simp only [Int.ofNat_eq_natCast]
    by_cases hs : s < 0 <;> simp [hs] <;> omega
  have hmStar_cost :
      2 * llrDisagree24 llrs (m17GolayEncode mStar) = llrTotalAbs24 llrs - turynMaxAbsCorr512 llrs := by
    rw [hmStar_word]
    have hwc := hword_corr t3S a3S b3S u0S u1S u2S
    dsimp only at hwc
    have ho0 : (if u0S then -s0S else s0S) = Int.ofNat s0S.natAbs := hsign_opt s0S
    have ho1 : (if u1S then -s1S else s1S) = Int.ofNat s1S.natAbs := hsign_opt s1S
    have ho2 : (if u2S then -s2S else s2S) = Int.ofNat s2S.natAbs := hsign_opt s2S
    dsimp only [s0S, s1S, s2S] at ho0 ho1 ho2
    rw [ho0, ho1, ho2] at hwc
    have htrS : turynTripleAbsCorr llrs t3S a3S b3S =
        Int.ofNat s0S.natAbs + Int.ofNat s1S.natAbs + Int.ofNat s2S.natAbs := rfl
    dsimp only [s0S, s1S, s2S] at htrS
    rw [← htrS, hmaxEq] at hwc
    generalize turynMaxAbsCorr512 llrs = cMax at hwc ⊢
    generalize llrTotalAbs24 llrs = totAbs at hwc ⊢
    generalize llrDisagree24 llrs (turynComplementWord t3S a3S b3S u0S u1S u2S) = dS at hwc ⊢
    omega
  refine ⟨hlower_all, ⟨mStar, hmStar_cost, fun m => ?_⟩, ?_⟩
  · have hl := hlower_all m
    generalize turynMaxAbsCorr512 llrs = cMax at hmStar_cost hl
    generalize llrTotalAbs24 llrs = totAbs at hmStar_cost hl
    generalize llrDisagree24 llrs (m17GolayEncode mStar) = dStar at hmStar_cost ⊢
    generalize llrDisagree24 llrs (m17GolayEncode m) = dm at hl ⊢
    omega
  · intro t3 a3 b3 u0 u1 u2
    dsimp only
    let w := turynComplementWord t3 a3 b3 u0 u1 u2
    let s0 := octetSignedCorr llrs kTurynA0 (turynT3 t3 ^^^ turynH3 a3)
    let s1 := octetSignedCorr llrs kTurynA1 (turynT3 t3 ^^^ turynH3 b3)
    let s2 := octetSignedCorr llrs kTurynA2 (turynT3 t3 ^^^ turynH3 a3 ^^^ turynH3 b3)
    have hwc : llrTotalAbs24 llrs - 2 * llrDisagree24 llrs w =
        (if u0 then -s0 else s0) + (if u1 then -s1 else s1) + (if u2 then -s2 else s2) :=
      hword_corr t3 a3 b3 u0 u1 u2
    have hs0 := hsign_le_abs s0 u0
    have hs1 := hsign_le_abs s1 u1
    have hs2 := hsign_le_abs s2 u2
    have htr := htriple_le_max t3 a3 b3
    have htr_def : turynTripleAbsCorr llrs t3 a3 b3 =
        Int.ofNat s0.natAbs + Int.ofNat s1.natAbs + Int.ofNat s2.natAbs := rfl
    constructor
    · intro hopt
      have hle_star : llrDisagree24 llrs w ≤ llrDisagree24 llrs (m17GolayEncode mStar) := hopt mStar
      generalize turynMaxAbsCorr512 llrs = cMax at hmStar_cost htr ⊢
      generalize llrTotalAbs24 llrs = totAbs at hmStar_cost hwc
      generalize llrDisagree24 llrs (m17GolayEncode mStar) = dStar at hmStar_cost hle_star
      generalize llrDisagree24 llrs w = dw at hwc hle_star
      generalize turynTripleAbsCorr llrs t3 a3 b3 = trCorr at htr htr_def ⊢
      generalize (if u0 then -s0 else s0) = v0 at hwc hs0 ⊢
      generalize (if u1 then -s1 else s1) = value_1 at hwc hs1 ⊢
      generalize (if u2 then -s2 else s2) = value_2 at hwc hs2 ⊢
      generalize Int.ofNat s0.natAbs = a0 at hs0 htr_def ⊢
      generalize Int.ofNat s1.natAbs = a1 at hs1 htr_def ⊢
      generalize Int.ofNat s2.natAbs = a2 at hs2 htr_def ⊢
      omega
    · rintro ⟨htr_eq, h0eq, h1eq, h2eq⟩ m
      have hl := hlower_all m
      rw [h0eq, h1eq, h2eq, ← htr_def, htr_eq] at hwc
      generalize turynMaxAbsCorr512 llrs = cMax at hwc hl
      generalize llrTotalAbs24 llrs = totAbs at hwc hl
      generalize llrDisagree24 llrs w = dw at hwc ⊢
      generalize llrDisagree24 llrs (m17GolayEncode m) = dm at hl ⊢
      omega

/-! ### 7. Theorem 24: `golay_bdd_exact` (Early-M2 Bonus) -/

private theorem m17Syndrome_xor (u v : BitVec 24) :
    m17Syndrome (u ^^^ v) = m17Syndrome u ^^^ m17Syndrome v := by
  unfold m17Syndrome
  dsimp only
  rw [extractHi12_xor, m17GolayEncode_xor, bv_truncate_xor, bv_truncate_xor]
  exact bv_xor_xor_comm _ _ _ _

private theorem m17Syndrome_eq_zero_iff (v : BitVec 24) :
    m17Syndrome v = 0#12 ↔ IsM17Codeword v := by
  constructor
  · intro hs0
    unfold m17Syndrome at hs0
    dsimp only at hs0
    let m := v.extractLsb' 12 12
    refine ⟨m, ?_⟩
    have hlo_eq : (m17GolayEncode m).truncate 12 = v.truncate 12 := by
      calc
        (m17GolayEncode m).truncate 12 = (m17GolayEncode m).truncate 12 ^^^ 0#12 := by simp
        _ = (m17GolayEncode m).truncate 12 ^^^ (((m17GolayEncode m).truncate 12) ^^^ v.truncate 12) := by rw [← hs0]
        _ = v.truncate 12 := by rw [← BitVec.xor_assoc, BitVec.xor_self, BitVec.zero_xor]
    have hhi_eq : (m17GolayEncode m).extractLsb' 12 12 = v.extractLsb' 12 12 :=
      m17GolayEncode_extractHi m
    apply BitVec.eq_of_getLsbD_eq
    intro k hk
    by_cases hk12 : k < 12
    · have h1 : ((m17GolayEncode m).truncate 12).getLsbD k = (m17GolayEncode m).getLsbD k := by
        simp [BitVec.truncate_eq_setWidth, hk12]
      have h2 : (v.truncate 12).getLsbD k = v.getLsbD k := by
        simp [BitVec.truncate_eq_setWidth, hk12]
      rw [← h1, ← h2, hlo_eq]
    · have hksub : k - 12 < 12 := by omega
      have h1 : ((m17GolayEncode m).extractLsb' 12 12).getLsbD (k - 12) = (m17GolayEncode m).getLsbD k := by
        simp [hksub, show 12 + (k - 12) = k by omega]
      have h2 : (v.extractLsb' 12 12).getLsbD (k - 12) = v.getLsbD k := by
        simp [hksub, show 12 + (k - 12) = k by omega]
      rw [← h1, ← h2, hhi_eq]
  · rintro ⟨m, rfl⟩
    unfold m17Syndrome
    dsimp only
    rw [m17GolayEncode_extractHi, BitVec.xor_self]

/-- Theorem 24 (`golay_bdd_exact`):
    Every error vector `e : BitVec 24` of Hamming weight at most `3` has a unique weight-`<= 3`
    syndrome leader under `m17Syndrome`, and subtracting any weight-`<= 3` leader matching the
    received syndrome of `m17GolayEncode m ^^^ e` recovers both the transmitted codeword and `m`. -/
theorem golay_bdd_exact (m : BitVec 12) (e e' : BitVec 24)
    (he : bitVecPopcount e ≤ 3) (he' : bitVecPopcount e' ≤ 3) :
    (m17Syndrome e' = m17Syndrome e → e' = e) ∧
    m17Syndrome (m17GolayEncode m ^^^ e) = m17Syndrome e ∧
    (m17Syndrome e' = m17Syndrome (m17GolayEncode m ^^^ e) →
      (m17GolayEncode m ^^^ e) ^^^ e' = m17GolayEncode m ∧
      (((m17GolayEncode m ^^^ e) ^^^ e').extractLsb' 12 12) = m) := by
  have huniq : m17Syndrome e' = m17Syndrome e → e' = e := by
    intro hsyn
    have hdiff0 : m17Syndrome (e ^^^ e') = 0#12 := by
      rw [m17Syndrome_xor, hsyn, BitVec.xor_self]
    rcases (m17Syndrome_eq_zero_iff (e ^^^ e')).mp hdiff0 with ⟨md, hmd⟩
    have hwt_le6 : bitVecPopcount (e ^^^ e') ≤ 6 := by
      have htri := bitVecPopcount_xor_le e e'
      omega
    by_cases hmd0 : md = 0#12
    · subst hmd0
      rw [m17GolayEncode_zero] at hmd
      calc
        e' = 0#24 ^^^ e' := by simp
        _ = (e ^^^ e') ^^^ e' := by rw [← hmd]
        _ = e := by rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
    · have hge8 := golay_spectrum_distance.2.1 md hmd0
      rw [hmd] at hge8
      omega
  have hrx_syn : m17Syndrome (m17GolayEncode m ^^^ e) = m17Syndrome e := by
    rw [m17Syndrome_xor]
    have hcw0 : m17Syndrome (m17GolayEncode m) = 0#12 :=
      (m17Syndrome_eq_zero_iff _).mpr ⟨m, rfl⟩
    rw [hcw0, BitVec.zero_xor]
  refine ⟨huniq, hrx_syn, ?_⟩
  intro hmatch
  rw [hrx_syn] at hmatch
  have heq := huniq hmatch
  subst heq
  have hrec : (m17GolayEncode m ^^^ e') ^^^ e' = m17GolayEncode m := by
    rw [BitVec.xor_assoc, BitVec.xor_self, BitVec.xor_zero]
  rw [hrec]
  exact ⟨rfl, m17GolayEncode_extractHi m⟩

end BobcatBounds
