/* ============================================================
   rtc.c — часы реального времени (RTC).

   Часы живут в микросхеме CMOS и идут даже при выключенном
   компьютере (от батарейки). Читаем их через порты 0x70
   (номер ячейки) и 0x71 (значение). Обычно числа хранятся
   в BCD: 0x25 значит "25".
   ============================================================ */
#include "runix.h"

static u8 cmos(u8 reg)
{
    unsigned long f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f));   /* номер ячейки и чтение — одним махом: часы читают несколько задач */
    outb(0x70, reg);
    u8 v = inb(0x71);
    if (f & 0x200) irq_on();
    return v;
}

static int bcd(u8 v) { return (v >> 4) * 10 + (v & 0x0F); }

static void rtc_once(struct datetime *t)
{
    while (cmos(0x0A) & 0x80) ;     /* часы как раз обновляются — ждём */
    int binary = cmos(0x0B) & 4;    /* бит 2 = числа хранятся обычно, не BCD */
    u8 s = cmos(0x00), m = cmos(0x02), h = cmos(0x04);
    u8 d = cmos(0x07), mo = cmos(0x08), y = cmos(0x09), c = cmos(0x32);
    if (!binary) {
        s = bcd(s); m = bcd(m); h = bcd(h);
        d = bcd(d); mo = bcd(mo); y = bcd(y); c = bcd(c);
    }
    t->sec = s; t->min = m; t->hour = h;
    t->day = d; t->month = mo;
    t->year = (c ? c : 20) * 100 + y;
}

/* Часы могут перевернуться посреди чтения: верим, когда два чтения подряд одинаковы.
   Дата вне границ (севшая батарейка) не должна ронять календарь. */
void rtc_read(struct datetime *t)
{
    struct datetime a;
    rtc_once(t);
    for (int i = 0; i < 5; i++) {
        a = *t;
        rtc_once(t);
        if (a.sec == t->sec && a.min == t->min && a.hour == t->hour && a.day == t->day && a.month == t->month && a.year == t->year) break;
    }
    if (t->month < 1 || t->month > 12) t->month = 1;
    if (t->day < 1 || t->day > 31) t->day = 1;
    if (t->hour > 23) t->hour = 0;
    if (t->min > 59) t->min = 0;
    if (t->sec > 59) t->sec = 0;
}

/* Поставить часы (после сверки с интернетом). Пишем в том же
   виде, в каком читаем: BCD или обычные числа. */
static void cmos_write(u8 reg, u8 v)
{
    unsigned long f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f));
    outb(0x70, reg); outb(0x71, v);
    if (f & 0x200) irq_on();
}
static u8 to_bcd(int v) { return ((v / 10) << 4) | (v % 10); }

void rtc_write(const struct datetime *t)
{
    int binary = cmos(0x0B) & 4;
    u8 b = cmos(0x0B);
    cmos_write(0x0B, b | 0x80);             /* "стоп": не обновляйся, пока пишем */
    int v[7] = { t->sec, t->min, t->hour, t->day, t->month, t->year % 100, t->year / 100 };
    static const u8 reg[7] = { 0x00, 0x02, 0x04, 0x07, 0x08, 0x09, 0x32 };
    for (int i = 0; i < 7; i++) cmos_write(reg[i], binary ? v[i] : to_bcd(v[i]));
    cmos_write(0x0B, b & 0x7F);
}
