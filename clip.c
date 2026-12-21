/* ============================================================
   clip.c — буфер обмена: общее место, куда одна программа
   кладёт текст (Ctrl+C), а другая забирает (Ctrl+V).

   Редактор: Shift+стрелки — выделить, Ctrl+C/X/V.
   Консоль и Terminal: Ctrl+V — вставить в строку команды,
                       Ctrl+C — скопировать набранную строку.
   Команды: ls | copy   — вывод команды в буфер
            paste       — напечатать буфер (paste > file.txt)
   Окно Files: Ctrl+C / Ctrl+V копируют файлы.
   ============================================================ */
#include "runix.h"

static char text[CLIP_MAX + 1];
static int  text_len;
static char file[FS_PATH_MAX];

/* С Mac (если там запущен repo.sh) буфер общий: скопировали в Runix — можно
   вставить на Mac, скопировали на Mac — Ctrl+V в Runix вставит это. */
static char mac_last[CLIP_MAX + 1];                /* что последним видели в буфере Mac */
static int  mac_busy;

/* (4.3) история: 10 последних текстов (Win+V), в верхней памяти (124 МБ + 3,875 МБ); без неё — нет истории */
#define CH_N 10
#define CH_SZ 0x3000
#define CH_MEM ((char *)(HI_TASK_MEM + 0x3E0000))
static int ch_n, ch_head;                           /* ch_head — куда положим следующий */
static u16 ch_len[CH_N];
static void hist_push(const char *t, int len)
{
    if (len <= 0 || 1024 + BOOT_MEM_KB < 128 * 1024) return;
    if (len > CH_SZ - 1) len = CH_SZ - 1;
    if (ch_n) { int last = (ch_head + CH_N - 1) % CH_N; if (ch_len[last] == len && !memcmp(CH_MEM + last * CH_SZ, t, len)) return; }
    memcpy(CH_MEM + ch_head * CH_SZ, t, len); CH_MEM[ch_head * CH_SZ + len] = 0; ch_len[ch_head] = len;
    ch_head = (ch_head + 1) % CH_N; if (ch_n < CH_N) ch_n++;
}
int clip_hist_n(void) { return ch_n; }
const char *clip_hist(int i, int *len)              /* 0 — самое новое */
{
    if (i < 0 || i >= ch_n) return 0;
    int k = (ch_head + CH_N - 1 - i) % CH_N;
    if (len) *len = ch_len[k];
    return CH_MEM + k * CH_SZ;
}
void clip_set(const char *t, int len)
{
    if (len > CLIP_MAX) len = CLIP_MAX;
    hist_push(t, len);
    memcpy(text, t, len);
    text[len] = 0;
    text_len = len;
    file[0] = 0;
    if (vbclip_put(text, len)) { memcpy(mac_last, text, len + 1); return; }   /* буфер обмена VirtualBox */
    if (!mac_busy && len > 0 && !net_busy()) { mac_busy = 1; if (macclip_put(text, len)) memcpy(mac_last, text, len + 1); mac_busy = 0; }
}

const char *clip_text(int *len)
{
    static char m[CLIP_MAX + 1];
    int vb = vbclip_get(m, sizeof(m));              /* сначала — буфер обмена VirtualBox (без помощника) */
    if (vb >= 0) {
        if (vb > 0 && strcmp(m, mac_last)) { memcpy(mac_last, m, vb + 1); memcpy(text, m, vb + 1); text_len = vb; file[0] = 0; hist_push(m, vb); }
    } else if (!mac_busy && !net_busy()) {          /* сеть занята (фоновая загрузка) — не ждём */
        mac_busy = 1;
        int n = macclip_get(m, sizeof(m));
        if (n > 0 && strcmp(m, mac_last)) {        /* на Mac скопировали новое — берём его */
            memcpy(mac_last, m, n + 1);
            memcpy(text, m, n + 1);
            text_len = n;
            file[0] = 0;
            hist_push(m, n);
        }
        mac_busy = 0;
    }
    if (len) *len = text_len;
    return text;
}

void clip_set_file(const char *path)
{
    int l = strlen(path);
    if (l >= FS_PATH_MAX) return;
    memcpy(file, path, l + 1);
    clip_set(path, l);                      /* как текст — путь к файлу */
    memcpy(file, path, l + 1);
}

const char *clip_file(void) { return file; }

/* copy: ТЕКСТ или вход из канала -> буфер обмена */
void cmd_copy(char *arg)
{
    static char buf[CLIP_MAX];
    int n = shell_stdin_read(buf, CLIP_MAX);
    if (n >= 0) { clip_set(buf, n); kprintf("Copied %d bytes to the clipboard.\n", n); return; }
    if (!arg[0]) { kprintf("Usage: copy TEXT   or   COMMAND | copy   (then: paste, or Ctrl+V)\n"); return; }
    clip_set(arg, strlen(arg));
    kprintf("Copied.\n");
}

void cmd_paste(char *arg)
{
    (void)arg;
    if (!text_len) { kprintf("(the clipboard is empty)\n"); return; }
    for (int i = 0; i < text_len; i++) putch(text[i]);
    if (text[text_len - 1] != '\n') putch('\n');
}
