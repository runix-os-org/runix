/* crl.c — список отозванных сертификатов (OneCRL от Mozilla, JSON). Работает в коробке.
   Нужны пары "issuerName" и "serialNumber" (base64). Ответ: записи
   [длина имени, 2 байта][длина номера, 1 байт][имя][номер]; last — сколько записей было на странице. */
#include "runix.h"
#include "box/box.h"

static int un64(const char *s, const char *e, u8 *o, int max)
{
    int k = 0, nb = 0;
    u32 v = 0;
    for (; s < e && *s != '"'; s++) {
        int c = (u8)*s, d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 71 : c >= '0' && c <= '9' ? c + 4 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) continue;
        v = v << 6 | d; nb += 6;
        if (nb >= 8) { nb -= 8; if (k >= max) return 0; o[k++] = (u8)(v >> nb); }
    }
    return k;
}
static const char *val(const char *p, const char *e, const char *key)   /* "ключ":" — начало значения внутри одной записи {...} */
{
    int l = strlen(key);
    for (; p + l < e; p++) if (!memcmp(p, key, l)) return p + l;
    return 0;
}
int crl_parse(const char *js, int n, u8 *out, int max, u32 *last)
{
    const char *p = js, *e = js + n;
    int o = 0;
    *last = 0;
    p = val(p, e, "\"data\":[");
    while (p && p < e) {
        while (p < e && *p != '{') p++;
        const char *z = p;
        while (z < e && *z != '}') z++;                 /* запись плоская: вложенных скобок в этих полях нет */
        if (z >= e) break;
        (*last)++;
        const char *a = val(p, z, "\"issuerName\":\""), *b = val(p, z, "\"serialNumber\":\"");
        if (a && b && o + 3 + 512 + 64 < max) {
            int il = un64(a, z, out + o + 3, 512), sl = il ? un64(b, z, out + o + 3 + il, 64) : 0;
            if (il && sl) { out[o] = il >> 8; out[o + 1] = il; out[o + 2] = sl; o += 3 + il + sl; }
        }
        p = z + 1;
    }
    return o;
}
