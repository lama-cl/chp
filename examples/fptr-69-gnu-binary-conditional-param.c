// fptr-69-gnu-binary-conditional-param.c
//
// Fact F69 (M2 review D, D5): GNU binary conditional `h ?: use_dbl` where `h`
// is a formal callback parameter.  The true arm carries `Param($0)` under [h]
// and the false arm carries `use_dbl` under [!(h)].  Because the residual
// formal parameter is unresolved in-TU, the site must stay `parametric` rather
// than dropping `h` to an unsound `exact {use_dbl}`, and null is refined away
// by the truthiness of `h` on the true arm.
//
// @fptr-fact F69 gnu-binary-conditional-param
// @subject   run::ctx
// @baseline  category=OpaqueTransportOrViewOnly callback=UnresolvedCallback behavior=CallbackDependentPointer types=- resolution=parametric@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  category=OpaqueTransportOrViewOnly resolution=parametric@L0 undeffptrcall=none undeffptrkind=none
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

int run(handler_t h, void *ctx) {
  (void)use_int;
  handler_t cb = h ?: use_dbl;
  return cb(ctx);
}
