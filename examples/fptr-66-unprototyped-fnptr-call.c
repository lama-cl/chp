// fptr-66-unprototyped-fnptr-call.c
//
// Fact F66 (M2 review r2, item 8): a call through an unprototyped fnptr type.
// The default-promoted argument (void *) matches use_int's parameter, so the
// call is defined (C17 6.5.2.2p6) and must not be signature-incompatible.
// Note: C23 reads `()` as `(void)`, so this fixture needs gnu17/C17 (clang's
// default C mode).
//
// @fptr-fact F66 unprototyped-fnptr-call
// @subject   run::ctx
// @baseline  category=MonomorphicActiveSpecialization callback=ResolvedCallback behavior=ConcreteSpecializedRead types=int* resolution=exact@L0 sigmismatch=false ubkind=none dispatch=unrelated undeffptrcall=none undeffptrkind=none
// @expected  types=int* resolution=exact@L0 sigmismatch=false ubkind=none
static int use_int(void *p) { int *q = p; return *q; }

int run(void *ctx) {
  int (*fp)() = use_int;
  return fp(ctx);
}
