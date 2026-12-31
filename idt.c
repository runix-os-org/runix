/* ============================================================
   idt.c — прерывания.

   Прерывание — это когда процессор бросает то, что делал, и
   прыгает в нашу функцию, а потом возвращается обратно. Так
   устройства сообщают о событиях ("нажали клавишу", "прошла
   1/100 секунды"), а процессор — об ошибках ("деление на ноль").

   IDT (Interrupt Descriptor Table) — таблица из 256 записей:
   "прерывание номер N -> прыгать по такому-то адресу".

   PIC — микросхема, которая собирает сигналы устройств (IRQ 0..15)
   и передаёт их процессору. По умолчанию она шлёт их под номерами
   8..15, а это занято исключениями процессора. Поэтому мы её
   перенастраиваем ("remap"): IRQ 0..15 -> прерывания 32..47.
   ============================================================ */
#include "runix.h"

#ifdef __x86_64__
struct idt_entry { u16 base_lo, sel; u8 ist, flags; u16 base_mid; u32 base_hi, zero; } __attribute__((packed));
struct idt_ptr { u16 limit; unsigned long base; } __attribute__((packed));
#else
struct idt_entry {
    u16 base_lo;    /* адрес обработчика, младшие 16 бит */
    u16 sel;        /* сегмент кода (0x08) */
    u8  zero;
    u8  flags;      /* 0x8E: "есть, уровень ядра, шлюз прерывания" */
    u16 base_hi;    /* адрес, старшие 16 бит */
} __attribute__((packed));

struct idt_ptr {
    u16 limit;
    u32 base;
} __attribute__((packed));

#endif

static struct idt_entry idt[256];
static struct idt_ptr   idtp;
static irq_handler_t    irq_handlers[16];
volatile u32 irq_count[16];   /* сколько раз пришло каждое IRQ */

extern u32 isr_table[48];      /* адреса заглушек из entry.asm */
extern void isr128(void), isr129(void);

static const char *exception_names[32] = {
    "Division by zero", "Debug", "Non-maskable interrupt", "Breakpoint",
    "Overflow", "Bound range exceeded", "Invalid opcode", "Device not available",
    "Double fault", "Coprocessor segment overrun", "Invalid TSS",
    "Segment not present", "Stack-segment fault", "General protection fault",
    "Page fault", "Reserved", "x87 floating-point error", "Alignment check",
    "Machine check", "SIMD floating-point error", "Virtualization", "Control protection",
    "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved"
};

#ifdef __x86_64__
static void idt_set(int n, u32 addr)
{
    memset(&idt[n], 0, sizeof(idt[n]));
    idt[n].base_lo = addr & 0xFFFF;
    idt[n].base_mid = addr >> 16;
    idt[n].sel = 0x08;
    idt[n].flags = 0x8E;
}
#else
static void idt_set(int n, u32 addr)
{
    idt[n].base_lo = addr & 0xFFFF;
    idt[n].base_hi = addr >> 16;
    idt[n].sel     = 0x08;
    idt[n].zero    = 0;
    idt[n].flags   = 0x8E;
}
#endif

/* Перенастроить PIC: IRQ 0..7 -> 32..39, IRQ 8..15 -> 40..47 */
static void pic_remap(void)
{
    outb(0x20, 0x11); outb(0xA0, 0x11);   /* начать настройку */
    outb(0x21, 32);   outb(0xA1, 40);     /* с какого номера */
    outb(0x21, 4);    outb(0xA1, 2);      /* как соединены два PIC */
    outb(0x21, 1);    outb(0xA1, 1);      /* режим 8086 */
    outb(0x21, 0);    outb(0xA1, 0);      /* все IRQ разрешены */
}

void idt_init(void)
{
    for (int i = 0; i < 48; i++)
        idt_set(i, isr_table[i]);
    idt_set(0x80, (u32)isr128);
    idt[0x80].flags = 0xEE;     /* DPL 3: вызывать могут и программы */
    idt_set(0x81, (u32)isr129);
    idtp.limit = sizeof(idt) - 1;
    idtp.base  = (unsigned long)&idt;
    __asm__ volatile("lidt %0" : : "m"(idtp));
    pic_remap();
}

void irq_install(int irq, irq_handler_t h)
{
    irq_handlers[irq] = h;
}

/* (4.4) отчёт о панике — в память, которая не стирается при перезагрузке
   кнопкой; при следующем запуске он ляжет в /var/panic.txt, а стол его покажет */
#define PANIC_REC ((u32 *)0x1B4E000)
#define PANIC_MAGIC 0x43494E50u
static u32 rec_sum(const char *s) { u32 h = 0x1234; while (*s) h = h * 31 + (u8)*s++; return h; }
int panic_last;
static int panic_auto;                          /* (4.7) сервер: клавишу нажать некому — перезагрузиться самому */
void panic_saved_check(void)
{
    panic_auto = server_mode();                 /* узнать заранее: после паники диск трогать нельзя */
    if (PANIC_REC[0] != PANIC_MAGIC) return;
    PANIC_REC[0] = 0;
    char *t = (char *)(PANIC_REC + 2);
    t[1999] = 0;
    if (rec_sum(t) != PANIC_REC[1]) return;
    fs_mkdir("/var");                               /* на Live CD её нет */
    fs_write_file("/var/panic.txt", t, strlen(t));
    panic_last = 1;
    klog("Last time: KERNEL PANIC - the report is in /var/panic.txt");
}

/* Исключение процессора: дальше работать нельзя — показываем,
   что случилось, и ждём клавишу для перезагрузки */
static const char *stk_task;                         /* (4.5) чей стек переполнился (task.c) */
static void kernel_panic(struct regs *r)
{
    if (in_panic && panic_auto) cpu_reset();     /* упало ещё раз, пока показываем первую ошибку: её отчёт уже сохранён */
    putch_hook = 0;         /* ошибка могла случиться в RuniDesk — */
    vga_text();             /* возвращаем текстовый экран */
    set_color(WHITE, RED);
    screen_clear();
    char *t = (char *)(PANIC_REC + 2);
    int n = 0;
#define PR(...) do { ksprintf_n(t + n, 2000 - n, __VA_ARGS__); n += strlen(t + n); } while (0)
    PR("Runix " RUNIX_VERSION " " RUNIX_BITS ", build %u, %u s after start\n", (u32)BUILD_ID, timer_ticks() / TIMER_HZ);   /* по номеру сборки найдём место ошибки */
    PR("Exception %u: %s, error code %x\n", r->int_no, exception_names[r->int_no], r->err_code);
    if (stk_task) PR("The stack of the task \"%s\" overflowed\n", stk_task);
    if (r->int_no == 14) {                  /* Page fault: куда и зачем полезли */
        u32 addr = paging_fault_address();
        PR("Address: %08x (%s, %s)%s\n", addr, r->err_code & 2 ? "write" : "read",
           r->err_code & 1 ? "page is protected" : "page does not exist", addr < 4096 ? " - a NULL pointer" : "");
    }
    PR("EIP=%08x CS=%04x EFLAGS=%08x\n", r->eip, r->cs, r->eflags);
    PR("EAX=%08x EBX=%08x ECX=%08x EDX=%08x\nESI=%08x EDI=%08x EBP=%08x\n", r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ebp);
#ifdef __x86_64__
    unsigned long sp = r->useresp;                     /* стек: там адреса, откуда пришли */
#else
    unsigned long sp = (unsigned long)(r + 1);         /* ошибка в ядре: стек продолжается сразу за регистрами */
#endif
    if (sp > 0x100000 && sp < 0x7F00000) { PR("Stack:"); for (int i = 0; i < 12; i++) PR(" %x", (u32)((unsigned long *)sp)[i]); PR("\n"); }
    PANIC_REC[1] = rec_sum(t); PANIC_REC[0] = PANIC_MAGIC;
    kprintf("\n  *** KERNEL PANIC ***\n\n%s\n", t);
    kprintf("  The kernel stopped to protect your data.\n");
    kprintf("  After the restart Runix shows this report (/var/panic.txt).\n\n");
    kprintf(panic_auto ? "  The server restarts by itself in 10 seconds." : "  Press any key to reboot.");
    in_panic = 1;           /* (4.3) ждать настоящую клавишу и в фоновой задаче */
    outb(0xA0, 0x20); outb(0x20, 0x20);   /* (4.7) упали внутри прерывания: без EOI не пойдут ни часы, ни клавиатура */
    irq_on();               /* чтобы клавиатура работала */
    if (panic_auto) {
        u32 t = timer_ticks();
        while (!key_ready() && timer_ticks() - t < 10 * TIMER_HZ) halt();
        cpu_reset();
    }
    getkey();
    reboot();
}
void stack_panic(void *regs, const char *task) { struct regs *r = regs; stk_task = task; r->int_no = 12; kernel_panic(r); }

/* Сюда приходят ВСЕ прерывания (из isr_common в entry.asm).
   Возвращаем адрес сохранённых регистров той задачи, которую
   продолжать: обычно ту же (r), а по таймеру — может быть другую. */
u32 isr_handler(struct regs *r)
{
    user_access(r->int_no == 0x80 || (r->int_no < 32 && ((r->cs & 3) == 3 || (r->eflags & 1u << 18))));   /* (4.7) SMAP: память программ — только для её просьб и ошибок */
    if (box_on && (r->cs & 3) == 3 && box_trap(r)) return (u32)(unsigned long)r;   /* (4.6) разборщик файлов в коробке (box.c) */
    if (r->int_no < 32) {
#ifdef __x86_64__
        if (r->int_no == 14 && lx_on[task_current()] == 2 && x2q(122, 0, (char *)r, 0) == 1) return (u32)r;   /* (4.6) большая программа Linux: страницы — по мере обращения */
#endif
        if (r->int_no == 14 && prog_swap_fault(r)) return (u32)r;   /* память программы — на диске: вернули, повторить */
#ifdef __x86_64__
        if (r->int_no == 6 && linux_trap(r)) return (u32)r;          /* (4.5) просьба программы Linux (prog.c, linux.c) */
#endif
        prog_fault(r);              /* ошибка в программе — остановим только её */
        kernel_panic(r);
        return (u32)r;
    }
    if (r->int_no == 0x81) return task_yield_switch(r);  /* задача уступает */
    if (r->int_no == 0x80) return syscall(r);            /* вызов из программы */
    int irq = r->int_no - 32;
    irq_count[irq]++;
    if (irq_handlers[irq])
        irq_handlers[irq](r);
    /* "Конец прерывания" (EOI): говорим PIC, что мы закончили.
       IRQ 8..15 идут через второй PIC — ему тоже. */
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
    if (irq == 0) return task_switch(r);    /* таймер: время сменить задачу */
    return (u32)r;
}
