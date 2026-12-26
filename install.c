/* ============================================================
   install.c — установщик (команда install).

   Шаги: приветствие -> пользователь и пароль -> сеть (поиск
   устройств на шине PCI) -> разметка жёсткого диска -> копирование.

   Жёсткий диск после установки:
     сектор 0          загрузчик + таблица разделов (MBR)
     раздел 1 (Runix)  настройки (100), ядро (400..699, 264..399,
                       1..99, 101..263), файлы RunixFS2 (700...)
   При первом запуске с жёсткого диска RunixFS2 сама "растёт"
   на весь диск (fs.c, fs_grow).
   Загрузчик сам понимает, что грузится с жёсткого диска, а ядро —
   что файлы теперь тоже на нём (fs.c, слой "диск").
   ============================================================ */
#include "runix.h"

#define BG    (WHITE | (BLUE << 4))
#define TITLE (YELLOW | (BLUE << 4))
#define BAR   (BLACK | (LIGHTGRAY << 4))
#define LAST_SECTOR 2879        /* последний сектор Runix (конец RunixFS2) */

static int line_y;

static void put_text(int x, int y, const char *s, u8 attr)
{
    const char *en = s;
    s = T(s);                                       /* (с 2.9) надписи установщика — на выбранном языке */
    static char conv[100];
    if ((u8)s[0] == UNI_MARK) s = uni_to_codes(s, conv, sizeof(conv)) ? conv : en;   /* китайский, арабский и т.п. — экран установщика их не покажет: по-английски */
    int plain = !screen_is_fb();                    /* текстовый режим VGA: буквы со значками — без значков */
    for (; *s && x < 80; s++) screen_put(x++, y, plain ? (char)code_plain((u8)*s) : *s, attr);
}

/* Новый синий экран с заголовком шага */
static void page(const char *step)
{
    for (int y = 0; y < 25; y++)
        for (int x = 0; x < 80; x++) screen_put(x, y, ' ', y == 0 || y == 24 ? BAR : BG);
    put_text(2, 0, "Runix Setup", BAR);
    put_text(2, 24, "Enter - continue    Esc - cancel", BAR);
    put_text(4, 2, step, TITLE);
    line_y = 4;
}

void install_page(const char *step) { page(step); }            /* для kbdlay.c */
void install_text(int x, int y, const char *s, u8 attr) { put_text(x, y, s, attr); }
static void say(const char *s) { put_text(4, line_y++, s, BG); }

/* Enter — дальше (1), Esc — отмена (0) */
static int next_or_cancel(void)
{
    put_text(4, 22, "Press Enter to continue, Esc to cancel.", TITLE);
    for (;;) {
        int k = getkey();
        if (k == '\n') return 1;
        if (k == KEY_ESC) return 0;
    }
}

/* Ввод строки внизу экрана (печать идёт "как в консоли") */
static void ask(const char *q, char *buf, int max, int secret)
{
    screen_cursor(4, line_y);
    set_color(WHITE, BLUE);
    kprintf("%s", q);
    shell_read_line(buf, max, secret);
    line_y++;
}

static const char *pci_class(int c)
{
    switch (c) {
    case 0x01: return "Disk controller";
    case 0x02: return "Network adapter (wired)";
    case 0x03: return "Display adapter";
    case 0x04: return "Sound / multimedia";
    case 0x06: return "Bridge";
    case 0x08: return "System device";
    case 0x0C: return "USB / serial bus";
    case 0x0D: return "Wireless (Wi-Fi) adapter";
    }
    return "Other device";
}

/* ------------------------------------------------------------
   Разметка: раздел 1 — Runix (тип 7F, с него загружаемся),
   2 — подкачка (swap, тип 82), 3 — Data (FAT16, тип 0E: его видят
   Windows и Mac, а Runix — как папку /data). Размеры — в секторах.
   ------------------------------------------------------------ */
static u32 runix_size, swap_size, data_size;
/* Раздел EFI (тип EF, FAT12, 1 МБ) в конце диска: \EFI\BOOT\BOOTX64.EFI — загрузчик для UEFI.
   Готовый образ раздела лежит сжатым в /sys/esp.rxz (его делает make.sh из efi/bootx64.asm) */
#define ESP_SECT 2048
static int write_esp(u32 start)
{
    u8 *tmp = (u8 *)0xC00000, *img = (u8 *)0xD00000;
    int n = fs_read_file("/sys/esp.rxz", tmp, 0x100000);
    if (n < 12 || memcmp(tmp, "RXZ1", 4)) return 0;
    if (inflate(tmp + 10, n - 10, img, ESP_SECT * 512) != ESP_SECT * 512) return 0;
    for (u32 i = 0; i < ESP_SECT; i++) if (!ata_write(start + i, img + i * 512)) return 0;
    return 1;
}

static void part_entry(u8 *p, int active, int type, u32 start, u32 size)
{
    memset(p, 0, 16);
    p[0] = active ? 0x80 : 0;
    p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF;          /* CHS не используем: "смотри LBA" */
    p[4] = type;
    p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
    memcpy(p + 8, &start, 4);
    memcpy(p + 12, &size, 4);
}

/* Разметить раздел FAT16: загрузочный сектор, две таблицы FAT, корень */
static int format_fat16(u32 start, u32 total)
{
    static u8 b[512];
    int spc = 1;
    u32 fatsz = 0, clusters = 0;
    for (; spc <= 64; spc *= 2) {                   /* кластер — такой, чтобы их было меньше 65525 */
        fatsz = ((total / spc) * 2 + 511) / 512;
        clusters = (total - 1 - 32 - 2 * fatsz) / spc;
        if (clusters < 65525) break;
    }
    if (clusters < 4085 || spc > 64) return 0;      /* слишком маленький или большой для FAT16 */
    memset(b, 0, 512);
    b[0] = 0xEB; b[1] = 0x3C; b[2] = 0x90;
    memcpy(b + 3, "RUNIX1.6", 8);
    b[11] = 0x00; b[12] = 0x02;                     /* 512 байт в секторе */
    b[13] = spc; b[14] = 1; b[15] = 0;              /* 1 зарезервированный */
    b[16] = 2;                                      /* 2 таблицы FAT */
    b[17] = 0x00; b[18] = 0x02;                     /* 512 записей в корне */
    if (total < 65536) { b[19] = total; b[20] = total >> 8; }
    b[21] = 0xF8;
    b[22] = fatsz; b[23] = fatsz >> 8;
    b[24] = 63; b[26] = 255;
    memcpy(b + 28, &start, 4);
    if (total >= 65536) memcpy(b + 32, &total, 4);
    b[36] = 0x80; b[38] = 0x29;
    u32 serial = timer_ticks() * 2654435761u;
    memcpy(b + 39, &serial, 4);
    memcpy(b + 43, "RUNIX DATA ", 11);
    memcpy(b + 54, "FAT16   ", 8);
    b[510] = 0x55; b[511] = 0xAA;
    if (!ata_write(start, b)) return 0;
    for (u32 f = 0; f < 2; f++)
        for (u32 i = 0; i < fatsz; i++) {
            memset(b, 0, 512);
            if (i == 0) { b[0] = 0xF8; b[1] = 0xFF; b[2] = 0xFF; b[3] = 0xFF; }
            if (!ata_write(start + 1 + f * fatsz + i, b)) return 0;
        }
    memset(b, 0, 512);
    for (u32 i = 0; i < 32; i++) if (!ata_write(start + 1 + 2 * fatsz + i, b)) return 0;
    return 1;
}

/* Копирование: сектор с загрузочного диска (дискета или Live CD) -> на жёсткий диск */
static u32 fail_sec; static const char *fail_what = "";   /* где упало (для сообщения) */
static int copy_all(void)
{
    static u8 buf[512];
    /* MBR: наш загрузчик (сектор 0 дискеты) + таблица разделов */
    if (!disk_read(0, buf)) return 0;
    u8 *p = buf + 446;
    memset(p, 0, 64);
    u32 start = 1;
    part_entry(p, 1, 0x7F, start, runix_size);
    if (swap_size) part_entry(p + 16, 0, 0x82, start + runix_size, swap_size);
    if (data_size) part_entry(p + 32, 0, 0x0E, start + runix_size + swap_size, data_size);
    u32 esp = ata_sectors() - ESP_SECT;
    part_entry(p + 48, 0, 0xEF, esp, ESP_SECT);
    put_text(4, 6, "Writing partition table (MBR)...", BG);
    if (!ata_write(0, buf)) return 0;
    put_text(40, 6, "OK", BG);
    if (swap_size) {                                /* подкачка: подпись в начале */
        memset(buf, 0, 512);
        memcpy(buf, "RUNIXSWAP", 9);
        if (!ata_write(start + runix_size, buf)) return 0;
    }
    if (data_size) {
        put_text(4, 7, "Formatting the Data partition (FAT16)...", BG);
        if (!format_fat16(start + runix_size + swap_size, data_size)) return 0;
        put_text(46, 7, "OK", BG);
    }

    put_text(4, 9, "Writing the UEFI boot partition...", BG);
    put_text(40, 9, write_esp(ata_sectors() - ESP_SECT) ? "OK" : "skipped", BG);   /* нет — диск всё равно грузится через BIOS */
    put_text(4, 8, "Copying Runix and your files...", BG);
    for (u32 s = 1; s <= LAST_SECTOR; s++) {
        if (!disk_read(s, buf)) { fail_sec = s; fail_what = "reading"; return 0; }
        if (s == 100) buf[SET_DIRTY] = 0;           /* отметку "работаю" не копируем: иначе новый диск решит, что была авария */
        if (!ata_write(s, buf)) { fail_sec = s; fail_what = "writing"; return 0; }
        int done = s * 50 / LAST_SECTOR;            /* полоска прогресса */
        for (int i = 0; i < done; i++) screen_put(4 + i, 10, ' ', GREEN << 4);
    }
    put_text(40, 8, "OK", BG);
    return 1;
}

/* Список на синем экране: две колонки по 14 строк, стрелки, Enter. -1 — Esc */
static int pick(const char **items, int n, int sel)
{
    for (;;) {
        for (int i = 0; i < 28; i++) {
            int col = i / 14, row = i % 14;
            char cell[34];
            if (i < n) ksprintf(cell, " %s", items[i]); else cell[0] = 0;
            int l = strlen(cell);
            while (l < 32) cell[l++] = ' ';
            cell[32] = 0;
            put_text(6 + col * 36, 6 + row, cell, i == sel ? (WHITE | (GREEN << 4)) : BG);
        }
        for (int x = 4; x < 80; x++) screen_put(x, 21, ' ', BG);
        put_text(4, 21, "Arrows - choose, Enter - OK, Esc - cancel", BG);
        int k = getkey();
        if (k == KEY_UP && sel > 0) sel--;
        else if (k == KEY_DOWN && sel < n - 1) sel++;
        else if (k == KEY_RIGHT && sel + 14 < n) sel += 14;
        else if (k == KEY_LEFT && sel >= 14) sel -= 14;
        else if (k == '\n') return sel;
        else if (k == KEY_ESC) return -1;
    }
}

/* Шаг "Страна и город": часовой пояс, летнее время, город для погоды */
/* ------------------------------------------------------------
   Шаг "Где вы?" (с 2.9): карта мира, курсор — стрелками или мышью.
   Суша — зелёная, море — синее; в клетке две "точки" по высоте
   (знак MAP_HALF — нижняя половина клетки). Внизу — ближайший город
   из 225 (столицы всех 193 стран ООН и большие города) и его время.
   L — выбрать из списка (страна по первой букве, потом город).
   ------------------------------------------------------------ */
#include "worldmap.inc"
#define MAP_Y 3                                     /* строки экрана 3..21 */
static int map_land(int px, int py) { return px >= 0 && px < MAP_W && py >= 0 && py < MAP_H && (worldmap[py][px >> 3] >> (7 - (px & 7)) & 1); }
static void map_draw(void)
{
    for (int r = 0; r < MAP_H / 2; r++)
        for (int x = 0; x < MAP_W; x++) {
            int t = map_land(x, r * 2), b = map_land(x, r * 2 + 1);
            u8 sea = BLUE, land = GREEN;
            if (t == b) screen_put(x, MAP_Y + r, ' ', (t ? land : sea) << 4);
            else screen_put(x, MAP_Y + r, MAP_HALF, (b ? land : sea) | (t ? land : sea) << 4);   /* низ — цветом буквы, верх — фоном */
        }
}
/* клетка карты -> широта и долгота (x10) */
static void cell_ll(int cx, int cy, int *lat, int *lon)
{
    *lon = -1800 + (cx * 2 + 1) * 1800 / MAP_W;
    *lat = MAP_LAT0 * 10 - (cy * 4 + 2) * (MAP_LAT0 - MAP_LAT1) * 10 / (MAP_H * 2);
}
static int ll_cell_x(int lon) { int x = (lon + 1800) * MAP_W / 3600; return x < 0 ? 0 : x >= MAP_W ? MAP_W - 1 : x; }
static int ll_cell_y(int lat) { int y = (MAP_LAT0 * 10 - lat) * (MAP_H / 2) / ((MAP_LAT0 - MAP_LAT1) * 10); return y < 0 ? 0 : y >= MAP_H / 2 ? MAP_H / 2 - 1 : y; }
static int nearest_city(int lat, int lon)
{
    static const short cosk[10] = { 1000, 985, 940, 866, 766, 643, 500, 342, 174, 50 };   /* cos(широты) x1000 по 10 градусов */
    int best = 0, bd = -1;
    int al = lat < 0 ? -lat : lat; int k = cosk[al / 100 > 9 ? 9 : al / 100];
    for (int i = 0; i < city_count; i++) {
        int dy = cities[i].lat - lat, dx = cities[i].lon - lon;
        if (dx > 1800) dx -= 3600; if (dx < -1800) dx += 3600;
        dx = dx * k / 1000;
        int d = dx * dx + dy * dy;
        if (bd < 0 || d < bd) { bd = d; best = i; }
    }
    return best;
}
static void city_line(int c, char *t)
{
    u32 utc = clock_utc_now();
    int off = clock_city_offset(c, utc);
    u32 lt = utc + off;
    int h = lt / 3600 % 24, m = lt / 60 % 60;
    int q = off / 900, a = q < 0 ? -q : q;
    char z[16];
    if (a % 4) ksprintf(z, "UTC%c%d:%02d", q < 0 ? '-' : '+', a / 4, a % 4 * 15); else ksprintf(z, "UTC%c%d", q < 0 ? '-' : '+', a / 4);
    ksprintf(t, " %s, %s   %s %02d:%02d (%s)", cities[c].name, cities[c].country, T("time"), h, m, z);
}
static int list_pick(int cur);
/* (4.3) города рядом с точкой: по расстоянию. Tab перебирает их (Киев и Ирпень, Одесса... — в одной клетке) */
static int near_list(int lat, int lon, int *out, int max)
{
    static const short cosk[10] = { 1000, 985, 940, 866, 766, 643, 500, 342, 174, 50 };
    int al = lat < 0 ? -lat : lat, k = cosk[al / 100 > 9 ? 9 : al / 100], n = 0;
    static int dist[16];
    for (int i = 0; i < city_count; i++) {
        int dy = cities[i].lat - lat, dx = cities[i].lon - lon;
        if (dx > 1800) dx -= 3600; if (dx < -1800) dx += 3600;
        dx = dx * k / 1000;
        int d = dx * dx + dy * dy;
        if (d > 60 * 60) continue;                          /* дальше ~6 градусов — не "рядом" */
        int j;
        if (n < max) j = n++;
        else { if (d >= dist[max - 1]) continue; j = max - 1; }
        while (j > 0 && dist[j - 1] > d) { dist[j] = dist[j - 1]; out[j] = out[j - 1]; j--; }
        dist[j] = d; out[j] = i;
    }
    for (int pass = 0; pass < 2; pass++)                    /* города почти в одном месте (Киев и Ирпень): первым — тот, что выше в списке */
        for (int i = 1; i < n; i++) {
            int a = out[i - 1], b = out[i], ddx = cities[a].lon - cities[b].lon, ddy = cities[a].lat - cities[b].lat;
            if (b < a && ddx > -10 && ddx < 10 && ddy > -10 && ddy < 10) { out[i - 1] = b; out[i] = a; }
        }
    return n;
}
/* выбор на карте: номер города, -1 — Esc. Курсор — одна точка карты (половина клетки) */
static int map_pick(int cur)
{
    int lat = cur >= 0 ? cities[cur].lat : 500, lon = cur >= 0 ? cities[cur].lon : 300;
    int cx = ll_cell_x(lon), dy0 = (MAP_LAT0 * 10 - lat) * MAP_H / ((MAP_LAT0 - MAP_LAT1) * 10);
    int py = dy0 < 0 ? 0 : dy0 >= MAP_H ? MAP_H - 1 : dy0;        /* строка точек 0..MAP_H-1 */
    int mx0 = -1, my0 = -1, mb0 = 0, pick = 0, forced = cur;      /* forced: город, на который поставили курсор */
    for (;;) {
        page(T("Step 4 of 8: Where are you?"));
        map_draw();
        int la = MAP_LAT0 * 10 - (py * 2 + 1) * (MAP_LAT0 - MAP_LAT1) * 10 / (MAP_H * 2);
        int lo = -1800 + (cx * 2 + 1) * 1800 / MAP_W;
        int nl[12], nn = near_list(la, lo, nl, 12);
        if (forced >= 0) {                                  /* курсор пришёл с выбранного города: он первый */
            int k = -1; for (int i = 0; i < nn; i++) if (nl[i] == forced) k = i;
            if (k > 0) { int t = nl[k]; for (int i = k; i > 0; i--) nl[i] = nl[i - 1]; nl[0] = t; }
            if (k < 0 && nn < 12) { for (int i = nn; i > 0; i--) nl[i] = nl[i - 1]; nl[0] = forced; nn++; }
        }
        int c = nn ? nl[pick % nn] : nearest_city(la, lo);
        int ccx = ll_cell_x(cities[c].lon), ccy = ll_cell_y(cities[c].lat);
        screen_put(ccx, MAP_Y + ccy, '*', LIGHTRED | (map_land(ccx, ccy * 2 + 1) ? GREEN : BLUE) << 4);   /* выбранный город */
        {                                                   /* курсор: одна точка — половина клетки, красная */
            int top = !(py & 1), other = map_land(cx, py ^ 1) ? GREEN : BLUE;
            if (top) screen_put(cx, MAP_Y + py / 2, MAP_HALF, other | RED << 4);
            else screen_put(cx, MAP_Y + py / 2, MAP_HALF, RED | other << 4);
        }
        char t[100];
        city_line(c, t);
        for (int x = 0; x < 80; x++) screen_put(x, 22, ' ', BG);
        put_text(2, 22, t, WHITE | (BLUE << 4));
        if (nn > 1) { char h[60]; ksprintf(h, "Tab - %s (%d/%d)", T("another city nearby"), pick % nn + 1, nn); put_text(78 - strlen(h), 22, h, LIGHTCYAN | (BLUE << 4)); }
        put_text(2, 23, T("Arrows or mouse - move, Enter or click - choose, L - list, Esc - back"), YELLOW | (BLUE << 4));
        for (;;) {                                  /* ждём клавишу или движение мыши */
            if (key_ready()) break;
            int x, y, b;
            if (mouse_present() && mouse_get(&x, &y, &b) | 1) {
                int nx = x * 80 / (SCREEN_W > 0 ? SCREEN_W : 640), ny = y * 50 / (SCREEN_H > 0 ? SCREEN_H : 480) - MAP_Y * 2;
                if (mx0 < 0) { mx0 = nx; my0 = ny; mb0 = b; }
                if ((nx != mx0 || ny != my0) && ny >= 0 && ny < MAP_H) { cx = nx < 0 ? 0 : nx > 79 ? 79 : nx; py = ny; mx0 = nx; my0 = ny; pick = 0; forced = -1; break; }
                if ((b & 1) && !(mb0 & 1)) { mb0 = b; if (ny >= 0 && ny < MAP_H) return c; }
                mb0 = b;
            }
            sleep_ms(30);
        }
        if (!key_ready()) continue;
        int k = getkey(), moved = 1;
        if (k == KEY_LEFT) cx = (cx + 79) % 80;
        else if (k == KEY_RIGHT) cx = (cx + 1) % 80;
        else if (k == KEY_UP && py > 0) py--;
        else if (k == KEY_DOWN && py < MAP_H - 1) py++;
        else moved = 0;
        if (moved) { pick = 0; forced = -1; continue; }
        if (k == '\t' || k == ' ') pick++;
        else if (k == '\n') return c;
        else if (k == KEY_ESC) return -1;
        else if (k == 'l' || k == 'L') { int r = list_pick(cur); if (r >= 0) return r; }
    }
}
/* список: страна по первой букве, потом город */
static int list_pick(int cur)
{
    for (;;) {
        page(T("Step 4 of 8: Where are you?"));
        say(T("Type the first letter of your country (Esc - back to the map)."));
        int L = getkey();
        if (L == KEY_ESC) return -1;
        if (L >= 'a' && L <= 'z') L -= 32;
        if (L < 'A' || L > 'Z') continue;
        static const char *names[28]; static int first[28];
        int n = 0, sel = 0;
        for (int i = 0; i < city_count && n < 28; i++) {
            if (cities[i].country[0] != L) continue;
            int seen = 0;
            for (int k = 0; k < n; k++) if (!strcmp(names[k], cities[i].country)) seen = 1;
            if (!seen) { if (cur >= 0 && !strcmp(cities[cur].country, cities[i].country)) sel = n; first[n] = i; names[n++] = cities[i].country; }
        }
        if (!n) continue;
        for (int a = 1; a < n; a++)                 /* по алфавиту */
            for (int b = a; b > 0 && strcmp(names[b - 1], names[b]) > 0; b--) {
                const char *t = names[b]; names[b] = names[b - 1]; names[b - 1] = t;
                int f = first[b]; first[b] = first[b - 1]; first[b - 1] = f;
                if (sel == b) sel = b - 1; else if (sel == b - 1) sel = b;
            }
        page(T("Step 4 of 8: Where are you?"));
        int k = pick(names, n, sel);
        if (k < 0) continue;
        static const char *cn[28]; int idx[28], m = 0, cs = 0;
        for (int i = 0; i < city_count && m < 28; i++)
            if (!strcmp(cities[i].country, names[k])) { if (i == cur) cs = m; idx[m] = i; cn[m++] = cities[i].name; }
        if (m == 1) return idx[0];
        page(T("Step 4 of 8: Where are you?"));
        int j = pick(cn, m, cs);
        if (j >= 0) return idx[j];
    }
}

static int choose_city(void)
{
    int cur = fs_setting_get(SET_CITY) - 1;
    if (cur >= city_count) cur = -1;
    for (;;) {
        int c = map_pick(cur);
        if (c < 0) return 0;
        cur = c;
        clock_set_city(c);
        int l = lang_find(cities[c].lang);          /* язык этой страны — предложить */
        if (l > 0 && l != lang_cur()) {
            page(T("Step 4 of 8: Where are you?"));
            char nm[48]; lang_name_text(l, nm);
            char t[90]; ksprintf(t, "%s: %s", T("Interface language"), nm);
            say(t);
            say(T("Use this language for Runix? (Y/N)"));
            for (;;) { int k = getkey(); if (k == 'y' || k == 'Y') { lang_set(l); break; } if (k == 'n' || k == 'N' || k == KEY_ESC || k == '\n') break; }
        }
        if (net_up()) clock_sync();                 /* точное время из интернета (на настоящем компьютере) */
        page(T("Step 4 of 8: Where are you?"));
        const struct city *ct = &cities[c];
        char t[100];
        int q = ct->q < 0 ? -ct->q : ct->q;
        if (q % 4) ksprintf(t, "%s %s (%s), UTC%c%d:%02d", T("City:"), ct->name, ct->country, ct->q < 0 ? '-' : '+', q / 4, q % 4 * 15);
        else ksprintf(t, "%s %s (%s), UTC%c%d", T("City:"), ct->name, ct->country, ct->q < 0 ? '-' : '+', q / 4);
        say(t);
        say(ct->dst ? T("Summer time: the clock moves by itself in spring and autumn.") : T("No summer time here."));
        city_line(c, t);
        say(t);
        say("");
        say(T("Enter - continue, Esc - choose again."));
        for (;;) {
            int key = getkey();
            if (key == '\n') return 1;
            if (key == KEY_ESC) break;
        }
    }
}

/* ------------------------------------------------------------
   Runix на флешку (Live USB): сектор 0 — наш загрузчик + таблица
   разделов с одним разделом типа 0x7E ("Runix на флешке"), дальше —
   секторы 1..2879, как на дискете. На компьютере: в меню загрузки
   BIOS выбрать флешку — загрузчик увидит тип 0x7E и скопирует всю
   систему в память (entry.asm). Изменения живут до выключения.
   ------------------------------------------------------------ */
static int install_usb(void)
{
    static u8 buf[512 * 8];
    page("Step 8 of 8: Writing Runix to the USB flash drive");
    if (!disk_read(0, buf)) return 0;
    memset(buf + 446, 0, 64);
    part_entry(buf + 446, 1, 0x7E, 1, LAST_SECTOR);
    if (!usb_disk_write(0, 1, buf)) return 0;
    put_text(4, 6, "Copying Runix to the flash drive...", BG);
    for (u32 s = 1; s <= LAST_SECTOR; s += 8) {
        int n = LAST_SECTOR + 1 - s < 8 ? LAST_SECTOR + 1 - s : 8;
        for (int i = 0; i < n; i++) {
            if (!disk_read(s + i, buf + i * 512)) return 0;
            if (s + i == 100) buf[i * 512 + SET_DIRTY] = 0;     /* отметку "работаю" не копируем */
        }
        if (!usb_disk_write(s, n, buf)) return 0;
        int done = s * 50 / LAST_SECTOR;
        for (int i = 0; i < done; i++) screen_put(4 + i, 8, ' ', GREEN << 4);
    }
    put_text(4, 10, "Done! Runix is on the flash drive.", BG);
    put_text(4, 12, "On a computer: open the boot menu (often F12, F11 or Esc", BG);
    put_text(4, 13, "right after switching on) and choose the USB drive.", BG);
    put_text(4, 14, "Runix runs from memory: changes are lost when you switch off.", BG);
    return 1;
}

static u32 ask_mb(const char *q, u32 def, u32 maxmb)
{
    char b[12], t[80];
    for (;;) {
        ksprintf(t, "%s [%u]: ", q, def);
        ask(t, b, 8, 0);
        if (!b[0]) return def;
        int ok, v = atoi(b, &ok);
        if (ok && v >= 0 && (u32)v <= maxmb) return v;
        put_text(4, line_y++, "Please type a number of megabytes.", LIGHTRED | (BLUE << 4));
    }
}


/* ------------------------------------------------------------
   (4.1) Runix рядом с другой системой (Windows, Linux) на диске с таблицей MBR.
   Windows не трогаем: Runix ложится в СВОБОДНОЕ место (его сначала освобождают
   в Windows: "Управление дисками" -> "Сжать том"). Раздел Runix (7F):
     начало+1 — копия прежнего сектора 0 (чтобы вернуть: install restoreboot),
     начало+8 — сектор 0 Runix (boot.asm, в байтах 436..439 — где он сам).
   Сектор 0 диска: код — меню bootmenu.asm (1 Runix, 2 другая система), таблица
   разделов и подпись диска — прежние (только добавлена строка Runix).
   ------------------------------------------------------------ */
static const u8 bootmenu_bin[512] = {
#include "bootmenu.inc"
};
static const char *ptype_name(u8 t)
{
    switch (t) {
    case 0x07: return "NTFS (Windows)";
    case 0x0B: case 0x0C: return "FAT32";
    case 0x01: case 0x04: case 0x06: case 0x0E: return "FAT";
    case 0x83: return "Linux";
    case 0x82: return "swap (Linux)";
    case 0x05: case 0x0F: case 0x85: return "extended";
    case 0x27: case 0x12: case 0x17: case 0x1C: case 0xDE: return "recovery / service";
    case 0x7F: return "Runix";
    case 0xEF: return "EFI";
    case 0xEE: return "GPT";
    }
    return "other";
}
static int has_menu(const u8 *m) { for (int i = 0; i + 9 < 432; i++) if (!memcmp(m + i, "RunixMenu", 9)) return 1; return 0; }

static int install_side(void)                       /* 1 — установлено, 0 — нет (сообщение уже на экране) */
{
    u8 *m = (u8 *)0x1B42000, *buf = m + 512, *nm = m + 1024;      /* (рабочая память hwtest/установщика: 27 МБ) */
    char s[90];
    page("Step 7 of 8: Next to another system");
    if (!ata_read(0, m) || m[510] != 0x55 || m[511] != 0xAA) { say("This disk has no partition table - use A (the whole disk)."); next_or_cancel(); return 0; }
    for (int i = 0; i < 4; i++) if (m[446 + i * 16 + 4] == 0xEE) {
        say("This disk uses GPT (new computers with UEFI).");
        say("Runix can be put next to another system only on MBR disks yet.");
        next_or_cancel(); return 0;
    }
    if (has_menu(m)) { say("The Runix boot menu is already on this disk."); say("To remove it: install restoreboot"); next_or_cancel(); return 0; }
    u32 disk = ata_sectors(), st[4], en[4];
    int n = 0, free_slot = -1;
    say("Partitions on the disk now:");
    for (int i = 0; i < 4; i++) {
        const u8 *p = m + 446 + i * 16;
        u32 a, z; memcpy(&a, p + 8, 4); memcpy(&z, p + 12, 4);
        if (!z || !p[4]) { if (free_slot < 0) free_slot = i; continue; }
        st[n] = a; en[n] = a + z; n++;
        ksprintf(s, "  #%d  %s, %u MB%s", i + 1, T(ptype_name(p[4])), z / 2048, p[0] == 0x80 ? T("  (starts the computer)") : ""); say(s);
    }
    if (!n) { say("  (none) - the disk is empty: use A (the whole disk)."); next_or_cancel(); return 0; }
    if (free_slot < 0) { say(""); say("All 4 places in the partition table are taken - no room for Runix."); next_or_cancel(); return 0; }
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (st[j] < st[i]) { u32 t = st[i]; st[i] = st[j]; st[j] = t; t = en[i]; en[i] = en[j]; en[j] = t; }
    u32 best_a = 0, best_n = 0, from = 2048;      /* самый большой свободный кусок (с границы 1 МБ) */
    for (int i = 0; i <= n; i++) {
        u32 to = i < n ? st[i] : disk;
        u32 a = (from + 2047) / 2048 * 2048;
        if (to > a && to - a > best_n) { best_a = a; best_n = to - a; }
        if (i < n && en[i] > from) from = en[i];
    }
    say("");
    if (best_n < 65536) {
        say("There is no free space on the disk (Runix needs 32 MB or more).");
        say("In Windows: Disk Management -> right click the disk C: -> Shrink Volume,");
        say("then start Runix again and choose S.");
        next_or_cancel(); return 0;
    }
    ksprintf(s, T("Free space: %u MB - Runix will take it."), best_n / 2048); say(s);
    say("The other partitions stay as they are.");
    say("When the computer starts, a menu asks: 1 - Runix, 2 - the other system.");
    say("");
    put_text(4, line_y++, "Make a backup of important files first (just in case)!", YELLOW | (BLUE << 4));
    say("Put Runix next to the other system now? (Y/N)");
    for (;;) { int k = getkey(); if (k == 'y' || k == 'Y') break; if (k == 'n' || k == 'N' || k == KEY_ESC) return 0; }

    page("Step 8 of 8: Installing");
    u32 S = best_a, B = S + 8;
    put_text(4, 6, "Saving the old start sector...", BG);
    if (!ata_write(S + 1, m) || !ata_read(S + 1, buf) || memcmp(buf, m, 512)) { put_text(4, 13, "Disk error. Nothing was changed.", LIGHTRED | (BLUE << 4)); getkey(); return 0; }
    put_text(40, 6, "OK", BG);
    put_text(4, 8, "Copying Runix and your files...", BG);
    for (u32 q = 0; q <= LAST_SECTOR; q++) {
        if (!disk_read(q, buf)) { put_text(4, 13, "Read error. The start sector was not changed.", LIGHTRED | (BLUE << 4)); getkey(); return 0; }
        if (q == 0) { memcpy(buf + 436, &B, 4); memset(buf + 446, 0, 64); buf[510] = 0x55; buf[511] = 0xAA; }   /* загрузчик Runix: где он сам */
        if (q == 100) buf[SET_DIRTY] = 0;
        if (!ata_write(B + q, buf)) { put_text(4, 13, "Write error. The start sector was not changed.", LIGHTRED | (BLUE << 4)); getkey(); return 0; }
        int done = q * 50 / LAST_SECTOR;
        for (int i = 0; i < done; i++) screen_put(4 + i, 10, ' ', GREEN << 4);
    }
    memset(buf, 0, 512);                            /* за RunixFS — чисто (новый заголовок RunixFS2 создастся сам) */
    put_text(40, 8, "OK", BG);
    put_text(4, 11, "Writing the boot menu...", BG);
    memcpy(nm, m, 512);
    memcpy(nm, bootmenu_bin, 440);                  /* код меню; подпись диска 440..445 и таблица — прежние */
    u32 orig = S + 1;
    memcpy(nm + 432, &B, 4); memcpy(nm + 436, &orig, 4);
    part_entry(nm + 446 + free_slot * 16, 0, 0x7F, S, best_n);
    nm[510] = 0x55; nm[511] = 0xAA;
    if (!ata_write(0, nm)) { put_text(4, 13, "Error writing the boot menu!", LIGHTRED | (BLUE << 4)); getkey(); return 0; }
    put_text(40, 11, "OK", BG);
    line_y = 13;
    say("Runix is installed next to the other system!");
    say("");
    say("Remove the CD or flash drive and reboot. A menu appears:");
    say("  1 - Runix (after 5 seconds by itself),  2 - the other system.");
    say("To remove the menu later: install restoreboot");
    say("");
    say("Press R to reboot now, Esc to go back.");
    for (;;) { int k = getkey(); if (k == 'r' || k == 'R') reboot(); if (k == KEY_ESC) break; }
    return 1;
}

/* install restoreboot — вернуть прежний сектор 0 (код загрузки другой системы); раздел Runix — по желанию */
static void restore_boot(void)
{
    u8 *m = (u8 *)0x1B42800, *o = m + 512;
    if (!ata_init() || !ata_read(0, m)) { kprintf("No hard disk.\n"); return; }
    if (!has_menu(m)) { kprintf(T("The Runix boot menu is not on this disk - nothing to do.")); kprintf("\n"); return; }
    u32 orig; memcpy(&orig, m + 436, 4);
    if (!ata_read(orig, o) || o[510] != 0x55 || o[511] != 0xAA || has_menu(o)) { kprintf(T("The saved start sector is broken - can not restore.")); kprintf("\n"); return; }
    kprintf("Put back the old start code (the other system starts as before, without the menu)? (Y/N) ");
    int k = getkey(); kprintf("%c\n", k);
    if (k != 'y' && k != 'Y') return;
    kprintf("Also delete the Runix partition from the table (Runix files will be lost)? (Y/N) ");
    int d = getkey(); kprintf("%c\n", d);
    memcpy(m, o, 440);
    if (d == 'y' || d == 'Y') for (int i = 0; i < 4; i++) if (m[446 + i * 16 + 4] == 0x7F) memset(m + 446 + i * 16, 0, 16);
    if (ata_write(0, m)) kprintf("%s\n", T("Done. Reboot - the other system starts as before.")); else kprintf("Disk write error.\n");
}

void cmd_install(char *arg)
{
    while (*arg == ' ') arg++;
    if (!strcmp(arg, "restoreboot")) { restore_boot(); return; }
    int g = vga_is_graphics();      /* из окна Terminal — на время текст */
    if (g) desk_leave_graphics();
    screen_cursor_visible(0);
    kbd_text_font(1);                               /* (4.5) ü ç ğ ... — буквами, а не рамками */

    {                                               /* (с 2.9) сначала — язык */
        static char title[80];
        utf8_to_codes("Language / Язык / Sprache / Langue / Idioma / Dil / Język", title, sizeof(title));
        static char nb[LANG_N][48];
        for (int i = 0; i < LANG_N; i++) lang_name_text(i, nb[i]);   /* (экран установщика — наши 8-битные буквы) */
        int l = lang_cur();
        for (;;) {                                  /* 4 столбца по 10 */
            page(title);
            for (int i = 0; i < LANG_N; i++) {
                char cell[24]; int k = 0;
                cell[k++] = ' ';
                for (const char *p = nb[i]; *p && k < 18; p++) cell[k++] = *p;
                while (k < 18) cell[k++] = ' ';
                cell[k] = 0;
                int col = i / 10, row = i % 10;
                u8 at = i == l ? (WHITE | (GREEN << 4)) : BG;
                for (int x = 0; x < 18; x++) screen_put(4 + col * 19 + x, 5 + row, ' ', at);
                if ((u8)nb[i][0] == UNI_MARK) { char t[40]; uni_to_codes(nb[i], t, 18); for (int x = 0; t[x] && x < 17; x++) screen_put(5 + col * 19 + x, 5 + row, t[x], at); }
                else for (int x = 0; cell[x + 1] && x < 17; x++) screen_put(5 + col * 19 + x, 5 + row, cell[x + 1], at);
            }
            put_text(4, 17, "Arrows - choose, Enter - OK, Esc - cancel", BG);
            int k = getkey();
            if (k == KEY_UP && l > 0) l--;
            else if (k == KEY_DOWN && l < LANG_N - 1) l++;
            else if (k == KEY_LEFT && l >= 10) l -= 10;
            else if (k == KEY_RIGHT && l + 10 < LANG_N) l += 10;
            else if (k == '\n') break;
            else if (k == KEY_ESC) goto cancel;
        }
        lang_set(l);
    }
    page("Step 1 of 8: Welcome");
    say("This program will install Runix on your computer.");
    say("");
    say("It will ask for your name and a password, look for network");
    say("devices, create a partition for Runix on the hard disk and");
    say("copy the system there. Nothing is written before you confirm.");
    if (!next_or_cancel()) goto cancel;

    if (!kbd_install_step()) goto cancel;           /* (4.5) раскладки клавиатуры и проверка */

    page("Step 3 of 8: User");
    say("Choose a user name and a password (empty = no password).");
    say("Then, if you want, a second password: Runix will ask for both.");
    line_y++;
    screen_cursor_visible(1);
    char name[16], p1[32], p2[32];
    ask("User name (empty = cancel): ", name, 15, 0);
    if (!name[0]) goto cancel;
    for (;;) {
        ask("Password: ", p1, 30, 1);
        if (!p1[0]) break;
        ask("Repeat password: ", p2, 30, 1);
        if (strcmp(p1, p2) == 0) break;
        put_text(4, line_y++, "Passwords do not match, try again.", LIGHTRED | (BLUE << 4));
    }
    char q1[32]; q1[0] = 0;                 /* (3.3) второй пароль — по желанию */
    while (p1[0]) {
        ask("Second password (Enter = skip): ", q1, 30, 1);
        if (!q1[0]) break;
        if (!strcmp(q1, p1)) { put_text(4, line_y++, "It must be different from the first one.", LIGHTRED | (BLUE << 4)); continue; }
        ask("Repeat second password: ", p2, 30, 1);
        if (!strcmp(q1, p2)) break;
        put_text(4, line_y++, "Passwords do not match, try again.", LIGHTRED | (BLUE << 4));
    }
    screen_cursor_visible(0);
    u8 *set = fs_setting_ptr(0);
    memset(set + SET_USER, 0, 16);
    memcpy(set + SET_USER, name, strlen(name));
    set[SET_PASS_SET] = p1[0] ? 1 : 0;
    u16 h = hash_str(p1);
    set[SET_PASS_HASH] = h & 0xFF;
    set[SET_PASS_HASH + 1] = h >> 8;
    set[SET_WELCOME_OFF] = 0;               /* новая система — приветствие покажется один раз */
    fs_settings_save();
    if (p1[0]) users_set_main_password(p1); /* (3.3) сразу надёжный отпечаток (соль + SHA-256), не 16-битный */
    users_set_second(1, q1[0] ? q1 : 0);    /* второй пароль — или убрать старый */
    if (p1[0]) {                            /* (4.3) по желанию: коды с телефона (TOTP) */
        line_y++;
        put_text(4, line_y++, "Codes from the phone (Google Authenticator) as well? (y/n)", BG);
        int k = getkey();
        set[SET_TOTP_ASK] = k == 'y' || k == 'Y';
        fs_settings_save();
        if (set[SET_TOTP_ASK]) put_text(4, line_y++, "Yes: at the first login Runix shows the key for the app.", BG);
    }
    if (!next_or_cancel()) goto cancel;

    if (!choose_city()) goto cancel;

    page("Step 5 of 8: Network");
    say("Devices on the PCI bus (vendor:device  type):");
    line_y++;
    int wifi = 0;
    for (int dev = 0; dev < 32 && line_y < 18; dev++) {
        u32 id = pci_read(dev, 0);
        if ((id & 0xFFFF) == 0xFFFF) continue;      /* нет устройства */
        int cls = pci_read(dev, 8) >> 24;
        if (cls == 0x0D) wifi = 1;
        char s[60];
        ksprintf(s, "  %04x:%04x  %s", id & 0xFFFF, id >> 16, pci_class(cls));
        say(s);
    }
    line_y++;
    char wl[70];
    if (machine_is_virtual()) {                     /* песочница: Wi-Fi хозяина */
        if (wifi_refresh() && wifi_connected)
            ksprintf(wl, "Wi-Fi: via the host computer, network \"%s\".", wifi_current.ssid);
        else ksprintf(wl, "Wi-Fi: a sandbox has no Wi-Fi card; the host shares its own.");
        say(wl);
    } else {                                        /* настоящий компьютер */
        say(wifi ? "Wi-Fi card found (real computer), but Runix has no driver for it yet." :
                   "Wi-Fi card: not found on this computer.");
    }
    if (net_up()) {
        char ipstr[16];
        u8 mac[6]; u32 ip, gw, mask, dns;
        net_info(mac, &ip, &gw, &mask, &dns);
        ip_to_str(ip, ipstr);
        char line[96];
        ksprintf(line, "Wired network works: Runix got address %s (DHCP).", ipstr);
        say(line);
    } else say("The wired network is not connected.");
    if (!next_or_cancel()) goto cancel;

    /* ---- Установить или попробовать (как в Ubuntu: Install / Try) ---- */
    page("Step 6 of 8: Install or try?");
    say("You can install Runix on the hard disk now, or just try it:");
    say("Runix keeps working from this floppy and nothing is written");
    say("to the hard disk. You can run install again at any time.");
    {
        int choice = 0;                             /* 0 — Install, 1 — Try */
        for (;;) {
            const char *labels[2] = { "  Install Runix  ", "   Try Runix     " };
            for (int i = 0; i < 2; i++) {
                /* фон — только цвета 0..7: старший бит фона в тексте значит "мигать" */
                u8 attr = i == choice ? (WHITE | (GREEN << 4)) : (BLACK | (CYAN << 4));
                put_text(14 + i * 30, 12, labels[i], attr);
            }
            put_text(4, 15, "Left/Right - choose, Enter - OK, Esc - cancel", BG);
            int k = getkey();
            if (k == KEY_LEFT || k == KEY_RIGHT || k == '\t') choice = !choice;
            else if (k == KEY_ESC) goto cancel;
            else if (k == '\n') break;
        }
        if (choice == 1) {
            kbd_text_font(0);
            screen_cursor_visible(1);
            set_color(LIGHTGRAY, BLACK);
            screen_clear();
            set_color(LIGHTGREEN, BLACK);
            kprintf("You are trying Runix from the floppy. The hard disk was not changed.\n");
            set_color(LIGHTGRAY, BLACK);
            kprintf("Your name and password are saved. To install later, type: install\n");
            if (g) desk_return_graphics();
            return;
        }
    }

    page("Step 7 of 8: Disk partitioning");
    if (usb_disk_present() && usb_disk_sectors() >= LAST_SECTOR + 1) {   /* флешка вставлена — можно на неё */
        char us[80];
        ksprintf(us, "USB flash drive found: %u MB.", usb_disk_sectors() / 2048);
        say(us);
        say("U - put Runix on the USB flash drive (to start it on a real computer)");
        say("H - install on the hard disk");
        for (;;) {
            int k = getkey();
            if (k == 'h' || k == 'H' || k == '\n') break;
            if (k == KEY_ESC) goto cancel;
            if (k == 'u' || k == 'U') {
                say("");
                put_text(4, line_y++, "WARNING: everything on the flash drive will be erased!", LIGHTRED | (BLUE << 4));
                say("Write Runix to the flash drive now? (Y/N)");
                for (;;) {
                    int y = getkey();
                    if (y == 'y' || y == 'Y') break;
                    if (y == 'n' || y == 'N' || y == KEY_ESC) goto cancel;
                }
                if (!install_usb()) { put_text(4, 16, "Error writing to the flash drive.", LIGHTRED | (BLUE << 4)); }
                next_or_cancel();
                goto done;
            }
        }
        page("Step 7 of 8: Disk partitioning");
    }
    if (fs_on_hard_disk()) {
        say("Runix is already running from the hard disk.");
        say("Your name and password are saved.");
        next_or_cancel();
        goto done;
    }
    if (!ata_init()) {
        say("No hard disk found.");
        say("In VirtualBox: Settings > Storage > add a hard disk.");
        say("Your name and password are saved on this floppy.");
        next_or_cancel();
        goto done;
    }
    char s[80];
    u32 total = ata_sectors() - 1 - ESP_SECT, total_mb = total / 2048;   /* в конце диска — раздел EFI (для компьютеров с UEFI) */
    ksprintf(s, "Hard disk found: %u MB.", total_mb);
    say(s);
    say("");
    say("A - automatic: the whole disk for Runix");
    say("M - manual: Runix + swap + Data (FAT, for Windows and Mac)");
    say("S - next to another system (Windows, Linux): Runix in free space + boot menu");
    int manual = 0, others = 0;
    {                                               /* (4.1) на диске уже есть разделы (Windows?) — Enter не стирает всё */
        u8 *m0 = (u8 *)0x1B43000;
        if (ata_read(0, m0) && m0[510] == 0x55 && m0[511] == 0xAA)
            for (int i = 0; i < 4; i++) if (m0[446 + i * 16 + 4] && m0[446 + i * 16 + 4] != 0x7F && m0[446 + i * 16 + 4] != 0xEF && m0[446 + i * 16 + 4] != 0x82) others = 1;
        if (others) { say(""); put_text(4, line_y++, "The disk already has other partitions (another system?). A erases them!", YELLOW | (BLUE << 4)); }
    }
    for (;;) {
        int k = getkey();
        if (k == 'a' || k == 'A' || (k == '\n' && !others)) break;
        if (k == 'm' || k == 'M') { manual = 1; break; }
        if (k == 's' || k == 'S') { install_side(); goto done; }
        if (k == KEY_ESC) goto cancel;
    }
    runix_size = total; swap_size = data_size = 0;
    if (manual) {
        line_y++;
        screen_cursor_visible(1);
        u32 r_mb = ask_mb("Runix partition, MB (2 or more)", total_mb > 64 ? total_mb / 2 : total_mb, total_mb);
        if (r_mb < 2) r_mb = 2;
        u32 left = total_mb - r_mb;
        u32 s_mb = left ? ask_mb("Swap partition, MB (0 - none)", left > 64 ? 32 : 0, left) : 0;
        left -= s_mb;
        u32 d_mb = left >= 3 ? ask_mb("Data partition (FAT16), MB (0 - none)", left, left) : 0;
        screen_cursor_visible(0);
        runix_size = r_mb * 2048; swap_size = s_mb * 2048; data_size = d_mb * 2048;
        if (runix_size > total) runix_size = total;
        if (runix_size + swap_size > total) swap_size = total - runix_size;
        if (runix_size + swap_size + data_size > total) data_size = total - runix_size - swap_size;
    }
    page("Step 7 of 8: Disk partitioning");
    say("New partition table (MBR):");
    ksprintf(s, "  #1  Runix   sectors 1..%u  (%u MB)   active", runix_size, runix_size / 2048);
    say(s);
    if (swap_size) { ksprintf(s, "  #2  swap    sectors %u..%u  (%u MB)", 1 + runix_size, runix_size + swap_size, swap_size / 2048); say(s); }
    if (data_size) { ksprintf(s, "  #3  Data    sectors %u..%u  (%u MB, FAT16)", 1 + runix_size + swap_size, runix_size + swap_size + data_size, data_size / 2048); say(s); }
    ksprintf(s, "  #4  EFI     sectors %u..%u  (1 MB, for UEFI computers)", ata_sectors() - ESP_SECT, ata_sectors() - 1); say(s);
    say("");
    put_text(4, line_y++, "WARNING: everything on this hard disk will be erased!", LIGHTRED | (BLUE << 4));
    say("");
    say("Install Runix now? (Y/N)");
    for (;;) {
        int k = getkey();
        if (k == 'y' || k == 'Y') break;
        if (k == 'n' || k == 'N' || k == KEY_ESC) goto cancel;
    }

    page("Step 8 of 8: Installing");
    if (!copy_all()) {
        put_text(4, 13, "Disk error! Installation failed. Press any key.", LIGHTRED | (BLUE << 4));
        if (fail_sec) { char e[60]; ksprintf(e, "(%s sector %u)", fail_what, fail_sec); put_text(4, 14, e, LIGHTRED | (BLUE << 4)); }
        getkey();
        goto done;
    }
    line_y = 13;
    say("Runix is installed!");
    say("");
    say("Remove the CD, flash drive or floppy you started from,");
    say("then reboot: Runix starts from the hard disk (BIOS or UEFI).");
    say("");
    say("Press R to reboot now, Esc to go back.");
    for (;;) {
        int k = getkey();
        if (k == 'r' || k == 'R') reboot();
        if (k == KEY_ESC) break;
    }
    goto done;

cancel:
    kbd_text_font(0);
    screen_cursor_visible(1);
    set_color(LIGHTGRAY, BLACK);
    screen_clear();
    kprintf("Installation cancelled.\n");
    if (g) desk_return_graphics();
    return;
done:
    kbd_text_font(0);
    screen_cursor_visible(1);
    set_color(LIGHTGRAY, BLACK);
    screen_clear();
    if (g) desk_return_graphics();
}
