/* ============================================================
   gdt.c — сегменты и "кольца" защиты.

   У процессора x86 четыре кольца привилегий: 0 (ядро — можно
   всё) ... 3 (программы — нельзя трогать порты, отключать
   прерывания, лезть в страницы ядра). В каком кольце работает
   код, решает сегмент кода: у сегментов ядра уровень 0, у
   сегментов программ — 3.

   GDT (таблица сегментов):
     0x08 код ядра      0x10 данные ядра
     0x18 код программ  0x20 данные программ  (номер | 3 = 0x1B, 0x23)
     0x28 TSS
   TSS — структура, откуда процессор берёт стек ядра (esp0),
   когда прерывание или системный вызов приходит из кольца 3.
   ============================================================ */
#include "runix.h"

#ifdef __x86_64__
/* 64 бита: 0x08 код ядра (64), 0x10 данные, 0x18 код программ (32 бита — программы Runix 32-битные),
   0x20 данные программ, 0x28 TSS (16 байт), 0x38 TSS второго процессора */
struct tss64 { u32 res0; unsigned long rsp0, rsp1, rsp2, res1, ist[7], res2; u16 res3, iomap; } __attribute__((packed));
static unsigned long gdt[11];
static struct tss64 tss, ap_tss;
static u8 kernel_stack_for_programs[16384] __attribute__((aligned(16)));
static void set_tss(int i, struct tss64 *t)
{
    unsigned long b = (unsigned long)t, l = sizeof(*t) - 1;
    gdt[i] = (l & 0xFFFF) | ((b & 0xFFFFFF) << 16) | (0x89UL << 40) | (((l >> 16) & 0xF) << 48) | (((b >> 24) & 0xFF) << 56);
    gdt[i + 1] = b >> 32;
}
void gdt_set_esp0(u32 esp0) { tss.rsp0 = esp0; }
void gdt_ap_tss(u32 esp0) { memset(&ap_tss, 0, sizeof(ap_tss)); ap_tss.rsp0 = esp0; ap_tss.iomap = sizeof(ap_tss); set_tss(7, &ap_tss); }
void gdt_init(void)
{
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFFUL;      /* код ядра, 64 бита */
    gdt[2] = 0x00CF92000000FFFFUL;      /* данные ядра */
    gdt[3] = 0x00CFFA000000FFFFUL;      /* код программ: 32 бита, кольцо 3 */
    gdt[4] = 0x00CFF2000000FFFFUL;      /* данные программ */
    gdt[9] = 0x00AFFA000000FFFFUL;      /* (с 3.0) код 64-битных программ, кольцо 3: селектор 0x4B */
    gdt[10] = 0x0040F277F0000FFFUL;     /* (4.6) для .exe: fs -> 4 КБ с адреса 0x77F000 (prog/exe/win.c), селектор 0x53 */
    memset(&tss, 0, sizeof(tss));
    tss.rsp0 = (unsigned long)kernel_stack_for_programs + sizeof(kernel_stack_for_programs);
    tss.iomap = sizeof(tss);
    set_tss(5, &tss);
    struct { u16 limit; unsigned long base; } __attribute__((packed)) ptr = { sizeof(gdt) - 1, (unsigned long)gdt };
    __asm__ volatile(
        "lgdt %0\n"
        "mov $0x10, %%ax\n mov %%ax, %%ds\n mov %%ax, %%es\n mov %%ax, %%ss\n"
        "xor %%ax, %%ax\n mov %%ax, %%fs\n mov %%ax, %%gs\n"
        "pushq $0x08\n lea 1f(%%rip), %%rax\n pushq %%rax\n lretq\n"
        "1:\n"
        "mov $0x28, %%ax\n ltr %%ax\n"
        : : "m"(ptr) : "rax", "memory");
}
#else
struct gdt_entry {
    u16 limit_lo, base_lo;
    u8  base_mid, access, gran, base_hi;
} __attribute__((packed));

struct tss {
    u32 prev, esp0, ss0, esp1, ss1, esp2, ss2, cr3, eip, eflags;
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    u32 es, cs, ss, ds, fs, gs, ldt;
    u16 trap, iomap;
} __attribute__((packed));

static struct gdt_entry gdt[8];
static struct tss tss, ap_tss;            /* ap_tss — для второго процессора (smp.c) */
static u8 kernel_stack_for_programs[16384] __attribute__((aligned(16)));

static void set(int i, u32 base, u32 limit, u8 access, u8 gran)
{
    gdt[i].limit_lo = limit & 0xFFFF;
    gdt[i].base_lo  = base & 0xFFFF;
    gdt[i].base_mid = (base >> 16) & 0xFF;
    gdt[i].access   = access;
    gdt[i].gran     = gran | ((limit >> 16) & 0x0F);
    gdt[i].base_hi  = base >> 24;
}

void gdt_set_esp0(u32 esp0) { tss.esp0 = esp0; }

/* TSS второго процессора (селектор 0x30): стек ядра для его прерываний.
   Каждый раз пишем дескриптор заново: так снимается отметка "занят" */
void gdt_ap_tss(u32 esp0)
{
    memset(&ap_tss, 0, sizeof(ap_tss));
    ap_tss.ss0 = 0x10;
    ap_tss.esp0 = esp0;
    ap_tss.iomap = sizeof(ap_tss);
    set(6, (u32)&ap_tss, sizeof(ap_tss) - 1, 0x89, 0x00);
}

void gdt_init(void)
{
    set(0, 0, 0, 0, 0);
    set(1, 0, 0xFFFFF, 0x9A, 0xC0);     /* код ядра, кольцо 0 */
    set(2, 0, 0xFFFFF, 0x92, 0xC0);     /* данные ядра */
    set(3, 0, 0xFFFFF, 0xFA, 0xC0);     /* код программ, кольцо 3 */
    set(4, 0, 0xFFFFF, 0xF2, 0xC0);     /* данные программ */
    set(7, 0x77F000, 0xFFF, 0xF2, 0x40);    /* (4.6) для .exe: fs -> 4 КБ с адреса 0x77F000, селектор 0x3B */
    memset(&tss, 0, sizeof(tss));
    tss.ss0 = 0x10;
    tss.esp0 = (u32)kernel_stack_for_programs + sizeof(kernel_stack_for_programs);
    tss.iomap = sizeof(tss);            /* портов программам не даём */
    set(5, (u32)&tss, sizeof(tss) - 1, 0x89, 0x00);

    struct { u16 limit; u32 base; } __attribute__((packed)) ptr = { sizeof(gdt) - 1, (u32)gdt };
    __asm__ volatile(
        "lgdt %0\n"
        "mov $0x10, %%ax\n mov %%ax, %%ds\n mov %%ax, %%es\n"
        "mov %%ax, %%fs\n mov %%ax, %%gs\n mov %%ax, %%ss\n"
        "ljmp $0x08, $1f\n"             /* дальний прыжок перезагружает CS */
        "1:\n"
        "mov $0x28, %%ax\n ltr %%ax\n"  /* загрузить TSS */
        : : "m"(ptr) : "eax", "memory");
}

#endif
