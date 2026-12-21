/* ============================================================
   floppy.c — драйвер дисковода 1.44 МБ (без BIOS).

   Дисководом управляет микросхема FDC (Floppy Disk Controller).
   Мы говорим с ней через порты:
     0x3F2 DOR  — мотор, выбор дисковода, сброс
     0x3F4 MSR  — состояние: можно ли писать/читать команду
     0x3F5 FIFO — сюда пишем команды и отсюда читаем ответы
     0x3F7 CCR  — скорость передачи
   Когда FDC заканчивает работу, он присылает прерывание IRQ 6.

   Сами данные FDC не отдаёт процессору — их переносит
   контроллер DMA (канал 2) прямо в память по адресу DMA_BUF.
   DMA умеет работать только с памятью ниже 16 МБ и кусками,
   не пересекающими границу 64 КБ, поэтому буфер — в начале
   памяти, по адресу 0x1000.

   Адрес сектора у дискеты — "цилиндр, головка, сектор":
   18 секторов на дорожке, 2 головки (стороны), 80 цилиндров.
   ============================================================ */
#include "runix.h"

#define FDC_DOR   0x3F2
#define FDC_MSR   0x3F4
#define FDC_FIFO  0x3F5
#define FDC_CCR   0x3F7
#define DMA_BUF   0x1000

static volatile int irq6;
static int motor_on;

static void fdc_irq(struct regs *r) { (void)r; irq6 = 1; }

/* Ждать IRQ 6 (не дольше 2 секунд). 1 — дождались. */
static int wait_irq(void)
{
    u32 end = timer_ticks() + 2 * TIMER_HZ;
    while (!irq6) {
        if (timer_ticks() > end) return 0;
        halt();
    }
    irq6 = 0;
    return 1;
}

/* Отправить байт команды: ждём, пока FDC готов принять (MSR = 10xxxxxx) */
static int fdc_send(u8 b)
{
    for (int i = 0; i < 100000; i++)
        if ((inb(FDC_MSR) & 0xC0) == 0x80) { outb(FDC_FIFO, b); return 1; }
    return 0;
}

/* Прочитать байт ответа: FDC готов отдать (MSR = 11xxxxxx) */
static int fdc_recv(u8 *b)
{
    for (int i = 0; i < 100000; i++)
        if ((inb(FDC_MSR) & 0xC0) == 0xC0) { *b = inb(FDC_FIFO); return 1; }
    return 0;
}

/* "Что случилось?" — после сброса и перемещения головки */
static void sense_interrupt(u8 *st0, u8 *cyl)
{
    fdc_send(0x08);
    fdc_recv(st0);
    fdc_recv(cyl);
}

static int fdc_reset(void)
{
    u8 st0, cyl;
    irq6 = 0;
    outb(FDC_DOR, 0x00);            /* сброс */
    outb(FDC_DOR, 0x0C);            /* снова включить, разрешить DMA и IRQ */
    motor_on = 0;
    if (!wait_irq()) return 0;
    for (int i = 0; i < 4; i++) sense_interrupt(&st0, &cyl);
    outb(FDC_CCR, 0);               /* скорость 500 Кбит/с (дискета 1.44 МБ) */
    fdc_send(0x03);                 /* SPECIFY: время шага головки и др. */
    fdc_send(0xDF);
    fdc_send(0x02);
    return 1;
}

static void motor(void)
{
    if (motor_on) return;
    outb(FDC_DOR, 0x1C);            /* мотор дисковода A + включён + DMA */
    sleep_ms(300);                  /* даём раскрутиться */
    motor_on = 1;
}

/* Головку — на нужный цилиндр */
static int seek(u8 cyl, u8 head)
{
    u8 st0, c;
    irq6 = 0;
    fdc_send(0x0F);
    fdc_send(head << 2);
    fdc_send(cyl);
    if (!wait_irq()) return 0;
    sense_interrupt(&st0, &c);
    return c == cyl;
}

/* Настроить DMA канал 2: перенести 512 байт.
   write = 1 — из памяти на дискету, 0 — с дискеты в память */
static void dma_setup(int write)
{
    u32 addr = DMA_BUF, len = 512 - 1;
    outb(0x0A, 0x06);                   /* выключить канал 2 */
    outb(0x0C, 0xFF);                   /* сброс "переключателя байтов" */
    outb(0x0B, write ? 0x4A : 0x46);    /* режим: одиночный, чтение/запись */
    outb(0x04, addr & 0xFF);            /* адрес */
    outb(0x04, (addr >> 8) & 0xFF);
    outb(0x81, addr >> 16);             /* "страница" адреса */
    outb(0x05, len & 0xFF);             /* сколько байт - 1 */
    outb(0x05, len >> 8);
    outb(0x0A, 0x02);                   /* включить канал 2 */
}

/* Прочитать или записать один сектор (через DMA_BUF) */
static int fdc_rw(u32 lba, int write)
{
    u8 cyl = lba / 36, head = (lba / 18) % 2, sector = lba % 18 + 1;
    for (int attempt = 0; attempt < 3; attempt++) {
        motor();
        if (!seek(cyl, head)) { fdc_reset(); continue; }
        dma_setup(write);
        irq6 = 0;
        fdc_send(write ? 0xC5 : 0xE6);  /* WRITE DATA / READ DATA */
        fdc_send(head << 2);            /* головка и дисковод 0 */
        fdc_send(cyl);
        fdc_send(head);
        fdc_send(sector);
        fdc_send(2);                    /* размер сектора: 2 = 512 байт */
        fdc_send(18);                   /* последний сектор на дорожке */
        fdc_send(0x1B);                 /* промежуток между секторами */
        fdc_send(0xFF);
        if (!wait_irq()) { fdc_reset(); continue; }
        u8 st[7];
        for (int i = 0; i < 7; i++) fdc_recv(&st[i]);
        if ((st[0] & 0xC0) == 0) return 1;  /* биты 6-7 = 0 — успех */
        fdc_reset();
    }
    return 0;
}

int floppy_read(u32 lba, void *buf)
{
    if (!fdc_rw(lba, 0)) return 0;
    memcpy(buf, (void *)DMA_BUF, 512);
    return 1;
}

int floppy_write(u32 lba, const void *buf)
{
    memcpy((void *)DMA_BUF, buf, 512);
    return fdc_rw(lba, 1);
}

int floppy_init(void)
{
    irq_install(6, fdc_irq);
    if (!fdc_reset()) return 0;
    u8 st0, cyl;
    motor();
    irq6 = 0;
    fdc_send(0x07);                 /* RECALIBRATE: головку на цилиндр 0 */
    fdc_send(0);
    if (!wait_irq()) return 0;
    sense_interrupt(&st0, &cyl);
    return 1;
}
