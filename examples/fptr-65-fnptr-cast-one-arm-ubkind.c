// fptr-65-fnptr-cast-one-arm-ubkind.c
//
// Fact F65 (M2 review r2, item 7; D29): a signature-incompatible cast reaches
// the call on one path only:
//   h(ctx): {[!(c)] (handler_t)bad_arity, [c] use_int}
// ubKind must be the worst over all elements.  Classifying only the last
// assignment in AST order (use_int) misses the UB path.
//
// @fptr-fact F65 fnptr-cast-one-arm-ubkind
// @subject   run::ctx
// @baseline  category=MonomorphicActiveSpecialization callback=ResolvedCallback behavior=ConcreteSpecializedRead types=int* resolution=set@L0 sigmismatch=true ubkind=signature-incompatible dispatch=single-view undeffptrcall=none undeffptrkind=none
// @expected  sigmismatch=true ubkind=signature-incompatible
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int bad_arity(void *p, int n) { int *q = p; return *q + n; }

int run(int c, void *ctx) {
  handler_t h = (handler_t)bad_arity;
  if (c)
    h = use_int;
  return h(ctx);
}
