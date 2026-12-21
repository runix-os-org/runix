/* ruinst: 1.1 | Sensors: CPU temperature and load, memory, graphics card, battery (charge, wear) - icons on the taskbar */
/* ============================================================
   sensors — (4.3) «Датчики». Пакет Магазина.

   Пока пакет установлен (/bin/sensors), на нижней панели рядом
   с батарейкой видны значки: микросхема (процессор), плашка
   памяти и видеокарта (если она есть). Нажал — открывается это
   окно на нужной вкладке:
     процессор  — модель, ядра, температура, нагрузка
     память     — всего, занято системой, программы, свободно
     видеокарта — модель, видеопамять
     батарея    — заряд, ёмкость, износ и совет, напряжение
   Чего железо не сообщает (температура батареи, число циклов
   у батарей без этих сведений), так и пишем: «нет данных».

     sensors [cpu|ram|gpu|bat]   (без окна — печатает всё текстом)
   Esc — закрыть, Tab или щелчок по вкладке — другая вкладка.
   ============================================================ */
#include "srv.h"

struct sens { u32 v[32]; char cpu[48]; char gpu[48]; };
static struct sens S;
static u32 last_idle, last_total;
static int load = -1, tab;

static char tb[4][96];
static int tn;
static const char *L(const char *r, const char *e)      /* перевод + в наши буквы (4 буфера по кругу) */
{
    char *o = tb[tn++ & 3];
    from_utf8(ru() ? r : e, o, 96);
    return o;
}

static void get(void)
{
    if (!sys(SYS_NET, 26, (int)&S, 0)) S.v[3] = 0;
    u32 idle = S.v[2], total = S.v[3];
    if (last_total && total > last_total) {
        u32 dt = total - last_total, di = idle - last_idle;
        if (di > dt) di = dt;
        load = (int)(100 - di * 100 / dt);
    }
    last_idle = idle; last_total = total;
}

/* --- текст: и в окно, и в консоль --- */
static int win, row;
static void line(const char *name, const char *val, int c)
{
    char b[96];
    if (!win) { fmt(b, sizeof b, "  %s: %s\n", name, val); puts(b); return; }
    draw_text(6, 18 + row * 10, name, 7);
    draw_text(6 + 8 * 14, 18 + row * 10, val, c);
    row++;
}
static void bar(int pct, int c)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (!win) return;
    int y = 18 + row * 10;
    fill_rect(6, y, 200, 7, 8);
    fill_rect(6, y, pct * 2, 7, c);
    row++;
}
static void note_text(const char *t)
{
    if (!win) { puts("  "); puts(t); puts("\n"); return; }
    draw_text(6, 18 + row * 10, t, 8);
    row++;
}

static void show_cpu(void)
{
    char v[64];
    const char *n = S.cpu;
    while (*n == ' ') n++;
    if (!*n) n = L("неизвестный", "unknown");
    fmt(v, 38, "%s", n);
    if (win) { draw_text(6, 18, v, 15); row++; } else line(L("Модель", "Model"), v, 15);
    fmt(v, sizeof v, "%u", S.v[4] ? S.v[4] : 1);
    line(L("Ядер", "Cores"), v, 15);
    int t = (int)S.v[0], m = (int)S.v[1];
    if (t > 0) {
        fmt(v, sizeof v, "%d C  (%s %d C)", t, L("предел", "limit"), m);
        line(L("Температура", "Temperature"), v, t >= m - 10 ? 12 : t >= 70 ? 14 : 10);
        bar(t * 100 / (m ? m : 100), t >= m - 10 ? 12 : t >= 70 ? 14 : 10);
    } else {
        line(L("Температура", "Temperature"), L("нет датчика", "no sensor"), 8);
        if (S.v[19]) note_text(L("Возможно, вы в виртуальной машине", "Maybe you are in a virtual machine"));
    }
    if (load >= 0) fmt(v, sizeof v, "%d %%", load); else fmt(v, sizeof v, "...");
    line(L("Нагрузка", "Load"), v, load >= 80 ? 12 : load >= 50 ? 14 : 10);
    bar(load, load >= 80 ? 12 : load >= 50 ? 14 : 10);
    fmt(v, sizeof v, "%u", S.v[7]);
    line(L("Задач", "Tasks"), v, 15);
}

static void show_ram(void)
{
    char v[64];
    u32 total = S.v[5], sys_mb = total < 64 ? total : 64;
    fmt(v, sizeof v, "%u %s", total, L("МБ", "MB"));
    line(L("Всего", "Total"), v, 15);
    fmt(v, sizeof v, "%u %s", sys_mb, L("МБ", "MB"));
    line(L("Runix", "Runix"), v, 14);
    fmt(v, sizeof v, "%u %s 7 (%s)", S.v[6], L("из", "of"), L("по 4 МБ", "4 MB each"));
    line(L("Программы", "Programs"), v, 15);
    fmt(v, sizeof v, "%u %s", total - sys_mb, L("МБ", "MB"));
    line(L("Свободно", "Free"), v, 10);
    int pct = total ? (int)(sys_mb * 100 / total) : 0;
    fmt(v, sizeof v, "%d %%", pct);
    line(L("Занято", "Used"), v, pct >= 80 ? 12 : 10);
    bar(pct, pct >= 80 ? 12 : 10);
    note_text(L("Свободное - для видео и браузера", "Free: for video and the browser"));
}

static void show_gpu(void)
{
    char v[64];
    if (!S.v[17]) { line(L("Видеокарта", "Graphics"), L("не найдена", "not found"), 8); return; }
    fmt(v, 38, "%s", S.gpu);
    if (win) { draw_text(6, 18, v, 15); row++; } else line(L("Модель", "Model"), v, 15);
    fmt(v, sizeof v, "%04x:%04x", S.v[17] & 0xFFFF, S.v[17] >> 16);
    line("PCI", v, 7);
    if (S.v[18]) { fmt(v, sizeof v, "%u %s", S.v[18] / 1024, L("МБ", "MB")); line(L("Видеопамять", "Video memory"), v, 15); }
    else line(L("Видеопамять", "Video memory"), L("нет данных", "no data"), 8);
    line(L("Температура", "Temperature"), L("нет данных", "no data"), 8);
    line(L("Нагрузка", "Load"), L("нет данных", "no data"), 8);
    note_text(L("Их даёт только драйвер видеокарты,", "Only a card driver gives these,"));
    note_text(L("а его в Runix пока нет", "and Runix has none yet"));
}

static void show_bat(void)
{
    char v[64];
    if (!S.v[8]) {
        line(L("Батарея", "Battery"), L("нет: питание от сети", "none: wall power"), 7);
        note_text(L("Батарею Runix видит пока в VirtualBox", "Battery is seen in VirtualBox only"));
        return;
    }
    int p = (int)S.v[9];
    fmt(v, sizeof v, "%d %%%s", p, S.v[10] ? L(", заряжается", ", charging") : "");
    line(L("Заряд", "Charge"), v, p <= 20 ? 12 : p <= 40 ? 14 : 10);
    bar(p, p <= 20 ? 12 : p <= 40 ? 14 : 10);
    line(L("Температура", "Temperature"), L("нет данных", "no data"), 8);
    line(L("Циклы зарядки", "Charge cycles"), L("нет данных", "no data"), 8);
    u32 des = S.v[11], full = S.v[12];
    const char *u = S.v[16] ? L("мАч", "mAh") : L("мВтч", "mWh");
    if (des && des != 0xFFFFFFFFu && full && full != 0xFFFFFFFFu) {
        fmt(v, sizeof v, "%u / %u %s", full, des, u);
        line(L("Ёмкость", "Capacity"), v, 15);
        int wear = full >= des ? 0 : (int)((des - full) * 100 / des);
        fmt(v, sizeof v, "%d %%  - %s", wear, wear < 20 ? L("шанс низкий", "low chance") : wear < 40 ? L("шанс средний", "medium chance") : L("пора менять", "time to replace"));
        line(L("Износ", "Wear"), v, wear < 20 ? 10 : wear < 40 ? 14 : 12);
    } else line(L("Износ", "Wear"), L("нет данных", "no data"), 8);
    if (S.v[15] && S.v[15] != 0xFFFFFFFFu) { fmt(v, sizeof v, "%u.%02u V", S.v[15] / 1000, S.v[15] % 1000 / 10); line(L("Напряжение", "Voltage"), v, 15); }
}

static void draw(void)
{
    static const char *const rn[4] = { "Процессор", "Память", "Видео", "Батарея" }, *const en[4] = { "CPU", "Memory", "Graphics", "Battery" };
    fill_rect(0, 0, 304, 128, 0);
    for (int i = 0; i < 4; i++) {
        fill_rect(i * 76, 0, 75, 12, i == tab ? 1 : 8);
        draw_text(i * 76 + 4, 2, L(rn[i], en[i]), i == tab ? 15 : 7);
    }
    row = 0;
    if (tab == 0) show_cpu(); else if (tab == 1) show_ram(); else if (tab == 2) show_gpu(); else show_bat();
}

int main(const char *args)
{
    bss_clear();
    if (args && args[0] == 'r') tab = 1;
    else if (args && args[0] == 'g') tab = 2;
    else if (args && args[0] == 'b') tab = 3;
    get();
    win = in_window();
    if (!win) {                                     /* в консоли: всё сразу, текстом */
        sleep_ms(500); get();
        puts(L("Процессор\n", "CPU\n")); show_cpu();
        puts(L("Память\n", "Memory\n")); show_ram();
        puts(L("Видеокарта\n", "Graphics\n")); show_gpu();
        puts(L("Батарея\n", "Battery\n")); show_bat();
        return 0;
    }
    int next = 0;
    for (;;) {
        if (ticks() >= next) { get(); draw(); next = ticks() + 100; }
        if (key_ready()) {
            int k = getkey();
            if (k == KEY_ESC) return 0;
            if (k == '\t' || k == KEY_RIGHT) { tab = (tab + 1) & 3; next = 0; }
            if (k == KEY_LEFT) { tab = (tab + 3) & 3; next = 0; }
        }
        int mx, my;
        if (mouse_click(&mx, &my) && my < 12 && mx < 304) { tab = mx / 76; next = 0; }
        sleep_ms(20);
    }
}
