#!/usr/bin/env python3
"""Smoke-test the M2a/M2b review fixes.

Probes are written to a temporary directory so no @baseline/@expected pin is
claimed or changed.  Set CAST_HISTORY_TOOL to override the tool path.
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


def facet(subjects: list[dict], entity: str) -> dict:
    for s in subjects:
        if s.get("entity") == entity and s.get("indirectCallResolution", {}).get("sites"):
            return s["indirectCallResolution"]
    return {}


def sites(doc: dict, entity: str) -> list[dict]:
    return facet(doc.get("subjects", []), entity).get("sites", [])


CAP = r"""
typedef int (*handler_t)(void *);
static int h0(void *p) { int *q = p; return *q; }
static int h1(void *p) { int *q = p; return *q; }
static int h2(void *p) { int *q = p; return *q; }
static int h3(void *p) { int *q = p; return *q; }
static int h4(void *p) { int *q = p; return *q; }
static int h5(void *p) { int *q = p; return *q; }
static int h6(void *p) { int *q = p; return *q; }
static int h7(void *p) { int *q = p; return *q; }
static int h8(void *p) { int *q = p; return *q; }
int run(int k, void *ctx) {
  handler_t cb = h0;
  switch (k) {
  case 0: cb = h0; break;
  case 1: cb = h1; break;
  case 2: cb = h2; break;
  case 3: cb = h3; break;
  case 4: cb = h4; break;
  case 5: cb = h5; break;
  case 6: cb = h6; break;
  case 7: cb = h7; break;
  default: cb = h8; break;
  }
  return cb(ctx);
}
"""

PARTIAL = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static handler_t pick(void);

int addr_of(int c, void *ctx) {
  handler_t cb = c ? &use_int : use_dbl;
  return cb(ctx);
}
int deref_ptr(int c, void *ctx) {
  handler_t cb = use_int;
  handler_t *pp = &cb;
  if (c) cb = *pp; else cb = use_dbl;
  return cb(ctx);
}
int call_returned(int c, void *ctx) {
  handler_t cb = c ? pick() : use_dbl;
  return cb(ctx);
}
"""

MIXED = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int consume(int x) { return x; }
int run(int n, void *ctx) {
  handler_t cb = use_int;
  for (int i = 0; i < n; ++i) {
    consume(cb(ctx));
    if (i) cb = use_dbl;
  }
  return 0;
}
"""

SWITCH = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int only_default(int k, void *ctx) {
  handler_t cb = use_dbl;
  switch (k) { default: cb = use_int; }
  return cb(ctx);
}
int case_range(int k, void *ctx) {
  handler_t cb = use_dbl;
  switch (k) {
  case 2 ... 4: cb = use_int; break;
  default: cb = use_dbl; break;
  }
  return cb(ctx);
}
int default_fallthrough(int k, void *ctx) {
  handler_t cb = use_dbl;
  switch (k) {
  default: cb = use_int;
  case 0: return cb(ctx);
  }
  return 0;
}
"""

SWITCH_THREE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run(int k, void *ctx) {
  handler_t cb;
  switch (k) {
  case 0: cb = use_int; break;
  case 1: cb = use_dbl; break;
  default: cb = use_lng; break;
  }
  return cb(ctx);
}
"""

GUARD_BLOWUP = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
int run(int k, void *ctx) {
  handler_t cb = use_int;
  switch (k) {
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
  return cb(ctx);
}
"""

LOCAL_GUARD = r"""
typedef int (*handler_t)(void *);
static int guarded_leaf(void *p) {
  int *q = 0;
  if (p) q = p;
  return *q;
}
int run(void *ctx) {
  handler_t h = guarded_leaf;
  return h(ctx);
}
"""

SINGLE_VIEW = r"""
typedef int (*handler_t)(void *);
static int use_a(void *p) { int *q = p; return *q; }
static int use_b(void *p) { int *q = p; return *q + 1; }
int run(int a, void *ctx) {
  handler_t cb = a ? use_a : use_b;
  return cb(ctx);
}
"""

OBJECT_CORRELATED = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(void *ctx) {
  handler_t cb = *(int *)ctx ? use_int : use_dbl;
  return cb(ctx);
}
"""

FN_CAST = r"""
typedef int (*h)(void *);
typedef int (*h2)(long *);
static int use_long(long *p) { return (int)*p; }
int run(void *ctx, long *lp) {
  h cb; cb = (h)use_long;      /* assignment + incompatible site */
  h2 cd = (h2)use_long;        /* compatible site, same target */
  return cb(ctx) + cd(lp);
}
int via_addr(void *ctx) { h cb = (h)&use_long; return cb(ctx); }
int via_deref(void *ctx) { h cb = (h)use_long; return (*cb)(ctx); }
"""

F36_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run(int a, int b, void *ctx) {
  handler_t cb = 0;
  if (a) cb = use_int; else cb = use_dbl;
  if (b) cb = use_lng;
  return cb(ctx);
}
"""

C14_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
int run(int a, void *ctx) {
  handler_t cb;
  if (a) cb = use_int; else cb = use_int;
  return cb(ctx);
}
"""

D1_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run(int a, int b, void *ctx) {
  handler_t cb = use_int;
  if (a) cb = use_int; else cb = use_int;
  if (b) cb = use_lng;
  return cb(ctx);
}
"""

F08_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int c, void *ctx) {
  handler_t cb = c ? use_int : use_dbl;
  return cb(ctx);
}
"""

D2_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int g, int c, void *ctx) {
  handler_t cb = use_int;
  if (g)
    cb = c ? use_int : use_dbl;
  return cb(ctx);
}
"""

D3_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run(int c, int d, void *ctx) {
  handler_t cb = c ? (d ? use_int : use_dbl) : use_lng;
  return cb(ctx);
}
"""

D4_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run(int a, int b, int c, void *ctx) {
  handler_t cb;
  if (a) cb = use_int; else cb = use_int;
  if (b)
    cb = c ? use_dbl : use_lng;
  return cb(ctx);
}
"""

D5_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(handler_t h, void *ctx) {
  handler_t cb = h ?: use_dbl;
  return cb(ctx);
}
"""

GUARDED_TERNARY_NULL = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run_null_fallback(int g, int c, void *ctx) {
  handler_t cb = 0;
  if (g) cb = c ? use_int : use_dbl;
  return cb(ctx);
}
int run_ternary_null_check(int g, int c, void *ctx) {
  handler_t cb = 0;
  if (g) cb = c ? use_int : use_dbl;
  return cb ? cb(ctx) : 0;
}
"""

D6_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int n, int c, void *ctx) {
  handler_t cb = use_int;
  int r = 0;
  for (int i = 0; i < n; ++i) {
    if (c) cb = use_int; else cb = use_dbl;
    r += cb(ctx);
  }
  return r;
}
"""

D7_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
int run(int a, int b, void *ctx) {
  handler_t cb = use_int;
  if (a) cb = use_int; else cb = use_int;
  if (b) cb = 0;
  return cb(ctx);
}
"""

D8_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int g, int c, void *ctx) {
  if (g)
    return (c ? use_int : use_dbl)(ctx);
  return 0;
}
"""

D9_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int c, void *ctx) {
  handler_t cb;
  if (c) cb = use_int; else cb = use_dbl;
  handler_t cb2 = c ? cb : use_dbl;
  return cb2(ctx);
}
"""

D10_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run(int a, int g, void *ctx) {
  handler_t cb;
  if (a) cb = use_int; else cb = use_dbl;
  handler_t cb2 = use_lng;
  if (g) cb2 = cb;
  return cb2(ctx);
}
"""

MACRO_CALL = r"""
typedef int (*handler_t)(void *);
#define CALL_FPTR(h, x) ((h)(x))
int run(void *ctx) {
  handler_t h;
  return CALL_FPTR(h, ctx);
}
"""

DEREF_PARITY = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run_deref(int c, void *ctx) {
  handler_t cb = use_int;
  if (c) cb = use_dbl;
  return (*cb)(ctx);
}
"""

F65_F66_SHAPE = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int bad_arity(void *p, int n) { int *q = p; return *q + n; }
int run_one_arm_ub(int c, void *ctx) {
  handler_t h = (handler_t)bad_arity;
  if (c) h = use_int;
  return h(ctx);
}
int run_kr_ok(void *ctx) {
  int (*fp)() = use_int;
  return fp(ctx);
}
"""

PER_FUNCTION = r"""
typedef int (*handler_t)(void *);
static int h0(void *p) { int *q = p; return *q; }
static int h1(void *p) { int *q = p; return *q; }
static int h2(void *p) { int *q = p; return *q; }
static int h3(void *p) { int *q = p; return *q; }
static int h4(void *p) { int *q = p; return *q; }
static int h5(void *p) { int *q = p; return *q; }
static int h6(void *p) { int *q = p; return *q; }
static int h7(void *p) { int *q = p; return *q; }
static int h8(void *p) { int *q = p; return *q; }
// Item 6: the prototype is a different Decl node from the definition.  A cap
// recorded on the definition must still be reported on the definition subject.
int capped(int k, void *ctx);
int capped(int k, void *ctx) {
  handler_t cb = h0;
  switch (k) {
  case 0: cb = h0; break;
  case 1: cb = h1; break;
  case 2: cb = h2; break;
  case 3: cb = h3; break;
  case 4: cb = h4; break;
  case 5: cb = h5; break;
  case 6: cb = h6; break;
  case 7: cb = h7; break;
  default: cb = h8; break;
  }
  return cb(ctx);
}
static int normal_target(void *p) { int *q = p; return *q; }
int normal(void *ctx) {
  handler_t cb = normal_target;
  return cb(ctx);
}
"""

M2C_GOTO_RETRY = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int r, void *x) {
  handler_t cb = use_int;
  int rc;
again:
  rc = cb(x);
  if (r-- > 0) {
    cb = use_dbl;
    goto again;
  }
  return rc;
}
"""

M2C_LOOP_SWITCH = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run(int s, void *x) {
  handler_t cb = use_int;
  for (;;) {
    switch (s) {
    case 0:
      cb = use_dbl;
      s = 1;
      continue;
    case 1:
      if (cb(x) > 0)
        return 1;
      s = 2;
      break;
    default:
      return 0;
    }
  }
}
"""

M2C_SHORT_CIRCUIT = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
int run_and(int a, int b, void *x) {
  handler_t cb = use_int;
  if (a && b) cb = use_dbl;
  return cb(x);
}
int run_or(int a, int b, void *x) {
  handler_t cb = use_int;
  if (a || b) cb = use_dbl;
  return cb(x);
}
int run_combo(int a, int b, int c, void *x) {
  handler_t cb = use_int;
  if ((a || b) && c) cb = use_dbl;
  return cb(x);
}
int run_null_and(int flag, int set, void *x) {
  handler_t cb = 0;
  if (set) cb = use_int;
  if (cb && flag) return cb(x);
  return 0;
}
int run_null_rhs_call(int set, void *x) {
  handler_t cb = 0;
  if (set) cb = use_int;
  return (cb && cb(x)) ? 1 : 0;
}
int run_null_or_call(int set, void *x) {
  handler_t cb = 0;
  if (set) cb = use_int;
  return (!cb || cb(x)) ? 1 : 0;
}
int run_eq_and(int flag, handler_t cb, void *x) {
  if (cb == use_int && flag) return cb(x);
  return 0;
}
"""

M2C_GOTO_CLEANUP_AND_COMBO = r"""
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }
int run_cleanup(int err, void *x) {
  handler_t cb = use_int;
  if (err) {
    cb = use_dbl;
    goto out;
  }
  err = 1;
out:
  return cb(x);
}
int run_irreducible(int entry, int n, void *x) {
  handler_t cb = use_int;
  if (entry)
    goto mid;
loop:
  cb = use_dbl;
mid:
  if (n-- > 0) {
    (void)cb(x);
    goto loop;
  }
  return 0;
}
int run_switch_ternary(int k, int c, void *x) {
  handler_t cb = use_int;
  switch (k) {
  case 0: cb = c ? use_dbl : use_lng; break;
  default: cb = use_int; break;
  }
  return cb(x);
}
int run_computed_goto(int idx, void *x) {
  void *jt[2] = { &&L0, &&L1 };
  handler_t cb = use_int;
  goto *jt[idx & 1];
L0:
  cb = use_int;
  goto done;
L1:
  cb = use_dbl;
done:
  return cb(x);
}
"""

with tempfile.TemporaryDirectory(prefix="fptr-m2-review-") as tmp:
    td = Path(tmp)

    def probe(name: str, source: str, *extra: str) -> tuple[dict, str]:
        src = td / f"{name}.c"
        src.write_text(source, encoding="utf-8")
        out = td / f"{name}.cast-paper-facts.json"
        r = run(src, out, *extra)
        check(r.returncode == 0, f"{name}: tool failed: {r.stderr}")
        doc = json.loads(out.read_text(encoding="utf-8")) if out.exists() else {}
        check(doc.get("schemaVersion") == 11, f"{name}: schemaVersion != 11")
        validator = root / "scripts" / "validate_paper_facts.py"
        if out.exists() and validator.exists():
            venv = dict(os.environ)
            venv.pop("C_INCLUDE_PATH", None)
            venv.pop("CPLUS_INCLUDE_PATH", None)
            v = subprocess.run([sys.executable, str(validator), str(out)],
                               capture_output=True, text=True, env=venv)
            check(v.returncode == 0,
                  f"{name}: validate_paper_facts failed: {v.stdout}{v.stderr}")
        return doc, r.stdout

    # Item 1: no silent target loss; overflow reports capped and falls back.
    doc, _ = probe("cap-64", CAP)
    f = facet(doc.get("subjects", []), "run::ctx")
    check(f.get("fixpoint") == "quiescent", f"cap-64: fixpoint={f.get('fixpoint')}")
    check(len(f.get("sites", [{}])[0].get("targets", [])) == 9, "cap-64: expected 9 targets")

    doc, _ = probe("cap-8", CAP, "--fptr-cfg-max-targets=8")
    f = facet(doc.get("subjects", []), "run::ctx")
    check(f.get("fixpoint") == "capped", f"cap-8: fixpoint={f.get('fixpoint')}")
    check(f.get("layer") == "L0", f"cap-8: AST L0 fallback layer={f.get('layer')}")

    # Item 2/D31 item 4: an unsupported RHS is a per-carrier top element,
    # not a sticky cap.  It makes only that call unresolved and keeps the
    # fixpoint quiescent; a later strong update still clears it.
    doc, _ = probe("partial", PARTIAL)
    f = facet(doc.get("subjects", []), "addr_of::ctx")
    check(set(f.get("sites", [{}])[0].get("targets", [])) == {"use_int", "use_dbl"},
          "addr_of: &f plus direct target must survive")
    for entity in ("deref_ptr::ctx", "call_returned::ctx"):
        f = facet(doc.get("subjects", []), entity)
        check(f.get("state") == "unresolved",
              f"{entity}: unsupported RHS must leave the call unresolved")
        check(f.get("fixpoint") == "quiescent",
              f"{entity}: unsupported RHS must not be reported as capped")

    # Item 3: an unguarded alternative suppresses the guarded one.
    doc, text = probe("mixed-guard", MIXED)
    f = facet(doc.get("subjects", []), "run::ctx")
    check("[always] use_int" in text,
          "mixed-guard: unguarded alternative did not win over the guarded one")
    check(len(f.get("sites", [{}])[0].get("targets", [])) == 2,
          "mixed-guard: expected two resolution targets")

    # Item 4: default-only, case range and default fallthrough guards.
    doc, text = probe("switch-guards", SWITCH)
    check("only_default::ctx : void * => use_int" in text,
          "default-only switch must be unguarded")
    check("[(k >= 2 && k <= 4)] use_int" in text and
          "[(!(k >= 2 && k <= 4))] use_dbl" in text,
          "case range must cover both bounds and its negation")
    check("[(!(k == 0))] use_int" in text and
          "[(k == 0)] use_dbl" in text,
          "default fallthrough must preserve the origin guard")

    # Item 3: the third switch successor (index 2) must keep its case label.
    doc, text = probe("switch-three", SWITCH_THREE)
    f = facet(doc.get("subjects", []), "run::ctx")
    check(set(f.get("sites", [{}])[0].get("targets", [])) ==
          {"use_int", "use_dbl", "use_lng"},
          "switch-three: expected all three labelled targets")
    for label in ("[(k == 0)] use_int", "[(k == 1)] use_dbl",
                  "[(!(k == 1 || k == 0))] use_lng"):
        check(label in text, f"switch-three: missing guard {label}")

    # Item 5: guard overflow widens to [*] instead of truncating.  The
    # unguarded alternative must still win when it is present.
    doc, text = probe("guard-blowup", GUARD_BLOWUP,
                      "--fptr-cfg-max-guard-alternatives=8")
    f = facet(doc.get("subjects", []), "run::ctx")
    check("[[*]] use_int" in text,
          "guard-blowup: overflow must render a widened [*] guard")
    check(f.get("state") == "exact" and f.get("fixpoint") == "quiescent",
          "guard-blowup: widening must not become a target cap")
    doc, text = probe("guard-absorbed", MIXED,
                      "--fptr-cfg-max-guard-alternatives=8")
    check("[always] use_int" in text and "[[*]]" not in text,
          "guard-absorbed: unguarded alternative must not be widened away")

    # D1/C1/D2-D10: guard algebra, structural ternary/copy composition, and
    # truth-table partition oracle over per-target guard metadata (D8).
    def eval_guard_expr(expr: str, env: dict[str, bool]) -> bool:
        py = expr.replace("&&", " and ").replace("||", " or ").replace("!", " not ")
        return bool(eval(py, {"__builtins__": {}}, env))

    def check_partition(name: str, site: dict, atoms: tuple[str, ...],
                        reach_expr: str | None = None) -> None:
        tgs = site.get("targetGuards", [])
        check(bool(tgs), f"{name}: missing D8 targetGuards")
        if not tgs:
            return
        for mask in range(1 << len(atoms)):
            env = {a: bool((mask >> i) & 1) for i, a in enumerate(atoms)}
            reachable = True if reach_expr is None else eval_guard_expr(reach_expr, env)
            active = []
            for tg in tgs:
                if not tg.get("guarded"):
                    active.append(tg["name"])
                else:
                    gs = tg.get("guards", [])
                    if any(eval_guard_expr(g, env) for g in gs):
                        active.append(tg["name"])
            if reachable:
                check(len(active) == 1,
                      f"{name}: partition violated at {env}: active={active}")
            else:
                check(len(active) == 0,
                      f"{name}: unreachable assignment {env} activated {active}")

    doc, text = probe("f08-shape", F08_SHAPE)
    check("[(c)]" in text and "[(!(c))]" in text,
          "f08-shape: ternary arms must print [c] and [!(c)]")
    check_partition("f08-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("c",))

    doc, text = probe("f36-shape", F36_SHAPE)
    check("[(a) && (!(b))] use_int" in text,
          "f36-shape: use_int guard must be a && !(b)")
    check("[(!(a)) && (!(b))] use_dbl" in text,
          "f36-shape: use_dbl guard must be !(a) && !(b)")
    check("[(b)] use_lng" in text, "f36-shape: use_lng guard must be b")
    subject = next(s for s in doc.get("subjects", [])
                   if s.get("entity") == "run::ctx")
    check(subject.get("primaryCategory") == "GuardedActiveReinterpretation",
          "f36-shape: category must stay Guarded")
    check_partition("f36-shape", subject["indirectCallResolution"]["sites"][0], ("a", "b"))

    doc, text = probe("c14-shape", C14_SHAPE)
    check("[always] use_int" in text,
          "c14-shape: same target on both arms must print [always]")
    check_partition("c14-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("a",))

    doc, text = probe("d1-shape", D1_SHAPE)
    check("[(!(b))] use_int" in text,
          "d1-shape: surviving target must gain !(b) after a later if")
    check("[(b)] use_lng" in text, "d1-shape: new target must be guarded by b")
    check_partition("d1-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("a", "b"))

    doc, text = probe("d2-shape", D2_SHAPE)
    check("[(g) && (!(c))]" in text, "d2-shape: use_dbl must be guarded by g && !(c)")
    check_partition("d2-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("g", "c"))

    doc, text = probe("d3-shape", D3_SHAPE)
    for g in ("[(c) && (d)]", "[(c) && (!(d))]", "[(!(c))]"):
        check(g in text, f"d3-shape: missing guard {g}")
    check_partition("d3-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("c", "d"))

    doc, text = probe("d4-shape", D4_SHAPE)
    for g in ("[(!(b))]", "[(b) && (c)]", "[(b) && (!(c))]"):
        check(g in text, f"d4-shape: missing guard {g}")
    check_partition("d4-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("b", "c"))

    # D5 / F69: GNU binary conditional `h ?: use_dbl` with formal Param stays parametric@L0.
    doc, _ = probe("d5-shape", D5_SHAPE)
    f_d5 = facet(doc.get("subjects", []), "run::ctx")
    check(f_d5.get("state") == "parametric" and f_d5.get("layer") == "L0"
          and f_d5.get("fixpoint") == "quiescent"
          and f_d5.get("indirectCallUndef") == "none",
          f"d5-shape: unexpected facet {f_d5}")

    # Review C/C1-C14: guarded ternary with null fallback vs ternary null-check `cb ? cb(ctx) : 0`.
    doc, text = probe("guarded-ternary-null", GUARDED_TERNARY_NULL)
    f_gnf = facet(doc.get("subjects", []), "run_null_fallback::ctx")
    check(f_gnf.get("state") == "set" and f_gnf.get("layer") == "L0"
          and f_gnf.get("indirectCallUndef") == "may"
          and f_gnf.get("indirectCallUndefKind") == "null",
          f"guarded-ternary-null fallback: unexpected facet {f_gnf}")
    check_partition("guarded-ternary-null-fallback", f_gnf["sites"][0], ("g", "c"), reach_expr="g")
    f_gnc = facet(doc.get("subjects", []), "run_ternary_null_check::ctx")
    check(f_gnc.get("state") == "set" and f_gnc.get("layer") == "L0"
          and f_gnc.get("indirectCallUndef") == "none"
          and f_gnc.get("indirectCallUndefKind") == "none",
          f"guarded-ternary-null check: null must be refined away: {f_gnc}")
    for tg in f_gnc["sites"][0].get("targetGuards", []):
        check(tg.get("guarded") is True and any("(g)" in g and "(cb)" in g for g in tg.get("guards", [])),
              f"guarded-ternary-null check: missing enclosing g && cb guard in {tg}")

    doc, text = probe("d6-shape", D6_SHAPE)
    f = facet(doc.get("subjects", []), "run::ctx")
    check(f.get("fixpoint") == "quiescent", "d6-shape: loop fixpoint must be quiescent")
    check("i < n" not in text, "d6-shape: loop condition must not leak into target guards")
    check_partition("d6-shape", f["sites"][0], ("c",))

    doc, text = probe("d7-shape", D7_SHAPE)
    f = facet(doc.get("subjects", []), "run::ctx")
    check("[(!(b))]" in text, "d7-shape: surviving use_int must be guarded by !(b)")
    check(f.get("indirectCallUndef") == "may" and f.get("indirectCallUndefKind") == "null",
          f"d7-shape: expected may/null, got {f.get('indirectCallUndef')}/{f.get('indirectCallUndefKind')}")

    doc, text = probe("d8-shape", D8_SHAPE)
    check("[(g) && (c)]" in text and "[(g) && (!(c))]" in text,
          "d8-shape: ternary callee must inherit enclosing if guard")
    check_partition("d8-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("g", "c"), reach_expr="g")

    doc, text = probe("d9-shape", D9_SHAPE)
    f = facet(doc.get("subjects", []), "run::ctx")
    check(all(tg.get("guarded") is True for tg in f["sites"][0].get("targetGuards", [])),
          "d9-shape: neither target may become unguarded [always]")

    doc, text = probe("d10-shape", D10_SHAPE)
    for g in ("[(a) && (g)]", "[(!(a)) && (g)]", "[(!(g))]"):
        check(g in text, f"d10-shape: missing copy guard {g}")
    check_partition("d10-shape", facet(doc.get("subjects", []), "run::ctx")["sites"][0], ("a", "g"))

    # C15: macro-expanded indirect call retains D31 callElements.
    doc, _ = probe("macro-call", MACRO_CALL)
    f = facet(doc.get("subjects", []), "run::ctx")
    check(f.get("indirectCallUndef") == "must" and f.get("indirectCallUndefKind") == "undef",
          f"macro-call: expected must/undef, got {f.get('indirectCallUndef')}/{f.get('indirectCallUndefKind')}")

    # B1: (*cb)(x) normalizes identically to cb(x).
    doc, text = probe("deref-parity", DEREF_PARITY)
    f = facet(doc.get("subjects", []), "run_deref::ctx")
    check(f.get("state") == "set" and sorted(f["sites"][0].get("targets", [])) == ["use_dbl", "use_int"],
          f"deref-parity: unexpected facet {f}")
    check_partition("deref-parity", f["sites"][0], ("c",))

    # F65/F66: CFG-aware fn-type cast UB classification + K&R unprototyped call.
    doc, _ = probe("f65-f66", F65_F66_SHAPE)
    f65 = facet(doc.get("subjects", []), "run_one_arm_ub::ctx")
    check(f65.get("signatureMismatch") is True and f65.get("ubKind") == "signature-incompatible",
          f"f65: unexpected ubKind {f65}")
    f66 = facet(doc.get("subjects", []), "run_kr_ok::ctx")
    check(f66.get("signatureMismatch") is False and f66.get("ubKind") == "none",
          f"f66: unexpected ubKind {f66}")

    # Item 9: an unguarded same-TU fnptr transfer must not turn the callee
    # leaf's local guard into a route guard.  The expected values are the
    # pre-M2 output captured from a clean worktree at 65d984c3.
    doc, text = probe("local-guard", LOCAL_GUARD)
    f = facet(doc.get("subjects", []), "run::ctx")
    check(f.get("state") == "exact" and f.get("layer") == "L0",
          "local-guard: unguarded fnptr call must stay resolved at L0")
    check("[p] attach=int *" in text and "[p] deref" in text,
          "local-guard: callee leaf local guard must survive transfer")
    subject = next(s for s in doc.get("subjects", [])
                   if s.get("entity") == "run::ctx")
    check(subject.get("primaryCategory") == "MonomorphicActiveSpecialization",
          "local-guard: category changed from pre-M2 output")
    check(subject.get("history", {}).get("guarded") is True,
          "local-guard: guarded bit changed from pre-M2 output")

    # Item 5: D30 correlation is evidence-derived, not hard-coded.
    for name, source, expected in (
        ("single-view", SINGLE_VIEW, "single-view"),
        ("object-correlated", OBJECT_CORRELATED, "object-correlated"),
    ):
        doc, _ = probe(name, source)
        f = facet(doc.get("subjects", []), "run::ctx")
        check(f.get("dispatchCorrelation") == expected,
              f"{name}: dispatchCorrelation={f.get('dispatchCorrelation')}")
        site = (f.get("sites") or [{}])[0]
        check(site.get("dispatchCorrelation") == expected,
              f"{name}: site dispatchCorrelation={site.get('dispatchCorrelation')}")

    # Item 6: D29 labels are keyed by call site, not by target name.
    doc, _ = probe("fn-cast", FN_CAST)
    for entity in ("run::ctx", "via_addr::ctx", "via_deref::ctx"):
        site_rows = sites(doc, entity)
        check(bool(site_rows), f"{entity}: no indirect call site")
        check(all(s.get("ubKind") == "param-type-incompatible" for s in site_rows),
              f"{entity}: expected param-type-incompatible at each site")
    check(all(s.get("ubKind") == "none" for s in sites(doc, "run::lp")),
          "run::lp: compatible site must not inherit the target label")

    # Item 7: fixpoint is reported per subject, not TU-wide.
    doc, _ = probe("per-function", PER_FUNCTION, "--fptr-cfg-max-targets=8")
    check(facet(doc.get("subjects", []), "capped::ctx").get("fixpoint") == "capped",
          "capped::ctx: expected fixpoint=capped")
    check(facet(doc.get("subjects", []), "normal::ctx").get("fixpoint") == "quiescent",
          "normal::ctx: unrelated function must stay quiescent")

    # M2c: goto, &&/|| short-circuit labels, and combined control flow.
    doc, _ = probe("m2c-goto-retry", M2C_GOTO_RETRY)
    subj = next(s for s in doc.get("subjects", []) if s.get("entity") == "run::x")
    f = subj.get("indirectCallResolution", {})
    check(subj.get("primaryCategory") == "UnguardedMultiTargetActiveReinterpretation",
          f"m2c-goto-retry: unexpected category {subj.get('primaryCategory')}")
    check(f.get("state") == "set" and f.get("layer") == "L0"
          and f.get("dispatchCorrelation") == "unrelated"
          and f.get("fixpoint") == "quiescent",
          f"m2c-goto-retry: unexpected facet {f}")
    check(all(tg.get("guarded") is False for tg in f["sites"][0].get("targetGuards", [])),
          f"m2c-goto-retry: back-edge targets must stay unguarded: {f['sites'][0]}")

    doc, text = probe("m2c-loop-switch", M2C_LOOP_SWITCH)
    subj = next(s for s in doc.get("subjects", []) if s.get("entity") == "run::x")
    f = subj.get("indirectCallResolution", {})
    check(subj.get("primaryCategory") == "UnguardedMultiTargetActiveReinterpretation",
          f"m2c-loop-switch: unexpected category {subj.get('primaryCategory')}")
    check(f.get("state") == "set" and f.get("layer") == "L0"
          and f.get("dispatchCorrelation") == "unrelated"
          and f.get("fixpoint") == "quiescent",
          f"m2c-loop-switch: unexpected facet {f}")
    check("s == 0 &&" not in text and "&& (s == 1)" not in text,
          "m2c-loop-switch: stale cross-iteration switch guard leaked across back edge")

    doc, text = probe("m2c-short-circuit", M2C_SHORT_CIRCUIT)
    f_and = facet(doc.get("subjects", []), "run_and::x")
    check(f_and.get("state") == "set" and f_and.get("layer") == "L0"
          and f_and.get("fixpoint") == "quiescent",
          f"m2c-short-circuit run_and: unexpected facet {f_and}")
    check("[(a) && (b)] use_dbl" in text,
          "m2c-short-circuit run_and: missing exact (a) && (b) guard")
    check_partition("m2c-short-circuit-and", f_and["sites"][0], ("a", "b"))

    f_or = facet(doc.get("subjects", []), "run_or::x")
    check_partition("m2c-short-circuit-or", f_or["sites"][0], ("a", "b"))

    f_combo = facet(doc.get("subjects", []), "run_combo::x")
    check_partition("m2c-short-circuit-combo", f_combo["sites"][0], ("a", "b", "c"))

    for fn_name in ("run_null_and::x", "run_null_rhs_call::x", "run_null_or_call::x"):
        f_null = facet(doc.get("subjects", []), fn_name)
        check(f_null.get("state") == "exact" and f_null.get("layer") == "L0"
              and f_null.get("indirectCallUndef") == "none"
              and f_null.get("indirectCallUndefKind") == "none",
              f"m2c-short-circuit {fn_name}: null must be refined away: {f_null}")

    f_eq = facet(doc.get("subjects", []), "run_eq_and::x")
    check(f_eq.get("state") == "exact" and f_eq.get("layer") == "L0"
          and f_eq["sites"][0].get("targets") == ["use_int"],
          f"m2c-short-circuit run_eq_and: expected exact use_int, got {f_eq}")

    doc, _ = probe("m2c-goto-cleanup-combo", M2C_GOTO_CLEANUP_AND_COMBO)
    f_clean = facet(doc.get("subjects", []), "run_cleanup::x")
    check(f_clean.get("state") == "set" and f_clean.get("layer") == "L0",
          f"m2c-cleanup: unexpected facet {f_clean}")
    check_partition("m2c-cleanup", f_clean["sites"][0], ("err",))

    f_irred = facet(doc.get("subjects", []), "run_irreducible::x")
    check(f_irred.get("state") == "set" and f_irred.get("layer") == "L0"
          and sorted(f_irred["sites"][0].get("targets", [])) == ["use_dbl", "use_int"]
          and f_irred.get("fixpoint") == "quiescent",
          f"m2c-irreducible: unexpected facet {f_irred}")

    f_sw_tern = facet(doc.get("subjects", []), "run_switch_ternary::x")
    check(f_sw_tern.get("state") == "set" and f_sw_tern.get("layer") == "L0"
          and sorted(f_sw_tern["sites"][0].get("targets", [])) == ["use_dbl", "use_int", "use_lng"]
          and f_sw_tern.get("fixpoint") == "quiescent",
          f"m2c-switch-ternary: unexpected facet {f_sw_tern}")

    f_cgoto = facet(doc.get("subjects", []), "run_computed_goto::x")
    check(f_cgoto.get("state") == "set" and f_cgoto.get("layer") == "L0"
          and sorted(f_cgoto["sites"][0].get("targets", [])) == ["use_dbl", "use_int"]
          and f_cgoto.get("fixpoint") == "quiescent",
          f"m2c-computed-goto: unexpected facet {f_cgoto}")

if failures:
    for failure in failures:
        print(f"FAIL: {failure}", file=sys.stderr)
    sys.exit(1)
print("fptr M2 review fixes smoke: ok")
