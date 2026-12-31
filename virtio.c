/* ============================================================
   virtio.c — (4.7) VirtIO: диск и сеть виртуальных машин в "облаке"
   (Oracle Cloud, KVM, QEMU, Proxmox).

   Облако не изображает настоящую карту Intel или контроллер IDE —
   это медленно. Вместо этого гость и хозяин договорились об общих
   очередях в памяти ("virtqueue"). Очередь — три таблицы:
     описания (desc)  — где кусок памяти, длина, кто его пишет;
     avail            — гость: "вот номера готовых цепочек";
     used             — хозяин: "эти цепочки обработаны".
   Положили цепочку в avail, стукнули в порт "notify" — хозяин
   сделал дело и записал ответ в used. Прерывания не нужны: опрос.

   Здесь "переходный" (legacy) вид устройства, регистры — в портах:
     1AF4:1000 — сеть;  1AF4:1001 — диск virtio-blk;
     1AF4:1004 — контроллер virtio-scsi (диск Oracle — на LUN 1).
   ============================================================ */
#include "runix.h"

struct vd { u32 lo, hi, len; u16 flags, next; };
struct vq { volatile struct vd *d; volatile u16 *av, *us; int n, idx; u16 io, last; };
#define VD_NEXT  1
#define VD_WRITE 2                              /* этот кусок пишет хозяин */
#define BAR() __asm__ volatile("" ::: "memory")

static u32 cfgr(int b, int d, int r) { outl(0xCF8, 0x80000000u | b << 16 | d << 11 | (r & 0xFC)); return inl(0xCFC); }
static void cfgw(int b, int d, int r, u32 v) { outl(0xCF8, 0x80000000u | b << 16 | d << 11 | (r & 0xFC)); outl(0xCFC, v); }

/* найти устройство, сбросить, договориться о возможностях; порт или 0 */
static u16 find(u16 dev_id, u32 want)
{
    for (int b = 0; b < 8; b++)
        for (int d = 0; d < 32; d++) {
            if (cfgr(b, d, 0) != ((u32)dev_id << 16 | 0x1AF4)) continue;
            u32 bar = cfgr(b, d, 0x10);
            if (!(bar & 1) || !(bar & 0xFFFC)) continue;
            cfgw(b, d, 4, (cfgr(b, d, 4) & 0xFFFF) | 5 | 0x400);   /* порты, сама ходит в память, без прерываний */
            u16 io = bar & 0xFFFC;
            outb(io + 18, 0);                            /* сброс (BIOS с этим диском уже работал) */
            outb(io + 18, 1); outb(io + 18, 3);          /* "вижу", "есть драйвер" */
            outl(io + 4, inl(io) & want);
            return io;
        }
    return 0;
}

/* Память очередей: до 36 КБ на каждую, переменным ядра столько не дать. Берём буферы карт,
   которых в этой машине нет: nvme.c (для диска), e1000.c и pcnet.c. */
int vio_busy;                                            /* 1 — буферы pcnet.c/e1000.c заняты диском VirtIO */
static u32 pool[3], pend[3];
static void *grab(u32 size, u32 align, int from)
{
    if (!pool[0]) {
        int n; void *p;
        p = nvme_mem(&n);  pool[0] = (u32)(unsigned long)p; pend[0] = pool[0] + n;
        p = pcnet_mem(&n); pool[1] = (u32)(unsigned long)p; pend[1] = pool[1] + n;
        p = e1000_mem(&n); pool[2] = (u32)(unsigned long)p; pend[2] = pool[2] + n;
    }
    for (int i = from; i < 3; i++) {
        u32 a = (pool[i] + align - 1) & ~(align - 1);
        if (a + size > pend[i]) continue;
        pool[i] = a + size;
        memset((void *)(unsigned long)a, 0, size);
        return (void *)(unsigned long)a;
    }
    return 0;
}

static int vq_open(struct vq *q, u16 io, int idx, int from)
{
    outw(io + 14, idx);
    int n = inw(io + 12);                                /* размер задаёт хозяин */
    if (!n) return 0;
    u32 a = (16 * n + 6 + 2 * n + 4095) & ~4095u, b = (6 + 8 * n + 4095) & ~4095u;
    u8 *m = grab(a + b, 4096, from);
    if (!m) { char l[60]; ksprintf(l, "VirtIO: queue %d is too long (%d)", idx, n); klog(l); return 0; }
    q->d = (void *)m; q->av = (u16 *)(m + 16 * n); q->us = (u16 *)(m + a);
    q->n = n; q->idx = idx; q->io = io; q->last = 0;
    q->av[0] = 1;                                        /* прерываний не слать */
    outl(io + 8, (u32)(unsigned long)m >> 12);
    return 1;
}
static void vd_set(struct vq *q, int i, const void *p, u32 len, int flags)
{
    q->d[i].lo = (u32)(unsigned long)p; q->d[i].hi = 0; q->d[i].len = len;
    q->d[i].flags = flags; q->d[i].next = i + 1;
}
static void vq_give(struct vq *q, int i)                 /* цепочка с i-го описания — хозяину */
{
    q->av[2 + q->av[1] % q->n] = i;
    BAR();
    q->av[1]++;
    __sync_synchronize();
    if (!(q->us[0] & 1)) outw(q->io + 16, q->idx);
}
static u32 *vq_done(struct vq *q)                        /* обработанная цепочка: {номер, длина} или 0 */
{
    if (q->us[1] == q->last) return 0;
    BAR();
    return (u32 *)(q->us + 2) + (q->last++ % q->n) * 2;
}

/* ---------- диск ---------- */
static struct vq dq;
static int kind = -1;                                    /* 0 — нет, 1 — virtio-blk, 2 — virtio-scsi */
static u32 sectors, have = 0xFFFFFFFFu;                  /* have — какие 8 секторов уже лежат в data */
static u8 *data, *hdr;                                   /* 4 КБ данных; запрос (0) и ответ (256) */
static u8 lun[4];

static int go(int nd)                                    /* отправить описания 0..nd-1 и дождаться */
{
    for (int i = 0; i < nd - 1; i++) dq.d[i].flags |= VD_NEXT;
    vq_give(&dq, 0);
    for (int i = 0; i < 30000000; i++) {                 /* диск сетевой: бывает и секунда */
        if (vq_done(&dq)) return 1;
        inb(0x80);
    }
    klog("VirtIO disk: no answer");
    kind = 0;                                            /* память отдана хозяину — больше не трогаем */
    return 0;
}
/* команда SCSI; ответ: 0 — получилось, иначе состояние (2 — "проверь", 255 — такого устройства нет) */
static int scsi(const u8 *cdb, int clen, u32 len, int wr)
{
    memset(hdr, 0, 512);
    memcpy(hdr, lun, 4);
    memcpy(hdr + 19, cdb, clen);
    int k = 0;
    vd_set(&dq, k++, hdr, 51, 0);
    if (len && wr) vd_set(&dq, k++, data, len, 0);
    vd_set(&dq, k++, hdr + 256, 108, VD_WRITE);
    if (len && !wr) vd_set(&dq, k++, data, len, VD_WRITE);
    if (!go(k) || hdr[256 + 11]) return 255;
    return hdr[256 + 10];
}
static int io(int op, u32 lba, int n)                    /* 0 — читать, 1 — писать, 4 — сбросить кэш */
{
    if (kind == 1) {
        *(u32 *)hdr = op; *(u32 *)(hdr + 4) = 0; *(u32 *)(hdr + 8) = op == 4 ? 0 : lba; *(u32 *)(hdr + 12) = 0;
        hdr[256] = 0xFF;
        int k = 0;
        vd_set(&dq, k++, hdr, 16, 0);
        if (op != 4) vd_set(&dq, k++, data, n * 512, op ? 0 : VD_WRITE);
        vd_set(&dq, k++, hdr + 256, 1, VD_WRITE);
        return go(k) && hdr[256] == 0;
    }
    u8 c[10] = { op == 4 ? 0x35 : op ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, 0, n, 0 };
    if (op == 4) memset(c + 1, 0, 9);
    for (int t = 0; t < 4 && kind == 2; t++) if (!scsi(c, 10, op == 4 ? 0 : n * 512, op == 1)) return 1;
    return 0;
}

int vdisk_init(void)
{
    if (kind >= 0) return kind > 0;
    kind = 0;
    int k = 1, q = 0;
    u16 p = find(0x1001, 1u << 9);                       /* бит 9: умеем сбрасывать кэш */
    if (!p) { p = find(0x1004, 0); k = 2; q = 2; }       /* у SCSI очередь команд — третья */
    if (!p || !vq_open(&dq, p, q, 0) || !(data = grab(4096, 4096, 0)) || !(hdr = grab(512, 512, 0))) return 0;
    vio_busy = pool[1] != (u32)(unsigned long)pcnet_mem(&q) || pool[2] != (u32)(unsigned long)e1000_mem(&q);
    outb(p + 18, 7);                                     /* "работаем" */
    kind = k;
    if (k == 1) sectors = inl(p + 24) ? 0xFFFFFFFFu : inl(p + 20);
    else for (int i = 0; i < 64 && kind && !sectors; i++) {   /* 8 устройств по 8 LUN: первый настоящий диск */
        static const u8 inq[6] = { 0x12, 0, 0, 0, 36, 0 }, cap[10] = { 0x25 };
        lun[0] = 1; lun[1] = i >> 3; lun[2] = 0x40; lun[3] = i & 7;
        if (scsi(inq, 6, 36, 0) || data[0]) continue;    /* 0 — диск; 5 — CD; 7F — пусто */
        for (int t = 0; t < 5 && !sectors; t++)          /* первый ответ бывает "меня только что включили" */
            if (!scsi(cap, 10, 8, 0) && data[6] == 2 && !data[7]) {
                sectors = (u32)data[0] << 24 | data[1] << 16 | data[2] << 8 | data[3];
                if (sectors != 0xFFFFFFFFu) sectors++;
            }
    }
    if (!sectors) kind = 0;
    char l[80]; ksprintf(l, "VirtIO disk: %s, queue %d, LUN %d:%d, %u MB", k == 1 ? "blk" : "scsi", dq.n, lun[1], lun[3], sectors / 2048); klog(l);
    return kind > 0;
}
u32 vdisk_sectors(void) { return sectors; }

static inline unsigned long irq_save(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static inline void irq_restore(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }
/* читаем сразу по 8 секторов (4 КБ): файлы лежат подряд, а каждый запрос к сетевому диску — это ожидание */
int vdisk_read(u32 lba, void *b)
{
    unsigned long f = irq_save();
    u32 a = lba & ~7u;
    int ok = kind > 0 && lba < sectors;
    if (ok && have != a) {
        have = 0xFFFFFFFFu;
        ok = io(0, a, sectors - a < 8 ? (int)(sectors - a) : 8);
        if (ok) have = a;
    }
    if (ok) memcpy(b, data + (lba - a) * 512, 512);
    irq_restore(f);
    return ok;
}
int vdisk_write(u32 lba, const void *b, int flush)
{
    unsigned long f = irq_save();
    have = 0xFFFFFFFFu;
    int ok = kind > 0 && lba < sectors;
    if (ok) { memcpy(data, b, 512); ok = io(1, lba, 1); }
    if (ok && flush) ok = io(4, 0, 0);
    irq_restore(f);
    return ok;
}

/* ---------- сеть ---------- */
#define NBUF 2048                                        /* заголовок VirtIO (10 байт), с 16-го — кадр */
#define RXN  32
#define TXN  4
static struct vq rq, tq;
static u8 *rb[RXN], *tb[TXN], nmac[6];
static u16 tx_n;

int vnet_init(void)
{
    static int done;
    if (done) return done > 0;
    done = -1;
    u16 p = find(0x1000, 1u << 5);                       /* бит 5: у карты есть MAC */
    if (!p) return 0;
    for (int i = 0; i < 6; i++) nmac[i] = inb(p + 20 + i);
    if (!vq_open(&rq, p, 0, 1) || !vq_open(&tq, p, 1, 1)) return 0;
    int n = 0;
    for (int i = 0; i < TXN; i++) if (!(tb[i] = grab(NBUF, 16, 1))) return 0;
    while (n < RXN && n < rq.n / 2 && (rb[n] = grab(NBUF, 16, 1))) n++;
    outb(p + 18, 7);
    for (int i = 0; i < n; i++) {
        vd_set(&rq, i * 2, rb[i], 10, VD_WRITE | VD_NEXT);
        vd_set(&rq, i * 2 + 1, rb[i] + 16, NBUF - 16, VD_WRITE);
        vq_give(&rq, i * 2);
    }
    char l[80]; ksprintf(l, "VirtIO network: queues %d and %d, %d buffers", rq.n, tq.n, n); klog(l);
    done = n > 0 ? 1 : -1;
    return done > 0;
}
void vnet_mac(u8 *m) { memcpy(m, nmac, 6); }
int vnet_send(const void *f, int len)
{
    for (int t = 0; ; t++) {
        while (vq_done(&tq)) ;
        if ((u16)(tx_n - tq.last) < TXN) break;
        if (t == 200) return 0;                          /* хозяин не забирает */
        sleep_ms(1);
    }
    int i = tx_n++ % TXN;
    if (len > NBUF - 16) len = NBUF - 16;
    memcpy(tb[i] + 16, f, len);                          /* заголовок — нули: обычный кадр */
    vd_set(&tq, i * 2, tb[i], 10, VD_NEXT);
    vd_set(&tq, i * 2 + 1, tb[i] + 16, len, 0);
    vq_give(&tq, i * 2);
    return 1;
}
int vnet_receive(void *f, int max)
{
    u32 *e = vq_done(&rq);
    if (!e) return 0;
    int i = e[0] / 2, len = (int)e[1] - 10;
    if (i >= RXN || !rb[i]) return -1;
    if (len > NBUF - 16) len = NBUF - 16;
    if (len > max) len = max;
    if (len > 0) memcpy(f, rb[i] + 16, len);
    vq_give(&rq, i * 2);                                 /* буфер — снова хозяину */
    return len > 0 ? len : -1;
}
