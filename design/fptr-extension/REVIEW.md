# fptr extension — review log

A summary for human review of the design discussion: what was asked, what was found, what the owner decided, and where the author pushes back or has concerns. Detailed material is in the numbered documents; this page is meant to be read in a few minutes.

## 1. Request (2026-11-18)

Extend Cast History, which classifies `void*` into 7 categories using casts, aliases and operation profiles, so that it covers **function pointers**. Deliverables:

- **(0)** Explain what makes fptrs hard.
- **(1)** Minimal single-TU and cross-TU C examples, one fact each.
- **(2)** A design for fptr data/control-flow tracking.
- **(3)** This review log.

Follow-up directives:
- Evidence must exist in `examples`/`test_projects` before any code change.
- Tests must be self-contained and incremental.
- Find fptr uses not yet discussed, with real-world citations.

## 2. What we learned (evidence, not opinion)

The tool was built (LLVM 18.1.3) and probed with about 30 throw-away programs, then with the 48 committed fixtures. The full table is in [evidence/evidence-table.md](evidence/evidence-table.md).

- **fptr support already exists and is substantial.** It covers local flow-sensitive targets, `if` merges, per-base field targets, `$k.$i` higher-order summaries, and cross-TU known/multi-target import (C3c/C5/C6, projects p05, p12–p17, p34–p48, p85–p91). The gap is **target discovery**, not composition.
- **Coverage gaps:** dispatch tables, `?:`, globals set elsewhere, factories/out-params, vtables and OOP `void *self`, FSMs, callback registries, executors, library callbacks (`pthread_create`, `qsort`), `va_arg`, equality checks, and return-through-fptr. In each case the `void*` falls back to `OpaqueTransportOrViewOnly` because the callee's evidence never reaches it.
- **Three soundness bugs** (wrong answers, not just missing ones):
  - `switch` arms keep only the last target (F09 → `double*` only; X11 too).
  - Loop back-edge reassignment is ignored (F10 → `int*` only; X12 too).
  - *Found during this work:* a global's initializer is treated as its current value in every function, even when another function reassigns it (F35 → `int*` only). Related order dependence: the same global defined after its use is unresolved (F34).
- **Mislabelled mediation.** `callbackMediation` reports `Resolved*` for F07, F13, F20, F24, F27 and F28, although no type evidence was transferred.
- **Already correct** (now pinned as controls): F01, F02, F03 (by traversal order only), F25, F31. F14 is correct on types but does not flag the incompatible-signature call.

## 3. Owner decisions

| # | Question | Owner's answer |
|---|---|---|
| D1 | How to report fptr-dependent subjects in the 7-category scheme | Keep the 7 categories; **add a resolution facet**. *"OpaqueTransportOrViewOnly is just the category of a pointer in the scope of its visible history. Adding a resolution facet makes more sense that can be combined later with different categories."* |
| D2 | Resolution strategy when flow-sensitive tracking fails | **Layered L0 → L1 → L2 with precision tags** |
| D4 | switch / loop soundness bugs | **Fix inside the fptr extension, fptr state only**; document both cases in `examples` / `test_projects` (done: F09, F10, X11, X12) |
| D5/D6 | Library-invoked callbacks and `dlopen`/`dlsym` | **Library model + dlsym unknown** |
| D10 | Process | Evidence in fixtures before code; self-contained, incremental tests; docs readable by humans and actionable by agents |

## 4. Author's design in one paragraph

1. A pre-pass collects **slot facts**: which functions may be stored in each global, array element, record field (by type), return value and out-parameter.
2. At each indirect call, one resolver tries, in order: local flow state, guard refinement, slot facts, parametric `$k`, the library model, and optionally a signature fallback. Each target carries its layer.
3. Resolved targets feed the **existing** transfer engine: forward into parameters, backward via returns and return aliases. Callback/context pairs are turned into ordinary higher-order summaries at registration sites, so they never cross.
4. Cross-TU, the same facts are serialized into `fptrFacts`, merged and solved by `build_summary_index.py`, and consumed in import rounds.
5. A per-subject `indirectCallResolution` facet (`exact | set | parametric | signature | unresolved | external-*` plus the layer) makes coverage measurable without touching the 7 categories.

Details: [02-design.md](02-design.md). Milestones: [04-implementation-plan.md](04-implementation-plan.md).

## 5. Pushback and concerns

| # | Concern | Position / mitigation |
|---|---|---|
| C1 | **Guard policy changes category counts** (D8). Whether a multi-target set is "guarded" decides between `GuardedActiveReinterpretation` and `UnguardedMultiTarget…`. | Proposed rule: a selector visible at the call → guarded; temporal selection (loops, globals mutated elsewhere) → unguarded. **Needs owner sign-off before M2.** |
| C2 | **Object-insensitive record slots may over-merge** (D7) in code bases that reuse one ops type for unrelated purposes. | Accepted trade-off for C vtables; tagged L1; K cap; per-object L0 overlay. Measure on bench-3c (icecast, libarchive) at M3. |
| C3 | **`callbackMediation` already says `Resolved*` without a transfer.** Fixing the label changes existing outputs and tables. | Proposed: do not change the label; add `composed` to the facet plus a validator warning. Owner to confirm. |
| C4 | **The same syntactic switch/loop traversal is used for origin, field and alias state**, so similar unsoundness likely exists for data pointers. D4 limits the fix to fptr state. | Recommend a separate issue; not addressed here. |
| C5 | **CLAUDE.md asks for LLVM 19+ and `FileCheck`/lit tests in `test/`.** The environment had LLVM 18.1.3, and the repo has `tests/` (Python smoke tests) with no lit config. | Built and pinned on 18.1.3. Evidence is checked by a Python marker checker for now; migrating to FileCheck is milestone M9. Re-pin if LLVM 19 changes the output. |
| C6 | **Fixture count (48) vs "minimal".** | Each fixture is minimal and shows one fact. The count reflects the number of distinct facts; the milestones claim them in small groups. |
| C7 | **System headers** (`pthread.h`, `dlfcn.h`) in F21, F23, X09, X10 make those fixtures depend on a POSIX sysroot. | Acceptable on Linux CI; on other hosts, declare prototypes locally. |
| C8 | **dlsym name hints** (X10) could tempt composing a project function that is not what gets loaded. | D6: hints are reported, never composed. |
| C9 | **L2 signature fallback** is noisy in large code bases (every `void (*)(void*)`). | Off by default, capped, always tagged; evaluated last (M9). |
| C10 | Pre-existing stray `p16_direct_cross_tu_recursion/expected/README.expected.txt.{rej,orig}` files. | Untouched; flagged for cleanup. |

## 6. Open questions for the owner

1. **D8 guard policy** (C1): accept the rule "selector visible at the call → guarded, temporal → unguarded"?
2. **D7 record slots**: accept object-insensitive (record type + field) slots for L1?
3. **D12 / C3**: keep the `callbackMediation` label as is and add `composed`, or fix the label?
4. **D6 hint**: report `dlsym` name matches as hints, or suppress them entirely?
5. **D11 caps**: is K = 16 / L2 ≤ 8 with L2 off by default acceptable?
6. **C4**: open a separate issue for switch/loop handling of non-fptr state?

## 6b. Round 2: plan review (2026-11-25)

**Asked:** is the incremental, gated plan solid? Does it keep the visitor backbone? Record the discussion, diagrams and decisions so that humans can review them (with a short guide) and agents can act on them.

**Answer:** the direction is solid, but the plan was not yet safe to hand to agents. Full reasoning: [05-plan-review.md](05-plan-review.md). Backbone contract: [06-backbone-contract.md](06-backbone-contract.md). Guide: [REVIEWING.md](REVIEWING.md).

What changed:
- **Gate fixed.** The owner's untracked probes had broken `check_fptr_evidence.py`. They now live byte-identical in `examples/probes/`. Discovery only accepts `fptr-NN-*.c` and names stray files. ctest test `fptr-baseline` (label `fptr`) runs the gate: 56 fixtures, 65 subjects, drift 0.
- **Two more wrong answers found and pinned.** F36: a one-armed `if` after a multi-target merge drops targets, because `TraverseIfStmt` never snapshots `functionPointerTargetSets`. F43 `run`: a global overwritten by an external call elsewhere still reports the initializer target.
- **Three design corrections.** D7′ (record keys use the outermost visible path; F37, F42), D18 (L0 tri-state; F43), D21 (deterministic order).
- **Backbone.** New code goes beside the visitor; the visitor changes only at eight seams. One seam (S5) changes existing semantics, and only to fix F36.
- **Plan shape.** M0.5 inserted; M3 → M3a/b/c; M8 → M8a–d; every milestone names its owner gate.

**Owner answers this round**

| Question | Answer |
|---|---|
| What to do with the 8 probes | Move the originals to `examples/probes`; add corrected, marker-carrying copies as F36+ only if they add something new. *Done: F37–F41 come from the probes; F36, F42, F43 come from the review.* |
| What should the struct probes pass to `s.fn()`? | "Depends on the example: could be the sibling member or self. Is a separate void* ctx well supported?" *Yes. A separate ctx is the most common idiom. All three readings are fixtured (probes README).* |
| LLVM version | "LLVM 23 is available, show me how you checked." *Shown in 05 §6: the alternatives link goes to `/opt/llvm-23`, which the agent's shell cannot see. Re-pinning is an owner step (REVIEWING.md).* |

**New concerns**

| # | Concern | Position |
|---|---|---|
| C11 | The LLVM re-pin may move baselines. **Update 2026-11-25:** LLVM 23.1.4 is reachable from the agent's shell, but only as `bin/`; there are no libs, headers or cmake configs, so the tool cannot be built against it there (configure falls back to llvm-18/clang-14 and the link fails). The llvm-18 build was restored. | Re-pin in its own commit before M1, on a host with the LLVM 23 development install; record the version in `examples/fptr-meta.info`. Steps in REVIEWING.md. **Superseded (later 2026-11-25):** `/opt/llvm-23` does include `lib/cmake`, headers and static libraries. The tool was built against it once the clang 18 `C_INCLUDE_PATH`/`CPLUS_INCLUDE_PATH` were unset and the CMake cache was fresh. Result: fptr drift 0 (no re-pin needed); version recorded in `examples/fptr-meta.info`. |
| C12 | S5 edits an existing backbone function. | Justified by the F36 defect. The change is limited to fptr maps. F01/F02/F38–F41 guard it. |
| C13 | D7′ cast rule (F42) can widen sets in GObject-style code. | K cap, `L1` tag; measure on bench-3c at M3c. |
| C14 | Switch arms without a CFG (S3) can be fragile. | Fall back to `entry ∪ stores`, unguarded. If it fires often on bench code, use a CFG for switches only (option c in 05 §3). |
| C15 | Controls F38–F41 show `xfail` until M1, which may look like failures. | They are claimed by M1. Category and types are already guarded by `@baseline`. |
| C16 | Marker checks do not show text-report drift. | At M1, add the fptr fixtures to the `regress.py` set (D19). |
| C17 | `ctest -LE known-failing` on the llvm-18 build fails only in `regress-projects`. That failure predates this change, which touches no C++. The diffs are the clang resource-dir in the recorded command line and **identical lines printed in a different order** (expected files from 20.1.2). | The reordering is live evidence for D21 (deterministic order). **Re-checked on LLVM 23.1.4:** same picture. The text reports have identical content once sorted, and the JSON is identical. Output is stable across 3 runs of one binary, so the order depends on the build, not on the run. Fix by regenerating with `regress.py update` on LLVM 23 (owner decision, regression-testing.md D1), or by D21. Everything else is green on 23. |

**Owner decisions after round 2**

| # | Decision |
|---|---|
| D12 | **Accepted with amendments:** order `… < external-modeled < set < parametric = exact`; `composed` renamed `indirectHistoryComposition`. The author's pushback (open vs closed parametric) is recorded in D12 and adds `parametricClosure`. The facet is emitted in paper facts for every subject (`none` when no indirect call); the text report is unchanged. M1 is unblocked. |
| Process | M1 uses mixed models: Opus for C++ seam work, a Sonnet subagent for schema/validator/aggregator, direct shell for test runs. |

**New open questions**

7. **D17**: accept the seam contract and the diff budgets as binding for agents?
8. **D7′**: accept outermost-path record keys, plus the cast-union rule (or `unresolved` when it cannot be computed)?
9. **D18**: accept the L0 tri-state?
10. **D20**: accept the milestone splits and the "stop if the owner gate is open" rule?
11. **F42 expectation**: a sound union (`set@L1`, as pinned) or `unresolved`?

## 6c. M1 landed (2026-11-25): resolution facet, reporting only

- **What.** Every paper-facts subject now carries `indirectCallResolution` (schema **v9 → v10**; the "3 → 4" written at M0 was stale). The text report is unchanged.
- **Code.** New `include/CastHistory/FptrResolution.h` (facet builder: a pure function over existing pointer-use records). The visitor changes only at **seam S8**: +34/−1 lines in `paperSubjectJson`, the closure helper and the version line. Python side: schema, `validate_paper_facts.py` (rules + the `Resolved*`/`none` warning), `aggregate_paper_facts.py` (category × resolution CSV), `aggregate_declared_pointer_populations.py` (accepts v10), smoke test `tests/fptr_resolution_facet_smoke.py`.
- **Claims met:** F01, F02, F25, F31, F38, F39, F40, F41 (13 subjects).
- **Deviations.**
  - **F14 moved to M2.** The incompatible fn-type cast is not recorded anywhere today, so `sigmismatch=true` needs the cast-normalisation step of the resolver (seam S6). It was not claimable through S8.
  - **F43 `run_local::ctx` flipped unclaimed.** It was already correct; the facet completed it (`unresolved@-`). Moved into M1's claim.
- **What the facet shows today** (honest, not fixed): `callbackMediation=Resolved*` with `indirectHistoryComposition=none` for F07, F13 `caller`, and F20 `submit`, which the validator flags with a warning. F09 and F36 report `exact` for a single target; that is their known unsound answer, fixed in M2. F31 `apply` is `parametric/open` (no callers) and F39 `hof` is `parametric/closed`.
- **M1 approximation (documented in `FptrResolution.h`).** A site is `parametric` when the subject's own summary still contains a `$k.$i` reference. The callee text is `<indirect>`, or `f.$k -> <indirect>` when the call is reached through a direct call. M2's resolver records the real callee expression.
- **Verification.** Claimed fixtures meet `@expected`. Baseline drift is 0 across all 56 fixtures (65 subjects), with no `@expected` edited. ctest passes except the pre-existing `regress-projects` (C17). 129/129 examples and 145/145 projects pass.
- **Models and tokens.** Schema, validator and aggregator were done by a Sonnet subagent (about 79k tokens, 16 tool calls, about 2 min). The C++ facet builder, seam S8, verification and docs were done in the main Opus session. The main session cannot measure its own token use.

## 6d. Round 3: the existing engine, checked against `main` (2026-11-25)

**Asked:** the docs say the CFG is approximated from the AST. Compare against `main`, look at the SCCs, fixpoint convergence and whether a CFG exists, and revise the docs. Reference: [07-existing-engine.md](07-existing-engine.md).

**Findings** (`main` = `codex/main` = this branch's base):
- **No CFG.** Only `if/else` merges state. Switch, loops, `?:` and `&&`/`||` are traversed once. Early exits are not modelled (new fixture F44).
- **Inter-procedural machinery is mature:**
  - two Tarjans: same-TU in C++, project in `build_summary_index.py`;
  - capped two-phase fixpoints (16);
  - widening tokens;
  - import rounds (default **1**).
- **Termination rests on caps.** The same-TU termination status is in the text report only, not in JSON (G6).

**Corrections to earlier docs:**
- F27's root cause: there is no edge because the table call is unresolved, not because SCCs exclude indirect edges.
- Field and imported fptr edges *are* SCC edges; local-variable fptr calls are not (B7).
- The rounds default is 1, not 2.
- `build_summary_index.py` runs no solver.

**Agents:** two Sonnet Explore agents, about 53k and 87k tokens, plus direct probes in the main session.

## 6e. Round 4: CFG for fptr resolution (2026-11-25)

**Owner's request:** discuss a CFG addition supporting **loops > conditions > goto** and their combinations, used for fptr resolution, with recursion and cross-TU composition. Design: [08-cfg-fptr-resolution.md](08-cfg-fptr-resolution.md).

**Decisions**

| # | Decision | Status |
|---|---|---|
| D24 | `clang::CFG` solver as a TU pre-pass. The visitor only looks results up (S6) and records edges (S9). No semantic edit to existing visitor code. Supersedes S2–S5 and S7, D15 and D23 | Proposed |
| D25–D28 | edge-label guards as evidence; TU summaries with an on-the-fly call graph and capped SCC fixpoint; cross-TU fptr summaries solved in C++ import rounds (resolves D22); no-CFG fallback plus cross-check | Proposed |
| D29 | fn-type casts get a cast history. `fnptr-transport`: no flag. `fnptr-param-variance`: flagged `ubKind=param-type-incompatible` with the reason (UB, kept for later UB and multi-platform analyses). `fnptr-incompatible`: flagged `ubKind=signature-incompatible` | **Accepted (owner)** |
| D30 | dispatch correlation (`single-view` / `object-correlated` / `per-iteration-subject` / `unrelated`) replaces the D8 guard policy | **Accepted (owner; "unrelated" is the owner's term)** |

**Discussion**
- **Owner.** Loops "while modeled well are still not well-defined for history". An unguarded tag is not interesting for fptrs. Table dispatch is safe when reads and writes happen on the same object through the same function. Use the subject and the function set to decide mismatch.
- **Author.** Agreed. A loop contributes only (1) sound target sets and (2) whether the same subject meets different targets across iterations.
- **Author's pushback.** Guards remain the evidence for object correlation, for example `switch (o->tag)`.

**Evidence** (fixture before code)
- F45–F56 and X14 are pinned. Four more subjects are **unsound today**: F46 `run_while`, F47, F50 and F51.
- F14's expected result gains `ubkind=param-type-incompatible`, in its own commit.
- The checker accepts the `ubkind` and `dispatch` keys.

**Plan re-cut:** M2a loops, M2b conditions, M2c goto/combinations, M3b gains F54/F55, M4 gains F52, M8c gains X14.

**New open questions**

12. Accept D24–D28 (the CFG solver architecture)?
13. Runtime budget for the CFG pre-pass: is ≤ 10 % on bench acceptable?
14. Should `per-iteration-subject` dispatch be reported per call (the current proposal) or as its own category flag?

## 6f. Owner gate for M2 (2026-11-25): D24, D25 accepted

The round-4 request ("add a CFG supporting loops > conditions > goto") is the
acceptance of the CFG architecture. D24 (CFG worklist solver as a TU pre-pass,
S1 → table → S6) and D25 (edge-labelled guards as evidence, back edges marked,
guard cap) move from Proposed to Accepted. D30 was already accepted in round 4,
so the M2a gate (D24, D25, D30) and the M2b gate (D29, D30) are both open.

D26–D28 (per-function summaries, cross-TU serialization, no-CFG fallback)
stay Proposed: they belong to the cross-TU milestones, not to M2a/M2b. M2a
still implements the intra-TU fallback path required by D28 so that a failed
`buildCFG` cannot regress the AST L0 result.

Scope of this acceptance: M2a (CFG infrastructure + loops) and M2b (conditions,
switch/fallthrough, `?:`, `&&`/`||`, equality refinement, fn-type cast labels).
M2c (goto and combinations) remains planned but out of scope here.

## 6g. M2a landed: CFG solver pre-pass with loops (2026-11-25)

**What changed.** `FptrCFGSolver`/`FptrCFGTable` now run as an fptr-only TU
pre-pass at S1; the three S6 lookups consult the table before the unchanged AST
fallback. The solver stores `Expr* + polarity`, joins target alternatives in RPO,
marks back edges, and renders guard text only in the visitor (`exprToString`).
Claimed baselines re-pinned: F10, X12, F36, F44, F45 and F46 `run_while`;
F46 `run_do::x` stayed byte-identical. `--check baseline` is drift 0 and all
six claims meet `@expected`.

**Scope and deviations.** Plain `if`/`else`, early-return reachability and
loop edges are implemented; `&&`/`||`, `?:`, `switch`, fallthrough, equality
refinement and `goto` remain M2b/M2c. Unsupported control flow is marked
approximated and falls back to AST L0. One owner-approved deviation was needed:
for same-TU function-pointer transfers, the copied leaf
`operationLocalGuardKnown=true` is cleared so the CFG target-selection guard is
preserved as the effective paper guard (F36). Category logic was not changed.
The termination reason is emitted only under `--analysis-progress
--analysis-progress-verbose`; the `fixpoint` facet and schema v11 stay deferred
to M2b, so unclaimed text/JSON output is unchanged.

**Verification.** Build green; `ctest -L fptr` green; 142/142 examples and all
multi-TU projects produced; evidence table refreshed. `ctest -LE known-failing`
has five pre-existing `regress-projects` golden mismatches (p01/p02/p03/p91/p126)
caused by LLVM 20 golden `-resource-dir` and ordering noise; the identical five
fail on the unmodified base commit. No new schema/validator key was added.

## 6h. M2b stopped: conditions, equality refinement and fn-type cast labels (2026-11-26)

**What changed.** The CFG solver now labels switch case/default/fallthrough and
ternary arm edges, splits merged `?:` targets by condition polarity, and refines
`cb == f` only on the true edge. The S8 facet adds additive `ubKind`,
`dispatchCorrelation` and `fixpoint` keys; paper facts move v10 → v11 (schema
and validator updated, `additionalProperties: true` retained). F14/F56 get
`param-type-incompatible` / `signature-incompatible` labels from the header
helper `fnTypeCastUbKinds`, and `fixpoint` is JSON-only evidence from the CFG
termination reason, not a checker key. Claimed baselines re-pinned: F08, F09,
X11, F29, F47, F56; F14 stayed byte-identical and was not re-pinned.

**Deviations.** To honor the visitor/main cap, fn-type cast classification uses
optional builder arguments in `FptrResolution.h` rather than new visitor state.
Logical `&&`/`||`, `goto`, indirect goto and combined control flow remain
unsupported (M2c), so F48/F49/F51 are untouched. No ADR was added.

**Blocker.** X11 cannot preserve its pinned guarded category using only the
three S6 anchors and S8 emission: the cross-TU imported pointer-use records
carry a known-unconditional leaf guard that masks the CFG route guard, and the
only fixes require editing the import transfer or effective-guard selection.
Owner decision (2026-11-26): keep strict seams. No out-of-seam edit was
retained; M2b is stopped and remains uncommitted.

**Verification after seam cleanup.** `ninja -C build cast-history-tool` green;
six of seven claimed subjects meet `@expected`; X11 reports
`UnguardedMultiTargetActiveReinterpretation` against the pinned guarded
baseline. Visitor/main diff is 5 changed lines (3 added, 2 removed), limited to
the S8 emission and schemaVersion bump.

> Follow-up: selected review fixes were applied afterwards; see 6i. X11 is
> still blocked and has not been re-pinned.

## 6i. M2b review fixes: completeness, guards, labels and correlation (2026-11-26)

**Owner decisions.** Item 8 (X11) is left unchanged under the strict-seam
decision: no re-pin and no out-of-seam guard promotion. Item 9 (`&&` / `||`
short-circuit labels) is deferred to M2c/M2b follow-up; functions containing
logical operators keep the AST L0 path and no D30 claim depends on them.

**What changed.**
- **Item 1.** The target capacity is separate from the guard-alternative cap,
  defaults to `FptrCFGSolver::DefaultMaxTargets = 64`, and is configurable with
  `--fptr-cfg-max-targets`. A target overflow marks the function
  `Approximated` and the table `capped`, so S6 falls back to AST L0 rather than
  recording a partial authoritative set.
- **Item 2.** `FptrPathState.incomplete` records unsupported RHS/callee forms
  (`*pp`, fields, subscripts, call returns, unsupported casts). A call reached
  from an incomplete path is not recorded as an authoritative partial entry;
  the function is capped/approximated and S6 falls back. `&f` is now resolved
  directly, so the supported form keeps both targets.
- **Item 3.** If a target has any unguarded alternative (an empty conjunction),
  `functionPointerSelectionGuardForTarget()` returns no guard. Only the CFG
  entry block is seeded with an empty conjunction, preventing spurious
  unguarded alternatives at joins. The design note is in
  [08-cfg-fptr-resolution.md §3.3](08-cfg-fptr-resolution.md#33-edge-labels-and-guards),
  and `tests/fptr_m2_review_fixes_smoke.py` asserts the mixed-guard case prints
  `[always]`.
- **Item 4.** Default-only switches are unguarded; GNU case ranges use
  `(cond >= lo && cond <= rhs)` and cache by `(lhs, rhs)`; fallthrough from a
  `default:` block preserves the default guard (F47).
- **Item 5.** The S8 facet computes `dispatchCorrelation` (D30) from evidence:
  `single-view`, `object-correlated` or `unrelated`. `per-iteration-subject`
  is not emitted because M2 has no fresh-subject loop identity. The aggregate
  is conservative: any unrelated site makes the subject unrelated.
- **Item 6.** D29 fn-type labels are keyed by call-site span. The resolver
  follows uniquely resolvable assignments, `&f` and `(*cb)` callees, compares
  the call-time callee type with the target type, and checks arity, parameters
  and variadic differences. Compatible sites reaching the same target stay
  unflagged.
- **Item 7.** `fixpoint` is per subject: `FptrCFGTable` tracks capped functions
  by `FunctionDecl`, S8 uses the enclosing function, and the TU-wide reason
  remains only for the opt-in S1 `--analysis-progress` diagnostic.

**Verification.** `ninja -C build cast-history-tool` succeeds on LLVM 23.1.4.
`tests/fptr_m2_review_fixes_smoke.py` covers items 1–7 with temporary probes
(no fixture pins): 9 targets at the default cap; `fixpoint=capped` plus AST L0
fallback at cap 8; supported `&f` and capped fallback for unresolved RHS forms;
`[always]` for the mixed-guard target; default-only/range/default-fallthrough
guard text; `single-view` and `object-correlated`; per-site D29 labels with a
compatible same-target site left unflagged; and per-function `fixpoint`. Each
probe sidecar is also run through `validate_paper_facts.py`.
The full gate (`ctest --test-dir build -LE known-failing`) passes 35/37 tests.
The remaining failures are `regress-projects` with the five pre-existing
LLVM-20-vs-23 command-line diffs and `fptr-baseline` with the known X11 drift.
`--check expected --only F08 F09 X11 F14 F29 F47 F56` meets the six claimed
baselines and leaves X11 blocked. `--check baseline` and the markdown check
report drift=1 (X11 only). All 142 examples and 146 multi-TU projects pass.
No `@expected` line, F14 baseline or fixture pin was changed.

## 6j. M2/D31/M3a remediation, schema v11 alignment, and baseline sync (2026-12-02)

**What changed.**
- **Stage 1 (B1, M1 controls restored):** `FptrCFGSolver` skips emitting authoritative `FptrCFGEntry` / `FptrCallElements` `Top("unsupported-rhs")` records for unmodeled `MemberExpr` and `ArraySubscriptExpr` direct callees while keeping `applyCallEffects` for indirect-call clobbering, allowing S6/S8 to fall through cleanly to AST L0 `functionPointerFieldTargetSets` (`F25`, `F40`, `F41` restored with zero baseline changes). Tracked `VarDecl`/`ParmVarDecl` carriers assigned unmodeled RHS still receive `Top("unsupported-rhs")` (`F43`, `F61`). Recorded and dispatch-correlation callee keys are normalized via `fptrPeelCallable` so `(*cb)(x)` and `cb(x)` behave identically.
- **Stage 2 (B2, B4–B7, D1–D8, C1–C2, C13–C15):** Complement collapse and unguarded merges in `mergeGuardLists` return the labelable empty conjunction `{FptrGuardConjunction()}` (idempotent at loop heads, fixing `F36`, `C14`, `d1`, `d6`). Replaced `guardsForPolarity` with structural `conjoinGuardLists` composition across carrier copies (`d10`), nested ternaries (`d3`), ternaries under guards (`d2`/`d4`), GNU `?:` (`d5`), and ternary callees under enclosing `if`s via `ControlDependencyCalculator` (`d8`). Extended null refinement to `!cb`, `cb != NULL/0`, and `cb == NULL/0`, added `Slot::nonNullRefined` (C2), and synthesized `Null` on false paths for `Param`/`Slot`/`Top` carriers (C13). Equality refinement (`cb == f` / `!(cb != f)`) canonicalizes carriers, accepts `&f`, and preserves incoming `Undef` (B6). Aligned `spanKeyFor` with `getSpellingLoc(call->getExprLoc())` so macro-expanded indirect calls retain D31 `callElements` (C15). Emitted deterministic per-target `targetGuards: [{name, guarded, guards}]` (D8) and added CFG-aware + C17 6.5.2.2p6 K&R `fnTypeCastUbKindsWithCFG` (`F65`, `F66` now `expected-met`).
- **Stage 3 (B3, C3, visitor diff budget):** Extended `schemas/cast-paper-facts.schema.json` `allOf` guard to `schemaVersion` 10/11 with v11 required facet keys and `targetGuards` schema. Updated all four aggregators (`aggregate_paper_facts.py`, `aggregate_declared_pointer_populations.py`, `aggregate_void_pointer_reconciliation.py`, `aggregate_void_pointer_relational_facts.py`) to accept v10/v11 and exposed 7 v11 facet columns in `paper_subject_facts.csv`. Moved S6 guard formatting (`fptrCFGSelectionGuardForTarget`) and S8 `fptrCallbackFormalsClosed` into `FptrResolution.h`, trimming `CastHistoryVisitor.h` branch diff from 141 to **58 insertions** (well within the 120-line budget).
- **Stage 4 (baselines, smoke coverage, docs):** Re-pinned the 23 claimed M2a/M2b/D31/M3a fixtures (`F04`, `F08`–`F10`, `F29`, `F32`, `F34`–`F36`, `F43`–`F47`, `F56`–`F58`, `F61`–`F62`, `F64`–`F66`, `X12`) while leaving `X11` un-pinned (owner-blocked under strict seams) and `F25`/`F40`/`F41` untouched. Regenerated `evidence/evidence-table.md`, added guard-text assertions, a truth-table partition oracle, C12 two-call `local-static`, macro/null/copy/B6/D8/F65/F66 probes and v11 `--strict` aggregation coverage to the smoke suites, and synced `design/fptr-extension/` and `schemas/README.md`.

**Verification.** `ninja -C build` green; `ctest --test-dir build -L "smoke|contracts" -LE known-failing` 25/25 passed; `check_fptr_evidence.py --check baseline` reports **82 fixtures, 92 subjects, drift=1 (X11 only), expected unmet=45, errors=0**; all four aggregators pass `--strict` on v11 sidecars (including all 215 `test-output/multitu` sidecars).

## 6k. M2c landed (`goto`, `&&`/`||`, combined control flow) + doc/ADR/agent-instruction sync (2026-12-03)

**What changed.**
- **M2c (`FptrResolution.h`, 0 visitor/main diff):**
  - Lifted `hasUnsupportedControlFlow` rejections for `goto` (including `IndirectGotoStmt`), short-circuit `&&`/`||`, and combined loop/switch/ternary control flow.
  - Added `shortCircuitLeafCondition` in `edgeEvidence` for `BO_LAnd`/`BO_LOr` and `IfStmt` terminators so short-circuit chains emit exact leaf-operand partitions (`(a) && (b)` vs `(!(a)) || ((a) && (!(b)))`), plus recursive `collectActiveBooleanAtoms` in `applyEdge` for null/equality refinement across guaranteed conjuncts (`if (cb && flag)`, `if (!cb || cb(x))`, `if (cb == f && flag)`).
  - Reset `next.pathGuards` and carried-over `target.guardAlternatives` to labelable `{[]}` on CFG back edges and treated `viaBackEdge` targets as unguarded in `fptrCFGSelectionGuardForTarget` and non-object-correlated in `annotateDispatchCorrelation` (**D32**), preventing stale cross-iteration guards (`[r-- > 0]` in `F50`, `[s == 0 && s == 1]` in `F51`) while preserving same-iteration loop-body guards (`d6`).
- **Claims met and re-pinned:** `F50` (`run::x`), `F51` (`run::x`) — both flip from unsound monomorphic baselines to `UnguardedMultiTargetActiveReinterpretation`, `double*,int*`, `set@L0`, `dispatch=unrelated`.
- **`F48`/`F49` analysis (held for owner review — baselines NOT modified):**
  - `F48` (`if (a && b) cb = use_dbl; return cb(x);`): shifted `UnguardedMultiTargetActiveReinterpretation` → `GuardedActiveReinterpretation` with exact disjoint partition `use_dbl: [(a) && (b)]` and `use_int: [((!(a))) || ((a) && (!(b)))]` (matching `F48`'s header spec verbatim).
  - `F49` (`if (err) { cb = use_dbl; goto out; } err = 1; out: return cb(x);`): shifted `UnguardedMultiTargetActiveReinterpretation` → `GuardedActiveReinterpretation` with `use_dbl: [(err)]` and `use_int: [(!(err))]`. Note: `err = 1;` mutates `err` on the false branch after the branch decision; branch-time path guards accurately separate the two mutually exclusive paths, matching CastHistory's existing branch-time guard convention.
  - Both remain un-pinned and unclaimed pending owner review.
- **`X11` status:** Owner confirmed keeping `X11` deferred to `M8a` under strict seams.
- **Docs, ADRs, agent instructions, and roadmap:**
  - Trimmed superseded pre-CFG prose and synchronized `design/fptr-extension/` (`README`, `00`–`08`, `REVIEWING`, `REVIEW`, `evidence/evidence-table.md`), added `D31` to the ADR summary table, reconciled `D16`–`D21`, and recorded `D32`.
  - Moved the remaining milestones plan to `design/next/fptr_remaining_milestones_plan.md` (10 remaining milestones `M3b`–`M9`, 43 unmet subjects).
  - Updated `CLAUDE.md` and `.opencode/skills/plan-build-review/SKILL.md` with the verified LLVM 23 build recipe, real `ctest`/smoke/contract gates, backbone seam rules, and soundness-preserving review guardrails.

**Open owner gates before next milestones (see `design/next/fptr_remaining_milestones_plan.md`):**
- `F48`/`F49`: approve re-pinning and folding into M2c claims?
- `M3b`: ready (`D30 ✅`).
- `D7′` & `F42` expectation (`set@L1` vs `unresolved`) → gates `M3c`, `M8b`.
- `D26` (TU summaries + on-the-fly call graph + Seam `S9`) → gates `M4`.
- `D9` (same-instance CCB reduction to `$k.$i`) → gates `M6`, `M8d`.
- `D6 hint` (`dlsym` `nameHint` vs suppress) → gates `M7` detail.
- `D27` (merge-only index + C++ import-round solving) → gates `M8a`–`M8d`.
- `D11` (L2 signature fallback off-by-default, cap `8`; keep CFG target cap `64`) → gates `M9`.

## 7. Change log

| Date | Change |
|---|---|
| 2026-11-18 | Probes; challenges identified; owner decisions D1, D2, D4, D5/D6, D10 |
| 2026-11-20 | M0 landed: 35 single-TU fixtures (`examples/fptr-01..35`), 13 cross-TU projects (`p132`–`p144`), `scripts/check_fptr_evidence.py`, design docs. F34/F35 (global-initializer unsoundness) found while writing the fixtures. |
| 2026-11-25 | Review round 2 (05, 06, REVIEWING.md). Probes moved to `examples/probes/`. F36–F43 added and pinned (56 fixtures, 65 subjects, drift 0). Checker discovery made strict. ctest label `fptr`. D7′, D17–D21. M0.5 inserted; M3/M8 split. LLVM 23 re-pin pending (owner step). |
| 2026-11-25 | Built on LLVM 23.1.4: fptr drift 0 (no re-pin), 129/129 examples and 145/145 projects pass. Portable build fixes: RTTI follows LLVM, default `-resource-dir`, `getBeginLoc()` for break/continue. The shell profile's clang 18 `C_INCLUDE_PATH`/`CPLUS_INCLUDE_PATH` must be unset. |
| 2026-11-25 | M1 landed: `indirectCallResolution` facet (paper facts v10), seam S8 only. 8 fixtures (13 subjects) met, plus F43 `run_local`. F14 moved to M2. |
| 2026-11-25 | Round 3: 07-existing-engine.md (no CFG; SCC/fixpoint model), F44, D22/D23, corrections. |
| 2026-11-25 | Round 4: 08-cfg-fptr-resolution.md; D24–D30 (D29/D30 accepted); F45–F56, X14 pinned; F14 gains ubkind; M2 re-cut into M2a/b/c. 70 fixtures, 80 subjects, drift 0. |
| 2026-11-25 | M2 gate: D24/D25 accepted (owner). M2a = CFG infrastructure + loops, M2b = conditions + fn-type cast labels, M2c deferred. |
| 2026-11-25 | M2a landed: CFG solver pre-pass, six claimed baselines pinned, F46 control unchanged, opt-in fixpoint diagnostic; five pre-existing LLVM-version regress-project mismatches recorded. |
| 2026-11-26 | M2b stopped: condition/fallthrough/ternary labels, equality refinement, fn-type cast labels and schema v11 were implemented, but X11 needs an out-of-seam guard-promotion edit. Owner chose strict seams; worktree left uncommitted. |
| 2026-11-26 | M2b review fixes: configurable target cap and incomplete-entry fallback, unguarded-wins guard lookup, complete switch edge labels, per-site D29 labels, evidence-derived D30 correlation and per-function `fixpoint`. X11 unchanged; logical short-circuit labels deferred. |
| 2026-11-27 | M2 review r2 (`m2.review/review-r2.notes.md`): 9 findings. D31 (direction accepted by the owner) separates `undef`/`null` from `⊤(reason)` and seeds `Param`/`Slot` at entry. F57 to F66 were added and pinned. F57, F58, F61, F62 (unsound exact), F64 (fallback), F65 and F66 (ubKind) reproduce findings; F59 and F60 are controls. Gate: 80 fixtures, 90 subjects, drift 1 (X11, pre-existing). |
| 2026-11-27 | D31 accepted (owner): (a) `if (cb)` refines `null` only; (b) joins simplify and use the control-dependence relevance rule plus case-set guards; (c) the cap is configurable with a bench-measured default, and widens to `[*]` / `⊤(overflow)`. Facet `indirectCallUndef ∈ {none, may, must}` plus `indirectCallUndefKind`; checker keys `undeffptrcall` / `undeffptrkind`. F67 and F68 added; F58, F59 and F60 expectations extended. |
| 2026-12-02 | Stages 1–4 remediation (§6j): restored M1 field/union controls (`F25`, `F40`, `F41`) and `(*cb)(x)` key normalization; fixed guard algebra (`D1`/`D4`/`C14`), structural ternary/copy composition (`C1`/`D2`/`D3`/`D5`/`D7`), null/equality refinement (`C2`/`C13`/`B6`), macro call spans (`C15`), per-target `targetGuards` (`D8`), and `F65`/`F66` `ubKind`; aligned schema v11 + all 4 aggregators (`B3`/`C3`); trimmed `CastHistoryVisitor.h` diff to 58 insertions; re-pinned 23 claimed fixtures (`drift=1`, `X11` only, `expected unmet=45`) and expanded smoke/oracle tests and docs. |
| 2026-12-03 | M2c landed (§6k): enabled CFG solving for `goto`, `IndirectGotoStmt`, `&&`/`||` (`shortCircuitLeafCondition` + compound boolean refinement), and combined loop/switch/ternary CF; added back-edge guard reset (**D32**); re-pinned `F50`/`F51` and promoted `F69`–`F71` from `m2.review{c,d}` proofs (fixing `parametric@L0` layer on local-carrier `Param`, **52/95** met, 43 unmet, 0 visitor diff); analyzed `F48`/`F49` (held for owner review); kept `X11` deferred to `M8a`; trimmed/synced `design/fptr-extension/` docs & ADRs (`D16`–`D21`, `D31`, `D32`), updated `CLAUDE.md` & `design/agents/README.md`, and moved remaining plan to `design/next/fptr_remaining_milestones_plan.md`. |
