#include_next <unistd.h>
#ifndef RX_UNISTD_H
#define RX_UNISTD_H
#define _SC_NPROCESSORS_ONLN 84
#define _SC_PAGESIZE 30
long sysconf(int n);
int getentropy(void *b, size_t n);
#endif
