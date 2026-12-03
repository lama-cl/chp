#!/usr/bin/env python3
"""Smoke-test the r2 code-review soundness fixes (m2.reviewb F1-F9).

Each probe reproduces one finding.  Before the fix every probe below reported
an unsound `exact` answer, a false `must`, or an unguarded ternary.  Probes are
written to a temporary directory, so no @baseline/@expected pin is touched.
Set CAST_HISTORY_TOOL to override the tool path.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
tool = Path(os.environ.get("CAST_HISTORY_TOOL", root / "build" / "cast-history-tool"))
failures: list[str] = []

HEAD = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
"""

PROBES: dict[str, str] = {
    # F1: the initializer target survives a later write.
    "init": """static handler_t g = use_int;
void set(void) { g = use_dbl; }
int run(void *ctx) { return g(ctx); }""",
    # F1: a ternary RHS is decomposed, not dropped into a false `must null`.
    "ternary-rhs": """static handler_t g;
void set(int c) { g = c ? use_int : use_dbl; }
int run(void *ctx) { return g(ctx); }""",
    # F1: a copy from another carrier is Top for the slot.
    "copy-rhs": """static handler_t g;
void set(handler_t h) { g = h; }
int run(void *ctx) { return g(ctx); }""",
    # F2: a conditional callee write is a weak update.
    "maybe-write": """static handler_t g;
static void maybe_set(int c) { if (c) g = use_dbl; }
int run(int c, void *ctx) { g = use_int; maybe_set(c); return g(ctx); }""",
    # F2: summaries are transitive.
    "nested-write": """static handler_t g;
static void inner(void) { g = use_dbl; }
static void outer(int c) { if (c) inner(); }
int run(int c, void *ctx) { g = use_int; outer(c); return g(ctx); }""",
    # F2 control: an unconditional callee write is still a strong update (F62).
    "must-write": """static handler_t g;
static void reconfigure(void) { g = use_dbl; }
int run(void *ctx) { g = use_int; reconfigure(); return g(ctx); }""",
    # F3 / C12: a block-scope static keeps values across calls; a second call
    # after local reassignment sees the strong update while the first call still
    # sees both initializer and reassigned targets across calls.
    "local-static": """int run(void *ctx, void *ctx2) {
  static handler_t h = use_int;
  int r = h(ctx);
  h = use_dbl;
  return r + h(ctx2);
}""",
    # F4: extern without a definition here is open, never `must null`.
    "extern": """extern handler_t g;
void set(void) { g = use_int; }
int run(void *ctx) { return g(ctx); }""",
    # F4 control: extern then defined in this TU is one canonical slot (F34).
    "extern-defined": """extern handler_t g;
int run(void *ctx) { return g(ctx); }
handler_t g = use_int;""",
    # F5: a Top element makes the site unresolved and the category not mono.
    "top-partial": """extern handler_t tab[2];
int run(int c, int i, void *ctx) {
  handler_t h = use_int;
  if (c) h = tab[i];
  return h(ctx);
}""",
    # F6: address taken through a pointer variable escapes.
    "escape-ptr": """void init(handler_t *pp);
int run(void *ctx) {
  handler_t h = use_int;
  handler_t *pp = &h;
  init(pp);
  return h(ctx);
}""",
    # F6: a store through the pointer kills the local.
    "escape-store": """int run(int c, void *ctx) {
  handler_t h = use_int;
  handler_t *pp = &h;
  if (c) *pp = use_dbl;
  return h(ctx);
}""",
    # F6: an address-taken global is Top.
    "global-addr": """static handler_t g = use_int;
void reg(handler_t *slot);
void setup(void) { reg(&g); }
int run(void *ctx) { return g(ctx); }""",
    # F7: undef on the zero-trip path only is `may`, not `must`.
    "loop-undef": """int run(int k, void *ctx) {
  handler_t h;
  while (k-- > 0) h = use_int;
  return h(ctx);
}""",
    # F7 control: only null reaches the call, so `must` stays.
    "null-must": """int run(void *ctx) { handler_t h = 0; return h(ctx); }""",
    # F9: a cast ternary and a ternary callee keep their arm guards.
    "ternary-cast": """int run(int c, void *ctx) {
  handler_t h = (handler_t)(c ? use_int : use_dbl);
  return h(ctx);
}""",
    "ternary-callee": """int run(int c, void *ctx) { return (c ? use_int : use_dbl)(ctx); }""",
    # Iteration 2: `NULL` and `(handler_t)0` are null, not Top.
    "null-macro": """static handler_t g = (void *)0;
void set(void) { g = use_int; }
int run(void *ctx) { return g(ctx); }""",
    "null-cast": """static handler_t g;
static void r(int c) { g = use_dbl; if (c) g = (handler_t)0; }
int run(int c, void *ctx) { g = use_int; r(c); return g(ctx); }""",
    # Iteration 2: `&g` in a file-scope initializer escapes g.
    "file-scope-addr": """static handler_t g = use_int;
static handler_t *pp = &g;
void set(void) { *pp = use_dbl; }
int run(void *ctx) { return g(ctx); }""",
    # Iteration 2: a store through a non-fn-ptr lvalue kills an escaped local.
    "void-store": """int run(void *ctx) {
  handler_t h = use_int;
  *(void **)&h = (void *)use_dbl;
  return h(ctx);
}""",
    # Iteration 2: a weak definition may be replaced at link time.
    "weak-callee": """static handler_t g;
__attribute__((weak)) void reconf(void) { g = use_dbl; }
int run(void *ctx) { g = use_int; reconf(); return g(ctx); }""",
    # Iteration 2: a carrier-free builtin keeps the callee's summary.
    "builtin-callee": """int printf(const char *, ...);
static handler_t g;
static void reconf(void) { g = use_dbl; printf("x"); }
int run(void *ctx) { g = use_int; reconf(); return g(ctx); }""",
    # F8: a widened [*] candidate merging into an absorbed [] target inside a
    # loop must not flip the flag and re-enqueue the join forever.
    "guard-loop": """int run(int n, int k, void *ctx) {
  handler_t cb = use_int;
  for (int i = 0; i < n; ++i) {
    switch (k + i) {
    case 0: cb = use_int; break;
    case 1: cb = use_int; break;
    case 2: cb = use_int; break;
    case 3: cb = use_int; break;
    case 4: cb = use_int; break;
    case 5: cb = use_int; break;
    case 6: cb = use_int; break;
    case 7: cb = use_int; break;
    case 8: cb = use_int; break;
    default: cb = use_int; break;
    }
  }
  return cb(ctx);
}""",
    # B1: (*h)(ctx) must preserve partial-Top soundness identically to h(ctx).
    "top-partial-deref": """extern handler_t tab[2];
int run(int c, int i, void *ctx) {
  handler_t h = use_int;
  if (c) h = tab[i];
  return (*h)(ctx);
}""",
    # B4 / C2: != 0 and static-slot null guards clear null UB on true edge.
    "null-ne-local": """int run(int c, void *ctx) {
  handler_t h = 0;
  if (c) h = use_int;
  if (h != 0) return h(ctx);
  return 0;
}""",
    "null-slot-true": """static handler_t g = 0;
void set(void) { g = use_int; }
int run(void *ctx) {
  if (g) return g(ctx);
  return 0;
}""",
    "null-not-slot-early": """static handler_t g = 0;
void set(void) { g = use_int; }
int run(void *ctx) {
  if (!g) return 0;
  return g(ctx);
}""",
    # B4 / C13: false edge of null check synthesizes Null on Param/Slot.
    "null-false-param": """int run(handler_t cb, void *ctx) {
  if (cb) return 0;
  return cb(ctx);
}""",
    "null-false-extern": """extern handler_t g;
int run(void *ctx) {
  if (g) return 0;
  return g(ctx);
}""",
    "null-ne-false-param": """int run(handler_t cb, void *ctx) {
  if (cb != 0) return 0;
  return cb(ctx);
}""",
    # B6: cb == &f, canonical extern carrier, and Undef preservation on cb == f.
    "eq-addr-of": """int run(handler_t cb, void *ctx) {
  if (cb == &use_int) return cb(ctx);
  return 0;
}""",
    "eq-extern-canon": """extern handler_t eg;
int run(void *ctx) {
  if (eg == use_int) return eg(ctx);
  return 0;
}
handler_t eg = use_dbl;""",
    "eq-undef-preserve": """int run(void *ctx) {
  handler_t cb;
  if (cb == use_int) return cb(ctx);
  return 0;
}""",
    # B5 / C15: macro-expanded indirect call retains D31 callElements.
    "macro-undef-must": """#define INVOKE_FP(f, x) ((f)(x))
int run(void *ctx) {
  handler_t h;
  return INVOKE_FP(h, ctx);
}""",
}

# name -> (state, layer or None, sorted targets or None, undef, extra args)
EXPECT: dict[str, tuple[str, str | None, list[str] | None, str]] = {
    "init": ("set", "L1", ["use_dbl", "use_int"], "none"),
    "ternary-rhs": ("set", "L1", ["use_dbl", "use_int"], "may"),
    "copy-rhs": ("unresolved", None, None, "may"),
    "maybe-write": ("set", None, ["use_dbl", "use_int"], "none"),
    "nested-write": ("set", None, ["use_dbl", "use_int"], "none"),
    "must-write": ("exact", None, ["use_dbl"], "none"),
    "local-static": ("set", "L1", ["use_dbl", "use_int"], "none"),
    "extern": ("unresolved", None, None, "none"),
    "extern-defined": ("exact", "L1", ["use_int"], "none"),
    "top-partial": ("unresolved", None, None, "none"),
    "top-partial-deref": ("unresolved", None, None, "none"),
    "escape-ptr": ("unresolved", None, None, "none"),
    "escape-store": ("unresolved", None, None, "none"),
    "global-addr": ("unresolved", None, None, "none"),
    "loop-undef": ("exact", None, ["use_int"], "may"),
    "null-must": ("unresolved", None, None, "must"),
    "ternary-cast": ("set", None, ["use_dbl", "use_int"], "none"),
    "ternary-callee": ("set", None, ["use_dbl", "use_int"], "none"),
    "guard-loop": ("exact", None, ["use_int"], "none"),
    "null-macro": ("exact", "L1", ["use_int"], "may"),
    "null-cast": ("exact", None, ["use_dbl"], "may"),
    "file-scope-addr": ("unresolved", None, None, "none"),
    "void-store": ("unresolved", None, None, "none"),
    "weak-callee": ("unresolved", None, None, "none"),
    "builtin-callee": ("exact", None, ["use_dbl"], "none"),
    "null-ne-local": ("exact", "L0", ["use_int"], "none"),
    "null-slot-true": ("exact", "L1", ["use_int"], "none"),
    "null-not-slot-early": ("exact", "L1", ["use_int"], "none"),
    "null-false-param": ("parametric", "L0", [], "may"),
    "null-false-extern": ("unresolved", None, [], "may"),
    "null-ne-false-param": ("parametric", "L0", [], "may"),
    "eq-addr-of": ("exact", "L0", ["use_int"], "none"),
    "eq-extern-canon": ("exact", "L0", ["use_int"], "none"),
    "eq-undef-preserve": ("exact", "L0", ["use_int"], "may"),
    "macro-undef-must": ("unresolved", None, [], "must"),
}

UNRESOLVED_NOT_MONO = {"top-partial", "top-partial-deref", "escape-ptr",
                       "escape-store", "extern", "global-addr", "copy-rhs",
                       "file-scope-addr", "void-store", "weak-callee"}
GUARDED = {"ternary-cast", "ternary-callee"}


def check(cond: bool, message: str) -> None:
    if not cond:
        failures.append(message)


def run(source: Path, out: Path, *extra: str) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ)
    env.pop("C_INCLUDE_PATH", None)
    env.pop("CPLUS_INCLUDE_PATH", None)
    return subprocess.run(
        [str(tool), str(source), f"--paper-facts-json={out}", *extra,
         "--", "-std=gnu17"],
        capture_output=True, text=True, env=env)


def subject(doc: dict, entity: str) -> dict:
    for s in doc.get("subjects", []):
        if s.get("entity") == entity and s.get("indirectCallResolution", {}).get("sites"):
            return s
    return {}


with tempfile.TemporaryDirectory(prefix="fptr-r2-review-") as tmp:
    td = Path(tmp)
    for name, body in PROBES.items():
        src = td / f"{name}.c"
        src.write_text(HEAD + body + "\n", encoding="utf-8")
        out = td / f"{name}.json"
        extra = ("--fptr-cfg-max-guard-alternatives=8",) if name == "guard-loop" else ()
        r = run(src, out, *extra)
        check(r.returncode == 0, f"{name}: tool failed: {r.stderr[-400:]}")
        if not out.exists():
            continue
        doc = json.loads(out.read_text(encoding="utf-8"))
        s = subject(doc, "run::ctx")
        f = s.get("indirectCallResolution", {})
        site = (f.get("sites") or [{}])[0]
        state, layer, targets, undef = EXPECT[name]
        check(f.get("state") == state, f"{name}: state={f.get('state')} want {state}")
        if layer:
            check(f.get("layer") == layer, f"{name}: layer={f.get('layer')} want {layer}")
        if targets is not None:
            got = sorted(site.get("targets", []))
            check(got == targets, f"{name}: targets={got} want {targets}")
        check(f.get("indirectCallUndef") == undef,
              f"{name}: indirectCallUndef={f.get('indirectCallUndef')} want {undef}")
        check(f.get("fixpoint") == "quiescent", f"{name}: fixpoint={f.get('fixpoint')}")
        if name in UNRESOLVED_NOT_MONO:
            check(not str(s.get("primaryCategory", "")).startswith("Monomorphic"),
                  f"{name}: unresolved site must not be Monomorphic "
                  f"({s.get('primaryCategory')})")
        if name in GUARDED:
            check(s.get("history", {}).get("guarded") is True,
                  f"{name}: ternary arms must stay guarded")
        if name == "guard-loop":
            check("[[*]]" not in r.stdout,
                  "guard-loop: absorbed [] target must not render [*]")
        if name == "local-static":
            s2 = subject(doc, "run::ctx2")
            f2 = s2.get("indirectCallResolution", {})
            site2 = (f2.get("sites") or [{}])[0]
            check(f2.get("state") == "exact" and f2.get("layer") == "L0",
                  f"local-static: second call state/layer={f2.get('state')}@{f2.get('layer')} want exact@L0")
            check(sorted(site2.get("targets", [])) == ["use_dbl"],
                  f"local-static: second call targets={site2.get('targets')} want ['use_dbl']")

if failures:
    for failure in failures:
        print(f"FAIL: {failure}", file=sys.stderr)
    sys.exit(1)
print("fptr r2 review soundness smoke: ok")
