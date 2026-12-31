/* Прослойка: то, что драйверу rtw88 (Linux, GPL-2.0 или BSD-3-Clause; берём по BSD) нужно от ядра Linux. Потоков и прерываний нет: всё по опросу из glue.c */
#ifndef RTW_SHIM_H
#define RTW_SHIM_H
#define NULL ((void *)0)
typedef unsigned char u8, __u8, uint8_t; typedef unsigned short u16, __u16, __le16, __be16, uint16_t; typedef unsigned int u32, __u32, __le32, __be32, uint32_t, gfp_t;
typedef unsigned long long u64, __le64, __u64, uint64_t; typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef _Bool bool; typedef __SIZE_TYPE__ size_t, uintptr_t; typedef long ssize_t; typedef u32 dma_addr_t; typedef int irqreturn_t;
#define true 1
#define false 0
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234                             /* без этого битовые поля драйвера окажутся задом наперёд */
#endif
enum { EPERM = 1, ENOENT = 2, EIO = 5, E2BIG = 7, EAGAIN = 11, ENOMEM = 12, EBUSY = 16, ENODEV = 19, EINVAL = 22, ENOSPC = 28, EOPNOTSUPP = 95, ENOTSUPP = 524, EALREADY = 114, ETIMEDOUT = 110, EMSGSIZE = 90, ENOBUFS = 105, ENODATA = 61, ENOKEY = 126 };
#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#define __printf(a, b)
#define __maybe_unused __attribute__((unused))
#define __always_unused __attribute__((unused))
#define __always_inline inline __attribute__((always_inline))
#define __iomem
#define __force
#define __rcu
#define __bitwise
#define __counted_by(x)
#define __must_check
#define __nonstring
#define __read_mostly
#define fallthrough __attribute__((fallthrough))
#define noinline __attribute__((noinline))
#define likely(x) (x)
#define unlikely(x) (x)
#define static_assert(c, ...) _Static_assert(c, "rtw89")
#define BUILD_BUG_ON(c) do { } while (0)
#define offsetof(t, m) __builtin_offsetof(t, m)
#define sizeof_field(t, m) sizeof(((t *)0)->m)
#define offsetofend(t, m) (offsetof(t, m) + sizeof_field(t, m))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define ARRAY_SIZE(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define struct_group(n, ...) union { struct { __VA_ARGS__ }; struct { __VA_ARGS__ } n; }
#define struct_size(p, m, n) (sizeof(*(p)) + sizeof((p)->m[0]) * (n))
#define IS_ENABLED(x) 0
#define EXPORT_SYMBOL(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_LICENSE(x)
#define MODULE_FIRMWARE(x)
#define MODULE_PARM_DESC(a, b)
#define MODULE_DEVICE_TABLE(a, b)
#define module_param_named(a, b, c, d)
#define module_pci_driver(x)
#define typeof __typeof__
#define READ_ONCE(x) (*(volatile __typeof__(x) *)&(x))
#define WRITE_ONCE(x, v) (*(volatile __typeof__(x) *)&(x) = (v))
#define min(a, b) ({ __typeof__(a) a_ = (a); __typeof__(b) b_ = (b); a_ < b_ ? a_ : b_; })
#define max(a, b) ({ __typeof__(a) a_ = (a); __typeof__(b) b_ = (b); a_ > b_ ? a_ : b_; })
#define min_t(t, a, b) ({ t a_ = (a), b_ = (b); a_ < b_ ? a_ : b_; })
#define max_t(t, a, b) ({ t a_ = (a), b_ = (b); a_ > b_ ? a_ : b_; })
#define min3(a, b, c) min(min(a, b), c)
#define max3(a, b, c) max(max(a, b), c)
#define clamp_t(t, v, l, h) min_t(t, max_t(t, v, l), h)
#define clamp(v, l, h) min(max(v, l), h)
#define swap(a, b) do { __typeof__(a) s_ = (a); (a) = (b); (b) = s_; } while (0)
#define abs(x) ({ __typeof__(x) x_ = (x); x_ < 0 ? -x_ : x_; })
#define DIV_ROUND_UP(a, b) (((a) + (b) - 1) / (b))
#define DIV_ROUND_CLOSEST(x, d) ({ __typeof__(x) x_ = (x); __typeof__(d) d_ = (d); ((x_ > 0) == (d_ > 0)) ? (x_ + d_ / 2) / d_ : (x_ - d_ / 2) / d_; })
#define round_up(x, y) ((((x) - 1) | ((__typeof__(x))(y) - 1)) + 1)
#define round_down(x, y) ((x) & ~((__typeof__(x))(y) - 1))
#define roundup(x, y) (((x) + (y) - 1) / (y) * (y))
#define ALIGN(x, a) round_up(x, a)
#define IS_ALIGNED(x, a) (((x) & ((__typeof__(x))(a) - 1)) == 0)
#define WARN_ON(c) ({ int w_ = !!(c); if (w_) rtw_log("WARN %s:%d", __func__, __LINE__); w_; })
#define WARN_ON_ONCE(c) WARN_ON(c)
#define WARN(c, f, ...) ({ int w_ = !!(c); if (w_) rtw_log(f, ##__VA_ARGS__); w_; })
#define WARN_ONCE(c, f, ...) WARN(c, f, ##__VA_ARGS__)
void rtw_log(const char *f, ...); int snprintf(char *b, int n, const char *f, ...);
#define scnprintf snprintf
void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t); void *memmove(void *, const void *, size_t); int memcmp(const void *, const void *, size_t); size_t strlen(const char *);
#define dev_err(d, f, ...) rtw_log(f, ##__VA_ARGS__)
#define dev_warn(d, f, ...) rtw_log(f, ##__VA_ARGS__)
#define dev_info(d, f, ...) rtw_log(f, ##__VA_ARGS__)
#define dev_dbg(d, f, ...) do { } while (0)
#define print_hex_dump(...) do { } while (0)
/* ---- биты ---- */
#define BITS_PER_LONG ((int)sizeof(long) * 8)
#define BITS_PER_BYTE 8
#define BIT(n) (1ul << (n))
#define BIT_ULL(n) (1ull << (n))
#define GENMASK(h, l) ((~0ul << (l)) & (~0ul >> (BITS_PER_LONG - 1 - (h))))
#define GENMASK_ULL(h, l) ((~0ull << (l)) & (~0ull >> (63 - (h))))
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n, BITS_PER_LONG)
#define DECLARE_BITMAP(n, b) unsigned long n[BITS_TO_LONGS(b)]
#define FIELD_SH(m) (__builtin_ffsll(m) - 1)
#define FIELD_PREP(m, v) (((__typeof__(m))(v) << FIELD_SH(m)) & (m))
#define FIELD_PREP_CONST FIELD_PREP
#define FIELD_GET(m, r) ((__typeof__(m))(((r) & (m)) >> FIELD_SH(m)))
#define FIELD_MAX(m) ((__typeof__(m))((m) >> FIELD_SH(m)))
#define BITOPS_(n, t) \
static __always_inline t n##_encode_bits(t v, t m) { return (t)((v << FIELD_SH(m)) & m); } \
static __always_inline t n##_get_bits(t v, t m) { return (t)((v & m) >> FIELD_SH(m)); } \
static __always_inline t n##_replace_bits(t o, t v, t m) { return (t)((o & ~m) | n##_encode_bits(v, m)); } \
static __always_inline void n##p_replace_bits(t *p, t v, t m) { *p = n##_replace_bits(*p, v, m); }
BITOPS_(u8, u8) BITOPS_(u16, u16) BITOPS_(u32, u32) BITOPS_(u64, u64) BITOPS_(le16, u16) BITOPS_(le32, u32) BITOPS_(le64, u64)
#define cpu_to_le16(x) ((u16)(x))
#define cpu_to_le32(x) ((u32)(x))
#define cpu_to_le64(x) ((u64)(x))
#define le16_to_cpu(x) ((u16)(x))
#define __le16_to_cpu le16_to_cpu
#define le32_to_cpu(x) ((u32)(x))
#define le64_to_cpu(x) ((u64)(x))
#define __cpu_to_le16 cpu_to_le16
#define __cpu_to_le32 cpu_to_le32
#define cpu_to_be16(x) __builtin_bswap16(x)
#define htons(x) __builtin_bswap16(x)
#define le16_to_cpus(p) do { } while (0)
#define le32_add_cpu(p, v) (*(p) += (v))
static inline int test_bit(int n, const volatile unsigned long *p) { return p[n / BITS_PER_LONG] >> (n % BITS_PER_LONG) & 1; }
static inline void set_bit(int n, volatile unsigned long *p) { p[n / BITS_PER_LONG] |= 1ul << (n % BITS_PER_LONG); }
static inline void clear_bit(int n, volatile unsigned long *p) { p[n / BITS_PER_LONG] &= ~(1ul << (n % BITS_PER_LONG)); }
#define __set_bit set_bit
#define __clear_bit clear_bit
static inline int test_and_set_bit(int n, volatile unsigned long *p) { int r = test_bit(n, p); set_bit(n, p); return r; }
static inline int test_and_clear_bit(int n, volatile unsigned long *p) { int r = test_bit(n, p); clear_bit(n, p); return r; }
static inline unsigned long find_next_bit(const unsigned long *p, unsigned long n, unsigned long i) { while (i < n && !test_bit(i, p)) i++; return i; }
static inline unsigned long find_next_zero_bit(const unsigned long *p, unsigned long n, unsigned long i) { while (i < n && test_bit(i, p)) i++; return i; }
#define find_first_bit(p, n) find_next_bit(p, n, 0)
#define find_first_zero_bit(p, n) find_next_zero_bit(p, n, 0)
#define for_each_set_bit(b, p, n) for ((b) = find_first_bit(p, n); (b) < (n); (b) = find_next_bit(p, n, (b) + 1))
#define bitmap_zero(p, n) memset(p, 0, BITS_TO_LONGS(n) * sizeof(long))
#define __ffs(x) (__builtin_ctzl(x))
#define __fls(x) (BITS_PER_LONG - 1 - __builtin_clzl(x))
#define fls(x) ((x) ? 32 - __builtin_clz(x) : 0)
#define ffs(x) __builtin_ffs(x)
#define hweight8(v) __builtin_popcount((v) & 0xFF)
#define hweight16(v) __builtin_popcount((v) & 0xFFFF)
#define hweight32(v) __builtin_popcount(v)
static inline s32 sign_extend32(u32 v, int i) { int s = 31 - i; return (s32)(v << s) >> s; }
static inline u32 bcd2bin(u8 v) { return (v & 15) + (v >> 4) * 10; }
u64 rtw_div64(u64 a, u32 b, u32 *rem);                /* в 32-битном ядре нет libgcc */
#define div_u64(a, b) rtw_div64(a, b, 0)
#define div_u64_rem(a, b, r) rtw_div64(a, b, r)
#define div64_u64(a, b) rtw_div64(a, (u32)(b), 0)
/* ---- списки ---- */
struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD_INIT(n) { &(n), &(n) }
static inline void INIT_LIST_HEAD(struct list_head *l) { l->next = l->prev = l; }
static inline void list_ins_(struct list_head *n, struct list_head *a, struct list_head *b) { b->prev = n; n->next = b; n->prev = a; a->next = n; }
#define list_add(n, h) list_ins_(n, h, (h)->next)
#define list_add_tail(n, h) list_ins_(n, (h)->prev, h)
static inline void list_del(struct list_head *e) { e->next->prev = e->prev; e->prev->next = e->next; }
static inline void list_del_init(struct list_head *e) { list_del(e); INIT_LIST_HEAD(e); }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
#define list_entry container_of
#define list_first_entry(h, t, m) list_entry((h)->next, t, m)
#define list_first_entry_or_null(h, t, m) (list_empty(h) ? (t *)0 : list_first_entry(h, t, m))
#define list_for_each_entry(p, h, m) for (p = list_entry((h)->next, __typeof__(*p), m); &p->m != (h); p = list_entry(p->m.next, __typeof__(*p), m))
#define list_for_each_entry_safe(p, n, h, m) for (p = list_entry((h)->next, __typeof__(*p), m), n = list_entry(p->m.next, __typeof__(*p), m); &p->m != (h); p = n, n = list_entry(n->m.next, __typeof__(*n), m))
#define list_for_each_entry_rcu list_for_each_entry
/* ---- замки: поток один ---- */
typedef struct { int v; } spinlock_t; struct mutex { int v; }; typedef struct { int v; } atomic_t; typedef struct { int v; } wait_queue_head_t; struct lock_class_key { int v; };
#define spin_lock_init(x) do { } while (0)
#define spin_lock(x) do { } while (0)
#define spin_unlock(x) do { } while (0)
#define spin_lock_bh(x) do { } while (0)
#define spin_unlock_bh(x) do { } while (0)
#define spin_lock_irqsave(x, f) do { (void)(f = 0); } while (0)
#define spin_unlock_irqrestore(x, f) do { (void)(f); } while (0)
#define mutex_init(x) do { } while (0)
#define mutex_destroy(x) do { } while (0)
#define mutex_lock(x) do { } while (0)
#define mutex_unlock(x) do { } while (0)
#define lockdep_assert_held(x) do { } while (0)
#define lockdep_assert_wiphy(x) do { } while (0)
#define rcu_read_lock() do { } while (0)
#define rcu_read_unlock() do { } while (0)
#define rcu_dereference(x) (x)
#define rcu_assign_pointer(a, b) ((a) = (b))
#define synchronize_irq(x) do { } while (0)
#define synchronize_rcu() do { } while (0)
#define dma_wmb() __asm__ volatile("" : : : "memory")
#define dma_rmb() __asm__ volatile("" : : : "memory")
#define wmb() __sync_synchronize()
static inline int atomic_inc_return(atomic_t *a) { return ++a->v; }
static inline int atomic_dec_if_positive(atomic_t *a) { int r = a->v - 1; if (r >= 0) a->v = r; return r; }
#define atomic_set(a, x) ((a)->v = (x))
#define atomic_read(a) ((a)->v)
#define atomic_inc(a) ((a)->v++)
/* ---- время ---- */
#define HZ 100
extern unsigned long rtw_jiffies(void);
#define jiffies rtw_jiffies()
#define msecs_to_jiffies(m) (((m) + 9) / 10)
#define usecs_to_jiffies(m) (((m) + 9999) / 10000)
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_is_before_jiffies(a) time_after(jiffies, a)
#define time_is_after_jiffies(a) time_after(a, jiffies)
#define round_jiffies_relative(x) (x)
void udelay(unsigned long us); void rtw_msleep(u32 ms);
#define mdelay(m) udelay((m) * 1000ul)
#define msleep rtw_msleep
#define fsleep(u) udelay(u)
#define usleep_range(a, b) udelay(a)
#define ktime_get_boottime_ns() 0ull
#define read_poll_timeout(op, val, cond, sl, tmo, before, args...) ({ long l_ = (tmo); int st_ = (sl) > 0 ? (sl) : 1; if (before) udelay(st_); for (;;) { (val) = op(args); if ((cond) || l_ <= 0) break; udelay(st_); l_ -= st_; } (cond) ? 0 : -ETIMEDOUT; })
#define read_poll_timeout_atomic read_poll_timeout
/* ---- отложенная работа: glue.c, rtw_works() ---- */
struct work_struct { void (*func)(struct work_struct *); struct work_struct *next; u8 on; unsigned long due; };
struct delayed_work { struct work_struct work; }; struct workqueue_struct { int v; }; struct timer_list { struct work_struct work; void (*fn)(struct timer_list *); };
#define INIT_WORK(w, f) do { (w)->func = (f); (w)->on = 0; } while (0)
#define INIT_DELAYED_WORK(w, f) INIT_WORK(&(w)->work, f)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
int rtw_work_add(struct work_struct *w, unsigned long delay); int rtw_work_del(struct work_struct *w); void rtw_timer_run(struct work_struct *w);
#define schedule_work(w) rtw_work_add(w, 0)
#define queue_work(q, w) rtw_work_add(w, 0)
#define cancel_work_sync(w) rtw_work_del(w)
#define cancel_delayed_work(w) rtw_work_del(&(w)->work)
#define cancel_delayed_work_sync(w) rtw_work_del(&(w)->work)
#define flush_work(w) do { } while (0)
#define alloc_workqueue(...) ({ static struct workqueue_struct q_; &q_; })
#define destroy_workqueue(q) do { } while (0)
#define WQ_UNBOUND 0
#define WQ_HIGHPRI 0
#define WQ_PERCPU 0
#define timer_setup(t, f, x) do { (t)->fn = (f); INIT_WORK(&(t)->work, rtw_timer_run); } while (0)
#define mod_timer(t, e) rtw_work_add(&(t)->work, (e) - jiffies)
#define timer_delete_sync(t) rtw_work_del(&(t)->work)
#define timer_container_of(v, t, f) container_of(t, __typeof__(*v), f)
struct completion { int done; };
#define init_completion(c) ((c)->done = 0)
#define reinit_completion(c) ((c)->done = 0)
#define complete(c) ((c)->done = 1)
#define complete_all(c) ((c)->done = 1)
void rtw_poll(void);                                   /* glue.c: посмотреть, что скажет карта */
#define rtw_wait(c, j) ({ long e_ = (long)(j) * 10; while (!(c) && e_-- > 0) { rtw_poll(); if (!(c)) udelay(1000); } (c) ? max(e_, 1l) : 0l; })
#define wait_for_completion_timeout(c, j) rtw_wait((c)->done, j)
#define wait_for_completion(c) ((void)rtw_wait((c)->done, 300))
#define init_waitqueue_head(w) do { } while (0)
#define wake_up(w) do { } while (0)
#define wait_event_timeout(w, c, j) rtw_wait(c, j)
/* ---- память ---- */
#define GFP_KERNEL 0
#define GFP_ATOMIC 0
void *rtw_alloc(size_t n); void rtw_free(const void *p); void *rtw_dma_alloc(size_t n, dma_addr_t *a);
#define kzalloc(n, g) rtw_alloc(n)
#define kmalloc(n, g) rtw_alloc(n)
#define vmalloc(n) rtw_alloc(n)
#define kfree(p) rtw_free(p)
#define vfree(p) rtw_free(p)
#define kzalloc_obj(p, ...) rtw_alloc(sizeof(p))
#define kmalloc_obj(p, ...) rtw_alloc(sizeof(p))
static inline void *kmemdup(const void *s, size_t n, gfp_t g) { void *p = rtw_alloc(n); if (p) memcpy(p, s, n); return p; }
#define devm_kmemdup(d, s, n, g) kmemdup(s, n, g)
#define devm_kmemdup_array(d, s, n, z, g) kmemdup(s, (n) * (z), g)
/* ---- устройство ---- */
struct device { void *drvdata; }; struct pci_dev { u8 revision; struct device dev; u16 vendor, device, subsystem_vendor, subsystem_device; int irq; void *card; }; struct pci_device_id { u16 vendor, device; unsigned long driver_data; }; struct dev_pm_ops { int v; };
#define dev_get_drvdata(d) ((d)->drvdata)
#define dev_set_drvdata(d, x) ((d)->drvdata = (x))
#define pci_get_drvdata(p) ((p)->dev.drvdata)
#define pci_set_drvdata(p, x) ((p)->dev.drvdata = (x))
#define to_pci_dev(d) container_of(d, struct pci_dev, dev)
enum { DMA_TO_DEVICE = 1, DMA_FROM_DEVICE };
#define dma_map_single(d, p, n, x) ((dma_addr_t)(unsigned long)(p))
#define dma_unmap_single(d, a, n, x) do { } while (0)
#define dma_mapping_error(d, a) 0
#define dma_sync_single_for_device(...) do { } while (0)
#define dma_sync_single_for_cpu(...) do { } while (0)
#define dma_alloc_coherent(d, n, a, g) rtw_dma_alloc(n, a)
#define dma_free_coherent(d, n, p, a) rtw_free(p)
#define dma_set_mask_and_coherent(d, m) 0
#define DMA_BIT_MASK(n) 0
#ifndef RTW_SIM
#define readb(a) (*(volatile u8 *)(a))
#define readw(a) (*(volatile u16 *)(a))
#define readl(a) (*(volatile u32 *)(a))
#define writeb(v, a) (*(volatile u8 *)(a) = (v))
#define writew(v, a) (*(volatile u16 *)(a) = (v))
#define writel(v, a) (*(volatile u32 *)(a) = (v))
#else                                                  /* проверка на Mac: вместо карты — программа (drivers-src/sim88) */
u32 sim_rd(u32 r, int n); void sim_wr(u32 r, u32 v, int n);
#define readb(a) ((u8)sim_rd((u32)(unsigned long)(a), 1))
#define readw(a) ((u16)sim_rd((u32)(unsigned long)(a), 2))
#define readl(a) sim_rd((u32)(unsigned long)(a), 4)
#define writeb(v, a) sim_wr((u32)(unsigned long)(a), v, 1)
#define writew(v, a) sim_wr((u32)(unsigned long)(a), v, 2)
#define writel(v, a) sim_wr((u32)(unsigned long)(a), v, 4)
#endif
struct firmware { size_t size; const u8 *data; }; struct module;
#define THIS_MODULE NULL
#define KBUILD_MODNAME "rtw88"
int rtw_firmware(const char *name, void (*cb)(const struct firmware *, void *), void *ctx);
#define request_firmware_nowait(m, u, n, d, g, c, cb) rtw_firmware(n, cb, c)
#define release_firmware(f) do { } while (0)
struct dmi_system_id { int (*callback)(const struct dmi_system_id *); const char *ident; struct { int slot; const char *s; } matches[4]; void *driver_data; };
enum { DMI_SYS_VENDOR, DMI_PRODUCT_NAME, DMI_BOARD_NAME, DMI_PRODUCT_SKU, DMI_BOARD_VENDOR };
#define DMI_MATCH(a, b) { a, b }
#define dmi_check_system(t) ((void)(t))
#define IRQ_WAKE_THREAD 2
#define IRQ_HANDLED 1
#define IRQF_SHARED 0
#define PCI_IRQ_MSI 0
#define PCI_IRQ_INTX 0
#define PCI_VENDOR_ID_INTEL 0x8086
#define PCI_D0 0
#define PCI_D3hot 3
#define PCI_EXP_LNKCTL 0x10
#define PCI_EXP_LNKCTL_CLKREQ_EN 0x100
#define PCI_EXP_LNKCTL_ASPM_L1 2
#define PCI_EXP_DEVCTL2 0x28
#define PCI_EXP_DEVCTL2_COMP_TMOUT_DIS 0x10
typedef int pci_ers_result_t, pci_channel_state_t; enum { PCI_ERS_RESULT_RECOVERED, PCI_ERS_RESULT_NEED_RESET };
struct pci_error_handlers { pci_ers_result_t (*error_detected)(struct pci_dev *, pci_channel_state_t), (*slot_reset)(struct pci_dev *); void (*resume)(struct pci_dev *); };
struct rtw_dev;
typedef irqreturn_t (*irq_handler_t)(int, void *);
int rtw_irq_set(irq_handler_t h, irq_handler_t t, void *d);              /* прерываний нет: glue.c зовёт обе части сам */
#define devm_request_threaded_irq(d, i, h, t, f, n, x) rtw_irq_set(h, t, x)
#define devm_free_irq(d, i, x) rtw_irq_set(0, 0, 0)
#define pci_alloc_irq_vectors(p, a, b, f) 1
#define pci_free_irq_vectors(p) do { } while (0)
#define pci_upstream_bridge(p) ((struct pci_dev *)0)
#define pci_enable_device(p) 0
#define pci_disable_device(p) do { } while (0)
#define pci_set_master(p) do { } while (0)
#define pci_request_regions(p, n) 0
#define pci_release_regions(p) do { } while (0)
#define pci_resource_len(p, n) 0x10000
void *rtw_bar(struct pci_dev *p, int n);
#define pci_iomap(p, n, l) rtw_bar(p, n)
#define pci_iounmap(p, a) do { } while (0)
#define pci_set_power_state(p, s) do { } while (0)
#define pci_enable_wake(p, s, e) do { } while (0)
int pcie_capability_read_word(struct pci_dev *p, int r, u16 *v);
#define pcie_capability_set_word(p, r, v) 0
#define SIMPLE_DEV_PM_OPS(n, a, b) const struct dev_pm_ops n = { 0 }
#define DEFINE_SIMPLE_DEV_PM_OPS SIMPLE_DEV_PM_OPS
#define U8_MAX 255
#define S8_MIN (-128)
#define S8_MAX 127
#define dev_coredumpv(...) do { } while (0)
/* ---- средние (linux/average.h) ---- */
#define DECLARE_EWMA(name, P, W) struct ewma_##name { unsigned long v; }; \
static inline void ewma_##name##_init(struct ewma_##name *e) { e->v = 0; } static inline unsigned long ewma_##name##_read(struct ewma_##name *e) { return e->v >> (P); } \
static inline void ewma_##name##_add(struct ewma_##name *e, unsigned long x) { e->v = e->v ? (e->v * ((W) - 1) + (x << (P))) / (W) : x << (P); }
#include "mac.inc"
#endif
