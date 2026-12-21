/* pad.c — USB-джойстики и геймпады (с 3.3, для Runix VCS).

   Джойстик Runix понимает как клавиатуру:
       крестик / ручка   -> стрелки (держишь — повторяются)
       кнопка 1 (A, огонь), Start -> Enter
       кнопка 2 (B), Back/Select  -> Esc
   поэтому им можно управлять и меню Runix VCS, и консольными играми.

   Бывают два вида:
     HID (класс 3) — сам рассказывает, где у него оси и кнопки, в
       "описании отчёта" (report descriptor). Его разбираем: pad_parse.
     XInput (класс FF, 5D/01: геймпады как у Xbox 360) — отчёт
       всегда одинаковый: кнопки в байтах 2-3, левая ручка в 6..9.
   Отчёты приходят от xhci.c через usb_hid_input (вид 4 и 5).

   (3.3) Джойстиков может быть два — для игр на двоих:
       первый  -> стрелки, Enter, Esc
       второй  -> W A S D, пробел (огонь), Tab (назад)
   Вид 4/5 — первый, 6/7 — второй (usb_hid_input).                     */
#include "runix.h"

/* где в отчёте что лежит (биты от начала отчёта, после номера отчёта) */
struct field { int pos, size, min, max, sgn; };
struct pdesc { struct field fx, fy, fhat; int btn_pos[12], nbtn, rep_id; };
static struct pdesc cur;                         /* только что разобранное описание */
static struct pdesc P[2];                        /* два джойстика */
static int P_key[2] = { -1, -1 };                /* чей слот (номер устройства) */
#define fx cur.fx
#define fy cur.fy
#define fhat cur.fhat
#define btn_pos cur.btn_pos
#define nbtn cur.nbtn
#define rep_id cur.rep_id

static int bits(const u8 *r, int n, int pos, int size, int sgn)
{
    u32 v = 0;
    for (int i = 0; i < size; i++) {
        int b = pos + i;
        if (b / 8 >= n) return 0;
        if (r[b / 8] >> (b % 8) & 1) v |= 1u << i;
    }
    if (sgn && size < 32 && (v >> (size - 1) & 1)) v |= ~0u << size;   /* знак */
    return (int)v;
}

/* Разобрать описание отчёта HID. 1 — это джойстик или геймпад */
int pad_parse(const u8 *d, int len)
{
    int page = 0, lmin = 0, lmax = 0, rsize = 0, rcount = 0, id = 0, pos = 0;
    int usage[16], nu = 0, umin = -1, umax = -1, is_pad = 0, found_id = -1;
    memset(&fx, 0, sizeof fx); memset(&fy, 0, sizeof fy); memset(&fhat, 0, sizeof fhat);
    nbtn = 0;
    for (int i = 0; i < len; ) {
        u8 b = d[i];
        int sz = b & 3; if (sz == 3) sz = 4;
        int type = (b >> 2) & 3, tag = b >> 4;
        if (b == 0xFE) { i += 3 + (i + 1 < len ? d[i + 1] : 0); continue; }   /* длинный пункт — пропустить */
        u32 v = 0; int sv = 0;
        for (int k = 0; k < sz && i + 1 + k < len; k++) v |= (u32)d[i + 1 + k] << (8 * k);
        sv = sz == 1 ? (signed char)v : sz == 2 ? (short)v : (int)v;
        i += 1 + sz;
        if (type == 1) {                                /* общие */
            if (tag == 0) page = v & 0xFFFF;
            else if (tag == 1) lmin = sv;
            else if (tag == 2) lmax = lmin < 0 ? sv : (int)v;
            else if (tag == 7) rsize = v > 32 ? 32 : (int)v;            /* (фаззер) поле — не больше 32 бит */
            else if (tag == 8) { id = v & 0xFF; pos = 0; }
            else if (tag == 9) rcount = v > 256 ? 256 : (int)v;         /* и не больше 256 полей подряд */
        } else if (type == 2) {                         /* местные: какие "usage" у следующих полей */
            if (tag == 0 && nu < 16) usage[nu++] = v > 0xFFFF ? (int)(v & 0x7FFFFFFF) : (int)((u32)page << 16 | v);   /* 4 байта — уже со страницей */
            else if (tag == 1) umin = v & 0xFFFF;
            else if (tag == 2) umax = v & 0xFFFF;
        } else if (type == 0) {                         /* главные */
            if (tag == 10 && page == 1 && nu && ((usage[0] & 0xFFFF) == 4 || (usage[0] & 0xFFFF) == 5)) is_pad = 1;   /* Collection: Joystick / Game Pad */
            if (tag == 8) {                             /* Input: rcount полей по rsize бит */
                int constant = v & 1;
                for (int f = 0; f < rcount; f++) {
                    int u = -1;
                    if (nu) u = usage[f < nu ? f : nu - 1];
                    else if (umin >= 0) u = (int)((u32)page << 16) | (umin + f <= umax ? umin + f : umax);
                    if (!constant && u >= 0 && (found_id < 0 || found_id == id)) {
                        struct field nf = { pos + f * rsize, rsize, lmin, lmax, lmin < 0 };
                        int uu = u & 0xFFFF, up = u >> 16;
                        if (up == 1 && uu == 0x30 && !fx.size) { fx = nf; found_id = id; }
                        else if (up == 1 && uu == 0x31 && !fy.size) { fy = nf; found_id = id; }
                        else if (up == 1 && uu == 0x39 && !fhat.size) { fhat = nf; found_id = id; }
                        else if (up == 9 && rsize == 1 && nbtn < 12) { btn_pos[nbtn++] = nf.pos; found_id = id; }
                    }
                }
                pos += rcount * rsize;
                if (pos > 8 * 1024) pos = 8 * 1024;    /* отчёт длиннее 1 КБ не бывает */
            }
            nu = 0; umin = umax = -1;                   /* местные — только до главного пункта */
        }
    }
    rep_id = found_id > 0 ? found_id : 0;
    return is_pad && (fx.size || fhat.size || nbtn);
}

#undef fx
#undef fy
#undef fhat
#undef btn_pos
#undef nbtn
#undef rep_id

/* Разобранное описание отдать джойстику key (USB-слот, Bluetooth-пара).
   Ответ — номер джойстика 0 или 1: тот же, если он уже был, иначе свободный */
int pad_commit(int key)
{
    int s = P_key[0] == key ? 0 : P_key[1] == key ? 1 : P_key[0] < 0 ? 0 : P_key[1] < 0 ? 1 : 1;
    P[s] = cur;
    P_key[s] = key;
    return s;
}
/* XInput: описание не нужно, только слот */
int pad_slot(int key)
{
    int s = P_key[0] == key ? 0 : P_key[1] == key ? 1 : P_key[0] < 0 ? 0 : 1;
    P_key[s] = key;
    return s;
}

/* ---------- кнопки -> клавиши ---------- */
#define P_UP 1
#define P_DOWN 2
#define P_LEFT 4
#define P_RIGHT 8
#define P_OK 16
#define P_BACK 32
static const u16 pad_sc[2][6] = { { 0x148, 0x150, 0x14B, 0x14D, 0x1C, 0x01 },     /* стрелки, Enter, Esc */
                                  { 0x11, 0x1F, 0x1E, 0x20, 0x39, 0x0F } };       /* W S A D, пробел, Tab */
static int state[2], rep_bit[2];
static u32 rep_at[2];

static void sc(u16 s, int up)
{
    if (s & 0x100) kbd_scancode(0xE0);
    kbd_scancode((s & 0x7F) | (up ? 0x80 : 0));
}

static void set_state(int p, int ns)
{
    for (int b = 0; b < 6; b++) {
        int m = 1 << b;
        if ((ns ^ state[p]) & m) {
            sc(pad_sc[p][b], !(ns & m));
            if (ns & m && m <= P_RIGHT) { rep_bit[p] = m; rep_at[p] = timer_ticks() + 40; }   /* держат направление */
            else if (!(ns & m) && rep_bit[p] == m) rep_bit[p] = 0;
        }
    }
    state[p] = ns;
}

/* по таймеру (xhci.c): повтор, пока держат ручку */
void pad_tick(void)
{
    for (int p = 0; p < 2; p++)
        if (rep_bit[p] && (state[p] & rep_bit[p]) && (int)(timer_ticks() - rep_at[p]) >= 0) {
            int b = 0;
            while ((1 << b) != rep_bit[p]) b++;
            sc(pad_sc[p][b], 0);
            rep_at[p] = timer_ticks() + 12;
        }
}

static int axis_dir(const struct field *f, int v, int lo, int hi)
{
    int range = f->max - f->min;
    if (range <= 0) return 0;
    if (v < f->min + range / 4) return lo;
    if (v > f->max - range / 4) return hi;
    return 0;
}

/* отчёт джойстика p (0/1): xinput — геймпад XInput, иначе HID по разобранному описанию */
void pad_report(int p, int xinput, const u8 *r, int n)
{
    int ns = 0;
    p &= 1;
    const struct pdesc *D = &P[p];
    if (xinput) {
        if (n < 10 || r[0] != 0) return;                /* 0 — отчёт о кнопках */
        int b = r[2] | r[3] << 8;
        short lx = r[6] | r[7] << 8, ly = r[8] | r[9] << 8;
        if (b & 1 || ly > 16000) ns |= P_UP;
        if (b & 2 || ly < -16000) ns |= P_DOWN;
        if (b & 4 || lx < -16000) ns |= P_LEFT;
        if (b & 8 || lx > 16000) ns |= P_RIGHT;
        if (b & (1 << 12) || b & (1 << 4)) ns |= P_OK;      /* A, Start */
        if (b & (1 << 13) || b & (1 << 5)) ns |= P_BACK;    /* B, Back */
    } else {
        if (D->rep_id) { if (n < 1 || r[0] != D->rep_id) return; r++; n--; }
        if (D->fx.size) ns |= axis_dir(&D->fx, bits(r, n, D->fx.pos, D->fx.size, D->fx.sgn), P_LEFT, P_RIGHT);
        if (D->fy.size) ns |= axis_dir(&D->fy, bits(r, n, D->fy.pos, D->fy.size, D->fy.sgn), P_UP, P_DOWN);
        if (D->fhat.size) {                             /* крестик-"шляпка": 0 вверх, дальше по часовой */
            int h = bits(r, n, D->fhat.pos, D->fhat.size, 0) - D->fhat.min;
            static const u8 dirs[8] = { P_UP, P_UP | P_RIGHT, P_RIGHT, P_DOWN | P_RIGHT, P_DOWN, P_DOWN | P_LEFT, P_LEFT, P_UP | P_LEFT };
            if (h >= 0 && h < 8) ns |= dirs[h];
        }
        for (int i = 0; i < D->nbtn; i++)
            if (bits(r, n, D->btn_pos[i], 1, 0))
                ns |= (i == 1 || i == 3 || i == 6 || i == 8) ? P_BACK : P_OK;   /* 2-я, 4-я, Select — назад; остальные — "да" */
    }
    set_state(p, ns);
}
