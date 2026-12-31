/* ============================================================
   nvme.c — диски NVMe (M.2, почти все новые ноутбуки).

   Контроллер — устройство PCI класса 01:08:02, регистры в памяти
   (BAR0). Разговор — через очереди в памяти:
     очередь команд (SQ): 64 байта на команду — что сделать;
     очередь ответов (CQ): 16 байт — готово или ошибка.
   Есть "административная" пара очередей (настройка) и одна пара для
   чтения/записи. Пишем команду, двигаем "звонок" (doorbell) —
   контроллер сам читает/пишет память (DMA) и кладёт ответ.
   Ответ видно по биту "фазы": он меняется на каждом круге очереди.

   Как ahci.c: по одному сектору, опросом, без прерываний.
   ============================================================ */
#include "runix.h"

#define QN 16                                   /* мест в очереди */
static volatile u32 *reg;                       /* регистры (BAR0) */
static u32 dstrd;                               /* шаг между звонками */
static u32 sectors, nsid = 1;
static int ready;
static struct { u8 asq[4096], acq[4096], iosq[4096], iocq[4096], buf[4096]; } M __attribute__((aligned(4096)));   /* (4.7) одним куском — для virtio.c */
#define asq  M.asq
#define acq  M.acq
#define iosq M.iosq
#define iocq M.iocq
#define buf  M.buf
void *nvme_mem(int *n) { *n = sizeof(M); return &M; }
struct q { u8 *sq, *cq; int qid, tail, head, phase; };
static struct q adm = { asq, acq, 0, 0, 0, 1 }, io = { iosq, iocq, 1, 0, 0, 1 };

static u32 cfg_read(int bus, int dev, int fn, int r) { outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (r & 0xFC)); return inl(0xCFC); }
static void cfg_write(int bus, int dev, int fn, int r, u32 v) { outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (r & 0xFC)); outl(0xCFC, v); }
static void db(int qid, int cq, u32 v) { reg[(0x1000 + (2 * qid + cq) * (4u << dstrd)) / 4] = v; }

/* команда (16 слов) в очередь q и ждать её ответа; 1 — получилось.
   Ждём по времени (до 5 с: новый диск VirtualBox иногда думает долго),
   ответ узнаём по номеру команды (CID) — опоздавший чужой ответ пропускаем. */
static int cmd(struct q *q, const u32 *c)
{
    u16 cid = c[0] >> 16;
    memcpy(q->sq + q->tail * 64, c, 64);
    q->tail = (q->tail + 1) % QN;
    db(q->qid, 0, q->tail);
    for (long i = 0; i < 5000000; i++) {               /* inb(0x80) ~ 1 мкс: всего ~5 с */
        volatile u32 *e = (volatile u32 *)(q->cq + q->head * 16);
        if (((e[3] >> 16) & 1) == (u32)q->phase) {
            u32 w3 = e[3];
            q->head = (q->head + 1) % QN;
            if (!q->head) q->phase ^= 1;
            db(q->qid, 1, q->head);
            if ((w3 & 0xFFFF) != cid) continue;         /* ответ на старую команду */
            return ((w3 >> 17) & 0x7FF) == 0;
        }
        inb(0x80);
    }
    return 0;
}
static int admin(u32 op, u32 nsid_, u32 prp, u32 c10, u32 c11)
{
    u32 c[16] = { 0 };
    static u16 cid;
    c[0] = op | (u32)(++cid) << 16;
    c[1] = nsid_;
    c[6] = prp;
    c[10] = c10; c[11] = c11;
    return cmd(&adm, c);
}

int nvme_init(void)
{
    if (ready) return sectors > 0;
    u32 base = 0;
    for (int bus = 0; bus < 256 && !base; bus++)
        for (int dev = 0; dev < 32 && !base; dev++)
            for (int fn = 0; fn < 8 && !base; fn++) {
                u32 id = cfg_read(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) { if (fn == 0) break; continue; }
                if ((cfg_read(bus, dev, fn, 8) >> 8) == 0x010802) {
                    cfg_write(bus, dev, fn, 4, cfg_read(bus, dev, fn, 4) | 6 | 0x400);   /* память, bus master, (4.3) без прерываний INTx */
                    u32 bar = cfg_read(bus, dev, fn, 0x10);
                    base = (bar & 6) == 4 && cfg_read(bus, dev, fn, 0x14) ? pci_bar_map(0x80000000u | bus << 16 | dev << 11 | fn << 8, 0x10) : bar & ~0xFu;   /* (4.7) регистры выше 4 ГБ — через окно (paging_high) */
                    if (!base) return 0;
                }
            }
    if (!base) return 0;
    paging_map_4mb_nc(base);
    reg = (volatile u32 *)(unsigned long)base;
    dstrd = (reg[1] >> 0) & 0xF;                               /* CAP: шаг звонков (старшее слово CAP) */
    reg[0x0C / 4] = 0xFFFFFFFFu;                                /* (4.3) INTMS: все прерывания выключены — иначе на IRQ 11 "шторм" */
    reg[0x14 / 4] &= ~1u;                                       /* CC.EN = 0 */
    for (int i = 0; i < 2000000 && (reg[0x1C / 4] & 1); i++) ;  /* ждём CSTS.RDY = 0 */
    memset(asq, 0, sizeof(asq)); memset(acq, 0, sizeof(acq));
    reg[0x24 / 4] = (QN - 1) << 16 | (QN - 1);                  /* AQA: размеры */
    reg[0x28 / 4] = (u32)(unsigned long)asq; reg[0x2C / 4] = 0; /* ASQ */
    reg[0x30 / 4] = (u32)(unsigned long)acq; reg[0x34 / 4] = 0; /* ACQ */
    reg[0x14 / 4] = 1 | (6 << 16) | (4 << 20);                  /* EN, 64-байтные команды, 16-байтные ответы */
    for (int i = 0; i < 4000000 && !(reg[0x1C / 4] & 1); i++) ;
    if (!(reg[0x1C / 4] & 1)) { ready = 1; return 0; }
    reg[0x0C / 4] = 0xFFFFFFFFu;                                /* после включения — ещё раз */
    adm.tail = adm.head = 0; adm.phase = 1;
    if (!admin(0x06, nsid, (u32)(unsigned long)buf, 0, 0)) { ready = 1; return 0; }   /* Identify: пространство имён 1 */
    u32 nsze = *(u32 *)buf;
    int flb = buf[26] & 15;
    int lbads = buf[128 + flb * 4 + 2];                         /* размер сектора: 2^lbads */
    if (lbads != 9) { ready = 1; return 0; }                    /* только 512-байтные секторы */
    memset(iosq, 0, sizeof(iosq)); memset(iocq, 0, sizeof(iocq));
    if (!admin(0x05, 0, (u32)(unsigned long)iocq, (QN - 1) << 16 | 1, 1)) { ready = 1; return 0; }      /* очередь ответов 1 */
    if (!admin(0x01, 0, (u32)(unsigned long)iosq, (QN - 1) << 16 | 1, 1 << 16 | 1)) { ready = 1; return 0; }   /* очередь команд 1 -> ответы 1 */
    sectors = nsze;
    ready = 1;
    return sectors > 0;
}
u32 nvme_sectors(void) { return sectors; }

static inline unsigned long irq_save(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static inline void irq_restore(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }
static int rw(u32 op, u32 lba, int k)                          /* k секторов: до 8 (страница buf) */
{
    u32 c[16] = { 0 };
    static u16 cid;
    c[0] = op | (u32)(++cid & 0x7FFF) << 16;
    c[1] = nsid;
    c[6] = (u32)(unsigned long)buf;
    c[10] = lba; c[11] = 0; c[12] = k - 1;
    return cmd(&io, c);
}
int nvme_read_n(u32 lba, void *b, int k) { int ok = rw(0x02, lba, k); if (ok) memcpy(b, buf, k * 512); return ok; }   /* (4.7) прерывания выключены */
int nvme_read(u32 lba, void *b)
{
    unsigned long f = irq_save();
    int ok = nvme_read_n(lba, b, 1);
    irq_restore(f);
    return ok;
}
int nvme_write(u32 lba, const void *b, int flush)
{
    unsigned long f = irq_save();
    memcpy(buf, b, 512);
    int ok = rw(0x01, lba, 1);
    if (ok && flush) { u32 c[16] = { 0 }; static u16 fcid = 0x8000; c[0] = 0x00 | (u32)(++fcid | 0x8000) << 16; c[1] = nsid; ok = cmd(&io, c); }   /* FLUSH (свои номера: старший бит) */
    irq_restore(f);
    return ok;
}

/* (4.3) здоровье диска (SMART / Health, журнал 2): 512 байт -> out; 1 — получилось */
int nvme_health(u8 *out)
{
    if (!ready || !sectors) return 0;
    unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f));
    int ok = admin(0x02, 0xFFFFFFFFu, (u32)(unsigned long)buf, (127u << 16) | 2, 0);   /* Get Log Page: 128 слов, журнал 2 */
    if (ok) memcpy(out, buf, 512);
    if (f & 0x200) __asm__ volatile("sti");
    return ok;
}
