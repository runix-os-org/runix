/* только для проверки движка на Mac */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef signed int i32; typedef unsigned long long u64;
extern u8 *js_host_mem;
#ifndef HOST_HEAP
#define HOST_HEAP 0xC00000u
#endif
#ifndef HOST_AST
#define HOST_AST 0x400000u
#endif
#define JS_AST_SIZE  HOST_AST
#define JS_AST_BASE  ((unsigned long)js_host_mem)
#define JS_HEAP_BASE ((unsigned long)js_host_mem + HOST_AST)
#define JS_HEAP_SIZE HOST_HEAP
#define JS_BITS_BASE ((unsigned long)js_host_mem + HOST_AST + HOST_HEAP)
#ifndef FILE_MAX
#define FILE_MAX 262144
#endif
#define ksprintf_n(b, n, ...) snprintf((b), (n), __VA_ARGS__)
#define ksprintf(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
struct datetime { int sec, min, hour, day, month, year; };
void rtc_read(struct datetime *t);
u32 timer_ticks(void);
static inline void halt(void) { abort(); }
