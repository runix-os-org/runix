#ifndef _SYS_RESOURCE_H
#define _SYS_RESOURCE_H
#include <sys/time.h>
struct rusage { struct timeval ru_utime, ru_stime; };
#define RUSAGE_SELF 0
int getrusage(int who, struct rusage *r);
#endif
