// fptr-59-uninit-local-one-arm.c
//
// Fact F59 (D31 undef): an automatic local with no initializer, assigned on
// one arm only:
//   h(ctx): {[c] use_int, [!(c)] undef}
// undef is a path element, not the join identity: the [!(c)] path must stay
// visible.  It is a UB path (indeterminate callee), not an unknown target,
// so the target set is exact {use_int}, and the undef path is reported
// separately: indirectCallUndef=may, indirectCallUndefKind=undef (D31).
//
// Real world: "handler chosen in a switch without default" bugs.
//
// @fptr-fact F59 uninit-local-one-arm
// @subject   run::ctx
// @baseline  category=MonomorphicActiveSpecialization callback=ResolvedCallback behavior=ConcreteSpecializedRead types=int* resolution=exact@L0 sigmismatch=false ubkind=none dispatch=unrelated
// @expected  types=int* resolution=exact@L0 undeffptrcall=may undeffptrkind=undef
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

int run(int c, void *ctx) {
  handler_t h;
  if (c)
    h = use_int;
  return h(ctx);
}
