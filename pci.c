/* ============================================================
   pci.c — шина PCI.

   У каждого устройства PCI есть "конфигурационное пространство":
   256 байт сведений (кто производитель, что за устройство, какие
   порты занимает...). Читаем его так: в порт 0xCF8 пишем адрес
   (шина, устройство, функция, номер регистра), из 0xCFC читаем
   ответ. Мы смотрим только шину 0 — в VirtualBox всё на ней.
   ============================================================ */
#include "runix.h"

static u32 address(int dev, int reg)
{
    return 0x80000000u | (dev << 11) | (reg & 0xFC);
}

u32 pci_read(int dev, int reg)
{
    outl(0xCF8, address(dev, reg));
    return inl(0xCFC);
}

void pci_write(int dev, int reg, u32 value)
{
    outl(0xCF8, address(dev, reg));
    outl(0xCFC, value);
}

/* pa: 0x80000000 | шина << 16 | устройство << 11 | функция << 8 */
u32  pci_cfg_r(u32 pa, int r)        { outl(0xCF8, pa | (r & 0xFC)); return inl(0xCFC); }
void pci_cfg_w(u32 pa, int r, u32 v) { outl(0xCF8, pa | (r & 0xFC)); outl(0xCFC, v); }

/* Найти устройство по коду производителя и устройства. -1 — нет */
int pci_find(u16 vendor, u16 device)
{
    for (int dev = 0; dev < 32; dev++) {
        u32 id = pci_read(dev, 0);
        if ((id & 0xFFFF) == vendor && (id >> 16) == device) return dev;
    }
    return -1;
}
