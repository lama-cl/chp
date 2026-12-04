# 06 — Backbone contract (for implementers and reviewers)

Decision **D17** (Accepted, owner strict-seam ruling 2026-11-26): the fptr extension is built *beside* the existing `CastHistoryVisitor` and connected to it only at the **seams** listed below. This page is the contract every milestone PR is checked against.

## 1. Invariants (must hold after every milestone)

0. **No semantic edit to existing visitor code.** All fptr flow logic lives in `FptrCFGSolver` ([08](08-cfg-fptr-resolution.md)); the visitor only consults its table (S6) and records edges (S9).
1. **Traversal is unchanged.** Same nodes, same order, each node visited once. Every `Traverse*` override still delegates to `RecursiveASTVisitor<CastHistoryVisitor>::Traverse*` exactly as today.
2. **Non-fptr state is untouched.** No change to the save/restore or merge of `valueFlows`, `originState`, `fieldOriginState`, `fieldValueFlows`, `aliasParentState`, `pointerStorageAliases`, `structPointerObjectAliases*` or `localValueSelfPath*`.
3. **The transfer engine is untouched.** `VisitCallExpr` and the C3c/C5/C6 composition paths receive target sets; they do not learn how those sets were found.
4. **The categories are untouched** (D1). `paperPrimaryCategory` is not edited.
5. **Text report.** The text report is byte-identical for every non-fptr example. For fptr fixtures it changes only in the sections an ADR names.
6. **Existing containers stay.** `std::unordered_map`/`std::set` L0 maps stay as they are in `CastHistoryVisitor.h`. New code in `FptrResolution.h` uses LLVM containers (`SmallVector`, `DenseMap`, `DenseSet`) and sorts emitted outputs deterministically (**D21**).
7. **S6 Authority Invariant.**
   - *Modeled carriers* (`VarDecl` / `ParmVarDecl`) whose reaching definition contains `Top` or `Param` record `incomplete = true` in `FptrCFGEntry`, blocking stale AST `functionPointerTargets` specialization (`F43`, `F57`, `F61`).
   - *Unmodeled callee AST forms* (`ArraySubscriptExpr` until M3b; non-array `MemberExpr` until M3c) **must not** emit entries into `FptrCFGTable` or `Top("unsupported-rhs")` into `callElements`, preserving seamless fallthrough to AST L0 `functionPointerFieldTargetSets` (`F25`, `F40`, `F41`).
   - Recorded and dispatch-correlation callee keys normalize via `fptrPeelCallable` so `(*cb)(x)` and `cb(x)` behave identically.

## 2. Seams

Each seam is a small, named edit, at most about 15 lines unless the PR justifies more. A PR lists the seams it touches. Any other edit to `CastHistoryVisitor.h` or `src/main.cpp` needs a new ADR.

| Seam | Anchor (grep) | Allowed change | Reviewer check | Milestone |
|---|---|---|---|---|
| **S1** pre-pass | `src/main.cpp`: `visitor.TraverseDecl(context.getTranslationUnitDecl())` | before that line: run `FptrCFGSolver` over the TU and hand the `FptrCFGTable` to the visitor | the solver records no cast observations and never mutates visitor state | M2a ✅ |
| **S6** lookups | `resolveFunctionValueSet(`, `resolveFunctionValue(`, `functionPointerSelectionGuardForTarget(` | at the top of each: if `FptrCFGTable` has an entry for this `Expr*`, return it via `FptrResolution.h` helpers (`fptrCFGSelectionGuardForTarget`); otherwise fall through to the existing AST code | fallthrough path byte-identical; M1 controls (`F01`–`F41`) unchanged | M2a ✅ |
| **S8** report | `json::Object paperSubjectJson(` | add `indirectCallResolution` via `buildIndirectCallResolutionFacet`, `annotateDispatchCorrelation`, `fptrCallbackFormalsClosed`, `indirectCallResolutionJson` | text report unchanged for non-fptr subjects | M1 ✅ / M2b ✅ |
| **S9** edges | next to `recordSameTUFieldFunctionPointerNamedCallEdges(` | additive recorder: a resolved local-variable or L1 fptr call appends a `NamedCallEdge` (with `layer`), so the existing Tarjan and two-phase solves see it (`F27`, `F52`) | SCC report shows the recursive component; no change to SCC/fixpoint code | M4 |

Seams S2–S5 and S7 (AST control-flow patches) were retired in round 4 (D24).

The visitor also gains **one member**, `FptrCFGTable` / `fptr` accessor. That does not count as a seam. Current cumulative `CastHistoryVisitor.h` branch diff through M2c: **58 insertions** (well within the 120-line budget).

## 3. Where new code lives

| File | Contents |
|---|---|
| `include/CastHistory/FptrResolution.h` | `FptrCFGSolver`, `FptrCFGTable`, `FptrCFGEntry`/`FptrCFGTarget` (D31 lattice, deterministic ordering D21), guard algebra & `shortCircuitLeafCondition` (D32), `classifyFnTypeCast`/`fnTypeCastUbKindsWithCFG` (D29), `buildIndirectCallResolutionFacet`/`indirectCallResolutionJson` (D12/v11), `annotateDispatchCorrelation` (D30), S6/S8 helpers (`fptrCFGSelectionGuardForTarget`, `fptrCallbackFormalsClosed`); M3b/M3c `SlotKey` |
| `include/CastHistory/LibraryCallbackModels.def` | LIB X-macro table (M7) |
| `scripts/build_summary_index.py` | merge-only `fptrFacts` (M8, D27); additive keys only |
| `schemas/*.json` + `scripts/validate_*.py` + `scripts/aggregate_*.py` | additive schema updates + strict validator & all 4 aggregator consumers kept in sync |

## 4. Diff budget per milestone (guideline)

| Area | Budget | Over budget → |
|---|---|---|
| `CastHistoryVisitor.h` + `main.cpp`, at the listed seams | ≤ 60 changed lines per milestone (M2: ≤ 120) | split the milestone, or write an ADR explaining why |
| `FptrResolution.h` | no limit, but each new class gets a header comment naming the facts it serves | — |
| fixtures, markers, evidence table | as needed; `@expected` edits only in their own commit (04 rules) | — |

## 5. Task card template (copy into the PR description)

```markdown
### <Milestone id>: <descriptive name>            (PR title = this line, per CLAUDE.md)
- Claims: F.., X..                    (from 04-implementation-plan.md)
- Owner gate: D.. accepted on <date>  (link to REVIEW.md entry) / "none"
- Seams touched: S.., S..             (06-backbone-contract.md)
- Visitor diff: <n> lines (budget <m>)
- Commands run (all green):
  - [ ] ctest -L fptr                         (before)
  - [ ] check_fptr_evidence.py --check expected --only <claims>
  - [ ] check_fptr_evidence.py --pin-baselines --only <claims>
  - [ ] ctest -L fptr                         (after; no unclaimed drift)
  - [ ] run_all_examples_normalized.sh + run_all_multitu_projects.sh
  - [ ] ctest -LE known-failing
- Unclaimed fixtures that changed: none / <id + reason + REVIEW.md link>
- Deviations from 02/06: none / <ADR id>
```

## 6. Stop conditions (agents)

Stop and report to the owner instead of continuing when:

- an unclaimed fixture drifts, and the cause is not an obvious bug in the change;
- the owner gate of the milestone is not met;
- a change is needed outside the seams;
- `llvm-config --version` differs from the version recorded in `examples/fptr-meta.info` (after the re-pin).
