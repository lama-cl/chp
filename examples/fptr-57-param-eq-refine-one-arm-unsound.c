// fptr-57-param-eq-refine-one-arm-unsound.c
//
// Fact F57 (M2 review r2, item 1): the F29 refinement `cb == use_int` sets cb
// on the true edge only.  The false edge has no entry for the parameter, so
// the join must keep it as a guarded symbolic element:
//   cb(ctx): {[cb == use_int] use_int, [!(cb == use_int)] Param(cb)}
// Reading the missing side as an empty set makes the call exact {use_int}
// (unsound).  Contrast F29, where the call sits inside the guarded region.
//
// @fptr-fact F57 param-eq-refine-one-arm-unsound
// @subject   run::ctx
// @baseline  category=OpaqueTransportOrViewOnly callback=FormalCallbackParameter behavior=CallbackDependentPointer types=- resolution=parametric@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  resolution=parametric@L0
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
void log_hit(void);

int run(handler_t cb, void *ctx) {
  if (cb == use_int)
    log_hit();
  return cb(ctx);
}
