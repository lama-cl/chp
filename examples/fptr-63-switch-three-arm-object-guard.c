// fptr-63-switch-three-arm-object-guard.c
//
// Fact F63 (M2 review r2, item 3): a switch over the object's own tag with
// three successors.  Every arm needs its label:
//   cb(o->data): {[o->tag == 0] use_int, [o->tag == 1] use_dbl,
//                 [!(o->tag == 0 || o->tag == 1)] use_lng}
// The third successor (index 2) gets no guard today, so the
// object-correlation evidence for that target is missing.
//
// @fptr-fact F63 switch-three-arm-object-guard
// @subject   run::o.data
// @baseline  category=OpaqueTransportOrViewOnly callback=UnresolvedCallback behavior=CallbackDependentPointer types=- resolution=unresolved@- sigmismatch=false ubkind=none dispatch=unrelated
// @expected  category=GuardedActiveReinterpretation types=double*,int*,long* dispatch=object-correlated
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
static int use_dbl(void *p) { double *q = p; return (int)*q; }
static int use_lng(void *p) { long *q = p; return (int)*q; }

struct obj { int tag; void *data; };

int run(struct obj *o) {
  handler_t cb;
  switch (o->tag) {
  case 0: cb = use_int; break;
  case 1: cb = use_dbl; break;
  default: cb = use_lng; break;
  }
  return cb(o->data);
}
