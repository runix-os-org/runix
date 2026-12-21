/* ============================================================
   bt.c — Bluetooth (с 3.3), в модуле /sys/ext.bin.

   Адаптер Bluetooth подключён по USB (класс E0: свисток в USB или
   модуль внутри компьютера / приставки). xhci.c даёт нам три трубы:
     команды  -> адаптер: управляющие передачи (точка 0);
     события  <- адаптер: точка interrupt IN;
     данные   <-> ACL: точки bulk IN / OUT.
   Слои, снизу вверх:
     HCI    — команды адаптеру: ищи устройства, соединись, пароль...;
     L2CAP  — "каналы" внутри соединения (как порты в TCP);
     SDP    — спросить у джойстика описание его кнопок;
     HID    — клавиатуры, мыши, джойстики: канал 0x11 (управление)
              и 0x13 (нажатия). Нажатия отдаём usb_hid_input —
              дальше всё как у USB-клавиатуры, мыши и джойстика.
   Клавиатуры и мыши просим говорить "простым" языком (boot), как
   USB. Джойстику — по его описанию (pad.c).
   Звук (наушники, колонки) — не умеем: это совсем другая история.

   Команды: bt, bt scan, bt pair N, bt forget N. Сопряжённые
   устройства (адрес, ключ, описание) — в /var/bt.dat: включили
   джойстик — он сам подключается.
   ============================================================ */
#include "runix.h"

#define MAXPAIR 8
#define RDMAX   512
struct pair { u8 addr[6], key[16], kind, has_key; u16 rdlen; u8 cod[3]; char name[34]; u8 rd[RDMAX]; };
#define pairs ((struct pair *)BT_MEM)                    /* в большой памяти: модулю тесно */
static int npairs, pairs_dirty;

enum { K_BOOT = 1, K_PAD = 4 };          /* как говорить с устройством: boot (клавиатура/мышь) или по описанию */

struct found { u8 addr[6], cod[3], psrm; char name[34]; };
static struct found found[12];
static int nfound;
static volatile int inquiry_done;

static int present, up;                  /* адаптер есть / запущен */
static u8 my_addr[6];
static char vendor[24];

/* ---------- ожидание ответа на команду ---------- */
static volatile int w_op, w_done, w_status;
static u8 w_ret[32];

/* ---------- соединения и каналы L2CAP ---------- */
struct conn {
    int used, pair, ready, failed, outgoing, pslot;
    u16 handle;
    u8 addr[6];
    u16 lcid[3], rcid[3];                /* 0 — SDP (psm 1), 1 — HID control (0x11), 2 — HID interrupt (0x13) */
    u8 conf[3];                          /* бит 1 — наш config принят, бит 2 — их config принят */
    u8 sdp[RDMAX + 64]; int sdpn;        /* ответ SDP (куски) */
};
#define conns ((struct conn *)(BT_MEM + 0x1400))
_Static_assert(MAXPAIR * sizeof(struct pair) <= 0x1400 && 4 * sizeof(struct conn) <= 0x2C00, "bt: не влезает");
static u8 sig_id = 1;
static u16 next_cid = 0x40;
static volatile u32 passkey = 0xFFFFFFFF; static volatile int pin_asked;

static const u16 psms[3] = { 0x0001, 0x0011, 0x0013 };

static void put16(u8 *p, u16 v) { p[0] = v; p[1] = v >> 8; }
static u16 get16(const u8 *p) { return p[0] | p[1] << 8; }
static int same(const u8 *a, const u8 *b) { return !memcmp(a, b, 6); }
static void fmt_addr(char *o, const u8 *a) { ksprintf(o, "%02X:%02X:%02X:%02X:%02X:%02X", a[5], a[4], a[3], a[2], a[1], a[0]); }

/* ---------- отправка ---------- */
static void hci_cmd(u16 op, const u8 *par, int n)
{
    u8 b[260];
    put16(b, op); b[2] = n;
    if (n) memcpy(b + 3, par, n);
    xhci_bt_send_cmd(b, 3 + n);
}

/* команда и ждать ответа (Command Complete / Status): статус или -1 */
static int hci_wait(u16 op, const u8 *par, int n, int ms)
{
    w_op = op; w_done = 0;
    hci_cmd(op, par, n);
    u32 until = timer_ticks() + ms / 10 + 1;
    while (!w_done && timer_ticks() < until) { xhci_bt_poll(); __asm__ volatile("hlt"); }
    w_op = 0;
    return w_done ? w_status : -1;
}

static void acl_send(struct conn *c, u16 cid, const u8 *data, int n)
{
    u8 b[700];
    if (n > 600) return;
    put16(b, c->handle | 0x2000);         /* первый кусок пакета L2CAP */
    put16(b + 2, n + 4);
    put16(b + 4, n); put16(b + 6, cid);
    memcpy(b + 8, data, n);
    xhci_bt_send_acl(b, n + 8);
}

static void sig_send(struct conn *c, u8 code, u8 id, const u8 *data, int n)
{
    u8 b[64];
    b[0] = code; b[1] = id; put16(b + 2, n);
    memcpy(b + 4, data, n);
    acl_send(c, 1, b, n + 4);
}

static struct conn *conn_by_handle(u16 h) { for (int i = 0; i < 4; i++) if (conns[i].used && conns[i].handle == h) return &conns[i]; return 0; }
static struct conn *conn_by_addr(const u8 *a) { for (int i = 0; i < 4; i++) if (conns[i].used && same(conns[i].addr, a)) return &conns[i]; return 0; }
static int pair_by_addr(const u8 *a) { for (int i = 0; i < npairs; i++) if (same(pairs[i].addr, a)) return i; return -1; }

static struct conn *conn_new(const u8 *a)
{
    struct conn *c = conn_by_addr(a);
    if (c) return c;
    for (int i = 0; i < 4; i++) if (!conns[i].used) {
        c = &conns[i];
        memset(c, 0, sizeof(*c));
        c->used = 1; memcpy(c->addr, a, 6);
        c->pair = pair_by_addr(a);
        return c;
    }
    return 0;
}

/* Код класса устройства: клавиатура / мышь — boot; остальное (джойстик) — по описанию */
static int kind_of(const u8 *cod)
{
    u32 v = cod[0] | cod[1] << 8 | (u32)cod[2] << 16;
    int major = (v >> 8) & 0x1F, minor = (v >> 2) & 0x3F;
    if (major == 5 && (minor & 0x30)) return K_BOOT;
    return K_PAD;
}

static const char *kind_name(const u8 *cod)
{
    u32 v = cod[0] | cod[1] << 8 | (u32)cod[2] << 16;
    int major = (v >> 8) & 0x1F, minor = (v >> 2) & 0x3F;
    int ru = lang_is_ru();
    if (major == 5) {
        if ((minor & 0x30) == 0x30) return ru ? "клавиатура+мышь" : "keyboard+mouse";
        if (minor & 0x10) return ru ? "клавиатура" : "keyboard";
        if (minor & 0x20) return ru ? "мышь" : "mouse";
        if ((minor & 15) == 1) return ru ? "джойстик" : "joystick";
        if ((minor & 15) == 2) return ru ? "геймпад" : "gamepad";
        return ru ? "устройство ввода" : "input device";
    }
    if (major == 4) return ru ? "звук (не поддерживается)" : "audio (not supported)";
    if (major == 2) return ru ? "телефон" : "phone";
    if (major == 1) return ru ? "компьютер" : "computer";
    return ru ? "другое" : "other";
}

/* ---------- L2CAP ---------- */
static void l2_connect(struct conn *c, int ch)
{
    u8 d[4];
    c->lcid[ch] = next_cid++;
    if (next_cid > 0x7F) next_cid = 0x40;
    c->conf[ch] = 0;
    put16(d, psms[ch]); put16(d + 2, c->lcid[ch]);
    sig_send(c, 0x02, sig_id++, d, 4);
}

static void l2_config(struct conn *c, int ch)
{
    u8 d[8];
    put16(d, c->rcid[ch]); put16(d + 2, 0);
    d[4] = 1; d[5] = 2; put16(d + 6, 672);              /* MTU 672 */
    sig_send(c, 0x04, sig_id++, d, 8);
}

static void sdp_ask(struct conn *c, const u8 *cont, int contn)
{
    /* ServiceSearchAttributeRequest: HID (UUID 0x1124), атрибут 0x0206 — описание отчётов */
    u8 r[40] = { 0x06, 0x00, 0x01, 0, 0,
                 0x35, 0x03, 0x19, 0x11, 0x24,           /* список: UUID16 0x1124 */
                 0x01, 0x00,                             /* до 256 байт за раз */
                 0x35, 0x05, 0x0A, 0x02, 0x06, 0x02, 0x06 };   /* атрибуты 0x0206..0x0206 */
    int n = 19;
    r[n++] = contn;
    memcpy(r + n, cont, contn); n += contn;
    put16(r + 3, 0); r[3] = (n - 5) >> 8; r[4] = (n - 5) & 0xFF;   /* длина — big-endian */
    acl_send(c, c->rcid[0], r, n);
}

/* в ответе SDP найти описание: ... 0x08 0x22 (тип "отчёт") 0x25/0x26 ДЛИНА байты */
static int sdp_descriptor(struct conn *c, u8 *out)
{
    for (int i = 0; i + 4 < c->sdpn; i++) {
        if (c->sdp[i] != 0x08 || c->sdp[i + 1] != 0x22) continue;
        int n, at;
        if (c->sdp[i + 2] == 0x25) { n = c->sdp[i + 3]; at = i + 4; }
        else if (c->sdp[i + 2] == 0x26) { n = c->sdp[i + 3] << 8 | c->sdp[i + 4]; at = i + 5; }
        else continue;
        if (at + n > c->sdpn) n = c->sdpn - at;
        if (n > RDMAX) n = RDMAX;
        memcpy(out, c->sdp + at, n);
        return n;
    }
    return 0;
}

static void channel_open(struct conn *c, int ch)
{
    struct pair *p = c->pair >= 0 ? &pairs[c->pair] : 0;
    if (ch == 0) { c->sdpn = 0; sdp_ask(c, 0, 0); return; }
    if (ch == 1 && c->outgoing && !c->lcid[2]) { l2_connect(c, 2); return; }
    if (ch == 2) {
        if (p && p->kind == K_BOOT) {                     /* SET_PROTOCOL boot — по каналу управления */
            u8 b = 0x70;
            if (c->rcid[1]) acl_send(c, c->rcid[1], &b, 1);
        }
        if (p && p->kind == K_PAD && p->rdlen && pad_parse(p->rd, p->rdlen)) c->pslot = pad_commit(0x1000 + c->pair);   /* (3.3) который джойстик */
        c->ready = 1;
    }
}

static void got_input(struct conn *c, const u8 *d, int n)
{
    if (n < 2 || d[0] != 0xA1) return;                   /* DATA | INPUT */
    struct pair *p = c->pair >= 0 ? &pairs[c->pair] : 0;
    if (!p) return;
    if (p->kind == K_BOOT) {                             /* boot: номер отчёта 1 — клавиатура, 2 — мышь */
        if (d[1] == 1) usb_hid_input(1, d + 2, n - 2);
        else if (d[1] == 2) usb_hid_input(2, d + 2, n - 2);
        return;
    }
    usb_hid_input(4 + 2 * c->pslot, d + 1, n - 1);
}

static void l2_signal(struct conn *c, const u8 *s, int n)
{
    while (n >= 4) {
        u8 code = s[0], id = s[1];
        int len = get16(s + 2);
        const u8 *d = s + 4;
        if (len + 4 > n) return;
        if (code == 0x02 && len >= 4) {                  /* к нам подключаются (джойстик сам вернулся) */
            u16 psm = get16(d), scid = get16(d + 2);
            int ch = psm == 0x11 ? 1 : psm == 0x13 ? 2 : -1;
            u8 r[8];
            if (ch < 0 || c->pair < 0) {
                put16(r, 0); put16(r + 2, scid); put16(r + 4, 2); put16(r + 6, 0);   /* нет такого / не знаем его */
                sig_send(c, 0x03, id, r, 8);
            } else {
                c->lcid[ch] = next_cid++; if (next_cid > 0x7F) next_cid = 0x40;
                c->rcid[ch] = scid; c->conf[ch] = 0;
                put16(r, c->lcid[ch]); put16(r + 2, scid); put16(r + 4, 0); put16(r + 6, 0);
                sig_send(c, 0x03, id, r, 8);
                l2_config(c, ch);
            }
        } else if (code == 0x03 && len >= 8) {           /* ответ на наше подключение */
            u16 dcid = get16(d), scid = get16(d + 2), res = get16(d + 4);
            for (int ch = 0; ch < 3; ch++) if (c->lcid[ch] == scid) {
                if (res == 0) { c->rcid[ch] = dcid; l2_config(c, ch); }
                else if (res != 1) c->failed = 1;      /* 1 — "подождите" */
            }
        } else if (code == 0x04 && len >= 4) {           /* их настройки — согласны */
            u16 dcid = get16(d);
            for (int ch = 0; ch < 3; ch++) if (c->lcid[ch] == dcid && c->lcid[ch]) {
                u8 r[6];
                put16(r, c->rcid[ch]); put16(r + 2, 0); put16(r + 4, 0);
                sig_send(c, 0x05, id, r, 6);
                c->conf[ch] |= 2;
                if (c->conf[ch] == 3) channel_open(c, ch);
            }
        } else if (code == 0x05 && len >= 6) {           /* наши настройки приняты */
            u16 scid = get16(d), res = get16(d + 4);
            for (int ch = 0; ch < 3; ch++) if (c->lcid[ch] == scid && c->lcid[ch]) {
                if (res) { c->failed = 1; continue; }
                c->conf[ch] |= 1;
                if (c->conf[ch] == 3) channel_open(c, ch);
            }
        } else if (code == 0x06 && len >= 4) {           /* закрывают канал */
            u8 r[4];
            memcpy(r, d, 4);
            sig_send(c, 0x07, id, r, 4);
            u16 dcid = get16(d);
            for (int ch = 0; ch < 3; ch++) if (c->lcid[ch] == dcid) { c->lcid[ch] = c->rcid[ch] = 0; c->conf[ch] = 0; }
        } else if (code == 0x0A && len >= 2) {           /* "что умеешь?" — ничего особенного */
            u8 r[4];
            memcpy(r, d, 2); put16(r + 2, 1);
            sig_send(c, 0x0B, id, r, 4);
        }
        s += len + 4; n -= len + 4;
    }
}

static void l2_frame(struct conn *c, const u8 *f, int n)
{
    if (n < 4) return;
    int len = get16(f), cid = get16(f + 2);
    if (len + 4 > n) len = n - 4;
    const u8 *d = f + 4;
    if (cid == 1) { l2_signal(c, d, len); return; }
    if (cid == c->lcid[2] && c->lcid[2]) { got_input(c, d, len); return; }
    if (cid == c->lcid[0] && c->lcid[0] && len >= 7 && d[0] == 0x07) {   /* ответ SDP */
        int cnt = d[5] << 8 | d[6];
        if (7 + cnt >= len) return;
        if (c->sdpn + cnt <= (int)sizeof(c->sdp)) { memcpy(c->sdp + c->sdpn, d + 7, cnt); c->sdpn += cnt; }
        int contn = d[7 + cnt];
        if (contn && 8 + cnt + contn <= len) { sdp_ask(c, d + 8 + cnt, contn); return; }
        if (c->pair >= 0) {
            struct pair *p = &pairs[c->pair];
            p->rdlen = sdp_descriptor(c, p->rd);
            pairs_dirty = 1;
        }
        u8 r[4];                                         /* SDP больше не нужен — закрыть и открыть HID */
        put16(r, c->rcid[0]); put16(r + 2, c->lcid[0]);
        sig_send(c, 0x06, sig_id++, r, 4);
        c->lcid[0] = c->rcid[0] = 0;
        l2_connect(c, 1);
    }
}

/* ---------- события HCI ---------- */
static void name_from_eir(struct found *f, const u8 *e, int n)
{
    for (int i = 0; i + 1 < n && e[i]; i += e[i] + 1) {
        int l = e[i] - 1, t = e[i + 1];
        if ((t == 0x09 || t == 0x08) && l > 0) { if (l > 33) l = 33; memcpy(f->name, e + i + 2, l); f->name[l] = 0; }
    }
}

static struct found *found_add(const u8 *a)
{
    for (int i = 0; i < nfound; i++) if (same(found[i].addr, a)) return &found[i];
    if (nfound == 12) return 0;
    struct found *f = &found[nfound++];
    memset(f, 0, sizeof(*f));
    memcpy(f->addr, a, 6);
    return f;
}

static void hci_event(const u8 *e, int n)
{
    int code = e[0];
    const u8 *p = e + 2;
    n -= 2;
    struct conn *c;
    switch (code) {
    case 0x0E:                                           /* Command Complete */
        if (n >= 4 && get16(p + 1) == w_op && w_op) {
            w_status = p[3];
            memcpy(w_ret, p + 3, n - 3 < 32 ? n - 3 : 32);
            w_done = 1;
        }
        break;
    case 0x0F:                                           /* Command Status */
        if (n >= 4 && get16(p + 2) == w_op && w_op) { w_status = p[0]; w_done = 1; }
        break;
    case 0x02: {                                         /* Inquiry Result (по-старому) */
        int k = n >= 1 ? p[0] : 0;
        if (n < 1 + k * 14) break;                       /* (фаззер) на каждое устройство — 14 байт: иначе пакет испорчен */
        for (int i = 0; i < k; i++) {
            struct found *f = found_add(p + 1 + i * 6);
            if (!f) break;
            f->psrm = p[1 + k * 6 + i];
            memcpy(f->cod, p + 1 + k * 9 + i * 3, 3);
        }
        break;
    }
    case 0x22: case 0x2F: {                              /* с силой сигнала / с именем (EIR) */
        if (n < 15) break;
        struct found *f = found_add(p + 1);
        if (!f) break;
        f->psrm = p[7];
        memcpy(f->cod, p + 9, 3);
        if (code == 0x2F) name_from_eir(f, p + 15, n - 15);
        break;
    }
    case 0x01: inquiry_done = 1; break;
    case 0x07:                                           /* имя устройства */
        if (n >= 7 && !p[0]) for (int i = 0; i < nfound; i++) if (same(found[i].addr, p + 1)) {
            int l = n - 7 < 33 ? n - 7 : 33;             /* (фаззер) не дальше конца пакета */
            memcpy(found[i].name, p + 7, l); found[i].name[l] = 0;
        }
        break;
    case 0x04:                                           /* к нам хотят подключиться */
        if (n >= 10 && p[9] == 1 && pair_by_addr(p) >= 0 && conn_new(p)) {
            u8 r[7]; memcpy(r, p, 6); r[6] = 0x01;      /* принять (мы — ведомые) */
            hci_cmd(0x0409, r, 7);
        } else if (n >= 10) {
            u8 r[7]; memcpy(r, p, 6); r[6] = 0x0F;      /* отказать: не знаем его */
            hci_cmd(0x040A, r, 7);
        }
        break;
    case 0x03:                                           /* соединение готово */
        if (n < 9) break;
        c = conn_by_addr(p + 3);
        if (!c) break;
        if (p[0]) { c->failed = 1; if (!c->outgoing) c->used = 0; break; }
        c->handle = get16(p + 1) & 0xFFF;
        if (c->outgoing) { u8 h[2]; put16(h, c->handle); hci_cmd(0x0411, h, 2); }   /* проверить ключ / сопрячься */
        break;
    case 0x05:                                           /* разъединились */
        if (n >= 3 && (c = conn_by_handle(get16(p + 1) & 0xFFF))) { if (c->outgoing && !c->ready) c->failed = 1; c->used = 0; }
        break;
    case 0x06:                                           /* проверка (сопряжение) закончилась */
        if (n >= 3 && (c = conn_by_handle(get16(p + 1) & 0xFFF))) {
            if (p[0]) { c->failed = 1; break; }
            u8 r[3]; put16(r, c->handle); r[2] = 1;
            hci_cmd(0x0413, r, 3);                       /* включить шифрование */
        }
        break;
    case 0x08:                                           /* шифрование включено */
        if (n >= 4 && (c = conn_by_handle(get16(p + 1) & 0xFFF)) && c->outgoing) {
            /* не включилось — некоторые джойстики так умеют: всё равно пробуем */
            struct pair *pp = c->pair >= 0 ? &pairs[c->pair] : 0;
            if (pp && pp->kind == K_PAD) l2_connect(c, 0); else l2_connect(c, 1);
        }
        break;
    case 0x16: {                                         /* старый способ: PIN-код. Даём 0000 */
        if (n < 6) break;
        u8 r[23]; memset(r, 0, 23);
        memcpy(r, p, 6); r[6] = 4; memcpy(r + 7, "0000", 4);
        hci_cmd(0x040D, r, 23);
        pin_asked = 1;
        break;
    }
    case 0x17: {                                         /* "есть ключ от меня?" */
        if (n < 6) break;
        int i = pair_by_addr(p);
        if (i >= 0 && pairs[i].has_key) { u8 r[22]; memcpy(r, p, 6); memcpy(r + 6, pairs[i].key, 16); hci_cmd(0x040B, r, 22); }
        else hci_cmd(0x040C, p, 6);
        break;
    }
    case 0x18: {                                         /* новый ключ — запомнить */
        if (n < 22) break;
        int i = pair_by_addr(p);
        if (i >= 0) { memcpy(pairs[i].key, p + 6, 16); pairs[i].has_key = 1; pairs_dirty = 1; }
        break;
    }
    case 0x31: {                                         /* что у нас есть: экран и "да/нет" */
        if (n < 6) break;
        u8 r[9]; memcpy(r, p, 6); r[6] = 1; r[7] = 0; r[8] = 0x04;
        hci_cmd(0x042B, r, 9);
        break;
    }
    case 0x33: if (n >= 6) hci_cmd(0x042C, p, 6); break;             /* "числа совпадают?" — да (джойстик без экрана) */
    case 0x34: if (n >= 6) hci_cmd(0x042F, p, 6); break;             /* ввести код у нас — не умеем */
    case 0x3B: if (n >= 10) passkey = p[6] | p[7] << 8 | (u32)p[8] << 16 | (u32)p[9] << 24; break;   /* код — набрать на клавиатуре */
    }
}

/* ---------- приём от USB (из xhci.c, по таймеру) ---------- */
static u8 evb[260]; static int evn;
#define aclb ((u8 *)(BT_MEM + 0x8000))
static int acln;
#define l2b ((u8 *)(BT_MEM + 0x8800))
static int l2n, l2want; static u16 l2h;

static void acl_packet(const u8 *a, int n)
{
    u16 h = get16(a) & 0xFFF;
    int pb = (get16(a) >> 12) & 3, len = get16(a + 2);
    if (len + 4 > n) return;
    const u8 *d = a + 4;
    struct conn *c = conn_by_handle(h);
    if (!c) return;
    if (pb != 1) {                                       /* начало кадра L2CAP */
        l2n = 0; l2h = h;
        l2want = len >= 2 ? get16(d) + 4 : 0;
    } else if (h != l2h) return;
    if (l2n + len > 1100) { l2n = l2want = 0; return; }
    memcpy(l2b + l2n, d, len); l2n += len;
    if (l2want && l2n >= l2want) { l2_frame(c, l2b, l2n); l2n = l2want = 0; }
}

void bt_usb_rx(int acl, const u8 *p, int n)
{
    if (!acl) {                                          /* событие: может прийти кусками по 16/64 байта */
        if (evn + n > (int)sizeof(evb)) evn = 0;
        memcpy(evb + evn, p, n); evn += n;
        while (evn >= 2 && evn >= 2 + evb[1]) {
            int l = 2 + evb[1];
            hci_event(evb, l);
            memmove(evb, evb + l, evn - l); evn -= l;
        }
        return;
    }
    if (acln + n > 1100) acln = 0;
    memcpy(aclb + acln, p, n); acln += n;
    while (acln >= 4 && acln >= 4 + get16(aclb + 2)) {
        int l = 4 + get16(aclb + 2);
        acl_packet(aclb, l);
        memmove(aclb, aclb + l, acln - l); acln -= l;
    }
}

void bt_usb_attach(u16 vid, u16 pid)
{
    memset((void *)BT_MEM, 0, 0x4000);                   /* наши списки (большая память не обнулена) */
    present = 1;
    ksprintf(vendor, "%04x:%04x", vid, pid);
    klog("Bluetooth: USB adapter found");
}

/* ---------- запуск, сопряжённые ---------- */
static void pairs_load(void)
{
    int n = fs_read_file("/var/bt.dat", (char *)pairs, MAXPAIR * sizeof(struct pair));
    npairs = n > 0 ? n / (int)sizeof(struct pair) : 0;
}
static void pairs_save(void)
{
    u32 sz;
    if (!fs_stat("/var", &sz)) fs_mkdir("/var");
    fs_write_file("/var/bt.dat", (const char *)pairs, npairs * sizeof(struct pair));
    pairs_dirty = 0;
}

static int bt_start(void)
{
    if (!present) return 0;
    if (up) { if (pairs_dirty) pairs_save(); return 1; }
    if (hci_wait(0x0C03, 0, 0, 3000) != 0) { klog("Bluetooth: no answer to Reset"); return 0; }
    if (hci_wait(0x1009, 0, 0, 1000) == 0) memcpy(my_addr, w_ret + 1, 6);
    static const u8 mask[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x3F };
    hci_wait(0x0C01, mask, 8, 1000);                     /* все события (и про новое сопряжение) */
    u8 nm[248]; memset(nm, 0, sizeof nm); memcpy(nm, vcs_mode() ? "Runix VCS" : "Runix", vcs_mode() ? 9 : 5);
    hci_wait(0x0C13, nm, 248, 1000);
    u8 cod[3] = { vcs_mode() ? 0x08 : 0x04, vcs_mode() ? 0x05 : 0x01, 0x00 };   /* приставка / компьютер */
    hci_wait(0x0C24, cod, 3, 1000);
    u8 one = 1, two = 2;
    hci_wait(0x0C56, &one, 1, 1000);                     /* новое сопряжение (SSP) */
    hci_wait(0x0C45, &two, 1, 1000);                     /* при поиске — сразу и имена */
    hci_wait(0x0C1A, &two, 1, 1000);                     /* ждать, что сопряжённые подключатся сами */
    pairs_load();
    up = 1;
    klog("Bluetooth: ready");
    return 1;
}

void bt_boot(void) { if (present && fs_ready()) bt_start(); }

/* ---------- команды ---------- */
static const char *U(const char *utf8)                   /* UTF-8 -> буквы Runix (для kprintf) */
{
    static char b[6][200];
    static int k;
    char *o = b[k++ % 6];
    utf8_to_codes(utf8, o, 200);
    return o;
}
static const char *R(const char *ru, const char *en) { return lang_is_ru() ? U(ru) : en; }

static int no_adapter(void)
{
    if (present) return 0;
    kprintf("%s\n", R("Bluetooth-адаптера нет. Нужен Bluetooth по USB: свисток (например, на чипе CSR) или модуль в компьютере.\n"
                      "Подключите и перезагрузите. VirtualBox Bluetooth не показывает.",
                      "No Bluetooth adapter. Runix needs USB Bluetooth: a dongle (for example a CSR one) or a built-in module.\n"
                      "Plug it in and restart. VirtualBox does not show Bluetooth."));
    return 1;
}

static void scan(void)
{
    nfound = 0; inquiry_done = 0;
    kprintf("%s\n", R("Ищу устройства 8 секунд... Включите на джойстике / клавиатуре режим сопряжения.",
                      "Searching for 8 seconds... Put the gamepad / keyboard into pairing mode."));
    u8 q[5] = { 0x33, 0x8B, 0x9E, 6, 0 };                /* общий поиск, 6 * 1,28 с */
    if (hci_wait(0x0401, q, 5, 1000) != 0) { kprintf("%s\n", R("Адаптер не начал поиск.", "The adapter did not start searching.")); return; }
    u32 until = timer_ticks() + 1000;
    while (!inquiry_done && timer_ticks() < until) {
        xhci_bt_poll();
        if (key_ready() && getkey() == KEY_ESC) { hci_wait(0x0402, 0, 0, 500); break; }
        __asm__ volatile("hlt");
    }
    for (int i = 0; i < nfound; i++) if (!found[i].name[0]) {   /* имени не сказали — спросить */
        u8 r[10]; memcpy(r, found[i].addr, 6); r[6] = found[i].psrm; r[7] = 0; r[8] = 0; r[9] = 0;
        w_op = 0;
        hci_cmd(0x0419, r, 10);
        u32 t = timer_ticks() + 300;
        while (!found[i].name[0] && timer_ticks() < t) { xhci_bt_poll(); __asm__ volatile("hlt"); }
    }
}

static void list_found(void)
{
    if (!nfound) { kprintf("%s\n", R("Ничего не нашлось.", "Nothing found.")); return; }
    for (int i = 0; i < nfound; i++) {
        char a[20]; fmt_addr(a, found[i].addr);
        kprintf("  %d. %s  %s  (%s)%s\n", i + 1, found[i].name[0] ? U(found[i].name) : "?", a, U(kind_name(found[i].cod)),
                pair_by_addr(found[i].addr) >= 0 ? R(" - уже сопряжено", " - paired") : "");
    }
}

/* сопрячь найденное устройство i: 1 — получилось */
static int pair_with(int i)
{
    struct found *f = &found[i];
    u32 v = f->cod[0] | f->cod[1] << 8 | (u32)f->cod[2] << 16;
    if (((v >> 8) & 0x1F) != 5) {
        kprintf("%s\n", R("Это не клавиатура, мышь или джойстик: такое Runix пока не умеет (звук - тоже).",
                          "This is not a keyboard, mouse or gamepad: Runix can not use it yet (audio too)."));
        return 0;
    }
    int pi = pair_by_addr(f->addr);
    if (pi < 0) {
        if (npairs == MAXPAIR) { kprintf("%s\n", R("Уже 8 устройств: забудьте одно (bt forget N).", "Already 8 devices: forget one (bt forget N).")); return 0; }
        pi = npairs++;
        memset(&pairs[pi], 0, sizeof(pairs[pi]));
        memcpy(pairs[pi].addr, f->addr, 6);
    }
    struct pair *p = &pairs[pi];
    memcpy(p->cod, f->cod, 3);
    memcpy(p->name, f->name, sizeof(p->name));
    p->kind = kind_of(f->cod);
    p->has_key = 0;                                      /* новое сопряжение: старый ключ не годится */
    struct conn *c = conn_by_addr(f->addr);
    if (c) c->used = 0;
    c = conn_new(f->addr);
    if (!c) { kprintf("%s\n", R("Слишком много соединений.", "Too many connections.")); return 0; }
    c->pair = pi; c->outgoing = 1;
    passkey = 0xFFFFFFFF; pin_asked = 0;
    kprintf("%s %s...\n", R("Соединяюсь с", "Connecting to"), p->name[0] ? U(p->name) : "?");
    u8 r[13]; memcpy(r, f->addr, 6); put16(r + 6, 0xCC18); r[8] = f->psrm; r[9] = 0; put16(r + 10, 0); r[12] = 1;
    if (hci_wait(0x0405, r, 13, 2000) != 0) { kprintf("%s\n", R("Адаптер не стал соединяться.", "The adapter refused to connect.")); c->used = 0; return 0; }
    u32 until = timer_ticks() + 4000;                    /* до 40 секунд: человеку нужно набрать код */
    int shown = 0;
    while (!c->ready && !c->failed && c->used && timer_ticks() < until) {
        xhci_bt_poll();
        if (passkey != 0xFFFFFFFF && shown != 1) {
            shown = 1;
            kprintf(R("Наберите на клавиатуре %06u и нажмите Enter.\n", "Type %06u on the keyboard and press Enter.\n"), passkey);
        }
        if (pin_asked && !shown) {
            shown = 2;
            kprintf("%s\n", R("Если просит код: наберите на клавиатуре 0000 и Enter.", "If it asks for a code: type 0000 on the keyboard and Enter."));
        }
        if (key_ready() && getkey() == KEY_ESC) break;
        __asm__ volatile("hlt");
    }
    if (!c->ready) {
        if (c->handle) { u8 d[3]; put16(d, c->handle); d[2] = 0x13; hci_cmd(0x0406, d, 3); }
        c->used = 0;
        kprintf("%s\n", R("Не получилось. Включите режим сопряжения (часто: держать кнопку 3-5 секунд) и попробуйте ещё раз.",
                          "Did not work. Turn on pairing mode (often: hold a button for 3-5 seconds) and try again."));
        pairs[pi] = pairs[--npairs];                     /* ничего не вышло — не запоминать */
        for (int k = 0; k < 4; k++) if (conns[k].used && conns[k].pair == npairs) conns[k].pair = pi;
        return 0;
    }
    pairs_save();
    kprintf("%s\n", R("Готово! Устройство работает и в следующий раз подключится само.", "Done! The device works and will connect by itself next time."));
    sound_fx(880, 60);
    return 1;
}

static void status(void)
{
    char a[20]; fmt_addr(a, my_addr);
    kprintf("Bluetooth: %s (USB %s), %s %s\n", R("адаптер есть", "adapter found"), vendor, R("адрес", "address"), a);
    if (!npairs) { kprintf("%s\n", R("Сопряжённых устройств нет. Найти: bt scan", "No paired devices. Search: bt scan")); return; }
    for (int i = 0; i < npairs; i++) {
        struct conn *c = conn_by_addr(pairs[i].addr);
        fmt_addr(a, pairs[i].addr);
        kprintf("  %d. %s  %s  (%s)  %s\n", i + 1, pairs[i].name[0] ? U(pairs[i].name) : "?", a, U(kind_name(pairs[i].cod)),
                c && c->ready ? R("подключено", "connected") : R("не подключено", "not connected"));
    }
}

static void forget(int i)
{
    if (i < 0 || i >= npairs) { kprintf("%s\n", R("Нет такого номера (смотрите: bt).", "No such number (see: bt).")); return; }
    struct conn *c = conn_by_addr(pairs[i].addr);
    if (c) { if (c->handle) { u8 d[3]; put16(d, c->handle); d[2] = 0x13; hci_cmd(0x0406, d, 3); } c->used = 0; }
    for (int k = 0; k < 4; k++) if (conns[k].used && conns[k].pair > i) conns[k].pair--;
    pairs[i] = pairs[--npairs];
    for (int k = 0; k < 4; k++) if (conns[k].used && conns[k].pair == npairs) conns[k].pair = i;
    pairs_save();
    kprintf("%s\n", R("Забыто.", "Forgotten."));
}

/* Runix VCS: всё — джойстиком, через меню */
static void vcs_ui(void)
{
    scan();
    if (!nfound) { list_found(); return; }
    const char *items[13];
    static char lines[12][80];
    for (int i = 0; i < nfound; i++) {
        ksprintf(lines[i], "%s (%s)", found[i].name[0] ? found[i].name : "?", kind_name(found[i].cod));
        items[i] = lines[i];
    }
    items[nfound] = lang_is_ru() ? "Назад" : "Back";
    int k = vcs_choose(lang_is_ru() ? "Bluetooth: что подключить?" : "Bluetooth: what to connect?", items, nfound + 1, 0);
    set_color(LIGHTGRAY, BLACK);
    screen_clear();
    if (k >= 0 && k < nfound) pair_with(k);
}

void bt_cmd(char *a)
{
    while (*a == ' ') a++;
    if (no_adapter()) return;
    if (!bt_start()) { kprintf("%s\n", R("Адаптер не отвечает. Возможно, ему нужна прошивка (Intel, Realtek) - Runix её пока не грузит.",
                                         "The adapter does not answer. It may need firmware (Intel, Realtek) - Runix can not load it yet.")); return; }
    if (!*a) { status(); return; }
    if (!strcmp(a, "scan")) { scan(); list_found(); if (nfound) kprintf("%s\n", R("Подключить: bt pair НОМЕР", "Connect: bt pair NUMBER")); return; }
    if (!memcmp(a, "pair ", 5)) {
        int n = 0;
        for (const char *q = a + 5; *q >= '0' && *q <= '9'; q++) n = n * 10 + *q - '0';
        if (n < 1 || n > nfound) { kprintf("%s\n", R("Сначала поиск: bt scan, потом bt pair НОМЕР.", "First search: bt scan, then bt pair NUMBER.")); return; }
        pair_with(n - 1);
        return;
    }
    if (!memcmp(a, "forget ", 7)) { int n = 0; for (const char *q = a + 7; *q >= '0' && *q <= '9'; q++) n = n * 10 + *q - '0'; forget(n - 1); return; }
    if (!strcmp(a, "vcs")) { vcs_ui(); return; }
    kprintf("bt            - %s\nbt scan       - %s\nbt pair N     - %s\nbt forget N   - %s\n",
            R("адаптер и сопряжённые устройства", "adapter and paired devices"),
            R("найти джойстики, клавиатуры, мыши", "find gamepads, keyboards, mice"),
            R("подключить найденное", "connect a found device"),
            R("забыть устройство", "forget a device"));
}
