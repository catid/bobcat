/-
  BobcatBounds/Commit.lean
  Verify-Then-Commit (`VTC`) Non-Mutation & Atomic Batch Theorems (Section 6.10):
    62 `failure_no_store`
    63 `batch_commit_atomic`
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures
import BobcatBounds.Verify

namespace BobcatBounds

/-- Theorem 62 (`failure_no_store`):
    For every completed public operation (`runPublicOp` and `softFinishStep`) returning status
    other than `OpStatus.ok`, no store is appended to the protected caller store trace and all
    protected caller output buffers and reports remain byte-identical to their initial values. -/
theorem failure_no_store
    {Report : Type}
    (initMem : CallerMemoryState Report)
    (stageInScratch : List (BitVec 8) → (OpStatus × List (BitVec 8) × Option (List (BitVec 8) × Report)))
    (memSoft : CallerMemoryState VerifyOutcome)
    (staged : List (BitVec 8)) (prof gen : Nat) (vr : VerifyOutcome) :
    (let (st, finalMem) := runPublicOp initMem stageInScratch
     st ≠ OpStatus.ok →
       finalMem.protectedPayload = initMem.protectedPayload ∧
       finalMem.protectedReport = initMem.protectedReport ∧
       finalMem.protectedStoreTrace = initMem.protectedStoreTrace) ∧
    (let (stSoft, finalSoft) := softFinishStep memSoft staged prof gen vr
     stSoft ≠ OpStatus.ok →
       finalSoft.protectedPayload = memSoft.protectedPayload ∧
       finalSoft.protectedReport = memSoft.protectedReport ∧
       finalSoft.protectedStoreTrace = memSoft.protectedStoreTrace) := by
  constructor
  · dsimp only
    unfold runPublicOp
    cases hStage : stageInScratch initMem.scratch with
    | mk st rest =>
      cases rest with
      | mk newScratch optRes =>
        dsimp only
        cases st with
        | ok =>
          cases optRes with
          | some pair =>
            cases pair with
            | mk outBytes outRep =>
              intro hNe
              exact False.elim (hNe rfl)
          | none =>
            intro _
            exact ⟨rfl, rfl, rfl⟩
        | errRejectedUnverified => intro _; exact ⟨rfl, rfl, rfl⟩
        | errUncorrectable      => intro _; exact ⟨rfl, rfl, rfl⟩
        | errInvalidArg         => intro _; exact ⟨rfl, rfl, rfl⟩
        | errInternal           => intro _; exact ⟨rfl, rfl, rfl⟩
  · dsimp only
    unfold softFinishStep
    cases hIss : VerifiedTicket.issue? staged prof gen vr with
    | none =>
      intro _
      exact ⟨rfl, rfl, rfl⟩
    | some tk =>
      dsimp only
      split
      · intro hNe
        exact False.elim (hNe rfl)
      · intro _
        exact ⟨rfl, rfl, rfl⟩

/-- Theorem 63 (`batch_commit_atomic`):
    In `B`-word batch execution (`runAtomicBatch`), any failing lane (`stagedLanes i = none`)
    leaves all `B` caller output buffers and all `B` caller reports completely unchanged;
    conversely, an `OpStatus.ok` batch writes exact declared prefixes on every lane (preserving
    unused trailing capacity) with every lane satisfying either its hard radius predicate or the
    full VTC verified-ticket gate (`H0, NP, Forney, Checks, TailBound` and no tie). -/
theorem batch_commit_atomic
    {B : Nat} {HardValid : List (BitVec 8) → Prop}
    (init : BatchCallerState B)
    (newScratch : List (BitVec 8))
    (stagedLanes : Fin B → Option (StagedLaneProof HardValid)) :
    let (st, finalState) := runAtomicBatch init newScratch stagedLanes
    ((∃ i : Fin B, stagedLanes i = none) →
      st ≠ OpStatus.ok ∧
      (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
      (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
    (st = OpStatus.ok →
      ∀ j : Fin B, ∃ lp : StagedLaneProof HardValid,
        stagedLanes j = some lp ∧
        finalState.outputs j = writeDeclaredPrefix (init.outputs j) lp.payload ∧
        (finalState.outputs j).take lp.payload.length = lp.payload ∧
        (finalState.outputs j).drop lp.payload.length = (init.outputs j).drop lp.payload.length ∧
        finalState.reports j = lp.report ∧
        (HardValid lp.payload ∨
          (lp.report.accepted = true ∧
           lp.report.h0Evaluated = true ∧
           lp.report.npPass = true ∧
           lp.report.forneyPass = true ∧
           lp.report.checksPass = true ∧
           lp.report.tailBound = true ∧
           lp.report.hasTie = false))) := by
  unfold runAtomicBatch
  cases hAll : (List.finRange B).all (fun i => (stagedLanes i).isSome)
  · simp only [Bool.false_eq_true, ↓reduceIte]
    constructor
    · intro _
      simp
    · intro hOk
      cases hOk
  · simp only [↓reduceIte]
    constructor
    · rintro ⟨i, hiNone⟩
      have hs := List.all_eq_true.mp hAll i (List.mem_finRange i)
      rw [hiNone] at hs
      cases hs
    · intro _ j
      have hj := List.all_eq_true.mp hAll j (List.mem_finRange j)
      cases hLane : stagedLanes j with
      | none =>
        rw [hLane] at hj
        cases hj
      | some lp =>
        refine ⟨lp, rfl, rfl, ?_, ?_, rfl, ?_⟩
        · simp [writeDeclaredPrefix]
        · simp [writeDeclaredPrefix]
        · cases lp with
          | hardChecked p r hH =>
            exact Or.inl hH
          | softVerified tk vr hIss =>
            right
            dsimp only [StagedLaneProof.report]
            unfold VerifiedTicket.issue? at hIss
            cases hW : vr.winner with
            | none => rw [hW] at hIss; cases hIss
            | some w =>
              cases hL : vr.logPostRatio with
              | none => rw [hW, hL] at hIss; cases hIss
              | some q =>
                rw [hW, hL] at hIss
                dsimp only at hIss
                split at hIss
                case isTrue hFlags =>
                  simp only [Bool.and_eq_true, Bool.not_eq_true', decide_eq_true_eq] at hFlags
                  rcases hFlags with ⟨⟨⟨⟨⟨⟨⟨hAcc, _⟩, hNoTie⟩, hH0⟩, hNp⟩, hFor⟩, hChk⟩, hTail⟩
                  exact ⟨hAcc, hH0, hNp, hFor, hChk, hTail, hNoTie⟩
                case isFalse =>
                  cases hIss

end BobcatBounds
