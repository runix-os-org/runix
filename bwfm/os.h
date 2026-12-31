/* os.h — (4.7) что нужно bwfm.c от Runix; в проверке на Mac (BWFM_SIM) это делает поддельная карта */
#include "../ath/compat.h"
#undef malloc
#undef free
#define ETHER_ADDR_LEN 6
#define ETHER_HDR_LEN 14
#define __packed __attribute__((packed))
#define roundup(x, y) (((x) + (y) - 1) / (y) * (y))
struct ether_addr { u8 a[6]; };
struct ether_header { u8 d[6], s[6]; u16 ether_type; } __packed;
static inline u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
#define swab16(x) __builtin_bswap16(x)
#define swab32(x) __builtin_bswap32(x)
#undef mb
#define mb() __asm__ volatile("" ::: "memory")
#define M(a) ((void *)(unsigned long)(a))
#define bus(p) ((u32)(unsigned long)(p))
#ifdef BWFM_SIM
u32 cfg_rd(u32 pa, u32 r); void cfg_wr(u32 pa, u32 r, u32 v); u32 reg_rd(u32 r); void reg_wr(u32 r, u32 v);
u32 tcm_rd32(u32 a); void tcm_wr32(u32 a, u32 v); u32 tcm_rd16(u32 a); void tcm_wr16(u32 a, u32 v); void sim_us(u32 n);
#define US(n) sim_us(n)
#define MS(n) sim_us((n) * 1000)
#else
extern volatile u8 *bw_reg, *bw_tcm;
#define cfg_rd pci_cfg_r
#define cfg_wr pci_cfg_w
static inline u32 reg_rd(u32 r) { return *(volatile u32 *)(bw_reg + r); }
static inline void reg_wr(u32 r, u32 v) { *(volatile u32 *)(bw_reg + r) = v; }
static inline u32 tcm_rd32(u32 a) { return *(volatile u32 *)(bw_tcm + a); }
static inline void tcm_wr32(u32 a, u32 v) { *(volatile u32 *)(bw_tcm + a) = v; }
static inline u32 tcm_rd16(u32 a) { return *(volatile u16 *)(bw_tcm + a); }
static inline void tcm_wr16(u32 a, u32 v) { *(volatile u16 *)(bw_tcm + a) = v; }
#define US(n) udelay(n)
#define MS(n) sleep_ms(n)
#endif
