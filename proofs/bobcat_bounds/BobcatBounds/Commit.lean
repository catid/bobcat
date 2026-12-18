/-
  BobcatBounds/Commit.lean
  Verify-Then-Commit (`VTC`) Non-Mutation, RS1B Staged Commit-Loop Refinement & ACK Soundness (Section 6.10):
    62 `failure_no_store`
    63 `batch_commit_atomic`
    64 `ack_reference_sound`
-/

import BobcatBounds.Defs
import BobcatBounds.Fixtures
import BobcatBounds.Verify

namespace BobcatBounds

private theorem rs1bCheckDecodeLoop_ok_iff {B : Nat} (words : Fin B → Rs1bStagedWord) :
    ∀ ws : List (Fin B),
      rs1bCheckDecodeLoop words ws = OpStatus.ok ↔
        ∀ w ∈ ws, (words w).status = OpStatus.ok
  | [] => by
      simp [rs1bCheckDecodeLoop]
  | w :: rest => by
      unfold rs1bCheckDecodeLoop
      by_cases hw : (words w).status = OpStatus.ok
      · have hBne : ((words w).status != OpStatus.ok) = false := by simp [hw]
        rw [hBne]
        simp only [Bool.false_eq_true, ↓reduceIte, List.mem_cons]
        rw [rs1bCheckDecodeLoop_ok_iff words rest]
        constructor
        · intro hRest u hu
          rcases hu with rfl | hIn
          · exact hw
          · exact hRest u hIn
        · intro hAll u hIn
          exact hAll u (Or.inr hIn)
      · have hBne : ((words w).status != OpStatus.ok) = true := bne_iff_ne.mpr hw
        rw [hBne]
        simp only [↓reduceIte, List.mem_cons]
        constructor
        · intro hEq
          exact False.elim (hw hEq)
        · intro hAll
          exact False.elim (hw (hAll w (Or.inl rfl)))

private theorem rs1bPreValidateLoop_ok_iff {B : Nat} (init : BatchCallerState B)
    (exactBytes profileTag : Nat) (words : Fin B → Rs1bStagedWord) :
    ∀ ws : List (Fin B),
      rs1bPreValidateLoop init exactBytes profileTag words ws = OpStatus.ok ↔
        ∀ w ∈ ws,
          (words w).ticketSlot.validateSoft
            (init.outputs w) (words w).stagedCw exactBytes profileTag (w.val + 1) (words w).stagedRep =
            OpStatus.ok
  | [] => by
      simp [rs1bPreValidateLoop]
  | w :: rest => by
      unfold rs1bPreValidateLoop
      dsimp only
      let vst := (words w).ticketSlot.validateSoft
        (init.outputs w) (words w).stagedCw exactBytes profileTag (w.val + 1) (words w).stagedRep
      change (if vst != OpStatus.ok then vst else rs1bPreValidateLoop init exactBytes profileTag words rest) =
          OpStatus.ok ↔ _
      by_cases hv : vst = OpStatus.ok
      · have hBne : (vst != OpStatus.ok) = false := by simp [hv]
        rw [hBne]
        simp only [Bool.false_eq_true, ↓reduceIte, List.mem_cons]
        rw [rs1bPreValidateLoop_ok_iff init exactBytes profileTag words rest]
        constructor
        · intro hRest u hu
          rcases hu with rfl | hIn
          · exact hv
          · exact hRest u hIn
        · intro hAll u hIn
          exact hAll u (Or.inr hIn)
      · have hBne : (vst != OpStatus.ok) = true := bne_iff_ne.mpr hv
        rw [hBne]
        simp only [↓reduceIte, List.mem_cons]
        constructor
        · intro hEq
          exact False.elim (hv hEq)
        · intro hAll
          exact False.elim (hv (hAll w (Or.inl rfl)))

private theorem rs1bCommitSoftLoop_all_valid {B : Nat}
    (init : BatchCallerState B)
    (exactBytes profileTag : Nat)
    (words : Fin B → Rs1bStagedWord) :
    ∀ (ws : List (Fin B))
      (tickets : Fin B → VerifiedTicketSlot)
      (st : BatchCallerState B),
      ws.Nodup →
      (∀ u ∈ ws,
        tickets u = (words u).ticketSlot ∧
        st.outputs u = init.outputs u ∧
        st.reports u = init.reports u ∧
        (words u).ticketSlot.validateSoft
          (init.outputs u) (words u).stagedCw exactBytes profileTag (u.val + 1) (words u).stagedRep =
          OpStatus.ok) →
      let (cst, finalTickets, finalSt) :=
        rs1bCommitSoftLoop exactBytes profileTag words ws tickets st
      cst = OpStatus.ok ∧
      finalSt.scratch = st.scratch ∧
      (∀ j : Fin B,
        if j ∈ ws then
          finalTickets j = { (words j).ticketSlot with consumed := true } ∧
          finalSt.outputs j = writeDeclaredPrefix (init.outputs j) (words j).stagedCw ∧
          finalSt.reports j = (words j).stagedRep
        else
          finalTickets j = tickets j ∧
          finalSt.outputs j = st.outputs j ∧
          finalSt.reports j = st.reports j)
  | [], tickets, st, _, _ => by
      simp [rs1bCommitSoftLoop]
  | w :: rest, tickets, st, hNd, hPre => by
      rw [List.nodup_cons] at hNd
      rcases hNd with ⟨hwNotIn, hNdRest⟩
      rcases hPre w List.mem_cons_self with ⟨hTkW, hOutW, hRepW, hValW⟩
      unfold rs1bCommitSoftLoop
      dsimp only
      have hCommitW :
          (tickets w).commitSoft (st.outputs w) (st.reports w)
            (words w).stagedCw exactBytes profileTag (w.val + 1) (words w).stagedRep =
          (OpStatus.ok,
           { (words w).ticketSlot with consumed := true },
           writeDeclaredPrefix (init.outputs w) (words w).stagedCw,
           (words w).stagedRep) := by
        rw [hTkW, hOutW]
        unfold VerifiedTicketSlot.commitSoft
        rw [hValW]
        rfl
      rw [hCommitW]
      dsimp only
      have hOkFalse : (OpStatus.ok != OpStatus.ok) = false := rfl
      rw [hOkFalse]
      simp only [Bool.false_eq_true, ↓reduceIte]
      let tickets' : Fin B → VerifiedTicketSlot :=
        fun j => if j == w then { (words w).ticketSlot with consumed := true } else tickets j
      let st' : BatchCallerState B :=
        { st with
          outputs := fun j =>
            if j == w then writeDeclaredPrefix (init.outputs w) (words w).stagedCw else st.outputs j,
          reports := fun j =>
            if j == w then (words w).stagedRep else st.reports j }
      have hPreRest : ∀ u ∈ rest,
          tickets' u = (words u).ticketSlot ∧
          st'.outputs u = init.outputs u ∧
          st'.reports u = init.reports u ∧
          (words u).ticketSlot.validateSoft
            (init.outputs u) (words u).stagedCw exactBytes profileTag (u.val + 1) (words u).stagedRep =
            OpStatus.ok := by
        intro u huIn
        have huNe : u ≠ w := fun hEq => hwNotIn (hEq ▸ huIn)
        have huBeqF : (u == w) = false := beq_false_of_ne huNe
        rcases hPre u (List.mem_cons_of_mem w huIn) with ⟨h1, h2, h3, h4⟩
        dsimp only [tickets', st']
        rw [huBeqF]
        exact ⟨h1, h2, h3, h4⟩
      have hSub := rs1bCommitSoftLoop_all_valid init exactBytes profileTag words rest tickets' st' hNdRest hPreRest
      rcases hMatch : rs1bCommitSoftLoop exactBytes profileTag words rest tickets' st' with
        ⟨cstF, tkF, stF⟩
      rw [hMatch] at hSub
      dsimp only at hSub ⊢
      rcases hSub with ⟨hCstOk, hScrEq, hLanes⟩
      refine ⟨hCstOk, hScrEq, ?_⟩
      intro j
      have hLaneJ := hLanes j
      by_cases hjRest : j ∈ rest
      · have hjCons : j ∈ w :: rest := List.mem_cons_of_mem w hjRest
        simp only [hjRest, hjCons, ↓reduceIte] at hLaneJ ⊢
        exact hLaneJ
      · simp only [hjRest, ↓reduceIte] at hLaneJ
        by_cases hjw : j = w
        · subst hjw
          simp only [List.mem_cons, true_or, ↓reduceIte]
          dsimp only [tickets', st'] at hLaneJ
          simp only [beq_self_eq_true, ↓reduceIte] at hLaneJ
          exact hLaneJ
        · have hjNotCons : ¬(j ∈ w :: rest) := by
            intro hm
            rcases List.mem_cons.mp hm with hEq | hIn
            · exact hjw hEq
            · exact hjRest hIn
          simp only [hjNotCons, ↓reduceIte]
          have hjBeqF : (j == w) = false := beq_false_of_ne hjw
          dsimp only [tickets', st'] at hLaneJ
          rw [hjBeqF] at hLaneJ
          simpa using hLaneJ

private theorem rs1bSoftBatchExec_spec {B : Nat}
    (init : BatchCallerState B)
    (newScratch : List (BitVec 8))
    (exactBytes profileTag : Nat)
    (words : Fin B → Rs1bStagedWord) :
    let (st, finalTickets, finalState) :=
      rs1bSoftBatchExec init newScratch exactBytes profileTag words
    ((∃ i : Fin B,
        (words i).status ≠ OpStatus.ok ∨
        (words i).ticketSlot.validateSoft
          (init.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1) (words i).stagedRep ≠
          OpStatus.ok) →
      st ≠ OpStatus.ok ∧
      (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
      (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
    ((∀ i : Fin B,
        (words i).status = OpStatus.ok ∧
        (words i).ticketSlot.validateSoft
          (init.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1) (words i).stagedRep =
          OpStatus.ok) →
      st = OpStatus.ok ∧
      (∃ softLanes : Fin B → Option (StagedLaneProof (fun _ => False)),
        (∀ j : Fin B, (softLanes j).isSome = true) ∧
        runAtomicBatch init newScratch softLanes = (OpStatus.ok, finalState)) ∧
      (∀ j : Fin B,
        (finalTickets j).consumed = true ∧
        (finalTickets j).validateSoft
          (finalState.outputs j) (words j).stagedCw exactBytes profileTag (j.val + 1) (words j).stagedRep ≠
          OpStatus.ok ∧
        (words j).stagedCw.length = exactBytes ∧
        exactBytes ≤ (init.outputs j).length ∧
        finalState.outputs j = writeDeclaredPrefix (init.outputs j) (words j).stagedCw ∧
        (finalState.outputs j).take exactBytes = (words j).stagedCw ∧
        (finalState.outputs j).drop exactBytes = (init.outputs j).drop exactBytes ∧
        finalState.reports j = (words j).stagedRep ∧
        (words j).stagedRep.accepted = true ∧
        (words j).stagedRep.h0Evaluated = true ∧
        (words j).stagedRep.npPass = true ∧
        (words j).stagedRep.forneyPass = true ∧
        (words j).stagedRep.checksPass = true ∧
        (words j).stagedRep.tailBound = true ∧
        (words j).stagedRep.hasTie = false)) := by
  dsimp only
  unfold rs1bSoftBatchExec
  dsimp only
  let afterScratch : BatchCallerState B := { init with scratch := newScratch }
  constructor
  · rintro ⟨i, hFailI⟩
    by_cases hDst : rs1bCheckDecodeLoop words (List.finRange B) = OpStatus.ok
    · have hBne1 : (rs1bCheckDecodeLoop words (List.finRange B) != OpStatus.ok) = false := by simp [hDst]
      rw [hBne1]
      simp only [Bool.false_eq_true, ↓reduceIte]
      have hDecAll := (rs1bCheckDecodeLoop_ok_iff words (List.finRange B)).mp hDst
      have hDecI := hDecAll i (List.mem_finRange i)
      have hValFailI :
          (words i).ticketSlot.validateSoft
            (init.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1) (words i).stagedRep ≠
            OpStatus.ok := by
        rcases hFailI with h1 | h2
        · exact False.elim (h1 hDecI)
        · exact h2
      have hVstNe : rs1bPreValidateLoop afterScratch exactBytes profileTag words (List.finRange B) ≠ OpStatus.ok := by
        intro hVstOk
        have hValAll :=
          (rs1bPreValidateLoop_ok_iff afterScratch exactBytes profileTag words (List.finRange B)).mp hVstOk
        exact hValFailI (hValAll i (List.mem_finRange i))
      have hBne2 : (rs1bPreValidateLoop afterScratch exactBytes profileTag words (List.finRange B) != OpStatus.ok) = true :=
        bne_iff_ne.mpr hVstNe
      dsimp only [afterScratch] at hBne2 hVstNe
      rw [hBne2]
      exact ⟨hVstNe, fun _ => rfl, fun _ => rfl⟩
    · have hBne1 : (rs1bCheckDecodeLoop words (List.finRange B) != OpStatus.ok) = true := bne_iff_ne.mpr hDst
      rw [hBne1]
      exact ⟨hDst, fun _ => rfl, fun _ => rfl⟩
  · intro hAllOk
    have hDstOk : rs1bCheckDecodeLoop words (List.finRange B) = OpStatus.ok :=
      (rs1bCheckDecodeLoop_ok_iff words (List.finRange B)).mpr (fun w _ => (hAllOk w).1)
    have hVstOk : rs1bPreValidateLoop afterScratch exactBytes profileTag words (List.finRange B) = OpStatus.ok :=
      (rs1bPreValidateLoop_ok_iff afterScratch exactBytes profileTag words (List.finRange B)).mpr
        (fun w _ => (hAllOk w).2)
    have hBne1 : (rs1bCheckDecodeLoop words (List.finRange B) != OpStatus.ok) = false := by simp [hDstOk]
    have hBne2 : (rs1bPreValidateLoop afterScratch exactBytes profileTag words (List.finRange B) != OpStatus.ok) = false := by
      simp [hVstOk]
    dsimp only [afterScratch] at hBne2
    rw [hBne1]
    simp only [Bool.false_eq_true, ↓reduceIte]
    rw [hBne2]
    simp only [Bool.false_eq_true, ↓reduceIte]
    let initTickets : Fin B → VerifiedTicketSlot := fun w => (words w).ticketSlot
    have hCommit := rs1bCommitSoftLoop_all_valid afterScratch exactBytes profileTag words
      (List.finRange B) initTickets afterScratch (List.nodup_finRange B)
      (fun u _ => ⟨rfl, rfl, rfl, (hAllOk u).2⟩)
    rcases hLoop : rs1bCommitSoftLoop exactBytes profileTag words (List.finRange B) initTickets afterScratch
      with ⟨cstF, finalTickets, finalState⟩
    rw [hLoop] at hCommit
    dsimp only at hCommit ⊢
    rcases hCommit with ⟨hCstOk, hScrF, hLanesF⟩
    refine ⟨hCstOk, ?_, ?_⟩
    · let softLanes : Fin B → Option (StagedLaneProof (fun _ => False)) := fun j =>
        match hTk : (words j).ticketSlot.ticket? with
        | none => none
        | some tk =>
            if hIss : VerifiedTicket.issue? tk.stagedBytes tk.profileTag tk.generation (words j).stagedRep = some tk then
              some (StagedLaneProof.softVerified tk (words j).stagedRep hIss)
            else
              none
      have hSoftSome : ∀ j : Fin B,
          ∃ lp : StagedLaneProof (fun _ => False),
            softLanes j = some lp ∧
            lp.payload = (words j).stagedCw ∧
            lp.report = (words j).stagedRep := by
        intro j
        rcases VerifiedTicketSlot.validateSoft_ok_iff
            (words j).ticketSlot (init.outputs j) (words j).stagedCw exactBytes profileTag (j.val + 1)
            (words j).stagedRep (hAllOk j).2 with
          ⟨tk, hSlotSome, _, _, hBytesEq, _, _, _, hIss, _⟩
        dsimp only [softLanes]
        rw [hSlotSome]
        simp only [hIss, ↓reduceDIte]
        exact ⟨StagedLaneProof.softVerified tk (words j).stagedRep hIss, rfl, hBytesEq, rfl⟩
      have hIsSome : ∀ j : Fin B, (softLanes j).isSome = true := by
        intro j
        rcases hSoftSome j with ⟨lp, hEq, _, _⟩
        rw [hEq]; rfl
      refine ⟨softLanes, hIsSome, ?_⟩
      unfold runAtomicBatch
      have hAllTrue : ((List.finRange B).all (fun i => (softLanes i).isSome)) = true :=
        List.all_eq_true.mpr (fun i _ => hIsSome i)
      rw [hAllTrue]
      simp only [↓reduceIte, Prod.mk.injEq, true_and]
      cases finalState with
      | mk fOut fRep fScr =>
        dsimp only [afterScratch] at hScrF hLanesF ⊢
        congr 1
        · funext j
          rcases hSoftSome j with ⟨lp, hEqLp, hPayLp, _⟩
          have hjMem : j ∈ List.finRange B := List.mem_finRange j
          have hLj := hLanesF j
          simp only [hjMem, ↓reduceIte] at hLj
          rw [hEqLp]
          dsimp only
          rw [hPayLp, hLj.2.1]
        · funext j
          rcases hSoftSome j with ⟨lp, hEqLp, _, hRepLp⟩
          have hjMem : j ∈ List.finRange B := List.mem_finRange j
          have hLj := hLanesF j
          simp only [hjMem, ↓reduceIte] at hLj
          rw [hEqLp]
          dsimp only
          rw [hRepLp, hLj.2.2]
        · exact hScrF.symm
    · intro j
      have hjMem : j ∈ List.finRange B := List.mem_finRange j
      have hLj := hLanesF j
      simp only [hjMem, ↓reduceIte] at hLj
      dsimp only [afterScratch] at hLj
      rcases hLj with ⟨hTkJ, hOutJ, hRepJ⟩
      rcases VerifiedTicketSlot.validateSoft_ok_iff
          (words j).ticketSlot (init.outputs j) (words j).stagedCw exactBytes profileTag (j.val + 1)
          (words j).stagedRep (hAllOk j).2 with
        ⟨tk, _, _, hCap, _, hLenCw, _, _, _, hAcc, hH0, hNp, hFor, hChk, hTail, hNoTie⟩
      have hConsTrue : (finalTickets j).consumed = true := by
        rw [hTkJ]
      have hReplayFail :
          (finalTickets j).validateSoft
            (finalState.outputs j) (words j).stagedCw exactBytes profileTag (j.val + 1) (words j).stagedRep ≠
            OpStatus.ok := by
        intro hAgain
        rcases VerifiedTicketSlot.validateSoft_ok_iff _ _ _ _ _ _ _ hAgain with ⟨_, _, hConsFalse, _⟩
        rw [hConsTrue] at hConsFalse
        cases hConsFalse
      have hTake : (finalState.outputs j).take exactBytes = (words j).stagedCw := by
        rw [hOutJ, ← hLenCw]
        simp [writeDeclaredPrefix]
      have hDrop : (finalState.outputs j).drop exactBytes = (init.outputs j).drop exactBytes := by
        rw [hOutJ, ← hLenCw]
        simp [writeDeclaredPrefix]
      exact ⟨hConsTrue, hReplayFail, hLenCw, hCap, hOutJ, hTake, hDrop, hRepJ,
             hAcc, hH0, hNp, hFor, hChk, hTail, hNoTie⟩

/-- Theorem 62 (`failure_no_store`):
    For every completed public operation (`runPublicOp`, `softFinishStep`, and the 3-phase
    multi-word RS1B staged pre-validation/commit pipeline `rs1bSoftBatchExec`) returning status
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
       finalSoft.protectedStoreTrace = memSoft.protectedStoreTrace) ∧
    (∀ {B : Nat} (initBatch : BatchCallerState B) (newScratch : List (BitVec 8))
       (exactBytes profileTag : Nat) (words : Fin B → Rs1bStagedWord),
      let (stBatch, _, finalBatch) :=
        rs1bSoftBatchExec initBatch newScratch exactBytes profileTag words
      stBatch ≠ OpStatus.ok →
        (∀ j : Fin B, finalBatch.outputs j = initBatch.outputs j) ∧
        (∀ j : Fin B, finalBatch.reports j = initBatch.reports j)) := by
  refine ⟨?_, ?_, ?_⟩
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
  · intro B initBatch newScratch exactBytes profileTag words
    have hSpec := rs1bSoftBatchExec_spec initBatch newScratch exactBytes profileTag words
    rcases hExec : rs1bSoftBatchExec initBatch newScratch exactBytes profileTag words with
      ⟨stB, tkB, finalB⟩
    rw [hExec] at hSpec
    dsimp only at hSpec ⊢
    intro hStNe
    by_cases hAnyFail :
        ∃ i : Fin B,
          (words i).status ≠ OpStatus.ok ∨
          (words i).ticketSlot.validateSoft
            (initBatch.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1)
            (words i).stagedRep ≠ OpStatus.ok
    · exact ⟨(hSpec.1 hAnyFail).2.1, (hSpec.1 hAnyFail).2.2⟩
    · have hAll : ∀ i : Fin B,
          (words i).status = OpStatus.ok ∧
          (words i).ticketSlot.validateSoft
            (initBatch.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1)
            (words i).stagedRep = OpStatus.ok := by
        intro i
        constructor
        · by_cases h1 : (words i).status = OpStatus.ok
          · exact h1
          · exact False.elim (hAnyFail ⟨i, Or.inl h1⟩)
        · by_cases h2 :
              (words i).ticketSlot.validateSoft
                (initBatch.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1)
                (words i).stagedRep = OpStatus.ok
          · exact h2
          · exact False.elim (hAnyFail ⟨i, Or.inr h2⟩)
      exact False.elim (hStNe (hSpec.2 hAll).1)

/-- Theorem 63 (`batch_commit_atomic`):
    1. **Abstract `B`-Lane Atomic Batch Specification (`runAtomicBatch`):** Any failing lane
       leaves all `B` caller output buffers and reports unchanged; an `OpStatus.ok` batch writes
       exact declared prefixes on every lane (preserving trailing capacity) under either hard
       radius validity or full VTC soft verification.
    2. **RS1B Multi-Word Pre-Validation & Sequential Commit-Loop Refinement (`rs1bSoftBatchExec`,
       `src/rs1b/soft.cpp:1473-1505`):** If any word fails staged decoding or `validateSoft`
       before Phase 3, `0` caller outputs or reports are mutated; when all `B` tickets pass
       pre-validation, the sequential word-by-word `commitSoft` loop cannot fail mid-loop,
       consumes every ticket (`consumed = true`, blocking replay), writes all `B` outputs and
       reports atomically, and refines `runAtomicBatch`. -/
theorem batch_commit_atomic :
    (∀ {B : Nat} {HardValid : List (BitVec 8) → Prop}
       (init : BatchCallerState B)
       (newScratch : List (BitVec 8))
       (stagedLanes : Fin B → Option (StagedLaneProof HardValid)),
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
             lp.report.hasTie = false)))) ∧
    (∀ {B : Nat}
       (init : BatchCallerState B)
       (newScratch : List (BitVec 8))
       (exactBytes profileTag : Nat)
       (words : Fin B → Rs1bStagedWord),
      let (st, finalTickets, finalState) :=
        rs1bSoftBatchExec init newScratch exactBytes profileTag words
      ((∃ i : Fin B,
          (words i).status ≠ OpStatus.ok ∨
          (words i).ticketSlot.validateSoft
            (init.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1) (words i).stagedRep ≠
            OpStatus.ok) →
        st ≠ OpStatus.ok ∧
        (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
        (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
      ((∀ i : Fin B,
          (words i).status = OpStatus.ok ∧
          (words i).ticketSlot.validateSoft
            (init.outputs i) (words i).stagedCw exactBytes profileTag (i.val + 1) (words i).stagedRep =
            OpStatus.ok) →
        st = OpStatus.ok ∧
        (∃ softLanes : Fin B → Option (StagedLaneProof (fun _ => False)),
          (∀ j : Fin B, (softLanes j).isSome = true) ∧
          runAtomicBatch init newScratch softLanes = (OpStatus.ok, finalState)) ∧
        (∀ j : Fin B,
          (finalTickets j).consumed = true ∧
          (finalTickets j).validateSoft
            (finalState.outputs j) (words j).stagedCw exactBytes profileTag (j.val + 1) (words j).stagedRep ≠
            OpStatus.ok ∧
          (words j).stagedCw.length = exactBytes ∧
          exactBytes ≤ (init.outputs j).length ∧
          finalState.outputs j = writeDeclaredPrefix (init.outputs j) (words j).stagedCw ∧
          (finalState.outputs j).take exactBytes = (words j).stagedCw ∧
          (finalState.outputs j).drop exactBytes = (init.outputs j).drop exactBytes ∧
          finalState.reports j = (words j).stagedRep ∧
          (words j).stagedRep.accepted = true ∧
          (words j).stagedRep.h0Evaluated = true ∧
          (words j).stagedRep.npPass = true ∧
          (words j).stagedRep.forneyPass = true ∧
          (words j).stagedRep.checksPass = true ∧
          (words j).stagedRep.tailBound = true ∧
          (words j).stagedRep.hasTie = false))) := by
  constructor
  · intro B HardValid init newScratch stagedLanes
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
  · intro B init newScratch exactBytes profileTag words
    exact rs1bSoftBatchExec_spec init newScratch exactBytes profileTag words

/-- Theorem 64 (`ack_reference_sound`):
    Trusted-reference control-flow & VTC gate soundness for `bobcat_vara_hf_ack`
    (`src/vara_hf/engine.cpp:ack_entry`): `bobcat_vara_hf_ack` accepts an explicit caller-supplied
    `trusted_payload` reference for `(state->session, state->sequence)`, runs soft-verified bulk
    decoding into stack-local `stagedPayload`, and compares `stagedPayload == trusted_payload`
    before writing the 16-byte (`128`-bit) control-encoded ACK frame. Conditionally on the caller's
    `trustedRef` supplying the authentic `senderTruePayload` for `(stateSession, stateSeq)`,
    `varaAckStep` emits `OpStatus.ok` (or mutates protected caller memory) ONLY when a valid
    `VerifiedTicket` was issued AND `stagedPayload = senderTruePayload` (`0` false-ACK writes in
    trusted-reference mode; receivers without an out-of-band reference decode normally via
    `bobcat_vara_hf_decode` under the statistical `bobcat_verify` false-alarm/posterior bounds
    `35, 39, 41`). -/
theorem ack_reference_sound
    (initMem : CallerMemoryState VerifyOutcome)
    (stateSession stateSeq expectedProfile expectedGen : Nat)
    (stagedPayload senderTruePayload : List (BitVec 8))
    (vr : VerifyOutcome)
    (trustedRef : Option TrustedAckReference)
    (ackCodedBytes : List (BitVec 8))
    (hTrustedRefTruthful :
      ∀ ref : TrustedAckReference,
        trustedRef = some ref →
        ref.session = stateSession →
        ref.sequence = stateSeq →
        ref.payloadBytes = senderTruePayload) :
    let (st, finalMem) :=
      varaAckStep initMem stateSession stateSeq expectedProfile expectedGen
        stagedPayload vr trustedRef ackCodedBytes
    ((st = OpStatus.ok ∨
      finalMem.protectedStoreTrace ≠ initMem.protectedStoreTrace ∨
      finalMem.protectedPayload ≠ initMem.protectedPayload) →
      ∃ (ticket : VerifiedTicket) (ref : TrustedAckReference) (w : Nat) (qRatio : Int),
        st = OpStatus.ok ∧
        trustedRef = some ref ∧
        ref.session = stateSession ∧
        ref.sequence = stateSeq ∧
        stagedPayload = ref.payloadBytes ∧
        stagedPayload = senderTruePayload ∧
        ackCodedBytes.length = 16 ∧
        finalMem.protectedPayload = ackCodedBytes ∧
        finalMem.protectedStoreTrace = initMem.protectedStoreTrace ++ [ackCodedBytes] ∧
        VerifiedTicket.issue? stagedPayload expectedProfile expectedGen vr = some ticket ∧
        ticket.stagedBytes = stagedPayload ∧
        ticket.profileTag = expectedProfile ∧
        ticket.generation = expectedGen ∧
        vr.winner = some w ∧
        w < vr.candidateCount ∧
        vr.logPostRatio = some qRatio ∧
        vr.accepted = true ∧
        vr.h0Evaluated = true ∧
        vr.npPass = true ∧
        vr.forneyPass = true ∧
        vr.checksPass = true ∧
        vr.tailBound = true ∧
        vr.hasTie = false) ∧
    (stagedPayload ≠ senderTruePayload →
      st ≠ OpStatus.ok ∧
      finalMem.protectedPayload = initMem.protectedPayload ∧
      finalMem.protectedReport = initMem.protectedReport ∧
      finalMem.protectedStoreTrace = initMem.protectedStoreTrace) := by
  dsimp only
  have hMain :
      let (st, finalMem) :=
        varaAckStep initMem stateSession stateSeq expectedProfile expectedGen
          stagedPayload vr trustedRef ackCodedBytes
      (st = OpStatus.ok ∨
       finalMem.protectedStoreTrace ≠ initMem.protectedStoreTrace ∨
       finalMem.protectedPayload ≠ initMem.protectedPayload) →
      ∃ (ticket : VerifiedTicket) (ref : TrustedAckReference) (w : Nat) (qRatio : Int),
        st = OpStatus.ok ∧
        trustedRef = some ref ∧
        ref.session = stateSession ∧
        ref.sequence = stateSeq ∧
        stagedPayload = ref.payloadBytes ∧
        stagedPayload = senderTruePayload ∧
        ackCodedBytes.length = 16 ∧
        finalMem.protectedPayload = ackCodedBytes ∧
        finalMem.protectedStoreTrace = initMem.protectedStoreTrace ++ [ackCodedBytes] ∧
        VerifiedTicket.issue? stagedPayload expectedProfile expectedGen vr = some ticket ∧
        ticket.stagedBytes = stagedPayload ∧
        ticket.profileTag = expectedProfile ∧
        ticket.generation = expectedGen ∧
        vr.winner = some w ∧
        w < vr.candidateCount ∧
        vr.logPostRatio = some qRatio ∧
        vr.accepted = true ∧
        vr.h0Evaluated = true ∧
        vr.npPass = true ∧
        vr.forneyPass = true ∧
        vr.checksPass = true ∧
        vr.tailBound = true ∧
        vr.hasTie = false := by
    dsimp only
    unfold varaAckStep
    cases hIss : VerifiedTicket.issue? stagedPayload expectedProfile expectedGen vr with
    | none =>
      intro hOr
      rcases hOr with hOk | hTr | hPay
      · cases hOk
      · exact False.elim (hTr rfl)
      · exact False.elim (hPay rfl)
    | some tk =>
      cases hRef : trustedRef with
      | none =>
        intro hOr
        rcases hOr with hOk | hTr | hPay
        · cases hOk
        · exact False.elim (hTr rfl)
        · exact False.elim (hPay rfl)
      | some ref =>
        dsimp only
        split
        case isTrue hCond =>
          intro _
          simp only [Bool.and_eq_true, Bool.not_eq_true', decide_eq_true_eq] at hCond
          rcases hCond with
            ⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨hLen16, hSess⟩, hSeq⟩, hEqRef⟩, hTkB⟩, hTkP⟩, hTkG⟩, hAcc⟩, hWinTk⟩, hNoTie⟩,
              hH0⟩, hNp⟩, hFor⟩, hChk⟩, hTail⟩
          have hTrueEq : ref.payloadBytes = senderTruePayload :=
            hTrustedRefTruthful ref hRef hSess hSeq
          have hStagedTrue : stagedPayload = senderTruePayload := hEqRef.trans hTrueEq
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
                injection hIss with hTkEq
                subst hTkEq
                simp only [Bool.and_eq_true, Bool.not_eq_true', decide_eq_true_eq] at hFlags
                rcases hFlags with ⟨⟨⟨⟨⟨⟨⟨_, hwLt⟩, _⟩, _⟩, _⟩, _⟩, _⟩, _⟩
                exact ⟨_, ref, w, q, rfl, rfl, hSess, hSeq, hEqRef, hStagedTrue, hLen16,
                       rfl, rfl, rfl, rfl, rfl, rfl, rfl, hwLt, rfl,
                       hAcc, hH0, hNp, hFor, hChk, hTail, hNoTie⟩
              case isFalse =>
                cases hIss
        case isFalse =>
          intro hOr
          rcases hOr with hOk | hTr | hPay
          · cases hOk
          · exact False.elim (hTr rfl)
          · exact False.elim (hPay rfl)
  refine ⟨hMain, ?_⟩
  intro hNe
  by_cases hOk : (varaAckStep initMem stateSession stateSeq expectedProfile expectedGen
                    stagedPayload vr trustedRef ackCodedBytes).1 = OpStatus.ok
  · rcases hMain (Or.inl hOk) with ⟨_, _, _, _, _, _, _, _, _, hEqTrue, _⟩
    exact False.elim (hNe hEqTrue)
  · refine ⟨hOk, ?_⟩
    revert hOk
    unfold varaAckStep
    cases VerifiedTicket.issue? stagedPayload expectedProfile expectedGen vr with
    | none => intro _; exact ⟨rfl, rfl, rfl⟩
    | some tk =>
      cases trustedRef with
      | none => intro _; exact ⟨rfl, rfl, rfl⟩
      | some ref =>
        dsimp only
        split
        · intro hOk; exact False.elim (hOk rfl)
        · intro _; exact ⟨rfl, rfl, rfl⟩

end BobcatBounds
