# 02 — fptr extension design

Status: **active data-model & cross-TU specification** — accepted vs proposed decisions are tracked in [03-decisions.md](03-decisions.md). Intra-procedural CFG flow, D31 lattice, guards, and TU summaries are specified in [08-cfg-fptr-resolution.md](08-cfg-fptr-resolution.md); backbone seams are governed by [06-backbone-contract.md](06-backbone-contract.md).
Scope: data model (`SlotKey`, `TargetSet`, `indirectCallResolution` facet v11), library callback models (`LIB`), callback–context binding (`CCB`), and cross-TU `fptrFacts` serialization.

## 1. Goals and non-goals

**Goals**
1. Resolve the target set of every indirect call that a `void*` (or other data pointer) flows into. Then compose the targets' parameter, return and pointer-use summaries onto that pointer, as is already done for direct calls.
2. Stay **sound for the modelled program**: a reported target set is a *may*-set. When the analyzer cannot bound it, it says so rather than shrinking it. This fixes F09, F10 and F35.
3. Make resolution quality **visible and countable** through a per-subject `indirectCallResolution` facet that is orthogonal to the 7 primary categories (D1).
4. Keep every step incremental and claimable by fixtures ([04-implementation-plan.md](04-implementation-plan.md)).

**Non-goals:** a general Andersen/Steensgaard points-to analysis for data pointers; CFG-based flow analysis for all state (only fptr state gets control-flow fixes, per D4); C++ virtual calls; dynamic loading beyond reporting (D6).

## 2. Architecture at a glance

```mermaid
flowchart LR
  subgraph C1["C1: per-TU AST analysis (cast-history-tool)"]
    CFG["S1: FptrCFGSolver pre-pass<br/>CFG worklist + L1 slot facts<br/>(globals, arrays, records, returns)"]
    TRAV["AST traversal<br/>(backbone unchanged)<br/>S6 lookups → CFG table / AST L0 fallback"]
    XFER["existing transfer engine<br/>param/return/pointer-use<br/>composition per target"]
    CFG --> TRAV --> XFER
  end
  SUM["*.cast-summary.json<br/>+ additive fptrFacts (M8)"]
  IDX["build_summary_index.py<br/>merge-only fptrFacts (D27)"]
  IMP["C++ import rounds<br/>(--summary-index)<br/>solve cross-TU slots/summaries"]
  REP["paper facts v11 / reports<br/>S8: indirectCallResolution facet"]
  SCC["existing SCC solves<br/>same-TU Tarjan + two-phase worklist<br/>cross-TU two-phase sweeps (caps 16)"]
  XFER --> SUM --> IDX --> IMP --> REP
  XFER --> REP
  TRAV -- "S9 (M4): namedCallEdges for<br/>resolved variable / L1 targets" --> SCC
  SCC --> XFER
```

The analyzer already has most of the transfer machinery (C3c multi-target import with selection guards, field-fptr calls C5*, same-TU replay C6d5/C6e1). **The extension adds target discovery in front of it** via the `FptrCFGSolver` TU pre-pass ([08-cfg-fptr-resolution.md](08-cfg-fptr-resolution.md)) plus a small number of new flow relations (CCB, LIB, return-alias continuation).

## 3. Data model

### 3.1 Slots: where an fptr value can live

A **slot key** names a storage location that can hold an fptr, independent of the function currently being analyzed:

| Slot kind | Key (text form used in summaries) | Example | Facts |
|---|---|---|---|
| `local` | `local:<fn>::<var>` | `handler_t cb` | F01 (L0 only, never exported) |
| `global` | `global:<linkage-key>` (`extern` name, or `tu:<file>#name` for `static`) | `g_handler` | F03, F04, F34, F35, X02 |
| `array` | `<base-slot>[*]` (all elements merged) | `table[*]`, `regs[*].fn` | F05, F06, F07, F33, X01 |
| `record` | `record:<canonical record type>.<field path>` | `record:struct ops.read` | F15, F16, F30, X03, X08 |
| `union` | `record:<union type>.<member>`, with all fptr-typed members of one union merged | `record:union action.fn` | F25 |
| `return` | `return:<fn lookup key>` | `return:pick` | F11, F17, X04 |
| `outparam` | `out:<fn lookup key>.$k.*` | `out:get.$0.*` | F12 |
| `param` | `param:<fn>.$k` (symbolic; existing `$k`) | `param:apply.$0` | F31, F04 setter |
| `vararg` | `vararg:<fn>.$...` | `call_with` | F28 |

> **Round 2 (2026-11-25):** the record key rule below is superseded by **D7′** ([03-decisions.md](03-decisions.md)). The key is the *outermost* record visible in the access path, and cast reads union prefix-compatible slots. Evidence: F37 and F42.

**Record slots are object-insensitive** (D7). `o->vt->read` and `p->vt->read` share `record:struct ops.read`. This is the C analogue of a C++ virtual slot: one may-set per (record type, field). Local struct objects still get the existing per-base field state (`functionPointerFieldTargetSets`) as an L0 overlay, so F25/F17-style local precision is not lost.

### 3.2 Target sets

See [08-cfg-fptr-resolution.md §3.1](08-cfg-fptr-resolution.md#31-lattice) for the full D31 CFG lattice (`⊥`, `FunctionDecl`, `Param($k)`, `Ret(callsite)`, `Slot(key)`, `undef`, `null`, `⊤(reason)`). Key invariants:

- Target sets are deterministically ordered by `(qualifiedName, file, line, column)` (**D21**), capped by `--fptr-cfg-max-targets` (default **64**).
- `undef` and `null` are guarded UB paths (never targets, never the join identity `⊥`, never diluted into `⊤`).
- A slot becomes `⊤(escaped)` when its address escapes to code that is not analyzed (e.g., `&g_handler` passed to an external function or file-scope `&g` initializer).

## 4. Resolution at an indirect call site

`resolveIndirectCallee(const Expr *callee)` replaces the ad hoc combination of `resolveFunctionValue` (`:25422`) and `resolveFunctionValueSet` (`:25456`) at call sites. The existing helpers become the L0 step.

```mermaid
flowchart TD
  A["indirect call cb(args)<br/>callee expression E"] --> N["normalize E<br/>strip parens, fn-type casts (record mismatch → F14),<br/>(handler_t)voidptr → follow void* binding (F13)"]
  N --> L0{"L0: flow-sensitive state<br/>DeclRef / &f / ?: (F08) /<br/>local struct field / union member"}
  L0 -- "known set" --> RF["refine with dominating guards<br/>cb == f  → {f}   (F29)<br/>cb != 0  → drop null (F02)"]
  L0 -- "no local info" --> SK["compute slot key of E<br/>global / tbl[i] / o->vt->m / call() / *out / va_arg"]
  SK --> L1{"L1: slot solution<br/>(TU pre-pass, or project index<br/>during import rounds)"}
  L1 -- "set" --> RF
  L1 -- "Param($k)" --> PAR["parametric:<br/>keep $k.$i symbolic,<br/>specialize at callers (existing)"]
  L1 -- "⊥ / ⊤" --> LIB{"LIB: value produced by<br/>dlsym/GetProcAddress/...?"}
  LIB -- yes --> EXT["external-unknown<br/>category ExternalUnknown (D6)"]
  LIB -- no --> L2{"L2 enabled? (--fptr-signature-fallback)<br/>address-taken fns with<br/>compatible signature, ≤ 8"}
  L2 -- "candidates" --> SIG["signature set<br/>(layer L2, low confidence)"]
  L2 -- "off / too many" --> UNR["unresolved<br/>(today's behavior)"]
  RF --> G["attach selection guards (D8)<br/>compose each target's summaries"]
  SIG --> G
```

### 4.1 Multi-target sets

Superseded. The D8 guard policy is replaced by **dispatch correlation (D30)**; see [08 §6](08-cfg-fptr-resolution.md#6-what-a-target-set-means-for-cast-history-dispatch-correlation-d30).

### 4.2 Resolution facet (schema v11)

Every subject in paper facts (`schemas/cast-paper-facts.schema.json`, `schemaVersion: 11`) carries `indirectCallResolution`:

```json
"indirectCallResolution": {
  "state": "none | exact | parametric | set | external-modeled | signature | external-unknown | unresolved",
  "layer": "L0 | L1 | L2 | LIB | -",
  "signatureMismatch": false,
  "ubKind": "none | param-type-incompatible | signature-incompatible",
  "dispatchCorrelation": "none | single-view | object-correlated | unrelated",
  "fixpoint": "quiescent | capped",
  "indirectCallUndef": "none | may | must",
  "indirectCallUndefKind": "none | undef | null | null,undef",
  "sites": [
    {"callee": "table[op & 1]", "state": "set", "layer": "L1",
     "targets": ["use_int", "use_int_neg"],
     "targetGuards": [{"name": "use_int", "guarded": true, "guards": ["(op == 0)"]}],
     "guarded": true,
     "indirectHistoryComposition": "full", "parametricClosure": null,
     "signatureMismatch": false, "ubKind": "none",
     "dispatchCorrelation": "unrelated",
     "undefMode": "none", "undefKind": "none",
     "span": {"file": "...", "line": 23, "column": 10}}
  ]
}
```

- `none`: the subject never reaches an indirect call.
- Subject-level `state` is the *weakest* site state, using this order (**D12**): `unresolved < external-unknown < signature < external-modeled < set < parametric = exact`. On a tie, `parametric` is reported. A `parametric` site carries `parametricClosure: closed | open` (`closed` when every caller in scope passes a resolvable function; M1–M7 TU-wide, M8 project-wide). `layer` is the highest layer needed. Fixture marker form: `resolution=<state>@<layer>`.
- `indirectHistoryComposition` (`full | partial | none`) reports whether targets' summaries were actually transferred; `validate_paper_facts.py` warns on `callbackMediation=Resolved*` paired with `none`.
- `targetGuards` carries deterministic per-target guard metadata (`D32`); `ubKind` is signature-only (`D29`); `indirectCallUndef` / `indirectCallUndefKind` report `undef`/`null` call paths (`D31`).
- The 7 primary categories are **not changed** (**D1**); all four `scripts/aggregate_*.py` consumers accept schema v10/v11.

## 5. Data flow of pointers through indirect calls

```mermaid
flowchart LR
  subgraph Caller
    ctx["ctx : void*"]
    q["q = cb(ctx) : int*"]
    reg["add(use_int, x)"]
  end
  subgraph "Target t ∈ T(cb)"
    p["param p"]
    r["return"]
  end
  ctx -- "① forward: compose t.params[i] summary<br/>+ pointer uses, guard g_t" --> p
  r -- "② backward: t.ret summary;<br/>mayAliasParam → return-alias continuation (F24)" --> q
  reg -- "③ callback–context binding:<br/>add.$1 := $0.$0 (F18–F20)" --> p
```

1. **Forward (arguments).** For each target `t` with guard `g_t`, compose `t.params[i].obsSummary` and t's pointer-use records onto actual `i`. This is today's C3c path (`applyImportedFunctionPointerTargetSummary`, `:5198`) generalized to every resolved set. Provenance `originKind` becomes `fptr-L0|fptr-L1|fptr-L2|fptr-LIB`.
2. **Backward (returns, out-params).** Compose `t.ret`. If `t.ret.mayAliasParam`, run the *same* return-alias continuation that direct calls use, which fixes F24. If `t` writes through `$k`, apply its out-parameter effects.
3. **Callback–context binding (CCB, D9).** A producer function stores `$a` (fptr) and `$b` (data) into the **same instance** (`regs[n].fn = fn; regs[n].arg = arg;`, or initializer `{fn, ctx}`). A consumer elsewhere calls `X.fn(X.arg)` on the same record type. Together they give the producer the derived higher-order summary `add.$b := $a.$k`. From then on `add(use_int, x)` specializes exactly like `ho(idv, pv)` does today, and **per registration site**, so pairs never cross (F19, X06). If "same instance" cannot be shown syntactically, no binding is derived. The consumer side then falls back to the record slots' cross product (sound but imprecise), and the facet records `binding=weak`.
4. **Library callbacks (LIB, D5).** A curated table describes which argument of a library function is invoked with which data argument (§7). Each row produces a CCB edge at the call. qsort-like rows use an **element-address** relation: the comparator's view is attached to `base` through a pointer-arithmetic step (`base => ⟦+i·size⟧ => const int*`). This reuses the existing `PointerArithmetic` attach path, so the result is F22's `const_int*`.

## 6. Control flow for fptr state (D4)

The engine has no CFG today ([07](07-existing-engine.md)). Fptr control flow (loops > conditions > goto, early exits, recursion) is handled by the **CFG solver** in [08-cfg-fptr-resolution.md](08-cfg-fptr-resolution.md) (D24). The earlier AST plan (switch join, loop prescan, seams S2–S5) is retired; it is kept in git history and summarised in [05 §3](05-plan-review.md).

## 7. Library callback model (LIB, D5)

Data lives in `include/CastHistory/LibraryCallbackModels.def` (X-macro), so adding a row needs no code change:

```c
//          callee           fnArg dataArg  targetParams      relation   kind
LIB_CALLBACK(pthread_create,  2,    3,      LIB_PARAMS(0),    direct,    thread)
LIB_CALLBACK(thrd_create,     1,    2,      LIB_PARAMS(0),    direct,    thread)
LIB_CALLBACK(qsort,           3,    0,      LIB_PARAMS(0, 1), element,   compare)
LIB_CALLBACK(qsort_r,         3,    0,      LIB_PARAMS(0, 1), element,   compare)  // + data #4 -> param 2 (glibc)
LIB_CALLBACK(bsearch,         4,    1,      LIB_PARAMS(1),    element,   compare)  // key #0 -> param 0
LIB_CALLBACK(on_exit,         0,    1,      LIB_PARAMS(1),    direct,    exit)
LIB_CALLBACK(dl_iterate_phdr, 0,    1,      LIB_PARAMS(2),    direct,    iterate)
LIB_NO_DATA (atexit, 0)   LIB_NO_DATA (signal, 1)   LIB_NO_DATA (pthread_once, 1)
LIB_FPTR_SOURCE(dlsym)    LIB_FPTR_SOURCE(dlvsym)   LIB_FPTR_SOURCE(GetProcAddress)
```

- A row matches by callee name **only when the callee has no definition in the project**. A project that defines its own `qsort` keeps using its own body; `examples/qsort.c` is the regression guard.
- `LIB_NO_DATA` rows let the callback count as `external-modeled` instead of `unresolved` (N1).
- `LIB_FPTR_SOURCE` marks values as `⊤(external)`. `dlsym(lib, "name")` with a literal that matches a project function is recorded as a `nameHint` candidate. It is never composed (D6, X10).

## 8. Cross-TU (X01–X13)

```mermaid
sequenceDiagram
  participant A as a.c (C1)
  participant B as b.c (C1)
  participant I as build_summary_index.py
  participant A2 as a.c (import round)
  A->>I: fptrFacts: reads slot global:table[*] at run();<br/>indirect site with arg ctx
  B->>I: fptrFacts: slot global:table[*] ⊇ {use_int, use_int_neg}<br/>+ param summaries of targets
  Note over I: merge slots by key (extern by name,<br/>static by tu-qualified key, record by type key)<br/>solve param-source constraints:<br/>slot ⊇ setter.$0, setter(use_int) ⇒ slot ⊇ {use_int}
  I->>A2: fptrSlotSolution + target summaries
  A2->>A2: resolveIndirectCallee → L1 hit;<br/>compose use_int / use_int_neg onto ctx
```

New compact-summary section (`cast-history-tu-link-summary`, additive):

```json
"fptrFacts": {
  "slots": [{"slot": "global:table[*]", "targets": [{"lookupKey": "...", "isStatic": false}],
             "paramSources": [{"function": "set_handler", "paramIndex": 0}],
             "escaped": false}],
  "returnTargets": [{"function": "pick", "targets": [...], "paramSources": []}],
  "outParamTargets": [{"function": "get", "paramIndex": 0, "targets": [...]}],
  "callbackBindings": [{"function": "add", "fnParam": 0, "dataParam": 1, "targetParam": 0,
                        "strength": "same-instance"}],
  "addressTakenFunctions": [{"lookupKey": "...", "signatureKey": "fn:(ptr:void)->int"}]
}
```

- **Index merge + C++ solve (`D27`, Proposed).** `build_summary_index.py` merges `fptrFacts` by key only (no Python solver). The C++ import rounds load imported `fptrFacts` and solve `slot ⊇ param:f.$k` and return/out-param summaries with the existing caps and termination reporting.
- **Statics (X04).** Targets carry the TU-qualified lookup key that the index already uses for static functions (see `p04_static_same_name`).
- **Rounds.** `SUMMARY_IMPORT_ROUNDS` defaults to **1** in `run_all_multitu_projects.sh` (insufficient for forwarding chains); the fptr checker uses 2, and `run_scc_param_fixpoint.py` gains an fptr summary fingerprint in M8.

## 9. Soundness, precision, cost

| Concern | Handling |
|---|---|
| Strong update deletes reachable targets (F09, F10, F35, F36, F50, F51) | CFG worklist solver + back-edge guard reset + L1 slots for globals |
| Escaped slots | `⊤(escaped)` → `unresolved` with a reason; never a silent shrink |
| Object-insensitive record slots over-merge | the layer tag shows it; target cap; L0 per-object overlay where available |
| L2 signature noise | off by default, capped at 8, always tagged `L2`, reported separately in aggregates |
| Pair crossing (F19) | CCB composes per registration site; weak bindings are reported |
| Order dependence (F34) | `FptrCFGSolver::prepareTU` runs before function solving and AST traversal |
| Cost | CFG pre-pass is O(blocks × cap); sets bounded by `--fptr-cfg-max-targets`; no AST body re-traversal |

## 10. Seams & code placement

All new fptr solver/facet code lives in `include/CastHistory/FptrResolution.h` (and `LibraryCallbackModels.def` in M7). Edits to `CastHistoryVisitor.h` and `src/main.cpp` are strictly confined to the four active seams (**S1**, **S6**, **S8**, **S9**) defined in [06-backbone-contract.md](06-backbone-contract.md) (**D17**).
