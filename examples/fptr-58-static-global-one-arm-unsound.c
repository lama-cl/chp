// fptr-58-static-global-one-arm-unsound.c
//
// Fact F58 (M2 review r2, item 1; D31): a static global assigned on one arm.
// At entry to run, g_handler is Slot(g_handler), not unknown and not empty.
// The TU slot solution is {null (zero-init), use_int, use_dbl}:
//   g_handler(ctx): {[c] use_int, [!(c)] Slot(g_handler)}
//                 = {[c] use_int, [!(c)] {null, use_int, use_dbl}}
// null is a UB path, not a target (D31), so the targets are {use_int, use_dbl}
// and the call is reported may-null (origin static-zero-init).
// Dropping the [!(c)] path gives exact {use_int} (unsound).
//
// @fptr-fact F58 static-global-one-arm-unsound
// @subject   run::ctx
// @baseline  category=UnguardedMultiTargetActiveReinterpretation callback=ResolvedCallback behavior=MultiTypeRead types=double*,int* resolution=set@L1 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=may undeffptrkind=null
// @expected  types=double*,int* resolution=set@L1 undeffptrcall=may undeffptrkind=null
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

static handler_t g_handler;

void install_dbl(void) { g_handler = use_dbl; }

int run(int c, void *ctx) {
  if (c)
    g_handler = use_int;
  return g_handler(ctx);
}
