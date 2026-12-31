#pragma once
#include <locale.h>
#define CODESET 14
#ifdef __cplusplus
extern "C"
#endif
char *nl_langinfo_l(int item, locale_t l);
