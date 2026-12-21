#ifndef _ASSERT_H
#define _ASSERT_H
void __assert_fail(const char *e, const char *f, int l);
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((e) ? (void)0 : __assert_fail(#e, __FILE__, __LINE__))
#endif
#endif
