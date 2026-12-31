/* testbios.h — (4.7) поддельный BIOS видеокарты для проверок (../lan/simrad и сборка RADEON_TEST): те таблицы ATOM,
   которые зовёт radeon.c, на настоящем языке таблиц. ver — версия UNIPHYTransmitterControl, enc — выход экрана ноутбука. */
#define TB_FWCAP 80
#define TB_BLANK 34
#define TB_LOCK 44
#define TB_OVER 40
#define TB_SCAL 33
#define TB_LCD 23
#define TB_UNI 76
static u8 *tb_b; static int tb_p;
static void tb8(int v) { tb_b[tb_p++] = v; }
static void tb16(int v) { tb8(v); tb8(v >> 8); }
static void tb_move(int reg, int dst8, int src, int ps)          /* регистр (или его байт dst8) = параметр ps (слово, байт) */
{ tb8(1); tb8(1 | src << 3 | (dst8 & 3) << 6); tb16(reg / 4); tb8(ps); }
static void tb_imm(int reg, u32 v) { tb8(1); tb8(5); tb16(reg / 4); tb16(v); tb16(v >> 16); }
static int tb_if(int src, int v) { tb8(61); tb8(5 | 4 << 3 | (src - 4) << 6); tb8(0); tb8(v); tb8(73); tb_p += 2; return tb_p - 2; }      /* байт src - 4 нулевого параметра == v? нет — прыжок */
static void tb_fi(int at, int start) { int t = tb_p - start; tb_b[at] = t; tb_b[at + 1] = t >> 8; }
static int tb_begin(int cmd, int idx, int ver) { tb_p = (tb_p + 3) & ~3; int s = tb_p; tb_b[cmd + 4 + idx * 2] = s; tb_b[cmd + 5 + idx * 2] = s >> 8; tb_p += 2; tb8(1); tb8(ver); tb8(0); tb8(16); return s; }
static void tb_end(int s) { tb8(91); int n = tb_p - s; tb_b[s] = n; tb_b[s + 1] = n >> 8; }
#define TB_PWM 0x7F00                                 /* сюда "яркость" и включение: таких регистров у экрана нет */
static int make_bios(u8 *b, int neu, int r6, int ver, int enc, int bl)
{
    static const int o5[2] = { 0, 0x800 }, o4[6] = { 0, 0xC00, 0x9800, 0xA400, 0xB000, 0xBC00 };
    memset(b, 0, 0x8000); tb_b = b;
    b[0] = 0x55; b[1] = 0xAA; b[2] = 0x40; memcpy(b + 0x30, " 761295520", 10);
    b[0x18] = 0x80; memcpy(b + 0x80, "PCIR\x02\x10", 6); b[0x48] = 0x00; b[0x49] = 0x01;
    memcpy(b + 0x104, "ATOM", 4);
    const int cmd = 0x200, data = 0x400;
    b[0x100 + 0x10] = 0xC0; b[0x100 + 0x1E] = cmd & 0xFF; b[0x100 + 0x1F] = cmd >> 8; b[0x100 + 0x20] = data & 0xFF; b[0x100 + 0x21] = data >> 8;
    memcpy(b + 0xC0, "TEST", 5);
    /* данные: прошивка, выходы, косвенный доступ */
    b[data + 4 + 4 * 2] = 0x00; b[data + 5 + 4 * 2] = 0x05;               /* FirmwareInfo -> 0x500 */
    b[0x500] = 0x60; b[0x502] = 1; b[0x503] = 1; b[0x500 + TB_FWCAP] = bl ? 0x21 : 1;
    b[data + 4 + 22 * 2] = 0x00; b[data + 5 + 22 * 2] = 0x06;             /* Object_Header -> 0x600 */
    b[0x600] = 0x80; b[0x602] = 1; b[0x603] = 3; b[0x604] = 0x0A; b[0x600 + 14] = 0x20;
    tb_p = 0x620; tb8(2); tb8(1); tb16(0);
    tb16(0x0008); tb16(10); tb16(0x310C); tb16(0x1100); tb16(0x2120);     /* монитор */
    tb16(0x0002); tb16(10); tb16(0x310E); tb16(0x1100); tb16(0x2000 | enc);
    b[data + 4 + 23 * 2] = 0x00; b[data + 5 + 23 * 2] = 0x07; b[0x700] = 4;        /* IndirectIOAccess: пусто */
    tb_p = 0x800;
    static const int idx[4] = { TB_BLANK, TB_LOCK, TB_OVER, TB_SCAL };
    for (int t = 0; t < 4; t++) {
        int s = tb_begin(cmd, idx[t], 1);
        for (int c = 0; c < (neu ? 6 : 2); c++) {
            int o = neu ? o4[c] : o5[c], at;
            if (t == 2) {                                                 /* канал — в третьем слове */
                tb8(61); tb8(5 | 4 << 3); tb8(2); tb8(c); tb8(73); at = tb_p; tb_p += 2;
                tb_move((neu ? 0x6D78 : 0x6588) + o, 0, 0, 0); tb_move((neu ? 0x6D7C : 0x658C) + o, 0, 0, 1);
            } else {
                at = tb_if(4, c);
                tb_move((t == 0 ? (neu ? 0x6E74 : 0x6084) : t == 1 ? (neu ? 0x6ED4 : 0x60E8) : (neu ? 0x6D64 : 0x6590)) + o, 0, 5, 0);
            }
            tb8(91); tb_fi(at, s);
        }
        tb_end(s);
    }
    for (int t = 0; t < 2; t++) {                                         /* подсветка: действие в байте 0 или 3 */
        int s = tb_begin(cmd, t ? TB_UNI : TB_LCD, t ? ver : 1), by = t ? 7 : 4, at;
        at = tb_if(by, 4); tb8(1); tb8(0 | 5 << 3); tb16(TB_PWM / 4); tb16((r6 ? 0x172C : 0x18) / 4); tb8(91); tb_fi(at, s);
        at = tb_if(by, 3); tb_imm(TB_PWM + 4, 1); tb8(91); tb_fi(at, s);
        at = tb_if(by, 2); tb_imm(TB_PWM + 4, 0); tb8(91); tb_fi(at, s);
        tb_end(s);
    }
    return 0x8000;
}
