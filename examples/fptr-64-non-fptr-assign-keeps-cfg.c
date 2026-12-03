// fptr-64-non-fptr-assign-keeps-cfg.c
//
// Fact F64 (M2 review r2, item 4): the F08 shape plus ordinary integer and
// data-pointer assignments.  These are not fptr carriers.  They must not mark
// the path incomplete or make the function fall back to the AST path; the
// result must equal F08's.
//
// @fptr-fact F64 non-fptr-assign-keeps-cfg
// @subject   run::ctx
// @baseline  category=GuardedActiveReinterpretation callback=ResolvedCallback behavior=MultiTypeRead types=double*,int* resolution=set@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  category=GuardedActiveReinterpretation types=double*,int* resolution=set@L0
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

int run(int is_int, void *ctx) {
  int n = is_int * 2;
  void *p = ctx;
  n = n + 1;
  handler_t cb = n > 1 ? use_int : use_dbl;
  (void)p;
  return cb(ctx);
}
