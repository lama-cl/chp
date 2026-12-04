# Reviewing guide (about 10 minutes)

## What to read

| You are… | Read | Time |
|---|---|---|
| the owner, deciding | [REVIEW.md](REVIEW.md) §6 open questions → [05-plan-review.md](05-plan-review.md) §2 and §6 | 5 min |
| reviewing a milestone PR | the PR's task card → [06-backbone-contract.md](06-backbone-contract.md) §2 (seams) → the diff → the evidence-table diff | 10 min |
| new to the design | [README.md](README.md) → [00-challenges.md](00-challenges.md) → [02-design.md](02-design.md) | 30 min |

## Three commands

```bash
ctest --test-dir build -L "smoke|contracts" -LE known-failing --output-on-failure
python3 scripts/check_fptr_evidence.py --check baseline                # 85 fixtures, 95 subjects (X11 deferred to M8a)
python3 scripts/check_fptr_evidence.py --check expected --only F50 F51 # claimed fixtures meet @expected
python3 scripts/check_fptr_evidence.py --only F48 --show-observed      # inspect one fixture
```

## Red flags in a milestone PR

- [ ] A fixture that is **not** in the claim list changed its `@baseline` (or regressed from `expected-met` to `xfail`).
- [ ] An `@expected` line was edited in the same commit as code. Expectations change only in their own commit, with a reason in REVIEW.md.
- [ ] `CastHistoryVisitor.h` or `main.cpp` changed outside a seam listed in the task card, or beyond the diff budget.
- [ ] A non-fptr state variable appears in the diff (`originState`, `valueFlows`, `aliasParentState`, …).
- [ ] A new multi-target set is printed in a different order on a second run (D21).
- [ ] A JSON sidecar or `schemaVersion` changed without updating `schemas/`, `validate_paper_facts.py`, and all four `scripts/aggregate_*.py` consumers.
- [ ] The owner gate of the milestone is not met (see [../next/fptr_remaining_milestones_plan.md](../next/fptr_remaining_milestones_plan.md)).
- [ ] No dated entry in REVIEW.md, or no regenerated `evidence/evidence-table.md`.

## What a good milestone PR looks like

- Title: `<Mx>: <descriptive name>` (CLAUDE.md PR rule).
- Small: the claimed fixtures flip from `xfail` to `expected-met`, the seams are named, and the visitor diff is within budget.
- The evidence-table diff shows exactly the claimed rows changing.
- REVIEW.md has an entry: what changed, any deviations, any new open question.

## LLVM version (verified on LLVM 23.1.4)

The fptr baselines are pinned on LLVM 23.1.4 (recorded in `examples/fptr-meta.info`; currently 85 fixtures, 95 subjects, 52/95 met; `X11` deferred to `M8a`). To build on LLVM 23:

```bash
rm -rf build/CMakeCache.txt build/CMakeFiles
cmake -B build -S . -DCMAKE_BUILD_TYPE=Debug \
  -DLLVM_DIR=/opt/llvm-23/lib/cmake/llvm \
  -DClang_DIR=/opt/llvm-23/lib/cmake/clang \
  -DCMAKE_C_COMPILER=/opt/llvm-23/bin/clang \
  -DCMAKE_CXX_COMPILER=/opt/llvm-23/bin/clang++ \
  -G Ninja
ninja -C build
python3 scripts/check_fptr_evidence.py --check baseline
```

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `<cstdint>`: no member `int8_t` | shell profile exports `C_INCLUDE_PATH`/`CPLUS_INCLUDE_PATH` pointing at older clang builtin headers | run `unset C_INCLUDE_PATH CPLUS_INCLUDE_PATH` and reconfigure |
| undefined `std::string` symbols (`Ss`) at link time | CMake configured while stale `C_INCLUDE_PATH`/`CPLUS_INCLUDE_PATH` were set | run `unset C_INCLUDE_PATH CPLUS_INCLUDE_PATH && rm -rf build/CMakeCache.txt build/CMakeFiles` and reconfigure |
| `getBreakLoc`/`getContinueLoc` missing | removed from newer Clang | `getBeginLoc()`, same location, works on 18 and 23 (`CastHistoryVisitor.h` `VisitBreakStmt`/`VisitContinueStmt`, not a seam: build fix only) |
| undefined `typeinfo for llvm::cl::GenericOptionValue` | LLVM 23 is built `-fno-rtti`; Ubuntu LLVM 18 is built with RTTI | `CMakeLists.txt` follows `LLVM_ENABLE_RTTI` |
| `'stddef.h' file not found` when analysing C | LibTooling looks for builtin headers next to `build/cast-history-tool` | the tool defaults to `-resource-dir=${LLVM_LIBRARY_DIR}/clang/<major>` (`CAST_HISTORY_DEFAULT_RESOURCE_DIR`); an explicit `-resource-dir` still wins |
