/* ============================================================
   arm/cloud.c — диск и сеть облачной машины ARM (на месте ata.c).

   Общий virtio.c знает "старый" VirtIO: регистры в портах ПК.
   У ARM портов нет, а устройства бывают только нового вида
   (VirtIO 1.0): регистры в памяти, где — сказано в списке
   возможностей PCI. Здесь — переводчик: на вид старые порты
   (0xE000 — сеть, 0xE100 — диск), внутри — новые регистры.
   ============================================================ */
#include "runix.h"
#include "cloud.h"

struct dev { u16 id; unsigned long com, note, cfg; u32 mult, qoff[8]; int sel; };
static struct dev dv[2];                                   /* 0 — сеть, 1 — диск */
static u32 cf8;
#define R8(a)  (*(volatile u8 *)(a))
#define R16(a) (*(volatile u16 *)(a))
#define R32(a) (*(volatile u32 *)(a))

static unsigned long ecam(int b, int d, int f) { return arm_map(cloud.ecam + ((u64)(b - (int)cloud.bus0) << 20 | d << 15 | f << 12), 0); }
static void open_dev(struct dev *v, unsigned long c, u16 id)
{
    struct dev t = { .id = id };
    int p = R32(c + 0x34) & 0xFC;
    for (int k = 0; p && k < 48; k++) {
        u32 h = R32(c + p);
        if ((h & 0xFF) == 9) {                             /* "своё" производителя: где какие регистры */
            int type = h >> 24, bar = R32(c + p + 4) & 7;
            u32 off = R32(c + p + 8);
            u32 lo = bar < 6 ? R32(c + 0x10 + bar * 4) : 1;
            u64 a = lo & ~0xFu;
            if (!(lo & 1) && (lo & 6) == 4) a |= (u64)R32(c + 0x14 + bar * 4) << 32;
            if (!(lo & 1) && a && type >= 1 && type <= 4) {
                if (type == 1 && !t.com) t.com = arm_map(a + off, 0);
                if (type == 2 && !t.note) { t.note = arm_map(a + off, 0); t.mult = R32(c + p + 16); }
                if (type == 4 && !t.cfg) t.cfg = arm_map(a + off, 0);
            }
        }
        p = h >> 8 & 0xFC;
    }
    if (!t.com || !t.note || !t.cfg) { klog("VirtIO: a device without the new registers - skipped"); return; }
    R32(c + 4) = (R32(c + 4) & 0xFFFF) | 6 | 0x400;        /* память, сама ходит в память, без прерываний */
    arm_barrier();
    *v = t;
}
static void scan(void)
{
    static int done;
    if (done) return;
    done = 1;
    if (!cloud.ecam) { klog("PCI: not described by the firmware"); return; }
    u8 list[32]; int n = 1; list[0] = cloud.bus0;
    int best = 0;
    for (int i = 0; i < n; i++)
        for (int d = 0; d < 32; d++)
            for (int f = 0; f < 8; f++) {
                unsigned long c = ecam(list[i], d, f);
                u32 id = R32(c);
                if ((id & 0xFFFF) == 0xFFFF) { if (!f) break; continue; }
                u32 ht = R32(c + 0xC) >> 16 & 0xFF;
                char l[64]; ksprintf(l, "PCI %d:%d.%d: %x:%x", list[i], d, f, id & 0xFFFF, id >> 16); klog(l);
                if ((ht & 0x7F) == 1) {                    /* мост: за ним ещё шина */
                    int s = R32(c + 0x18) >> 8 & 0xFF;
                    if (s > (int)cloud.bus0 && s <= (int)cloud.bus1 && n < 32) list[n++] = s;
                } else if ((id & 0xFFFF) == 0x1AF4) {
                    u32 k = id >> 16;
                    if ((k == 0x1041 || k == 0x1000) && !dv[0].id) open_dev(&dv[0], c, 0x1000);
                    if ((k == 0x1042 || k == 0x1001) && best < 2) { open_dev(&dv[1], c, 0x1001); if (dv[1].id == 0x1001) best = 2; }
                    if ((k == 0x1048 || k == 0x1004) && best < 1) { open_dev(&dv[1], c, 0x1004); if (dv[1].id == 0x1004) best = 1; }
                }
                if (!f && !(ht & 0x80)) break;
            }
}

/* ---- шина PCI ПК (0xCF8/0xCFC): на ней "видны" только наши два устройства ---- */
static u32 fake_cfg(void)
{
    scan();
    u32 b = cf8 >> 16 & 0xFF, d = cf8 >> 11 & 31, f = cf8 >> 8 & 7, r = cf8 & 0xFC;
    if (b || f || d < 1 || d > 2 || !dv[d - 1].id) return 0xFFFFFFFFu;
    return r == 0 ? (u32)dv[d - 1].id << 16 | 0x1AF4 : r == 8 ? (d == 1 ? 0x02000000 : 0x01000000) : r == 0x10 ? 0xE001 + (d - 1) * 0x100 : 0;
}
void cloud_out(u16 port, u32 v)
{
    if (port == 0xCF8) { cf8 = v; return; }
    if ((port & 0xFE00) != 0xE000) return;
    struct dev *q = &dv[port >> 8 & 1];
    unsigned long c = q->com;
    if (!c) return;
    arm_barrier();
    switch (port & 0xFF) {
    case 4:                                                /* о чём договорились; бит 32 — "новый вид", 33 — обычные адреса памяти */
        R32(c + 8) = 0; R32(c + 12) = v;
        R32(c + 0) = 1; { u32 hi = R32(c + 4) & 3; R32(c + 8) = 1; R32(c + 12) = hi; }
        R8(c + 20) = 11; arm_barrier();
        if (!(R8(c + 20) & 8)) klog("VirtIO: the device refused our features");
        break;
    case 8: {
        u64 a = arm_pa((unsigned long)v << 12), n = R16(c + 24), us = (16 * n + 6 + 2 * n + 4095) & ~4095UL;
        u64 t[3] = { a, a + 16 * n, a + us };
        for (int i = 0; i < 3; i++) { R32(c + 32 + i * 8) = (u32)t[i]; R32(c + 36 + i * 8) = (u32)(t[i] >> 32); }
        q->qoff[q->sel & 7] = R16(c + 30);
        arm_barrier(); R16(c + 28) = 1;
        break; }
    case 14: q->sel = v; R16(c + 22) = v; break;
    case 16: R16(q->note + (unsigned long)q->qoff[v & 7] * q->mult) = v; break;
    case 18:
        R8(c + 20) = v == 7 ? 15 : v;
        if (!v) for (int i = 0; i < 100000 && R8(c + 20); i++) inb(0x80);
        break;
    }
    arm_barrier();
}
u32 cloud_in(u16 port, int size)
{
    if (port == 0xCFC) return fake_cfg();
    if ((port & 0xFE00) != 0xE000) return 0xFFFFFFFFu;
    struct dev *q = &dv[port >> 8 & 1];
    unsigned long c = q->com;
    int r = port & 0xFF;
    if (!c) return 0xFFFFFFFFu;
    if (r == 0) { R32(c) = 0; return R32(c + 4); }
    if (r == 12) { u32 n = R16(c + 24); if (n > 256) { R16(c + 24) = 256; n = 256; } return n; }   /* длинные очереди нам ни к чему */
    if (r == 18) return R8(c + 20);
    if (r >= 20) return size == 1 ? R8(q->cfg + r - 20) : R32(q->cfg + r - 20);
    return 0;
}

/* ---- диск: то, что на ПК делает ata.c ---- */
int  ata_init(void) { return vdisk_init(); }
int  ata_is_ahci(void) { return 0; }
const char *disk_kind(void) { return "VirtIO"; }
u32  ata_sectors(void) { return vdisk_sectors(); }
int  ata_read(u32 lba, void *b) { return vdisk_read(lba, b); }
int  ata_read_n(u32 lba, u8 *b, int n) { for (int i = 0; i < n; i++) if (!ata_read(lba + i, b + i * 512)) return 0; return 1; }   /* (4.7) */
int  ata_write(u32 lba, const void *b) { return vdisk_write(lba, b, 1); }
int  ata_write_fast(u32 lba, const void *b) { return vdisk_write(lba, b, 0); }
int ata_write_n(u32 lba, const u8 *b, int n, int flush) { for (int i = 0; i < n; i++) if (!(flush && i == n - 1 ? ata_write : ata_write_fast)(lba + i, b + i * 512)) return 0; return 1; }   /* (4.7) */
int  disk_smart(u8 *out) { (void)out; return 0; }
void raid_boot(void) { }
void raid_cmd(char *arg) { (void)arg; }
void ide_dma_init(void) { }
u8 *disk_buf;                                    /* для ahci.c: на ARM не нужен */
void cmd_raid(char *arg) { (void)arg; kprintf("RAID-1 needs two IDE disks: not on this machine.\n"); }
int arm_sd_runix(void)                                     /* есть ли на диске раздел Runix; нет — система в памяти */
{
    static u8 m[512], b[512];
    if (!ata_init()) { klog("Disk: not found - files stay in memory"); return 0; }
    if (ata_read(0, m) && m[510] == 0x55 && m[511] == 0xAA)
        for (int i = 0; i < 4; i++) {
            const u8 *p = m + 446 + i * 16;
            u32 st; memcpy(&st, p + 8, 4);
            if (p[4] == 0x7F && st > 1 && ata_read(st + 8 + 100, b) && !memcmp(b, "RUNIXFS1", 8)) return 1;
        }
    klog("Disk: no Runix partition - files stay in memory");
    return 0;
}
