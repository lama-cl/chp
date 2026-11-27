// fptr-60-null-check-refinement.c
//
// Fact F60 (D31 null): a null-initialised local with an `if (h)` call guard.
//   before the test:  h = {[c] use_int, [!(c)] null}
//   true edge of h:   null removed  ->  h(ctx): {[c && h] use_int}
// null is a defined value, not unknown.  If it were folded into ⊤, the call
// would become unresolved.  If it were folded into undef, the idiom would be
// flagged as UB.
//
// Real world: optional hooks, `if (ops->flush) ops->flush(dev)`.
//
// @fptr-fact F60 null-check-refinement
// @subject   run::ctx
// @baseline  category=MonomorphicActiveSpecialization callback=ResolvedCallback behavior=ConcreteSpecializedRead types=int* resolution=exact@L0 sigmismatch=false ubkind=none dispatch=unrelated
// @expected  types=int* resolution=exact@L0 undeffptrcall=none undeffptrkind=none
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

int run(int c, void *ctx) {
  handler_t h = 0;
  if (c)
    h = use_int;
  if (h)
    return h(ctx);
  return 0;
}
