# Agent Context & Operating Guide (`cast-history-tool`)

> **Start here before reading other `design/` files.** This is the single high-signal context summary for AI coding/review agents working on the Cast History analyzer and its `fptr` extension (`claude/fptr-extension`). Only open deeper docs in `design/fptr-extension/` when your task requires their specific details.

---

## 1. Architecture & Backbone Contract (D17)

`cast-history-tool` is a **Clang AST LibTooling** analyzer (not an LLVM IR pass) that classifies C `void*` pointers into **7 primary categories** (`paperPrimaryCategory`) plus an orthogonal **`indirectCallResolution` facet** (schema **v11**, **D1**).

- **Backbone (`include/CastHistory/CastHistoryVisitor.h`, ~32k lines):** AST-structured visitor (`if/else` merge only, no general CFG) with mature inter-procedural SCCs & capped two-phase fixpoints (`MaxNamedCallSummaryIters = 16`).
- **fptr extension (`include/CastHistory/FptrResolution.h`, ~3.3k lines):** Runs `FptrCFGSolver` (`clang::CFG`, RPO worklist) as a TU pre-pass before AST traversal and computes the v11 facet, `ubKind` (`D29`), `dispatchCorrelation` (`D30`), D31 `undef`/`null`/`⊤` tracking, and D32 guard algebra.
- **Only 4 active seams in `CastHistoryVisitor.h` / `src/main.cpp`** (retired seams `S2`–`S5`, `S7` must not be revived):
  - **S1** (`src/main.cpp`): run `FptrCFGSolver` before `visitor.TraverseDecl(TU)`.
  - **S6** (`resolveFunctionValueSet`, `resolveFunctionValue`, `functionPointerSelectionGuardForTarget`): consult `FptrCFGTable` via `FptrResolution.h` helpers first; fall through unchanged to AST L0 otherwise.
  - **S8** (`paperSubjectJson`): attach `indirectCallResolution` via `FptrResolution.h` facet builders.
  - **S9** *(M4, gated by D26)*: additive `NamedCallEdge` emission for resolved variable/table/L1 targets.
- **Hard Invariants:**
  1. Never edit AST traversal order, non-fptr state (`originState`, `valueFlows`, `aliasParentState`, etc.), the transfer engine, or `paperPrimaryCategory`.
  2. **S6 Authority Invariant:** Modeled carriers (`VarDecl`/`ParmVarDecl`) reaching `Top`/`Param` set `incomplete = true` to block stale AST specialization (`F43`, `F57`, `F61`). Unmodeled callee AST forms (`ArraySubscriptExpr` until M3b; non-array `MemberExpr` until M3c) **must not** emit CFG entries or `Top("unsupported-rhs")` so S6/S8 fall through cleanly to AST L0 (`F25`, `F40`, `F41`). Normalize `(*cb)(x)` keys via `fptrPeelCallable`.
  3. **Diff budget:** Keep `CastHistoryVisitor.h` + `src/main.cpp` edits within ≤ 60 lines per milestone (current cumulative diff through M2c: **58 insertions ≤ 120 budget**).
  4. **Containers & determinism (D21):** Keep existing STL containers in `CastHistoryVisitor.h`; use LLVM containers (`SmallVector`, `DenseMap`, `DenseSet`, `raw_ostream`) in `FptrResolution.h` and sort all emitted outputs by deterministic keys (never pointer addresses).

---

## 2. Current Branch State (2026-12-03)

- **Completed milestones:** `M0`, `M0.5`, `M1`, `M2a`, `M2b` (`X11` deferred), `M2c` (`F50`, `F51`), `D31`, `M3a` (`F03`, `F04`, `F32`, `F34`, `F35`, `F43`).
- **Evidence gate (`82` fixtures, `92` subjects):** **49 / 92** meet `@expected`; **43 / 92** remain `xfail` across `M3b`–`M8d`.
- **Known un-pinned / deferred subjects:**
  - `X11` (`p142_fptr_xtu_switch_select_unsound`): **deferred to `M8a`** under the strict-seam ruling (`D32`).
  - `F48`, `F49`: improved under M2c to `GuardedActiveReinterpretation` (`expected-met`), held un-pinned awaiting owner review.
- **Paper-facts pipeline:** `schemaVersion: 11` aligned across `schemas/cast-paper-facts.schema.json`, `scripts/validate_paper_facts.py`, and **all four** `scripts/aggregate_*.py` consumers.

### Active ADRs vs Pending Owner Gates (Stop Rule: Do NOT start a milestone with a `Proposed` gate)

- **Accepted / Active:** `D1`–`D5`, `D6` (core), `D10`, `D12`–`D14`, `D16`–`D17`, `D19` (except `regress.py` inclusion), `D20`–`D21`, `D24`–`D25`, `D29`–`D32`. (`D7`, `D8`, `D15`, `D18`, `D22`, `D23` are superseded/resolved.)
- **Remaining Milestones & Gates** (full scope in [../next/fptr_remaining_milestones_plan.md](../next/fptr_remaining_milestones_plan.md)):
  - **M3b** (7 subjects: `F05`–`F07`, `F26`, `F33`, `F54`, `F55`) — **Ready (`D30 ✅`)**
  - **M3c** (7 subjects: `F15`, `F16`, `F30`, `F37`×2, `F42`, `F63`) — **Gated: `D7′` (Proposed)**
  - **M4** (5 subjects: `F11`, `F12`, `F17`, `F27`, `F52`, Seam `S9`) — **Gated: `D26` (Proposed)**
  - **M5** (4 subjects: `F13`, `F20`, `F24`, `F28`) — **No gate** (best after M3c/M4)
  - **M6** (3 subjects: `F18`, `F19`×2) — **Gated: `D9` (Proposed)**
  - **M7** (3 subjects: `F21`, `F22`, `F23`) — **Partial: `D5 ✅`, `D6` hint (Proposed)**
  - **M8a–M8d** (13 subjects + deferred `X11`) — **Gated: `D27` (Proposed)** (+ `D7′`, `D9`)
  - **M9** (L2 fallback, coverage, `lit`/`FileCheck`) — **Gated: `D11` (Proposed)**

---

## 3. Build & Verification Playbook

The pinned toolchain is **LLVM/Clang 23.1.4** (`/opt/llvm-23/bin`, recorded in `examples/fptr-meta.info`).

```bash
# 1. Clean-cache LLVM 23.1.4 CMake configure (only when build/ is missing or compiler changed)
rm -rf build/CMakeCache.txt build/CMakeFiles
cmake -B build -S . -DCMAKE_BUILD_TYPE=Debug \
  -DLLVM_DIR=/opt/llvm-23/lib/cmake/llvm \
  -DClang_DIR=/opt/llvm-23/lib/cmake/clang \
  -DCMAKE_C_COMPILER=/opt/llvm-23/bin/clang \
  -DCMAKE_CXX_COMPILER=/opt/llvm-23/bin/clang++ \
  -G Ninja

# 2. Build cast-history-tool (or `ninja -C build` for all targets)
ninja -C build cast-history-tool

# 3. Fast smoke + source-contract suite (must be 100% green: 25/25)
ctest --test-dir build -L "smoke|contracts" -LE known-failing --output-on-failure

# 4. fptr evidence checks
python3 scripts/check_fptr_evidence.py --check expected --only <claimed_ids>
python3 scripts/check_fptr_evidence.py --pin-baselines --only <claimed_ids>
python3 scripts/check_fptr_evidence.py --check baseline
python3 scripts/check_fptr_evidence.py --markdown design/fptr-extension/evidence/evidence-table.md

# 5. Regression driver
python3 scripts/regress.py run --tool build/cast-history-tool --out-dir build/regress-out

# 6. Full corpus sweeps (required before PR)
(cd build && ../scripts/run_all_examples_normalized.sh)
python3 scripts/regenerate_compile_commands.py
(cd build && ../scripts/run_all_multitu_projects.sh)

# 7. Visitor diff budget check
git diff --stat main -- include/CastHistory/CastHistoryVisitor.h src/main.cpp
```

### Known Harness Caveats (Do Not Confuse With Your Diff)
- `regress-examples` normalizes paths and passes (`6/6`).
- `regress.py` normalizes `-resource-dir=...` → `<clang-resource-dir>`, so `p01`, `p02`, and `p03` pass (`9/11` overall in `regress.py`); only `p91` and `p126` still fail in `regress-projects` due to LLVM 20 vs 23 unordered-container entity-order diffs in text reports (JSON summaries match).
- `tests/CMakeLists.txt` marks 3 pre-existing failures as `known-failing`: `verify-p91-json`, `contract-c6g5u_project_materialization`, `smoke-c6g5u_direct_local_project_materialization`.
- Standalone `run_all_multitu_projects.sh` defaults `NORMALIZE_PATHS=0` (left unchanged); pass `NORMALIZE_PATHS=1` if diffing `test-output/multitu/` across paths.

---

## 4. Mandatory Work Expectations & Guardrails

1. **Mandatory Context Rule:** Before editing any lattice/guard/dataflow helper in `FptrResolution.h`, read **all callers and callees** (including S6/S8 consumers) and trace multi-join (`F36`) and loop/back-edge (`F50`/`F51`/`d6`) cases.
2. **Zero-Rationalization Rule:** If any previously `expected-met` fixture or M1/M2 control (`F01`, `F02`, `F25`, `F31`, `F38`–`F41`, `F53`) regresses, treat it as a bug in your code—inspect full text + `--paper-facts-json` and fix or revert. **Never** edit `@expected` in the same commit as code.
3. **Strict Pinning Rule:** Re-pin **only** your milestone's claimed fixtures (`--pin-baselines --only ...`). Inspect every drifted subject individually; stop and report if an unclaimed fixture drifts unexpectedly.
4. **Schema + Pipeline Sync (DoD #4):** Any change to JSON sidecars or `schemaVersion` must update `schemas/*.schema.json` (including `allOf` guards), `schemas/README.md`, `scripts/validate_*.py`, **and all four `scripts/aggregate_*.py` consumers**, verified in `--strict` mode.
5. **Normative Single Source of Truth:** Fold every accepted decision or semantic rule into `design/fptr-extension/` (`03-decisions.md`, `08-cfg-fptr-resolution.md`, `REVIEW.md`, `evidence/evidence-table.md`) in the same PR—never leave active specs only in untracked scratch/review folders.
6. **Stop Conditions:** Stop and ask the owner if (a) a milestone's owner gate is still `Proposed`, (b) a fix requires editing outside seams `S1`/`S6`/`S8`/`S9`, (c) an unclaimed fixture drifts for non-bug reasons, or (d) `llvm-config --version` disagrees with `examples/fptr-meta.info`.

---

## 5. Deep Reference Index (Read Only When Needed)

| Need | File |
|---|---|
| Next milestones (`M3b`–`M9`), owner-gate matrix, technical plans | [../next/fptr_remaining_milestones_plan.md](../next/fptr_remaining_milestones_plan.md) |
| CFG solver lattice (`D31`), guard algebra (`D32`), D29/D30, M4/M8 designs | [../fptr-extension/08-cfg-fptr-resolution.md](../fptr-extension/08-cfg-fptr-resolution.md) |
| Seam anchors, diff budgets, PR task-card template | [../fptr-extension/06-backbone-contract.md](../fptr-extension/06-backbone-contract.md) |
| `SlotKey`, facet v11 JSON schema, LIB X-macro table, cross-TU `fptrFacts` | [../fptr-extension/02-design.md](../fptr-extension/02-design.md) |
| Full ADR log (`D1`–`D32`) | [../fptr-extension/03-decisions.md](../fptr-extension/03-decisions.md) |
| Milestone claims table & DoD checklist | [../fptr-extension/04-implementation-plan.md](../fptr-extension/04-implementation-plan.md) |
| Fixture catalog (`F01`–`F68`, `X01`–`X14`, `N1`–`N10`) & generated matrix | [../fptr-extension/01-fact-catalog.md](../fptr-extension/01-fact-catalog.md), [../fptr-extension/evidence/evidence-table.md](../fptr-extension/evidence/evidence-table.md) |
| Chronological review log & open questions | [../fptr-extension/REVIEW.md](../fptr-extension/REVIEW.md) |
| Regression harness (`regress.py`, `ctest`) design | [../regression-testing.md](../regression-testing.md) |

---

## 6. Troubleshooting

- **Stale `C_INCLUDE_PATH` / `CPLUS_INCLUDE_PATH` pointing at older Clang headers:** If configuring or building on LLVM 23 fails with `<cstdint>` errors (`no member named 'int8_t'`) or undefined `std::string` (`Ss`) link errors, unset both variables in your shell and reconfigure with a fresh cache:
  ```bash
  unset C_INCLUDE_PATH CPLUS_INCLUDE_PATH
  rm -rf build/CMakeCache.txt build/CMakeFiles
  ```
