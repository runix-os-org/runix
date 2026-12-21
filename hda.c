/* ============================================================
   hda.c — звуковая карта Intel High Definition Audio (HDA).

   Такая карта стоит почти во всех компьютерах после 2004 года
   и в VirtualBox (Audio Controller = Intel HD Audio). Она звучит
   чисто: 16 бит, стерео, 48000 отсчётов в секунду.

   Как с ней говорить:
   - карта ("контроллер") видна в памяти (BAR0 на шине PCI);
   - звук делает "кодек" — отдельная микросхема. Ему посылаем
     команды ("глаголы") через кольцо CORB, ответы приходят в
     кольцо RIRB. Кодек состоит из узлов: DAC (цифра -> звук),
     усилители, "пины" (гнёзда: колонки, наушники). Мы включаем
     все DAC и все выходные гнёзда — так звук точно дойдёт;
   - сами отсчёты карта берёт из памяти сама ("поток"): по
     списку кусков (BDL), по кругу. Мы смотрим, где она сейчас
     играет (LPIB), и дописываем звук впереди неё.
   ============================================================ */
#include "runix.h"

#define RING     ((short *)0x80000)          /* звук по кругу: 64 КБ (та же память, что у Sound Blaster — карта одна) */
#define RING_B   0x10000
#define RING_F   (RING_B / 4)                /* кадров (левый + правый) */

static volatile u8 *mm;                       /* регистры карты */
static u32 *corb, *rirb;                      /* кольца команд и ответов */
static u32 corb_buf[256 + 64], rirb_buf[512 + 64];
static struct { u32 lo, hi, len, ioc; } bdl_buf[4 + 8];
static int ok = -1, sd, rirb_rp, codec;       /* sd — смещение регистров потока вывода */
static volatile int run, stop_at, streaming;
static u32 wpos;                              /* куда (в кадрах) мы пишем дальше */

#define R8(o)  (*(volatile u8 *)(mm + (o)))
#define R16(o) (*(volatile u16 *)(mm + (o)))
#define R32(o) (*(volatile u32 *)(mm + (o)))

static u32 verb(int nid, u32 v)               /* команда кодеку; ответ */
{
    u32 cmd = (u32)codec << 28 | (u32)nid << 20 | v;
    int wp = (R16(0x48) + 1) & 255;
    corb[wp] = cmd;
    R16(0x48) = wp;
    for (int i = 0; i < 20000; i++) {
        int rp = R16(0x58) & 255;
        if (rp != rirb_rp) { rirb_rp = (rirb_rp + 1) & 255; return rirb[rirb_rp * 2]; }
        for (volatile int k = 0; k < 50; k++) ;
    }
    return 0xFFFFFFFFu;                       /* кодек не ответил */
}
static u32 param(int nid, int p) { return verb(nid, 0xF0000 | p); }

static void timer_check(void)                 /* из прерывания таймера: тон доиграл — остановить */
{
    if (stop_at && (int)(timer_ticks() - stop_at) >= 0) { stop_at = 0; R8(sd) &= ~2; run = 0; }
}
extern void (*timer_hook3)(void);

/* (4.4) список подключений узла (откуда он берёт звук) */
static int conns(int nid, int *out, int max)
{
    u32 ll = param(nid, 0x0E);
    int n = ll & 0x7F, lng = ll & 0x80, k = 0;
    for (int i = 0; i < n && k < max; ) {
        u32 v = verb(nid, 0xF0200 | i);
        for (int j = 0; j < (lng ? 2 : 4) && i < n && k < max; j++, i++) out[k++] = lng ? (int)(v >> (16 * j) & 0x7FFF) : (int)(v >> (8 * j) & 0x7F);
    }
    return k;
}
/* (4.4) от этого узла можно дойти до DAC (через смесители и переключатели)? */
static int to_dac(int nid, int depth)
{
    int t = param(nid, 0x09) >> 20 & 15;
    if (t == 0) return 1;
    if ((t != 2 && t != 3) || depth > 3) return 0;
    int c[8], n = conns(nid, c, 8);
    for (int i = 0; i < n; i++) if (to_dac(c[i], depth + 1)) return 1;
    return 0;
}

/* Настроить узел: питание, усилители на максимум без "выключено", выход */
static void setup_node(int nid)
{
    u32 cap = param(nid, 0x09);
    int type = cap >> 20 & 15;
    verb(nid, 0x70500);                                        /* питание: включено (D0) */
    if (cap & 4) {                                             /* есть выходной усилитель */
        u32 ac = param(nid, 0x12);
        int g = ac & 0x7F;                                     /* шаг "0 дБ" */
        if (!g) g = ac >> 8 & 0x7F;
        verb(nid, 0x3B000 | g);                                /* выход: оба канала, не выключен */
    }
    if (cap & 2) {                                             /* входные усилители (у смесителя — по одному на вход) */
        int n = param(nid, 0x0E) & 0x7F, g = param(nid, 0x0D) & 0x7F;   /* g — шаг "0 дБ" */
        if (n < 1) n = 1;
        int c[16], nc = type == 2 ? conns(nid, c, 16) : 0;
        for (int i = 0; i < n && i < 16; i++)                  /* (4.4) смеситель: только входы от DAC — микрофон в колонки не пускаем (свист) */
            verb(nid, 0x37000 | i << 8 | (type == 2 && i < nc && !to_dac(c[i], 1) ? 0x80 : g));
    }
    if (type == 0) {                                           /* DAC: поток 1, канал 0, 48 кГц 16 бит стерео */
        verb(nid, 0x70610);
        verb(nid, 0x20011);
    }
    if (type == 1) {                                           /* ADC (запись): поток 2, 48 кГц 16 бит стерео */
        verb(nid, 0x70620);
        verb(nid, 0x20011);
    }
    if (type == 4) {                                           /* гнездо */
        u32 pc = param(nid, 0x0C), cfg = verb(nid, 0xF1C00);
        int dev = cfg >> 20 & 15;
        if ((pc & 0x20) && (cfg >> 30) != 1 && (dev == 0xA || dev == 0x8)) verb(nid, 0x70724);   /* микрофон / линейный вход: вход включён, питание микрофона 80% */
        if ((pc & 0x10) && (cfg >> 30) != 1 && (dev <= 2 || dev == 0xF)) {   /* умеет выход; подключено; линия/колонки/наушники */
            verb(nid, 0x707C0);                                /* выход включён (+ усилитель для наушников) */
            if (pc & 0x10000) verb(nid, 0x70C02);              /* внешний усилитель (EAPD) */
            int c[16], n = conns(nid, c, 16), sel = 0;         /* (4.4) брать звук из подключения, которое ведёт к DAC */
            for (int i = 0; i < n; i++) if (to_dac(c[i], 0)) { sel = i; break; }
            verb(nid, 0x70100 | sel);
        }
    }
}

/* (с 3.0) PCI с номером функции: на ноутбуках Intel звук — 00:1f.3, у AMD — на шине 4..7 */
static u32 cfgr(int b, int d, int f, int r) { outl(0xCF8, 0x80000000u | b << 16 | d << 11 | f << 8 | (r & 0xFC)); return inl(0xCFC); }
static void cfgw(int b, int d, int f, int r, u32 v) { outl(0xCF8, 0x80000000u | b << 16 | d << 11 | f << 8 | (r & 0xFC)); outl(0xCFC, v); }
static int try_ctrl(u32 bar, int need_analog);
/* у кодека есть настоящий выход (колонки, наушники, линия)? HDMI-кодек — нет */
static int analog_codec(void)
{
    u32 sub = param(0, 0x04);
    if (sub == 0xFFFFFFFFu || !sub) return 0;
    int fg0 = sub >> 16 & 0xFF, nfg = sub & 0xFF;
    for (int f = fg0; f < fg0 + nfg; f++) {
        if ((param(f, 0x05) & 0xFF) != 1) continue;
        u32 ws = param(f, 0x04);
        for (int n = (ws >> 16 & 0xFF); n < (ws >> 16 & 0xFF) + (int)(ws & 0xFF); n++) {
            u32 cap = param(n, 0x09);
            if ((cap >> 20 & 15) != 4 || (cap & 0x200)) continue;   /* гнездо, не цифровое */
            u32 pc = param(n, 0x0C), cfg = verb(n, 0xF1C00);
            int dv = cfg >> 20 & 15;
            if ((pc & 0x10) && (cfg >> 30) != 1 && (dv <= 2 || dv == 0xF)) return 1;
        }
    }
    return 0;
}

int hda_init(void)
{
    if (ok >= 0) return ok;
    ok = 0;
    for (int pass = 1; pass >= 0; pass--)                      /* сначала — с колонками/наушниками, потом любая */
    for (int b = 0; b < 16; b++)                               /* сначала встроенная (шина 0), HDMI видеокарты — позже */
        for (int d = 0; d < 32; d++)
            for (int f = 0; f < 8; f++) {
                u32 id = cfgr(b, d, f, 0);
                if ((id & 0xFFFF) == 0xFFFF || !id) { if (f == 0) break; continue; }
                if ((cfgr(b, d, f, 8) >> 16) == 0x0403) {      /* класс 04, подкласс 03 — HD Audio */
                    u32 lo = cfgr(b, d, f, 0x10), hi = (lo & 6) == 4 ? cfgr(b, d, f, 0x14) : 0;
                    if (!hi && (lo & ~0xFu)) {
                        cfgw(b, d, f, 4, cfgr(b, d, f, 4) | 6);   /* память + сама ходит в память */
                        if ((id & 0xFFFF) == 0x8086) cfgw(b, d, f, 0x44, cfgr(b, d, f, 0x44) & ~7u);   /* (4.4) Intel: TCSEL = TC0, иначе на части ICH звук "заикается" или молчит */
                        if (try_ctrl(lo & ~0xFu, pass)) return 1;
                    }
                }
                if (f == 0 && !(cfgr(b, d, 0, 0xC) & 0x800000)) break;
            }
    return 0;
}

static int try_ctrl(u32 bar, int need_analog)
{
    paging_map_4mb(bar & ~0x3FFFFFu);
    mm = (volatile u8 *)bar;
    R32(0x08) = 0;                                             /* сброс контроллера */
    for (int i = 0; i < 100 && (R32(0x08) & 1); i++) sleep_ms(1);
    R32(0x08) = 1;
    for (int i = 0; i < 100 && !(R32(0x08) & 1); i++) sleep_ms(1);
    sleep_ms(2);
    u16 st = R16(0x0E);                                        /* какие кодеки откликнулись */
    if (!st) return 0;
    /* кольца команд (CORB) и ответов (RIRB): по 256 записей, адреса выровнены на 128 байт */
    corb = (u32 *)(((u32)corb_buf + 127) & ~127u);
    rirb = (u32 *)(((u32)rirb_buf + 127) & ~127u);
    R8(0x4C) = 0; R8(0x5C) = 0;
    R32(0x40) = (u32)corb; R32(0x44) = 0; R8(0x4E) = 2;
    R32(0x50) = (u32)rirb; R32(0x54) = 0; R8(0x5E) = 2;
    R16(0x48) = 0;
    R16(0x4A) = 0x8000; for (int i = 0; i < 100 && !(R16(0x4A) & 0x8000); i++) ;   /* сброс указателя чтения CORB */
    R16(0x4A) = 0;      for (int i = 0; i < 100 && (R16(0x4A) & 0x8000); i++) ;
    R16(0x58) = 0x8000;                                        /* сброс указателя записи RIRB */
    rirb_rp = 0;
    R16(0x5A) = 1;
    R8(0x4C) = 2; R8(0x5C) = 2;                                /* запустить оба кольца */
    /* (с 3.0) кодек с колонками/наушниками; HDMI-кодек (на ноутбуке он часто рядом) — пропустить */
    int best = -1;
    for (int c = 0; c < 15; c++) if (st >> c & 1) { codec = c; if (analog_codec()) { best = c; break; } if (best < 0) best = -2 - c; }
    if (best < -1) { if (need_analog) return 0; best = -2 - best; }
    if (best < 0) return 0;
    codec = best;
    /* обойти кодек: корень -> группа "звук" (AFG) -> её узлы */
    u32 sub = param(0, 0x04);
    if (sub == 0xFFFFFFFFu) return 0;
    int fg0 = sub >> 16 & 0xFF, nfg = sub & 0xFF, afg = -1;
    for (int f = fg0; f < fg0 + nfg; f++) if ((param(f, 0x05) & 0xFF) == 1) afg = f;
    if (afg < 0) return 0;
    verb(afg, 0x70500);
    u32 vid = param(0, 0x00);
    if ((vid >> 16) == 0x10EC && (param(afg, 0x11) & 0xFF)) {   /* (4.4) Realtek (ноутбуки Acer...): усилитель колонок на ножке GPIO0 */
        verb(afg, 0x71601); verb(afg, 0x71701); verb(afg, 0x71501);
    }
    u32 ws = param(afg, 0x04);
    int w0 = ws >> 16 & 0xFF, nw = ws & 0xFF;
    for (int n = w0; n < w0 + nw; n++) setup_node(n);
    /* поток вывода: первый после потоков ввода */
    int iss = R16(0x00) >> 8 & 15;
    sd = 0x80 + iss * 0x20;
    R8(sd) = 1; for (int i = 0; i < 1000 && !(R8(sd) & 1); i++) ;     /* сброс потока */
    R8(sd) = 0; for (int i = 0; i < 1000 && (R8(sd) & 1); i++) ;
    struct { u32 lo, hi, len, ioc; } *bdl = (void *)(((u32)bdl_buf + 127) & ~127u);
    for (int i = 0; i < 4; i++) { bdl[i].lo = (u32)RING + i * (RING_B / 4); bdl[i].hi = 0; bdl[i].len = RING_B / 4; bdl[i].ioc = 0; }
    R32(sd + 0x18) = (u32)bdl; R32(sd + 0x1C) = 0;
    R32(sd + 0x08) = RING_B;                                   /* длина круга */
    R16(sd + 0x0C) = 3;                                        /* последний кусок списка */
    R16(sd + 0x12) = 0x0011;                                   /* 48 кГц, 16 бит, 2 канала */
    R8(sd + 2) = 0x10;                                         /* номер потока 1 (как у DAC) */
    memset(RING, 0, RING_B);
    timer_hook3 = timer_check;
    ok = 1;
    { char l[80]; ksprintf(l, "HDA: codec %d (%08x), %d widgets, stream at %x", codec, vid, nw, sd); klog(l); }
    return 1;
}

int hda_present(void) { return ok == 1; }

static void go(void) { if (!run) { R8(sd) |= 2; run = 1; } }
void hda_stop(void) { if (ok == 1) { R8(sd) &= ~2; run = 0; stop_at = 0; streaming = 0; memset(RING, 0, RING_B); } }

/* Где карта сейчас играет (в кадрах) */
static u32 play_pos(void) { return (R32(sd + 0x04) % RING_B) / 4; }

/* Тон freq Гц на ms миллисекунд (не ждёт). Волна в круге повторяется
   целым числом периодов — поэтому длинная нота звучит без щелчков. */
void hda_tone(int freq, int ms)
{
    if (ok != 1 || freq <= 0 || streaming) return;      /* играет музыка (WAV/MP3) — писк не мешает ей */
    R8(sd) &= ~2; run = 0;
    int period = 48000 / freq;
    if (period < 2) period = 2;
    int frames = RING_F / period * period, half = period / 2;
    for (int i = 0; i < RING_F; i++) {
        short v = i < frames ? ((i % period) < half ? 5000 : -5000) : 0;
        RING[i * 2] = v; RING[i * 2 + 1] = v;
    }
    R8(sd) = 1; for (int i = 0; i < 1000 && !(R8(sd) & 1); i++) ;   /* сброс: начать с начала */
    R8(sd) = 0; for (int i = 0; i < 1000 && (R8(sd) & 1); i++) ;
    R32(sd + 0x08) = frames * 4;                               /* круг — ровно целое число периодов */
    R8(sd + 2) = 0x10;
    R16(sd + 0x12) = 0x0011;
    struct { u32 lo, hi, len, ioc; } *bdl = (void *)(((u32)bdl_buf + 127) & ~127u);
    u32 len0 = (frames * 2) & ~127u;                           /* два куска (меньше нельзя), граница — кратна 128 байтам */
    bdl[0].lo = (u32)RING; bdl[0].len = len0;
    bdl[1].lo = (u32)RING + len0; bdl[1].len = frames * 4 - len0;
    R16(sd + 0x0C) = 1;
    R32(sd + 0x18) = (u32)bdl;
    stop_at = timer_ticks() + (ms * TIMER_HZ + 999) / 1000;
    if (!stop_at) stop_at = 1;
    go();
}

/* ---------- поток (WAV, MP3): дописываем звук впереди карты ---------- */
void hda_stream_start(void)
{
    if (ok != 1) return;
    R8(sd) &= ~2; run = 0; stop_at = 0;
    memset(RING, 0, RING_B);
    R8(sd) = 1; for (int i = 0; i < 1000 && !(R8(sd) & 1); i++) ;
    R8(sd) = 0; for (int i = 0; i < 1000 && (R8(sd) & 1); i++) ;
    struct { u32 lo, hi, len, ioc; } *bdl = (void *)(((u32)bdl_buf + 127) & ~127u);
    for (int i = 0; i < 4; i++) { bdl[i].lo = (u32)RING + i * (RING_B / 4); bdl[i].len = RING_B / 4; }
    R32(sd + 0x18) = (u32)bdl;
    R32(sd + 0x08) = RING_B;
    R16(sd + 0x0C) = 3;
    R8(sd + 2) = 0x10;
    R16(sd + 0x12) = 0x0011;
    wpos = RING_F / 8;                                         /* начинаем чуть впереди */
    streaming = 1;
}
/* Сколько кадров можно дописать сейчас (не догоняя карту) */
int hda_stream_space(void)
{
    if (ok != 1) return 0;
    u32 p = run ? play_pos() : 0;
    int free = (int)((p + RING_F - wpos) % RING_F) - 64;
    return free < 0 ? 0 : free;
}
/* Дописать кадры (левый, правый) и запустить, если ещё стоит */
void hda_stream_write(const short *lr, int frames)
{
    int g = sound_gain();                                     /* (4.1) общая громкость */
    for (int i = 0; i < frames; i++) {
        if (g == 100) { RING[wpos * 2] = lr[i * 2]; RING[wpos * 2 + 1] = lr[i * 2 + 1]; }
        else { RING[wpos * 2] = lr[i * 2] * g / 100; RING[wpos * 2 + 1] = lr[i * 2 + 1] * g / 100; }
        wpos = (wpos + 1) % RING_F;
    }
    go();
}
void hda_pause(int on) { if (ok != 1) return; if (on) { R8(sd) &= ~2; run = 0; } else go(); }
int  hda_playing(void) { return run; }

/* ---------- запись: первый поток ввода (0x80), свой круг в памяти 52 МБ ---------- */
#define REC_RING ((short *)(KBUF + 0x290000))         /* 64 КБ (KBUF: runix.h) */
static u32 rpos;
static struct { u32 lo, hi, len, ioc; } rbdl_buf[4 + 8];
int hda_rec_start(void)
{
    if (ok != 1) return 0;
    int isd = 0x80;
    R8(isd) = 0; R8(isd) = 1; for (int i = 0; i < 1000 && !(R8(isd) & 1); i++) ;
    R8(isd) = 0; for (int i = 0; i < 1000 && (R8(isd) & 1); i++) ;
    struct { u32 lo, hi, len, ioc; } *b = (void *)(((u32)rbdl_buf + 127) & ~127u);
    for (int i = 0; i < 4; i++) { b[i].lo = (u32)REC_RING + i * (RING_B / 4); b[i].hi = 0; b[i].len = RING_B / 4; b[i].ioc = 0; }
    memset(REC_RING, 0, RING_B);
    R32(isd + 0x18) = (u32)b; R32(isd + 0x1C) = 0;
    R32(isd + 0x08) = RING_B;
    R16(isd + 0x0C) = 3;
    R16(isd + 0x12) = 0x0011;
    R8(isd + 2) = 0x20;                                        /* поток 2 (как у ADC) */
    R8(isd) |= 2;
    rpos = 0;
    return 1;
}
/* Забрать записанное (кадры левый+правый) — сколько есть, до max */
int hda_rec_read(short *lr, int max)
{
    if (ok != 1) return 0;
    u32 p = (R32(0x80 + 0x04) % RING_B) / 4;
    int n = 0;
    while (rpos != p && n < max) { lr[n * 2] = REC_RING[rpos * 2]; lr[n * 2 + 1] = REC_RING[rpos * 2 + 1]; rpos = (rpos + 1) % RING_F; n++; }
    return n;
}
void hda_rec_stop(void) { if (ok == 1) R8(0x80) &= ~2; }
int  hda_rec_pos(void) { return ok == 1 ? (int)R32(0x80 + 0x04) : -1; }

/* Отладка: команда hda */
void cmd_hda(char *a)
{
    (void)a;
    if (!hda_init()) { kprintf("No Intel HD Audio card (VirtualBox: Settings > Audio > Intel HD Audio)\n"); return; }
    kprintf("Intel HD Audio: codec %d (chip %08x), stream registers at %x, %s\n", codec, param(0, 0x00), sd, run ? "playing" : "stopped");
    kprintf("Test: C E G\n");
    hda_tone(523, 200);
    u32 p0 = R32(sd + 0x04); sleep_ms(100); u32 p1 = R32(sd + 0x04);
    kprintf("  the card plays: position %u -> %u (%s)\n", p0, p1, p1 != p0 ? "moving - OK" : "NOT moving");
    kprintf("  ctl %x sts %x cbl %u lvi %u fmt %x bdl %x\n", R32(sd) & 0xFFFFFF, R8(sd + 3), R32(sd + 8), R16(sd + 0x0C), R16(sd + 0x12), R32(sd + 0x18));
    hda_rec_start(); int r0 = hda_rec_pos(); sleep_ms(200); int r1 = hda_rec_pos(); hda_rec_stop();
    kprintf("  recording stream: position %d -> %d (%s), ctl %x sts %x\n", r0, r1, r1 != r0 ? "moving - OK" : "NOT moving", R32(0x80) & 0xFFFFFF, R8(0x83));
    sleep_ms(150); hda_tone(659, 200); sleep_ms(250); hda_tone(784, 400); sleep_ms(450);
}

/* (4.1) для hwtest: всё о звуковом кодеке — номер, узлы, гнёзда (чтобы настроить звук на настоящем ноутбуке) */
int hda_dump(char *o, int max)
{
    int n = 0;
#define HA(...) do { if (n < max - 160) { ksprintf_n(o + n, max - n, __VA_ARGS__); n += strlen(o + n); } } while (0)
    if (!mm) { HA("HDA: no controller found\n"); return n; }
    HA("HDA: GCAP %04x, codecs %04x, chosen codec %d, ok %d\n", R16(0x00), R16(0x0E), codec, ok);
    u32 vid = param(0, 0x00), rev = param(0, 0x02), sub = param(0, 0x04);
    HA("codec vendor %08x rev %08x subnodes %08x\n", vid, rev, sub);
    if (sub == 0xFFFFFFFFu) return n;
    int fg0 = sub >> 16 & 0xFF, nfg = sub & 0xFF;
    for (int f = fg0; f < fg0 + nfg && f < 0x80; f++) {
        u32 ft = param(f, 0x05);
        HA("FG %02x type %08x subsystem %08x gpio %08x\n", f, ft, verb(f, 0xF2000), param(f, 0x11));
        if ((ft & 0xFF) != 1) continue;
        u32 ws = param(f, 0x04);
        for (int w = (ws >> 16 & 0xFF); w < (int)(ws >> 16 & 0xFF) + (int)(ws & 0xFF) && w < 0x80; w++) {
            u32 cap = param(w, 0x09), conn = param(w, 0x0E);
            HA(" N%02x cap %08x type %u conn %u", w, cap, cap >> 20 & 15, conn & 0x7F);
            if ((conn & 0x7F)) HA(" [%08x]", verb(w, 0xF0200));
            if ((cap >> 20 & 15) == 4) HA(" PIN cfg %08x pincap %08x ctl %02x eapd %02x", verb(w, 0xF1C00), param(w, 0x0C), verb(w, 0xF0700) & 0xFF, verb(w, 0xF0C00) & 0xFF);
            if (cap & 4) HA(" outamp %08x", param(w, 0x12));
            if (cap & 2) HA(" inamp %08x", param(w, 0x0D));
            HA("\n");
        }
    }
#undef HA
    return n;
}
