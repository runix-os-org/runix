#ifndef _SYS_SELECT_H
#define _SYS_SELECT_H
#include <sys/time.h>
#define FD_SETSIZE 128
typedef struct { unsigned long b[FD_SETSIZE / 32]; } fd_set;
#define FD_ZERO(s) do { for (int _i = 0; _i < FD_SETSIZE / 32; _i++) (s)->b[_i] = 0; } while (0)
#define FD_SET(f, s) ((s)->b[(f) / 32] |= 1UL << ((f) % 32))
#define FD_CLR(f, s) ((s)->b[(f) / 32] &= ~(1UL << ((f) % 32)))
#define FD_ISSET(f, s) (((s)->b[(f) / 32] >> ((f) % 32)) & 1)
int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *t);
#endif
