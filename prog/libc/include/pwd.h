#ifndef _PWD_H
#define _PWD_H
#include <sys/types.h>
struct passwd { char *pw_name, *pw_dir, *pw_shell; uid_t pw_uid; gid_t pw_gid; };
struct passwd *getpwuid(uid_t u);
struct passwd *getpwnam(const char *n);
#endif
