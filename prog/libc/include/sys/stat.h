#ifndef _SYS_STAT_H
#define _SYS_STAT_H
#include <sys/types.h>
struct stat { mode_t st_mode; off_t st_size; time_t st_mtime;
              unsigned long st_ino, st_dev, st_nlink, st_rdev; unsigned st_uid, st_gid; time_t st_atime, st_ctime; long st_blksize, st_blocks; };
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISCHR(m) 0
#define S_ISFIFO(m) 0
#define S_ISLNK(m) 0
#define S_ISBLK(m) 0
#define S_ISSOCK(m) 0
#define S_IFLNK 0120000
int lstat(const char *path, struct stat *st);
int stat(const char *path, struct stat *st);
int fstat(int fd, struct stat *st);
int mkdir(const char *path, ...);
#endif
