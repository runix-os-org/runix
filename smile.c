/* ============================================================
   smile.c — смайлики (4.7, модуль). В тексте смайлик — два знака
   ":)", а Блокнот, Читалка и Чат рисуют вместо них лицо. В письмо
   уходит настоящий знак Юникода, из письма приходит обратно ":)".
   Win+. — выбрать мышью: знаки попадут туда, где мигает курсор.
   ============================================================ */
#include "runix.h"
#include "smiles.inc"

void desk_render(void);

/* в тексте t (длина n) с места i начинается смайлик? номер или -1. Только отдельно стоящий: в http:/ и 1988) его нет */
int smile_at(const char *t, int i, int n)
{
    if (i + 1 >= n || (i && t[i - 1] != ' ' && t[i - 1] != '\n' && t[i - 1] != '\t')) return -1;
    char e = i + 2 < n ? t[i + 2] : ' ';
    if (e && e != ' ' && e != '\n' && e != '\r' && e != '.' && e != ',' && e != '!' && e != '?') return -1;
    for (int k = 0; k < SMILES; k++) if (t[i] == smiles[k].s[0] && t[i + 1] == smiles[k].s[1]) return k;
    return -1;
}
void smile_draw(int x, int y, int k, int z)       /* лицо 9x9, каждая точка — z x z */
{
    int kind = smiles[k].kind;
    u16 skin = kind == 5 ? rgb_color(230, 40, 70) : kind == 4 ? rgb_color(240, 100, 70) : rgb_color(255, 204, 40), ink = rgb_color(70, 45, 20), red = rgb_color(225, 40, 70);
    for (int j = 0; j < 9; j++)
        for (int i = 0; i < 9; i++) {
            int b = 0x100 >> i;
            if (smiles[k].px[j] & b) gfx_rect(x + i * z, y + j * z, z, z, ink);
            else if (smile_face[kind == 5][j] & b) gfx_rect(x + i * z, y + j * z, z, z, skin);
        }
    if (kind == 1) gfx_rect(x + 4 * z, y + 6 * z, 2 * z, 2 * z, red);
    if (kind == 2) { gfx_rect(x + 4 * z, y + 5 * z, 2 * z, z, red); gfx_rect(x + 5 * z, y + 6 * z, z, z, red); gfx_rect(x + 4 * z, y + 7 * z, 2 * z, z, red); }
    if (kind == 3) gfx_rect(x + 2 * z, y + 4 * z, z, 3 * z, rgb_color(60, 150, 255));
}
u32 smile_cp(int k) { return smiles[k].cp; }
const char *smile_of(u32 cp)                       /* знак Юникода -> ":)"; не смайлик — 0 */
{
    for (int k = 0; k < SMILES; k++) if (smiles[k].cp == cp) return smiles[k].s;
    if (cp == 0x1F602 || cp == 0x1F923 || cp == 0x1F605) return "XD";
    if (cp == 0x1F600 || cp == 0x1F601 || cp == 0x1F604) return ":D";
    if (cp == 0x1F62D || cp == 0x1F625) return ";(";
    if (cp == 0x1F60D || cp == 0x1F970 || (cp >= 0x1F493 && cp <= 0x1F49F)) return "<3";
    if (cp == 0x1F621) return ":@";
    if (cp == 0x263A || cp == 0x1F643) return ":)";
    return 0;
}

#define CELL 34
#define PER 7
void smile_pick(void)
{
    int px, py, pb, was = 1, sel = -1, w = PER * CELL + 12, h = (SMILES + PER - 1) / PER * CELL + 26, x = (WORK_W - w) / 2, y = (TASKBAR_Y - h) / 2;
    while (key_ready()) getkey();
    for (;;) {
        mouse_get(&px, &py, &pb);
        int ov = px >= x + 6 && py >= y + 20 && px < x + 6 + PER * CELL ? (py - y - 20) / CELL * PER + (px - x - 6) / CELL : -1;
        if (ov >= 0 && ov < SMILES) sel = ov;
        desk_render();
        gfx_card(x, y, w, h, T("Smileys"));
        for (int k = 0; k < SMILES; k++) {
            int cx = x + 6 + k % PER * CELL, cy = y + 20 + k / PER * CELL;
            if (k == sel) gfx_round(cx, cy, CELL - 2, CELL - 2, 5, rgb_color(205, 222, 250));
            smile_draw(cx + 3, cy + 3, k, 3);
        }
        gfx_present(px, py);
        for (;;) {
            int k = key_ready() ? getkey() : 0, ox = px, oy = py;
            mouse_get(&px, &py, &pb);
            if (k == KEY_ESC) goto out;
            if (k == KEY_RIGHT || k == KEY_LEFT) { sel = sel < 0 ? 0 : (sel + (k == KEY_RIGHT ? 1 : SMILES - 1)) % SMILES; break; }
            if (k == KEY_DOWN || k == KEY_UP) { sel = sel < 0 ? 0 : (sel + PER) % SMILES; break; }
            if (k == '\n' && sel >= 0) goto put;
            if ((pb & 1) && !was) {
                do { mouse_get(&px, &py, &pb); sleep_ms(10); } while (pb & 3);
                if (px >= x + 6 && py >= y + 20 && px < x + 6 + PER * CELL && (sel = (py - y - 20) / CELL * PER + (px - x - 6) / CELL) < SMILES) goto put;
                goto out;
            }
            was = pb & 1;
            if (px != ox || py != oy) break;
            sleep_ms(10);
        }
    }
put:
    kbd_inject(' '); kbd_inject(smiles[sel].s[0]); kbd_inject(smiles[sel].s[1]); kbd_inject(' ');
out:
    desk_redraw();
}
