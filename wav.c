/* ============================================================
   wav.c — проигрыватель WAV (в модуле /sys/ext.bin).

   WAV — это заголовок ("RIFF", "fmt ": частота, каналы, бит) и
   потом сами отсчёты звука. Sound Blaster 16 играет их через DMA:
   буфер из двух половин, карта играет одну, а когда доиграет —
   присылает прерывание, и мы заполняем эту половину дальше
   (а она уже играет вторую). Так звук идёт без остановок.
   Карте отдаём 8 бит, моно: 16 бит — берём старший байт,
   стерео — среднее двух каналов.

   Окно Player (Programs > Player) или команда wav ФАЙЛ.
   ============================================================ */
#include "runix.h"
#include "box/box.h"
#include "mp4.h"
#include "aac.h"

#define WAV_BUF ((u8 *)0xC00000)                /* файл целиком (до 15 МБ) */
#define WAV_MAX 0xF00000
#define DMA_BUF 0x80000                         /* 32 КБ: две половины по 16 КБ (DMA видит только 16 МБ) */
#define HALF 16384

static const u8 *pcm;                           /* начало отсчётов */
static u32 pcm_len, pos, rate, frames;
static int chans, bits, playing, paused, loaded, half_next;
static void stop_sb(void);
static void a_poll_in(void);
static char name[64], err[80];                 /* (3.4) было 60 — сообщение про звуковую карту длиннее */
static volatile u32 irqs;

static void dsp(u8 v)
{
    for (int i = 0; i < 100000 && (inb(0x22C) & 0x80); i++) ;
    outb(0x22C, v);
}

static u8 next_sample(void)                     /* следующий отсчёт: 0..255, 128 — тишина */
{
    int bpf = chans * bits / 8;
    if (pos + bpf > pcm_len) return 128;
    const u8 *p = pcm + pos;
    pos += bpf;
    int v;
    if (bits == 16) { v = (signed char)p[1]; if (chans == 2) v = (v + (signed char)p[3]) / 2; return (u8)(v * sound_gain() / 100 + 128); }
    v = p[0];
    if (chans == 2) v = (v + p[1]) / 2;
    { int g = sound_gain(); if (g != 100) v = 128 + (v - 128) * g / 100; }
    return (u8)v;
}

static void fill(int half)
{
    u8 *d = (u8 *)DMA_BUF + half * HALF;
    for (int i = 0; i < HALF; i++) d[i] = next_sample();
}

/* ============================================================
   AC'97 (Intel ICH, есть в VirtualBox: Audio Controller = ICH AC97).
   Умеет и играть, и ЗАПИСЫВАТЬ (Sound Blaster в VirtualBox — только
   играть). Звук — 16 бит стерео. Карта сама ходит по кольцу из 32
   буферов ("список дескрипторов", BDL); мы смотрим, какой буфер она
   сейчас играет (CIV), и подкладываем новые туда, где она уже была.
   Порты: NAM — микшер (громкость, частота), NABM — "бас-мастер".
   ============================================================ */
#define NB 32
#define BUFB 4096                               /* байт в буфере: 1024 отсчёта стерео */
struct bd { u32 addr; u16 samples; u16 flags; };
static struct bd bdl_out[NB] __attribute__((aligned(8))), bdl_in[NB] __attribute__((aligned(8)));
static u8 (*const abuf_out)[BUFB] = (u8 (*)[BUFB])KB_WAV, (*const abuf_in)[BUFB] = (u8 (*)[BUFB])(KB_WAV + NB * BUFB);   /* в памяти 52 МБ */
static int ac97 = -1, nam, nabm, a_last;
static u32 a_rate;

static void a_mix(int reg, u16 v) { outw(nam + reg, v); }

int ac97_init(void)
{
    if (ac97 >= 0) return ac97;
    ac97 = 0;
    int dev = pci_find(0x8086, 0x2415);
    if (dev < 0) return 0;
    pci_write(dev, 4, pci_read(dev, 4) | 0x5);          /* порты + управление шиной */
    nam = pci_read(dev, 0x10) & ~1u; nabm = pci_read(dev, 0x14) & ~1u;
    outl(nabm + 0x2C, 0x2);                             /* "холодный сброс" снят */
    for (int i = 0; i < 100 && !(inl(nabm + 0x30) & 0x100); i++) sleep_ms(2);   /* кодек готов */
    a_mix(0x00, 0);                                     /* сброс микшера */
    a_mix(0x02, 0x0000);                                /* общая громкость: максимум, не выключено */
    a_mix(0x18, 0x0808);                                /* громкость PCM */
    a_mix(0x0E, 0x0008);                                /* микрофон: включён */
    a_mix(0x1A, 0x0000);                                /* записывать: микрофон */
    a_mix(0x1C, 0x0808);                                /* усиление записи */
    a_mix(0x2A, inw(nam + 0x2A) | 1);                   /* переменная частота (VRA) */
    ac97 = 1;
    return 1;
}

static void a_rate_set(u32 rate)
{
    a_mix(0x2C, rate);                                  /* частота воспроизведения */
    a_mix(0x32, rate);                                  /* и записи */
    a_rate = inw(nam + 0x2C);                           /* какую взяла карта (без VRA — всегда 48000) */
    if (!a_rate) a_rate = 48000;
}

/* 16-битный стерео-буфер из нашего WAV (с подстройкой частоты) */
static u32 src_frac;
static int a_end_buf = -1;                      /* в каком буфере кончился звук */
static void a_fill(int i)
{
    short *d = (short *)abuf_out[i];
    int bpf = chans * bits / 8;
    for (int k = 0; k < BUFB / 4; k++) {
        int l = 0, rr = 0;
        if (pos + bpf <= pcm_len) {
            const u8 *p = pcm + pos;
            if (bits == 16) { l = (short)(p[0] | p[1] << 8); rr = chans == 2 ? (short)(p[2] | p[3] << 8) : l; }
            else { l = (p[0] - 128) << 8; rr = chans == 2 ? (p[1] - 128) << 8 : l; }
        }
        { int g = sound_gain(); if (g != 100) { l = l * g / 100; rr = rr * g / 100; } }   /* (4.1) общая громкость */
        d[k * 2] = l; d[k * 2 + 1] = rr;
        src_frac += rate;                               /* шаг по исходнику: rate / a_rate */
        while (src_frac >= a_rate) { src_frac -= a_rate; pos += bpf; }
    }
    if (pos >= pcm_len && a_end_buf < 0) a_end_buf = i;
    bdl_out[i].addr = (u32)abuf_out[i];
    bdl_out[i].samples = BUFB / 2;
    bdl_out[i].flags = 0;
}

static int a_playing, a_recording;

static void a_start_out(void)
{
    outb(nabm + 0x1B, 0x02);                            /* сброс канала PCM Out */
    for (int i = 0; i < 100 && (inb(nabm + 0x1B) & 2); i++) sleep_ms(1);
    a_rate_set(rate);
    src_frac = 0;
    a_end_buf = -1;
    for (int i = 0; i < NB; i++) a_fill(i);
    outl(nabm + 0x10, (u32)bdl_out);
    outb(nabm + 0x15, NB - 1);                          /* последний готовый буфер */
    a_last = NB - 1;
    outb(nabm + 0x1B, 0x01);                            /* поехали */
    a_playing = 1;
}

static void a_poll_out(void)                            /* подкладываем буферы, которые карта уже сыграла */
{
    int civ = inb(nabm + 0x14);
    if (a_end_buf >= 0 && civ == (a_end_buf + 1) % NB) {   /* последний буфер со звуком доигран */
        outb(nabm + 0x1B, 0); a_playing = 0; playing = 0; pos = pcm_len;
        return;
    }
    while (((a_last + 1) % NB) != civ) {            /* после конца — тишина, чтобы карта дошла до него */
        a_last = (a_last + 1) % NB;
        a_fill(a_last);
        outb(nabm + 0x15, a_last);
    }
    outw(nabm + 0x16, 0x1C);                            /* сбросить флажки состояния */

}

static void a_stop(void) { outb(nabm + 0x1B, 0); outb(nabm + 0x0B, 0); a_playing = a_recording = 0; }

/* ============================================================
   Intel HD Audio (hda.c в ядре): карта играет круг из памяти,
   мы дописываем звук впереди неё — 16 бит стерео, 48000 в секунду
   (частоту WAV подгоняем так же, как для AC'97).
   ============================================================ */
static int h_playing, h_tail, h_recording;
static u32 h_rfrac;
static void h_poll(void)
{
    if (!h_playing || paused) return;
    static short tmp[512 * 2];
    int space = hda_stream_space(), bpf = chans * bits / 8;
    while (space > 0) {
        int n = space > 512 ? 512 : space;
        for (int k = 0; k < n; k++) {
            int l = 0, r = 0;
            if (pos + bpf <= pcm_len) {
                const u8 *p = pcm + pos;
                if (bits == 16) { l = (short)(p[0] | p[1] << 8); r = chans == 2 ? (short)(p[2] | p[3] << 8) : l; }
                else { l = (p[0] - 128) << 8; r = chans == 2 ? (p[1] - 128) << 8 : l; }
            }
            tmp[k * 2] = l; tmp[k * 2 + 1] = r;
            src_frac += rate;
            while (src_frac >= 48000) { src_frac -= 48000; pos += bpf; }
        }
        hda_stream_write(tmp, n);
        space -= n;
        if (pos >= pcm_len) h_tail += n;
    }
    if (pos >= pcm_len && h_tail > 16384 + 1024) { hda_stop(); h_playing = 0; playing = 0; pos = pcm_len; }   /* доиграл (круг — 16384 кадров) */
}

static void stop(void)
{
    if (h_playing) { hda_stop(); h_playing = 0; playing = 0; return; }
    if (ac97 == 1 && (a_playing || a_recording)) { a_stop(); playing = 0; return; }
    stop_sb();
}

static void stop_sb(void)
{
    if (!playing) return;
    dsp(0xDA);                                  /* закончить 8-битное "кольцо" */
    dsp(0xD0);
    playing = 0;
    sound_irq_hook = 0;
}

static void on_irq(void)                        /* половина доиграна — дописать её */
{
    irqs++;
    if (!playing || paused) return;
    if (pos >= pcm_len) { stop(); desk_redraw(); return; }
    fill(half_next);
    half_next ^= 1;
}

static int parse(int n)
{
    const u8 *b = WAV_BUF;
    if (n < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { ksprintf(err, "not a WAV file"); return 0; }
    int p = 12, fmt = 0;
    while (p + 8 <= n) {                        /* (4.5) len — из файла: дальше конца не верим (иначе p уходит в минус и цикл вечный) */
        u32 len = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | (u32)b[p + 7] << 24;
        if (!memcmp(b + p, "fmt ", 4)) {
            if (len < 16 || p + 24 > n) break;
            int tag = b[p + 8] | b[p + 9] << 8;
            chans = b[p + 10] | b[p + 11] << 8;
            rate = b[p + 12] | b[p + 13] << 8 | b[p + 14] << 16 | (u32)b[p + 15] << 24;
            bits = b[p + 22] | b[p + 23] << 8;
            if (tag != 1) { ksprintf(err, "compressed WAV is not supported"); return 0; }
            if ((bits != 8 && bits != 16) || chans < 1 || chans > 2 || rate < 4000 || rate > 48000) { ksprintf(err, "unsupported WAV (%d bit, %d ch)", bits, chans); return 0; }
            fmt = 1;
        } else if (!memcmp(b + p, "data", 4) && fmt) {
            pcm = b + p + 8;
            pcm_len = len;
            if (pcm_len > (u32)(n - p - 8)) pcm_len = n - p - 8;
            frames = pcm_len / (chans * bits / 8);
            return 1;
        }
        if (len > (u32)(n - p - 8)) break;
        p += 8 + len + (len & 1);
    }
    ksprintf(err, "no sound data in the file");
    return 0;
}

int mp3_to_pcm8(const u8 *in, int n, u8 *out, int max, int *rate, void (*progress)(int pct));   /* mp3.c */
int web_bg_busy(void);                                  /* web.c: идёт фоновая загрузка (её память занята) */
static const char *prog_kind = "Decoding MP3...";
static void mp3_progress(int pct)
{
    ksprintf(err, "%s %d%%", T(prog_kind), pct);
    gfx_rect(SCREEN_W / 2 - 110, SCREEN_H / 2 - 14, 220, 28, BLACK);       /* окошко поверх всего: стол сейчас занят */
    gfx_frame(SCREEN_W / 2 - 110, SCREEN_H / 2 - 14, 220, 28, YELLOW);
    gfx_text(SCREEN_W / 2 - 100, SCREEN_H / 2 - 8, err, YELLOW);
    gfx_rect(SCREEN_W / 2 - 100, SCREEN_H / 2 + 4, pct * 2, 4, LIGHTGREEN);
    gfx_show();
}

/* MP3: файл — в верхнюю память, распаковать в WAV_BUF (8 бит моно) */
static int open_mp3(const char *path)
{
    if (!himem_ok()) { ksprintf(err, "MP3 needs 96 MB of memory"); return 0; }
    int big = 1024 + BOOT_MEM_KB >= 128 * 1024 && !web_bg_busy();
    u8 *in = (u8 *)(big ? 0x7000000 : 0x5000000);       /* 112..124 МБ (место фоновых загрузок) или 80..87 МБ */
    int n = fs_read_file(path, in, big ? 0xBF0000 : 0x780000);
    if (n < 0) { ksprintf(err, "%s", fs_error()); return 0; }
    int r = 0;
    prog_kind = "Decoding MP3...";
    int got = mp3_to_pcm8(in, n, (u8 *)WAV_BUF, WAV_MAX, &r, vga_is_graphics() ? mp3_progress : 0);
    err[0] = 0;
    if (!got) { ksprintf(err, "not an MP3 (MPEG-1 Layer III) file"); return 0; }
    pcm = WAV_BUF; pcm_len = got; rate = r; chans = 1; bits = 8; frames = got;
    loaded = 1;
    pos = 0;
    return 1;
}

/* M4A / AAC (подкасты, музыка из iTunes, звук из MP4): разобрать MP4, распаковать AAC
   в WAV_BUF (8 бит моно). Длинное — с меньшей частотой (через 2..4 отсчёта), что не влезло — отрезаем */
static struct aac m4a_aac;
static short m4a_pcm[2048 * 2];
static int open_m4a(const char *path)
{
    if (!himem_ok()) { ksprintf(err, "M4A needs 96 MB of memory"); return 0; }
    int big = 1024 + BOOT_MEM_KB >= 128 * 1024 && !web_bg_busy();
    u8 *in = (u8 *)(big ? 0x7000000 : 0x5000000);
    u32 inmax = big ? 0x900000 : 0x600000;
    void *tab = in + inmax;
    u32 tabsz = big ? 0x280000 : 0x180000;
    int n = fs_read_file(path, in, inmax);
    if (n < 0) { ksprintf(err, "%s", n == -1 && !strcmp(fs_error(), "file is too big") ? "M4A file is too big (max 9 MB)" : fs_error()); return 0; }
    static struct mp4 m;
    if (mp4_parse(&m, in, n, tab, tabsz) < 0 || m.a.kind != 'a') { ksprintf(err, "%s", m.err ? m.err : "no sound in the file"); return 0; }
    if (memcmp(m.a.codec, "mp4a", 4) || !m.a.cfg_len || aac_init(&m4a_aac, m.a.cfg, m.a.cfg_len)) { ksprintf(err, "sound is not AAC-LC"); return 0; }
    int r = m4a_aac.rate ? m4a_aac.rate : m.a.rate;
    u32 total = (u32)m.a.n * 1024;
    int step = 1;
    while (step < 4 && total / step > WAV_MAX) step++;
    u32 out = 0, k = 0;
    for (int i = 0; i < m.a.n && out < WAV_MAX; i++) {
        if (m.a.off[i] > (u32)n || m.a.size[i] > (u32)n - m.a.off[i]) break;          /* файл обрезан */
        int got = aac_decode(&m4a_aac, in + m.a.off[i], m.a.size[i], m4a_pcm);
        if (got < 0) continue;
        for (int j = 0; j < got && out < WAV_MAX; j++, k++) {
            if (k % step) continue;
            int v = (m4a_pcm[j * 2] + m4a_pcm[j * 2 + 1]) >> 9;   /* среднее каналов, старшие 8 бит */
            if (v > 127) v = 127;
            if (v < -128) v = -128;
            WAV_BUF[out++] = (u8)(v + 128);
        }
        if (vga_is_graphics() && (i & 255) == 0) { prog_kind = "Decoding M4A..."; mp3_progress(i / (m.a.n / 100 + 1)); }
    }
    err[0] = 0;
    if (!out) { ksprintf(err, "could not decode the sound"); return 0; }
    pcm = WAV_BUF; pcm_len = out; rate = r / step; chans = 1; bits = 8; frames = out;
    loaded = 1;
    pos = 0;
    return 1;
}

/* (4.6) FLAC: музыка без потерь. Файл может быть больше памяти — коробка (flac.c) просит его кусками */
static const char *flac_path;
static int flac_rd(u32 off, void *buf, int n) { return fs_read_at(flac_path, off, buf, n); }
static int open_flac(const char *path)
{
    u32 size;
    struct pcm_info p;
    const char *e;
    if (fs_stat(path, &size) != 1) { ksprintf(err, "%s", fs_error()); return 0; }
    flac_path = path;
    prog_kind = "Decoding FLAC...";
    int got = flac_to_pcm(flac_rd, size, (u8 *)WAV_BUF, WAV_MAX, &p, vga_is_graphics() ? mp3_progress : 0, &e);
    err[0] = 0;
    if (!got) { ksprintf(err, "%s", e); return 0; }
    pcm = WAV_BUF; pcm_len = got; rate = p.rate; chans = p.chans; bits = p.bits; frames = got / (chans * bits / 8);
    loaded = 1; pos = 0;
    return 1;
}

int wav_open(const char *path)
{
    stop();
    loaded = 0; err[0] = 0;
    const char *b = path;
    for (const char *q = path; *q; q++) if (*q == '/') b = q + 1;
    ksprintf(name, "%s", b);
    int pl = strlen(path);
    if (pl > 4 && (!strcmp(path + pl - 4, ".mp3") || !strcmp(path + pl - 4, ".MP3"))) return open_mp3(path);
    if (pl > 5 && (!strcmp(path + pl - 5, ".flac") || !strcmp(path + pl - 5, ".FLAC"))) return open_flac(path);
    if (pl > 4 && (!strcmp(path + pl - 4, ".m4a") || !strcmp(path + pl - 4, ".M4A") || !strcmp(path + pl - 4, ".aac") || !strcmp(path + pl - 4, ".m4b"))) return open_m4a(path);
    int n = fs_read_file(path, WAV_BUF, WAV_MAX);
    if (n < 0) { ksprintf(err, "%s", fs_error()); return 0; }
    if (!parse(n)) return 0;
    loaded = 1;
    pos = 0;
    return 1;
}

/* (3.6) звук из памяти (голос Руни, модуль ext2): n = 0 — просто замолчать. 1 — играет */
int wav_mem(const u8 *d, int n)
{
    stop();
    loaded = 0;
    if (n <= 0 || n > WAV_MAX) return 0;
    memcpy(WAV_BUF, d, n);
    if (!parse(n)) return 0;
    loaded = 1; pos = 0; ksprintf(name, "Runi");
    return wav_play();
}

int wav_play(void)
{
    if (!loaded) return 0;
    if (fs_setting_get(SET_SOUND_OFF) == 1) { ksprintf(err, "sound is off in Settings"); return 0; }
    if (hda_present()) {                                /* Intel HD Audio */
        if (playing) { paused = !paused; hda_pause(paused); return 1; }
        if (pos >= pcm_len) pos = 0;
        playing = 1; paused = 0;
        src_frac = 0; h_tail = 0;
        hda_stream_start();
        h_playing = 1;
        h_poll();
        return 1;
    }
    if (ac97_init()) {                                  /* AC'97 */
        if (playing) { paused = !paused; outb(nabm + 0x1B, paused ? 0 : 1); return 1; }
        if (pos >= pcm_len) pos = 0;
        playing = 1; paused = 0;
        a_start_out();
        return 1;
    }
    if (!sound_card()) { ksprintf(err, "no sound card (VirtualBox: Audio > ICH AC97 or SoundBlaster 16)"); return 0; }
    if (playing) { paused = !paused; dsp(paused ? 0xD0 : 0xD4); return 1; }   /* пауза / дальше */
    if (pos >= pcm_len) pos = 0;
    fill(0); fill(1);
    half_next = 0;
    playing = 1; paused = 0;
    sound_irq_hook = on_irq;
    outb(0x0A, 0x05);                           /* DMA, канал 1: по кругу ("auto-init"), память -> карта */
    outb(0x0C, 0);
    outb(0x0B, 0x59);
    outb(0x02, DMA_BUF & 0xFF); outb(0x02, (DMA_BUF >> 8) & 0xFF);
    outb(0x83, DMA_BUF >> 16);
    outb(0x03, (2 * HALF - 1) & 0xFF); outb(0x03, (2 * HALF - 1) >> 8);
    outb(0x0A, 0x01);
    dsp(0xD1);                                  /* динамики */
    dsp(0x41); dsp(rate >> 8); dsp(rate & 0xFF);    /* частота (SB16) */
    dsp(0xC6); dsp(0x00);                       /* 8 бит, по кругу, моно, без знака */
    dsp((HALF - 1) & 0xFF); dsp((HALF - 1) >> 8);   /* прерывание — после каждой половины */
    return 1;
}

void wav_stop(void) { stop(); pos = 0; }

/* ---------- запись с микрофона ----------
   Карта сама пишет звук в DMA-буфер (две половины), а мы по
   прерыванию забираем доигранную... то есть дописанную половину
   в WAV_BUF. 8 бит, моно, 11025 отсчётов в секунду, до 30 секунд. */
#define REC_RATE 11025
#define HQ_RATE  24000
static int h_hq, h_odd, h_peak[2];                      /* (4.7) HD Audio: запись в файл — 24 кГц, 16 бит, до 2 минут */
#define REC_BPS (h_hq ? HQ_RATE * 2 : REC_RATE)         /* байт в секунду */
#define REC_MAX (wav_ring_mode ? WAV_MAX - 44 - HALF : h_hq ? HQ_RATE * 2 * 120 : REC_RATE * 30)   /* (4.3) запись экрана со звуком — дольше */
/* (4.3) запись экрана (desk.c, wav_ring_mode): память 0xC00000 занята видео — звук в кольцо 128 КБ
   (верхняя память), стол дописывает его в файл */
#define SCR_AUD ((u8 *)(HI_TASK_MEM + 0x3C0000))
#define REC_PUT(v) do { u8 v_ = (v); if (wav_ring_mode) SCR_AUD[rec_len & 0x1FFFF] = v_; else WAV_BUF[44 + rec_len] = v_; rec_len++; } while (0)
static int recording;
static u32 rec_len;
static char rec_path[FS_PATH_MAX];

static void rec_irq(void)
{
    irqs++;
    if (!recording) return;
    u8 *src = (u8 *)DMA_BUF + half_next * HALF;
    u32 n = rec_len + HALF > REC_MAX ? REC_MAX - rec_len : HALF;
    if (wav_ring_mode) for (u32 i = 0; i < n; i++) REC_PUT(src[i]);
    else { memcpy(WAV_BUF + 44 + rec_len, src, n); rec_len += n; }
    half_next ^= 1;
    if (rec_len >= REC_MAX) recording = 2;              /* хватит — остановим в окне */
}

static void put32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void h_poll_in(void)                         /* HD Audio: забрать записанное (48 кГц стерео -> 11025 моно 8 бит) */
{
    static short tmp[512 * 2];
    int n;
    while ((n = hda_rec_read(tmp, 512)) > 0) {
        /* (4.7) каналы не складываем: у микрофона ноутбука второй бывает пустым или перевёрнутым (сумма — тишина). Берём громкий */
        for (int i = 0; i < n * 2; i++) { int v = tmp[i] < 0 ? -tmp[i] : tmp[i]; if (v > h_peak[i & 1]) h_peak[i & 1] = v; }
        int ch = h_peak[1] > h_peak[0] * 2;
        for (int i = 0; i < n && rec_len < REC_MAX; i++) {
            if (h_hq) {                                 /* 24 кГц, 16 бит: среднее двух отсчётов */
                h_rfrac += tmp[i * 2 + ch];
                if (h_odd ^= 1) continue;
                *(short *)(WAV_BUF + 44 + rec_len) = (int)h_rfrac / 2; rec_len += 2; h_rfrac = 0;
                continue;
            }
            h_rfrac += REC_RATE;
            if (h_rfrac >= 48000) { h_rfrac -= 48000; REC_PUT((u8)((tmp[i * 2 + ch] >> 8) + 128)); }
        }
    }
    if (rec_len >= REC_MAX) recording = 2;
}
static int listen_only;                                 /* (3.4) запись для голоса: в память, без файла */
static void rec_finish(void)
{
    if (h_recording) { h_poll_in(); hda_rec_stop(); h_recording = 0; char l[60]; ksprintf(l, "HDA rec: %u bytes", rec_len); klog(l); }
    else if (ac97 == 1 && a_recording) { a_poll_in(); a_stop(); }
    else { dsp(0xDA); dsp(0xD0); }                      /* остановить */
    sound_irq_hook = 0;
    recording = 0;
    if (listen_only) { listen_only = 0; return; }
    u8 *h = WAV_BUF;                                    /* заголовок WAV: 8 бит, моно */
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + rec_len); memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); h[20] = 1; h[21] = 0; h[22] = 1; h[23] = 0;
    put32(h + 24, h_hq ? HQ_RATE : REC_RATE); put32(h + 28, REC_BPS); h[32] = 1 + h_hq; h[33] = 0; h[34] = 8 * (1 + h_hq); h[35] = 0;
    int quiet = h_hq && h_peak[0] < 40 && h_peak[1] < 40;   /* пришли одни нули */
    h_hq = 0;
    memcpy(h + 36, "data", 4); put32(h + 40, rec_len);
    if (!fs_write_file(rec_path, WAV_BUF, 44 + rec_len)) {   /* (4.7) сохранить негде (система с флешки) — послушать всё равно можно */
        if (parse(44 + rec_len)) { loaded = 1; pos = 0; ksprintf(name, "%s", T("Recorded")); }
        ksprintf(err, "%s", fs_error());
        return;
    }
    wav_open(rec_path);                                 /* записанное — сразу можно послушать */
    ksprintf(err, "%s", T(quiet ? "Recorded, but the microphone is silent" : "Recorded"));
}

/* AC'97: запись. Карта пишет в кольцо буферов (16 бит стерео),
   мы забираем готовые и складываем 8 бит моно в WAV_BUF */
static int a_in_next;
static void a_poll_in(void)
{
    int civ = inb(nabm + 0x04);
    while (a_in_next != civ && recording == 1) {
        const short *d = (const short *)abuf_in[a_in_next];
        for (int k = 0; k < BUFB / 4 && rec_len < REC_MAX; k++)
            REC_PUT((u8)(((d[k * 2] + d[k * 2 + 1]) / 2 >> 8) + 128));
        a_in_next = (a_in_next + 1) % NB;
        outb(nabm + 0x05, (civ + NB - 1) % NB);       /* все буферы до текущего — снова свободны */
        if (rec_len >= REC_MAX) recording = 2;
    }
    outw(nabm + 0x06, 0x1C);
}

static void a_start_in(void)
{
    outb(nabm + 0x0B, 0x02);                            /* сброс канала PCM In */
    for (int i = 0; i < 100 && (inb(nabm + 0x0B) & 2); i++) sleep_ms(1);
    a_mix(0x32, REC_RATE);
    u32 got = inw(nam + 0x32);
    if (got && got != REC_RATE) a_mix(0x32, got);
    for (int i = 0; i < NB; i++) { bdl_in[i].addr = (u32)abuf_in[i]; bdl_in[i].samples = BUFB / 2; bdl_in[i].flags = 0; }
    outl(nabm + 0x00, (u32)bdl_in);
    outb(nabm + 0x05, NB - 1);
    a_in_next = 0;
    outb(nabm + 0x0B, 0x01);
    a_recording = 1;
}

/* (3.4) Голос: послушать микрофон (8 бит, 11025 Гц) — без файла.
   wav_listen_start, потом wav_listen_poll (сколько уже есть), потом wav_listen_stop */
int wav_listen_start(void)
{
    if (recording) return 0;
    rec_path[0] = 0;
    listen_only = 1;
    if (!wav_record()) { listen_only = 0; return 0; }   /* запускает запись нужной карты */
    return 1;
}
int wav_listen_poll(void)
{
    if (ac97 == 1 && a_recording && recording == 1) a_poll_in();
    if (h_recording && recording == 1) h_poll_in();
    return (int)rec_len;
}
const u8 *wav_listen_stop(int *n)
{
    if (recording) { listen_only = 1; rec_finish(); }
    *n = (int)rec_len;
    return WAV_BUF + 44;
}

int wav_record(void)
{
    if (recording) { rec_finish(); return 1; }          /* второе нажатие — стоп */
    if (hda_present() && !ac97_init()) {             /* Intel HD Audio: свой поток записи */
        stop();
        struct datetime t;
        rtc_read(&t);
        const char *u = user_name();
        if (u[0]) ksprintf(rec_path, "/home/%s/rec_%02d%02d%02d.wav", u, t.hour, t.min, t.sec);
        else ksprintf(rec_path, "/rec_%02d%02d%02d.wav", t.hour, t.min, t.sec);
        rec_len = 0; recording = 1; loaded = 0; err[0] = 0; h_recording = 1; h_rfrac = 0; h_hq = !listen_only; h_odd = h_peak[0] = h_peak[1] = 0;
        if (!hda_rec_start()) { recording = 0; h_recording = h_hq = 0; ksprintf(err, "%s", T("No microphone found")); return 0; }
        return 1;
    }
    if (ac97_init()) {
        stop();
        struct datetime t;
        rtc_read(&t);
        const char *u = user_name();
        if (u[0]) ksprintf(rec_path, "/home/%s/rec_%02d%02d%02d.wav", u, t.hour, t.min, t.sec);
        else ksprintf(rec_path, "/rec_%02d%02d%02d.wav", t.hour, t.min, t.sec);
        rec_len = 0; recording = 1; loaded = 0; err[0] = 0;
        a_start_in();
        return 1;
    }
    if (!sound_card()) { ksprintf(err, "no sound card"); return 0; }
    stop();
    struct datetime t;
    rtc_read(&t);
    const char *u = user_name();
    if (u[0]) ksprintf(rec_path, "/home/%s/rec_%02d%02d%02d.wav", u, t.hour, t.min, t.sec);
    else ksprintf(rec_path, "/rec_%02d%02d%02d.wav", t.hour, t.min, t.sec);
    rec_len = 0; half_next = 0; recording = 1; loaded = 0; err[0] = 0;
    sound_irq_hook = rec_irq;
    outb(0x0A, 0x05);                                   /* DMA, канал 1: по кругу, карта -> память */
    outb(0x0C, 0);
    outb(0x0B, 0x55);
    outb(0x02, DMA_BUF & 0xFF); outb(0x02, (DMA_BUF >> 8) & 0xFF);
    outb(0x83, DMA_BUF >> 16);
    outb(0x03, (2 * HALF - 1) & 0xFF); outb(0x03, (2 * HALF - 1) >> 8);
    outb(0x0A, 0x01);
    dsp(0x42); dsp(REC_RATE >> 8); dsp(REC_RATE & 0xFF);   /* частота записи (SB16) */
    dsp(0xCE); dsp(0x00);                               /* 8 бит, по кругу, моно, без знака — ЗАПИСЬ */
    dsp((HALF - 1) & 0xFF); dsp((HALF - 1) >> 8);
    return 1;
}

/* ---------- окно Player ---------- */
static void pbutton(int x, int y, int w, const char *s, u8 bg)
{
    gfx_rect(x, y, w, 16, bg);
    s = T(s);
    gfx_text(x + (w - gfx_tw(s)) / 2, y + 4, s, WHITE);
}

void player_draw(int x, int y, int w, int h)
{
    (void)h;
    if (ac97 == 1 && a_recording && recording == 1) a_poll_in();   /* AC'97: забрать записанное */
    if (ac97 == 1 && a_playing) a_poll_out();          /* AC'97: подложить ещё звука */
    if (h_playing) h_poll();                            /* HD Audio: тоже */
    if (h_recording && recording == 1) h_poll_in();     /* HD Audio: запись */
    if (recording == 2) rec_finish();                   /* 30 секунд кончились */
    gfx_rect(x + 4, y + 4, w - 8, 44, BLACK);
    pbutton(x + 172, y + 52, 90, recording ? "Stop rec" : "Record", recording ? RED : MAGENTA);
    if (recording) {
        char s[48];
        ksprintf(s, "%s %u.%u s", T("Recording..."), rec_len / REC_BPS, rec_len / (REC_BPS / 10) % 10);
        gfx_text(x + 10, y + 12, s, LIGHTRED);
        int lvl = 0;                                    /* громкость: насколько отсчёты далеки от тишины (128) */
        for (u32 i = rec_len > 512 ? rec_len - 512 : 0; i < rec_len; i += 4) { int d = h_hq ? *(short *)(WAV_BUF + 44 + i) >> 7 : WAV_BUF[44 + i] - 128; if (d < 0) d = -d; if (d > lvl) lvl = d; }
        gfx_rect(x + 10, y + 30, lvl * 2, 8, lvl > 90 ? RED : LIGHTGREEN);
        return;
    }
    if (!loaded) {
        gfx_text(x + 10, y + 12, T(err[0] ? err : "Open a .wav, .mp3 or .flac file from Files"), err[0] ? LIGHTRED : LIGHTGRAY);
        gfx_text(x + 10, y + 26, T("or in the terminal: wav FILE"), DARKGRAY);
        return;
    }
    gfx_text(x + 10, y + 9, name, YELLOW);
    u32 bpf = chans * bits / 8, cur = (pos < pcm_len ? pos : pcm_len) / bpf, sec = cur / rate, tot = frames / rate;
    char s[64];
    ksprintf(s, "%u:%02u / %u:%02u   %u Hz %d bit %s", sec / 60, sec % 60, tot / 60, tot % 60, rate, bits, chans == 2 ? "stereo" : "mono");
    gfx_text(x + 10, y + 22, s, LIGHTGREEN);
    u32 shown = pos < pcm_len ? pos : pcm_len;
    int bw = w - 28, fillw = (int)((u32)bw * (shown / 1024) / (pcm_len / 1024 + 1));   /* без 64-битного деления */      /* полоска: сколько сыграно */
    gfx_rect(x + 10, y + 36, bw, 6, DARKGRAY);
    gfx_rect(x + 10, y + 36, fillw, 6, playing ? LIGHTGREEN : YELLOW);
    for (int i = 0; i < 24; i++) {                  /* "эквалайзер": просто живые столбики во время игры */
        int v = playing && !paused ? (int)((pos / 997 + i * 37) % 13) : 1;
        gfx_rect(x + 10 + i * 12, y + 100 - v * 2, 9, v * 2, i < 16 ? GREEN : i < 21 ? YELLOW : RED);
    }
    pbutton(x + 10, y + 52, 80, playing && !paused ? "Pause" : "Play", playing && !paused ? BROWN : GREEN);
    pbutton(x + 96, y + 52, 70, "Stop", RED);
    if (err[0]) gfx_text(x + 10, y + 72, err, LIGHTRED);
}

void player_click(int x, int y)
{
    if (y >= 52 && y < 68 && x >= 10 && x < 90) wav_play();
    if (y >= 52 && y < 68 && x >= 96 && x < 166) wav_stop();
    if (y >= 52 && y < 68 && x >= 172 && x < 262) wav_record();
    desk_redraw();
}

int player_key(int k)
{
    if (k == ' ') { wav_play(); desk_redraw(); return 1; }
    if (k == 's' || k == 'S') { wav_stop(); desk_redraw(); return 1; }
    if (k == 'r' || k == 'R') { wav_record(); desk_redraw(); return 1; }
    return 0;
}

int player_busy(void) { return (playing && !paused) || recording; }

void cmd_wav(char *arg)
{
    if (!arg[0]) { kprintf("Usage: wav FILE.wav   (any key stops)\n"); return; }
    if (!wav_open(arg) || !wav_play()) { kprintf("wav: %s\n", err); return; }
    kprintf("Playing %s: %u Hz, %d bit, %s, %u s. Any key stops.\n", name, rate, bits, chans == 2 ? "stereo" : "mono", frames / rate);
    while (playing) {
        if (ac97 == 1 && a_playing) a_poll_out();
        if (h_playing) h_poll();
        if (key_ready()) { getkey(); break; }
        sleep_ms(50);
    }
    wav_stop();
    kprintf("Stopped (%u interrupts from the sound card).\n", irqs);
}
