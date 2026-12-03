// fptr-61-addr-escape-unsound.c
//
// Fact F61 (M2 review r2, item 2): &h passed to an external function.
// pick() has no body in this TU and may store any target:
//   h(ctx): {[] ⊤(escaped)}
// Keeping the pre-call value gives exact {use_int} (unsound).
//
// @fptr-fact F61 addr-escape-unsound
// @subject   run::ctx
// @baseline  category=OpaqueTransportOrViewOnly callback=UnresolvedCallback behavior=CallbackDependentPointer types=- resolution=unresolved@- sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  resolution=unresolved@-
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }

void pick(handler_t *out);

int run(void *ctx) {
  handler_t h = use_int;
  pick(&h);
  return h(ctx);
}
