# Function-pointer (fptr) extension

This extends Cast History so that `void*` and other data pointers flowing through **function pointers** can be classified. Resolution quality is reported in a facet (`indirectCallResolution`) next to the 7 primary categories.

## Status (2026-12-03)

| Milestone | State |
|---|---|
| M0, M0.5: evidence, gate, LLVM 23 | done. 85 fixtures, 95 subjects (F01–F71, X01–X14) |
| M1: resolution facet (paper facts v10, seam S8) | done; all M1 controls (F01, F02, F25, F31, F38–F41, F43:`run_local`, F53) green |
| M2a/M2b + D31 + M3a global slots ([08](08-cfg-fptr-resolution.md)) | done (schema v11 + all 4 aggregators aligned; `CastHistoryVisitor.h` diff 58 insertions ≤ 120 budget). `X11` deferred to `M8a` under strict seams |
| M2c: `goto`, `&&`/`\|\|` short-circuit labels, combined control flow | done (`F50`, `F51` pinned and `expected-met`; `F69`–`F71` promoted from review proofs; 0 visitor diff). **52/95** subjects meet `@expected`; `F48`/`F49` improved to `GuardedActiveReinterpretation` and await owner review before re-pinning/claiming |
| M3b–M9 (array/record slots, summaries/recursion, bindings, CCB, LIB, cross-TU, L2) | planned ([04](04-implementation-plan.md), [../next/fptr_remaining_milestones_plan.md](../next/fptr_remaining_milestones_plan.md)) |

**Remaining wrong/unmet answers:** All single-TU control-flow wrong answers (`F09`, `F10`, `F35`, `F36`, `F43:run`, `F46:run_while`, `F47`, `F50`, `F51`, `F57–F62`, `F64–F68`) and `X12` are fixed and re-pinned. Only `X11` (cross-TU switch guard masking, deferred to `M8a` under strict seams) remains among the original wrong answers; 43 subjects remain `xfail` for `M3b`–`M8d`.

## Key decisions

- **D1:** keep the 7 categories; add a facet.
- **D12:** facet ordering is `… < set < parametric = exact`, with `indirectHistoryComposition` and `parametricClosure`.
- **D17:** strict seam architecture (`S1`, `S6`, `S8`, `S9`); new logic lives in `FptrResolution.h`.
- **D24:** a CFG-based fptr solver as a TU pre-pass; no semantic edit to existing visitor code.
- **D29:** fn-type casts get the labels `fnptr-transport`, `fnptr-param-variance` (UB, flagged) and `fnptr-incompatible`.
- **D30:** dispatch correlation (`single-view`, `object-correlated`, `per-iteration-subject`, `unrelated`) decides multi-target categories.
- **D31 / D32:** separate `undef`/`null` from `⊤(reason)`; call-site path-condition guard algebra, `Q3` loop-header/back-edge guard reset, per-target `targetGuards`, and truth-table partition invariant.

## Read in this order

| Doc | For | Content |
|---|---|---|
| [../agents/README.md](../agents/README.md) | **AI agents, start here** | optimal context summary: architecture, seams, state, gates, build & verification playbook |
| [REVIEWING.md](REVIEWING.md) | humans, start here | what to read, commands, red flags, LLVM 23 recipe |
| [REVIEW.md](REVIEW.md) | owner | discussion log, milestone entries, open gate decisions |
| [../next/fptr_remaining_milestones_plan.md](../next/fptr_remaining_milestones_plan.md) | everyone | remaining milestones (`M3b`–`M9`), owner-gate matrix, technical scope |
| [00-challenges.md](00-challenges.md) | everyone | historical baseline problem statement and measured M0–r4 gaps |
| [01-fact-catalog.md](01-fact-catalog.md) | everyone | 85 facts (F01–F71, X01–X14) plus documented-only N1–N10 |
| [07-existing-engine.md](07-existing-engine.md) | implementers | backbone engine: AST traversal, SCCs, capped fixpoints |
| [08-cfg-fptr-resolution.md](08-cfg-fptr-resolution.md) | everyone | **the design**: CFG solver, guards, D31, recursion, cross-TU, D29/D30 |
| [02-design.md](02-design.md) | implementers | data model, slots, facet v11, LIB, cross-TU `fptrFacts` |
| [03-decisions.md](03-decisions.md) | reviewers | ADRs D1–D32 |
| [04-implementation-plan.md](04-implementation-plan.md) | agents | milestones, claims, gates, DoD, workflow |
| [06-backbone-contract.md](06-backbone-contract.md) | agents and reviewers | seams S1/S6/S8/S9, S6 authority invariant, diff budgets, task card |
| [05-plan-review.md](05-plan-review.md) | history | round-2 plan review archive |
| [evidence/evidence-table.md](evidence/evidence-table.md) | everyone | generated: baseline vs expected |

## Fixtures

- Single TU: `examples/fptr-NN-<fact>.c`. Cross-TU: `test_projects/projects/p1NN_fptr_xtu_*`. Exploratory probes live in `examples/probes/` and are not fixtures.
- Header markers: `@fptr-fact`, `@subject`, `@baseline` (today, pinned) and `@expected` (required). Keys: category, callback, behavior, types, resolution, sigmismatch, ubkind, dispatch, undeffptrcall, undeffptrkind.

```bash
(cd build && ctest -L fptr --output-on-failure)  # baseline gate
python3 scripts/check_fptr_evidence.py --check expected --only <ids>
```
