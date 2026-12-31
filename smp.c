/* ============================================================
   smp.c — несколько процессоров.

   Компьютер включается, работает только один процессор (BSP).
   Остальные (AP) спят, пока им не пошлют через "местный APIC"
   два сигнала: INIT (проснись) и SIPI (начни с адреса 0x8000).
   Там их ждёт трамплин ap.asm, а потом — ap_main() здесь.

   Работу процессорам раздаём просто: smp_run(job) будит их
   заново (INIT + SIPI), каждый выполняет job(номер) и засыпает
   (hlt). Прерываний на них нет — так проще и надёжнее.

   Команда smp: сколько процессоров; smp test — посчитать
   простые числа одним процессором, потом всеми, сравнить время.
   В VirtualBox: Settings > System > Processor(s): 2 и больше.
   ============================================================ */
#include "runix.h"
#ifdef __x86_64__
/* ============================================================
   64 бита: второй процессор так же выполняет программы cpu2
   (32-битные, кольцо 3, режим совместимости) и части smp_run.
   Трамплин — arch64/ap64.asm (16 -> 32 -> 64 бита).
   Кадр программы: 15 регистров (r15 ... rax) + rip, cs, rflags, rsp, ss.
   ============================================================ */
#define LAPIC      0xFEE00000u
#define LAPIC_ID   (LAPIC + 0x20)
#define LAPIC_SVR  (LAPIC + 0xF0)
#define LAPIC_ICRL (LAPIC + 0x300)
#define LAPIC_ICRH (LAPIC + 0x310)
#define LAPIC_EOI   (LAPIC + 0xB0)
#define LAPIC_LVT_T (LAPIC + 0x320)
#define LAPIC_TINIT (LAPIC + 0x380)
#define LAPIC_TDIV  (LAPIC + 0x3E0)
#define TRAMP      0x8000
#define MAX_CPU    16
#define NF 20
extern const u8 ap_tramp[], ap_tramp_end[];
static u8 ap_stacks[MAX_CPU][4096] __attribute__((aligned(16)));
static volatile int ncpu = 1, inited, ap_seen;
static void (*volatile job)(int cpu, int total);
static volatile int job_total, job_next, job_done;
struct uprog cpu2p[UP_MAX];
static volatile int ap_active, up_lock, ap_claim;
static int up_cur = -1;
static unsigned long ap_idt[512] __attribute__((aligned(16)));
static u8 ap_kstack[8192] __attribute__((aligned(16)));
void gdt_ap_tss(u32 esp0);
static inline int fetch_add(volatile int *p, int v) { __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p) : : "memory"); return v; }
static inline u32 rd(u32 a) { return *(volatile u32 *)(unsigned long)a; }
static inline void wr(u32 a, u32 v) { *(volatile u32 *)(unsigned long)a = v; }
static void wait_icr(void) { for (int i = 0; i < 100000 && (rd(LAPIC_ICRL) & (1 << 12)); i++) __asm__ volatile("pause"); }
static void spin_us(int us)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    unsigned long end = ((unsigned long)hi << 32 | lo) + (unsigned long)us * 3000;
    for (;;) { __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); if (((unsigned long)hi << 32 | lo) >= end) break; }
}
static void lock(void)   { while (fetch_add(&up_lock, 1) != 0) { fetch_add(&up_lock, -1); __asm__ volatile("pause"); } }
static void unlock(void) { fetch_add(&up_lock, -1); }
void ap_sys_stub(void); void ap_timer_stub(void); void ap_fault_stub(void); void ap_fault_err_stub(void);
void ap_trap(unsigned long *f, int kind);
#define SAVE "push %rax\n push %rcx\n push %rdx\n push %rbx\n push %rbp\n push %rsi\n push %rdi\n push %r8\n push %r9\n push %r10\n push %r11\n push %r12\n push %r13\n push %r14\n push %r15\n"
#define REST "pop %r15\n pop %r14\n pop %r13\n pop %r12\n pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdi\n pop %rsi\n pop %rbp\n pop %rbx\n pop %rdx\n pop %rcx\n pop %rax\n"
__asm__(".globl ap_sys_stub\nap_sys_stub:\n" SAVE " mov $0, %esi\n jmp ap_common\n"
        ".globl ap_timer_stub\nap_timer_stub:\n" SAVE " mov $1, %esi\n jmp ap_common\n"
        ".globl ap_fault_err_stub\nap_fault_err_stub:\n add $8, %rsp\n"
        ".globl ap_fault_stub\nap_fault_stub:\n" SAVE " mov $2, %esi\n"
        "ap_common:\n mov %rsp, %rdi\n cld\n call ap_trap\n" REST " iretq\n");
static void pick(unsigned long *f)
{
    for (;;) {
        int any = 0;
        lock();
        for (int n = 1; n <= UP_MAX; n++) {
            int i = (up_cur + n + UP_MAX) % UP_MAX;
            struct uprog *p = &cpu2p[i];
            if (!p->used) continue;
            if (p->killed || p->mail.pending == 2) { p->used = 0; continue; }
            any = 1;
            if (p->waiting) {
                if (p->mail.pending != 0) continue;
                p->ctx[14] = p->mail.eax;                     /* ответ — в EAX программы */
                p->waiting = 0;
            }
            for (int k = 0; k < NF; k++) f[k] = p->ctx[k];
            up_cur = i;
            __asm__ volatile("mov %0, %%cr3" : : "r"((unsigned long)p->dir) : "memory");
            unlock();
            return;
        }
        if (!any) {
            ap_active = 0;
            unlock();
            wr(LAPIC_LVT_T, 0x10000);
            for (;;) __asm__ volatile("cli; hlt");
        }
        unlock();
        __asm__ volatile("pause");
    }
}
void ap_trap(unsigned long *f, int kind)
{
    user_access(0);
    struct uprog *p = up_cur >= 0 ? &cpu2p[up_cur] : 0;
    if (kind == 1) wr(LAPIC_EOI, 0);
    if (p && p->used) {
        for (int k = 0; k < NF; k++) p->ctx[k] = f[k];
        if (kind == 0) {
            p->mail.eax = f[14]; p->mail.ebx = f[11]; p->mail.ecx = f[13]; p->mail.edx = f[12];
            __asm__ volatile("" ::: "memory");
            p->waiting = 1;
            p->mail.pending = 1;
        }
        if (kind == 2) { p->fault = 1; p->used = 0; }
    }
    pick(f);
}
static void idt_gate(int v, void (*h)(void), int dpl)
{
    unsigned long a = (unsigned long)h;
    ap_idt[v * 2] = (a & 0xFFFF) | (0x08UL << 16) | ((0x8EUL | ((unsigned long)dpl << 5)) << 40) | ((a >> 16 & 0xFFFF) << 48);
    ap_idt[v * 2 + 1] = a >> 32;
}
static void run_user(void)
{
    for (int v = 0; v < 32; v++) {
        int err = v == 8 || (v >= 10 && v <= 14) || v == 17 || v == 21 || v == 29 || v == 30;
        idt_gate(v, err ? ap_fault_err_stub : ap_fault_stub, 0);
    }
    idt_gate(0x80, ap_sys_stub, 3);
    idt_gate(0x40, ap_timer_stub, 0);
    struct { u16 l; unsigned long b; } __attribute__((packed)) p = { sizeof(ap_idt) - 1, (unsigned long)ap_idt };
    __asm__ volatile("lidt %0" : : "m"(p));
    unsigned long top = (unsigned long)ap_kstack + sizeof(ap_kstack);
    gdt_ap_tss(top);
    __asm__ volatile("mov $0x38, %%ax\n ltr %%ax" : : : "rax");
    __asm__ volatile("mov $0x23, %%ax\n mov %%ax, %%ds\n mov %%ax, %%es\n" : : : "rax");
    wr(LAPIC_SVR, rd(LAPIC_SVR) | 0x100);
    wr(LAPIC_TDIV, 0x3);
    wr(LAPIC_LVT_T, 0x40 | 0x20000);
    wr(LAPIC_TINIT, 200000);
    unsigned long *f = (unsigned long *)(top - NF * 8);
    up_cur = -1;
    pick(f);
    __asm__ volatile("mov %0, %%rsp\n"                     /* (в asm с операндами регистры — через %%) */
        "pop %%r15\n pop %%r14\n pop %%r13\n pop %%r12\n pop %%r11\n pop %%r10\n pop %%r9\n pop %%r8\n"
        "pop %%rdi\n pop %%rsi\n pop %%rbp\n pop %%rbx\n pop %%rdx\n pop %%rcx\n pop %%rax\n iretq\n" : : "r"(f) : "memory");
}
static void wake_aps(void);
int smp_add_user(u32 dir, u32 entry, u32 stack)
{
    if (ncpu < 2) return -1;
    lock();
    int id = -1;
    for (int i = 0; i < UP_MAX; i++) if (!cpu2p[i].used) { id = i; break; }
    if (id < 0) { unlock(); return -1; }
    struct uprog *p = &cpu2p[id];
    memset(p, 0, sizeof(*p));
    p->dir = dir;
    p->ctx[15] = entry; p->ctx[16] = 0x1B; p->ctx[17] = 0x202; p->ctx[18] = stack; p->ctx[19] = 0x23;
    p->used = 1;
    int start = !ap_active;
    if (start) ap_active = 1;
    unlock();
    if (start) { job = 0; ap_claim = 0; wake_aps(); }
    return id;
}
int smp_user_alive(int id) { return cpu2p[id].used; }
int smp_user_fault(int id) { return cpu2p[id].fault; }
int smp_user_count(void) { int n = 0; for (int i = 0; i < UP_MAX; i++) n += cpu2p[i].used; return n; }
void smp_kill_user(int id)
{
    if (id < 0 || id >= UP_MAX || !cpu2p[id].used) return;
    cpu2p[id].killed = 1;
    for (int i = 0; i < 200 && cpu2p[id].used; i++) sleep_ms(1);
}
static void ap_main(int apic_id)
{
    paging_pat();                                   /* (4.4) таблица типов памяти — своя у каждого процессора */
    (void)apic_id;
    fetch_add(&ap_seen, 1);
    if (ap_active) { if (fetch_add(&ap_claim, 1) == 0) run_user(); return; }
    void (*j)(int, int) = job;
    if (!j) return;
    for (;;) {
        int k = fetch_add(&job_next, 1);
        if (k >= job_total) break;
        j(k, job_total);
        fetch_add(&job_done, 1);
    }
}
static void wake_aps(void)
{
    memcpy((void *)TRAMP, ap_tramp, ap_tramp_end - ap_tramp);
    u8 *p = (u8 *)TRAMP;
    unsigned long cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    *(u32 *)(p + 0x10) = paging_kernel_dir();
    *(u32 *)(p + 0x14) = (u32)cr4;
    *(u32 *)(p + 0x18) = (u32)(unsigned long)ap_stacks;
    *(u32 *)(p + 0x1C) = (u32)(unsigned long)ap_main;
    __asm__ volatile("sgdt %0" : "=m"(*(u8 (*)[10])(p + 0x20)));
    wr(LAPIC_ICRH, 0);
    wr(LAPIC_ICRL, 0x000C4500);
    wait_icr();
    spin_us(10000);
    for (int i = 0; i < 2; i++) { wr(LAPIC_ICRL, 0x000C4600 | (TRAMP >> 12)); wait_icr(); spin_us(200); }
}
static int has_apic(void) { u32 a, b, c, d; __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1)); return (d >> 9) & 1; }
void smp_init(void)
{
    if (inited) return;
    inited = 1;
    if (!has_apic()) return;
    paging_map_4mb_nc(LAPIC & 0xFFC00000u);
    wr(LAPIC_SVR, rd(LAPIC_SVR) | 0x100);
    job = 0; ap_seen = 0;
    wake_aps();
    for (int i = 0; i < 100 && ap_seen == 0; i++) spin_us(1000);
    spin_us(20000);
    ncpu = 1 + ap_seen;
    if (ncpu > MAX_CPU) ncpu = MAX_CPU;
}
int cpu_count(void) { return ncpu; }
void smp_run(void (*fn)(int part, int parts), int parts)
{
    job_total = parts; job_next = 0; job_done = 0;
    job = fn;
    if (ncpu > 1 && !ap_active) { ap_seen = 0; wake_aps(); }
    for (;;) { int k = fetch_add(&job_next, 1); if (k >= parts) break; fn(k, parts); fetch_add(&job_done, 1); }
    while (job_done < parts) __asm__ volatile("pause");
    job = 0;
}
void cmd_smp(char *arg)
{
    (void)arg;
    smp_init();
    kprintf("Processors: %d (64-bit Runix)%s\n", ncpu, ncpu > 1 ? "; cpu2 NAME runs a program on the second one" : "");
}
#else


#define LAPIC      0xFEE00000u
#define LAPIC_ID   (LAPIC + 0x20)
#define LAPIC_SVR  (LAPIC + 0xF0)
#define LAPIC_ICRL (LAPIC + 0x300)
#define LAPIC_ICRH (LAPIC + 0x310)
#define TRAMP      0x8000
#define MAX_CPU    16

extern const u8 ap_tramp[], ap_tramp_end[];
extern u32 paging_kernel_dir(void);

static u8 ap_stacks[MAX_CPU][4096] __attribute__((aligned(16)));
static volatile int ncpu = 1, started, inited;
static volatile int ap_seen;
static void (*volatile job)(int cpu, int total);
static volatile int job_total, job_next, job_done, ap_parts;

/* Атомарно: прибавить и вернуть старое значение (lock xadd —
   два процессора не смогут взять одно и то же число) */
static inline int fetch_add(volatile int *p, int v)
{
    __asm__ volatile("lock xaddl %0, %1" : "+r"(v), "+m"(*p) : : "memory");
    return v;
}

static inline u32 rd(u32 a) { return *(volatile u32 *)a; }
static inline void wr(u32 a, u32 v) { *(volatile u32 *)a = v; }

static void wait_icr(void) { for (int i = 0; i < 100000 && (rd(LAPIC_ICRL) & (1 << 12)); i++) __asm__ volatile("pause"); }

static void spin_us(int us)                      /* таймер слишком грубый (10 мс) — ждём по счётчику тактов */
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    u64 end = ((u64)hi << 32 | lo) + (u64)us * 3000;   /* с запасом: до 3 ГГц */
    for (;;) {
        __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
        if (((u64)hi << 32 | lo) >= end) break;
    }
}

/* ------------------------------------------------------------
   Программы на втором процессоре (cpu2).
   Ядро Runix работает только на первом процессоре. Второй
   выполняет сам код программ (кольцо 3) — до UP_MAX сразу:
   у него свой маленький планировщик. Каждые несколько
   миллисекунд таймер второго процессора (LAPIC) прерывает
   программу и передаёт процессор следующей.
   Когда программе что-то нужно от системы (int 0x80), она
   кладёт просьбу в свой "почтовый ящик" cpu2p[i].mail и ждёт, а
   второй процессор пока выполняет другие программы. Задача-
   посредник на первом процессоре (prog.c) выполняет просьбу и
   кладёт ответ.
   ------------------------------------------------------------ */
struct uprog cpu2p[UP_MAX];
static volatile int ap_active;          /* второй процессор сейчас в планировщике */
static volatile int up_lock;
static int up_cur = -1;
static volatile int ap_claim;
static u32 ap_idt[512] __attribute__((aligned(8)));
static u8 ap_kstack[8192] __attribute__((aligned(16)));
void gdt_ap_tss(u32 esp0);

#define LAPIC_EOI   (LAPIC + 0xB0)
#define LAPIC_LVT_T (LAPIC + 0x320)
#define LAPIC_TINIT (LAPIC + 0x380)
#define LAPIC_TDIV  (LAPIC + 0x3E0)

static void lock(void)   { while (fetch_add(&up_lock, 1) != 0) { fetch_add(&up_lock, -1); __asm__ volatile("pause"); } }
static void unlock(void) { fetch_add(&up_lock, -1); }

void ap_sys_stub(void);
void ap_timer_stub(void);
void ap_fault_stub(void);
void ap_fault_err_stub(void);
/* все входы: регистры (pusha) + то, что положил процессор (eip, cs, eflags, esp, ss) = 13 чисел */
__asm__(".globl ap_sys_stub\n"
        "ap_sys_stub:\n  pusha\n  push $0\n  jmp ap_common\n"
        ".globl ap_timer_stub\n"
        "ap_timer_stub:\n  pusha\n  push $1\n  jmp ap_common\n"
        ".globl ap_fault_err_stub\n"
        "ap_fault_err_stub:\n  add $4, %esp\n"            /* код ошибки — не нужен */
        ".globl ap_fault_stub\n"
        "ap_fault_stub:\n  pusha\n  push $2\n"
        "ap_common:\n  lea 4(%esp), %eax\n  push %eax\n  call ap_trap\n  add $8, %esp\n  popa\n  iret\n");

/* Выбрать следующую программу, которой можно работать, и положить её регистры в кадр f */
static void pick(u32 *f)
{
    for (;;) {
        int any = 0;
        lock();
        for (int n = 1; n <= UP_MAX; n++) {
            int i = (up_cur + n + UP_MAX) % UP_MAX;
            struct uprog *p = &cpu2p[i];
            if (!p->used) continue;
            if (p->killed || p->mail.pending == 2) { p->used = 0; continue; }   /* закончилась или её сняли */
            any = 1;
            if (p->waiting) {
                if (p->mail.pending != 0) continue;        /* ответа ещё нет */
                p->ctx[7] = p->mail.eax;                   /* ответ — в EAX программы */
                p->waiting = 0;
            }
            for (int k = 0; k < 13; k++) f[k] = p->ctx[k];
            up_cur = i;
            __asm__ volatile("mov %0, %%cr3" : : "r"(p->dir) : "memory");
            unlock();
            return;
        }
        if (!any) {                                         /* программ не осталось — спать до следующего cpu2 */
            ap_active = 0;
            unlock();
            wr(LAPIC_LVT_T, 0x10000);                        /* таймер — выключить */
            for (;;) __asm__ volatile("cli; hlt");
        }
        unlock();
        __asm__ volatile("pause");                          /* все ждут ответа первого процессора */
    }
}

/* Вход на втором процессоре: 0 — системный вызов, 1 — таймер, 2 — ошибка программы */
void ap_trap(u32 *f, int kind)
{
    user_access(0);
    struct uprog *p = up_cur >= 0 ? &cpu2p[up_cur] : 0;
    if (kind == 1) wr(LAPIC_EOI, 0);
    if (p && p->used) {
        for (int k = 0; k < 13; k++) p->ctx[k] = f[k];
        if (kind == 0) {
            p->mail.eax = f[7]; p->mail.ebx = f[4]; p->mail.ecx = f[6]; p->mail.edx = f[5];
            __asm__ volatile("" ::: "memory");
            p->waiting = 1;
            p->mail.pending = 1;                                /* просьба — первому процессору */
        }
        if (kind == 2) { p->fault = 1; p->used = 0; }
    }
    pick(f);
}

static void idt_gate(int v, void (*h)(void), int dpl)
{
    u32 a = (u32)h;
    ap_idt[v * 2] = (a & 0xFFFF) | (0x08u << 16);
    ap_idt[v * 2 + 1] = (a & 0xFFFF0000u) | 0x8E00u | ((u32)dpl << 13);
}

static void run_user(void)
{
    for (int v = 0; v < 32; v++) {
        int err = v == 8 || (v >= 10 && v <= 14) || v == 17 || v == 21 || v == 29 || v == 30;
        idt_gate(v, err ? ap_fault_err_stub : ap_fault_stub, 0);
    }
    idt_gate(0x80, ap_sys_stub, 3);
    idt_gate(0x40, ap_timer_stub, 0);
    struct { u16 l; u32 b; } __attribute__((packed)) p = { sizeof(ap_idt) - 1, (u32)ap_idt };
    __asm__ volatile("lidt %0" : : "m"(p));
    u32 top = (u32)ap_kstack + sizeof(ap_kstack);
    gdt_ap_tss(top);
    __asm__ volatile("mov $0x30, %%ax\n ltr %%ax" : : : "eax");
    __asm__ volatile("mov $0x23, %%ax\n mov %%ax, %%ds\n mov %%ax, %%es\n mov %%ax, %%fs\n mov %%ax, %%gs\n" : : : "eax");
    wr(LAPIC_SVR, rd(LAPIC_SVR) | 0x100);
    wr(LAPIC_TDIV, 0x3);                                    /* делитель 16 */
    wr(LAPIC_LVT_T, 0x40 | 0x20000);                        /* вектор 0x40, повторять */
    wr(LAPIC_TINIT, 200000);                                /* квант — несколько миллисекунд */
    u32 *f = (u32 *)(top - 13 * 4);                         /* кадр, как будто программу прервали */
    up_cur = -1;
    pick(f);
    __asm__ volatile("mov %0, %%esp\n popa\n iret\n" : : "r"(f) : "memory");
}

/* Добавить программу (каталог страниц dir) на второй процессор. Номер или -1 */
static void wake_aps(void);
int smp_add_user(u32 dir, u32 entry, u32 stack)
{
    if (ncpu < 2) return -1;
    lock();
    int id = -1;
    for (int i = 0; i < UP_MAX; i++) if (!cpu2p[i].used) { id = i; break; }
    if (id < 0) { unlock(); return -1; }
    struct uprog *p = &cpu2p[id];
    memset(p, 0, sizeof(*p));
    p->dir = dir;
    p->ctx[8] = entry; p->ctx[9] = 0x1B; p->ctx[10] = 0x202; p->ctx[11] = stack; p->ctx[12] = 0x23;
    p->used = 1;
    int start = !ap_active;
    if (start) ap_active = 1;
    unlock();
    if (start) {                                            /* второй процессор спит — разбудить */
        job = 0; ap_claim = 0;
        wake_aps();
    }
    return id;
}
int smp_user_alive(int id) { return cpu2p[id].used; }
int smp_user_fault(int id) { return cpu2p[id].fault; }
int smp_user_count(void) { int n = 0; for (int i = 0; i < UP_MAX; i++) n += cpu2p[i].used; return n; }
void smp_kill_user(int id)                                  /* снять программу (kill) */
{
    if (id < 0 || id >= UP_MAX || !cpu2p[id].used) return;
    cpu2p[id].killed = 1;
    for (int i = 0; i < 200 && cpu2p[id].used; i++) sleep_ms(1);   /* второй процессор отпустит её на следующем такте */
}

/* Сюда приходит каждый проснувшийся AP (стек свой, прерывания выключены) */
static void ap_main(int apic_id)
{
    paging_pat();                                   /* (4.4) таблица типов памяти — своя у каждого процессора */
    (void)apic_id;
    fetch_add(&ap_seen, 1);
    if (ap_active) {                                /* программы cpu2: их берёт один (первый) AP */
        if (fetch_add(&ap_claim, 1) == 0) run_user();
        return;
    }
    void (*j)(int, int) = job;
    if (!j) return;
    for (;;) {                                    /* берём части работы, пока есть */
        int k = fetch_add(&job_next, 1);
        if (k >= job_total) break;
        j(k, job_total);
        fetch_add(&ap_parts, 1);
        fetch_add(&job_done, 1);
    }
}

/* Разбудить все AP (они начнут с трамплина) */
static void wake_aps(void)
{
    memcpy((void *)TRAMP, ap_tramp, ap_tramp_end - ap_tramp);
    u8 *p = (u8 *)TRAMP;
    __asm__ volatile("sgdt %0" : "=m"(*(u8 (*)[6])(p + 8)));
    u32 cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    *(u32 *)(p + 0x10) = paging_kernel_dir();
    *(u32 *)(p + 0x14) = cr4;
    *(u32 *)(p + 0x18) = (u32)ap_stacks;
    *(u32 *)(p + 0x1C) = (u32)ap_main;
    wr(LAPIC_ICRH, 0);
    wr(LAPIC_ICRL, 0x000C4500);                   /* INIT — всем, кроме себя */
    wait_icr();
    spin_us(10000);
    for (int i = 0; i < 2; i++) {
        wr(LAPIC_ICRL, 0x000C4600 | (TRAMP >> 12));   /* SIPI: начать с 0x8000 */
        wait_icr();
        spin_us(200);
    }
}

static int has_apic(void)
{
    u32 a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    return (d >> 9) & 1;
}

/* Найти процессоры: разбудить всех и посчитать, кто отозвался */
void smp_init(void)
{
    if (inited) return;
    inited = 1;
    if (!has_apic()) return;
    paging_map_4mb(LAPIC & 0xFFC00000u);
    wr(LAPIC_SVR, rd(LAPIC_SVR) | 0x100);         /* включить местный APIC */
    job = 0; ap_seen = 0;
    wake_aps();
    for (int i = 0; i < 100 && ap_seen == 0; i++) spin_us(1000);
    spin_us(20000);                               /* подождать отстающих */
    ncpu = 1 + ap_seen;
    if (ncpu > MAX_CPU) ncpu = MAX_CPU;
    started = 1;
}

int cpu_count(void) { return ncpu; }

/* Выполнить job(0..parts-1) на всех процессорах. Этот тоже работает. */
void smp_run(void (*fn)(int part, int parts), int parts)
{
    job_total = parts; job_next = 0; job_done = 0; ap_parts = 0;
    job = fn;
    if (ncpu > 1 && !ap_active) { ap_seen = 0; wake_aps(); }   /* второй занят программами — считаем сами */
    for (;;) {
        int k = fetch_add(&job_next, 1);
        if (k >= parts) break;
        fn(k, parts);
        fetch_add(&job_done, 1);
    }
    while (job_done < parts) __asm__ volatile("pause");
    job = 0;
}

/* ---------- проверка: простые числа ---------- */
#define PRIME_N 2000000
static volatile u32 prime_count[64];

static int is_prime(u32 n)
{
    if (n < 2) return 0;
    for (u32 d = 2; d * d <= n; d++) if (n % d == 0) return 0;
    return 1;
}

static void prime_part(int part, int parts)
{
    u32 c = 0;
    for (u32 n = part; n < PRIME_N; n += parts) c += is_prime(n);
    prime_count[part] = c;
}

static u32 primes_with(int parts, u32 *ms)
{
    u32 t0 = timer_ticks();
    if (parts == 1) prime_part(0, 1);
    else smp_run(prime_part, parts);
    *ms = (timer_ticks() - t0) * (1000 / TIMER_HZ);
    u32 sum = 0;
    for (int i = 0; i < parts; i++) sum += prime_count[i];
    return sum;
}

void cmd_smp(char *arg)
{
    smp_init();
    kprintf("Processors: %d%s\n", ncpu, ncpu > 1 ? " (all of them are working for Runix)" :
            " (VirtualBox: Settings > System > Processor(s) - set 2 or more)");
    if (strcmp(arg, "test") != 0) { kprintf("Speed test: smp test\n"); return; }
    u32 ms1, msn;
    kprintf("Counting prime numbers below %d...\n", PRIME_N);
    u32 a = primes_with(1, &ms1);
    kprintf("  1 processor:  %u primes, %u ms\n", a, ms1);
    if (ncpu < 2) return;
    u32 b = primes_with(ncpu * 4, &msn);
    kprintf("  %d processors: %u primes, %u ms (other processors did %d of %d parts)\n", ncpu, b, msn, ap_parts, ncpu * 4);
    if (msn) kprintf("  %u.%u times faster\n", ms1 / msn, ms1 * 10 / msn % 10);
}

#endif
