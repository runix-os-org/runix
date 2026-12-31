/* ============================================================
   paging.c — защита памяти (страничная адресация).

   Когда страничная адресация включена, процессор проверяет
   КАЖДОЕ обращение к памяти по таблицам:
     каталог страниц (1024 записи) -> таблица страниц (1024 записи)
     -> страница 4 КБ.
   В каждой записи есть биты: P (страница есть), W (можно писать),
   U (можно программам, а не только ядру). Нарушение — исключение
   14 "Page fault", а в регистре CR2 — адрес, куда полезли.

   У нас адреса не меняются ("тождественное отображение":
   адрес 0x12345 — это и есть физический 0x12345), зато:
     - страница 0 (адреса 0..4095) отсутствует: обращение по
       нулевому указателю сразу ловится;
     - код ядра — только для чтения (бит WP в CR0 заставляет
       уважать это даже само ядро);
     - 4..8 МБ — место для программ (бит U), остальное — только ядру.
   Память выше 4 МБ размечаем "большими" страницами по 4 МБ.
   ============================================================ */
#include "runix.h"
/* (4.4) ускорение картинки на настоящих компьютерах: видеопамять — с "объединением записей" (write-combining).
   Обычно процессор отправляет каждую точку в видеокарту отдельно и ждёт; с этим режимом — пачками по 64 байта,
   в несколько раз быстрее. Включается таблицей PAT: запись 1 (бит PWT страницы) = WC. */
static int pat_on;
void paging_pat(void)                                          /* на каждом процессоре */
{
    u32 a, b, c, d, lo, hi;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & 1u << 16)) return;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0x277));
    __asm__ volatile("wbinvd; wrmsr; wbinvd" : : "a"((lo & ~0xFF00u) | 0x0100), "d"(hi), "c"(0x277));
    pat_on = 1;
}
/* (4.5) SMEP: ядро никогда не выполнит код со страниц программ (если процессор умеет: CPUID 7, EBX бит 7).
   Вирус не сможет подсунуть ядру свой код в памяти программы. Второй процессор берёт тот же CR4 (smp.c). */
/* (4.7) SMAP: ядро не читает и не пишет память программ, пока само не разрешит (user_access): разрешено задаче, у которой
   включён каталог программы (task_set_cr3), и ответу на её просьбу; прерываниям и драйверам — нет (isr_handler).
   UMIP: программа не узнает командами sgdt/sidt, где лежат таблицы ядра. */
static int smep_on;                             /* биты: 1 SMEP, 2 SMAP, 4 UMIP */
int paging_smep(void) { return smep_on; }
void user_access(int on)
{
    if (!(smep_on & 2)) return;                 /* старый процессор этих команд не знает */
    if (on) __asm__ volatile(".byte 0x0F,0x01,0xCB" ::: "memory", "cc");    /* stac */
    else    __asm__ volatile(".byte 0x0F,0x01,0xCA" ::: "memory", "cc");    /* clac */
}
static void smep(void)
{
    u32 a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
    if (a < 7) return;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7), "c"(0));
    smep_on = (b >> 7 & 1) | (b >> 20 & 1) << 1 | (c >> 2 & 1) << 2;
    unsigned long cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4 | (unsigned long)(b >> 7 & 1) << 20 | (b >> 20 & 1) << 21 | (c >> 2 & 1) << 11));
    user_access(0);
}
#ifdef __x86_64__
/* ============================================================
   64 бита: четыре уровня таблиц (PML4 -> PDPT -> PD -> PT).
   Первые 4 ГБ — "как есть" страницами по 2 МБ (строит entry64.asm),
   первые 2 МБ — по 4 КБ: страницы 0 нет, код ядра — только чтение.
   Программе (4..8 МБ = две записи PD0: 2 и 3) — свои копии PML4,
   PDPT и PD0; остальное (PD1..PD3) — общее с ядром.
   ============================================================ */
unsigned long pml4[512] __attribute__((aligned(4096)));
unsigned long pdpt[512] __attribute__((aligned(4096)));
unsigned long pd0[4 * 512] __attribute__((aligned(4096)));   /* 4 каталога подряд = 4 ГБ */
unsigned long pt0[512] __attribute__((aligned(4096)));
extern char __text_start[], __ro_end[];
struct task_pt { unsigned long pml4[512], pdpt[512], pd0[512]; };
#define TASK_PT0 ((struct task_pt *)0x6FB0000)                 /* 16 x 12 КБ в свободной памяти (111 МБ) */
#define TASK_PT_OF(s) ((s) < 16 ? &TASK_PT0[s] : (struct task_pt *)(HI_TASK_MEM + 0x240000) + ((s) - 16))   /* (4.3) задачи 16..31 */
static int task_pt_ready[TASK_MAX];
int himem_ok(void) { return 1024 + BOOT_MEM_KB >= 96 * 1024; }
static void flush(void) { unsigned long c; __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(c) : : "memory"); }
/* (3.3) NX — "не выполнять": данные (стек, буферы, сетевые пакеты) процессор откажется
   запускать как код. Выполнять можно только: код ядра, память ниже 1 МБ (трамплин второго
   процессора), модуль /sys/ext.bin и программы (их страницы в своих таблицах — без NX). */
static int nx_on;
int paging_nx(void) { return nx_on; }
void paging_init(void)                                         /* страницы включил entry64.asm */
{
    pt0[0] = 0;                                                /* страница 0: ловить NULL */
    u32 a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001u));
    if (d & (1u << 20)) {
        u32 lo, hi;
        __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080u));
        lo |= 1u << 11;                                        /* EFER.NXE */
        __asm__ volatile("wrmsr" : : "a"(lo), "d"(hi), "c"(0xC0000080u));
        const unsigned long NX = 1UL << 63;
        unsigned long ts = (unsigned long)__text_start, te = (unsigned long)__ro_end;
        for (int i = 256; i < 512; i++) {                      /* 1..2 МБ по 4 КБ: всё, кроме кода ядра */
            unsigned long addr = (unsigned long)i * 4096;
            if ((addr < ts || addr >= te) && pt0[i]) pt0[i] |= NX;
        }
        for (int k = 1; k < 2048; k++) {                       /* дальше страницы по 2 МБ: всё, кроме модуля */
            unsigned long addr = (unsigned long)k << 21;
            if (addr >= EXT_BASE && addr < EXT_BASE + EXT_MAX) continue;
            if (addr >= EXT2_BASE && addr < EXT2_BASE + EXT2_MAX) continue;   /* (3.6) модуль JavaScript */
            if (pd0[k] & 1) pd0[k] |= NX;
        }
        nx_on = 1;
    }
    smep();
    flush();
}
u32 paging_kernel_dir(void) { return (u32)(unsigned long)pml4; }
u32 paging_slot_dir(int task, u32 phys)
{
    struct task_pt *t = TASK_PT_OF(task);
    memcpy(t->pd0, pd0, 4096);
    t->pd0[2] = phys | 0x87;                                   /* есть, запись, программе, 2 МБ */
    t->pd0[3] = (phys + 0x200000) | 0x87;
    memset(t->pdpt, 0, 4096);
    t->pdpt[0] = (unsigned long)t->pd0 | 7;
    for (int i = 1; i < 4; i++) t->pdpt[i] = pdpt[i];
    memset(t->pml4, 0, 4096);
    t->pml4[0] = (unsigned long)t->pdpt | 7;
    task_pt_ready[task] = 1;
    return (u32)(unsigned long)t->pml4;
}
u32 paging_slot_dir_of(int task) { return task >= TASK_MAX ? task_more_table(task) : (u32)(unsigned long)TASK_PT_OF(task)->pml4; }
void paging_slot_map(int task, u32 phys)                       /* память программы: phys или 0 — "на диске" */
{
    struct task_pt *t = TASK_PT_OF(task);
    t->pd0[2] = phys ? (phys | 0x87) : 0;
    t->pd0[3] = phys ? ((phys + 0x200000) | 0x87) : 0;
    flush();
}
void paging_switch(u32 dir) { __asm__ volatile("mov %0, %%cr3" : : "r"((unsigned long)dir) : "memory"); }
static unsigned long big_pd1[512] __attribute__((aligned(4096)));   /* адреса 1..2 ГБ большой программы */
void paging_big_map(int task, u32 phys, u32 size)
{
    struct task_pt *t = TASK_PT_OF(task);
    if (!size) { t->pdpt[1] = pdpt[1]; flush(); return; }
    memset(big_pd1, 0, sizeof(big_pd1));
    for (u32 k = 0; k < (size + 0x1FFFFF) / 0x200000 && k < 512; k++) big_pd1[k] = (phys + k * 0x200000) | 0x87;
    t->pdpt[1] = (unsigned long)big_pd1 | 7;
    flush();
}
/* (с 3.1) память выше 4 ГБ — большой программе: адреса 1 ГБ + from_mb.. (страницы по 2 МБ) */
void paging_big_hi(u32 from_mb, u32 phys_mb, u32 mb)
{
    for (u32 k = 0; k < mb / 2 && from_mb / 2 + k < 512; k++)
        big_pd1[from_mb / 2 + k] = ((unsigned long)(phys_mb + k * 2) << 20) | 0x87;
    flush();
}
void paging_map_4mb(u32 phys) { (void)phys; }                  /* первые 4 ГБ видны всегда */
static void map_bits(u32 phys, unsigned long bits)
{
    u32 i = phys >> 21;
    for (u32 k = i; k < i + 2 && k < 2048; k++) {
        pd0[k] |= bits;
        if (k < 512) for (int s = 0; s < TASK_MAX; s++) if (task_pt_ready[s]) TASK_PT_OF(s)->pd0[k] |= bits;
    }
    flush();
}
void paging_map_wc(u32 phys) { if (!pat_on) paging_pat(); if (pat_on) map_bits(phys, 0x08); }   /* видеопамять */
void paging_map_4mb_nc(u32 phys) { map_bits(phys, 0x18); }     /* без кэша: регистры устройств */
/* (4.7) регистры устройства выше 4 ГБ (новые ноутбуки): показать их в окне на 4 МБ ниже 4 ГБ — там микросхема BIOS, она уже не нужна */
static u32 high_hit(u32 lo, u32 hi, int *n)
{
    static struct { u32 lo, hi; } win[4]; static int used;
    for (int i = 0; i < used; i++) if (win[i].lo == lo >> 22 && win[i].hi == hi) { *n = -1; return 0xFF000000u + i * 0x400000 + (lo & 0x3FFFFF); }
    if (used == 4) return 0;
    win[used].lo = lo >> 22; win[used].hi = hi; *n = used;
    return 0xFF000000u + used++ * 0x400000 + (lo & 0x3FFFFF);
}
u32 paging_high(u32 lo, u32 hi)
{
    int n; u32 a = high_hit(lo, hi, &n);
    if (!a || n < 0) return a;
    for (int j = 0; j < 2; j++) pd0[(a >> 22) * 2 + j] = ((unsigned long)hi << 32 | (lo & 0xFFC00000u)) + j * 0x200000 | 0x9B | (nx_on ? 1UL << 63 : 0);   /* есть, запись, 2 МБ, без кэша */
    flush();
    return a;
}
/* (4.4) разрешить выполнять код в [a, a+len) — модуль /sys/ath.bin лежит среди буферов (10..12 МБ),
   а там NX. Большую страницу (2 МБ) делим на 4 КБ и снимаем NX только с этих страниц. */
static unsigned long pt_x[2][512] __attribute__((aligned(4096)));
static int pt_x_k[2] = { -1, -1 };
void paging_exec(unsigned long a, unsigned long len)
{
    if (!nx_on || !len) return;
    const unsigned long NX = 1UL << 63;
    int k = a >> 21;
    if (!(a & 0x1FFFFF) && len >= 0x200000) {                       /* (4.5) большие страницы целиком (модули Wi-Fi) — без таблицы */
        for (; len; k++, len -= len > 0x200000 ? 0x200000 : len) {   /* (4.7) модуль может занимать и две */
            pd0[k] &= ~NX;
            if (k < 512) for (int s = 0; s < TASK_MAX; s++) if (task_pt_ready[s]) TASK_PT_OF(s)->pd0[k] = pd0[k];
        }
        flush();
        return;
    }
    int x = 0;                                                      /* (4.7) таблиц две: lan.bin и модуль Wi-Fi бывают вместе */
    while (x < 2 && pt_x_k[x] >= 0 && pt_x_k[x] != k) x++;
    if (((a + len - 1) >> 21) != (unsigned long)k || x == 2) { paging_exec(a & ~0x1FFFFFUL, ((a + len + 0x1FFFFF) & ~0x1FFFFFUL) - (a & ~0x1FFFFFUL)); return; }   /* таблиц не хватило — разрешить большие страницы целиком: иначе модуль уронит ядро */
    unsigned long *pt = pt_x[x];
    if (pt_x_k[x] < 0) {
        unsigned long e = pd0[k], base = (unsigned long)k << 21;
        for (int i = 0; i < 512; i++) pt[i] = (base + (unsigned long)i * 4096) | (e & 0x1F) | (e & NX);
        pd0[k] = (unsigned long)pt | (e & 0x1F);                /* без PS и без NX: решают записи таблицы */
        for (int s = 0; s < TASK_MAX; s++) if (task_pt_ready[s]) TASK_PT_OF(s)->pd0[k] = pd0[k];
        pt_x_k[x] = k;
    }
    for (unsigned long p = a & ~0xFFFUL; p < a + len; p += 4096) pt[(p >> 12) & 511] &= ~NX;
    flush();
}
u32 paging_fault_address(void) { unsigned long a; __asm__ volatile("mov %%cr2, %0" : "=r"(a)); return (u32)a; }
u32 paging_readonly_kb(void) { return (u32)(((unsigned long)__ro_end - (unsigned long)__text_start) / 1024); }
#else
void paging_exec(unsigned long a, unsigned long len) { (void)a; (void)len; }   /* 32 бита: NX нет */
int paging_nx(void) { return 0; }                             /* 32 бита без PAE: у процессора нет бита NX */

static u32 page_dir[1024]   __attribute__((aligned(4096)));
static u32 first_4mb[1024]  __attribute__((aligned(4096)));

extern char __text_start[], __ro_end[];

#define P  0x01                 /* страница есть */
#define W  0x02                 /* можно писать */
#define U  0x04                 /* можно программам (уровень 3) */
#define PS 0x80                 /* большая страница 4 МБ */

int himem_ok(void) { return 1024 + BOOT_MEM_KB >= 96 * 1024; }

void paging_init(void)
{
    u32 ro_start = (u32)__text_start, ro_end = (u32)__ro_end;
    for (u32 i = 0; i < 1024; i++) {
        u32 addr = i * 4096;
        u32 flags = P | W;
        if (addr >= ro_start && addr < ro_end) flags = P;   /* код и константы */
        first_4mb[i] = addr | flags;
    }
    first_4mb[0] = 0;                                       /* страницы 0 нет */
    page_dir[0] = (u32)first_4mb | P | W;
    u32 top = (1024 + BOOT_MEM_KB) / 4096;                  /* сколько кусков по 4 МБ есть на самом деле */
    if (top < 16) top = 16;
    if (top > 256) top = 256;                               /* до 1 ГБ (выше — видеопамять и устройства) */
    for (u32 i = 1; i < top; i++)                           /* 4 МБ .. вся память */
        page_dir[i] = (i << 22) | PS | P | W;       /* (4.7) 4..8 МБ — тоже только ядру: у программ свои каталоги */

    u32 cr4, cr0;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= 0x10;                                            /* PSE: страницы по 4 МБ */
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4));
    __asm__ volatile("mov %0, %%cr3" : : "r"(page_dir));    /* где каталог */
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u | 0x10000u;                          /* PG: включить, WP: защита записи */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));
    smep();
}

/* ------------------------------------------------------------
   Своя память для каждой программы. Все программы думают, что
   живут по адресам 4..8 МБ. На самом деле у каждой — свой
   "каталог страниц": он такой же, как у ядра, но адреса 4..8 МБ
   ведут в свой кусок настоящей памяти (slot). Переключая задачи,
   планировщик переключает и каталог (регистр CR3) — и программы
   друг друга не видят.
   ------------------------------------------------------------ */
/* Каталоги программ — по одному на задачу (16 x 4 КБ), в свободной
   памяти за ядром: 0x68000..0x78000 (ядро кончается ниже 0x67400). */
#define TASK_DIRS0 ((u32 (*)[1024])0x68000)
#define TASK_DIR(s) ((s) < 16 ? TASK_DIRS0[s] : (u32 *)(HI_TASK_MEM + 0x300000) + ((s) - 16) * 1024)   /* (4.3) задачи 16..31 */

u32 paging_kernel_dir(void) { return (u32)page_dir; }

u32 paging_slot_dir(int task, u32 phys)
{
    u32 *d = TASK_DIR(task);
    memcpy(d, page_dir, 4096);
    d[1] = phys | PS | P | W | U;
    return (u32)d;
}

u32 paging_slot_dir_of(int task) { return (u32)TASK_DIR(task); }

void paging_switch(u32 dir) { __asm__ volatile("mov %0, %%cr3" : : "r"(dir) : "memory"); }

/* Сделать видимыми 4 МБ настоящей памяти по адресу phys (там же,
   по тому же адресу). Нужно для видеопамяти: она далеко за
   пределами обычной памяти, например по адресу 0xE0000000. */
static void map_big(u32 phys, u32 bits)
{
    u32 i = phys >> 22;
    page_dir[i] = (i << 22) | PS | P | W | bits;
    for (int s = 0; s < task_limit(); s++) TASK_DIR(s)[i] = page_dir[i];   /* и у программ */
    unsigned long cr3;
    __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(cr3));   /* обновить */
}
void paging_map_4mb(u32 phys)    { map_big(phys, 0); }
void paging_map_4mb_nc(u32 phys) { map_big(phys, 0x18); }      /* без кэша (PWT + PCD) — для регистров устройств (AHCI) */
/* (4.7) то же, что в 64 битах: регистры выше 4 ГБ. Большая страница умеет адреса до 1 ТБ (PSE-36), если процессор это знает */
u32 paging_high(u32 lo, u32 hi)
{
    static struct { u32 lo, hi; } win[4]; static int used;
    u32 a, b, c, d; int i;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d >> 17 & 1) || hi > 0xFF) return 0;
    for (i = 0; i < used && (win[i].lo != lo >> 22 || win[i].hi != hi); i++) ;
    if (i == 4) return 0;
    if (i == used) { win[i].lo = lo >> 22; win[i].hi = hi; used++; }
    u32 v = 0xFF000000u + i * 0x400000;
    map_big(v, 0);
    page_dir[v >> 22] = (lo & 0xFFC00000u) | hi << 13 | PS | P | W | 0x18;
    for (int s = 0; s < task_limit(); s++) TASK_DIR(s)[v >> 22] = page_dir[v >> 22];
    __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(a) : : "memory");
    return v + (lo & 0x3FFFFF);
}
void paging_map_wc(u32 phys)     { if (!pat_on) paging_pat(); map_big(phys, pat_on ? 0x08 : 0); }   /* видеопамять */

u32 paging_fault_address(void)
{
    unsigned long a;
    __asm__ volatile("mov %%cr2, %0" : "=r"(a));
    return a;
}

/* Сколько страниц только для чтения (для команды mem) */
u32 paging_readonly_kb(void) { return ((u32)__ro_end - (u32)__text_start) / 1024; }

/* 32 бита: большая программа — адреса с 1 ГБ (записи каталога 256..) -> phys */
void paging_big_map(int task, u32 phys, u32 size)
{
    u32 *d = TASK_DIR(task);
    for (int k = 0; k < 8; k++) d[256 + k] = (u32)k * 0x400000 < size ? (phys + k * 0x400000) | PS | P | W | U : 0;
    unsigned long c; __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(c) : : "memory");
}
/* 32 бита: память программы — phys или 0 ("на диске", подкачка) */
void paging_slot_map(int task, u32 phys) { ((u32 *)paging_slot_dir_of(task))[1] = phys ? (phys | 0x80 | 7) : 0; }
#endif
