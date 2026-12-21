/* ============================================================
   composer.c — "Композитор": ноты на нотном стане (в модуле).

   Нотный стан — 5 линеек; ноты от до первой октавы (C4) до ля
   второй (A5). Мелодия — до 64 нот или пауз.
     щелчок мышью — поставить ноту в столбец (по высоте строки)
     стрелки влево/вправо — по нотам, вверх/вниз — выше/ниже
     Enter — нота / пауза, Del — убрать, 1 2 4 8 — длительность
     # — диез, P — сыграть, S — сохранить .mus, W — сохранить .wav
   .mus — та же запись, что у программы music и BASIC (PLAY).
   ============================================================ */
#include "runix.h"

#define STEPS 64
#define ROWS 13                         /* C4 D4 E4 F4 G4 A4 B4 C5 D5 E5 F5 G5 A5 */
static int pitch[STEPS];                /* 0 — пусто, -1 — пауза, 1..13 — ступень (1 = C4) */
static int sharp[STEPS], dur[STEPS];
static int n_steps, cur = 0, left = 0, tempo = 120, cur_len = 4, cols = 20;
static char msg[60];

static const char names[7] = { 'C', 'D', 'E', 'F', 'G', 'A', 'B' };
static const int semis[7] = { 0, 2, 4, 5, 7, 9, 11 };

static int freq_of(int p, int sh)                       /* ступень -> частота (Гц) */
{
    int deg = (p - 1) % 7, oct = 4 + (p - 1) / 7;
    int semi = semis[deg] + sh + (oct - 4) * 12;        /* полутонов от C4 */
    static const int c4oct[12] = { 2616, 2772, 2937, 3111, 3296, 3492, 3700, 3920, 4153, 4400, 4662, 4939 };   /* x10 */
    int o = semi / 12, k = semi % 12;
    int f = c4oct[k];
    for (int i = 0; i < o; i++) f *= 2;
    return (f + 5) / 10;
}

static int note_ms(int d) { return 240000 / tempo / d; }   /* четверть при T120 = 500 мс */

void composer_draw(int x, int y, int w, int h)
{
    (void)h;
    const int CW = 16, RH = 5, top = y + 30;
    cols = (w - 40) / CW;
    if (cur < left) left = cur;
    if (cur >= left + cols) left = cur - cols + 1;
    gfx_rect(x, y, w, h, WHITE);
    for (int l = 0; l < 5; l++)                          /* линейки: E4 G4 B4 D5 F5 = ступени 3 5 7 9 11 */
        gfx_rect(x + 30, top + (ROWS - (3 + l * 2)) * RH, w - 34, 1, DARKGRAY);
    gfx_text(x + 4, top + 12, "&", BLACK);              /* скрипичный ключ (как умеем) */
    gfx_text(x + 4, top + 22, "4", BLACK); gfx_text(x + 4, top + 32, "4", BLACK);
    for (int c = 0; c < cols && left + c < STEPS; c++) {
        int i = left + c, cx = x + 34 + c * CW;
        if (i == cur) gfx_rect(cx - 2, top - 8, CW - 2, ROWS * RH + 14, LIGHTCYAN);
        if (i >= n_steps) continue;
        if (pitch[i] == -1) { gfx_rect(cx + 3, top + 6 * RH, 6, 3, BLACK); continue; }   /* пауза */
        int ny = top + (ROWS - pitch[i]) * RH;
        if (pitch[i] == 1) gfx_rect(cx - 1, ny, 13, 1, DARKGRAY);                       /* до — на добавочной линейке */
        int hollow = dur[i] <= 2;
        gfx_ellipse(cx + 5, ny, 4, 3, BLACK);
        if (!hollow) gfx_disc(cx + 5, ny, 3, BLACK);
        if (dur[i] > 1) gfx_rect(cx + 9, ny - 18, 1, 18, BLACK);                         /* штиль */
        if (dur[i] >= 8) gfx_line(cx + 9, ny - 18, cx + 13, ny - 12, BLACK);             /* флажок */
        if (dur[i] >= 16) gfx_line(cx + 9, ny - 14, cx + 13, ny - 8, BLACK);
        if (sharp[i]) gfx_text(cx - 6, ny - 4, "#", RED);
    }
    char s[90];
    const char *ln = cur_len == 1 ? "1 whole" : cur_len == 2 ? "1/2" : cur_len == 4 ? "1/4" : cur_len == 8 ? "1/8" : "1/16";
    ksprintf(s, "%s %d/%d   %s %s   T%d", T("note"), cur + 1, n_steps, T("length"), ln, tempo);
    gfx_text(x + 4, y + 4, s, BLUE);
    gfx_text(x + 4, y + 16, msg[0] ? msg : "Enter note/rest  1248 len  # sharp  P play  S save  W wav", msg[0] ? GREEN : DARKGRAY);
}

static void set_note(int p)
{
    if (cur >= STEPS) return;
    while (n_steps <= cur) { pitch[n_steps] = -1; dur[n_steps] = cur_len; sharp[n_steps] = 0; n_steps++; }
    pitch[cur] = p; dur[cur] = cur_len;
    if (p > 0) music_note(freq_of(p, sharp[cur]), 200);  /* услышать ноту */
}

void composer_click(int x, int y)
{
    const int CW = 16, RH = 5, top = 30;
    if (x < 34 || y < top - 8) return;
    int c = left + (x - 34) / CW, r = ROWS - (y - top + RH / 2) / RH;
    if (c >= STEPS) return;
    if (r < 1) r = 1;
    if (r > ROWS) r = ROWS;
    cur = c;
    set_note(r);
    desk_redraw();
}

static void play(void)
{
    music_stop();
    for (int i = 0; i < n_steps; i++) {
        int ms = note_ms(dur[i]);
        music_note(pitch[i] > 0 ? freq_of(pitch[i], sharp[i]) : 0, ms * 9 / 10);
        music_note(0, ms / 10);                          /* маленький промежуток между нотами */
    }
}

/* Мелодия -> строка .mus (как PLAY в BASIC) */
static int to_mus(char *o)
{
    int n = 0;
    ksprintf(o, "T%d ", tempo); n = strlen(o);
    for (int i = 0; i < n_steps && n < 900; i++) {
        if (pitch[i] <= 0) ksprintf(o + n, "R%d ", dur[i]);
        else ksprintf(o + n, "O%d%c%s%d ", 4 + (pitch[i] - 1) / 7, names[(pitch[i] - 1) % 7], sharp[i] ? "#" : "", dur[i]);
        n = strlen(o);
    }
    o[n++] = '\n'; o[n] = 0;
    return n;
}

static void put32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* В WAV: 11025 отсчётов в секунду, 8 бит — "квадратная" волна, как у динамика */
static void save_wav(const char *path)
{
    u8 *b = (u8 *)0xC00000;
    u32 n = 44;
    for (int i = 0; i < n_steps; i++) {
        u32 len = 11025 * note_ms(dur[i]) / 1000;
        int f = pitch[i] > 0 ? freq_of(pitch[i], sharp[i]) : 0;
        for (u32 k = 0; k < len && n < 0x800000; k++) {
            u8 v = 128;
            if (f && k < len * 9 / 10) {
                int amp = 60 - (int)(k * 30 / len);     /* звук понемногу затихает */
                v = (u8)(((k * f * 2 / 11025) & 1) ? 128 + amp : 128 - amp);
            }
            b[n++] = v;
        }
    }
    memcpy(b, "RIFF", 4); put32(b + 4, n - 8); memcpy(b + 8, "WAVEfmt ", 8);
    put32(b + 16, 16); b[20] = 1; b[21] = 0; b[22] = 1; b[23] = 0;
    put32(b + 24, 11025); put32(b + 28, 11025); b[32] = 1; b[33] = 0; b[34] = 8; b[35] = 0;
    memcpy(b + 36, "data", 4); put32(b + 40, n - 44);
    if (fs_write_file(path, b, n)) ksprintf(msg, "%s %s", T("Saved"), path);
    else ksprintf(msg, "%s", fs_error());
}

static void save(int wav)
{
    char nm[40] = "mysong";
    if (!desk_prompt(wav ? "Save as WAV (name)" : "Save melody (name)", nm, 30)) return;
    char path[FS_PATH_MAX];
    u32 sz;
    if (fs_stat("/docs/music", &sz) != 2) fs_mkdir("/docs/music");
    ksprintf(path, "/docs/music/%s.%s", nm, wav ? "wav" : "mus");
    if (wav) { save_wav(path); return; }
    static char o[1024];
    int n = to_mus(o);
    if (fs_write_file(path, o, n)) ksprintf(msg, "%s %s", T("Saved"), path);
    else ksprintf(msg, "%s", fs_error());
}

int composer_key(int k)
{
    msg[0] = 0;
    if (k == KEY_LEFT && cur > 0) cur--;
    else if (k == KEY_RIGHT && cur < STEPS - 1) cur++;
    else if (k == KEY_UP || k == KEY_DOWN) {             /* выше / ниже (на пустом месте — сначала поставить ноту) */
        if (cur >= n_steps || pitch[cur] <= 0) { set_note(cur > 0 && cur - 1 < n_steps && pitch[cur - 1] > 0 ? pitch[cur - 1] : 6); }
        int p = pitch[cur] + (k == KEY_UP ? 1 : -1);
        if (p >= 1 && p <= ROWS) { pitch[cur] = p; music_note(freq_of(p, sharp[cur]), 150); }
    }
    else if (k == '\n' || k == ' ') {                   /* нота (ля) / пауза / снова нота */
        if (cur < n_steps && pitch[cur] > 0) pitch[cur] = -1;
        else set_note(6);
        if (cur < STEPS - 1 && k == ' ') cur++;
    }
    else if (k == KEY_DELETE || k == '\b') {
        if (cur < n_steps) {
            for (int i = cur; i < n_steps - 1; i++) { pitch[i] = pitch[i + 1]; dur[i] = dur[i + 1]; sharp[i] = sharp[i + 1]; }
            n_steps--;
        }
    }
    else if (k == '1' || k == '2' || k == '4' || k == '8') { cur_len = k - '0'; if (cur < n_steps) dur[cur] = cur_len; }
    else if (k == '6') { cur_len = 16; if (cur < n_steps) dur[cur] = 16; }
    else if (k == '#' && cur < n_steps) sharp[cur] = !sharp[cur];
    else if (k == '+' && tempo < 240) tempo += 10;
    else if (k == '-' && tempo > 40) tempo -= 10;
    else if (k == 'p' || k == 'P') play();
    else if (k == 's' || k == 'S') save(0);
    else if (k == 'w' || k == 'W') save(1);
    else return 0;
    desk_redraw();
    return 1;
}
