/* ============================================================
   hwinfo.c — "Отчёт о железе" (с 2.8): что за компьютер и для
   чего у Runix есть драйвер.

     hwinfo        показать
     hwinfo save   записать в hwreport.txt (на флешку, если она
                   вставлена, иначе в /) — принесите его с
                   настоящего компьютера, и станет видно, что
                   ещё нужно сделать.
   ============================================================ */
#include "runix.h"

static u32 cfg(int bus, int dev, int fn, int r) { outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (r & 0xFC)); return inl(0xCFC); }

static const char *vendor(u16 v)
{
    switch (v) {
    case 0x8086: return "Intel"; case 0x1022: return "AMD"; case 0x10DE: return "NVIDIA"; case 0x1002: return "AMD/ATI";
    case 0x10EC: return "Realtek"; case 0x14E4: return "Broadcom"; case 0x168C: return "Qualcomm Atheros"; case 0x1814: return "Ralink";
    case 0x14C3: return "MediaTek"; case 0x80EE: return "VirtualBox"; case 0x15AD: return "VMware"; case 0x1234: return "QEMU/Bochs";
    case 0x1AF4: return "Red Hat (virtio)"; case 0x106B: return "Apple"; case 0x1B36: return "QEMU"; case 0x144D: return "Samsung";
    case 0x15B7: return "SanDisk/WD"; case 0x1C5C: return "SK hynix"; case 0x1179: return "Toshiba/Kioxia"; case 0x8087: return "Intel";
    case 0x1106: return "VIA"; case 0x1039: return "SiS"; case 0x11AB: return "Marvell"; case 0x1B21: return "ASMedia";
    }
    return "?";
}
/* класс устройства словами; *drv: 1 — у Runix есть драйвер, 0 — нет, -1 — не важно */
static const char *what(u32 cls, u16 ven, u16 dev, int *drv)
{
    u32 c = cls >> 8, sub = cls >> 16, pi = (cls >> 8) & 0xFF;
    *drv = -1;
    (void)c;
    int w = ath9k_known(ven, dev);                  /* (4.5) */
    if (lan_known((u32)dev << 16 | ven)) { *drv = 1; return "Ethernet card (driver lan, experimental)"; }
    if (w) { *drv = 1; return w == 11 ? "Wi-Fi card (Broadcom, closed driver wl: type wifi driver)" : w == 10 ? "Wi-Fi card (Broadcom, driver bwfm, experimental)" : w == 9 ? "Wi-Fi card (MediaTek, driver mwx, experimental)" : w == 8 ? "Wi-Fi 6 card (Intel, driver iwx, experimental)" : w > 4 ? "Wi-Fi 6 card (Realtek, driver rtw89, experimental)" : w == 4 ? "Wi-Fi card (Realtek, driver rtw88, experimental)" : w == 3 ? "Wi-Fi card (Intel, driver iwm, experimental)" : w == 2 ? "Wi-Fi card (Realtek, driver rtl818x, experimental)" : "Wi-Fi card (Atheros, driver ath9k, experimental)"; }
    switch (sub) {
    case 0x0101: *drv = 1; return "disk controller (IDE)";
    case 0x0106: *drv = 1; return "disk controller (SATA AHCI)";
    case 0x0108: *drv = 1; return "disk (NVMe)";
    case 0x0104: *drv = 0; return "RAID controller";
    case 0x0200:
        if (ath5k_known(ven, dev)) { *drv = 1; return "Wi-Fi card (Atheros, driver ath5k)"; }   /* (4.4) Atheros зовёт себя Ethernet */
        if (ven == 0x168C) { *drv = 0; return "Wi-Fi card (newer Atheros)"; }
        if (ven == 0x14E4 && (dev == 0x1712 || dev == 0x1713)) { *drv = 1; return "network card (wired, Broadcom BCM5906)"; }
        if ((ven == 0x1022 && dev == 0x2000)) { *drv = 1; return "network card (wired, PCnet)"; }
        if (ven == 0x8086) { static const u16 e[] = { 0x100E, 0x100F, 0x1004, 0x100C, 0x1011, 0x1026, 0x1076, 0x107C, 0x10D3, 0x10F5, 0x153A, 0x1502, 0 };
                             for (int i = 0; e[i]; i++) if (dev == e[i]) { *drv = 1; return "network card (wired, Intel e1000)"; } }
        if (ven == 0x10EC && (dev == 0x8139 || dev == 0x8136 || (dev >= 0x8161 && dev <= 0x8169))) { *drv = 1; return "network card (wired, Realtek)"; }
        *drv = 0; return "network card (wired)";
    case 0x0280: *drv = ath5k_known(ven, dev); return *drv ? "Wi-Fi card (Atheros, driver ath5k)" : "Wi-Fi card";
    case 0x0300:
        if ((ven == 0x80EE && dev == 0xBEEF) || (ven == 0x1234 && dev == 0x1111)) { *drv = 1; return "graphics (Bochs/VirtualBox VBE)"; }
        if (ven == 0x15AD && dev == 0x0405) { *drv = 1; return "graphics (VMware SVGA II)"; }
        if (ven == 0x8086 && gma_name(dev)) { *drv = 1; return "graphics (Intel GMA: backlight and panel - gma.c; picture via VESA)"; }
        if (ven == 0x8086 && igpu_card()) { *drv = 1; return "graphics (Intel HD: backlight, picture size, second monitor - igpu)"; }
        if (ven == 0x1002 && radeon_card(0)) { *drv = 1; return "graphics (AMD Radeon: backlight, picture size - radeon)"; }
        *drv = 0; return "graphics (Runix uses only the basic VESA/VGA modes)";
    case 0x0380: *drv = 0; return "graphics (other)";
    case 0x0401: *drv = ven == 0x8086 && dev == 0x2415; return "sound (AC'97)";
    case 0x0403: *drv = 1; return "sound (Intel HD Audio)";
    case 0x0600: return "host bridge";
    case 0x0601: return "ISA bridge";
    case 0x0604: return "PCI bridge";
    case 0x0680: return "bridge";
    case 0x0805: *drv = 0; return "SD card reader";
    case 0x0C03:
        if (pi == 0x20) { *drv = 1; return "USB 2.0 controller (EHCI)"; }
        if (pi == 0x30) { *drv = 1; return "USB 3 controller (xHCI)"; }
        if (pi == 0x00) { *drv = 1; return "USB 1.1 controller (UHCI)"; }
        if (pi == 0x10) { *drv = 1; return "USB 1.1 controller (OHCI)"; }
        return "USB controller";
    case 0x0C05: return "SMBus";
    case 0x0880: return "system device";
    case 0x0D11: case 0x0D80: *drv = 0; return "Bluetooth / wireless";
    }
    return "other device";
}

void cmd_hwinfo(char *arg)
{
    while (*arg == ' ') arg++;
    if (!strcmp(arg, "save")) {
        static char buf[8192];
        int n = shell_capture("hwinfo", buf, sizeof(buf) - 1);
        u32 sz;
        const char *path = fs_stat("/usb", &sz) == 2 ? "/usb/hwreport.txt" : "/hwreport.txt";
        if (fs_write_file(path, buf, n)) kprintf("Saved to %s (%d bytes).\n", path, n);
        else kprintf("Could not save %s: %s.\n", path, fs_error());
        return;
    }
    kprintf("Runix %s (%s) hardware report\n", RUNIX_VERSION, RUNIX_BITS);
    /* процессор: имя из CPUID 0x80000002..4 */
    u32 r[12], a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000));
    char name[49] = "unknown";
    if (a >= 0x80000004) {
        for (int i = 0; i < 3; i++) __asm__ volatile("cpuid" : "=a"(r[i * 4]), "=b"(r[i * 4 + 1]), "=c"(r[i * 4 + 2]), "=d"(r[i * 4 + 3]) : "a"(0x80000002 + i));
        memcpy(name, r, 48); name[48] = 0;
    }
    char *nm = name; while (*nm == ' ') nm++;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001));
    int lm = (d >> 29) & 1;
    kprintf("CPU:      %s\n          %d processor(s) working for Runix; 64-bit: %s\n", nm, cpu_count(), lm ? "yes" : "no");
    kprintf("Memory:   %u MB\n", mem_total_mb());
#ifdef __x86_64__
    if (himem_mb) kprintf("          (%u MB above 4 GB: Unix programs get up to %u MB of it)\n", himem_mb, himem_mb > 1012 ? 1012 : himem_mb);
#else
    if (himem_mb) kprintf("          (%u MB above 4 GB: only Runix 64-bit can use it)\n", himem_mb);
#endif
    if (vga_is_graphics()) kprintf("Screen:   %d x %d\n", gfx_phys_w(), gfx_phys_h());
    kprintf("Disk:     %s\n", ata_init() ? disk_kind() : "no hard disk found");
    kprintf("Network:  %s%s\n", net_card_name(), net_up() ? " (connected)" : "");
    kprintf("Sound:    %s\n", hda_present() ? "Intel HD Audio" : "no HD Audio");
    kprintf("\nPCI devices (+ = Runix has a driver, - = not yet):\n");
    int missing = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                u32 id = cfg(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF || id == 0) { if (fn == 0) break; continue; }
                u32 cls = cfg(bus, dev, fn, 8);
                int drv;
                const char *w = what(cls, id & 0xFFFF, id >> 16, &drv);
                char ven[24]; const char *vn = vendor(id & 0xFFFF);
                int k = 0; while (vn[k] && k < 16) { ven[k] = vn[k]; k++; } while (k < 11) ven[k++] = ' '; ven[k] = 0;
                kprintf(" %c %02x:%02x.%u  %04x:%04x  %s %s\n", drv == 1 ? '+' : drv == 0 ? '-' : ' ',
                        bus, dev, fn, id & 0xFFFF, id >> 16, ven, w);
                if (drv == 0) missing++;
                if (fn == 0 && !(cfg(bus, dev, 0, 0xC) & 0x800000)) break;   /* не многофункциональное */
            }
    if (missing) kprintf("\n%d device(s) without a driver yet (marked -).\n", missing);
    else kprintf("\nRunix has drivers for all the important devices here.\n");
    kprintf("To send this report: hwinfo save (to a flash drive if one is in).\n");
}
