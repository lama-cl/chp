// fptr-68-uninit-call-must.c
//
// Fact F68 (D31): every path to the call carries undef:
//   h(ctx): {[] undef}
// This is a definite bug: indirectCallUndef=must, kind undef.  There is no
// target, so the call has no target set.
//
// @fptr-fact F68 uninit-call-must
// @subject   run::ctx
// @baseline  category=OpaqueTransportOrViewOnly callback=UnresolvedCallback behavior=CallbackDependentPointer types=- resolution=unresolved@- sigmismatch=false ubkind=none dispatch=unrelated
// @expected  undeffptrcall=must undeffptrkind=undef
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }

int run(void *ctx) {
  handler_t h;
  (void)use_int;
  return h(ctx);
}
