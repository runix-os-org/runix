/* ============================================================
   task.c — многозадачность.

   Задача — это функция со своим стеком. Когда приходит
   прерывание таймера (100 раз в секунду), все регистры текущей
   задачи уже сохранены на её стеке (это сделал isr_common).
   Мы запоминаем, где этот стек, выбираем следующую задачу
   и возвращаем её стек — isr_common достаёт регистры уже
   оттуда и "возвращается" в другую задачу. Так задачи по
   очереди получают процессор по 10 мс ("квант времени").

   Задача 0 — это само ядро с консолью (она есть всегда).
   ============================================================ */
#include "runix.h"

#define MAX_TASKS  TASK_MAX
#define STACK_SIZE 16384

struct task {
    int  used;
    u32  sleep_until;           /* спит до этого тика (0 — не спит) */
    int  wait_key;              /* ждёт нажатия клавиши */
    char name[16];
    u32  esp;                   /* где сохранены регистры задачи */
    u32  ticks;                 /* сколько квантов она работала */
    u32  cr3;                   /* каталог страниц (0 — как у ядра) */
    u32  esp0;                  /* стек ядра для прерываний из программы */
    void (*func)(void);
    int  fpu_ok;                /* состояние сопроцессора сохранено */
#ifdef __x86_64__
    u8   fpu[512] __attribute__((aligned(16)));   /* x87 + SSE (fxsave): в 64 битах дробные числа — в SSE */
#else
    u8   fpu[108];              /* регистры x87 (fnsave): MP3, AAC, шрифты считают в дробных числах */
#endif
};

static struct task tasks[MAX_TASKS];
#ifdef __x86_64__
/* (4.6) места для потоков больших программ Linux (номера с 32): память даёт ext2/lxbig.c, пока программа работает.
   mem: по 4 КБ таблицы верхнего уровня, по 16 КБ стека, описания */
static u8 *more_mem;
static int more_n;
#define TOP (MAX_TASKS + more_n)
#define TK(i) (*tk(i))
static inline struct task *tk(int i) { return i < MAX_TASKS ? &tasks[i] : (struct task *)(more_mem + more_n * (4096 + STACK_SIZE)) + (i - MAX_TASKS); }
u32 task_more_size(int n) { return n * (4096 + STACK_SIZE + sizeof(struct task)); }
void task_more(u8 *mem, int n) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); more_mem = mem; more_n = n; if (f & 0x200) irq_on(); }   /* mem обнулена; n = 0 — забрать (задач там уже нет) */
u32 task_more_table(int id) { return (u32)(unsigned long)(more_mem + (id - MAX_TASKS) * 4096); }
#else
#define TOP MAX_TASKS
#define TK(i) tasks[i]
#endif
static u8 stacks[16][STACK_SIZE] __attribute__((aligned(16)));
/* (4.3) стеки задач 16..31 — в верхней памяти (124+2 МБ), если она есть */
#ifdef __x86_64__
#define STACK_OF(id) ((id) < 16 ? stacks[id] : (id) < MAX_TASKS ? (u8 *)(HI_TASK_MEM + 0x200000 + ((id) - 16) * STACK_SIZE) : more_mem + more_n * 4096 + ((id) - MAX_TASKS) * STACK_SIZE)
#else
#define STACK_OF(id) ((id) < 16 ? stacks[id] : (u8 *)(HI_TASK_MEM + 0x200000 + ((id) - 16) * STACK_SIZE))
#endif
int task_limit(void) { return 1024 + BOOT_MEM_KB >= 128 * 1024 ? MAX_TASKS : 16; }
static int current;
static u32 cur_cr3;
#define IDLE 1
#define STK_MARK 0x5AFE57ACu

/* Переключить память и стек ядра на задачу id */
static void activate(int id)
{
    struct task *t = &TK(id);
    u32 c = t->cr3 ? t->cr3 : paging_kernel_dir();
    if (c != cur_cr3) { paging_switch(c); cur_cr3 = c; }
    if (t->esp0) gdt_set_esp0(t->esp0);
#ifdef __x86_64__
    if (lx_fs[id]) __asm__ volatile("wrmsr" : : "c"(0xC0000100u), "a"((u32)lx_fs[id]), "d"((u32)(lx_fs[id] >> 32)));   /* (4.5) TLS программы Linux */
#endif
}

void task_set_cr3(u32 cr3)
{
    irq_off();
    TK(current).cr3 = cr3;
    activate(current);
    irq_on();
    user_access(cr3 != 0);                      /* (4.7) SMAP: задача работает с памятью программы */
}

void task_set_esp0(u32 esp0) { TK(current).esp0 = esp0; gdt_set_esp0(esp0); }
int box_on; int (*box_trap)(struct regs *);           /* (4.6) box.c: коробкой уже пользовались; кто разбирает её прерывания */
u32 task_get_cr3(void) { return TK(current).cr3; }
u32 task_get_esp0(void) { return TK(current).esp0; }   /* (4.3) SYS_SPAWN возвращает родителю его вход в ядро */
int  task_alive(int id) { return id >= 0 && id < TOP && TK(id).used; }                  /* задача "ничего не делать" */

static void idle_task(void) { for (;;) halt(); }

void task_init(void)
{
    TK(0).used = 1;
    cur_cr3 = paging_kernel_dir();
    memcpy(TK(0).name, "kernel+shell", 13);
    task_create("idle", idle_task);     /* получит номер 1 */
}

/* Новая задача "запускается" отсюда, вызывает свою функцию,
   а когда та закончится — убирает себя */
static void task_start(void)
{
    TK(current).func();
    task_exit();
}

static int create(int from, int lim, const char *name, void (*func)(void))
{
    irq_off();
    int id = -1;
    for (int i = from; i < lim; i++) if (!TK(i).used) { id = i; break; }
    if (id < 0) { irq_on(); return -1; }
    struct task *t = &TK(id);
    memset(t, 0, sizeof(*t));
    int n = strlen(name);
    memcpy(t->name, name, n < 15 ? n : 15);
    t->func = func;
    /* Готовим стек так, будто задачу прервали прямо перед task_start:
       сверху — сохранённые регистры, как их кладёт isr_common */
    *(u32 *)STACK_OF(id) = STK_MARK;                    /* метка на дне стека */
    struct regs *r = (struct regs *)(STACK_OF(id) + STACK_SIZE - sizeof(struct regs) - 16);
    memset(r, 0, sizeof(*r));
#ifdef __x86_64__
    r->eip = (unsigned long)task_start;
    r->cs = 0x08;
    r->eflags = 0x202;
    r->ss = 0x10;
    r->useresp = (unsigned long)r + sizeof(*r) + 8;   /* стек задачи: как после call (rsp = 8 по модулю 16) */
#else
    r->gs = r->fs = r->es = r->ds = 0x10;
    r->eip = (u32)task_start;
    r->cs = 0x08;
    r->eflags = 0x202;          /* бит 9 — прерывания включены */
#endif
    t->esp = (u32)r;
    prog_task_fresh(id);                                /* (4.5) права и пометки прошлой задачи с этим номером — прочь */
    t->used = 1;
    irq_on();
    return id;
}

int task_create(const char *name, void (*func)(void)) { return create(1, task_limit(), name, func); }
#ifdef __x86_64__
int task_create_more(const char *name, void (*func)(void)) { return create(TASK_MAX, TOP, name, func); }
#endif

/* Может ли задача работать прямо сейчас? */
static int runnable(int id)
{
    struct task *t = &TK(id);
    if (!t->used) return 0;
    if (t->sleep_until && timer_ticks() < t->sleep_until) return 0;
    if (t->wait_key && !key_ready_for(id)) return 0;
    return 1;
}

/* Выбрать следующую задачу (по кругу); если все ждут — idle */
/* Сопроцессор: у каждой задачи свои дробные регистры, иначе две задачи с float портят друг другу числа */
#ifdef __x86_64__
/* (4.5) их сохранил isr_common под struct regs (сейчас в регистрах уже числа самого ядра) */
static void fpu_out(struct task *t) { memcpy(t->fpu, (void *)(((unsigned long)t->esp - 512) & ~15UL), 512); t->fpu_ok = 1; }
#else
static void fpu_out(struct task *t) { __asm__ volatile("fnsave %0" : "=m"(t->fpu)); t->fpu_ok = 1; }
#endif
static void fpu_in(struct task *t)
{
#ifdef __x86_64__
    if (t->fpu_ok) __asm__ volatile("fxrstor %0" : : "m"(t->fpu));
#else
    if (t->fpu_ok) __asm__ volatile("frstor %0" : : "m"(t->fpu));
#endif
    else __asm__ volatile("fninit");
}
/* (4.5) программа может включить "ошибки" дробных чисел (MXCSR, слово x87) — тогда первое же деление
   в самом ядре дало бы исключение, а это паника. В системном вызове — всё выключено, потом — как было */
void fpu_kernel(u32 *was)
{
    u16 cw, ok = 0x37F;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    was[0] = cw; was[1] = 0x1F80;
    if ((cw & 0x3F) != 0x3F) __asm__ volatile("fnclex; fldcw %0" : : "m"(ok));
#ifdef __x86_64__
    u32 mx, okm = 0x1F80;
    __asm__ volatile("stmxcsr %0" : "=m"(mx));
    was[1] = mx;
    if ((mx & 0x1F80) != 0x1F80) __asm__ volatile("ldmxcsr %0" : : "m"(okm));
#endif
}
void fpu_user(const u32 *was)
{
    u16 cw = was[0];
    if ((cw & 0x3F) != 0x3F) __asm__ volatile("fldcw %0" : : "m"(cw));
#ifdef __x86_64__
    u32 mx = was[1];
    if ((mx & 0x1F80) != 0x1F80) __asm__ volatile("ldmxcsr %0" : : "m"(mx));
#endif
}
static u32 pick_next(struct regs *r)
{
    if (current > IDLE) {                               /* (4.5) стек задачи переполнился? Поймать сразу, пока не испорчена чужая память */
        unsigned long lo = (unsigned long)STACK_OF(current), at = (unsigned long)r;
        if ((at < lo && at > lo - 4 * STACK_SIZE) || *(u32 *)lo != STK_MARK) stack_panic(r, TK(current).name);
    }
#ifndef __x86_64__
    else if (current == 0) {                            /* стол и консоль: их стек — от 0x3FF000 вниз до переменных ядра */
        extern char __bss_end[];
        if ((u32)r < (u32)__bss_end + 2048 && (u32)r > (u32)__bss_end - 0x40000) stack_panic(r, TK(0).name);
    }
#endif
    TK(current).esp = (u32)r;
    fpu_out(&TK(current));
    int next = current;
    for (int i = 0; i < TOP; i++) {
        next = next + 1 >= TOP ? 0 : next + 1;
        if (next != IDLE && runnable(next)) { current = next; activate(next); fpu_in(&TK(current)); return TK(current).esp; }
    }
    current = IDLE;
    activate(IDLE);
    fpu_in(&TK(current));
    return TK(current).esp;
}

/* Прерывание таймера: квант кончился — сменить задачу */
u32 task_switch(struct regs *r)
{
    TK(current).ticks++;
    return pick_next(r);
}

/* int 0x81: задача сама уступает процессор (ей нечего делать) */
u32 task_yield_switch(struct regs *r) { return pick_next(r); }

static void yield(void) { __asm__ volatile("int $0x81"); }

/* Спать до тика end (sleep_ms) */
void task_nap(u32 end) { TK(current).sleep_until = end; yield(); TK(current).sleep_until = 0; }   /* (4.6) один раз: до end или до task_wake (прерывания выключает вызывающий) */
void task_sleep_until(u32 end)
{
    while (timer_ticks() < end) {
        TK(current).sleep_until = end;
        yield();
        TK(current).sleep_until = 0;
    }
}

/* Ждать клавишу, не занимая процессор (getkey) */
void task_wait_key(void)
{
    TK(current).wait_key = 1;
    yield();
    TK(current).wait_key = 0;
}

void task_exit(void)
{
    irq_off();
    TK(current).used = 0;
    irq_on();
    for (;;) halt();            /* таймер переключит и сюда уже не вернётся */
}

int task_kill(int id)
{
    if (id <= IDLE || id >= TOP || !TK(id).used || id == current) return 0;
#ifdef __x86_64__
    if (id < 32 && lx_on[id] == 2) return x2q(126, 5, 0, 0);   /* (4.6) большая программа Linux: сначала пусть уберёт потоки и память */
#endif
    /* (4.5) задача пишет файл — дать ей закончить (до 5 секунд): убитая посередине портила таблицу диска */
    for (u32 t0 = timer_ticks(); ; ) {
        irq_off();
        if (!TK(id).used) { irq_on(); return 0; }
        if (!fs_task_busy(id) || timer_ticks() - t0 > 5 * TIMER_HZ) break;
        irq_on();
        sleep_ms(1);
    }
    TK(id).used = 0;
    fs_task_gone(id);
    net_task_gone(id);
    irq_on();
    prog_forget(id);            /* её память для программ — свободна */
    tcp_task_gone(id);          /* (3.5) держала сетевой замок — отпустить (номер задачи достанется другой) */
    return 1;
}

int task_current(void) { return current; }
void task_wake(int id) { TK(id).sleep_until = 0; }        /* (4.6) разбудить раньше срока (futex) */
int task_waiting(int id) { struct task *t = &TK(id); return t->used && ((t->sleep_until && timer_ticks() < t->sleep_until) || (t->wait_key && !key_ready_for(id))); }

/* Список задач (команда ps) */
void task_list(void)
{
    u32 total = 0;
    for (int i = 0; i < MAX_TASKS; i++) if (TK(i).used) total += TK(i).ticks;
    kprintf("ID  NAME             CPU TIME\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        if (!TK(i).used) continue;
        kprintf("%2d  %s", i, TK(i).name);
        for (int n = strlen(TK(i).name); n < 17; n++) putch(' ');
        kprintf("%u.%02u s  (%u%%)\n", TK(i).ticks / TIMER_HZ, TK(i).ticks % TIMER_HZ,
                total ? TK(i).ticks * 100 / total : 0);
    }
}

/* ------------------------------------------------------------
   Задачи-примеры: часы в углу экрана, музыка в фоне, "счётчик"
   ------------------------------------------------------------ */
static void clock_task(void)
{
    for (;;) {
        if (!vga_is_graphics()) {
            struct datetime t;
            rtc_read(&t);
            char s[10];
            ksprintf(s, "%02d:%02d:%02d", t.hour, t.min, t.sec);
            for (int i = 0; s[i]; i++) screen_put(72 + i, 0, s[i], BLACK | (CYAN << 4));
        }
        sleep_ms(250);
    }
}

static void music_task(void)
{
    for (int round = 0; round < 3; round++) sound_music_background();
}

static volatile u32 counter;
static void counter_task(void)
{
    for (;;) counter++;         /* просто считает — и всё равно не мешает
                                   консоли: таймер отбирает у него процессор */
}

int task_start_clock(void)   { return task_create("clock", clock_task); }
int task_start_music(void)   { return task_create("music", music_task); }
int task_start_counter(void) { return task_create("counter", counter_task); }
u32 task_counter(void)       { return counter; }

/* Для монитора системы */
u32 task_idle_ticks(void) { return TK(IDLE).ticks; }
int task_count(void)
{
    int n = 0;
    for (int i = 0; i < TOP; i++) if (TK(i).used) n++;
    return n;
}

/* Для диспетчера задач (tasks.c): сведения о задаче i. 0 — такой задачи нет */
int task_get(int i, char *name, u32 *ticks)
{
    if (i < 0 || i >= MAX_TASKS || !TK(i).used) return 0;
    memcpy(name, TK(i).name, 16);
    *ticks = TK(i).ticks;
    return 1;
}
