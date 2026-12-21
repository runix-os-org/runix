/* ============================================================
   net.c — сокеты для программ с Unix (Runix 2.8).
   Ядро даёт одно TCP-соединение на программу (SYS_NET 24):
     0 подключиться (адрес-строка, порт)   1 ждать подключения (порт, мс)
     2 отправить   3 принять (не ждать)    7 принять (ждать до 0,2 с)
     4 закрыть     5 мой адрес             6 DNS   8 скачать адрес (http/https)
   Здесь из этого — привычные socket/connect/send/recv/accept,
   gethostbyname/getaddrinfo, select/poll. Номера сокетов — с 100.
   ============================================================ */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/select.h>
#include <poll.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <runix.h>

static inline int sys(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
#define NET(op, b, c) sys(24, op, (int)(b), (int)(c))

#define SOCK0 100
#define NS 8
enum { FREE, MADE, CONN, LISTEN, CLOSED };
static struct { int st, port, type; unsigned peer; int pport; } sk[NS];
static int conn_fd = -1;                            /* какой сокет держит соединение ядра */
static unsigned char pk[4096];                      /* уже принятое, но не отданное (для select/poll) */
static int pk_len, pk_eof, pending_accept;
int h_errno;

static int S(int fd) { int i = fd - SOCK0; return i >= 0 && i < NS && sk[i].st != FREE ? i : -1; }
int rx_is_socket(int fd) { return S(fd) >= 0; }

static void ip_str(unsigned ip, char *s) { const unsigned char *b = (const unsigned char *)&ip; sprintf(s, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); }

int socket(int domain, int type, int proto)
{
    (void)proto;
    if (domain != AF_INET && domain != AF_UNSPEC) { errno = EAFNOSUPPORT; return -1; }
    if ((type & 0xF) != SOCK_STREAM) { errno = EPROTONOSUPPORT; return -1; }   /* только TCP */
    for (int i = 0; i < NS; i++) if (sk[i].st == FREE) { memset(&sk[i], 0, sizeof(sk[i])); sk[i].st = MADE; sk[i].type = type; return SOCK0 + i; }
    errno = EMFILE; return -1;
}
int connect(int fd, const struct sockaddr *a, socklen_t len)
{
    int i = S(fd); (void)len;
    if (i < 0) { errno = ENOTSOCK; return -1; }
    if (conn_fd >= 0 && conn_fd != fd) { errno = EADDRINUSE; return -1; }   /* (одно соединение) */
    const struct sockaddr_in *in = (const struct sockaddr_in *)a;
    char h[20]; ip_str(in->sin_addr.s_addr, h);
    if (!NET(0, h, ntohs(in->sin_port))) { errno = ECONNREFUSED; return -1; }
    sk[i].st = CONN; sk[i].peer = in->sin_addr.s_addr; sk[i].pport = ntohs(in->sin_port);
    conn_fd = fd; pk_len = 0; pk_eof = 0;
    return 0;
}
int bind(int fd, const struct sockaddr *a, socklen_t len)
{
    int i = S(fd); (void)len;
    if (i < 0) { errno = ENOTSOCK; return -1; }
    sk[i].port = ntohs(((const struct sockaddr_in *)a)->sin_port);
    return 0;
}
int listen(int fd, int backlog) { int i = S(fd); (void)backlog; if (i < 0) { errno = ENOTSOCK; return -1; } sk[i].st = LISTEN; return 0; }
int accept(int fd, struct sockaddr *a, socklen_t *len)
{
    int i = S(fd);
    if (i < 0 || sk[i].st != LISTEN) { errno = EINVAL; return -1; }
    if (conn_fd >= 0) { errno = EAGAIN; return -1; }    /* одно соединение за раз: прошлое закройте */
    while (!pending_accept && !NET(1, sk[i].port, 2000)) ;
    pending_accept = 0;
    int n = socket(AF_INET, SOCK_STREAM, 0);
    if (n < 0) { NET(4, 0, 0); return -1; }
    sk[n - SOCK0].st = CONN;
    conn_fd = n; pk_len = 0; pk_eof = 0;
    if (a && len && *len >= sizeof(struct sockaddr_in)) { struct sockaddr_in *o = (struct sockaddr_in *)a; memset(o, 0, sizeof(*o)); o->sin_family = AF_INET; *len = sizeof(*o); }
    return n;
}
/* подкачать, что пришло (не дольше wait) */
static void fill(int wait)
{
    if (pk_len || pk_eof) return;
    int r = NET(wait ? 7 : 3, pk, sizeof(pk));
    if (r > 0) pk_len = r; else if (r < 0) pk_eof = 1;
}
ssize_t recv(int fd, void *b, size_t n, int flags)
{
    int i = S(fd);
    if (i < 0) { errno = ENOTSOCK; return -1; }
    if (fd != conn_fd) { errno = ENOTCONN; return -1; }
    for (;;) {
        fill(!(flags & MSG_DONTWAIT));
        if (pk_len) {
            int k = (int)n < pk_len ? (int)n : pk_len;
            memcpy(b, pk, k);
            if (!(flags & MSG_PEEK)) { memmove(pk, pk + k, pk_len - k); pk_len -= k; }
            return k;
        }
        if (pk_eof) return 0;
        if (flags & MSG_DONTWAIT) { errno = EAGAIN; return -1; }
    }
}
ssize_t send(int fd, const void *b, size_t n, int flags)
{
    (void)flags;
    if (S(fd) < 0) { errno = ENOTSOCK; return -1; }
    if (fd != conn_fd) { errno = ENOTCONN; return -1; }
    if (!n) return 0;
    int r = NET(2, b, n);
    if (r <= 0) { errno = EPIPE; return -1; }
    return n;
}
ssize_t sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a, socklen_t l) { (void)a; (void)l; return send(fd, b, n, f); }
ssize_t recvfrom(int fd, void *b, size_t n, int f, struct sockaddr *a, socklen_t *l) { (void)a; if (l) *l = 0; return recv(fd, b, n, f); }
int setsockopt(int fd, int l, int o, const void *v, socklen_t n) { (void)l; (void)o; (void)v; (void)n; return S(fd) < 0 ? -1 : 0; }
int getsockopt(int fd, int l, int o, void *v, socklen_t *n) { (void)l; (void)o; if (S(fd) < 0) return -1; if (v && n && *n >= 4) { *(int *)v = 0; *n = 4; } return 0; }
int shutdown(int fd, int how) { (void)how; return S(fd) < 0 ? -1 : 0; }
int getpeername(int fd, struct sockaddr *a, socklen_t *len)
{
    int i = S(fd); if (i < 0) return -1;
    struct sockaddr_in *o = (struct sockaddr_in *)a; memset(o, 0, sizeof(*o));
    o->sin_family = AF_INET; o->sin_addr.s_addr = sk[i].peer; o->sin_port = htons(sk[i].pport);
    if (len) *len = sizeof(*o);
    return 0;
}
int getsockname(int fd, struct sockaddr *a, socklen_t *len)
{
    int i = S(fd); if (i < 0) return -1;
    struct sockaddr_in *o = (struct sockaddr_in *)a; memset(o, 0, sizeof(*o));
    o->sin_family = AF_INET; o->sin_addr.s_addr = (unsigned)NET(5, 0, 0); o->sin_port = htons(sk[i].port);
    if (len) *len = sizeof(*o);
    return 0;
}
int rx_socket_close(int fd)
{
    int i = S(fd); if (i < 0) return -1;
    if (fd == conn_fd) { NET(4, 0, 0); conn_fd = -1; pk_len = 0; pk_eof = 0; }
    sk[i].st = FREE;
    return 0;
}
int rx_socket_read(int fd, void *b, int n) { return recv(fd, b, n, 0); }
int rx_socket_write(int fd, const void *b, int n) { return send(fd, b, n, 0); }

/* ---- адреса ---- */
int inet_aton(const char *s, struct in_addr *a)
{
    unsigned v[4]; int k = 0;
    for (; k < 4; k++) {
        if (*s < '0' || *s > '9') return 0;
        unsigned x = 0; while (*s >= '0' && *s <= '9') x = x * 10 + *s++ - '0';
        if (x > 255) return 0;
        v[k] = x;
        if (k < 3) { if (*s != '.') return 0; s++; }
    }
    if (*s) return 0;
    unsigned char *b = (unsigned char *)&a->s_addr;
    for (int i = 0; i < 4; i++) b[i] = v[i];
    return 1;
}
in_addr_t inet_addr(const char *s) { struct in_addr a; return inet_aton(s, &a) ? a.s_addr : INADDR_NONE; }
char *inet_ntoa(struct in_addr a) { static char s[16]; ip_str(a.s_addr, s); return s; }
int inet_pton(int af, const char *s, void *d) { if (af != AF_INET) { errno = EAFNOSUPPORT; return -1; } return inet_aton(s, d); }
const char *inet_ntop(int af, const void *src, char *d, socklen_t n)
{
    if (af != AF_INET) { errno = EAFNOSUPPORT; return 0; }
    char s[16]; ip_str(*(const unsigned *)src, s);
    if (strlen(s) + 1 > n) return 0;
    strcpy(d, s); return d;
}
struct hostent *gethostbyname(const char *name)
{
    static struct hostent h; static char *list[2], *al[1]; static unsigned ip; static char nm[128];
    ip = (unsigned)NET(6, name, 0);
    if (!ip) { h_errno = 1; return 0; }
    strncpy(nm, name, 127);
    list[0] = (char *)&ip; list[1] = 0; al[0] = 0;
    h.h_name = nm; h.h_aliases = al; h.h_addrtype = AF_INET; h.h_length = 4; h.h_addr_list = list;
    return &h;
}
struct servent *getservbyname(const char *n, const char *p)
{
    static struct servent s; (void)p;
    static const struct { const char *n; int p; } t[] = { { "http", 80 }, { "https", 443 }, { "ftp", 21 }, { "irc", 6667 }, { "smtp", 25 }, { "pop3", 110 }, { 0, 0 } };
    for (int i = 0; t[i].n; i++) if (!strcmp(t[i].n, n)) { s.s_name = (char *)t[i].n; s.s_port = htons(t[i].p); return &s; }
    return 0;
}
int getaddrinfo(const char *node, const char *svc, const struct addrinfo *hints, struct addrinfo **res)
{
    unsigned ip = 0;
    if (!node) ip = INADDR_ANY;
    else { ip = (unsigned)NET(6, node, 0); if (!ip) return EAI_NONAME; }
    int port = 0;
    if (svc) { if (*svc >= '0' && *svc <= '9') port = atoi(svc); else { struct servent *s = getservbyname(svc, 0); if (!s) return EAI_NONAME; port = ntohs(s->s_port); } }
    struct addrinfo *ai = calloc(1, sizeof(*ai) + sizeof(struct sockaddr_in));
    if (!ai) return EAI_MEMORY;
    struct sockaddr_in *sa = (struct sockaddr_in *)(ai + 1);
    sa->sin_family = AF_INET; sa->sin_port = htons(port); sa->sin_addr.s_addr = ip;
    ai->ai_family = AF_INET; ai->ai_socktype = hints && hints->ai_socktype ? hints->ai_socktype : SOCK_STREAM;
    ai->ai_protocol = IPPROTO_TCP; ai->ai_addrlen = sizeof(*sa); ai->ai_addr = (struct sockaddr *)sa;
    *res = ai;
    return 0;
}
void freeaddrinfo(struct addrinfo *ai) { while (ai) { struct addrinfo *n = ai->ai_next; free(ai); ai = n; } }
const char *gai_strerror(int e) { return e == EAI_NONAME ? "name not found" : e == EAI_MEMORY ? "out of memory" : "address error"; }
int getnameinfo(const struct sockaddr *a, socklen_t l, char *h, socklen_t hl, char *s, socklen_t sl, int f)
{
    (void)l; (void)f;
    const struct sockaddr_in *in = (const struct sockaddr_in *)a;
    if (h && hl) { char t[16]; ip_str(in->sin_addr.s_addr, t); strncpy(h, t, hl); }
    if (s && sl) snprintf(s, sl, "%u", ntohs(in->sin_port));
    return 0;
}

/* ---- ждать: клавиатура (0) и сокеты ---- */
static int ready_read(int fd)
{
    if (fd == 0) return rx_key_ready();
    int i = S(fd);
    if (i < 0) return 1;                            /* файлы — всегда готовы */
    if (sk[i].st == LISTEN) { if (!pending_accept && conn_fd < 0 && NET(1, sk[i].port, 1)) pending_accept = 1; return pending_accept; }
    if (fd != conn_fd) return 0;
    fill(0);
    return pk_len > 0 || pk_eof;
}
int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *t)
{
    unsigned start = rx_ms(), lim = t ? (unsigned)(t->tv_sec * 1000 + t->tv_usec / 1000) : 0xFFFFFFFFu;
    fd_set out; FD_ZERO(&out);
    for (;;) {
        int cnt = 0;
        for (int fd = 0; fd < n; fd++) if (r && FD_ISSET(fd, r) && ready_read(fd)) { FD_SET(fd, &out); cnt++; }
        if (w) for (int fd = 0; fd < n; fd++) if (FD_ISSET(fd, w)) cnt++;   /* писать можно всегда */
        if (cnt || rx_ms() - start >= lim) {
            if (r) *r = out;
            if (e) FD_ZERO(e);
            return cnt;
        }
        rx_sleep(10);
    }
}
int poll(struct pollfd *f, nfds_t n, int timeout)
{
    unsigned start = rx_ms();
    for (;;) {
        int cnt = 0;
        for (nfds_t i = 0; i < n; i++) {
            f[i].revents = 0;
            if ((f[i].events & POLLIN) && ready_read(f[i].fd)) f[i].revents |= POLLIN;
            if (f[i].events & POLLOUT) f[i].revents |= POLLOUT;
            if (f[i].fd == conn_fd && pk_eof && !pk_len) f[i].revents |= POLLHUP;
            if (f[i].revents) cnt++;
        }
        if (cnt || (timeout >= 0 && (int)(rx_ms() - start) >= timeout)) return cnt;
        rx_sleep(10);
    }
}

/* скачать адрес целиком (http или https — TLS делает ядро). Длина или -1 */
int rx_fetch(const char *url, void *buf, int max)
{
    unsigned bm[2] = { (unsigned)buf, (unsigned)max };
    return NET(8, url, bm);
}
