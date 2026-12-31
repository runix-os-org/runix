/* shim.h — (4.7) что нужно atom.c из ядра Linux: память, время, журнал */
#ifndef RADEON_SHIM_H
#define RADEON_SHIM_H
#include "../ath/compat.h"
#undef malloc
#undef free
typedef _Bool bool;
#define true 1
#define false 0
#define uint8 u8
struct rwlock { int x; };
#define mutex_lock(m) ((void)(m))
#define mutex_unlock(m) ((void)(m))
void *rd_alloc(u32 n); void rd_free(void *p);
#define GFP_KERNEL 0
#define kzalloc(n, f) rd_alloc(n)
#define kcalloc(a, b, f) rd_alloc((a) * (b))
#define kfree(p) rd_free(p)
#define pr_info(...) ath_dbg("radeon: " __VA_ARGS__)
#define printk(...) do { } while (0)
#define DRM_ERROR(...) ath_dbg("radeon: " __VA_ARGS__)
#define DRM_DEBUG(...) do { } while (0)
#define drm_can_sleep() 1
#ifdef IGPU_SIM
void sim_us(u32 n);
#define udelay(n) sim_us(n)
#define drm_msleep(n) sim_us((n) * 1000)
#undef mdelay
#define mdelay(n) sim_us((n) * 1000)
#else
#define drm_msleep(n) sleep_ms((n) < 10 ? 10 : (n))
#endif
#define jiffies ((unsigned long)timer_ticks())
#define jiffies_to_msecs(j) ((j) * 10)
#define time_after(a, b) ((long)((b) - (a)) < 0)
static inline u32 get_unaligned_le32(const void *p) { const u8 *b = p; return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; }
struct radeon_device { int family; };
struct drm_device { struct radeon_device *dev_private; };
enum { CHIP_RV515 = 1, CHIP_R600 = 2 };              /* сравнения в atom.c: старше R600 — сброс частот (мы его не зовём) */
#define ATOM_BIG_ENDIAN 0
#include "atom.h"
#include "atom-bits.h"
#define ATOM_TABLE_NAMES_CNT 0
#define ATOM_IO_NAMES_CNT 0
#define ATOM_OP_NAMES_CNT 0
#endif
