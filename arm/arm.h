/* arm/arm.h — что у ARM64 своё вместо вставок x86 (подключает runix.h в копии исходников) */
#ifndef RUNIX_ARM_H
#define RUNIX_ARM_H
extern u8 arm_low[0x4000];                 /* вместо "низкой памяти" ПК (0x40E, 0x508, 0x520, 0x3000): на Pi там прошивка */
#define ARM_LOW(a) ((unsigned long)arm_low + (a))
void arm_out(u16 port, u32 v, int size);   /* портов x86 у Pi нет: hal.c подменяет немногие нужные */
u32  arm_in(u16 port, int size);
static inline void outb(u16 p, u8 v)  { arm_out(p, v, 1); }
static inline void outw(u16 p, u16 v) { arm_out(p, v, 2); }
static inline void outl(u16 p, u32 v) { arm_out(p, v, 4); }
static inline u8  inb(u16 p) { return (u8)arm_in(p, 1); }
static inline u16 inw(u16 p) { return (u16)arm_in(p, 2); }
static inline u32 inl(u16 p) { return arm_in(p, 4); }
#ifdef ARM_CLOUD
#include "cloud.h"
extern struct cloud_info cloud;
extern unsigned long arm_off;              /* облако: ядро видит память с нуля, а на самом деле она здесь */
unsigned long arm_map(unsigned long phys, int plain);   /* регистры устройства -> адрес для ядра; plain — экран */
void cloud_out(u16 port, u32 v); u32 cloud_in(u16 port, int size);
u32 arm_entropy(void);
#define ARM_CNT "cntvct_el0"
#else
#define arm_off 0UL
#define ARM_CNT "cntpct_el0"
#endif
#define arm_pa(p) ((unsigned long)(p) + arm_off)
#ifdef __aarch64__
static inline void halt(void)    { __asm__ volatile("dsb sy; wfi"); }
static inline void irq_on(void)  { __asm__ volatile("msr daifclr, #2" ::: "memory"); }
static inline void irq_off(void) { __asm__ volatile("msr daifset, #2" ::: "memory"); }
static inline unsigned long arm_irq_save(void)   /* как EFLAGS: бит 0x200 — прерывания были включены */
{ unsigned long f; __asm__ volatile("mrs %0, daif; msr daifset, #2" : "=r"(f) :: "memory"); return f & 0x80 ? 0 : 0x200; }
static inline void arm_relax(void)   { __asm__ volatile("yield"); }
static inline void arm_barrier(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static inline unsigned long arm_cycles(void) { unsigned long v; __asm__ volatile("isb; mrs %0, " ARM_CNT : "=r"(v)); return v; }
#else
static inline void halt(void)    { __asm__ volatile("mcr p15, 0, %0, c7, c10, 4; mcr p15, 0, %0, c7, c0, 4; .inst 0xe320f003" : : "r"(0) : "memory"); }   /* ждать прерывания: ARMv6, потом ARMv7 */
static inline void irq_on(void)  { __asm__ volatile("cpsie i" ::: "memory"); }
static inline void irq_off(void) { __asm__ volatile("cpsid i" ::: "memory"); }
static inline unsigned long arm_irq_save(void)
{ unsigned long f; __asm__ volatile("mrs %0, cpsr; cpsid i" : "=r"(f) :: "memory"); return f & 0x80 ? 0 : 0x200; }
static inline void arm_relax(void)   { __asm__ volatile("nop"); }
static inline void arm_barrier(void) { __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory"); }
unsigned long long arm_cycles(void);       /* системный таймер, 1 МГц */
#endif
void arm_code_sync(unsigned long a, unsigned long len);   /* код загружен в память: кэш данных -> кэш команд */
void arm_dma_clean(const void *p, unsigned long len);
void arm_dma_inval(void *p, unsigned long len);
void arm_cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d); /* "паспорт" процессора в виде, понятном hwinfo */
double arm_sin(double x), arm_cos(double x), arm_atan(double x), arm_ln(double x), arm_exp2(double x);
#ifdef __aarch64__
static inline double arm_sqrt(double x) { double r; __asm__("fsqrt %d0, %d1" : "=w"(r) : "w"(x)); return r; }
static inline double arm_floor(double x) { double r; __asm__("frintm %d0, %d1" : "=w"(r) : "w"(x)); return r; }
#else
static inline double arm_sqrt(double x) { double r; __asm__("vsqrt.f64 %P0, %P1" : "=w"(r) : "w"(x)); return r; }
static inline double arm_floor(double x) { if (!(x < 4503599627370496.0 && x > -4503599627370496.0)) return x; double n = (double)(long long)x; return n > x ? n - 1 : n; }
#endif
int run_on_stack_arm(unsigned long top, int (*fn)(const char *), const char *arg);
static inline void arm_wmb(void) { arm_barrier(); }
int arm_pi4_real(void);                    /* 0 — эмулятор (у него нет PCIe) */
void arm_map_nc(unsigned long a);          /* 2 МБ памяти — без кэша: для устройств */
extern int arm_usb_hid; int arm_usb_present(void);
int arm_usb_has(const char *info, const char *what);       /* есть ли такое устройство в списке USB */
extern int arm_board;                      /* 1 — Pi 1 / Zero, 2 — Pi 2, 3 — Pi 3 / Zero 2 / 2 v1.2, 4 — Pi 4 / 400, 5 — Pi 5 / 500, 6 — облако (cloud.c) */
extern unsigned long arm_periph;           /* где регистры устройств */
extern u32 arm_mem_mb, arm_bus;
#endif
