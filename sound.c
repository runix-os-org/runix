/* ============================================================
   sound.c — звук.

   Sound Blaster 16 (есть в VirtualBox): карта проигрывает
   "отсчёты" — числа, описывающие форму волны. Кладём в память
   прямоугольную волну нужной частоты, и контроллер DMA (канал 1)
   сам переносит её в карту. Карта на портах 0x220..0x22F.

   Если карты нет — встроенный динамик: таймер PIT (канал 2)
   сам делает писк нужной частоты.

   Буфер для DMA — по адресу 0x80000: DMA видит только первые
   16 МБ и куски, не пересекающие границу 64 КБ.
   ============================================================ */
#include "runix.h"

#define SB_RESET   0x226
#define SB_READ    0x22A
#define SB_WRITE   0x22C
#define SB_STATUS  0x22E
#define SND_BUF    0x80000
#define SND_RATE   10989        /* отсчётов в секунду (time constant 165) */

static int sb16, hda;

static void dsp_write(u8 v)
{
    for (int i = 0; i < 100000 && (inb(SB_WRITE) & 0x80); i++) ;
    outb(SB_WRITE, v);
}

void (*sound_irq_hook)(void);   /* проигрыватель WAV (wav.c): "половина доиграна" */

static void sb_irq(struct regs *r)
{
    (void)r;
    inb(SB_STATUS);             /* "прерывание получено" — карте */
    if (sound_irq_hook) sound_irq_hook();
}

int sound_init(void)
{
    outb(SB_RESET, 1);          /* сброс карты */
    for (int i = 0; i < 100; i++) inb(SB_RESET);
    outb(SB_RESET, 0);
    for (int i = 0; i < 100000; i++) {
        if ((inb(SB_STATUS) & 0x80) && inb(SB_READ) == 0xAA) {
            sb16 = 1;           /* ответила 0xAA — карта есть */
            break;
        }
    }
    if (sb16) {
        dsp_write(0xD1);        /* включить выход на динамики */
        dsp_write(0x40);        /* частота отсчётов: */
        dsp_write(165);         /* 256 - 1000000 / 10989 */
        irq_install(5, sb_irq);
    }
    if (!sb16) hda = hda_init();        /* нет Sound Blaster — может, Intel HD Audio */
    return sb16 || hda;
}

int sound_card(void) { return sb16 || hda; }
int sound_hda(void) { return hda; }

/* (4.1) Общая громкость 0..100 (клавиши Vol+/Vol-/Mute на ноутбуке) и значок на экране */
volatile int snd_vol = -1, snd_mute, snd_vol_dirty, osd_kind;
volatile u32 osd_until;
int sound_volume(void) { if (snd_vol < 0) { int v = fs_setting_get(SET_VOLUME); snd_vol = v >= 1 && v <= 101 ? v - 1 : 100; } return snd_vol; }
int sound_gain(void) { return snd_mute || fs_setting_get(SET_SOUND_OFF) == 1 ? 0 : sound_volume(); }
void sound_vol_key(int d)                           /* из прерывания клавиатуры: 0 — без звука, -1/+1 — тише/громче */
{
    int v = sound_volume();
    if (d == 0) snd_mute = !snd_mute;
    else { snd_mute = 0; v += d * 10; if (v < 0) v = 0; if (v > 100) v = 100; snd_vol = v; }
    snd_vol_dirty = 1;
    osd_kind = 1; osd_until = timer_ticks() + 2 * TIMER_HZ;
}
void sound_vol_save(void) { if (snd_vol_dirty) { snd_vol_dirty = 0; fs_setting_set(SET_VOLUME, sound_volume() + 1); } }
static int muted(void) { return snd_mute || fs_setting_get(SET_SOUND_OFF) == 1; }

/* Звуковая карта: заполнить буфер волной и запустить DMA */
static void sb_tone(int freq, int ms)
{
    if (hda) { hda_tone(freq, ms); return; }
    u32 len = SND_RATE * ms / 1000;
    if (len > 65535) len = 65535;
    if (len < 1) return;
    int half = SND_RATE / (2 * freq);
    if (half < 1) half = 1;
    u8 *buf = (u8 *)SND_BUF;
    for (u32 i = 0; i < len; i++)
        buf[i] = ((i / half) & 1) ? 0x60 : 0xA0;   /* 0x80 — тишина */
    outb(0x0A, 0x05);                   /* выключить канал 1 */
    outb(0x0C, 0);
    outb(0x0B, 0x49);                   /* одиночная передача, память -> карта */
    outb(0x02, SND_BUF & 0xFF);
    outb(0x02, (SND_BUF >> 8) & 0xFF);
    outb(0x83, SND_BUF >> 16);          /* страница */
    outb(0x03, (len - 1) & 0xFF);
    outb(0x03, (len - 1) >> 8);
    outb(0x0A, 0x01);                   /* включить канал 1 */
    dsp_write(0x14);                    /* играть 8-битный звук через DMA */
    dsp_write((len - 1) & 0xFF);
    dsp_write((len - 1) >> 8);
}

static void speaker(int freq)
{
    if (freq <= 0) { outb(0x61, inb(0x61) & 0xFC); return; }
    u32 div = 1193182 / freq;
    outb(0x43, 0xB6);
    outb(0x42, div & 0xFF);
    outb(0x42, div >> 8);
    outb(0x61, inb(0x61) | 3);
}

/* Нота: freq Гц (0 — тишина), ms миллисекунд. Ждёт конца. */
void sound_note(int freq, int ms)
{
    if (freq > 0 && !muted()) {
        if (sb16 || hda) sb_tone(freq, ms);
        else speaker(freq);
    }
    sleep_ms(ms);
    if (!sb16 && !hda) speaker(0);
}

/* Щелчок после изменения в Настройках, Часах: можно выключить (Настройки > Звук) */
void sound_click(int freq, int ms) { if (fs_setting_get(SET_CLICK_OFF) != 1) sound_fx(freq, ms); }

/* Короткий звук для игр: со звуковой картой не ждём */
void sound_fx(int freq, int ms)
{
    if (muted()) return;
    if (sb16 || hda) sb_tone(freq, ms);
    else sound_note(freq, ms);
}

void sfx_win(void)  { sound_note(523, 110); sound_note(659, 110); sound_note(784, 280); }
void sfx_lose(void) { sound_note(392, 160); sound_note(330, 160); sound_note(262, 330); }

/* "Ода к радости" Бетховена: частота, длительность (мс) */
static const u16 ode[][2] = {
    {330,220},{330,220},{349,220},{392,220},{392,220},{349,220},{330,220},{294,220},
    {262,220},{262,220},{294,220},{330,220},{330,330},{294,110},{294,440},
    {330,220},{330,220},{349,220},{392,220},{392,220},{349,220},{330,220},{294,220},
    {262,220},{262,220},{294,220},{330,220},{294,330},{262,110},{262,440},
    {0,0}
};

/* Сыграть мелодию; любая клавиша останавливает */
void sound_music(void)
{
    for (int i = 0; ode[i][0]; i++) {
        if (key_ready()) { getkey(); break; }
        sound_note(ode[i][0], ode[i][1]);
        sound_note(0, 50);              /* пауза, чтобы ноты не сливались */
    }
}

/* Та же мелодия для фоновой задачи: клавиши не трогаем —
   они нужны тому, кто работает в консоли */
void sound_music_background(void)
{
    for (int i = 0; ode[i][0]; i++) {
        sound_note(ode[i][0], ode[i][1]);
        sound_note(0, 50);
    }
}

/* ------------------------------------------------------------
   Музыка для программ: очередь нот. Программа кладёт ноты в
   очередь (системный вызов) и сразу работает дальше, а играет
   их фоновая задача "music" — поэтому игра не замирает, пока
   звучит мелодия.
   ------------------------------------------------------------ */
#define MQ 256
static u16 mq_freq[MQ], mq_ms[MQ];
static volatile int mq_head, mq_tail, mq_task_started, mq_playing;

static void music_queue_task(void)
{
    for (;;) {
        if (mq_head == mq_tail) { mq_playing = 0; sleep_ms(20); continue; }
        int f = mq_freq[mq_head], ms = mq_ms[mq_head];
        mq_head = (mq_head + 1) % MQ;
        mq_playing = 1;
        sound_note(f, ms);
    }
}

/* Добавить ноту (freq = 0 — пауза). 0 — очередь полна */
int music_note(int freq, int ms)
{
    if (!mq_task_started) { mq_task_started = 1; task_create("music", music_queue_task); }
    int next = (mq_tail + 1) % MQ;
    if (next == mq_head) return 0;
    if (ms < 1) ms = 1;
    if (ms > 4000) ms = 4000;
    mq_freq[mq_tail] = freq < 0 ? 0 : freq > 20000 ? 20000 : freq;
    mq_ms[mq_tail] = ms;
    mq_tail = next;
    return 1;
}

/* Сколько нот ещё не сыграно */
int music_pending(void) { return (mq_tail - mq_head + MQ) % MQ + mq_playing; }
void music_stop(void) { mq_head = mq_tail; }

/* (4.1) volume [0..100 | mute | up | down] — общая громкость */
void cmd_volume(char *a)
{
    while (*a == ' ') a++;
    if (!strcmp(a, "mute")) sound_vol_key(0);
    else if (!strcmp(a, "up")) sound_vol_key(1);
    else if (!strcmp(a, "down")) sound_vol_key(-1);
    else if (*a >= '0' && *a <= '9') { int ok, v = atoi(a, &ok); if (v > 100) v = 100; snd_vol = v; snd_mute = 0; snd_vol_dirty = 1; }
    else if (*a) { kprintf("%s\n", T("Usage: volume 0..100 | up | down | mute")); return; }
    sound_vol_save();
    if (snd_mute) kprintf("%s\n", T("Sound off"));
    else kprintf("%s: %d%%\n", T("Volume"), sound_volume());
}
