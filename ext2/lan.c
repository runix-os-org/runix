/* ============================================================
   lan.c — (3.6) окно "Передача файлов": файлы между компьютерами
   Runix в одной сети (дома, в классе).
     * Пока окно открыто, компьютер раз в секунду кричит в сеть
       (UDP 8767, всем): "RUNIX-LAN1 ИМЯ" — так соседи его видят;
       и ждёт файлы (TCP 8768). Закрыли окно — больше не ждёт.
     * Отправить: в "Файлах" скопировать файл (Ctrl+C), здесь —
       щёлкнуть по соседу (или "По адресу..." и ввести IP).
     * Пришедшее — в папку Received в своей домашней папке.
   Протокол: "RXF1 РАЗМЕР ИМЯ\n", потом байты файла, в ответ "OK\n".
   ============================================================ */
#include "js.h"
int fs_append(const char *path, const void *buf, int len, int create);
int fs_read_at(const char *path, u32 off, void *buf, int len);

#define UDP_PORT 8767
#define TCP_PORT 8768
#define MAXP 12
static struct { u32 ip, seen; char name[32]; } peers[MAXP];
static int npeers, task_id = -1;
static volatile u32 send_ip;                       /* кому отправить (0 — никому) */
static char send_path[FS_PATH_MAX];
static char status[120];
static u8 chunk[65536];
#define MEM ((u8 *)0xC00000)                       /* 12..24 МБ: та же память, что у больших загрузок и копий */
#define MEM_MAX 0xC00000

static void set_status(const char *s) { ksprintf(status, "%s", s); desk_redraw(); }

static void got_peer(u32 ip, const char *name)
{
    int k = -1;
    for (int i = 0; i < npeers; i++) if (peers[i].ip == ip) k = i;
    if (k < 0) { if (npeers == MAXP) return; k = npeers++; desk_redraw(); }
    peers[k].ip = ip; peers[k].seen = timer_ticks();
    if (strcmp(peers[k].name, name)) { ksprintf(peers[k].name, "%s", name); desk_redraw(); }
}

static void receive(void)
{
    char head[200];
    int hl = 0;
    while (hl < 199) {                                 /* строка заголовка */
        int n = tcp_read((u8 *)head + hl, 1, 3000);
        if (n <= 0) return;
        if (head[hl] == '\n') break;
        hl++;
    }
    head[hl] = 0;
    if (memcmp(head, "RXF1 ", 5)) return;
    u32 size = 0;
    char *p = head + 5;
    while (*p >= '0' && *p <= '9') size = size * 10 + *p++ - '0';
    if (*p++ != ' ' || size > 256u * 1024 * 1024) return;
    char name[24];                                     /* имена в Runix — до 23 букв; без папок */
    int nl = 0;
    for (; *p && nl < 23; p++) if (*p != '/' && *p != '\\' && (u8)*p >= ' ') name[nl++] = *p;
    name[nl] = 0;
    if (!nl || !strcmp(name, ".") || !strcmp(name, "..")) ksprintf(name, "file");
    char dir[FS_PATH_MAX], path[FS_PATH_MAX];
    const char *u = user_name();
    int big = size > MEM_MAX;                          /* большой файл — сразу на флешку (там можно писать кусками) */
    u32 sz;
    if (big && fs_stat("/usb", &sz) != 2) { set_status("The file is bigger than 12 MB: insert a USB flash drive to receive it"); return; }
    if (big) ksprintf(dir, "/usb/Received");
    else if (u[0]) ksprintf(dir, "/home/%s/Received", u); else ksprintf(dir, "/Received");
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    ksprintf(path, "%s/%s", dir, name);
    for (int i = 1; fs_stat(path, &sz) && i < 10; i++) {     /* такой уже есть — "2_имя" */
        char nn[24];
        ksprintf(nn, "%d_%s", i + 1, name);
        nn[23] = 0;
        ksprintf(path, "%s/%s", dir, nn);
    }
    u32 got = 0, part = 0;
    int first = 1;
    while (got < size) {
        if (!big) {                                    /* небольшой — в память, потом записать целиком */
            int n = tcp_read(MEM + got, size - got < 65536 ? (int)(size - got) : 65536, 8000);
            if (n <= 0) { set_status("Receiving stopped: the other computer went silent"); return; }
            got += n;
            if ((got & 0xFFFF) < (u32)n || got == size) { char s[120]; ksprintf(s, "Receiving %s: %u KB of %u KB", name, got / 1024, size / 1024); set_status(s); }
            continue;
        }
        int want = size - got < sizeof chunk - part ? (int)(size - got) : (int)(sizeof chunk - part);
        int n = tcp_read(chunk + part, want, 8000);
        if (n <= 0) { set_status("Receiving stopped: the other computer went silent"); return; }
        part += n; got += n;
        if (part == sizeof chunk || got == size) {
            if (!fs_append(path, chunk, part, first)) { set_status("Can not save the file: the disk is full?"); return; }
            first = 0; part = 0;
            char s[120]; ksprintf(s, "Receiving %s: %u KB of %u KB", name, got / 1024, size / 1024); set_status(s);
        }
    }
    if (!big && !fs_write_file(path, MEM, size)) { char s[160]; ksprintf(s, "Can not save the file: %s", fs_error()); set_status(s); return; }
    tcp_write("OK\n", 3);
    char s[160];
    ksprintf(s, "Received: %s", path);
    set_status(s);
    notify(s);
}

static void do_send(u32 ip)
{
    u32 size;
    if (fs_stat(send_path, &size) != 1) { set_status("Copy a file in Files first (Ctrl+C)"); return; }
    if (!tcp_connect(ip, TCP_PORT)) { set_status("That computer does not answer (is its Send files window open?)"); return; }
    const char *b = send_path;
    for (const char *q = send_path; *q; q++) if (*q == '/') b = q + 1;
    char head[120];
    ksprintf(head, "RXF1 %u %s\n", size, b);
    tcp_write(head, strlen(head));
    u32 off = 0;
    while (off < size) {
        int n = fs_read_at(send_path, off, chunk, size - off < sizeof chunk ? (int)(size - off) : (int)sizeof chunk);
        if (n <= 0) { set_status("Can not read the file"); tcp_close(); return; }
        if (tcp_write(chunk, n) <= 0) { set_status("Sending stopped: the connection broke"); tcp_close(); return; }
        off += n;
        char s[120]; ksprintf(s, "Sending %s: %u KB of %u KB", b, off / 1024, size / 1024); set_status(s);
    }
    u8 ok[4] = { 0 };
    int n = tcp_read(ok, 3, 15000);
    tcp_finish();
    char s[120];
    if (n >= 2 && ok[0] == 'O' && ok[1] == 'K') ksprintf(s, "Sent: %s", b); else ksprintf(s, "Sent, but no answer that it arrived: %s", b);
    set_status(s);
}

static void lan_task(void)
{
    net_app_bind(UDP_PORT);
    u32 last = 0;
    while (desk_has_window(APP_LAN)) {
        if (timer_ticks() - last >= TIMER_HZ) {         /* раз в секунду: "я здесь" */
            last = timer_ticks();
            char m[64];
            const char *u = user_name();
            ksprintf(m, "RUNIX-LAN1 %s", u[0] ? u : "Runix");
            net_app_send(0xFFFFFFFF, UDP_PORT, m, strlen(m));
            for (int i = 0; i < npeers; i++)             /* молчит 6 секунд — ушёл */
                if (timer_ticks() - peers[i].seen > 6 * TIMER_HZ) { peers[i] = peers[--npeers]; i--; desk_redraw(); }
        }
        u32 src;
        char b[80];
        int n;
        while ((n = net_app_recv(&src, b, sizeof b - 1)) > 0) {
            b[n] = 0;
            if (n > 11 && !memcmp(b, "RUNIX-LAN1 ", 11) && src != net_my_ip()) got_peer(src, b + 11);
        }
        if (!tcp_trylock()) { sleep_ms(50); continue; }  /* сетью занят браузер */
        if (send_ip) { u32 ip = send_ip; send_ip = 0; do_send(ip); }
        else if (tcp_accept(TCP_PORT, 250)) { receive(); tcp_finish(); }
        tcp_unlock();
        sleep_ms(30);
    }
    net_app_bind(0);
    npeers = 0;
    task_id = -1;
}

static void open_win(void)
{
    if (!net_local() && !net_init()) set_status("No network");
    else set_status("");
    if (task_id < 0 || !task_alive(task_id)) task_id = task_create("lansend", lan_task);
}

static void draw(int x, int y, int w, int h)
{
    gfx_rect(x, y, w, h, WHITE);
    char s[160], ip[16];
    ip_to_str(net_my_ip(), ip);
    const char *u = user_name();
    ksprintf(s, "%s: %s (%s)", T("This computer"), u[0] ? u : "Runix", ip);
    gfx_text(x + 8, y + 6, s, BLACK);
    gfx_text(x + 8, y + 20, T("Ready to receive files while this window is open"), DARKGRAY);
    const char *cf = clip_file();
    if (cf && cf[0]) { ksprintf(s, "%s: %s", T("File to send"), cf); gfx_text_fit(x + 8, y + 38, s, BLUE, w - 16, 0); }
    else gfx_text_fit(x + 8, y + 38, "Copy a file in Files (Ctrl+C) to send it", RED, w - 16, 0);
    gfx_text(x + 8, y + 56, T("Runix computers nearby - click one to send:"), BLACK);
    if (!npeers) gfx_text(x + 16, y + 74, T("(nobody yet: open Send files on the other computer)"), DARKGRAY);
    for (int i = 0; i < npeers && 72 + i * 18 < h - 40; i++) {
        int ry = y + 70 + i * 18;
        gfx_rrect(x + 12, ry, w - 24, 16, 3, rgb_color(220, 232, 255));
        ip_to_str(peers[i].ip, ip);
        ksprintf(s, "%s   (%s)", peers[i].name, ip);
        gfx_text(x + 20, ry + 4, s, BLUE);
    }
    gfx_rrect(x + w - 168, y + h - 34, 160, 16, 3, BLUE);
    gfx_text(x + w - 160, y + h - 30, T("Send to address..."), WHITE);
    gfx_text_fit(x + 8, y + h - 12, status, DARKGRAY, w - 16, 0);
}

static int win_w, win_h;
static void click(int x, int y)
{
    for (int i = 0; i < npeers; i++) {
        int ry = 70 + i * 18;
        if (y >= ry && y < ry + 16 && x >= 12 && x < win_w - 12) {
            const char *cf = clip_file();
            if (!cf || !cf[0]) { set_status("Copy a file in Files first (Ctrl+C)"); return; }
            ksprintf(send_path, "%s", cf);
            send_ip = peers[i].ip;
            set_status("Sending...");
            return;
        }
    }
    if (x >= win_w - 168 && x < win_w - 8 && y >= win_h - 34 && y < win_h - 18) {
        const char *cf = clip_file();
        if (!cf || !cf[0]) { set_status("Copy a file in Files first (Ctrl+C)"); return; }
        char a[64] = "192.168.";
        if (!desk_prompt("IP address of the other Runix", a, 40)) return;
        u32 ip = str_to_ip(a);
        if (!ip) { set_status("This is not an IP address (example: 192.168.1.20)"); return; }
        ksprintf(send_path, "%s", cf);
        send_ip = ip;
        set_status("Sending...");
    }
}

int lan_op(int op, int n, char *buf)
{
    int *a = (int *)buf;
    switch (op) {
    case 40: open_win(); return 1;
    case 41: win_w = a[2]; win_h = a[3]; draw(a[0], a[1], a[2], a[3]); return 1;
    case 42: click(a[0], a[1]); return 1;
    case 43: (void)n; return 0;
    }
    return -1;
}
