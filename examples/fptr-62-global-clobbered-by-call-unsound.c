// fptr-62-global-clobbered-by-call-unsound.c
//
// Fact F62 (M2 review r2, item 2): a direct call rewrites the global carrier.
// The summary of reconfigure() (D26) gives g := {use_dbl}:
//   g(ctx): {[] use_dbl}
// With no summary, the call must at least kill g to ⊤(call-clobbered).
// Keeping g = use_int is unsound.
//
// @fptr-fact F62 global-clobbered-by-call-unsound
// @subject   run::ctx
// @baseline  category=MonomorphicActiveSpecialization callback=ResolvedCallback behavior=ConcreteSpecializedRead types=double* resolution=exact@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  types=double* resolution=exact@L0
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

static handler_t g;

static void reconfigure(void) { g = use_dbl; }

int run(void *ctx) {
  g = use_int;
  reconfigure();
  return g(ctx);
}
