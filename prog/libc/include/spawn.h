#ifndef _SPAWN_H
#define _SPAWN_H
#include <sys/types.h>
typedef struct { int unused; } posix_spawnattr_t;
typedef struct { int unused; } posix_spawn_file_actions_t;
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *a, char *const argv[], char *const envp[]);
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa, const posix_spawnattr_t *a, char *const argv[], char *const envp[]);
static inline int posix_spawn_file_actions_init(posix_spawn_file_actions_t *f) { (void)f; return 0; }
static inline int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *f) { (void)f; return 0; }
static inline int posix_spawnattr_init(posix_spawnattr_t *a) { (void)a; return 0; }
static inline int posix_spawnattr_destroy(posix_spawnattr_t *a) { (void)a; return 0; }
#endif
