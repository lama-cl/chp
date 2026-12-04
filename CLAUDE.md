# CLAUDE.md — Cast History Analyzer (Clang AST LibTooling)

> **Agent Fast-Start:** Read [`design/agents/README.md`](design/agents/README.md) first for the consolidated architecture, active seam contract (`S1`/`S6`/`S8`/`S9`), current milestone status, ADR/gate matrix, work expectations, and deep-doc index.

## Project Overview
* **What**: Type analysis for C `void*` pointers using typecasts, operation profiles, pointer flows, and CFG-based function-pointer resolution built on Clang's AST (`LibTooling` + `clang::CFG`).
* **Pinned Toolchain**: LLVM / Clang **23.1.4** (`/opt/llvm-23/bin`, recorded in `examples/fptr-meta.info`).
* **Language**: C++17 / C++20 (`clang++`).

## Build & Test Commands

* **Configure (CMake, clean cache when switching compilers)**:
  ```bash
  rm -rf build/CMakeCache.txt build/CMakeFiles
  cmake -B build -S . -DCMAKE_BUILD_TYPE=Debug \
    -DLLVM_DIR=/opt/llvm-23/lib/cmake/llvm \
    -DClang_DIR=/opt/llvm-23/lib/cmake/clang \
    -DCMAKE_C_COMPILER=/opt/llvm-23/bin/clang \
    -DCMAKE_CXX_COMPILER=/opt/llvm-23/bin/clang++ \
    -G Ninja
  ```
* **Build**:
  ```bash
  ninja -C build
  ```
* **Run Tests & Gates**:
  ```bash
  # Smoke and source-contract suites (must be 100% green)
  ctest --test-dir build -L "smoke|contracts" -LE known-failing --output-on-failure

  # fptr evidence gate
  python3 scripts/check_fptr_evidence.py --check baseline
  python3 scripts/check_fptr_evidence.py --check expected --only <claimed_ids>

  # Full corpus regression sweeps (required before PR creation)
  (cd build && ../scripts/run_all_examples_normalized.sh)
  python3 scripts/regenerate_compile_commands.py
  (cd build && ../scripts/run_all_multitu_projects.sh)
  ```

## Codebase Structure
* `include/CastHistory/` — Public headers for the AST visitor (`CastHistoryVisitor.h`), CFG fptr solver & facet (`FptrResolution.h`), IR/metrics/summary headers.
* `src/main.cpp` — LibTooling CLI driver (`HandleTranslationUnit` invokes the `FptrCFGSolver` TU pre-pass at seam S1, then `CastHistoryVisitor`).
* `schemas/` — JSON Schemas (`cast-paper-facts.schema.json`, `cast-summary.schema.json`, etc.) and `schemas/README.md`.
* `scripts/` — Evidence checker (`check_fptr_evidence.py`), schema validators (`validate_*.py`), summary index builder (`build_summary_index.py`), and all four paper-facts aggregators (`aggregate_*.py`).
* `tests/` — Python smoke tests (`*_smoke.py`), C++ unit smokes, and source-contract checks wired into `ctest` (`lit`/`FileCheck` migration under `test/` is scheduled for M9).
* `examples/` — Single-TU C examples and fptr fixtures (`fptr-NN-*.c`); exploratory probes live in `examples/probes/` (not fixtures).
* `test_projects/` — Multi-TU C projects (`p1NN_fptr_xtu_*` for cross-TU fptr fixtures); regenerate `compile_commands.json` via `scripts/regenerate_compile_commands.py` before running sweeps.
* `design/` — Agent onboarding context (`design/agents/README.md`), normative design docs (`design/fptr-extension/`, `design/regression-testing.md`), and upcoming roadmap (`design/next/fptr_remaining_milestones_plan.md`).

## Development Rules & Conventions
* **Backbone seam contract (D17)**: Follow `design/fptr-extension/06-backbone-contract.md`. New fptr solver/facet logic belongs in `include/CastHistory/FptrResolution.h`; edits to `CastHistoryVisitor.h` and `src/main.cpp` must stay strictly within named seams (`S1`, `S6`, `S8`, `S9`) and diff budgets. Do not touch non-fptr state or `paperPrimaryCategory`.
* **Evidence & owner gates (D10, D20)**: Never start a milestone whose owner gate is still `Proposed` (see `design/next/fptr_remaining_milestones_plan.md`). Never edit `@expected` in the same commit as code, and never re-pin unclaimed fixtures without explicit owner approval.
* **Containers & determinism (D21)**: Preserve existing STL containers in `CastHistoryVisitor.h`; use LLVM containers (`llvm::SmallVector`, `llvm::DenseMap`, `llvm::DenseSet`) and `llvm::raw_ostream` in new `FptrResolution.h` code. Sort all emitted target sets and guards by deterministic keys (name + source location), never pointer addresses.
* **Schema & pipeline sync**: Any change to a JSON sidecar or `schemaVersion` must update `schemas/*.schema.json` (including `allOf` version guards), `schemas/README.md`, `scripts/validate_*.py`, **and all four `scripts/aggregate_*.py` consumers**, verified in `--strict` mode.
* **Regression coverage**: Add or update `tests/*_smoke.py` / `tests/*_source_contract.py` whenever changing analysis logic, guard semantics, or JSON output, and run the full `examples` and `test_projects` sweeps before PR creation.
* **Normative docs**: Never leave accepted design decisions or fixture specs only in untracked review folders—record them in `design/fptr-extension/` (`03-decisions.md`, `08-cfg-fptr-resolution.md`, `REVIEW.md`, `evidence/evidence-table.md`) in the same PR.

### PRs
* Name PRs with `<Mx>: <descriptive name>` or an issue/task title describing the work, using the task-card template in `design/fptr-extension/06-backbone-contract.md §5`.

## Troubleshooting
* **Stale `C_INCLUDE_PATH` / `CPLUS_INCLUDE_PATH` headers**: If an LLVM 23 configure or build fails with `<cstdint>` (`no member named 'int8_t'`) or `std::string` ABI link errors because your shell profile exports older Clang include paths, unset them and clear the CMake cache before reconfiguring:
  ```bash
  unset C_INCLUDE_PATH CPLUS_INCLUDE_PATH
  rm -rf build/CMakeCache.txt build/CMakeFiles
  ```
