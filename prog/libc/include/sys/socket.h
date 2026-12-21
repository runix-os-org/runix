/* Сокеты (Runix 2.8): TCP через ядро — одно соединение на программу */
#ifndef _SYS_SOCKET_H
#define _SYS_SOCKET_H
#include <sys/types.h>
typedef unsigned int socklen_t;
typedef unsigned short sa_family_t;
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_storage { sa_family_t ss_family; char pad[126]; };
#define AF_UNSPEC 0
#define AF_INET 2
#define AF_INET6 10
#define PF_INET AF_INET
#define PF_UNSPEC AF_UNSPEC
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_KEEPALIVE 9
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SO_ERROR 4
#define MSG_NOSIGNAL 0x4000
#define MSG_PEEK 2
#define MSG_DONTWAIT 0x40
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define SOMAXCONN 4
int socket(int domain, int type, int proto);
int connect(int fd, const struct sockaddr *a, socklen_t len);
int bind(int fd, const struct sockaddr *a, socklen_t len);
int listen(int fd, int backlog);
int accept(int fd, struct sockaddr *a, socklen_t *len);
ssize_t send(int fd, const void *b, size_t n, int flags);
ssize_t recv(int fd, void *b, size_t n, int flags);
ssize_t sendto(int fd, const void *b, size_t n, int flags, const struct sockaddr *a, socklen_t len);
ssize_t recvfrom(int fd, void *b, size_t n, int flags, struct sockaddr *a, socklen_t *len);
int setsockopt(int fd, int level, int opt, const void *v, socklen_t len);
int getsockopt(int fd, int level, int opt, void *v, socklen_t *len);
int shutdown(int fd, int how);
int getpeername(int fd, struct sockaddr *a, socklen_t *len);
int getsockname(int fd, struct sockaddr *a, socklen_t *len);
#endif
