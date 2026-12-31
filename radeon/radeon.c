/* ============================================================
   radeon.c — (4.7) видеокарты AMD (ATI) Radeon: X1000, HD 2000...8000,
   R5/R7/R9 до 2014 года — всё, что умеет драйвер radeon из Linux.

   Картинку при включении даёт сам компьютер. Здесь — подсветка экрана
   ноутбука и размер картинки (растягивает видеокарта, с правильными
   пропорциями). Как это сделать на каждой карте, знает её собственный
   BIOS: в нём лежат маленькие программы (таблицы ATOM), их выполняет
   atom.c. Порядок действий — по драйверу radeon (OpenBSD и Linux,
   лицензия MIT, Copyright Advanced Micro Devices, Red Hat).

   Второго монитора и ускорения тут пока нет. Не узнали карту или её
   состояние — ничего не трогаем.
   ============================================================ */
#include "shim.h"
#include "ObjectID.h"
#include "../igpu/igpu.h"
#include "ids.inc"

enum { R5 = 1, R6, DCE4, DCE8 };
static int fam, dev, bw, bh, cur_w, cur_h;           /* поколение, номер карты, картинка от загрузчика и сейчас */
static struct atom_context *atom;
static struct radeon_device rdev; static struct drm_device ddev = { &rdev };
static int lcd_enc = -1, lcd_link, lcd_con;          /* выход экрана ноутбука */

/* память для atom.c: берётся и отдаётся по порядку, как стопка */
static u32 heap[4096]; static u32 heap_n;
void *rd_alloc(u32 n)
{
    n = (n + 11) / 8 * 2;
    if (heap_n + n > ARRAY_SIZE(heap)) return 0;
    u32 *p = heap + heap_n; heap_n += n;
    memset(p, 0, n * 4);
    return p;
}
void rd_free(void *p) { if (p) heap_n = (u32 *)p - heap; }

int rd_known(int d) { for (unsigned i = 0; i < ARRAY_SIZE(ids); i++) if (ids[i] == d) return 1; return 0; }
static int fam_of(int d)
{
    int h = d >> 8;
    if (!rd_known(d)) return 0;
    if (h < 0x73 && h >= 0x71) return R5;
    if (h == 0x79) return R5;                        /* встроенные RS600, RS690, RS740 */
    if (h == 0x13 || (d >= 0x6640 && d < 0x6660) || (d >= 0x67A0 && d < 0x67C0) || (d >= 0x9830 && d < 0x9860)) return DCE8;
    if (h == 0x94 || h == 0x95 || (d >= 0x9610 && d < 0x9620) || (d >= 0x9710 && d < 0x9720)) return R6;
    return DCE4;
}
static const char *const fam_name[] = { "", "Radeon X1000", "Radeon HD 2000-4000", "Radeon HD 5000-8000", "Radeon R7/R9" };
const char *ig_family(int d) { int f = fam_of(d); return f ? fam_name[f] : 0; }

/* ---------- каналы ---------- */
#define NEW (fam >= DCE4)
static u32 off(int c) { static const u32 o[6] = { 0, 0xC00, 0x9800, 0xA400, 0xB000, 0xBC00 }; return NEW ? o[c] : (u32)c * 0x800; }
#define REG(old, nw) ((NEW ? (nw) : (old)) + off(c))
#define G_EN    REG(0x6100, 0x6800)
#define G_CTL   REG(0x6104, 0x6804)
#define G_PITCH REG(0x6120, 0x6818)                  /* шаг строки в точках */
#define G_XEND  REG(0x6134, 0x6834)
#define G_YEND  REG(0x6138, 0x6838)
#define D_H     (NEW ? (fam == DCE8 ? 0x6B0C : 0x6B04) + off(c) : 0x652C + off(c))
#define V_START REG(0x6580, 0x6D70)
#define V_SIZE  REG(0x6584, 0x6D74)
#define OV_LR   REG(0x6588, 0x6D78)
#define OV_TB   REG(0x658C, 0x6D7C)
#define C_CTL   REG(0x6080, 0x6E70)
#define C_HBL   REG(0x6004, 0x6E04)
#define C_VBL   REG(0x6024, 0x6E34)
#define C_FRAME REG(0x60A4, 0x6E98)
static u32 vga_ctl(int c) { static const u32 r[6] = { 0x330, 0x338, 0x3E0, 0x3E4, 0x3E8, 0x3EC }; return r[c]; }
static struct out { int on, w, h; u32 pitch, xe, ye, dh, vs, lr, tb; } O[6];
static int outs, resizable;

static int active(u32 v) { int a = v & 0x1FFF, b = v >> 16 & 0x1FFF; return a - b; }
static void find_outs(void)
{
    outs = 0; resizable = 1;
    int n = NEW ? 6 : 2;
    for (int c = 0; c < n; c++) {
        struct out *o = &O[c];
        memset(o, 0, sizeof(*o));
        u32 cc = RD(C_CTL);
        if (cc == 0xFFFFFFFFu || !(cc & 1) || !(RD(G_EN) & 1)) continue;
        o->w = active(RD(C_HBL)); o->h = active(RD(C_VBL));
        o->pitch = RD(G_PITCH); o->xe = RD(G_XEND); o->ye = RD(G_YEND); o->dh = RD(D_H); o->vs = RD(V_SIZE); o->lr = RD(OV_LR); o->tb = RD(OV_TB);
        o->on = 1; outs++;
        u32 g = RD(G_CTL);
        /* всё так, как мы думаем: 32 бита на точку, без "плиток", размер — наш, режим VGA выключен */
        if ((g & 3) != 2 || (g >> 8 & 7) || (g >> 20 & 7) > (fam == R5 ? 0u : 1u) || (RD(vga_ctl(c)) & 1) || o->pitch != (u32)bw || o->vs != ((u32)bw << 16 | bh) || RD(V_START)
            || o->w < bw || o->h < bh || o->w > 4096 || o->h > 4096) resizable = 0;
    }
    if (!outs || !atom) resizable = 0;
}

/* ---------- таблицы BIOS ---------- */
#define IDX(n) GetIndexIntoMasterTable(COMMAND, n)
static int has(int i) { return atom && atom_parse_cmd_header(atom, i, 0, 0); }
static int run(int i, const void *a, int n)          /* с запасом: таблица BIOS может обращаться и дальше своих параметров */
{
    static u32 ps[64];
    if (!has(i)) return 0;
    memset(ps, 0, sizeof(ps)); memcpy(ps, a, n);
    if (atom_execute_table(atom, i, (uint32_t *)ps, 64)) { ath_dbg("radeon: table %d failed", i); return 0; }
    return 1;
}
static void crtc_op(int i, int c, int v) { u32 a[8] = { c | v << 8 }; run(i, a, 4); }

static void fit(int w, int h, int W, int H, int *l, int *t)          /* поля слева и сверху, пропорции не меняются (RMX_ASPECT) */
{
    int a1 = h * W, a2 = H * w;
    *l = *t = 0;
    if (a1 > a2) *l = (W - a2 / h) / 2; else if (a2 > a1) *t = (H - a1 / w) / 2;
    if (*l < 2) *l = 0;
    if (*t < 2) *t = 0;
}
static void set_out(int c, int w, int h)
{
    struct out *o = &O[c];
    int back = w == bw && h == bh, l, t, scale;
    u32 a[8] = { 0 };
    SET_CRTC_OVERSCAN_PS_ALLOCATION *ov = (void *)a;
    if (back) {
        ov->usOverscanLeft = o->lr >> 16; ov->usOverscanRight = o->lr & 0xFFFF; ov->usOverscanTop = o->tb >> 16; ov->usOverscanBottom = o->tb & 0xFFFF;
        scale = w != o->w || h != o->h;
    } else {
        fit(w, h, o->w, o->h, &l, &t);
        ov->usOverscanLeft = ov->usOverscanRight = l; ov->usOverscanTop = ov->usOverscanBottom = t;
        scale = w != o->w || h != o->h;
    }
    ov->ucCRTC = c;
    WR(G_XEND, back ? o->xe : (u32)w); WR(G_YEND, back ? o->ye : (u32)h);
    WR(G_PITCH, back ? o->pitch : (u32)w);
    WR(D_H, back ? o->dh : (u32)h);
    WR(V_SIZE, (u32)w << 16 | h);
    run(IDX(SetCRTC_OverScan), a, sizeof(*ov));
    memset(a, 0, sizeof(a));
    a[0] = c | (scale ? ATOM_SCALER_EXPANSION : ATOM_SCALER_DISABLE) << 8;
    run(IDX(EnableScaler), a, 4);
}
int ig_native(void) { for (int c = 0; c < 6; c++) if (O[c].on) return O[c].w << 16 | O[c].h; return 0; }
int ig_can(int w, int h)
{
    if (!resizable) return 0;
    if (w == bw && h == bh) return 1;
    if (w < 640 || h < 480 || (w & 63) || !has(IDX(EnableScaler)) || !has(IDX(SetCRTC_OverScan)) || !has(IDX(BlankCRTC))) return 0;
    for (int c = 0; c < 6; c++) if (O[c].on && (w > O[c].w || h > O[c].h)) return 0;
    return (u32)w * h <= (u32)bw * bh;
}
int ig_size(int w, int h)
{
    if (!w) { w = bw; h = bh; }
    if (!ig_can(w, h)) return 0;
    if (w == cur_w && h == cur_h) return 1;
    for (int c = 0; c < 6; c++) {
        if (!O[c].on) continue;
        u32 vc = 0;
        if (fam == DCE8) { vc = RD(vga_ctl(c)); WR(vga_ctl(c), vc | 1); }
        crtc_op(IDX(BlankCRTC), c, ATOM_BLANKING);
        if (fam == DCE8) WR(vga_ctl(c), vc);
        crtc_op(IDX(UpdateCRTC_DoubleBufferRegisters), c, 1);
        set_out(c, w, h);
        crtc_op(IDX(UpdateCRTC_DoubleBufferRegisters), c, 0);
        if (fam == DCE8) WR(vga_ctl(c), vc | 1);
        crtc_op(IDX(BlankCRTC), c, ATOM_BLANKING_OFF);
        if (fam == DCE8) WR(vga_ctl(c), vc);
    }
    cur_w = w; cur_h = h;
    return 1;
}

/* ---------- подсветка ---------- */
#define SCRATCH2 (fam >= R6 ? 0x172C : 0x18)
static int bl_ok;
static u32 le16(const u8 *p) { return p[0] | p[1] << 8; }
static void find_lcd(void)                           /* к какому выходу подключён экран ноутбука */
{
    u16 size, at, fw; u8 fr, cr;
    const u8 *b = atom->bios;
    if (!atom_parse_data_header(atom, GetIndexIntoMasterTable(DATA, FirmwareInfo), &size, &fr, &cr, &fw)) return;
    ATOM_FIRMWARE_INFO *fi = (void *)(b + fw);
    if (!fi->usFirmwareCapability.sbfAccess.GPUControlsBL) return;       /* яркостью управляет не видеокарта */
    if (atom_parse_data_header(atom, GetIndexIntoMasterTable(DATA, Object_Header), &size, &fr, &cr, &at) && cr >= 2) {
        ATOM_OBJECT_HEADER *oh = (void *)(b + at);
        const u8 *p = b + at + oh->usDisplayPathTableOffset;
        int n = p[0]; p += 4;                        /* сколько путей, версия, запас */
        for (int i = 0; i < n && p < b + 0x10000; i++) {
            int len = le16(p + 2);
            if (len < 8 || len > 64) break;
            if (le16(p) & ATOM_DEVICE_LCD_SUPPORT) for (int k = 8; k + 1 < len; k += 2) {
                int id = le16(p + k);
                if ((id & OBJECT_TYPE_MASK) >> 12 != GRAPH_OBJECT_TYPE_ENCODER || lcd_enc >= 0) continue;
                lcd_enc = id & OBJECT_ID_MASK; lcd_link = (id & ENUM_ID_MASK) >> 8 == 2; lcd_con = le16(p + 4) & OBJECT_ID_MASK;
            }
            p += len;
        }
    } else if (fam == R5 && has(IDX(LCD1OutputControl))) lcd_enc = ENCODER_OBJECT_ID_INTERNAL_LVTM1;
    switch (lcd_enc) {
    case ENCODER_OBJECT_ID_INTERNAL_LVDS: case ENCODER_OBJECT_ID_INTERNAL_LVTM1: bl_ok = has(IDX(LCD1OutputControl)); break;
    case ENCODER_OBJECT_ID_INTERNAL_UNIPHY: case ENCODER_OBJECT_ID_INTERNAL_UNIPHY1: case ENCODER_OBJECT_ID_INTERNAL_UNIPHY2: case ENCODER_OBJECT_ID_INTERNAL_UNIPHY3: bl_ok = has(IDX(UNIPHYTransmitterControl)); break;
    case ENCODER_OBJECT_ID_INTERNAL_KLDSCP_LVTMA: bl_ok = has(IDX(LVTMATransmitterControl)); break;
    }
    /* RS600...RS880 и старше: нет ни одного включённого экрана — нечем и управлять */
    if (!outs) bl_ok = 0;
}
static int lcd_op(int act)
{
    u32 a[8] = { 0 }; u8 *p = (u8 *)a, fr, cr;
    if (lcd_enc == ENCODER_OBJECT_ID_INTERNAL_LVDS || lcd_enc == ENCODER_OBJECT_ID_INTERNAL_LVTM1) { p[0] = act; return run(IDX(LCD1OutputControl), a, 4); }
    int i = lcd_enc == ENCODER_OBJECT_ID_INTERNAL_KLDSCP_LVTMA ? IDX(LVTMATransmitterControl) : IDX(UNIPHYTransmitterControl);
    int tx = lcd_enc == ENCODER_OBJECT_ID_INTERNAL_UNIPHY1 ? 1 : lcd_enc == ENCODER_OBJECT_ID_INTERNAL_UNIPHY2 ? 2 : lcd_enc == ENCODER_OBJECT_ID_INTERNAL_UNIPHY3 ? 3 : 0;
    int dig = NEW ? tx * 2 + lcd_link : lcd_link;    /* как выбирает radeon_atom_pick_dig_encoder */
    if (!atom_parse_cmd_header(atom, i, &fr, &cr) || fr != 1) return 0;
    if (cr == 1) {
        DIG_TRANSMITTER_CONTROL_PARAMETERS *v = (void *)a;
        v->ucAction = act; v->ucConfig = (dig ? ATOM_TRANSMITTER_CONFIG_DIG2_ENCODER : ATOM_TRANSMITTER_CONFIG_DIG1_ENCODER) | (lcd_link ? ATOM_TRANSMITTER_CONFIG_LINKB : ATOM_TRANSMITTER_CONFIG_LINKA);
    } else if (cr == 2) {
        DIG_TRANSMITTER_CONTROL_PARAMETERS_V2 *v = (void *)a;
        v->ucAction = act; v->acConfig.ucEncoderSel = dig & 1; v->acConfig.ucLinkSel = lcd_link; v->acConfig.ucTransmitterSel = tx;
    } else if (cr == 3) {
        DIG_TRANSMITTER_CONTROL_PARAMETERS_V3 *v = (void *)a;
        v->ucAction = act; v->ucLaneNum = 4; v->acConfig.ucEncoderSel = dig & 1; v->acConfig.ucLinkSel = lcd_link; v->acConfig.ucTransmitterSel = tx;
    } else if (cr == 4) {
        DIG_TRANSMITTER_CONTROL_PARAMETERS_V4 *v = (void *)a;
        v->ucAction = act; v->ucLaneNum = 4; v->acConfig.ucEncoderSel = dig & 1; v->acConfig.ucLinkSel = lcd_link; v->acConfig.ucTransmitterSel = tx;
    } else if (cr == 5) {
        DIG_TRANSMITTER_CONTROL_PARAMETERS_V1_5 *v = (void *)a;
        v->ucAction = act; v->ucLaneNum = 4; v->ucPhyId = tx * 2 + lcd_link; v->ucConnObjId = lcd_con; v->ucDigEncoderSel = 1 << dig;
    } else return 0;
    return run(i, a, sizeof(a));
}
static int level(void) { return RD(SCRATCH2) >> 8 & 0xFF; }
int ig_light(int pct)
{
    if (!bl_ok) return 0;
    if (pct < 5) pct = 5;
    if (pct > 100) pct = 100;
    WR(SCRATCH2, (RD(SCRATCH2) & ~0xFF00u) | (u32)(pct * 255 / 100) << 8);
    return lcd_op(ATOM_LCD_BL_BRIGHTNESS_CONTROL) && lcd_op(ATOM_LCD_BLON);
}
int ig_light_get(void) { return !bl_ok ? -1 : level() ? (level() * 100 + 127) / 255 : 100; }
int ig_panel(int on) { return bl_ok ? lcd_op(on ? ATOM_LCD_BLON : ATOM_LCD_BLOFF) : 0; }
int ig_monitor(void) { return -1; }
int ig_clone(int on) { (void)on; return 0; }
int ig_cloned(void) { return 0; }

/* ---------- начало ---------- */
static u32 c_rd(struct card_info *c, u32 r) { (void)c; r *= 4; if (r < 0x20000) return RD(r); WR(0, r); return RD(4); }      /* дальние регистры — через окно MM_INDEX/MM_DATA */
static void c_wr(struct card_info *c, u32 r, u32 v) { (void)c; r *= 4; if (r < 0x20000) WR(r, v); else { WR(0, r); WR(4, v); } }
static u32 no_rd(struct card_info *c, u32 r) { (void)c; ath_dbg("radeon: memory register %x is not supported", r); return 0; }
static void no_wr(struct card_info *c, u32 r, u32 v) { (void)c; (void)v; ath_dbg("radeon: memory register %x is not supported", r); }
static struct card_info card = { &ddev, c_wr, c_rd, c_wr, c_rd, no_wr, no_rd, no_wr, no_rd };
/* BIOS карты: из тени 0xC0000 или из таблицы ACPI VFCT (UEFI); наш ли он — номер карты внутри */
static int bios_ok(const u8 *b, u32 n)
{
    if (n < 0x4000 || b[0] != 0x55 || b[1] != 0xAA) return 0;
    u32 p = le16(b + 0x18), a = le16(b + 0x48);
    if (p + 0x18 > n || a + 0x24 > n || memcmp(b + p, "PCIR", 4) || memcmp(b + a + 4, "ATOM", 4) || b[p + 0x14]) return 0;
    return le16(b + p + 4) == 0x1002;
}
int rd_start(int d, int w, int h, const u8 *(*find)(int i, u32 *n), u8 *buf, u32 max)
{
    if (!(fam = fam_of(d))) return 0;
    dev = d; bw = cur_w = w; bh = cur_h = h; bl_ok = 0; lcd_enc = -1; atom = 0; heap_n = 0;
    rdev.family = d >= 0x7140 && d < 0x7160 ? CHIP_RV515 : fam == R5 ? 0 : CHIP_R600;
    u32 n = 0; const u8 *b = 0;
    for (int i = 0; i < 4; i++) { b = find(i, &n); if (b && bios_ok(b, n)) break; b = 0; }
    if (b && RD(SCRATCH2) != 0xFFFFFFFFu) {
        memset(buf, 0, max); memcpy(buf, b, n > max - 0x100 ? max - 0x100 : n);
        atom = atom_parse(&card, buf);
    } else ath_dbg("radeon: the card's BIOS is not found");
    find_outs();
    if (atom) find_lcd();
    return 1;
}
void ig_info(void)
{
    kprintf("AMD %s, %04x\n", fam_name[fam], dev);
    int s = ig_native();
    if (s) kprintf("Screen: %dx%d, picture %dx%d%s\n", s >> 16, s & 0xFFFF, cur_w, cur_h, resizable ? "" : " (the size can not be changed)");
    else kprintf("Screen: not recognized, nothing is changed\n");
    int l = ig_light_get();
    if (l >= 0) kprintf("Backlight: %d%%\n", l); else kprintf("Backlight: not here\n");
    kprintf("Second monitor: this driver can not do it on this graphics yet\n");
}
