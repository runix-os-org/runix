/* ============================================================
   arm/hal.c — "низ" Runix на Raspberry Pi (ARM64).

   Что тут: какая это Pi, экран (просим у прошивки через "почтовый
   ящик"), таймер и прерывания, последовательный порт, страницы
   памяти, часы, замена портам x86. Общий код ядра (файлы на C
   папкой выше) про Raspberry Pi ничего не знает.
   ============================================================ */
#include "runix.h"

int arm_board;
int arm_usb_hid;                           /* ставит arm/dwc2.c: есть клавиатура или мышь */
int arm_usb_present(void) { return arm_usb_hid; }
unsigned long arm_periph;
u32 arm_mem_mb = 256, arm_bus = 0xC0000000u;   /* arm_bus — как устройства видят нашу память */
u8 arm_low[0x4000] __attribute__((aligned(16)));
static unsigned long uart_base, mbox_base, gicd, gicc;
static u32 tick_len;
#ifdef ARM_CLOUD
struct cloud_info cloud;
unsigned long arm_off;
extern int serial_on; void serial_poll(void);
#endif
static char board_name[64] = "Raspberry Pi";
const char *arm_board_name(void) { return board_name; }

#define R32(a) (*(volatile u32 *)(unsigned long)(a))

#ifdef __aarch64__
/* ---------------- страницы памяти ----------------
   39-битные адреса: L1 — 512 записей по 1 ГБ. Первые 4 ГБ — таблицами L2 (по 2 МБ),
   первые 4 МБ — по 4 КБ: страницы 0 нет (ловим NULL), код ядра — только чтение. */
static u64 l1[512] __attribute__((aligned(4096)));
static u64 l2[4][512] __attribute__((aligned(4096)));
static u64 l3[2][512] __attribute__((aligned(4096)));
extern char __text_start[], __ro_end[], __bss_end[];
#define PXN (1UL << 53)
#define UXN (1UL << 54)
#define AF  (1UL << 10)
#define ISH (3UL << 8)
#define RO  (2UL << 6)
#define EL0 (1UL << 6)
#define MT_DEV (0UL << 2)
#define MT_RAM (1UL << 2)
#define MT_NC  (2UL << 2)
#define BLK 1UL
#define TBL 3UL
#define PAGE 3UL
struct task_pt { u64 l1[512], l2[512], big[512]; };
#define TASK_PT0 ((struct task_pt *)0x6FB0000)
#define TASK_PT_OF(s) ((s) < 16 ? &TASK_PT0[s] : (struct task_pt *)(HI_TASK_MEM + 0x240000) + ((s) - 16))
static int pt_ready[TASK_MAX];
static int paging_started;

static void tlb_flush(void) { __asm__ volatile("dsb ishst; tlbi vmalle1is; dsb ish; isb"); }
void arm_dma_clean(const void *p, unsigned long len)
{
    for (unsigned long a = (unsigned long)p & ~63UL; a < (unsigned long)p + len; a += 64) __asm__ volatile("dc civac, %0" : : "r"(a));
    __asm__ volatile("dsb sy" ::: "memory");
}
void arm_dma_inval(void *p, unsigned long len) { arm_dma_clean(p, len); }
void arm_code_sync(unsigned long p, unsigned long len)
{
    for (unsigned long a = p & ~63UL; a < p + len; a += 64) __asm__ volatile("dc cvau, %0" : : "r"(a));
    __asm__ volatile("dsb ish; ic ialluis; dsb ish; isb" ::: "memory");
}

static int is_code(u64 a) { return a == 0 || a == 0x200000 || (a >= EXT_BASE && a < EXT_BASE + EXT_MAX) || (a >= EXT2_BASE && a < EXT2_BASE + EXT2_MAX); }
static u64 l2_entry(int gb, int k)                              /* 2 МБ с адреса gb*1ГБ + k*2МБ */
{
    u64 a = ((u64)gb << 30) + ((u64)k << 21);
    u64 ram_end = (u64)arm_mem_mb << 20;
#ifdef ARM_CLOUD
    if (a >= ram_end + CLOUD_TOP) return 0;                     /* дальше — только то, что откроет arm_map */
    return arm_pa(a) | BLK | MT_RAM | AF | ISH | UXN | (is_code(a) ? 0 : PXN);
#endif
    u64 dev = arm_board == 5 ? 0xFFFFFFFFFFUL : arm_periph;     /* у Pi 5 устройства — выше 4 ГБ */
    if (arm_board == 4) dev = 0xFC000000UL;
    if (a >= dev) return a | BLK | MT_DEV | AF | PXN | UXN;
    if (a >= ram_end) return a | BLK | MT_NC | AF | ISH | PXN | UXN;   /* память видеоядра: кадровый буфер */
    return a | BLK | MT_RAM | AF | ISH | UXN | (is_code(a) ? 0 : PXN);
}
static void mmu_on(void)
{
    for (int g = 0; g < 4; g++) {
        for (int k = 0; k < 512; k++) l2[g][k] = l2_entry(g, k);
        l1[g] = arm_pa(l2[g]) | TBL;
    }
    for (int i = 0; i < 1024; i++) {
        u64 a = (u64)i * 4096, f = PAGE | MT_RAM | AF | ISH | UXN;
        if (a >= (u64)__text_start && a < (u64)__ro_end) f |= RO; else f |= PXN;
        l3[i >> 9][i & 511] = arm_pa(a) | f;
    }
    l2[0][0] = arm_pa(l3[0]) | TBL;
    l2[0][1] = arm_pa(l3[1]) | TBL;
    if (arm_board == 5) {
        l1[0x40] = (0x40UL << 30) | BLK | MT_DEV | AF | PXN | UXN;      /* 0x10_00FF_F000: SD-карта */
        l1[0x41] = (0x41UL << 30) | BLK | MT_DEV | AF | PXN | UXN;      /* 0x10_4000_0000: UART, почта, GIC */
        for (int k = 0x7C; k < 0x80; k++) l1[k] = ((u64)k << 30) | BLK | MT_DEV | AF | PXN | UXN;   /* PCIe: чип RP1 */
    }
    if (arm_board == 4) for (int k = 0x18; k < 0x1A; k++) l1[k] = ((u64)k << 30) | BLK | MT_DEV | AF | PXN | UXN;   /* PCIe: USB 3 */
    if (arm_board == 4 || arm_board == 5) l1[2] = (arm_board == 4 ? 0x600000000UL : 0x1F00000000UL) | BLK | MT_DEV | AF | PXN | UXN;   /* то же окно PCIe — по адресу 2 ГБ: драйверы общие с 32-битными */
    u64 mair = 0x00UL | 0xFFUL << 8 | 0x44UL << 16;
    u64 tcr = 25UL | 1UL << 8 | 1UL << 10 | 3UL << 12 | 1UL << 23 | 2UL << 32;    /* T0SZ 25, кэш, TTBR1 выкл., 40 бит */
#ifdef ARM_CLOUD
    { u64 p; __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(p)); p &= 15; tcr = (tcr & ~(7UL << 32)) | (p > 5 ? 5 : p) << 32; }   /* сколько бит адреса умеет процессор */
#endif
    __asm__ volatile("msr mair_el1, %0; msr tcr_el1, %1; msr ttbr0_el1, %2; isb; tlbi vmalle1; ic iallu; dsb sy; isb"
                     : : "r"(mair), "r"(tcr), "r"(arm_pa(l1)));
    u64 s;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(s));
    s |= 1UL | 1UL << 2 | 1UL << 12 | 1UL << 23 | 1UL << 14 | 1UL << 15 | 1UL << 26;   /* MMU, кэши, SPAN; программам — таймер и кэш */
    s &= ~(1UL << 1 | 1UL << 19);                                /* невыровненные — можно (как на x86); WXN выкл. */
    __asm__ volatile("msr sctlr_el1, %0; isb" : : "r"(s));
    paging_started = 1;
}

#ifdef ARM_CLOUD
/* Регистры устройств лежат где угодно, даже выше 512 ГБ: открываем их окнами по 2 МБ с адреса 3 ГБ */
unsigned long arm_map(unsigned long phys, int plain)
{
    static u64 at[512]; static int n;
    u64 b = phys & ~0x1FFFFFUL;
    for (int i = 0; i < n; i++) if (at[i] == (b | plain)) return 0xC0000000UL + ((u64)i << 21) + (phys & 0x1FFFFF);
    if (n == 512) { klog("arm_map: no more windows"); return 0xC0000000UL; }
    l2[3][n] = b | BLK | (plain ? MT_NC | ISH : MT_DEV) | AF | PXN | UXN;
    at[n] = b | plain;
    __asm__ volatile("dsb ishst; isb");
    return 0xC0000000UL + ((u64)n++ << 21) + (phys & 0x1FFFFF);
}
#endif
static volatile int probing;                                     /* 1 — осторожно читаем: устройства может не быть */
void arm_map_nc(unsigned long a)
{
    arm_dma_clean((void *)a, 0x200000);
    l2[0][a >> 21] = a | BLK | MT_NC | AF | ISH | PXN | UXN;
    for (int s = 0; s < TASK_MAX; s++) if (pt_ready[s]) TASK_PT_OF(s)->l2[a >> 21] = l2[0][a >> 21];
    tlb_flush();
}
int arm_pi4_real(void)                                           /* настоящая Pi 4: у PCIe есть номер версии */
{
    probing = 1;
    u32 v = R32(0xFD50406CUL);
    arm_barrier();
    int ok = probing == 1;                                       /* 2 — устройства нет: чтение дало ошибку (arm_trap) */
    probing = 0;
    return ok && v != 0 && v != 0xFFFFFFFFu;
}
int  himem_ok(void) { return 1024 + BOOT_MEM_KB >= 96 * 1024; }
int  paging_nx(void) { return 1; }
void paging_init(void) { }                                       /* страницы уже включены в arm_start */
u32  paging_kernel_dir(void) { return (u32)(u64)l1; }
u32  paging_slot_dir_of(int t) { return (u32)(u64)TASK_PT_OF(t)->l1; }
static u64 slot_entry(u32 phys) { return arm_pa(phys) | BLK | MT_RAM | AF | ISH | EL0 | PXN; }
u32 paging_slot_dir(int task, u32 phys)
{
    struct task_pt *t = TASK_PT_OF(task);
    memcpy(t->l1, l1, 4096);
    memcpy(t->l2, l2[0], 4096);
    t->l1[0] = arm_pa(t->l2) | TBL;
    t->l2[2] = slot_entry(phys);
    t->l2[3] = slot_entry(phys + 0x200000);
    pt_ready[task] = 1;
    tlb_flush();
    return (u32)(u64)t->l1;
}
void paging_slot_map(int task, u32 phys)
{
    struct task_pt *t = TASK_PT_OF(task);
    t->l2[2] = phys ? slot_entry(phys) : 0;
    t->l2[3] = phys ? slot_entry(phys + 0x200000) : 0;
    tlb_flush();
}
void paging_switch(u32 dir) { __asm__ volatile("dsb ish; msr ttbr0_el1, %0; isb" : : "r"(arm_pa(dir))); tlb_flush(); }
void paging_big_map(int task, u32 phys, u32 size)                /* большая программа: адреса 1..2 ГБ */
{
    struct task_pt *t = TASK_PT_OF(task);
    if (!size) { t->l1[1] = l1[1]; tlb_flush(); return; }
    memset(t->big, 0, 4096);
    for (u32 k = 0; k < (size + 0x1FFFFF) / 0x200000 && k < 512; k++) t->big[k] = slot_entry(phys + k * 0x200000);
    t->l1[1] = arm_pa(t->big) | TBL;
    tlb_flush();
}
void paging_big_hi(u32 a, u32 b, u32 c) { (void)a; (void)b; (void)c; }
void paging_map_4mb(u32 phys) { (void)phys; }
void paging_map_wc(u32 phys) { (void)phys; }
void paging_pat(void) { }
int  paging_smep(void) { return 0; }
void user_access(int on) { (void)on; }
void paging_map_4mb_nc(u32 phys) { (void)phys; }
u32 paging_high(u32 lo, u32 hi) { return 0; }                /* (4.7) карт PCI здесь нет */
void paging_exec(unsigned long a, unsigned long len)
{
    for (u64 p = a & ~0x1FFFFFUL; p < a + len; p += 0x200000) {
        l2[p >> 30][(p >> 21) & 511] &= ~PXN;
        for (int s = 0; s < TASK_MAX; s++) if (pt_ready[s] && p < 0x40000000UL) TASK_PT_OF(s)->l2[p >> 21] &= ~PXN;
    }
    tlb_flush();
    arm_code_sync(a, len);
}
u32 paging_fault_address(void) { u64 a; __asm__ volatile("mrs %0, far_el1" : "=r"(a)); return a >> 32 ? 0xFFFFFFFFu : (u32)a; }
u32 paging_readonly_kb(void) { return (u32)((__ro_end - __text_start) / 1024); }

#endif

/* ---------------- последовательный порт (PL011): ножки 8 и 10, 115200 ---------------- */
static void uart_init(void)
{
#ifdef ARM_CLOUD
    if (uart_base && !cloud.uart_kind) R32(uart_base + 0x30) |= 0x301;
    return;
#endif
    if (arm_board != 5) {
        u32 v = R32(arm_periph + 0x200004);                      /* GPIO 14, 15 -> ALT0 (TXD0, RXD0) */
        v &= ~(7u << 12 | 7u << 15); v |= 4u << 12 | 4u << 15;
        R32(arm_periph + 0x200004) = v;
        R32(uart_base + 0x30) = 0;
        R32(uart_base + 0x24) = 26; R32(uart_base + 0x28) = 3;   /* 48 МГц / 16 / 115200 */
        R32(uart_base + 0x2C) = 3 << 5 | 1 << 4;                 /* 8 бит, очередь */
        R32(uart_base + 0x30) = 0x301;
    }
}
void arm_uart_putc(char c)
{
#ifdef ARM_CLOUD
    if (!uart_base) return;
    if (cloud.uart_kind) {                                       /* 16550 */
        volatile u8 *p = (volatile u8 *)uart_base; u32 k = cloud.uart_step;
        for (int i = 0; i < 200000 && !(p[5 * k] & 0x20); i++) ;
        p[0] = (u8)c;
        return;
    }
#endif
    for (int i = 0; i < 200000 && (R32(uart_base + 0x18) & 0x20); i++) ;
    R32(uart_base) = (u8)c;
}
static int uart_getc(void) { return R32(uart_base + 0x18) & 0x10 ? -1 : (int)(R32(uart_base) & 0xFF); }
void arm_console_out(char c) { if (c == '\n') arm_uart_putc('\r'); if ((u8)c < 0x80 || c == '\n') arm_uart_putc(c); else arm_uart_putc('?'); }
static void uart_poll(void)                                      /* клавиатура по проводу: буквы и стрелки терминала */
{
    static int esc, num;
    for (int n = 0, c; n < 16 && (c = uart_getc()) >= 0; n++) {
        if (esc == 1) { if (c == '[' || c == 'O') { esc = 2; num = 0; continue; } kbd_inject(27); esc = 0; }
        else if (esc == 2) {
            if (c >= '0' && c <= '9') { num = num * 10 + c - '0'; continue; }
            esc = 0;
            int k = c == 'A' ? KEY_UP : c == 'B' ? KEY_DOWN : c == 'C' ? KEY_RIGHT : c == 'D' ? KEY_LEFT : c == 'H' ? KEY_HOME : c == 'F' ? KEY_END
                  : c == '~' && num == 3 ? KEY_DELETE : c == '~' && num == 5 ? KEY_PGUP : c == '~' && num == 6 ? KEY_PGDN : 0;
            if (k) kbd_inject(k);
            continue;
        }
        if (c == 27) { esc = 1; continue; }
        kbd_inject(c == '\r' ? '\n' : c == 127 ? '\b' : c);
    }
    static int idle; if (esc == 1) { if (++idle > 10) { kbd_inject(27); esc = 0; idle = 0; } } else idle = 0;
}

/* ---------------- "почтовый ящик": просьбы к прошивке Pi ---------------- */
static volatile u32 mb[40] __attribute__((aligned(64)));
static int mbox_call(void)
{
    arm_dma_clean((void *)mb, sizeof(mb));
    u32 a = (u32)(unsigned long)mb;
    if (arm_board != 5) a |= arm_bus;                        /* адрес для видеоядра: мимо его кэша */
    for (int i = 0; i < 10000000 && (R32(mbox_base + 0x18) & 0x80000000u); i++) ;
    R32(mbox_base + 0x20) = a | 8;
    for (int i = 0; i < 100000000; i++) {
        if (R32(mbox_base + 0x18) & 0x40000000u) continue;
        if (R32(mbox_base) == (a | 8)) { arm_dma_clean((void *)mb, sizeof(mb)); return mb[1] == 0x80000000u; }
    }
    return 0;
}
int arm_prop(u32 tag, u32 *v, int in, int total)                 /* одна просьба: in слов туда, total — место под ответ */
{
    mb[0] = (6 + total) * 4; mb[1] = 0; mb[2] = tag; mb[3] = total * 4; mb[4] = 0;
    for (int i = 0; i < total; i++) mb[5 + i] = i < in ? v[i] : 0;
    mb[5 + total] = 0;
    if (!mbox_call() || !(mb[4] & 0x80000000u)) return 0;
    for (int i = 0; i < total; i++) v[i] = mb[5 + i];
    return 1;
}
static int fb_ask(u32 w, u32 h, u32 *fb, u32 *size, u32 *pitch)
{
    u32 i = 1;
    mb[i++] = 0;
    mb[i++] = 0x48003; mb[i++] = 8; mb[i++] = 0; mb[i++] = w; mb[i++] = h;
    mb[i++] = 0x48004; mb[i++] = 8; mb[i++] = 0; mb[i++] = w; mb[i++] = h;
    mb[i++] = 0x48005; mb[i++] = 4; mb[i++] = 0; mb[i++] = 32;
    mb[i++] = 0x48006; mb[i++] = 4; mb[i++] = 0; mb[i++] = 0;    /* порядок: синий — младший байт, как у ПК */
    u32 fbi = i + 3;
    mb[i++] = 0x40001; mb[i++] = 8; mb[i++] = 0; mb[i++] = 4096; mb[i++] = 0;
    u32 pi = i + 3;
    mb[i++] = 0x40008; mb[i++] = 4; mb[i++] = 0; mb[i++] = 0;
    mb[i++] = 0;
    mb[0] = i * 4;
    if (!mbox_call() || !mb[fbi]) return 0;
    *fb = mb[fbi] & 0x3FFFFFFF; *size = mb[fbi + 1]; *pitch = mb[pi];
    return 1;
}
static void screen_start(void)
{
    u32 v[2] = { 0, 0 }, w = 1024, h = 768, fb, size, pitch;
    if (arm_prop(0x40003, v, 0, 2) && v[0] >= 800 && v[1] >= 600) { w = v[0]; h = v[1]; }
    if (w > 1920 || h > 1200) { w = 1920; h = 1080; }
    if (!fb_ask(w, h, &fb, &size, &pitch) || pitch != w * 4) {
        w = 1280; h = 720;                                       /* 1366 и похожие: строка не кратна — берём 1280x720 */
        if (!fb_ask(w, h, &fb, &size, &pitch) || pitch != w * 4) return;
    }
    u32 *b = (u32 *)ARM_LOW(0x520);                              /* как будто загрузчик ПК нашёл экран VESA */
    b[0] = 0x21454256; b[1] = fb;
    ((u16 *)b)[4] = w; ((u16 *)b)[5] = h; ((u16 *)b)[6] = pitch;
    b[4] = size;
}

/* ---------------- прерывания и таймер ---------------- */
void (*timer_hook)(void), (*timer_hook2)(void), (*timer_hook3)(void), (*timer_hook4)(void);
static volatile u32 ticks;
u32 timer_ticks(void) { return ticks; }
void sleep_ms(u32 ms) { task_sleep_until(ticks + (ms * TIMER_HZ + 999) / 1000); }
static void tick_work(void)                                     /* 100 раз в секунду */
{
    ticks++;
#ifdef ARM_CLOUD
    if (serial_on) serial_poll();
#else
    uart_poll();
#endif
    if (timer_hook) timer_hook();
    if (timer_hook2) timer_hook2();
    if (timer_hook3) timer_hook3();
    if (timer_hook4) timer_hook4();
}
#ifdef ARM_CLOUD
#define TIRQ cloud.timer_irq
#define TCTL "cntv_ctl_el0"
#define TVAL "cntv_tval_el0"
static void gic3_init(void)                                      /* GICv3: у каждого процессора своя часть (GICR), остальное — регистры ICC */
{
    u64 v, me;
    __asm__ volatile("mrs %0, S3_0_C12_C12_5; orr %0, %0, #1; msr S3_0_C12_C12_5, %0; isb" : "=&r"(v));   /* ICC_SRE_EL1 */
    R32(gicd) = 0x12;                                            /* группа 1, адреса процессоров — новые */
    for (int i = 0; i < 1000000 && (R32(gicd) & 1u << 31); i++) ;
    int lines = ((R32(gicd + 4) & 31) + 1);
    for (int i = 1; i < lines; i++) R32(gicd + 0x180 + i * 4) = 0xFFFFFFFF;   /* устройства опрашиваем сами */
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(me));
    u32 aff = (u32)(me & 0xFFFFFF) | (u32)(me >> 32 & 0xFF) << 24;
    unsigned long r = 0;
    for (u64 o = 0; o < cloud.gicr_len; ) {
        unsigned long p = arm_map(cloud.gicr + o, 0);
        u32 lo = R32(p + 8);
        if (R32(p + 12) == aff) { r = p; break; }
        if (lo & 16) break;                                      /* последний */
        o += lo & 2 ? 0x40000 : 0x20000;
    }
    if (!r) { klog("GICv3: our processor is not in the list"); r = arm_map(cloud.gicr, 0); }
    R32(r + 0x14) &= ~2u;                                        /* проснись */
    for (int i = 0; i < 1000000 && (R32(r + 0x14) & 4); i++) ;
    r += 0x10000;
    R32(r + 0x180) = 0xFFFFFFFF;
    R32(r + 0x80) = 0xFFFFFFFF; R32(r + 0xD00) = 0;              /* всё — группа 1 */
    ((volatile u8 *)(r + 0x400))[TIRQ] = 0x80;
    R32(r + 0x100) = 1u << TIRQ;
    __asm__ volatile("msr S3_0_C4_C6_0, %0; msr S3_0_C12_C12_3, xzr; msr S3_0_C12_C12_4, xzr; msr S3_0_C12_C12_7, %1; isb" : : "r"(0xFFUL), "r"(1UL));   /* PMR, BPR1, CTLR, IGRPEN1 */
}
#else
#define TIRQ 30
#define TCTL "cntp_ctl_el0"
#define TVAL "cntp_tval_el0"
#endif
#ifdef __aarch64__
static void intc_init(void)
{
#ifdef ARM_CLOUD
    if (cloud.gic_ver >= 3) { gic3_init(); return; }
#endif
    if (arm_board == 3) { R32(0x40000040) = 2; return; }         /* Pi 3: таймер ядра 0 -> IRQ */
    R32(gicd) = 0;                                               /* Pi 4 и 5: GIC-400 */
    R32(gicd + 0x100) = 1u << TIRQ;                              /* прерывание 30 — таймер */
    ((volatile u8 *)(gicd + 0x400))[TIRQ] = 0x80;
    R32(gicd) = 3;
    R32(gicc + 4) = 0xFF;
    R32(gicc) = 3;
}
void timer_init(void)
{
    u64 f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    if (!f) f = arm_board == 3 ? 19200000 : 54000000;
    tick_len = f / TIMER_HZ;
    intc_init();
    __asm__ volatile("msr cntkctl_el1, %0; isb" : : "r"(3UL));       /* программам можно читать счётчик времени */
    __asm__ volatile("msr " TVAL ", %0; msr " TCTL ", %1; isb" : : "r"((u64)tick_len), "r"(1UL));
}
u32 isr_handler(struct regs *r);
static u32 tick(struct regs *r)
{
    u32 ack = 0;
#ifdef ARM_CLOUD
    if (cloud.gic_ver >= 3) {
        u64 a;
        __asm__ volatile("mrs %0, S3_0_C12_C12_0; dsb sy" : "=r"(a));                     /* IAR1 */
        if ((a & 0xFFFFFF) >= 1020) return (u32)(u64)r;
        __asm__ volatile("msr S3_0_C12_C12_1, %0; isb" : : "r"(a));                       /* EOIR1 */
    } else
#endif
    if (arm_board != 3) { ack = R32(gicc + 0xC); if ((ack & 0x3FF) >= 1020) return (u32)(u64)r; }
    if (arm_board != 3 && gicc) R32(gicc + 0x10) = ack;
    u64 ctl;
    __asm__ volatile("mrs %0, " TCTL : "=r"(ctl));
    if (!(ctl & 4)) return (u32)(u64)r;                          /* не таймер */
#ifdef ARM_CLOUD                                                 /* хозяин мог надолго забрать процессор: следующая отметка — от прошлой, пропущенные засчитать */
    { u64 at, miss;
      __asm__ volatile("mrs %0, cntv_cval_el0" : "=r"(at));
      miss = (arm_cycles() - at) / tick_len;
      ticks += (u32)miss;
      __asm__ volatile("msr cntv_cval_el0, %0; isb" : : "r"(at + (miss + 1) * tick_len)); }
#else
    __asm__ volatile("msr " TVAL ", %0; isb" : : "r"((u64)tick_len));
#endif
    tick_work();
    r->int_no = 32;
    return isr_handler(r);                                       /* дальше — как IRQ 0 у ПК: смена задачи */
}
/* Сюда приходит всё (boot.S). kind: 0 — ошибка или svc в ядре, 1 — IRQ в ядре, 2 и 3 — то же в программе */
u32 arm_trap(struct regs *r, int kind)
{
    r->cs = kind >= 2 && kind < 4 ? 0x1B : 0x08;                 /* "кольцо" — как привык общий код */
    if (kind == 1 || kind == 3) return tick(r);
    u32 ec = (r->err_code >> 26) & 0x3F, iss = r->err_code & 0x1FFFFFF;
    if (kind <= 2 && ec == 0x15) { r->int_no = iss & 0xFFFF; return isr_handler(r); }   /* svc #0x80 / #0x81 */
    if (probing == 1 && ec == 0x25) { probing = 2; r->eip += 4; return (u32)(u64)r; }
    if ((ec == 0x20 || ec == 0x21 || ec == 0x24 || ec == 0x25) && (iss & 0x3F) < 0x10) {
        u32 wr = ec >= 0x24 && (iss >> 6 & 1), prot = (iss & 0x3C) >= 0xC;
        r->int_no = 14;
        r->err_code = prot | wr << 1 | (kind == 2 ? 4 : 0);
    } else { r->int_no = kind >= 8 || ec == 0x20 || ec == 0x21 || ec == 0x24 || ec == 0x25 ? 18 : ec == 0x22 || ec == 0x26 ? 17 : ec == 0x2C ? 16 : 6; r->err_code = (ec << 16) | (iss & 0xFFFF); }
    return isr_handler(r);
}

#else
#include "cpu32.inc"
#endif

/* ---------------- часы: у Pi нет батарейки — время сборки, потом сверка с интернетом ---------------- */
static u32 clk_base = BUILD_ID, clk_tick;
static int days_in(int y, int m) { static const u8 d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return d[m - 1] + (m == 2 && (y % 4 == 0 && (y % 100 || y % 400 == 0))); }
void rtc_read(struct datetime *t)
{
    u32 s = clk_base + (ticks - clk_tick) / TIMER_HZ, d = s / 86400; s %= 86400;
    t->hour = s / 3600; t->min = s / 60 % 60; t->sec = s % 60;
    int y = 1970, m = 1;
    for (;;) { u32 n = 365 + (y % 4 == 0 && (y % 100 || y % 400 == 0)); if (d < n) break; d -= n; y++; }
    while (d >= (u32)days_in(y, m)) d -= days_in(y, m++);
    t->year = y; t->month = m; t->day = d + 1;
}
void rtc_write(const struct datetime *t)
{
    u32 d = 0;
    for (int y = 1970; y < t->year; y++) d += 365 + (y % 4 == 0 && (y % 100 || y % 400 == 0));
    for (int m = 1; m < t->month; m++) d += days_in(t->year, m);
    d += t->day - 1;
    clk_base = d * 86400 + t->hour * 3600 + t->min * 60 + t->sec; clk_tick = ticks;
}

/* ---------------- порты x86, которых на Pi нет ---------------- */
#ifdef ARM_CLOUD
static void psci(u32 what)                                       /* просьба к хозяину: 0x84000008 — выключить, 0x84000009 — перезагрузить */
{
    register u64 x0 __asm__("x0") = what;
    if (cloud.psci_hvc) __asm__ volatile("hvc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
    else __asm__ volatile("smc #0" : "+r"(x0) :: "x1", "x2", "x3", "memory");
}
/* Случайность: у процессора генератора нет. Берём числа прошивки и время обращений к порту —
   за каждым стоит выход к хозяину, и длится он каждый раз по-разному. Дальше всё смешивает SHA-256 (crypto.c). */
u32 arm_entropy(void)
{
    static u32 n;
    u64 *s = (u64 *)&cloud.seed[n++ & 7], v = *s;
    for (int i = 0; i < 12; i++) {
        u64 a = arm_cycles();
        if (uart_base) (void)R32(uart_base + (cloud.uart_kind ? 4 : 0x18));
        v = (v << 13 | v >> 51) * 0x9E3779B97F4A7C15UL ^ (arm_cycles() - a) ^ a << 32;
    }
    *s = v;
    return (u32)(v >> 32) ^ (u32)v;
}
#endif
static void pi_reset(void)
{
#ifdef ARM_CLOUD
    psci(0x84000009);
    for (;;) ;
#endif
    unsigned long pm = arm_board == 5 ? 0x107D200000UL : arm_periph + 0x100000;
    R32(pm + 0x24) = 0x5A000000 | 10;
    R32(pm + 0x1C) = 0x5A000020;
    for (;;) ;
}
void arm_out(u16 port, u32 v, int size)
{
    (void)size;
#ifdef ARM_CLOUD                                                 /* порт COM1 ПК -> порт облака */
    static int setup;
    if (port == 0x3FB) { setup = v >> 7 & 1; return; }
    if (port == 0x3F8) { if (!setup) { if (!serial_on && v == 10) arm_uart_putc('\r'); arm_uart_putc((char)v); } return; }
    if (port == 0x604 && (v & 0x2000)) psci(0x84000008);
    if (port == 0xCF8 || port >> 9 == 0x70) { cloud_out(port, v); return; }
#endif
    if (port == 0x3F8) { arm_console_out((char)v); return; }     /* журнал ядра -> последовательный порт */
    if (port == 0x64 && v == 0xFE) pi_reset();                   /* "перезагрузка контроллером клавиатуры" */
}
u32 arm_in(u16 port, int size)
{
    (void)size;
#ifdef ARM_CLOUD
    if (port == 0x3FD) {
        if (!uart_base) return 0xFF;
        if (cloud.uart_kind) return ((volatile u8 *)uart_base)[5 * cloud.uart_step] & 0x21;
        u32 f = R32(uart_base + 0x18);
        return (f & 0x20 ? 0 : 0x20) | (f & 0x10 ? 0 : 1);
    }
    if (port == 0x3F8) return uart_base ? cloud.uart_kind ? *(volatile u8 *)uart_base : R32(uart_base) & 0xFF : 0;
    if (port == 0xCFC || port >> 9 == 0x70) return cloud_in(port, size);
#endif
    if (port == 0x3FD) return 0x20;                              /* порт готов */
    if (port == 0x64 || port == 0x60) return 0;                  /* контроллера PS/2 нет: данных нет, занят — нет */
#ifdef __aarch64__
    if (port == 0x80) { u64 a = arm_cycles(), f; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f)); f /= 1000000; while (arm_cycles() - a < f) ; return 0; }   /* 1 мкс */
#else
    if (port == 0x80) { u32 a = R32(ST + 4); while (R32(ST + 4) - a < 2) ; return 0; }
#endif
    return 0xFFFFFFFFu;                                          /* как пустая шина ПК: устройства нет */
}

/* ---------------- остальное, что у x86 своё ---------------- */
void gdt_init(void) { }
void gdt_set_esp0(u32 e) { (void)e; }                            /* у ARM стек ядра остаётся в SP_EL1 сам */
void idt_hw_init(void) { }
struct uprog cpu2p[UP_MAX];                                     /* программы второго процессора: пока не используем */
void smp_init(void) { }
int  cpu_count(void) { return 1; }
void smp_run(void (*fn)(int, int), int parts) { for (int i = 0; i < parts; i++) fn(i, parts); }
int  smp_add_user(u32 d, u32 e, u32 s) { (void)d; (void)e; (void)s; return -1; }
int  smp_user_alive(int id) { (void)id; return 0; }
int  smp_user_fault(int id) { (void)id; return 0; }
int  smp_user_count(void) { return 0; }
void smp_kill_user(int id) { (void)id; }
void cmd_smp(char *a) { (void)a; kprintf("%s: %d core(s), Runix uses one for now.\n", board_name,
#ifdef ARM_CLOUD
    cloud.cpus);
#else
    arm_board == 1 ? 1 : 4);
#endif
}
void arm_cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d)
{
    static char nm[49];
    *a = *b = *c = *d = 0;
    if (leaf == 0) { *b = 0x204D5241; *d = 0x74726F43; *c = 0x20207865; }        /* "ARM Cortex  " */
    if (leaf == 0x80000000u) *a = 0x80000004u;
    if (leaf == 0x80000001u) *d = (sizeof(long) == 8 ? 1u << 29 : 0) | 1u << 20;                            /* 64 бита, NX */
    if (leaf >= 0x80000002u && leaf <= 0x80000004u) {
        memset(nm, 0, sizeof(nm));
        if (arm_board == 6) ksprintf(nm, "%s", board_name);
        else if (arm_board == 1) ksprintf(nm, "%s, ARM1176", board_name); else ksprintf(nm, "%s, ARM Cortex-A%d", board_name, arm_board == 2 ? 7 : arm_board == 3 ? 53 : arm_board == 4 ? 72 : 76);
        u32 *p = (u32 *)(nm + (leaf - 0x80000002u) * 16);
        *a = p[0]; *b = p[1]; *c = p[2]; *d = p[3];
    }
}

/* ---------------- математика (на ПК её считает сопроцессор) ---------------- */
double arm_sin(double x)
{
    const double PI = 3.14159265358979323846;
    double n = arm_floor(x / PI + 0.5); x -= n * 3.14159265358979311600; x -= n * 1.2246467991473532e-16;
    double s = x * x, r = x, t = x;
    for (int k = 1; k < 12; k++) { t *= -s / ((2 * k) * (2 * k + 1)); r += t; }
    return ((long)n & 1) ? -r : r;
}
double arm_cos(double x)
{
    const double PI = 3.14159265358979323846;
    double n = arm_floor(x / PI + 0.5); x -= n * 3.14159265358979311600; x -= n * 1.2246467991473532e-16;
    double s = x * x, r = 1, t = 1;
    for (int k = 1; k < 12; k++) { t *= -s / ((2 * k - 1) * (2 * k)); r += t; }
    return ((long)n & 1) ? -r : r;
}
double arm_atan(double x)
{
    if (x < 0) return -arm_atan(-x);
    if (x > 1) return 1.57079632679489661923 - arm_atan(1 / x);
    double add = 0;
    if (x > 0.41421356237309503) { x = (x - 1) / (x + 1); add = 0.78539816339744830962; }
    double s = x * x, r = 0, t = x;
    for (int k = 0; k < 24; k++) { r += (k & 1 ? -t : t) / (2 * k + 1); t *= s; }
    return add + r;
}
double arm_ln(double x)
{
    if (x <= 0) return x == 0 ? -1.0 / 0.0 : 0.0 / 0.0;
    union { double d; u64 u; } v = { x };
    int e = (int)(v.u >> 52 & 0x7FF) - 1023;
    v.u = (v.u & 0xFFFFFFFFFFFFFULL) | 1023ULL << 52;
    if (v.d > 1.41421356237309505) { v.d /= 2; e++; }
    double y = (v.d - 1) / (v.d + 1), s = y * y, r = 0, t = y;
    for (int k = 0; k < 16; k++) { r += t / (2 * k + 1); t *= s; }
    return 2 * r + e * 0.69314718055994530942;
}
double arm_exp2(double x)
{
    if (x > 1023) return 1.0 / 0.0;
    if (x < -1022) return 0;
    double n = arm_floor(x + 0.5), f = (x - n) * 0.69314718055994530942, r = 1, t = 1;
    for (int k = 1; k < 18; k++) { t *= f / k; r += t; }
    union { double d; u64 u; } v; v.u = (u64)((long)n + 1023) << 52;
    return r * v.d;
}

/* ---------------- самое начало (boot.S): кэша и страниц ещё нет ---------------- */
void kmain(void);
#ifdef ARM_CLOUD
static void cloud_start(const struct cloud_info *c)              /* облако: всё, что нужно, уже узнал загрузчик UEFI */
{
    extern const u8 arm_font16[4096];
    u64 midr;
    cloud = *c;
    arm_off = c->base; arm_board = 6; arm_mem_mb = c->mem_mb;
    arm_periph = 0xFFFFFFFFFFUL;
    if (cloud.epoch) clk_base = (u32)cloud.epoch;
    if (!cloud.timer_irq || cloud.timer_irq > 31) cloud.timer_irq = 27;
    mmu_on();
    if (cloud.uart) uart_base = arm_map(cloud.uart, 0);
    uart_init();
    gicd = arm_map(cloud.gicd, 0);
    if (cloud.gic_ver < 3) gicc = arm_map(cloud.gicc, 0);
    __asm__ volatile("mrs %0, midr_el1" : "=r"(midr));
    u32 imp = midr >> 24 & 0xFF, part = midr >> 4 & 0xFFF;
    ksprintf(board_name, "ARM cloud machine, %s", imp == 0xC0 ? "Ampere" : part == 0xD0C ? "Neoverse-N1" : part == 0xD40 ? "Neoverse-V1" : part == 0xD49 ? "Neoverse-N2" : "64-bit ARM");
    memcpy((void *)ARM_LOW(0x3000), arm_font16, 4096);
    if (cloud.fb && cloud.fb_w >= 640 && cloud.fb_h >= 480) {
        u32 size = cloud.fb_pitch * cloud.fb_h, va = 0;
        for (u32 o = 0; o < size + 0x200000; o += 0x200000) { u32 w = (u32)arm_map((cloud.fb & ~0x1FFFFFUL) + o, 1); if (!o) va = w; }
        u32 *b = (u32 *)ARM_LOW(0x520);
        b[0] = 0x21454256; b[1] = va + (u32)(cloud.fb & 0x1FFFFF);
        ((u16 *)b)[4] = cloud.fb_w; ((u16 *)b)[5] = cloud.fb_h; ((u16 *)b)[6] = cloud.fb_pitch;
        b[4] = size;
    }
    *(u32 *)ARM_LOW(0x504) = (arm_mem_mb - 1) * 1024;
    *(u32 *)ARM_LOW(0x508) = 0x4C425355u;                        /* 'USBL': запасная система уже в памяти */
    kmain();
}
#endif
void arm_start(unsigned long dtb)
{
    (void)dtb;
#ifdef ARM_CLOUD
    cloud_start((const struct cloud_info *)dtb);
#endif
#ifdef __aarch64__
    u64 midr;
    __asm__ volatile("mrs %0, midr_el1" : "=r"(midr));
    u32 part = midr >> 4 & 0xFFF;
    if (part == 0xD0B) { arm_board = 5; arm_periph = 0x107C000000UL; uart_base = 0x107D001000UL; mbox_base = 0x107C013880UL; gicd = 0x107FFF9000UL; gicc = 0x107FFFA000UL; }
    else if (part == 0xD08) { arm_board = 4; arm_periph = 0xFE000000UL; uart_base = arm_periph + 0x201000; mbox_base = arm_periph + 0xB880; gicd = 0xFF841000UL; gicc = 0xFF842000UL; }
    else { arm_board = 3; arm_periph = 0x3F000000UL; uart_base = arm_periph + 0x201000; mbox_base = arm_periph + 0xB880; }
#else
    u32 midr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 0" : "=r"(midr));
    if ((midr >> 4 & 0xFFF) == 0xB76) { arm_board = 1; arm_periph = 0x20000000; arm_bus = 0x40000000; }   /* Pi 1, Zero */
    else { arm_board = 2; arm_periph = 0x3F000000; }                                                  /* Pi 2 */
    uart_base = arm_periph + 0x201000; mbox_base = arm_periph + 0xB880;
#endif
    extern const u8 arm_font16[4096];
    for (int i = 0; i < 4096; i++) ((volatile u8 *)ARM_LOW(0x3000))[i] = arm_font16[i];
    uart_init();
    u32 v[2] = { 0, 0 };
    if (arm_prop(0x10005, v, 0, 2) && v[1] >= 64u << 20) arm_mem_mb = (v[0] + v[1]) >> 20;   /* память процессора (без видеоядра) */
    if (arm_mem_mb > 944) arm_mem_mb = 944;
    mmu_on();
    v[0] = 0;
    if (arm_prop(0x10002, v, 0, 1)) {                            /* "номер модели" */
        static const char *const nm[] = { "A", "B", "A+", "B+", "2B", "Alpha", "CM1", "?", "3B", "Zero", "CM3", "?", "Zero W", "3B+", "3A+", "?", "CM3+", "4B", "Zero 2 W", "400", "CM4", "CM4S", "?", "5", "CM5", "500", "CM5 Lite" };
        u32 ty = v[0] >> 4 & 0xFF;
        ksprintf(board_name, "Raspberry Pi %s", (v[0] >> 23 & 1) && ty < sizeof(nm) / sizeof(nm[0]) ? nm[ty] : arm_board == 1 ? "1" : arm_board == 2 ? "2" : arm_board == 3 ? "3" : arm_board == 4 ? "4" : "5");
    }
    screen_start();
    *(u32 *)ARM_LOW(0x504) = (arm_mem_mb - 1) * 1024;            /* память выше 1 МБ, КБ */
    *(u32 *)ARM_LOW(0x508) = 0x4C425355u;                        /* 'USBL': система уже в памяти */
    kmain();
}

int arm_usb_has(const char *info, const char *what)
{
    int n = strlen(what);
    for (; *info; info++) if (!memcmp(info, what, n)) return 1;
    return 0;
}
