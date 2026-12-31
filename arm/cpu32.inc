/* ============================================================
   arm/cpu32.inc — процессор старых Pi (32 бита): ARM1176 (Pi 1, Zero) и
   Cortex-A7 (Pi 2). Часть hal.c: страницы, таймер, прерывания, ошибки.

   Страницы: одна таблица на всех — 4096 записей по 1 МБ, первые 4 МБ —
   по 4 КБ. У задачи со своей программой меняем только записи 4..7
   (адреса 4..8 МБ) и, для большой программы, с 1 ГБ.
   Таймер — системный, 1 МГц: он есть и в Pi 1 (у ARMv6 своего нет).
   ============================================================ */
#define CP(v, n, m, o) __asm__ volatile("mcr p15, 0, %0, c" #n ", c" #m ", " #o : : "r"(v) : "memory")
static u32 pt1[4096] __attribute__((aligned(16384)));
static u32 pt2[4][256] __attribute__((aligned(1024)));
extern char __text_start[], __ro_end[], __bss_end[];
#define S_RAM (1u << 12 | 3u << 2 | 2)      /* секция: память с кэшем */
#define S_NC  (1u << 12 | 2)                /* без кэша: кадровый буфер */
#define S_DEV (1u << 2 | 2)                 /* регистры устройств */
#define S_XN  (1u << 4)
#define S_KRN (1u << 10)
#define S_USR (3u << 10)
static u32 tslot[TASK_MAX], tbig[TASK_MAX], tbigsz[TASK_MAX], cur_tok = 1;

static void tlb_flush(void) { CP(0, 7, 10, 4); CP(0, 8, 7, 0); CP(0, 7, 5, 6); CP(0, 7, 10, 4); CP(0, 7, 5, 4); }
void arm_dma_clean(const void *p, unsigned long len)
{
    for (u32 a = (u32)p & ~31u; a < (u32)p + len; a += 32) CP(a, 7, 14, 1);
    CP(0, 7, 10, 4);
}
void arm_dma_inval(void *p, unsigned long len) { arm_dma_clean(p, len); }
void arm_code_sync(unsigned long p, unsigned long len)
{
    for (u32 a = p & ~31u; a < p + len; a += 32) CP(a, 7, 10, 1);
    CP(0, 7, 10, 4); CP(0, 7, 5, 0); CP(0, 7, 5, 6); CP(0, 7, 10, 4); CP(0, 7, 5, 4);
}
static u32 base_entry(u32 mb)
{
    u32 a = mb << 20;
    if (a >= arm_periph) return a < arm_periph + 0x1000000 || (a >= 0x40000000 && a < 0x40100000) ? a | S_DEV | S_KRN | S_XN : 0;
    if (mb >= arm_mem_mb) return a | S_NC | S_KRN | S_XN;
    int code = (a >= EXT_BASE && a < EXT_BASE + EXT_MAX) || (a >= EXT2_BASE && a < EXT2_BASE + EXT2_MAX);
    return a | S_RAM | S_KRN | (code ? 0 : S_XN);
}
static void mmu_on(void)
{
    for (int i = 0; i < 4096; i++) pt1[i] = base_entry(i);
    for (int i = 0; i < 1024; i++) {
        u32 a = (u32)i << 12, f = 2u | 3u << 2 | 1u << 6 | 1u << 4;             /* 4 КБ, память с кэшем, ядру — всё */
        if (a >= (u32)__text_start && a < (u32)__ro_end) f |= 1u << 9; else f |= 1;
        pt2[i >> 8][i & 255] = i ? a | f : 0;                                  /* страницы 0 нет: ловим NULL */
    }
    for (int i = 0; i < 4; i++) pt1[i] = (u32)pt2[i] | 1;
    u32 r;
    if (arm_board == 1) CP(0, 7, 7, 0);                                        /* ARM1176: кэш пуст */
    else { __asm__ volatile("mrc p15, 0, %0, c1, c0, 1" : "=r"(r)); if (!(r & 0x40)) CP(r | 0x40, 1, 0, 1); }   /* A7: бит SMP — иначе кэш не работает */
    CP(0, 7, 5, 0); CP(0, 7, 10, 4);
    CP(0, 2, 0, 2);
    CP((u32)pt1, 2, 0, 0);
    CP(1, 3, 0, 0);                                                            /* домен 0 — по правам */
    CP(0, 8, 7, 0); CP(0, 7, 10, 4); CP(0, 7, 5, 4);
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(r));
    r |= 1 | 1u << 2 | 1u << 11 | 1u << 12 | 1u << 22 | 1u << 23;              /* страницы, кэши, предсказание, невыровненные — можно, таблицы ARMv6 */
    r &= ~(1u << 1 | 1u << 13 | 1u << 28 | 1u << 29);
    CP(r, 1, 0, 0);
    CP(0, 7, 5, 4);
}
void arm_map_nc(unsigned long a) { (void)a; }                                  /* xHCI — только у Pi 4 и 5 */
int  arm_pi4_real(void) { return 0; }
int  himem_ok(void) { return 1024 + BOOT_MEM_KB >= 96 * 1024; }
int  paging_nx(void) { return 1; }
void paging_init(void) { }
u32  paging_kernel_dir(void) { return 1; }                                     /* "каталог" — просто номер: 1 — ядро, t + 2 — задача t */
u32  paging_slot_dir_of(int t) { return t + 2; }
static void apply(int tok)
{
    static int big_was;
    for (int i = 0; i < 4; i++) pt1[4 + i] = tok < 2 ? base_entry(4 + i) : tslot[tok - 2] ? (tslot[tok - 2] + ((u32)i << 20)) | S_RAM | S_USR : 0;
    arm_dma_clean(&pt1[4], 16);
    int big = tok >= 2 && tbigsz[tok - 2];
    if (big || big_was) {
        u32 n = big ? (tbigsz[tok - 2] + 0xFFFFF) >> 20 : 0;
        for (u32 i = 0; i < 1024; i++) pt1[1024 + i] = i < n ? (tbig[tok - 2] + (i << 20)) | S_RAM | S_USR : big ? 0 : base_entry(1024 + i);
        arm_dma_clean(&pt1[1024], 4096);
        big_was = big;
    }
    tlb_flush();
}
u32 paging_slot_dir(int task, u32 phys) { tslot[task] = phys; tbigsz[task] = 0; if (cur_tok == (u32)task + 2) apply(cur_tok); return task + 2; }
void paging_slot_map(int task, u32 phys) { tslot[task] = phys; if (cur_tok == (u32)task + 2) apply(cur_tok); }
void paging_switch(u32 dir) { if (dir == cur_tok) return; unsigned long f = arm_irq_save(); cur_tok = dir; apply(dir); if (f) irq_on(); }
void paging_big_map(int task, u32 phys, u32 size) { tbig[task] = phys; tbigsz[task] = size; if (cur_tok == (u32)task + 2) apply(cur_tok); }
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
    for (u32 i = a >> 20; i <= (a + len - 1) >> 20; i++) { if (i >= 4) { pt1[i] &= ~S_XN; arm_dma_clean(&pt1[i], 4); } }
    tlb_flush();
    arm_code_sync(a, len);
}
static u32 fault_addr;
u32 paging_fault_address(void) { return fault_addr; }
u32 paging_readonly_kb(void) { return (u32)(__ro_end - __text_start) / 1024; }

/* ---------------- таймер: системный, 1 МГц, сравнение 3 -> прерывание 3 ---------------- */
#define ST (arm_periph + 0x3000)
unsigned long long arm_cycles(void)
{
    u32 h, l;
    do { h = R32(ST + 8); l = R32(ST + 4); } while (h != R32(ST + 8));
    return (u64)h << 32 | l;
}
static u32 next_tick;
/* Таймер звонит, только когда счётчик РАВЕН отметке. Если нас задержали и счётчик успел
   её проскочить, следующий звонок был бы через 71 минуту — поэтому проверяем и ставим снова. */
static void set_tick(void)
{
    do {
        u32 now = R32(ST + 4);
        if ((int)(next_tick - now) < 100) next_tick = now + 1000000 / TIMER_HZ;   /* отстали — не догоняем */
        R32(ST + 0x18) = next_tick;
        (void)R32(ST + 0x18);                                                   /* запись дошла */
    } while ((int)(next_tick - R32(ST + 4)) <= 0 && !(R32(ST) & 8));
}
void timer_init(void)
{
    unsigned long ic = arm_periph + 0xB200;
    R32(ic + 0x1C) = 0xFFFFFFFF; R32(ic + 0x20) = 0xFFFFFFFF; R32(ic + 0x24) = 0xFF;   /* всё остальное — выключить */
    R32(ic + 0x0C) = 0;
    if (arm_board == 2) R32(0x4000000C) = 0;                                  /* Pi 2: прерывания устройств — ядру 0 */
    next_tick = R32(ST + 4) + 1000000 / TIMER_HZ;
    R32(ST) = 8;
    set_tick();
    R32(ic + 0x10) = 8;
}
u32 isr_handler(struct regs *r);
static u32 tick(struct regs *r)
{
    if (!(R32(ST) & 8)) return (u32)r;
    R32(ST) = 8;
    next_tick += 1000000 / TIMER_HZ;
    set_tick();
    tick_work();
    r->int_no = 32;
    return isr_handler(r);
}

/* Невыровненный адрес: одиночные чтения ARMv6 умеет сам, а парные и групповые
   (LDRD, LDM, VLDR...) — нет. Делаем их работу здесь по байтам. 1 — сделали */
static int fix_unaligned(struct regs *r)
{
    u32 in = *(u32 *)r->eip, *g = (u32 *)&r->eax, rn = in >> 16 & 15, rd = in >> 12 & 15;
    if (r->eflags & 0x20 || rn == 15) return 0;
    u32 *rb = rn == 13 ? ((r->eflags & 31) == 0x10 ? (u32 *)&r->useresp : 0) : rn == 14 && (r->eflags & 31) == 0x10 ? (u32 *)&r->lr_usr : &g[rn];
    if (!rb) return 0;
    u32 a = *rb, up = in >> 23 & 1, pre = in >> 24 & 1, wb = in >> 21 & 1, k = in >> 25 & 7;
    if (k == 0 && (in & 0xD0) == 0xD0 && !(in & 1 << 20)) {                    /* LDRD / STRD */
        u32 off = in & 1 << 22 ? (in >> 4 & 0xF0) | (in & 15) : g[in & 15], b = up ? a + off : a - off, at = pre ? b : a;
        if (rd > 10) return 0;
        if (in & 0x20) memcpy((void *)at, &g[rd], 8); else memcpy(&g[rd], (void *)at, 8);
        if (!pre || wb) *rb = b;
    } else if (k == 4) {                                                       /* LDM / STM */
        u32 n = __builtin_popcount(in & 0xFFFF), at = up ? a + (pre ? 4 : 0) : a - n * 4 + (pre ? 0 : 4), ld = in >> 20 & 1;
        if (in & 1 << 22 || in & 0x2000 || (!ld && in & 0x8000)) return 0;
        u32 nb = up ? a + n * 4 : a - n * 4;
        if (wb) *rb = nb;
        int user = (r->eflags & 31) == 0x10;
        for (int i = 0; i < 16; i++) if (in >> i & 1) {
            u32 *p = i == 15 ? 0 : i == 14 && user ? (u32 *)&r->lr_usr : &g[i == 14 ? 13 : i];
            if (i == 15) { memcpy((void *)&r->eip, (void *)at, 4); return 1; }
            if (ld) memcpy(p, (void *)at, 4); else memcpy((void *)at, p, 4);
            at += 4;
        }
    } else if (k == 6 && (in >> 9 & 7) == 5) {                                 /* VLDR / VSTR / VLDM / VSTM */
        u32 dbl = in >> 8 & 1, im = (in & 255) * 4, ld = in >> 20 & 1;
        u32 vd = dbl ? (rd | (in >> 18 & 16)) * 2 : rd * 2 + (in >> 22 & 1), n = pre && !wb ? (dbl ? 8 : 4) : im;
        u32 b = up ? a + im : a - im, at = pre ? b : a;
        if (vd * 4 + n > 128) return 0;
        if (ld) memcpy(&r->vfp[vd], (void *)at, n); else memcpy((void *)at, &r->vfp[vd], n);
        if (wb) *rb = b;
    } else return 0;
    r->eip += 4;
    return 1;
}
/* Сюда приходит всё (boot32.S). kind: 0 — неизвестная команда, 1 — svc, 2 — ошибка кода, 3 — данных, 4 — IRQ */
u32 arm_trap32(struct regs *r, int kind)
{
    int user = (r->eflags & 31) == 0x10;
    r->cs = user ? 0x1B : 0x08; r->ss = 0; r->err_code = 0;
    if (kind == 4) return tick(r);
    if (kind == 1) { r->int_no = *(u32 *)(r->eip - 4) & 0xFFFF; return isr_handler(r); }
    if (kind >= 2) {
        u32 st;
        if (kind == 2) { __asm__ volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(st)); fault_addr = r->eip; }
        else { __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(st)); __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(fault_addr)); }
        u32 c = (st & 15) | (st >> 6 & 16);
        if (kind == 3 && c == 1) { if (fix_unaligned(r)) return (u32)r; r->int_no = 17; r->err_code = st; return isr_handler(r); }
        if (c == 5 || c == 7 || c == 13 || c == 15) { r->int_no = 14; r->err_code = (c >= 13) | (kind == 3 && (st >> 11 & 1)) << 1 | (user ? 4 : 0); }
        else { r->int_no = 18; r->err_code = st; }
        return isr_handler(r);
    }
    r->int_no = 6;
    return isr_handler(r);
}
