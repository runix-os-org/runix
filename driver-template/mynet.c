/* ============================================================
   mynet.c — template of a wired network card driver for Runix.
   Шаблон драйвера сетевой карты. Инструкция: docs/DRIVERS.md.
   A small complete example / готовый небольшой пример: pcnet.c.

   Licence: GPL v2. If you use code of another project, name it here.
   Source of information about the card / откуда сведения о карте: TODO (datasheet, link)
   Tested on / проверено на: TODO (computer, PCI id, or "not tested")
   ============================================================ */
#include "runix.h"

#define VENDOR 0x1234           /* TODO: PCI id of the card / код карты */
#define DEVICE 0x5678

#define RX_COUNT 16
#define BUF_SIZE 1544           /* Ethernet frame + CRC + spare */

static u32 io;                  /* I/O ports (BAR0) / порты карты */
static u8  mac[6];
static u8  rx_buf[RX_COUNT][BUF_SIZE] __attribute__((aligned(16)));

/* Find and start the card. 1 — works, 0 — no card (this is not an error).
   Найти и включить карту. 1 — работает, 0 — карты нет (это не ошибка). */
int mynet_init(void)
{
    int dev = pci_find(VENDOR, DEVICE);
    if (dev < 0) return 0;
    pci_write(dev, 0x04, pci_read(dev, 0x04) | 0x05);   /* ports + DMA (bus mastering) */
    io = pci_read(dev, 0x10) & ~3u;
    if (!io) { klog("mynet: the card has no ports"); return 0; }

    /* TODO: reset the card. Every wait needs a limit: broken hardware must not hang the system.
       Сбросить карту. У каждого ожидания — предел: сломанная карта не должна вешать систему. */

    for (int i = 0; i < 6; i++) mac[i] = inb(io + i);   /* TODO: where the card keeps its address */

    /* TODO: give rx_buf to the card. In Runix the address of a variable is its physical address.
       Отдать буферы карте. В Runix адрес переменной и есть физический адрес. */
    (void)rx_buf;

    klog("mynet: started");
    return 0;                                           /* TODO: 1 when it really works */
}

void mynet_mac(u8 *out) { memcpy(out, mac, 6); }

/* Send one Ethernet frame. 1 — sent, 0 — not. */
int mynet_send(const void *frame, int len)
{
    if (len > BUF_SIZE) return 0;
    (void)frame;                                        /* TODO */
    return 0;
}

/* Take one received frame without waiting. Length, 0 — nothing yet, -1 — a broken frame was dropped.
   Never write more than max bytes, never trust the length from the card.
   Забрать один кадр, не ожидая. Не писать больше max байт и не верить длине от карты. */
int mynet_receive(void *frame, int max)
{
    (void)frame; (void)max;                             /* TODO */
    return 0;
}
