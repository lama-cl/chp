# Remaining Milestones Plan — Function-Pointer (`fptr`) Extension

## Goal Description

Complete execution roadmap for the Cast History `fptr` extension on `claude/fptr-extension`, starting after **M2c** (`goto`, `&&`/`||` short-circuit labels, combined control flow) through final completion (**M9**).

### Current Baseline Snapshot (Post-M2c)
- **Completed milestones:** `M0`, `M0.5`, `M1`, `M2a`, `M2b` (`X11` deferred to `M8a`), `D31`, `M3a`, and **`M2c`** (`F50`, `F51` pinned and `expected-met`).
- **Evidence status:** **82 fixtures, 92 subjects** total:
  - **49 / 92** subjects meet `@expected`.
  - **43 / 92** subjects remain `xfail` (accounted for exhaustively below).
  - **Pending review (un-pinned controls):** `F48` and `F49` improved under M2c from `UnguardedMultiTargetActiveReinterpretation` to `GuardedActiveReinterpretation` (still `expected-met`), awaiting owner review before re-pinning/claiming.
  - **Deferred carry-over:** `X11` (`p142_fptr_xtu_switch_select_unsound`) remains intentionally deferred to `M8a` under the 2026-11-26 strict-seam decision.
  - `CastHistoryVisitor.h` branch diff stays at **58 insertions** (within the 120-line budget); paper-facts schema is **v11** with all 4 aggregators aligned.
- **Remaining milestones (10 milestones, 43 unmet subjects):**
  `M3b` / `M3c` → `M4` / `M5` → `M6` → `M7` → `M8a` → `M8b` → `M8c` → `M8d` → `M9`.

```mermaid
flowchart LR
  DONE["Done: M0, M0.5, M1,<br/>M2a, M2b*, M2c, D31, M3a<br/>(49/92 met)"] --> M3b["M3b: array/table slots,<br/>memcpy, D30 table<br/>(F05-07, F26, F33, F54-55)<br/>[Gate: D30 ✅]"]
  DONE --> M3c["M3c: record slots D7',<br/>unions, casts, F63<br/>(F15-16, F30, F37x2, F42, F63)<br/>[Gate: D7' Proposed]"]
  M3b --> M4["M4: TU fptr summaries,<br/>SCC fixpoint, Seam S9<br/>(F11-12, F17, F27, F52)<br/>[Gate: D26 Proposed]"]
  M3c --> M4
  M3c --> M5["M5: binding forms<br/>void*, va_arg, ret-alias, job<br/>(F13, F20, F24, F28)<br/>[Gate: none]"]
  M4 --> M6["M6: CCB pair correlation<br/>(F18, F19x2)<br/>[Gate: D9 Proposed]"]
  M5 --> M6
  M6 --> M7["M7: Library models (LIB)<br/>(F21, F22, F23)<br/>[Gate: D5 ✅, D6 hint Proposed]"]
  M7 --> M8a["M8a: XTU global/array slots<br/>(X01, X02; resolve X11; re-check X12)<br/>[Gate: D27 Proposed]"]
  M8a --> M8b["M8b: XTU record slots<br/>(X03, X08)<br/>[Gate: D7', D27 Proposed]"]
  M8b --> M8c["M8c: XTU returns & FSM<br/>(X04, X07, X14)<br/>[Gate: D27 Proposed]"]
  M8c --> M8d["M8d: XTU CCB, LIB, executor<br/>(X05, X06x2, X09, X10, X13)<br/>[Gate: D9, D27 Proposed]"]
  M8d --> M9["M9: L2 fallback, coverage,<br/>FileCheck/lit migration<br/>(new L2 fixtures)<br/>[Gate: D11 Proposed]"]
```

---

## Owner-Gate Readiness Matrix

> [!IMPORTANT]
> **Owner-Gate Rule (`04-implementation-plan.md`, `06-backbone-contract.md` §6):** Do not start any milestone whose owner gate is still `Proposed`.

| Milestone | Unmet Subjects | Gate Status | Required Owner Decision to Unlock |
|---|---:|---|---|
| **M3b** | 7 (`F05`–`F07`, `F26`, `F33`, `F54`, `F55`) | **Ready** (`D30 ✅`) | `D30` (accepted) supersedes stale `D8` reference. |
| **M3c** | 7 (`F15`, `F16`, `F30`, `F37`×2, `F42`, `F63`) | **Gated** (`D7′` Proposed) | Approve **D7′** (outermost-path record keys + prefix-compatible cast union) and `F42` expectation (`set@L1` vs `unresolved`). |
| **M4** | 5 (`F11`, `F12`, `F17`, `F27`, `F52`) | **Gated** (`D26` Proposed) | Approve **D26** (TU summaries, on-the-fly call graph, capped SCC fixpoint, Seam **S9** `NamedCallEdge` emission). |
| **M5** | 4 (`F13`, `F20`, `F24`, `F28`) | **Open** (no gate) | Recommended after `M3c`/`M4` (`F20` uses struct fields; `F24` interacts with return summaries). |
| **M6** | 3 (`F18`, `F19`×2) | **Gated** (`D9` Proposed) | Approve **D9** (same-instance producer/consumer CCB reduction to `$k.$i`, weak cross-product fallback). |
| **M7** | 3 (`F21`, `F22`, `F23`) | **Partial** (`D5 ✅`, `D6` hint Proposed) | Approve **D6 hint** (emit `nameHint` for `dlsym` matching a project symbol without composing, or suppress hints). |
| **M8a** | 2 + 1 deferred (`X01`, `X02`, `X11`) | **Gated** (`D27` Proposed) | Approve **D27** (`fptrFacts` serialization, merge-only `build_summary_index.py`, C++ import-round solving, `run_scc_param_fixpoint.py` fingerprint) + resolve deferred `X11` import guard handling. |
| **M8b** | 2 (`X03`, `X08`) | **Gated** (`D7′`, `D27` Proposed) | Requires `D7′` + `D27`. |
| **M8c** | 3 (`X04`, `X07`, `X14`) | **Gated** (`D27` Proposed) | Requires `D27`. |
| **M8d** | 6 (`X05`, `X06`×2, `X09`, `X10`, `X13`) | **Gated** (`D9`, `D27` Proposed) | Requires `D9` + `D27`. |
| **M9** | — (+ new L2 fixtures) | **Gated** (`D11` Proposed) | Approve **D11** (L2 off by default behind `--fptr-signature-fallback`, cap `8`; retain `--fptr-cfg-max-targets=64`). |

---

## Remaining Milestones (Technical Scope)

Every milestone follows [06-backbone-contract.md](../fptr-extension/06-backbone-contract.md): new logic lives in `include/CastHistory/FptrResolution.h`; visitor edits stay strictly within seams `S1`, `S6`, `S8`, `S9` and diff budgets.

### Step 1 — M3b: Array / Table Slots, Struct Arrays, `memcpy`, and Table Dispatch Correlation
- **Claims (7):** `F05`, `F06`, `F07`, `F26`, `F33`, `F54`, `F55`.
- **Owner gate:** `D30` ✅.
- **Seams:** `S1`, `S6`, `S8`.
- **Changes (`FptrResolution.h`):**
  1. Add `SlotKey` for `array:<base>[*]` (`F05`, `F06`, `F33`, `F54`, `F55`) and `array:<base>[*].<field>` (`F07`).
  2. Extend `prepareTU` to collect file-scope `InitListExpr` initializers recursively into array/struct-array slots, collect runtime stores `tbl[i] = f` / `cmds[i].fn = f`, and model `memcpy(&dst, &src, sizeof(...))` as struct-slot copy (`F26`).
  3. Lift the B1 skip for `ArraySubscriptExpr` (and array-backed `MemberExpr`) once modeled by `SlotKey`, keeping AST L0 fallthrough for non-array `MemberExpr` until `M3c`.
  4. Extend `annotateDispatchCorrelation` (`D30`) for `tbl[idx](arg)`: `object-correlated` + selector guard when `idx` shares base object with `arg` (`F54`, `F33`) → `GuardedActiveReinterpretation`; `unrelated` otherwise (`F55`) → `UnguardedMultiTargetActiveReinterpretation`.

---

### Step 2 — M3c: Record Slots (`D7′`), Unions, Base-Prefix Cast Reads, and `F63`
- **Claims (7):** `F15`, `F16`, `F30`, `F37` (`call_x::a`, `call_y::b`), `F42`, and deferred `F63` (`run::o.data`).
- **Owner gate:** `D7′` (`Proposed`).
- **Seams:** `S1`, `S6`, `S8` (preserve M1 controls `F25`, `F40`, `F41` via L0 per-object field overlays).
- **Changes (`FptrResolution.h`):**
  1. Implement outermost-path record keys `record:<outermost-record>.<field-path>` (`F37`), inner-pointer outer-slot union, and union-member merging (`F25`).
  2. Implement `D7′` rule 3 base-prefix cast-read union over layout-compatible leading-member record slots, or `⊤(cast)` → `unresolved` when uncomputable (`F42`).
  3. Collect record-slot writes from struct initializers, compound literals, and field assignments (`F15`, `F16`, `F30`, `F37`, `F42`).
  4. Resolve deferred `F63` (`run::o.data` field subject through three-arm switch).

---

### Step 3 — M4: Per-Function Fptr Summaries, On-the-Fly Call Graph, SCC Fixpoint, and Seam `S9`
- **Claims (5):** `F11`, `F12`, `F17`, `F27`, `F52`.
- **Owner gate:** `D26` (`Proposed`).
- **Seams:** `S1`, `S6`, `S8` + **new Seam S9** (≤ 15 lines in `CastHistoryVisitor.h`).
- **Changes:**
  1. `FptrResolution.h`: add `FptrFunctionSummary` (`ret`, `outParams`, `slotContributions`, `indirectSites`); run callee-first Tarjan SCCs with capped inner (`16`) and outer on-the-fly re-planning (`16`) fixpoints; report `quiescent | capped` in text and JSON.
  2. `CastHistoryVisitor.h` (Seam `S9`): next to `recordSameTUFieldFunctionPointerNamedCallEdges`, emit `NamedCallEdge`s for resolved local-variable, table, and L1 targets (`F27`, `F52`) without altering SCC/fixpoint solver code.

---

### Step 4 — M5: Higher-Order Binding Forms
- **Claims (4):** `F13`, `F20`, `F24`, `F28`.
- **Owner gate:** None.
- **Seams:** `S6`, `S8`.
- **Changes (`FptrResolution.h`):**
  1. Track fptr bindings through intermediate `void*` with `fnptr-transport` (`F13`).
  2. Collect variadic fptr actuals into `vararg:<fn>.$...` and resolve `va_arg` reads (`F28`).
  3. Run `t.ret.mayAliasParam` return-alias continuation on resolved indirect calls (`F24`).
  4. Derive struct-relative higher-order summary (`$k.arg := $k.fn.$0`) for `{fn, arg}` executors (`F20`).

---

### Step 5 — M6: Callback–Context Binding (CCB)
- **Claims (3):** `F18` (`setup::x`), `F19` (`setup_int::x`, `setup_dbl::y`).
- **Owner gate:** `D9` (`Proposed`).
- **Seams:** `S6`, `S8`.
- **Changes (`FptrResolution.h`):**
  1. Detect same-instance producer writes (`regs[n].fn = $a; regs[n].arg = $b;` / `{fn, arg}`) and matching record/array consumer calls `X.fn(X.arg)`.
  2. Synthesize `$b := $a.$k` on the producer for per-registration-site specialization (`F19`); fall back to record-slot cross product with `binding=weak` when same-instance storage cannot be shown.

---

### Step 6 — M7: Library Callback Model (LIB)
- **Claims (3):** `F21` (`pthread_create`), `F22` (`qsort`), `F23` (`dlsym`).
- **Owner gate:** `D5` ✅, `D6` core ✅ (`D6` hint `Proposed`).
- **Seams:** `S6`, `S8`.
- **Changes:**
  1. New `include/CastHistory/LibraryCallbackModels.def` X-macro table (`LIB_CALLBACK`, `LIB_NO_DATA`, `LIB_FPTR_SOURCE`).
  2. Match only when callee has no project definition (`examples/qsort.c` guard); support direct (`F21`) and element-address (`F22`, via `PointerArithmetic`) relations tagged `LIB`; mark `dlsym` (`F23`) as `ExternalUnknown` / `external-unknown@LIB` (+ optional `nameHint`, never composed).

---

### Step 7 — M8a–M8d: Cross-TU Serialization, Merge-Only Index, and C++ Import-Round Solving
- **Claims (13 + 1 deferred):**
  - **M8a (2 + X11):** `X01`, `X02`; resolve deferred `X11` cross-TU guard masking; re-check `X12`.
  - **M8b (2):** `X03`, `X08`.
  - **M8c (3):** `X04`, `X07`, `X14`.
  - **M8d (6):** `X05`, `X06` (×2), `X09`, `X10`, `X13`.
- **Owner gates:** `D27` (`M8a`–`M8d`), `D7′` (`M8b`), `D9` (`M8d`).
- **Changes:**
  1. `SummaryIndex.h`, `FptrResolution.h`, `schemas/cast-summary.schema.json`: additive `fptrFacts` serialization (TU-qualified keys for statics, `X04`).
  2. `scripts/build_summary_index.py`: merge-only by slot/function key (`D27`, no Python solver).
  3. `FptrCFGSolver`: consume imported `fptrFacts` in C++ import rounds and recompute project-wide `parametricClosure` (`D12`).
  4. `scripts/run_scc_param_fixpoint.py`: add `fptrFacts` fingerprint for recursive cross-TU convergence.

---

### Step 8 — M9: L2 Signature Fallback, Coverage Aggregation, and `FileCheck`/lit Migration
- **Claims:** New L2 fixtures first (`M9a`), then L2 fallback + `FileCheck`/lit migration (`M9b`).
- **Owner gate:** `D11` (`Proposed`).
- **Seams:** `S6`, `S8`, `Options.h`/`main.cpp`.
- **Changes:**
  1. Add `--fptr-signature-fallback` (default off, cap `8`, wildcard for K&R `N8`, tagged `signature@L2`) and `--fptr-cfg-crosscheck` (`D28`).
  2. Extend prevalence/paper-facts aggregators (`primaryCategory × indirectCallResolution.state`, splitting `parametric(open)` vs `parametric(closed)` and `L2`).
  3. Add `lit`/`FileCheck` test harness under `test/` (per `CLAUDE.md`) while keeping `check_fptr_evidence.py` green.
  4. Measure CFG pre-pass runtime overhead on `bench-tcc`/`bench-3c` against the ≤ 10% budget (`08` §9) and verify D31.c default guard cap against measured 99th percentile.

---

## Per-Milestone Verification Checklist

```bash
ninja -C build
python3 scripts/check_fptr_evidence.py --check expected --only <claimed_ids>
python3 scripts/check_fptr_evidence.py --pin-baselines --only <claimed_ids>
python3 scripts/check_fptr_evidence.py --check baseline
ctest --test-dir build -L "smoke|contracts" -LE known-failing --output-on-failure
(cd build && ../scripts/run_all_examples_normalized.sh)
python3 scripts/regenerate_compile_commands.py
(cd build && ../scripts/run_all_multitu_projects.sh)
python3 scripts/check_fptr_evidence.py --markdown design/fptr-extension/evidence/evidence-table.md
git diff --stat main -- include/CastHistory/CastHistoryVisitor.h src/main.cpp
```
