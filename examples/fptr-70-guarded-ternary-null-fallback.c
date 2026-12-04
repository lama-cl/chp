// fptr-70-guarded-ternary-null-fallback.c
//
// Fact F70 (M2 review C, C1/D2): a null-initialized local assigned from a
// ternary inside a guarded `if (g)`:
//   cb(ctx): {[(g) && (c)] use_int, [(g) && (!(c))] use_dbl, [(!(g))] null}
// Both concrete targets must retain the enclosing `g` guard conjoined with the
// ternary arm polarity, and the untouched `!(g)` path must report `may/null`.
//
// @fptr-fact F70 guarded-ternary-null-fallback
// @subject   run::ctx
// @baseline  category=GuardedActiveReinterpretation callback=ResolvedCallback behavior=MultiTypeRead types=double*,int* resolution=set@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=may undeffptrkind=null
// @expected  category=GuardedActiveReinterpretation types=double*,int* resolution=set@L0 undeffptrcall=may undeffptrkind=null
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

int run(int g, int c, void *ctx) {
  handler_t cb = 0;
  if (g) {
    cb = c ? use_int : use_dbl;
  }
  return cb(ctx);
}
