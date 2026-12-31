#include_next <ctype.h>
#pragma once
int isblank(int c);
#define isascii(c) ((unsigned)(c) < 128)
