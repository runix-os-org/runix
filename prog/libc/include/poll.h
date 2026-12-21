#ifndef _POLL_H
#define _POLL_H
struct pollfd { int fd; short events, revents; };
typedef unsigned int nfds_t;
#define POLLIN 1
#define POLLPRI 2
#define POLLOUT 4
#define POLLERR 8
#define POLLHUP 16
#define POLLNVAL 32
int poll(struct pollfd *f, nfds_t n, int timeout);
#endif
