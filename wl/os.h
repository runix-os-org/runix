/* os.h — (4.7) что нужно wl.c от Runix; в проверке на Mac (WL_SIM) регистры и время — поддельные */
#include "../ath/compat.h"
#undef malloc
#undef free
#undef mb
#define mb() __asm__ volatile("" ::: "memory")
#define ETHER_ADDR_LEN 6
#define ETHER_HDR_LEN 14
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#define roundup(x, y) (((x) + (y) - 1) / (y) * (y))
struct ether_addr { u8 a[6]; };
struct ether_header { u8 d[6], s[6]; u16 ether_type; } __packed;
static inline u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
typedef __builtin_va_list va_list;
#ifdef WL_SIM
u32 cfg_rd(u32 pa, u32 r); void cfg_wr(u32 pa, u32 r, u32 v); void sim_us(u32 n); u32 sim_ms(void); void *sim_map(u32 pa, u32 n);
u32 sim_io(volatile void *a, int n, int wr, u32 v);
#define US(n) sim_us(n)
#define MS(n) sim_us((n) * 1000)
#define NOW() sim_ms()
#define MAPREG(pa, n) sim_map(pa, n)
#define IO_R(a, t) ((t)sim_io(a, sizeof(t), 0, 0))
#define IO_W(a, t, v) sim_io(a, sizeof(t), 1, v)
#define EXEC(a, n) mprotect((void *)(a), n, 7)
int mprotect(void *, size_t, int);
#define DEEPLY(fn, op, n, buf) fn(op, n, buf)
#else
#define cfg_rd pci_cfg_r
#define cfg_wr pci_cfg_w
#define US(n) udelay(n)
#define MS(n) sleep_ms(n)
#define NOW() ((u32)((unsigned long)timer_ticks() * 1000 / TIMER_HZ))
#define MAPREG(pa, n) (paging_map_4mb_nc(pa), paging_map_4mb_nc((pa) + (n) - 1), (void *)(unsigned long)(pa))
#define IO_R(a, t) (*(volatile t *)(a))
#define IO_W(a, t, v) (*(volatile t *)(a) = (t)(v))
#define EXEC(a, n) paging_exec(a, n)
#define DEEPLY(fn, op, n, buf) deep_call(fn, op, n, buf)
int deep_call(int (*fn)(int, int, char *), int op, int n, char *buf);
#endif
