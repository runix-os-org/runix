#include_next <time.h>
#ifndef RX_TIME_H
#define RX_TIME_H
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define TIME_UTC 1
typedef int clockid_t;
int clock_gettime(clockid_t c, struct timespec *t);
int timespec_get(struct timespec *t, int base);
struct tm *localtime_r(const time_t *t, struct tm *o);
struct tm *gmtime_r(const time_t *t, struct tm *o);
#endif
