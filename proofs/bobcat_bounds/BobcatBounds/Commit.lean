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

private theorem ticketSlot_issue_spec
    (stagedPtr : Option Nat)
    (exactBytes profileTag generation : Nat)
    (vr : VerifyOutcome) :
    ((VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr).1 = true ↔
      (vr.accepted = true ∧
       (∃ w : Nat, vr.winner = some w ∧ w < vr.candidateCount) ∧
       vr.logPostRatio.isSome = true ∧
       vr.hasTie = false ∧
       vr.h0Evaluated = true ∧
       vr.npPass = true ∧
       vr.forneyPass = true ∧
       vr.checksPass = true ∧
       vr.tailBound = true ∧
       (0 < exactBytes → stagedPtr.isSome = true))) ∧
    (∀ slot : VerifiedTicketSlot,
      VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr = (true, slot) →
      slot.issued = true ∧
      slot.consumed = false ∧
      slot.stagedPtr = stagedPtr ∧
      slot.stagedByteLen = exactBytes ∧
      slot.profileTag = profileTag ∧
      slot.generation = generation ∧
      vr.winner = some slot.winnerIdx) ∧
    (∀ slot : VerifiedTicketSlot,
      VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr = (false, slot) →
      slot.issued = false ∧ slot.consumed = false) := by
  have hNoNullIff :
      (!(decide (0 < exactBytes) && stagedPtr.isNone)) = true ↔
        (0 < exactBytes → stagedPtr.isSome = true) := by
    cases stagedPtr with
    | none =>
        by_cases hPos : 0 < exactBytes
        · simp [hPos]
        · simp [hPos]
    | some addr =>
        simp
  refine ⟨?_, ?_, ?_⟩
  · unfold VerifiedTicketSlot.issue
    cases hW : vr.winner with
    | none =>
        dsimp only
        constructor
        · intro h; cases h
        · rintro ⟨_, ⟨w, hw, _⟩, _⟩; nomatch hw
    | some w =>
        cases hL : vr.logPostRatio with
        | none =>
            dsimp only
            constructor
            · intro h; cases h
            · rintro ⟨_, _, hSome, _⟩; cases hSome
        | some q =>
            dsimp only
            split
            case isTrue hCond =>
              simp only [Bool.and_eq_true, Bool.not_eq_true', decide_eq_true_eq] at hCond
              rcases hCond with ⟨⟨⟨⟨⟨⟨⟨⟨hAcc, hWLt⟩, hNoTie⟩, hH0⟩, hNp⟩, hFor⟩, hChk⟩, hTail⟩, hPtrRaw⟩
              have hPtrOk : 0 < exactBytes → stagedPtr.isSome = true := by
                apply hNoNullIff.mp
                simp [hPtrRaw]
              exact ⟨fun _ => ⟨hAcc, ⟨w, rfl, hWLt⟩, rfl, hNoTie, hH0, hNp, hFor, hChk, hTail, hPtrOk⟩,
                     fun _ => rfl⟩
            case isFalse hNotCond =>
              constructor
              · intro h; cases h
              · rintro ⟨hAcc, ⟨w', hwEq, hWLt⟩, _, hNoTie, hH0, hNp, hFor, hChk, hTail, hPtrOk⟩
                injection hwEq with hwSame
                subst hwSame
                have hPtrB := hNoNullIff.mpr hPtrOk
                have hAll :
                    (vr.accepted &&
                     decide (w < vr.candidateCount) &&
                     (!vr.hasTie) &&
                     vr.h0Evaluated &&
                     vr.npPass &&
                     vr.forneyPass &&
                     vr.checksPass &&
                     vr.tailBound &&
                     !(decide (0 < exactBytes) && stagedPtr.isNone)) = true := by
                  rw [hPtrB]
                  simp [hAcc, hWLt, hNoTie, hH0, hNp, hFor, hChk, hTail]
                exact False.elim (hNotCond hAll)
  · intro slot hEq
    unfold VerifiedTicketSlot.issue at hEq
    cases hW : vr.winner with
    | none => rw [hW] at hEq; cases hEq
    | some w =>
        cases hL : vr.logPostRatio with
        | none => rw [hW, hL] at hEq; cases hEq
        | some q =>
            rw [hW, hL] at hEq
            dsimp only at hEq
            split at hEq
            case isTrue =>
              injection hEq with _ hSlot
              subst hSlot
              exact ⟨rfl, rfl, rfl, rfl, rfl, rfl, rfl⟩
            case isFalse =>
              cases hEq
  · intro slot hEq
    unfold VerifiedTicketSlot.issue at hEq
    cases hW : vr.winner with
    | none =>
        rw [hW] at hEq
        injection hEq with _ hSlot
        subst hSlot
        exact ⟨rfl, rfl⟩
    | some w =>
        cases hL : vr.logPostRatio with
        | none =>
            rw [hW, hL] at hEq
            injection hEq with _ hSlot
            subst hSlot
            exact ⟨rfl, rfl⟩
        | some q =>
            rw [hW, hL] at hEq
            dsimp only at hEq
            split at hEq
            case isTrue =>
              cases hEq
            case isFalse =>
              injection hEq with _ hSlot
              subst hSlot
              exact ⟨rfl, rfl⟩

private theorem ticketSlot_validateSoft_iff
    (slot : VerifiedTicketSlot)
    (dstPayloadPtr : Option Nat)
    (dstBufLen : Nat)
    (expectedStagedPtr : Option Nat)
    (exactBytes expectedProfile expectedGen : Nat)
    (stagedRep : VerifyOutcome)
    (dstReportPtr : Option Nat) :
    slot.validateSoft dstPayloadPtr dstBufLen expectedStagedPtr exactBytes
      expectedProfile expectedGen stagedRep dstReportPtr = OpStatus.ok ↔
    (slot.issued = true ∧
     slot.consumed = false ∧
     dstReportPtr.isSome = true ∧
     (0 < exactBytes → dstPayloadPtr.isSome = true ∧ exactBytes ≤ dstBufLen) ∧
     slot.stagedPtr = expectedStagedPtr ∧
     slot.stagedByteLen = exactBytes ∧
     slot.profileTag = expectedProfile ∧
     slot.generation = expectedGen ∧
     stagedRep.accepted = true ∧
     stagedRep.winner = some slot.winnerIdx ∧
     stagedRep.hasTie = false ∧
     stagedRep.h0Evaluated = true ∧
     stagedRep.npPass = true ∧
     stagedRep.forneyPass = true ∧
     stagedRep.checksPass = true ∧
     stagedRep.tailBound = true) := by
  have hDstIff :
      (!(decide (0 < exactBytes) && (dstPayloadPtr.isNone || decide (dstBufLen < exactBytes)))) = true ↔
        (0 < exactBytes → dstPayloadPtr.isSome = true ∧ exactBytes ≤ dstBufLen) := by
    cases dstPayloadPtr with
    | none =>
        by_cases hPos : 0 < exactBytes
        · simp [hPos]
        · simp [hPos]
    | some addr =>
        by_cases hPos : 0 < exactBytes
        · by_cases hCap : exactBytes ≤ dstBufLen
          · have hNotLt : ¬(dstBufLen < exactBytes) := by omega
            simp [hPos, hCap, hNotLt]
          · have hLt : dstBufLen < exactBytes := by omega
            simp [hPos, hCap, hLt]
        · simp [hPos]
  unfold VerifiedTicketSlot.validateSoft
  split
  case isTrue hCond =>
    have hSplit :
        slot.issued = true ∧
        (!slot.consumed) = true ∧
        dstReportPtr.isSome = true ∧
        (!(decide (0 < exactBytes) && (dstPayloadPtr.isNone || decide (dstBufLen < exactBytes)))) = true ∧
        slot.stagedPtr = expectedStagedPtr ∧
        slot.stagedByteLen = exactBytes ∧
        slot.profileTag = expectedProfile ∧
        slot.generation = expectedGen ∧
        stagedRep.accepted = true ∧
        stagedRep.winner = some slot.winnerIdx ∧
        (!stagedRep.hasTie) = true ∧
        stagedRep.h0Evaluated = true ∧
        stagedRep.npPass = true ∧
        stagedRep.forneyPass = true ∧
        stagedRep.checksPass = true ∧
        stagedRep.tailBound = true := by
      simp only [Bool.and_eq_true, decide_eq_true_eq] at hCond
      rcases hCond with
        ⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨⟨h1, h2⟩, h3⟩, h4⟩, h5⟩, h6⟩, h7⟩, h8⟩, h9⟩, h10⟩, h11⟩, h12⟩, h13⟩, h14⟩, h15⟩, h16⟩
      exact ⟨h1, h2, h3, h4, h5, h6, h7, h8, h9, h10, h11, h12, h13, h14, h15, h16⟩
    rcases hSplit with
      ⟨hIss, hNotCons, hRepPtr, hDstB, hSPtr, hSLen, hProf, hGen,
       hAcc, hWin, hNoTieB, hH0, hNp, hFor, hChk, hTail⟩
    have hConsF : slot.consumed = false := by
      cases hc : slot.consumed
      · rfl
      · rw [hc] at hNotCons; cases hNotCons
    have hTieF : stagedRep.hasTie = false := by
      cases ht : stagedRep.hasTie
      · rfl
      · rw [ht] at hNoTieB; cases hNoTieB
    exact ⟨fun _ => ⟨hIss, hConsF, hRepPtr, hDstIff.mp hDstB, hSPtr, hSLen, hProf, hGen,
                     hAcc, hWin, hTieF, hH0, hNp, hFor, hChk, hTail⟩,
           fun _ => rfl⟩
  case isFalse hNotCond =>
    constructor
    · intro h; cases h
    · rintro ⟨hIss, hConsF, hRepPtr, hDstOk, hSPtr, hSLen, hProf, hGen,
              hAcc, hWin, hTieF, hH0, hNp, hFor, hChk, hTail⟩
      have hDstB := hDstIff.mpr hDstOk
      have hAll :
          (slot.issued &&
           (!slot.consumed) &&
           dstReportPtr.isSome &&
           !(decide (0 < exactBytes) && (dstPayloadPtr.isNone || decide (dstBufLen < exactBytes))) &&
           decide (slot.stagedPtr = expectedStagedPtr) &&
           decide (slot.stagedByteLen = exactBytes) &&
           decide (slot.profileTag = expectedProfile) &&
           decide (slot.generation = expectedGen) &&
           stagedRep.accepted &&
           decide (stagedRep.winner = some slot.winnerIdx) &&
           (!stagedRep.hasTie) &&
           stagedRep.h0Evaluated &&
           stagedRep.npPass &&
           stagedRep.forneyPass &&
           stagedRep.checksPass &&
           stagedRep.tailBound) = true := by
        rw [hDstB]
        simp [hIss, hConsF, hRepPtr, hSPtr, hSLen, hProf, hGen,
              hAcc, hWin, hTieF, hH0, hNp, hFor, hChk, hTail]
      exact False.elim (hNotCond hAll)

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

private theorem rs1bPreValidateLoop_ok_iff {B : Nat}
    (layout : BatchBufferLayout B)
    (init : BatchCallerState B)
    (exactBytes profileTag : Nat) (words : Fin B → Rs1bStagedWord) :
    ∀ ws : List (Fin B),
      rs1bPreValidateLoop layout init exactBytes profileTag words ws = OpStatus.ok ↔
        ∀ w ∈ ws,
          (words w).ticketSlot.validateSoft
            (layout.dstPayloadPtr w) (init.outputs w).length
            (layout.stagedPtr w) exactBytes profileTag (w.val + 1)
            (words w).stagedRep (layout.dstReportPtr w) =
            OpStatus.ok
  | [] => by
      simp [rs1bPreValidateLoop]
  | w :: rest => by
      unfold rs1bPreValidateLoop
      dsimp only
      let vst := (words w).ticketSlot.validateSoft
        (layout.dstPayloadPtr w) (init.outputs w).length
        (layout.stagedPtr w) exactBytes profileTag (w.val + 1)
        (words w).stagedRep (layout.dstReportPtr w)
      change (if vst != OpStatus.ok then vst else rs1bPreValidateLoop layout init exactBytes profileTag words rest) =
          OpStatus.ok ↔ _
      by_cases hv : vst = OpStatus.ok
      · have hBne : (vst != OpStatus.ok) = false := by simp [hv]
        rw [hBne]
        simp only [Bool.false_eq_true, ↓reduceIte, List.mem_cons]
        rw [rs1bPreValidateLoop_ok_iff layout init exactBytes profileTag words rest]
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
    (layout : BatchBufferLayout B)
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
          (layout.dstPayloadPtr u) (init.outputs u).length
          (layout.stagedPtr u) exactBytes profileTag (u.val + 1)
          (words u).stagedRep (layout.dstReportPtr u) =
          OpStatus.ok) →
      let (cst, finalTickets, finalSt) :=
        rs1bCommitSoftLoop layout exactBytes profileTag words ws tickets st
      cst = OpStatus.ok ∧
      finalSt.scratch = st.scratch ∧
      (∀ j : Fin B,
        if j ∈ ws then
          finalTickets j = { (words j).ticketSlot with consumed := true } ∧
          finalSt.outputs j =
            writeDeclaredPrefix (init.outputs j) ((words j).stagedCw.take exactBytes) ∧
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
      rcases hPre w List.mem_cons_self with ⟨hTkW, hOutW, _, hValW⟩
      unfold rs1bCommitSoftLoop
      dsimp only
      have hCommitW :
          (tickets w).commitSoft
            (layout.dstPayloadPtr w) (st.outputs w)
            (layout.dstReportPtr w) (st.reports w)
            (layout.stagedPtr w) (words w).stagedCw
            exactBytes profileTag (w.val + 1) (words w).stagedRep =
          (OpStatus.ok,
           { (words w).ticketSlot with consumed := true },
           writeDeclaredPrefix (init.outputs w) ((words w).stagedCw.take exactBytes),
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
            if j == w then
              writeDeclaredPrefix (init.outputs w) ((words w).stagedCw.take exactBytes)
            else
              st.outputs j,
          reports := fun j =>
            if j == w then (words w).stagedRep else st.reports j }
      have hPreRest : ∀ u ∈ rest,
          tickets' u = (words u).ticketSlot ∧
          st'.outputs u = init.outputs u ∧
          st'.reports u = init.reports u ∧
          (words u).ticketSlot.validateSoft
            (layout.dstPayloadPtr u) (init.outputs u).length
            (layout.stagedPtr u) exactBytes profileTag (u.val + 1)
            (words u).stagedRep (layout.dstReportPtr u) =
            OpStatus.ok := by
        intro u huIn
        have huNe : u ≠ w := fun hEq => hwNotIn (hEq ▸ huIn)
        have huBeqF : (u == w) = false := beq_false_of_ne huNe
        rcases hPre u (List.mem_cons_of_mem w huIn) with ⟨h1, h2, h3, h4⟩
        dsimp only [tickets', st']
        rw [huBeqF]
        exact ⟨h1, h2, h3, h4⟩
      have hSub := rs1bCommitSoftLoop_all_valid layout init exactBytes profileTag words
        rest tickets' st' hNdRest hPreRest
      rcases hMatch : rs1bCommitSoftLoop layout exactBytes profileTag words rest tickets' st' with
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
          simpa using hLaneJ
        · have hjNotCons : ¬(j ∈ w :: rest) := by
            intro hIn
            rcases List.mem_cons.mp hIn with rfl | hR
            · exact hjw rfl
            · exact hjRest hR
          have hjBeqF : (j == w) = false := beq_false_of_ne hjw
          simp only [hjNotCons, ↓reduceIte]
          dsimp only [tickets', st'] at hLaneJ
          rw [hjBeqF] at hLaneJ
          simpa using hLaneJ

private theorem rs1bSoftBatchExec_validation_spec {B : Nat}
    (layout : BatchBufferLayout B)
    (init : BatchCallerState B)
    (newScratch : List (BitVec 8))
    (exactBytes profileTag : Nat)
    (words : Fin B → Rs1bStagedWord) :
    let (st, finalTickets, finalState) :=
      rs1bSoftBatchExec layout init newScratch exactBytes profileTag words
    ((∃ i : Fin B,
        (words i).status ≠ OpStatus.ok ∨
        (words i).ticketSlot.validateSoft
          (layout.dstPayloadPtr i) (init.outputs i).length
          (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
          (words i).stagedRep (layout.dstReportPtr i) ≠
          OpStatus.ok) →
      st ≠ OpStatus.ok ∧
      (∀ j : Fin B, finalTickets j = (words j).ticketSlot) ∧
      (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
      (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
    ((∀ i : Fin B,
        (words i).status = OpStatus.ok ∧
        (words i).ticketSlot.validateSoft
          (layout.dstPayloadPtr i) (init.outputs i).length
          (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
          (words i).stagedRep (layout.dstReportPtr i) =
          OpStatus.ok) →
      st = OpStatus.ok ∧
      finalState.scratch = newScratch ∧
      (∀ j : Fin B,
        (finalTickets j).consumed = true ∧
        (finalTickets j).validateSoft
          (layout.dstPayloadPtr j) (finalState.outputs j).length
          (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
          (words j).stagedRep (layout.dstReportPtr j) ≠
          OpStatus.ok ∧
        (words j).ticketSlot.stagedPtr = layout.stagedPtr j ∧
        (words j).ticketSlot.stagedByteLen = exactBytes ∧
        (words j).ticketSlot.profileTag = profileTag ∧
        (words j).ticketSlot.generation = j.val + 1 ∧
        finalState.outputs j =
          writeDeclaredPrefix (init.outputs j) ((words j).stagedCw.take exactBytes) ∧
        finalState.reports j = (words j).stagedRep)) := by
  unfold rs1bSoftBatchExec
  dsimp only
  let initTickets : Fin B → VerifiedTicketSlot := fun w => (words w).ticketSlot
  let afterScratch : BatchCallerState B := { init with scratch := newScratch }
  let dst := rs1bCheckDecodeLoop words (List.finRange B)
  by_cases hDst : dst = OpStatus.ok
  · have hDstF : (dst != OpStatus.ok) = false := by simp [hDst]
    rw [hDstF]
    simp only [Bool.false_eq_true, ↓reduceIte]
    let vst := rs1bPreValidateLoop layout afterScratch exactBytes profileTag words (List.finRange B)
    by_cases hVst : vst = OpStatus.ok
    · have hVstF : (vst != OpStatus.ok) = false := by simp [hVst]
      rw [hVstF]
      simp only [Bool.false_eq_true, ↓reduceIte]
      have hDecAll := (rs1bCheckDecodeLoop_ok_iff words (List.finRange B)).mp hDst
      have hValAll := (rs1bPreValidateLoop_ok_iff layout afterScratch exactBytes profileTag words
        (List.finRange B)).mp hVst
      have hLoopPre : ∀ u ∈ List.finRange B,
          initTickets u = (words u).ticketSlot ∧
          afterScratch.outputs u = afterScratch.outputs u ∧
          afterScratch.reports u = afterScratch.reports u ∧
          (words u).ticketSlot.validateSoft
            (layout.dstPayloadPtr u) (afterScratch.outputs u).length
            (layout.stagedPtr u) exactBytes profileTag (u.val + 1)
            (words u).stagedRep (layout.dstReportPtr u) = OpStatus.ok :=
        fun u hu => ⟨rfl, rfl, rfl, hValAll u hu⟩
      have hCommitSpec := rs1bCommitSoftLoop_all_valid layout afterScratch exactBytes profileTag
        words (List.finRange B) initTickets afterScratch (List.nodup_finRange B) hLoopPre
      rcases hCL : rs1bCommitSoftLoop layout exactBytes profileTag words
          (List.finRange B) initTickets afterScratch with ⟨cstF, finalTickets, finalState⟩
      rw [hCL] at hCommitSpec
      dsimp only at hCommitSpec ⊢
      rcases hCommitSpec with ⟨hCstOk, hScrF, hLanesF⟩
      constructor
      · rintro ⟨i, hFailDec | hFailVal⟩
        · exact False.elim (hFailDec (hDecAll i (List.mem_finRange i)))
        · exact False.elim (hFailVal (hValAll i (List.mem_finRange i)))
      · intro hAllOk
        refine ⟨hCstOk, hScrF, ?_⟩
        intro j
        have hLj := hLanesF j
        simp only [List.mem_finRange j, ↓reduceIte] at hLj
        rcases hLj with ⟨hTkJ, hOutJ, hRepJ⟩
        rcases (ticketSlot_validateSoft_iff (words j).ticketSlot
          (layout.dstPayloadPtr j) (init.outputs j).length (layout.stagedPtr j)
          exactBytes profileTag (j.val + 1) (words j).stagedRep
          (layout.dstReportPtr j)).mp (hAllOk j).2 with
          ⟨_, _, _, _, hSPtr, hSLen, hProf, hGen, _⟩
        have hConsTrue : (finalTickets j).consumed = true := by rw [hTkJ]
        have hReplayFail :
            (finalTickets j).validateSoft
              (layout.dstPayloadPtr j) (finalState.outputs j).length
              (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
              (words j).stagedRep (layout.dstReportPtr j) ≠ OpStatus.ok := by
          intro hAgain
          rcases (ticketSlot_validateSoft_iff _ _ _ _ _ _ _ _ _).mp hAgain with ⟨_, hConsF, _⟩
          rw [hConsTrue] at hConsF
          cases hConsF
        exact ⟨hConsTrue, hReplayFail, hSPtr, hSLen, hProf, hGen, hOutJ, hRepJ⟩
    · have hVstT : (vst != OpStatus.ok) = true := bne_iff_ne.mpr hVst
      change (let (st, finalTickets, finalState) :=
                if vst != OpStatus.ok then (vst, initTickets, afterScratch)
                else rs1bCommitSoftLoop layout exactBytes profileTag words (List.finRange B) initTickets afterScratch
              _)
      rw [hVstT]
      dsimp only [↓reduceIte]
      constructor
      · intro _
        exact ⟨hVst, fun _ => rfl, fun _ => rfl, fun _ => rfl⟩
      · intro hAllOk
        have hVstEq : vst = OpStatus.ok :=
          (rs1bPreValidateLoop_ok_iff layout afterScratch exactBytes profileTag words
            (List.finRange B)).mpr (fun w _ => (hAllOk w).2)
        exact False.elim (hVst hVstEq)
  · have hDstT : (dst != OpStatus.ok) = true := bne_iff_ne.mpr hDst
    change (let (st, finalTickets, finalState) :=
              if dst != OpStatus.ok then (dst, initTickets, afterScratch)
              else
                let vst := rs1bPreValidateLoop layout afterScratch exactBytes profileTag words (List.finRange B)
                if vst != OpStatus.ok then (vst, initTickets, afterScratch)
                else rs1bCommitSoftLoop layout exactBytes profileTag words (List.finRange B) initTickets afterScratch
            _)
    rw [hDstT]
    dsimp only [↓reduceIte]
    constructor
    · intro _
      exact ⟨hDst, fun _ => rfl, fun _ => rfl, fun _ => rfl⟩
    · intro hAllOk
      have hDstEq : dst = OpStatus.ok :=
        (rs1bCheckDecodeLoop_ok_iff words (List.finRange B)).mpr (fun w _ => (hAllOk w).1)
      exact False.elim (hDst hDstEq)

private theorem rs1bBatchBuffersValid_spec {B : Nat}
    (layout : BatchBufferLayout B) (init : BatchCallerState B) (exactBytes : Nat)
    (hValid : rs1bBatchBuffersValid layout init exactBytes = true) :
    ∀ i : Fin B,
      (layout.dstReportPtr i).isSome = true ∧
      (∀ j : Fin B, i ≠ j → layout.dstReportPtr i ≠ layout.dstReportPtr j) ∧
      exactBytes ≤ (init.outputs i).length ∧
      (0 < exactBytes →
        (layout.dstPayloadPtr i).isSome = true ∧
        (layout.stagedPtr i).isSome = true ∧
        ∀ j : Fin B,
          layout.dstPayloadPtr i ≠ layout.stagedPtr j ∧
          (i ≠ j → layout.dstPayloadPtr i ≠ layout.dstPayloadPtr j)) := by
  unfold rs1bBatchBuffersValid at hValid
  intro i
  have hi := List.all_eq_true.mp hValid i (List.mem_finRange i)
  simp only [Bool.and_eq_true] at hi
  rcases hi with ⟨⟨hRepSome, hRepDisj⟩, hPayBranch⟩
  have hRepNe : ∀ j : Fin B, i ≠ j → layout.dstReportPtr i ≠ layout.dstReportPtr j := by
    intro j hij
    have hj := List.all_eq_true.mp hRepDisj j (List.mem_finRange j)
    have hBeqF : (i == j) = false := beq_false_of_ne hij
    rw [hBeqF] at hj
    simp only [Bool.false_eq_true, ↓reduceIte, bne_iff_ne] at hj
    exact hj
  by_cases hPos : 0 < exactBytes
  · simp only [hPos, ↓reduceIte, Bool.and_eq_true, decide_eq_true_eq] at hPayBranch
    rcases hPayBranch with ⟨⟨⟨hDstSome, hStgSome⟩, hCap⟩, hPayDisj⟩
    refine ⟨hRepSome, hRepNe, hCap, fun _ => ⟨hDstSome, hStgSome, ?_⟩⟩
    intro j
    have hj := List.all_eq_true.mp hPayDisj j (List.mem_finRange j)
    simp only [Bool.and_eq_true, bne_iff_ne] at hj
    refine ⟨hj.1, ?_⟩
    intro hij
    have hBeqF : (i == j) = false := beq_false_of_ne hij
    have hj2 := hj.2
    rw [hBeqF] at hj2
    simp only [Bool.false_eq_true, ↓reduceIte, bne_iff_ne] at hj2
    exact hj2
  · have hZero : exactBytes = 0 := by omega
    refine ⟨hRepSome, hRepNe, by rw [hZero]; exact Nat.zero_le _, fun hP => False.elim (hPos hP)⟩

/-- Theorem 62 (`failure_no_store`):
    For every completed public operation (`runPublicOp`, `softFinishStep`, single-word
    `VerifiedTicketSlot.commitSoft`, and the 3-phase multi-word RS1B staged validation/commit
    pipeline `rs1bSoftBatchExec`) returning status other than `OpStatus.ok`, zero tickets are
    consumed, no store is appended to the protected caller store trace, and all protected caller
    output buffers and reports remain byte-identical to their initial values. -/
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
    (∀ (slot : VerifiedTicketSlot)
       (dstPayloadPtr : Option Nat) (dstBuf : List (BitVec 8))
       (dstReportPtr : Option Nat) (dstRep : VerifyOutcome)
       (expectedStagedPtr : Option Nat) (stagedBytesAtPtr : List (BitVec 8))
       (exactBytes expectedProfile expectedGen : Nat) (stagedRep : VerifyOutcome),
      let (cst, slotOut, dstBufOut, dstRepOut) :=
        slot.commitSoft dstPayloadPtr dstBuf dstReportPtr dstRep
          expectedStagedPtr stagedBytesAtPtr exactBytes expectedProfile expectedGen stagedRep
      cst ≠ OpStatus.ok →
        slotOut = slot ∧ dstBufOut = dstBuf ∧ dstRepOut = dstRep) ∧
    (∀ {B : Nat} (layout : BatchBufferLayout B)
       (initBatch : BatchCallerState B) (newScratch : List (BitVec 8))
       (exactBytes profileTag : Nat) (words : Fin B → Rs1bStagedWord),
      let (stBatch, ticketsOut, finalBatch) :=
        rs1bSoftBatchExec layout initBatch newScratch exactBytes profileTag words
      stBatch ≠ OpStatus.ok →
        (∀ j : Fin B, ticketsOut j = (words j).ticketSlot) ∧
        (∀ j : Fin B, finalBatch.outputs j = initBatch.outputs j) ∧
        (∀ j : Fin B, finalBatch.reports j = initBatch.reports j)) := by
  refine ⟨?_, ?_, ?_, ?_⟩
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
  · intro slot dstPayloadPtr dstBuf dstReportPtr dstRep expectedStagedPtr stagedBytesAtPtr
      exactBytes expectedProfile expectedGen stagedRep
    unfold VerifiedTicketSlot.commitSoft
    dsimp only
    split
    · intro hNe
      exact False.elim (hNe rfl)
    · intro _
      exact ⟨rfl, rfl, rfl⟩
  · intro B layout initBatch newScratch exactBytes profileTag words
    have hSpec := rs1bSoftBatchExec_validation_spec layout initBatch newScratch exactBytes profileTag words
    rcases hExec : rs1bSoftBatchExec layout initBatch newScratch exactBytes profileTag words with
      ⟨stB, tkB, finalB⟩
    rw [hExec] at hSpec
    dsimp only at hSpec ⊢
    intro hStNe
    by_cases hAnyFail :
        ∃ i : Fin B,
          (words i).status ≠ OpStatus.ok ∨
          (words i).ticketSlot.validateSoft
            (layout.dstPayloadPtr i) (initBatch.outputs i).length
            (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
            (words i).stagedRep (layout.dstReportPtr i) ≠ OpStatus.ok
    · rcases hSpec.1 hAnyFail with ⟨_, hTkEq, hOutEq, hRepEq⟩
      exact ⟨hTkEq, hOutEq, hRepEq⟩
    · have hAll : ∀ i : Fin B,
          (words i).status = OpStatus.ok ∧
          (words i).ticketSlot.validateSoft
            (layout.dstPayloadPtr i) (initBatch.outputs i).length
            (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
            (words i).stagedRep (layout.dstReportPtr i) = OpStatus.ok := by
        intro i
        constructor
        · by_cases h1 : (words i).status = OpStatus.ok
          · exact h1
          · exact False.elim (hAnyFail ⟨i, Or.inl h1⟩)
        · by_cases h2 :
              (words i).ticketSlot.validateSoft
                (layout.dstPayloadPtr i) (initBatch.outputs i).length
                (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
                (words i).stagedRep (layout.dstReportPtr i) = OpStatus.ok
          · exact h2
          · exact False.elim (hAnyFail ⟨i, Or.inr h2⟩)
      exact False.elim (hStNe (hSpec.2 hAll).1)

/-- Theorem 63 (`batch_commit_atomic`):
    1. **Abstract `B`-Lane Atomic Batch Specification (`runAtomicBatch`):** Any failing lane
       leaves all `B` caller output buffers and reports unchanged; an `OpStatus.ok` batch writes
       exact declared prefixes on every lane under hard validity or full VTC soft verification.
    2. **Issuance vs Commit-Validation Separation (`VerifiedTicket::issue` at `src/core/commit.cpp:17-45`
       vs `VerifiedTicket::validate_soft` at `src/core/commit.cpp:47-69`):**
       `VerifiedTicketSlot.issue` enforces full verification acceptance (`accepted = true`,
       `w < candidateCount`, `logPostRatio != LOG_ZERO`, `!hasTie`, mandatory flags, non-null
       `stagedPtr`) at token issuance; `VerifiedTicketSlot.validateSoft` verifies active single-use
       state (`issued && !consumed`), non-null destination pointers, and staged pointer / length /
       profile-cookie / generation-epoch identity at commit validation without re-checking
       issuance-only `winner < candidateCount` or `logPostRatio != LOG_ZERO`.
    3. **RS1B Batch Preparation, Pre-Validation & Sequential Commit-Loop Refinement
       (`rs1bPrepareBatchCommits` + `rs1bSoftBatchExec`, `rs1b_decode_soft_planned` at
       `src/rs1b/soft.cpp:1407-1651` with `validate_soft`/`commit_soft` loops at `1620-1648`):**
       Batch preparation checks non-null/distinct output & report buffers and per-lane issuance;
       if any word fails status or `validateSoft`, `0` caller outputs or reports are touched; when
       `rs1bPrepareBatchCommits` succeeds, `rs1bSoftBatchExec` passes pre-validation, commits all
       `B` lanes without mid-loop failure, marks every ticket `consumed = true` (blocking replay),
       and refines `runAtomicBatch`. -/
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
    (∀ (stagedPtr : Option Nat) (exactBytes profileTag generation : Nat) (vr : VerifyOutcome),
      ((VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr).1 = true ↔
        (vr.accepted = true ∧
         (∃ w : Nat, vr.winner = some w ∧ w < vr.candidateCount) ∧
         vr.logPostRatio.isSome = true ∧
         vr.hasTie = false ∧
         vr.h0Evaluated = true ∧
         vr.npPass = true ∧
         vr.forneyPass = true ∧
         vr.checksPass = true ∧
         vr.tailBound = true ∧
         (0 < exactBytes → stagedPtr.isSome = true))) ∧
      (∀ slot : VerifiedTicketSlot,
        VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr = (true, slot) →
        slot.issued = true ∧
        slot.consumed = false ∧
        slot.stagedPtr = stagedPtr ∧
        slot.stagedByteLen = exactBytes ∧
        slot.profileTag = profileTag ∧
        slot.generation = generation ∧
        vr.winner = some slot.winnerIdx) ∧
      (∀ slot : VerifiedTicketSlot,
        VerifiedTicketSlot.issue stagedPtr exactBytes profileTag generation vr = (false, slot) →
        slot.issued = false ∧ slot.consumed = false)) ∧
    (∀ (slot : VerifiedTicketSlot)
       (dstPayloadPtr : Option Nat) (dstBufLen : Nat)
       (expectedStagedPtr : Option Nat)
       (exactBytes expectedProfile expectedGen : Nat)
       (stagedRep : VerifyOutcome) (dstReportPtr : Option Nat),
      slot.validateSoft dstPayloadPtr dstBufLen expectedStagedPtr exactBytes
        expectedProfile expectedGen stagedRep dstReportPtr = OpStatus.ok ↔
      (slot.issued = true ∧
       slot.consumed = false ∧
       dstReportPtr.isSome = true ∧
       (0 < exactBytes → dstPayloadPtr.isSome = true ∧ exactBytes ≤ dstBufLen) ∧
       slot.stagedPtr = expectedStagedPtr ∧
       slot.stagedByteLen = exactBytes ∧
       slot.profileTag = expectedProfile ∧
       slot.generation = expectedGen ∧
       stagedRep.accepted = true ∧
       stagedRep.winner = some slot.winnerIdx ∧
       stagedRep.hasTie = false ∧
       stagedRep.h0Evaluated = true ∧
       stagedRep.npPass = true ∧
       stagedRep.forneyPass = true ∧
       stagedRep.checksPass = true ∧
       stagedRep.tailBound = true)) ∧
    (∀ {B : Nat}
       (layout : BatchBufferLayout B)
       (init : BatchCallerState B)
       (newScratch : List (BitVec 8))
       (exactBytes profileTag : Nat),
      (∀ (words : Fin B → Rs1bStagedWord),
        let (st, finalTickets, finalState) :=
          rs1bSoftBatchExec layout init newScratch exactBytes profileTag words
        ((∃ i : Fin B,
            (words i).status ≠ OpStatus.ok ∨
            (words i).ticketSlot.validateSoft
              (layout.dstPayloadPtr i) (init.outputs i).length
              (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
              (words i).stagedRep (layout.dstReportPtr i) ≠
              OpStatus.ok) →
          st ≠ OpStatus.ok ∧
          (∀ j : Fin B, finalState.outputs j = init.outputs j) ∧
          (∀ j : Fin B, finalState.reports j = init.reports j)) ∧
        ((∀ i : Fin B,
            (words i).status = OpStatus.ok ∧
            (words i).ticketSlot.validateSoft
              (layout.dstPayloadPtr i) (init.outputs i).length
              (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
              (words i).stagedRep (layout.dstReportPtr i) =
              OpStatus.ok) →
          st = OpStatus.ok ∧
          (∀ j : Fin B,
            (finalTickets j).consumed = true ∧
            (finalTickets j).validateSoft
              (layout.dstPayloadPtr j) (finalState.outputs j).length
              (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
              (words j).stagedRep (layout.dstReportPtr j) ≠
              OpStatus.ok ∧
            (words j).ticketSlot.stagedPtr = layout.stagedPtr j ∧
            (words j).ticketSlot.stagedByteLen = exactBytes ∧
            (words j).ticketSlot.profileTag = profileTag ∧
            (words j).ticketSlot.generation = j.val + 1 ∧
            finalState.outputs j =
              writeDeclaredPrefix (init.outputs j) ((words j).stagedCw.take exactBytes) ∧
            finalState.reports j = (words j).stagedRep))) ∧
      (∀ (rawWords : Fin B → Rs1bRawWord) (words : Fin B → Rs1bStagedWord),
        rs1bPrepareBatchCommits layout init exactBytes profileTag rawWords = (OpStatus.ok, words) →
        (∀ i : Fin B,
          (layout.dstReportPtr i).isSome = true ∧
          (∀ j : Fin B, i ≠ j → layout.dstReportPtr i ≠ layout.dstReportPtr j) ∧
          exactBytes ≤ (init.outputs i).length ∧
          (0 < exactBytes →
            (layout.dstPayloadPtr i).isSome = true ∧
            (layout.stagedPtr i).isSome = true ∧
            ∀ j : Fin B,
              layout.dstPayloadPtr i ≠ layout.stagedPtr j ∧
              (i ≠ j → layout.dstPayloadPtr i ≠ layout.dstPayloadPtr j))) ∧
        (let (stExec, finalTickets, finalState) :=
           rs1bSoftBatchExec layout init newScratch exactBytes profileTag words
         stExec = OpStatus.ok ∧
         (∃ softLanes : Fin B → Option (StagedLaneProof (fun _ => False)),
           (∀ j : Fin B, (softLanes j).isSome = true) ∧
           runAtomicBatch init newScratch softLanes = (OpStatus.ok, finalState)) ∧
         (∀ j : Fin B,
           (finalTickets j).consumed = true ∧
           (finalTickets j).validateSoft
             (layout.dstPayloadPtr j) (finalState.outputs j).length
             (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
             (words j).stagedRep (layout.dstReportPtr j) ≠
             OpStatus.ok ∧
           (words j).stagedCw.length = exactBytes ∧
           exactBytes ≤ (init.outputs j).length ∧
           finalState.outputs j = writeDeclaredPrefix (init.outputs j) (words j).stagedCw ∧
           (finalState.outputs j).take exactBytes = (words j).stagedCw ∧
           (finalState.outputs j).drop exactBytes = (init.outputs j).drop exactBytes ∧
           finalState.reports j = (words j).stagedRep ∧
           (∃ w : Nat, (words j).stagedRep.winner = some w ∧ w < (words j).stagedRep.candidateCount) ∧
           (words j).stagedRep.logPostRatio.isSome = true ∧
           (words j).stagedRep.accepted = true ∧
           (words j).stagedRep.h0Evaluated = true ∧
           (words j).stagedRep.npPass = true ∧
           (words j).stagedRep.forneyPass = true ∧
           (words j).stagedRep.checksPass = true ∧
           (words j).stagedRep.tailBound = true ∧
           (words j).stagedRep.hasTie = false)))) := by
  refine ⟨?_, ticketSlot_issue_spec, ticketSlot_validateSoft_iff, ?_⟩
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
  · intro B layout init newScratch exactBytes profileTag
    refine ⟨?_, ?_⟩
    · intro words
      have hV := rs1bSoftBatchExec_validation_spec layout init newScratch exactBytes profileTag words
      rcases hExec : rs1bSoftBatchExec layout init newScratch exactBytes profileTag words with
        ⟨st, finalTickets, finalState⟩
      rw [hExec] at hV
      dsimp only at hV ⊢
      refine ⟨?_, ?_⟩
      · intro hFail
        rcases hV.1 hFail with ⟨hSt, _, hOut, hRep⟩
        exact ⟨hSt, hOut, hRep⟩
      · intro hAll
        rcases hV.2 hAll with ⟨hSt, _, hPer⟩
        exact ⟨hSt, hPer⟩
    · intro rawWords words hPrep
      unfold rs1bPrepareBatchCommits at hPrep
      cases hBuf : rs1bBatchBuffersValid layout init exactBytes
      · rw [hBuf] at hPrep
        dsimp only at hPrep
        cases hPrep
      · rw [hBuf] at hPrep
        simp only [Bool.not_true, Bool.false_eq_true, ↓reduceIte, Prod.mk.injEq] at hPrep
        rcases hPrep with ⟨hLoopOk, hWordsDef⟩
        have hBufProps := rs1bBatchBuffersValid_spec layout init exactBytes hBuf
        refine ⟨hBufProps, ?_⟩
        have hStatusAll := (rs1bCheckDecodeLoop_ok_iff words (List.finRange B)).mp
          (hWordsDef ▸ hLoopOk)
        have hPerWord : ∀ i : Fin B,
            (words i).status = OpStatus.ok ∧
            (words i).stagedCw.length = exactBytes ∧
            VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
              (words i).stagedRep = (true, (words i).ticketSlot) ∧
            (words i).ticketSlot.validateSoft
              (layout.dstPayloadPtr i) (init.outputs i).length
              (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
              (words i).stagedRep (layout.dstReportPtr i) = OpStatus.ok := by
          intro i
          have hStI := hStatusAll i (List.mem_finRange i)
          let rw := rawWords i
          have hWordI : words i =
              (if rw.decodeStatus != OpStatus.ok then
                 { status := rw.decodeStatus, stagedCw := rw.stagedCw,
                   stagedRep := rw.verifyRes, ticketSlot := {} }
               else if rw.stagedCw.length != exactBytes then
                 { status := OpStatus.errInternal, stagedCw := rw.stagedCw,
                   stagedRep := rw.verifyRes, ticketSlot := {} }
               else
                 let (issuedOk, slot) :=
                   VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1) rw.verifyRes
                 if issuedOk then
                   { status := OpStatus.ok, stagedCw := rw.stagedCw,
                     stagedRep := rw.verifyRes, ticketSlot := slot }
                 else
                   { status := OpStatus.errRejectedUnverified, stagedCw := rw.stagedCw,
                     stagedRep := rw.verifyRes, ticketSlot := {} }) := by
            exact (congrFun hWordsDef i).symm
          by_cases hDecOk : rw.decodeStatus = OpStatus.ok
          · have hDecF : (rw.decodeStatus != OpStatus.ok) = false := by simp [hDecOk]
            rw [hDecF] at hWordI
            simp only [Bool.false_eq_true, ↓reduceIte] at hWordI
            by_cases hLenOk : rw.stagedCw.length = exactBytes
            · have hLenF : (rw.stagedCw.length != exactBytes) = false := by simp [hLenOk]
              rw [hLenF] at hWordI
              simp only [Bool.false_eq_true, ↓reduceIte] at hWordI
              rcases hIssPair :
                  VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1) rw.verifyRes with
                ⟨issOk, slotI⟩
              rw [hIssPair] at hWordI
              dsimp only at hWordI
              cases issOk
              · simp only [Bool.false_eq_true, ↓reduceIte] at hWordI
                rw [hWordI] at hStI
                cases hStI
              · simp only [↓reduceIte] at hWordI
                have hCwEq : (words i).stagedCw = rw.stagedCw := by rw [hWordI]
                have hRepEq : (words i).stagedRep = rw.verifyRes := by rw [hWordI]
                have hSlotEq : (words i).ticketSlot = slotI := by rw [hWordI]
                have hLenI : (words i).stagedCw.length = exactBytes := by rw [hCwEq, hLenOk]
                have hIssI :
                    VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
                      (words i).stagedRep = (true, (words i).ticketSlot) := by
                  rw [hRepEq, hSlotEq, hIssPair]
                have hIssSpec := ticketSlot_issue_spec (layout.stagedPtr i) exactBytes
                  profileTag (i.val + 1) (words i).stagedRep
                have hFirstTrue :
                    (VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
                      (words i).stagedRep).1 = true := by rw [hIssI]
                rcases hIssSpec.1.mp hFirstTrue with
                  ⟨hAcc, _, _, hNoTie, hH0, hNp, hFor, hChk, hTail, _⟩
                rcases hIssSpec.2.1 (words i).ticketSlot hIssI with
                  ⟨hSlotIssued, hSlotConsF, hSPtr, hSLen, hProf, hGen, hWin⟩
                rcases hBufProps i with ⟨hRepSome, _, hCap, hPosBuf⟩
                have hValI :
                    (words i).ticketSlot.validateSoft
                      (layout.dstPayloadPtr i) (init.outputs i).length
                      (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
                      (words i).stagedRep (layout.dstReportPtr i) = OpStatus.ok := by
                  apply (ticketSlot_validateSoft_iff _ _ _ _ _ _ _ _ _).mpr
                  refine ⟨hSlotIssued, hSlotConsF, hRepSome, ?_, hSPtr, hSLen, hProf, hGen,
                          hAcc, hWin, hNoTie, hH0, hNp, hFor, hChk, hTail⟩
                  intro hPos
                  exact ⟨(hPosBuf hPos).1, hCap⟩
                exact ⟨hStI, hLenI, hIssI, hValI⟩
            · have hLenT : (rw.stagedCw.length != exactBytes) = true := bne_iff_ne.mpr hLenOk
              rw [hLenT] at hWordI
              simp only [↓reduceIte] at hWordI
              rw [hWordI] at hStI
              cases hStI
          · have hDecT : (rw.decodeStatus != OpStatus.ok) = true := bne_iff_ne.mpr hDecOk
            rw [hDecT] at hWordI
            simp only [↓reduceIte] at hWordI
            rw [hWordI] at hStI
            exact False.elim (hDecOk hStI)
        have hValSpec := rs1bSoftBatchExec_validation_spec layout init newScratch exactBytes profileTag words
        rcases hExec : rs1bSoftBatchExec layout init newScratch exactBytes profileTag words with
          ⟨stExec, finalTickets, finalState⟩
        rw [hExec] at hValSpec
        dsimp only at hValSpec ⊢
        rcases hValSpec.2 (fun i => ⟨(hPerWord i).1, (hPerWord i).2.2.2⟩) with
          ⟨hStOk, hScrF, hLanesF⟩
        have hSoftSome : ∀ i : Fin B,
            ∃ lp : StagedLaneProof (fun _ => False),
              lp.payload = (words i).stagedCw ∧
              lp.report = (words i).stagedRep := by
          intro i
          have hIssI := (hPerWord i).2.2.1
          have hIssSpec := ticketSlot_issue_spec (layout.stagedPtr i) exactBytes
            profileTag (i.val + 1) (words i).stagedRep
          have hFirstTrue :
              (VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
                (words i).stagedRep).1 = true := by rw [hIssI]
          rcases hIssSpec.1.mp hFirstTrue with
            ⟨hAcc, ⟨w, hWin, hWLt⟩, hLogSome, hNoTie, hH0, hNp, hFor, hChk, hTail, _⟩
          have hVtSome :
              ∃ tk : VerifiedTicket,
                VerifiedTicket.issue? (words i).stagedCw profileTag (i.val + 1) (words i).stagedRep =
                  some tk ∧
                tk.stagedBytes = (words i).stagedCw ∧
                tk.profileTag = profileTag ∧
                tk.generation = i.val + 1 := by
            unfold VerifiedTicket.issue?
            cases hLog : (words i).stagedRep.logPostRatio with
            | none => rw [hLog] at hLogSome; cases hLogSome
            | some q =>
                rw [hWin]
                dsimp only
                have hCondT :
                    ((words i).stagedRep.accepted &&
                     decide (w < (words i).stagedRep.candidateCount) &&
                     !(words i).stagedRep.hasTie &&
                     (words i).stagedRep.h0Evaluated &&
                     (words i).stagedRep.npPass &&
                     (words i).stagedRep.forneyPass &&
                     (words i).stagedRep.checksPass &&
                     (words i).stagedRep.tailBound) = true := by
                  simp [hAcc, hWLt, hNoTie, hH0, hNp, hFor, hChk, hTail]
                rw [hCondT]
                simp only [↓reduceIte]
                exact ⟨_, rfl, rfl, rfl, rfl⟩
          rcases hVtSome with ⟨tk, hTkIss, hTkBytes, hTkProf, hTkGen⟩
          have hTkIssSelf :
              VerifiedTicket.issue? tk.stagedBytes tk.profileTag tk.generation (words i).stagedRep =
                some tk := by
            rw [hTkBytes, hTkProf, hTkGen]
            exact hTkIss
          exact ⟨StagedLaneProof.softVerified tk (words i).stagedRep hTkIssSelf, hTkBytes, rfl⟩
        let softLanes : Fin B → Option (StagedLaneProof (fun _ => False)) := fun i =>
          match VerifiedTicket.issue? (words i).stagedCw profileTag (i.val + 1) (words i).stagedRep with
          | none => none
          | some tk =>
              if hSelf :
                  VerifiedTicket.issue? tk.stagedBytes tk.profileTag tk.generation (words i).stagedRep =
                    some tk then
                some (StagedLaneProof.softVerified tk (words i).stagedRep hSelf)
              else
                none
        have hSoftLaneSpec : ∀ i : Fin B,
            ∃ lp : StagedLaneProof (fun _ => False),
              softLanes i = some lp ∧
              lp.payload = (words i).stagedCw ∧
              lp.report = (words i).stagedRep := by
          intro i
          have hIssI := (hPerWord i).2.2.1
          have hIssSpec := ticketSlot_issue_spec (layout.stagedPtr i) exactBytes
            profileTag (i.val + 1) (words i).stagedRep
          have hFirstTrue :
              (VerifiedTicketSlot.issue (layout.stagedPtr i) exactBytes profileTag (i.val + 1)
                (words i).stagedRep).1 = true := by rw [hIssI]
          rcases hIssSpec.1.mp hFirstTrue with
            ⟨hAcc, ⟨w, hWin, hWLt⟩, hLogSome, hNoTie, hH0, hNp, hFor, hChk, hTail, _⟩
          have hVtSome :
              ∃ tk : VerifiedTicket,
                VerifiedTicket.issue? (words i).stagedCw profileTag (i.val + 1) (words i).stagedRep =
                  some tk ∧
                tk.stagedBytes = (words i).stagedCw ∧
                tk.profileTag = profileTag ∧
                tk.generation = i.val + 1 := by
            unfold VerifiedTicket.issue?
            cases hLog : (words i).stagedRep.logPostRatio with
            | none => rw [hLog] at hLogSome; cases hLogSome
            | some q =>
                rw [hWin]
                dsimp only
                have hCondT :
                    ((words i).stagedRep.accepted &&
                     decide (w < (words i).stagedRep.candidateCount) &&
                     !(words i).stagedRep.hasTie &&
                     (words i).stagedRep.h0Evaluated &&
                     (words i).stagedRep.npPass &&
                     (words i).stagedRep.forneyPass &&
                     (words i).stagedRep.checksPass &&
                     (words i).stagedRep.tailBound) = true := by
                  simp [hAcc, hWLt, hNoTie, hH0, hNp, hFor, hChk, hTail]
                rw [hCondT]
                simp only [↓reduceIte]
                exact ⟨_, rfl, rfl, rfl, rfl⟩
          rcases hVtSome with ⟨tk, hTkIss, hTkBytes, hTkProf, hTkGen⟩
          have hSelf :
              VerifiedTicket.issue? tk.stagedBytes tk.profileTag tk.generation (words i).stagedRep =
                some tk := by
            rw [hTkBytes, hTkProf, hTkGen]; exact hTkIss
          refine ⟨StagedLaneProof.softVerified tk (words i).stagedRep hSelf, ?_, hTkBytes, rfl⟩
          dsimp only [softLanes]
          rw [hTkIss]
          simp [hSelf]
        refine ⟨hStOk, ⟨softLanes, ?_, ?_⟩, ?_⟩
        · intro j
          rcases hSoftLaneSpec j with ⟨lp, hEq, _⟩
          rw [hEq]; rfl
        · unfold runAtomicBatch
          have hAllSome : (List.finRange B).all (fun i => (softLanes i).isSome) = true := by
            rw [List.all_eq_true]
            intro i _
            rcases hSoftLaneSpec i with ⟨lp, hEq, _⟩
            rw [hEq]; rfl
          rw [hAllSome]
          simp only [↓reduceIte, Prod.mk.injEq, true_and]
          cases finalState with
          | mk fOut fRep fScr =>
            dsimp only at hScrF hLanesF ⊢
            congr 1
            · funext j
              rcases hSoftLaneSpec j with ⟨lp, hEqLp, hPayLp, _⟩
              rcases hLanesF j with ⟨_, _, _, _, _, _, hOutJ, _⟩
              have hLenJ := (hPerWord j).2.1
              have hTakeAll : (words j).stagedCw.take exactBytes = (words j).stagedCw := by
                rw [← hLenJ]; simp
              rw [hEqLp]
              dsimp only
              rw [hPayLp, hOutJ, hTakeAll]
            · funext j
              rcases hSoftLaneSpec j with ⟨lp, hEqLp, _, hRepLp⟩
              rcases hLanesF j with ⟨_, _, _, _, _, _, _, hRepJ⟩
              rw [hEqLp]
              dsimp only
              rw [hRepLp, hRepJ]
            · exact hScrF.symm
        · intro j
          rcases hLanesF j with ⟨hConsJ, hReplayJ, _, _, _, _, hOutJ, hRepJ⟩
          have hLenJ := (hPerWord j).2.1
          have hTakeAll : (words j).stagedCw.take exactBytes = (words j).stagedCw := by
            rw [← hLenJ]; simp
          rw [hTakeAll] at hOutJ
          have hCapJ := (hBufProps j).2.2.1
          have hTakeOut : (finalState.outputs j).take exactBytes = (words j).stagedCw := by
            rw [hOutJ, ← hLenJ]
            simp [writeDeclaredPrefix]
          have hDropOut : (finalState.outputs j).drop exactBytes = (init.outputs j).drop exactBytes := by
            rw [hOutJ, ← hLenJ]
            simp [writeDeclaredPrefix]
          have hIssJ := (hPerWord j).2.2.1
          have hIssSpec := ticketSlot_issue_spec (layout.stagedPtr j) exactBytes
            profileTag (j.val + 1) (words j).stagedRep
          have hFirstTrue :
              (VerifiedTicketSlot.issue (layout.stagedPtr j) exactBytes profileTag (j.val + 1)
                (words j).stagedRep).1 = true := by rw [hIssJ]
          rcases hIssSpec.1.mp hFirstTrue with
            ⟨hAcc, hWinEx, hLogSome, hNoTie, hH0, hNp, hFor, hChk, hTail, _⟩
          exact ⟨hConsJ, hReplayJ, hLenJ, hCapJ, hOutJ, hTakeOut, hDropOut, hRepJ,
                 hWinEx, hLogSome, hAcc, hH0, hNp, hFor, hChk, hTail, hNoTie⟩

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
