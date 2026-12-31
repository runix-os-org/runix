/* ============================================================
   timer.c — системный таймер (микросхема PIT).

   PIT получает сигнал частотой 1 193 182 Гц и умеет делить его
   на число. Делим на 11932 — получаем ~100 прерываний в секунду
   (IRQ 0). Каждое прерывание — один "тик". По тикам ядро знает,
   сколько прошло времени.
   ============================================================ */
#include "runix.h"

static volatile u32 ticks;

void (*timer_hook)(void);           /* ещё что-то делать каждый тик (опрос USB) */
void (*timer_hook2)(void);          /* и второе (USB 3: xHCI)*/
void (*timer_hook3)(void);          /* и третье (звук HDA: вовремя остановить тон) */
void (*timer_hook4)(void);          /* и четвёртое (видеокарта VMware: обновить экран) */

static void timer_irq(struct regs *r)
{
    (void)r;
    ticks++;
    if (timer_hook) timer_hook();
    if (timer_hook2) timer_hook2();
    if (timer_hook3) timer_hook3();
    if (timer_hook4) timer_hook4();
    if (serial_on) serial_poll();
}

void timer_init(void)
{
    u32 div = 1193182 / TIMER_HZ;
    outb(0x43, 0x36);           /* канал 0, режим "меандр" */
    outb(0x40, div & 0xFF);     /* делитель: младший байт */
    outb(0x40, div >> 8);       /* старший байт */
    irq_install(0, timer_irq);
}

u32 timer_ticks(void) { return ticks; }

/* Подождать ms миллисекунд. Пока ждём, процессор получают
   другие задачи (task.c) */
void sleep_ms(u32 ms)
{
    u32 end = ticks + (ms * TIMER_HZ + 999) / 1000;
    task_sleep_until(end);      /* пока спим — работают другие задачи */
}
