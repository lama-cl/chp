// fptr-67-switch-no-assign-undef-relevance.c
//
// Fact F67 (D31.b extension, D31.c): a switch with 9 cases plus default, none
// of which assign h, before a one-armed assignment.  The switch arms assign
// nothing to h, so (control-dependence relevance) they add no guard evidence
// to h's values:
//   h(ctx): {[ready] use_int, [!(ready)] undef}
// The guard-alternative cap is not reached.  Without the relevance rule,
// undef would carry 10 alternatives ([k == 0 && !(ready)] ... [default &&
// !(ready)]) and overflow the cap of 8.  fixpoint=quiescent is checked by a
// smoke probe; it is not a checker key.
//
// @fptr-fact F67 switch-no-assign-undef-relevance
// @subject   run::ctx
// @baseline  category=MonomorphicActiveSpecialization callback=ResolvedCallback behavior=ConcreteSpecializedRead types=int* resolution=exact@L0 sigmismatch=false ubkind=none dispatch=unrelated
// @expected  types=int* resolution=exact@L0 undeffptrcall=may undeffptrkind=undef
typedef int (*handler_t)(void *);
static int use_int(void *p) { int *q = p; return *q; }
void log_op(int);

int run(int k, int ready, void *ctx) {
  handler_t h;
  switch (k) {
  case 0: log_op(0); break;
  case 1: log_op(1); break;
  case 2: log_op(2); break;
  case 3: log_op(3); break;
  case 4: log_op(4); break;
  case 5: log_op(5); break;
  case 6: log_op(6); break;
  case 7: log_op(7); break;
  case 8: log_op(8); break;
  default: break;
  }
  if (ready)
    h = use_int;
  return h(ctx);
}
