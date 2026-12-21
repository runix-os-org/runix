/* ============================================================
   vmmdev.c — "служебное устройство" VirtualBox (VMMDev, PCI 80EE:CAFE).

   Через него Runix узнаёт, какого размера окно VirtualBox (или весь
   экран Mac в полноэкранном режиме): тогда "Авто" в настройках
   ставит ровно такое разрешение и меняет его, когда окно тянут мышью.

   Разговор такой: в памяти лежит "просьба" (заголовок + данные), её
   адрес пишем в порт устройства — VirtualBox сразу заполняет ответ.
     50 — "я гость такой-то версии" (без этого другие просьбы не работают)
     55 — "я умею менять разрешение" (тогда VirtualBox присылает размер окна)
     54 — "какой размер экрана просят?"
   На настоящем компьютере устройства нет — тогда просто 0.
   ============================================================ */
#include "runix.h"

struct vmm_hdr { u32 size, version, type; int rc; u32 r1, r2; };
static struct { struct vmm_hdr h; u32 ver, os; } __attribute__((aligned(16))) q_info;
static struct { struct vmm_hdr h; u32 caps; } __attribute__((aligned(16))) q_caps;
static struct { struct vmm_hdr h; u32 xres, yres, bpp, ack, display; } __attribute__((aligned(16))) q_disp;
static u16 port;
static int state;                                   /* 0 — не спрашивали, 1 — есть, -1 — нет устройства */

static void hdr(struct vmm_hdr *h, u32 size, u32 type)
{
    h->size = size; h->version = 0x10001; h->type = type; h->rc = 12345; h->r1 = h->r2 = 0;   /* 12345 — "не ответили" */
}
static int send(void *req)                          /* память ядра: адрес = настоящий */
{
    __asm__ volatile("" : : : "memory");
    outl(port, (u32)req);
    __asm__ volatile("" : : : "memory");            /* VirtualBox сам переписал ответ в памяти — перечитать */
    return ((volatile struct vmm_hdr *)req)->rc;
}

static int vmm_init(void)
{
    if (state) return state > 0;
    state = -1;
    int dev = pci_find(0x80EE, 0xCAFE);
    if (dev < 0) return 0;
    u32 bar = pci_read(dev, 0x10);
    if (!(bar & 1)) return 0;                       /* нужен порт ввода-вывода */
    port = bar & 0xFFFC;
    pci_write(dev, 0x04, pci_read(dev, 0x04) | 1 | 4);   /* разрешить порты и чтение памяти (bus master) */
    hdr(&q_info.h, 24 + 8, 50);                     /* размер — точно как ждёт VirtualBox (без выравнивания) */
    q_info.ver = 0x00010003; q_info.os = 0;
    int r1 = send(&q_info);
    hdr(&q_caps.h, 24 + 4, 55);
    q_caps.caps = 1 << 2;                           /* умеем менять разрешение */
    int r2 = send(&q_caps);
    { char l[80]; ksprintf(l, "VMMDev: port %x, guest info rc %d, caps rc %d", port, r1, r2); klog(l); }
    if (r1 < 0 || r1 == 12345) return 0;
    state = 1;
    return 1;
}

/* Какой размер экрана просит VirtualBox (размер окна). 1 — знаем */
int vmm_display_size(int *w, int *h)
{
    if (!vmm_init()) return 0;
    hdr(&q_disp.h, 24 + 20, 54);
    q_disp.xres = q_disp.yres = q_disp.bpp = 0;
    q_disp.ack = 1 << 2;                            /* "событие о смене размера получено" */
    q_disp.display = 0;
    int rc = send(&q_disp);
    static int last_rc = 99, last_x = -1;
    if (rc != last_rc || (int)q_disp.xres != last_x) { last_rc = rc; last_x = q_disp.xres; char l[80]; ksprintf(l, "VMMDev: display request rc %d -> %ux%u", rc, q_disp.xres, q_disp.yres); klog(l); }
    if (rc < 0 || rc == 12345 || q_disp.xres < 320 || q_disp.yres < 200) return 0;
    *w = q_disp.xres; *h = q_disp.yres;
    return 1;
}

/* ---------- мышь без захвата ----------
   Говорим VirtualBox "я умею брать положение мыши у тебя" (просьба 2).
   Тогда VirtualBox не захватывает мышь: указатель свободно ходит между
   Mac и окном Runix, а где он сейчас — отвечает на просьбу 1
   (0..65535 по ширине и высоте экрана). Кнопки по-прежнему приходят
   от мыши PS/2. */
static struct { struct vmm_hdr h; u32 feat; int x, y; } __attribute__((aligned(16))) q_mouse;
static int mouse_on;
void vmm_mouse_enable(int on)
{
    if (!vmm_init()) return;
    hdr(&q_mouse.h, 24 + 12, 2);
    q_mouse.feat = on ? (1 | 0x10) : 0;             /* 1 — умеем абсолютные координаты, 0x10 — новый способ */
    q_mouse.x = q_mouse.y = 0;
    if (send(&q_mouse) >= 0) mouse_on = on;
}
/* 1 — VirtualBox сейчас ведёт мышь сам; *x, *y — 0..65535 */
int vmm_mouse(int *x, int *y)
{
    if (!mouse_on) return 0;
    unsigned long fl;                                   /* запрос общий: рабочий стол и игра (мышь) — не перемешать */
    __asm__ volatile("pushf; pop %0; cli" : "=r"(fl));
    hdr(&q_mouse.h, 24 + 12, 1);
    q_mouse.feat = 0; q_mouse.x = q_mouse.y = 0;
    int ok = send(&q_mouse) >= 0 && (q_mouse.feat & 2);         /* 2 — "хозяин хочет абсолютные" */
    if (ok) { *x = q_mouse.x; *y = q_mouse.y; }
    if (fl & 0x200) __asm__ volatile("sti");
    return ok;
}

/* ---------- время Mac ----------
   Просьба 10: сколько миллисекунд прошло с 1970 года по Гринвичу (UTC). */
static struct { struct vmm_hdr h; u32 lo, hi; } __attribute__((aligned(16))) q_time;
int vmm_host_time(u32 *unix_sec)
{
    if (!vmm_init()) return 0;
    hdr(&q_time.h, 24 + 8, 10);
    q_time.lo = q_time.hi = 0;
    int rc = send(&q_time);
    static int said;
    if (!said) { said = 1; char l[64]; ksprintf(l, "VMMDev: host time rc %d, %x %x", rc, q_time.hi, q_time.lo); klog(l); }
    if (rc < 0 || rc == 12345 || (!q_time.lo && !q_time.hi)) return 0;
    u32 hi = q_time.hi, lo = q_time.lo;             /* 64-битное число мс делим на 1000 без библиотеки */
    u32 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = r << 1 | ((i >= 32 ? hi >> (i - 32) : lo >> i) & 1);
        if (r >= 1000) { r -= 1000; if (i < 32) q |= 1u << i; }
    }
    *unix_sec = q;                                  /* до 2106 года влезает в 32 бита */
    return 1;
}

/* ============================================================
   HGCM — "звонки" службам VirtualBox на Mac: общий буфер обмена
   (VBoxSharedClipboard), общие папки (VBoxSharedFolders). Подключаемся
   к службе по имени (просьба 60), потом зовём её функции (62):
   параметры — числа или адреса наших буферов (VirtualBox сам читает
   и пишет туда). Ответ может прийти не сразу — ждём флажок "готово".
   ============================================================ */
/* У каждого вызова — своя просьба (в стеке задачи): задача буфера обмена может
   долго ждать сообщения, и это не должно мешать другим вызовам */
static int hgcm_send(u32 *hreq, u32 size, int forever)
{
    volatile u32 *r = hreq;
    r[0] = size; r[1] = 0x10001; r[3] = 12345; r[4] = r[5] = 0;
    r[6] = 0; r[7] = 0;                                   /* флажки, результат */
    int rc = send((void *)hreq);
    if (rc == 2903) {                                     /* VINF_HGCM_ASYNC_EXECUTE: ответ будет позже */
        u32 start = timer_ticks();
        for (int i = 0; !(r[6] & 1); i++) {
            if (!forever && timer_ticks() - start > 10 * TIMER_HZ) {
                /* Долго нет ответа. Просто уйти нельзя: VirtualBox потом всё равно
                   допишет ответ сюда (в стек!) и в буфер — испортит чужую память.
                   Просим отменить запрос (HGCMCancel2) и ждём, пока он закроется. */
                u32 c[7] __attribute__((aligned(16))) = { 28, 0x10001, 64, 0, 0, 0, (u32)(unsigned long)hreq };
                send(c);
                u32 t2 = timer_ticks();
                while (!(r[6] & 1) && timer_ticks() - t2 < 2 * TIMER_HZ) sleep_ms(1);
                while (!(r[6] & 1)) sleep_ms(10);         /* не закрылся — ждём, но память не отдаём */
                { char l[48]; ksprintf(l, "HGCM: call timed out (cancelled)"); klog(l); }
                return -1;
            }
            if (i > 50) sleep_ms(1);
        }
        rc = 0;
    }
    if (rc < 0) return rc;
    return (int)r[7];
}
/* Подключиться к службе; номер клиента или 0 */
int hgcm_connect(const char *service)
{
    if (!vmm_init()) return 0;
    u32 hreq[48] __attribute__((aligned(16)));
    memset(hreq, 0, sizeof(hreq));
    hreq[2] = 60;
    hreq[8] = 2;                                          /* "служба уже есть на хозяине" */
    char *name = (char *)&hreq[9];
    for (int i = 0; service[i] && i < 127; i++) name[i] = service[i];
    int r = hgcm_send(hreq, 8 * 4 + 132 + 4, 0);
    int id = r >= 0 ? (int)hreq[(8 * 4 + 132) / 4] : 0;
    { char l[64]; ksprintf(l, "HGCM: %s -> client %d (rc %d)", service, id, r); klog(l); }
    return id;
}
/* Вызвать функцию fn службы; p — n параметров (тип, a, b). Ответ службы (0 — хорошо).
   fn 1 у буфера обмена ждёт сообщения сколько угодно — для него forever */
static int hgcm_call_ex(int client, int fn, struct hgcm_parm *p, int n, int forever)
{
    if (!client || n > 16) return -1;
    u32 hreq[11 + 16 * 3] __attribute__((aligned(16)));
    hreq[2] = 62;                                         /* HGCMCall32 */
    hreq[8] = client; hreq[9] = fn; hreq[10] = n;
    for (int i = 0; i < n; i++) { hreq[11 + i * 3] = p[i].type; hreq[12 + i * 3] = p[i].a; hreq[13 + i * 3] = p[i].b; }
    int r = hgcm_send(hreq, (11 + n * 3) * 4, forever);
    for (int i = 0; i < n; i++) { p[i].a = hreq[12 + i * 3]; p[i].b = hreq[13 + i * 3]; }   /* служба вернула числа и размеры */
    return r;
}
int hgcm_call(int client, int fn, struct hgcm_parm *p, int n) { return hgcm_call_ex(client, fn, p, n, 0); }

/* ---------- общий буфер обмена (VBoxSharedClipboard, старый простой способ) ----------
   Mac -> Runix: просим "дай текст" (функция 3, формат 1 = UTF-16).
   Runix -> Mac: говорим "у меня есть текст" (функция 2), а когда на Mac
   нажмут Вставить, служба попросит его (сообщение 2) — отвечаем (функция 4).
   Сообщения ждёт фоновая задача vbclip (функция 1 ждёт, пока не появится). */
#define VBCLIP_MAX 2000                                   /* до 2000 букв (память ядра) */
static int clip_client = -1;
static char vb_text[VBCLIP_MAX + 1];
static int vb_len;
static u16 utf16[VBCLIP_MAX + 2];
static int clip_conn(void) { if (clip_client < 0) clip_client = hgcm_connect("VBoxSharedClipboard"); return clip_client > 0; }
int vbclip_get(char *out, int max)                        /* длина или -1 (буфер обмена VirtualBox выключен) */
{
    if (!clip_conn()) return -1;
    struct hgcm_parm p[3] = { { 1, 1, 0 }, { 4, sizeof(utf16) - 2, (u32)utf16 }, { 1, 0, 0 } };
    if (hgcm_call(clip_client, 3, p, 3) < 0) return -1;
    int bytes = p[2].a, n = 0;
    if (bytes > (int)sizeof(utf16) - 2) bytes = sizeof(utf16) - 2;
    for (int i = 0; i < bytes / 2 && utf16[i] && n < max - 1; i++) {
        unsigned c = utf16[i];
        if (c == '\r') continue;
        out[n++] = c < 128 ? (char)c : (char)cp_to_code(c);
    }
    out[n] = 0;
    return n;
}
int vbclip_put(const char *t, int len)
{
    if (!clip_conn()) return 0;
    if (len > VBCLIP_MAX) len = VBCLIP_MAX;
    memcpy(vb_text, t, len); vb_text[len] = 0; vb_len = len;
    struct hgcm_parm p[1] = { { 1, 1, 0 } };
    return hgcm_call(clip_client, 2, p, 1) >= 0;          /* "у меня есть текст" */
}
static void vbclip_task(void)
{
    int me = clip_client;                                 /* служба пускает одного клиента на машину — тот же */
    if (me <= 0) return;
    for (;;) {
        struct hgcm_parm p[2] = { { 1, 0, 0 }, { 1, 0, 0 } };
        if (hgcm_call_ex(me, 1, p, 2, 1) < 0) { sleep_ms(2000); continue; }   /* ждать сообщения сколько угодно */
        if (p[0].a == 2 && (p[1].a & 1)) {                /* Mac просит наш текст (UTF-16) */
            int n = 0;
            for (int i = 0; i < vb_len && n < VBCLIP_MAX; i++) { int c = (u8)vb_text[i]; utf16[n++] = c < 128 ? c : code_to_cp(c); }
            utf16[n++] = 0;
            struct hgcm_parm w[2] = { { 1, 1, 0 }, { 5, n * 2, (u32)utf16 } };
            hgcm_call(me, 4, w, 2);
        } else if (p[0].a == 1) return;                   /* служба закрылась */
    }
}
void vbclip_start(void)
{
    static int started;
    if (started || !vmm_init()) return;
    started = 1;
    if (clip_conn()) task_create("vbclip", vbclip_task);
}

/* Отладка: команда vmm — что видно у устройства VirtualBox */
void cmd_vmm(char *a)
{
    (void)a;
    int dev = pci_find(0x80EE, 0xCAFE);
    if (dev < 0) { kprintf("VMMDev: no device\n"); return; }
    u32 b0 = pci_read(dev, 0x10), b1 = pci_read(dev, 0x14), cmd = pci_read(dev, 0x04);
    kprintf("VMMDev dev %d cmd %x bar0 %x bar1 %x port %x\n", dev, cmd, b0, b1, port);
    pci_write(dev, 0x04, cmd | 7);
    kprintf("  cmd now %x\n", pci_read(dev, 0x04));
    u32 mm = b1 & ~0xFu;
    if (mm) { paging_map_4mb(mm); kprintf("  memory: size %u version %x\n", *(volatile u32 *)mm, *(volatile u32 *)(mm + 4)); }
    static struct { struct vmm_hdr h; u32 ver, os; } __attribute__((aligned(16))) qi;
    u16 p = b0 & 0xFFFC;
    for (int v = 0; v < 2; v++) {
        hdr(&qi.h, 32, 50);
        qi.ver = v ? 0x00010004 : 0x00010003; qi.os = 0;
        __asm__ volatile("" : : : "memory");
        outl(p, (u32)&qi);
        __asm__ volatile("" : : : "memory");
        kprintf("  guest info v%x: rc %d (addr %x)\n", qi.ver, ((volatile struct vmm_hdr *)&qi.h)->rc, (u32)&qi);
    }
}
