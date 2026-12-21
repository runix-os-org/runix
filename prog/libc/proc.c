/* proc.c — процессы для программ с Unix (Runix 3.0).

   Ядро умеет одно: SYS_SPAWN (45) — выполнить команду (программу
   или команду оболочки) в том же терминале и дождаться её; ответ —
   код выхода. На этом здесь:
     system, popen/pclose, posix_spawn(p), exec*, wait/waitpid;
     fork() — как vfork: "дочерняя" идёт по памяти родителя до
     exec* или _exit; тогда команда выполняется, и fork() у
     родителя возвращает номер, а waitpid — код выхода.
   Так работает обычное fork + exec + wait. Чего нет: дочерней,
   которая долго работает сама по себе, не вызывая exec. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>
#include <spawn.h>

static inline int sys(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
#define SYS_SPAWN 45

/* готовые дочерние: номер и код (для wait) */
#define NDONE 16
static int done_pid[NDONE], done_st[NDONE], n_done, next_pid = 100;
static void remember(int pid, int code) { if (n_done == NDONE) { memmove(done_pid, done_pid + 1, sizeof(int) * (NDONE - 1)); memmove(done_st, done_st + 1, sizeof(int) * (NDONE - 1)); n_done--; } done_pid[n_done] = pid; done_st[n_done] = (code & 0xFF) << 8; n_done++; }

static int run(const char *cmd) { int c = sys(SYS_SPAWN, (int)cmd, 0, 0); return c < 0 ? 127 : c; }

/* argv -> одна строка команды (аргументы с пробелами — в кавычках) */
static char *join(const char *path, char *const argv[])
{
    static char buf[256];
    int n = snprintf(buf, sizeof(buf), "%s", path);
    for (int i = 1; argv && argv[i] && n < (int)sizeof(buf) - 1; i++)
        n += snprintf(buf + n, sizeof(buf) - n, strchr(argv[i], ' ') ? " \"%s\"" : " %s", argv[i]);
    return buf;
}

int system(const char *cmd)
{
    if (!cmd) return 1;                                     /* оболочка есть */
    return (run(cmd) & 0xFF) << 8;
}

/* ---------- fork как vfork ---------- */
jmp_buf __rx_fork_jb;
static int in_child, child_code, child_pid;
static int ch_in = -1, ch_out = -1;                         /* (с 3.1) каналы "дочерней" (dup2) */
static struct { int used, pid, in, out; char cmd[256]; } dfr[4];   /* отложенные команды (читают канал) */
static int dfr_new = -1;
int __rx_fork_child(void)
{
    if (in_child) { errno = EAGAIN; return -1; }             /* вложенный fork — нельзя */
    in_child = 1;
    return 0;
}
int __rx_fork_parent(void)
{
    in_child = 0;
    ch_in = ch_out = -1;
    child_pid = next_pid++;
    if (dfr_new >= 0) { dfr[dfr_new].pid = child_pid; dfr_new = -1; }   /* ещё не выполнилась: wait / close её запустят */
    else remember(child_pid, child_code);
    return child_pid;
}
/* exit/_exit в "дочерней" — вернуться к родителю (libc.c зовёт это из exit) */
int __rx_child_exit(int code)
{
    if (!in_child) return 0;
    child_code = code;
    longjmp(__rx_fork_jb, 1);
}

/* ---------- каналы (с 3.1): pipe() ----------
   Данные канала — в памяти. Дочерняя (fork + dup2 + exec) получает их
   через временный файл: "команда < файл" / "команда > файл". */
#define PIPE_FD 300
#define NPIPE 8
static struct { int used, wr_open, rd_open, pos, len, cap; char *buf; } pp[NPIPE];
int rx_is_pipe(int fd) { int k = (fd - PIPE_FD) / 2; return fd >= PIPE_FD && k < NPIPE && pp[k].used; }
int pipe(int fd[2])
{
    for (int k = 0; k < NPIPE; k++)
        if (!pp[k].used) {
            memset(&pp[k], 0, sizeof(pp[k]));
            pp[k].used = pp[k].wr_open = pp[k].rd_open = 1;
            fd[0] = PIPE_FD + k * 2; fd[1] = PIPE_FD + k * 2 + 1;
            return 0;
        }
    errno = EMFILE;
    return -1;
}
static void pipe_free(int k) { if (!pp[k].wr_open && !pp[k].rd_open) { free(pp[k].buf); memset(&pp[k], 0, sizeof(pp[k])); } }
int rx_pipe_write(int fd, const void *b, int n)
{
    int k = (fd - PIPE_FD) / 2;
    if (!pp[k].wr_open) { errno = EPIPE; return -1; }
    if (pp[k].len + n > pp[k].cap) {
        int c = (pp[k].len + n) * 2 + 4096;
        char *nb = realloc(pp[k].buf, c);
        if (!nb) { errno = ENOMEM; return -1; }
        pp[k].buf = nb; pp[k].cap = c;
    }
    memcpy(pp[k].buf + pp[k].len, b, n);
    pp[k].len += n;
    return n;
}
static void run_deferred(int k, int pid_only);
int rx_pipe_read(int fd, void *b, int n)
{
    int k = (fd - PIPE_FD) / 2;
    if (pp[k].pos >= pp[k].len && pp[k].wr_open) run_deferred(k, 0);   /* данных нет — пусть пишущая команда выполнится */
    int left = pp[k].len - pp[k].pos;
    if (n > left) n = left;
    memcpy(b, pp[k].buf + pp[k].pos, n);
    pp[k].pos += n;
    return n;                                               /* 0 — конец (пишущих больше нет) */
}
int rx_pipe_close(int fd)
{
    int k = (fd - PIPE_FD) / 2;
    if (fd & 1) { pp[k].wr_open = 0; run_deferred(k, 0); }   /* закрыли запись — читающая команда получает всё */
    else pp[k].rd_open = 0;
    pipe_free(k);
    return 0;
}

/* "дочерняя" после fork сказала dup2(канал, 0 или 1) */
int __rx_dup2(int a, int b)
{
    if (!rx_is_pipe(a)) return b;
    if (in_child && b == 0) ch_in = (a - PIPE_FD) / 2;
    if (in_child && b == 1) ch_out = (a - PIPE_FD) / 2;
    return b;
}
/* отложенная команда: читает из канала — ждёт, пока родитель допишет */
static int run_cmd_io(const char *cmd, int in, int out)
{
    char c[400], fi[24], fo[24];
    int n = snprintf(c, sizeof(c), "%s", cmd);
    if (in >= 0) {
        snprintf(fi, sizeof(fi), "/tmp/.pin%d", in);
        FILE *f = fopen(fi, "w");
        if (f) { if (pp[in].len > pp[in].pos) fwrite(pp[in].buf + pp[in].pos, 1, pp[in].len - pp[in].pos, f); fclose(f); }
        pp[in].pos = pp[in].len;
        n += snprintf(c + n, sizeof(c) - n, " < %s", fi);
    }
    if (out >= 0) { snprintf(fo, sizeof(fo), "/tmp/.pout%d", out); snprintf(c + n, sizeof(c) - n, " > %s", fo); }
    int code = run(c);
    if (in >= 0) remove(fi);
    if (out >= 0) {
        FILE *f = fopen(fo, "r");
        if (f) { char t[1024]; int r; int w = pp[out].wr_open; pp[out].wr_open = 1; while ((r = fread(t, 1, sizeof(t), f)) > 0) rx_pipe_write(PIPE_FD + out * 2 + 1, t, r); pp[out].wr_open = w; fclose(f); }
        remove(fo);
    }
    return code;
}
static void run_deferred(int k, int pid)
{
    for (int i = 0; i < 4; i++)
        if (dfr[i].used && (pid ? dfr[i].pid == pid : (dfr[i].in == k || dfr[i].out == k || k < 0))) {
            dfr[i].used = 0;
            int code = run_cmd_io(dfr[i].cmd, dfr[i].in, dfr[i].out);
            remember(dfr[i].pid, code);
        }
}

int execv(const char *path, char *const argv[])
{
    if (in_child && (ch_in >= 0 || ch_out >= 0)) {         /* дочерняя с каналами */
        const char *cmd = join(path, argv);
        if (ch_in >= 0) {                                   /* читает канал — запустим, когда родитель допишет */
            for (int i = 0; i < 4; i++) if (!dfr[i].used) {
                dfr[i].used = 1; dfr[i].in = ch_in; dfr[i].out = ch_out; dfr[i].pid = 0;
                snprintf(dfr[i].cmd, sizeof(dfr[i].cmd), "%s", cmd);
                dfr_new = i;
                break;
            }
            ch_in = ch_out = -1;
            child_code = 0;
            longjmp(__rx_fork_jb, 1);
        }
        int code = run_cmd_io(cmd, -1, ch_out);            /* только пишет в канал — сразу */
        ch_in = ch_out = -1;
        child_code = code;
        longjmp(__rx_fork_jb, 1);
    }
    int code = run(join(path, argv));
    if (code == 127 && !in_child) { errno = ENOENT; return -1; }
    if (in_child) { child_code = code; longjmp(__rx_fork_jb, 1); }
    exit(code);                                             /* exec без fork: программа "заменилась" — её код и есть наш */
}
int execvp(const char *file, char *const argv[]) { return execv(file, argv); }
int execve(const char *path, char *const argv[], char *const envp[]) { (void)envp; return execv(path, argv); }
static int execl_va(const char *path, const char *arg, va_list ap)
{
    char *av[32];
    int n = 0;
    av[n++] = (char *)arg;
    while (n < 31 && (av[n] = va_arg(ap, char *)) != 0) n++;
    av[n] = 0;
    return execv(path, av);
}
int execl(const char *path, const char *arg, ...) { va_list ap; va_start(ap, arg); int r = execl_va(path, arg, ap); va_end(ap); return r; }
int execlp(const char *file, const char *arg, ...) { va_list ap; va_start(ap, arg); int r = execl_va(file, arg, ap); va_end(ap); return r; }

pid_t waitpid(pid_t pid, int *status, int options)
{
    (void)options;
    if (pid > 0) run_deferred(-1, pid); else run_deferred(-1, 0);   /* отложенные — выполнить сейчас */
    for (int i = 0; i < n_done; i++)
        if (pid <= 0 || done_pid[i] == pid) {
            int p = done_pid[i];
            if (status) *status = done_st[i];
            memmove(done_pid + i, done_pid + i + 1, sizeof(int) * (n_done - i - 1));
            memmove(done_st + i, done_st + i + 1, sizeof(int) * (n_done - i - 1));
            n_done--;
            return p;
        }
    errno = ECHILD;
    return -1;
}
pid_t wait(int *status) { return waitpid(-1, status, 0); }
pid_t getppid(void) { return 1; }

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *a, char *const argv[], char *const envp[])
{
    (void)fa; (void)a; (void)envp;
    int code = run(join(path, argv));                       /* сразу и до конца: wait потом отдаст код */
    if (code == 127) return ENOENT;
    int p = next_pid++;
    remember(p, code);
    if (pid) *pid = p;
    return 0;
}
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *a, char *const argv[], char *const envp[])
{ return posix_spawn(pid, file, fa, a, argv, envp); }

/* ---------- popen: вывод команды — через файл ---------- */
static FILE *po_f[4];
static char po_cmd[4][200];                                 /* "w": какую команду запустить при pclose */
static char po_name[4][32];
static int po_n;
FILE *popen(const char *cmd, const char *mode)
{
    int k = 0;
    while (k < 4 && po_f[k]) k++;
    if (k == 4) { errno = EMFILE; return 0; }
    snprintf(po_name[k], sizeof(po_name[k]), "/tmp/.popen%d", po_n++ % 100);
    if (mode[0] == 'r') {
        char c[300];
        snprintf(c, sizeof(c), "%s > %s", cmd, po_name[k]);
        run(c);
        po_f[k] = fopen(po_name[k], "r");
    } else {                                                /* "w" (с 3.1): копим в файл, команда — при pclose */
        po_f[k] = fopen(po_name[k], "w");
        snprintf(po_cmd[k], sizeof(po_cmd[k]), "%s", cmd);
    }
    return po_f[k];
}
int pclose(FILE *f)
{
    for (int k = 0; k < 4; k++)
        if (po_f[k] == f) {
            fclose(f);
            po_f[k] = 0;
            int st = 0;
            if (po_cmd[k][0]) {                             /* "w": теперь команда читает всё написанное */
                char c[300];
                snprintf(c, sizeof(c), "%s < %s", po_cmd[k], po_name[k]);
                st = (run(c) & 0xFF) << 8;
                po_cmd[k][0] = 0;
            }
            remove(po_name[k]);
            return st;
        }
    errno = EINVAL;
    return -1;
}
