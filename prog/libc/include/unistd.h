#ifndef _UNISTD_H
#define _UNISTD_H
#include <stddef.h>
#include <sys/types.h>
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define R_OK 4
#define W_OK 2
#define X_OK 1
#define F_OK 0
int read(int fd, void *buf, size_t n);
int write(int fd, const void *buf, size_t n);
int close(int fd);
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
off_t lseek(int fd, off_t off, int whence);
int unlink(const char *path);
int rmdir(const char *path);
int access(const char *path, int mode);
unsigned sleep(unsigned s);
int usleep(unsigned us);
char *getcwd(char *buf, size_t n);
int isatty(int fd);
/* (с 3.0) процессы: fork() как vfork — "дочерняя" идёт по той же памяти,
   пока не вызовет exec* или _exit; тогда родитель получает номер. */
#include <setjmp.h>
extern jmp_buf __rx_fork_jb;
int __rx_fork_child(void);
int __rx_fork_parent(void);
#define fork() (setjmp(__rx_fork_jb) ? __rx_fork_parent() : __rx_fork_child())
#define vfork() fork()
int execvp(const char *file, char *const argv[]);
int execv(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
int execl(const char *path, const char *arg, ...);
int execlp(const char *file, const char *arg, ...);
void _exit(int code) __attribute__((noreturn));
pid_t getppid(void);
int pipe(int fd[2]);
uid_t getuid(void);
uid_t geteuid(void);
pid_t getpid(void);
int fsync(int fd);
int ftruncate(int fd, off_t len);
int chdir(const char *p);
int dup(int fd);
int dup2(int a, int b);
int chmod(const char *p, mode_t m);
int readlink(const char *p, char *b, size_t n);
int symlink(const char *a, const char *b);
#endif
