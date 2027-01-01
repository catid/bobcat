import BobcatBounds.Defs

namespace BobcatBounds
set_option maxRecDepth 8192
set_option maxHeartbeats 3000000

/-! ### Full-build partition, triangular enumeration and workspace query -/

private theorem next_row (n : Nat) : totalShapes (n+1) = totalShapes n + (n+1) := by
  unfold totalShapes
  have h : (n+1)*(n+1+1) = n*(n+1)+(n+1)*2 := by
    rw [Nat.mul_add, Nat.add_mul n 1 (n+1), Nat.one_mul, Nat.mul_one, Nat.mul_two, Nat.add_assoc]
  rw [h, Nat.add_mul_div_right _ _ (by decide : 0 < 2)]

private theorem row_le (a b : Nat) (h : a ≤ b) : totalShapes a ≤ totalShapes b := by
  exact Nat.div_le_div_right (Nat.mul_le_mul h (by omega))

theorem dispatch_iff : ∀ n k f, shapeOK n k →
    (wireRegion n k f ↔ wireFamily n k = f) := by
  intro n k f h
  unfold shapeOK at h
  unfold wireRegion wireFamily
  repeat' split
  all_goals constructor <;> intro h1 <;> omega

theorem index_bounded : ∀ n k, shapeOK n k → shapeIndex n k < 2147516416 := by
  intro n k h
  obtain ⟨a,b,c⟩ := h
  have r := next_row (n-1)
  rw [Nat.sub_add_cancel (by omega : 1 ≤ n)] at r
  have u := row_le n 65536 c
  rw [show totalShapes 65536 = 2147516416 by decide] at u
  unfold shapeIndex
  omega

theorem index_unique : ∀ n k m j, shapeOK n k → shapeOK m j →
    shapeIndex n k = shapeIndex m j → n = m ∧ k = j := by
  intro n k m j h g same
  obtain ⟨a,b,_⟩ := h
  obtain ⟨c,d,_⟩ := g
  have r := next_row (n-1)
  have s := next_row (m-1)
  rw [Nat.sub_add_cancel (by omega : 1 ≤ n)] at r
  rw [Nat.sub_add_cancel (by omega : 1 ≤ m)] at s
  unfold shapeIndex at same
  by_cases lt : n < m
  · have := row_le n (m-1) (by omega)
    omega
  by_cases gt : m < n
  · have := row_le m (n-1) (by omega)
    omega
  have : n = m := by omega
  subst m
  omega

theorem index_onto : ∀ i, i < 2147516416 →
    ∃ n k, shapeOK n k ∧ shapeIndex n k = i := by
  have rows : ∀ n i, i < totalShapes n →
      ∃ m k, 1 ≤ k ∧ k ≤ m ∧ m ≤ n ∧ shapeIndex m k = i := by
    intro n
    induction n with
    | zero => intro i hi; simp [totalShapes] at hi
    | succ n ih =>
      intro i hi
      rw [next_row] at hi
      by_cases h : i < totalShapes n
      · obtain ⟨m,k,a,b,c,d⟩ := ih i h
        exact ⟨m,k,a,b,by omega,d⟩
      · refine ⟨n+1,i-totalShapes n+1,by omega,by omega,by omega,?_⟩
        simp only [shapeIndex, Nat.add_sub_cancel]
        omega
  intro i hi
  obtain ⟨m,k,a,b,c,d⟩ := rows 65536 i hi
  exact ⟨m,k,⟨a,b,c⟩,d⟩

theorem scratch_low : ∀ n k e g, 0 < scratchRequest n k e true g ∧
    scratchRequest n k e true g ≤ 32768 := by
  intro n k e g
  simp [scratchRequest]
  split <;> decide

theorem scratch_cap : ∀ n k e l g, e ≤ 3 →
    0 < scratchRequest n k e l g ∧ scratchRequest n k e l g ≤ 524288 := by
  intro n k e l g he
  unfold scratchRequest nativeBytes
  repeat' first | split | omega

/-! ### Binary cyclic convolution -/

private theorem linear_taps (p : List Nat) (s : Nat) (x y : Nat → Bool) (i : Nat) :
    cyclicMul s (fun j => x j ^^ y j) p i =
      (cyclicMul s x p i ^^ cyclicMul s y p i) := by
  induction p with
  | nil => rfl
  | cons a p ih =>
    simp only [cyclicMul, ih]
    generalize x _ = b, y _ = c, cyclicMul s x p i = d, cyclicMul s y p i = e
    cases b <;> cases c <;> cases d <;> cases e <;> decide

private theorem translate_taps (p : List Nat) (s a : Nat) (x : Nat → Bool) (i : Nat) :
    cyclicMul s (fun j => x (j+a)) p i = cyclicMul s x p (i+a) := by
  induction p with
  | nil => rfl
  | cons b p ih => simp only [cyclicMul, ih, Nat.add_right_comm i (s*b) a]

theorem square_taps : ∀ p s x i,
    cyclicMul s (cyclicMul s x p) p i = cyclicMul (2*s) x p i := by
  intro p s x i
  induction p with
  | nil => rfl
  | cons a p ih =>
    change (cyclicMul s x (a::p) (i+s*a) ^^
      cyclicMul s (fun j => x (j+s*a) ^^ cyclicMul s x p j) p i) = _
    rw [linear_taps, translate_taps, ih, cyclicMul, cyclicMul]
    rw [Nat.mul_assoc 2, Nat.two_mul, Nat.add_assoc]
    simp [Nat.two_mul]

private theorem period_mul (z : Nat) (x : Nat → Bool) (h : cyclicWord z x) (i a : Nat) :
    x (i+z*a) = x i := by
  induction a with
  | zero => simp
  | succ a ih => rw [Nat.mul_succ, ← Nat.add_assoc, h, ih]

theorem odd_period : ∀ z x p, cyclicWord z x → List.length p % 2 = 1 →
    cyclicMul z x p = x := by
  intro z x p h hp
  funext i
  suffices cyclicMul z x p i = (if p.length % 2 = 1 then x i else false) by simpa [hp] using this
  clear hp
  induction p with
  | nil => rfl
  | cons a p ih =>
    rw [cyclicMul, period_mul z x h, ih, List.length_cons]
    by_cases e : p.length % 2 = 1
    · simp [e, show (p.length+1)%2 ≠ 1 by omega]
    · simp [e, show (p.length+1)%2 = 1 by omega]

theorem odd_inverse : ∀ m s p x, cyclicWord (2^m*s) x → List.length p % 2 = 1 →
    cyclicMul s (cyclicSolve p x m s) p = x := by
  intro m
  induction m with
  | zero =>
    intro s p x h hp
    exact odd_period s x p (by simpa using h) hp
  | succ m ih =>
    intro s p x h hp
    rw [Nat.pow_succ, Nat.mul_assoc] at h
    funext i
    rw [cyclicSolve, square_taps, ih _ p x h hp]

theorem odd_injective : ∀ m s p x y, cyclicWord (2^m*s) x → cyclicWord (2^m*s) y →
    List.length p % 2 = 1 → cyclicMul s x p = cyclicMul s y p → x = y := by
  intro m
  induction m with
  | zero =>
    intro s p x y hx hy hp he
    rwa [odd_period s x p (by simpa using hx) hp, odd_period s y p (by simpa using hy) hp] at he
  | succ m ih =>
    intro s p x y hx hy hp he
    rw [Nat.pow_succ, Nat.mul_assoc] at hx hy
    apply ih _ p x y hx hy hp
    funext i
    rw [← square_taps, ← square_taps, he]

private theorem mul_periodic (z s : Nat) (p : List Nat) (x : Nat → Bool)
    (h : cyclicWord z x) : cyclicWord z (cyclicMul s x p) := by
  induction p with
  | nil => intro i; rfl
  | cons a p ih =>
    intro i
    rw [cyclicMul, cyclicMul, Nat.add_right_comm i z (s*a), h, ih]

private theorem solve_periodic (z m s : Nat) (p : List Nat) (x : Nat → Bool)
    (h : cyclicWord z x) : cyclicWord z (cyclicSolve p x m s) := by
  induction m generalizing s with
  | zero => exact h
  | succ m ih => exact mul_periodic z s p _ (ih (2*s))

theorem systematic_qc : ∀ m p msg rhs, cyclicWord (2^m) rhs → List.length p % 2 = 1 →
    (qcEncode p m rhs msg).1 = msg ∧
    cyclicWord (2^m) (qcEncode p m rhs msg).2 ∧
    cyclicMul 1 (qcEncode p m rhs msg).2 p = rhs := by
  intro m p msg rhs h hp
  exact ⟨rfl, solve_periodic _ _ _ _ _ h, odd_inverse m 1 p rhs (by simpa using h) hp⟩


/-! ### Forward and inverse magnitude maps. A threshold correction can only precede a strict bin drop. -/

private theorem table_order (l : List Nat) (len : l.length = 64)
    (sorted : l.Pairwise (· ≥ ·)) (i j : Nat) (h : i ≤ j) (b : j ≤ 63) :
    l[j]?.getD 0 ≤ l[i]?.getD 0 := by
  have hi : i < l.length := by omega
  have hj : j < l.length := by omega
  rw [List.getElem?_eq_getElem hi, List.getElem?_eq_getElem hj]
  rcases Nat.eq_or_lt_of_le h with eq | lt
  · subst j; exact Nat.le_refl _
  · exact List.pairwise_iff_getElem.mp sorted i j hi hj lt

private theorem forward_order : z64Phi.Pairwise (· ≥ ·) := by decide +kernel
private theorem ceiling_order : z64Hi.Pairwise (· ≥ ·) := by decide +kernel

theorem phi_antitone : ∀ a b, a ≤ b → phiQ b ≤ phiQ a := by
  intro a b h
  exact table_order z64Phi rfl forward_order _ _ (by omega : min 63 a ≤ min 63 b) (by omega)

theorem phi_range : ∀ a, 0 ≤ phiQ a ∧ phiQ a ≤ 2048 := by
  intro a
  exact ⟨Nat.zero_le _, phi_antitone 0 a (Nat.zero_le _)⟩

theorem bin_order : ∀ a b, a ≤ b → binQ a ≤ binQ b ∧ binQ b ≤ 63 := by
  intro a b h
  unfold binQ
  omega

theorem ceiling_antitone : ∀ a b, a ≤ b → topQ b ≤ topQ a := by
  intro a b h
  have := bin_order a b h
  exact table_order z64Hi rfl ceiling_order _ _ this.1 this.2

theorem inverse_order : ∀ a b, a ≤ b →
    invQ b ≤ invQ a + 1 ∧ (binQ a = binQ b → invQ b ≤ invQ a) := by
  intro a b h
  have le := ceiling_antitone a b h
  unfold invQ
  constructor
  · split <;> split <;> omega
  · intro eq
    rw [eq]
    split <;> split <;> omega

private theorem strict_drop : ∀ i : Fin 63,
    z64Cut[i.val]?.getD 0 ≤ 12288 →
    z64Hi[i.val+1]?.getD 0 < z64Hi[i.val]?.getD 0 := by decide +kernel

theorem inverse_antitone : ∀ a b, a ≤ b → b ≤ 12288 → invQ b ≤ invQ a := by
  intro a b h hb
  rcases Nat.eq_or_lt_of_le (bin_order a b h).1 with eq | lt
  · exact (inverse_order a b h).2 eq
  have top := ceiling_antitone a b h
  have bound := (bin_order a b h).2
  unfold invQ
  by_cases dec : z64Cut[binQ a]?.getD 0 ≤ a
  · have drop : topQ b < topQ a := Nat.lt_of_le_of_lt
      (table_order z64Hi rfl ceiling_order (binQ a+1) (binQ b) lt bound)
      (strict_drop ⟨binQ a,by omega⟩ (Nat.le_trans dec (by omega)))
    split <;> omega
  · split <;> omega

theorem inverse_safe : ∀ t, t ≤ 12288 →
    1 ≤ topQ t ∧ topQ t ≤ 63 ∧ 0 ≤ invQ t ∧ invQ t ≤ 63 := by
  intro t _
  have hu : topQ t ≤ 63 := ceiling_antitone 0 t (Nat.zero_le _)
  have h := table_order z64Hi rfl ceiling_order (binQ t) 63
    (bin_order t t (Nat.le_refl _)).2 (Nat.le_refl _)
  change 1 ≤ topQ t at h
  unfold invQ
  omega

theorem six_costs_safe : ∀ a b c d e f,
    let t := phiQ a + phiQ b + phiQ c + phiQ d + phiQ e + phiQ f
    t ≤ 12288 ∧ t < 32768 ∧ t < 2147483648 ∧ phiQ f ≤ t ∧ invQ (t-phiQ f) ≤ 63 := by
  intro a b c d e f t
  have ha := phi_range a
  have hb := phi_range b
  have hc := phi_range c
  have hd := phi_range d
  have he := phi_range e
  have hf := phi_range f
  have ht : t ≤ 12288 := by unfold t; omega
  exact ⟨ht, by omega, by omega, by unfold t; omega, (inverse_safe _ (by omega)).2.2.2⟩

/-! ### Bit packing, counter domain and finite union bound -/

theorem counter_segments : ∀ w, w < 1024 →
    decodeW (counterW w) = w ∧
    (counterW w).length + 12 = (if w < 256 then 13 else 16) := by
  intro w hw
  unfold counterW
  split <;> simp [decodeW] <;> omega

theorem counter_unique : ∀ k i j, k ≤ 65536 → i < k → j < k →
    counterW (i/64) = counterW (j/64) → i%64 = j%64 → i = j := by
  intro k i j h hi hj eq bits
  have a := (counter_segments (i/64) (by omega)).1
  have b := (counter_segments (j/64) (by omega)).1
  rw [eq] at a
  omega

theorem whitening_inverse : ∀ k s x, whitenK k s (whitenK k s x) = x := by
  intro k s x
  simp [whitenK, BitVec.xor_assoc]

theorem keyed_roundtrip : ∀ b (mac : BitVec b → BitVec 40) s x,
    openK mac s (sealK mac s x) = some x := by
  intro b mac s x
  simp only [openK, sealK, whitening_inverse, BitVec.extractLsb'_append_eq_right,
    BitVec.extractLsb'_append_eq_left, ite_true]

private theorem count_step (xs : List Nat) (e : Nat → Bool) (es : List (Nat → Bool)) :
    falseCount xs (e::es) ≤ (xs.filter e).length + falseCount xs es := by
  unfold falseCount
  induction xs with
  | nil => simp
  | cons x xs ih =>
    simp only [List.any_cons] at ih
    cases he : e x <;> cases hs : es.any (fun f => f x) <;>
      simp [he, hs] <;> omega

theorem sip_union : ∀ (xs : List Nat) (events : List (Nat → Bool)),
    (∀ e ∈ events, (xs.filter e).length * 2^40 ≤ xs.length) →
    falseCount xs events * 2^40 ≤ events.length * xs.length := by
  intro xs events h
  induction events with
  | nil =>
    have zero : falseCount xs [] = 0 := by
      unfold falseCount
      clear h
      induction xs with
      | nil => rfl
      | cons x xs ih => exact ih
    rw [zero, Nat.zero_mul, List.length_nil, Nat.zero_mul]
    exact Nat.le_refl _
  | cons e es ih =>
    have ht := ih (fun f hf => h f (by simp [hf]))
    have he := h e (by simp)
    have bound := Nat.mul_le_mul_right (2^40) (count_step xs e es)
    rw [Nat.add_mul] at bound
    rw [List.length_cons, Nat.succ_mul, Nat.add_comm]
    exact Nat.le_trans bound (Nat.add_le_add he ht)

end BobcatBounds
