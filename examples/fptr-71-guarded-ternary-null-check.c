// fptr-71-guarded-ternary-null-check.c
//
// Fact F71 (M2 review C, C1/D2/D31): same guarded ternary as F70, called
// through a ternary null check `cb ? cb(ctx) : 0`.  The null check removes
// `null` on the true arm (`undeffptrcall=none`) while preserving the outer `g`
// and inner `c` arm guards on both targets.
//
// @fptr-fact F71 guarded-ternary-null-check
// @subject   run::ctx
// @baseline  category=GuardedActiveReinterpretation callback=ResolvedCallback behavior=MultiTypeRead types=double*,int* resolution=set@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  category=GuardedActiveReinterpretation types=double*,int* resolution=set@L0 undeffptrcall=none undeffptrkind=none
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

int run(int g, int c, void *ctx) {
  handler_t cb = 0;
  if (g)
    cb = c ? use_int : use_dbl;
  return cb ? cb(ctx) : 0;
}
