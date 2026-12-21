#ifndef _DIRENT_H
#define _DIRENT_H
struct dirent { char d_name[64]; int d_type; };
typedef struct _DIR DIR;
DIR *opendir(const char *path);
void rewinddir(DIR *d);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
#endif
