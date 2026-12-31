/* ============================================================
   mime.c — письмо: заголовки, части (multipart), base64,
   quoted-printable, HTML -> текст. Работает в коробке (box.c):
   письма пишут чужие люди, и ошибка в разборе не должна доставаться
   ядру. Вход raw — письмо целиком; вложения раскодируем на месте
   (они короче, чем были), в ответе — где они лежат. Текст — UTF-8.
   ============================================================ */
#include "runix.h"
#include "box/box.h"

static char *txt;
static int tn, tmax;
static struct mime_res *R;
static char hd[2048];                           /* один заголовок, склеенный из строк */
static u8 dtmp[1024];

static void put(int c) { if (tn < tmax) txt[tn++] = (char)c; }
static void puts_(const char *s) { while (*s) put(*s++); }
static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int starts(const char *s, const char *e, const char *key)   /* без разницы больших и маленьких букв */
{
    for (; *key; s++, key++) if (s >= e || low((u8)*s) != *key) return 0;
    return 1;
}
static int b64v(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
}
static int b64(const char *s, int n, u8 *out, int max)   /* можно на месте: out не обгоняет s */
{
    int k = 0, nb = 0;
    u32 v = 0;
    for (int i = 0; i < n && k < max; i++) {
        int d = b64v((u8)s[i]);
        if (d < 0) continue;
        v = v << 6 | d; nb += 6;
        if (nb >= 8) { nb -= 8; out[k++] = (u8)(v >> nb); }
    }
    return k;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : low(c) >= 'a' && low(c) <= 'f' ? low(c) - 'a' + 10 : -1; }
static int qp(const char *s, int n, u8 *out, int max, int head)
{
    int k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (s[i] == '=' && i + 2 < n && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0) { out[k++] = (u8)(hexv(s[i + 1]) * 16 + hexv(s[i + 2])); i += 2; }
        else if (s[i] == '=' && !head && i + 1 < n && s[i + 1] == '\n') i++;
        else if (s[i] == '=' && !head && i + 2 < n && s[i + 1] == '\r' && s[i + 2] == '\n') i += 2;
        else out[k++] = head && s[i] == '_' ? ' ' : (u8)s[i];
    }
    return k;
}

/* ---------- кодировки: всё — в UTF-8 ---------- */
enum { CS_UTF8, CS_1251, CS_KOI8, CS_LATIN };
static int cs_of(const char *s, const char *e)
{
    if (starts(s, e, "windows-1251") || starts(s, e, "cp1251")) return CS_1251;
    if (starts(s, e, "koi8")) return CS_KOI8;
    if (starts(s, e, "iso-8859-1") || starts(s, e, "windows-1252")) return CS_LATIN;
    return CS_UTF8;
}
static int to_cp(int c, int cs)
{
    static const u8 koi[32] = { 0x4E,0x30,0x31,0x46,0x34,0x35,0x44,0x33,0x45,0x38,0x39,0x3A,0x3B,0x3C,0x3D,0x3E,0x3F,0x4F,0x40,0x41,0x42,0x43,0x36,0x32,0x4C,0x4B,0x37,0x48,0x4D,0x49,0x47,0x4A };
    if (c < 128 || cs == CS_LATIN) return c;
    if (cs == CS_1251) {
        if (c >= 0xC0) return 0x410 + c - 0xC0;
        return c == 0xA8 ? 0x401 : c == 0xB8 ? 0x451 : c == 0xB2 ? 0x406 : c == 0xB3 ? 0x456 : c == 0xAF ? 0x407 : c == 0xBF ? 0x457 : c == 0xAA ? 0x404 : c == 0xBA ? 0x454 :
               c == 0xAB || c == 0xBB || c == 0x93 || c == 0x94 ? '"' : c == 0x96 || c == 0x97 ? '-' : c == 0xB9 ? 0x2116 : c == 0xA0 ? ' ' : '?';
    }
    if (c >= 0xC0) return 0x400 + koi[c & 31] - (c >= 0xE0 ? 0x20 : 0);
    return c == 0xA3 ? 0x451 : c == 0xB3 ? 0x401 : '?';
}
static int utf(int cp, char *o)
{
    if (cp < 128) { o[0] = cp; return 1; }
    if (cp < 0x800) { o[0] = 0xC0 | cp >> 6; o[1] = 0x80 | (cp & 63); return 2; }
    if (cp < 0x10000) { o[0] = 0xE0 | cp >> 12; o[1] = 0x80 | (cp >> 6 & 63); o[2] = 0x80 | (cp & 63); return 3; }
    o[0] = '?'; return 1;
}
static void put_cs(int c, int cs) { char u[4]; if (cs == CS_UTF8) { put(c); return; } int n = utf(to_cp(c, cs), u); for (int i = 0; i < n; i++) put(u[i]); }

/* ---------- заголовки ---------- */
static void words(const char *s, const char *e, char *out, int max)   /* "=?koi8-r?B?...?=" — по-человечески */
{
    int k = 0;
    while (s < e && k < max - 5) {
        if (s + 1 < e && s[0] == '=' && s[1] == '?') {
            const char *a = s + 2, *b = a;
            while (b < e && *b != '?') b++;
            if (b + 2 < e && b[2] == '?') {
                const char *d = b + 3, *z = d;
                while (z + 1 < e && !(z[0] == '?' && z[1] == '=')) z++;
                if (z + 1 < e) {
                    int cs = cs_of(a, b), n = low((u8)b[1]) == 'b' ? b64(d, z - d, dtmp, sizeof(dtmp)) : qp(d, z - d, dtmp, sizeof(dtmp), 1);
                    for (int i = 0; i < n && k < max - 5; i++) { if (cs == CS_UTF8) out[k++] = (char)dtmp[i]; else k += utf(to_cp(dtmp[i], cs), out + k); }
                    s = z + 2;
                    const char *q = s;
                    while (q < e && *q == ' ') q++;
                    if (q + 1 < e && q[0] == '=' && q[1] == '?') s = q;   /* пробел между двумя кусками — лишний */
                    continue;
                }
            }
        }
        out[k++] = *s++;
    }
    out[k] = 0;
}
/* параметр заголовка: boundary="...", name=...; ищем в [s, e) */
static int param(const char *s, const char *e, const char *key, char *out, int max)
{
    int kl = strlen(key), k = 0;
    for (; s + kl < e; s++) {
        if (*s != ';') continue;
        const char *p = s + 1;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (!starts(p, e, key)) continue;
        p += kl;
        int star = p < e && *p == '*';                  /* filename*=UTF-8''%D0%... */
        while (p < e && *p != '=' && *p != ';') p++;
        if (p >= e || *p != '=') continue;
        p++;
        int q = p < e && *p == '"';
        if (q) p++;
        if (star) { const char *z = p; int n = 0; while (z < e && n < 2 && *z != ';') if (*z++ == '\'') n++; if (n == 2) p = z; }
        for (; p < e && (q ? *p != '"' : *p != ';' && *p != ' ') && k < max - 1; p++) {
            if (star && *p == '%' && p + 2 < e && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) { out[k++] = (char)(hexv(p[1]) * 16 + hexv(p[2])); p += 2; }
            else out[k++] = *p;
        }
        out[k] = 0;
        return k;
    }
    out[0] = 0;
    return 0;
}
struct part { int multi, html, text, att, enc, cs; char bnd[80], name[64]; };

/* Прочитать заголовки с p; вернуть начало тела */
static char *headers(char *p, char *e, struct part *h, int top)
{
    memset(h, 0, sizeof(*h));
    h->text = 1;
    while (p < e) {
        if (*p == '\n') return p + 1;
        if (*p == '\r' && p + 1 < e && p[1] == '\n') return p + 2;
        int n = 0;
        for (;;) {                                      /* строка и её продолжения (начинаются с пробела) */
            while (p < e && *p != '\n') { if (*p != '\r' && n < (int)sizeof(hd) - 2) hd[n++] = *p == '\t' ? ' ' : *p; p++; }
            if (p < e) p++;
            if (p < e && (*p == ' ' || *p == '\t')) { while (p < e && (*p == ' ' || *p == '\t')) p++; if (n < (int)sizeof(hd) - 2) hd[n++] = ' '; continue; }
            break;
        }
        const char *z = hd + n, *v = hd;
        while (v < z && *v != ':') v++;
        if (v >= z) continue;
        v++;
        while (v < z && *v == ' ') v++;
        if (top && starts(hd, z, "from:")) words(v, z, R->from, sizeof(R->from));
        else if (top && starts(hd, z, "to:")) words(v, z, R->to, sizeof(R->to));
        else if (top && starts(hd, z, "subject:")) words(v, z, R->subject, sizeof(R->subject));
        else if (top && starts(hd, z, "date:")) words(v, z, R->date, sizeof(R->date));
        else if (starts(hd, z, "content-transfer-encoding:")) h->enc = starts(v, z, "base64") ? 1 : starts(v, z, "quoted-printable") ? 2 : 0;
        else if (starts(hd, z, "content-type:")) {
            h->multi = starts(v, z, "multipart/");
            h->html = starts(v, z, "text/html");
            h->text = starts(v, z, "text/");
            char cs[32], raw[160];
            param(v, z, "boundary", h->bnd, sizeof(h->bnd));
            if (param(v, z, "charset", cs, sizeof(cs))) h->cs = cs_of(cs, cs + strlen(cs));
            int l = param(v, z, "name", raw, sizeof(raw));
            if (l && !h->name[0]) words(raw, raw + l, h->name, sizeof(h->name));
        } else if (starts(hd, z, "content-disposition:")) {
            char raw[160];
            int l = param(v, z, "filename", raw, sizeof(raw));
            if (l) words(raw, raw + l, h->name, sizeof(h->name));
            if (starts(v, z, "attachment")) h->att = 1;
        }
    }
    return e;
}

/* ---------- тело ---------- */
static void html_text(const u8 *s, int n, int cs)       /* грубо: без тегов, &amp; и друзья, абзацы — с новой строки */
{
    int skip = 0, sp = 1;
    for (int i = 0; i < n; i++) {
        const char *p = (const char *)s + i, *e = (const char *)s + n;
        if (*p == '<') {
            int end = p + 1 < e && p[1] == '/';
            const char *t = p + 1 + end;
            if (starts(t, e, "style") || starts(t, e, "script") || starts(t, e, "title")) skip = !end;
            if (starts(t, e, "br") || starts(t, e, "/br") || (end && (starts(t, e, "p") || starts(t, e, "div") || starts(t, e, "tr") || starts(t, e, "li") || starts(t, e, "h")))) {
                if (tn && !(tn > 1 && txt[tn - 1] == '\n' && txt[tn - 2] == '\n')) put('\n');
                sp = 1;
            }
            if (starts(p, e, "<!--")) { while (i + 2 < n && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++; i += 2; continue; }
            while (i < n && s[i] != '>') i++;
            continue;
        }
        if (skip) continue;
        if (*p == '&') {
            static const struct { const char *k; char v; } en[] = { { "&nbsp;", ' ' }, { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&laquo;", '"' }, { "&raquo;", '"' }, { "&mdash;", '-' }, { "&ndash;", '-' }, { "&apos;", '\'' } };
            int hit = 0;
            for (u32 k = 0; k < sizeof(en) / sizeof(en[0]); k++) if (starts(p, e, en[k].k)) { put(en[k].v); i += strlen(en[k].k) - 1; hit = 1; break; }
            if (!hit && p + 2 < e && p[1] == '#') {
                int j = i + 2, v = 0, hx = j < n && low(s[j]) == 'x';
                if (hx) j++;
                while (j < n && (hx ? hexv(s[j]) >= 0 : s[j] >= '0' && s[j] <= '9') && v < 0x110000) { v = hx ? v * 16 + hexv(s[j]) : v * 10 + s[j] - '0'; j++; }
                if (j < n && s[j] == ';' && v >= 32) { char u[4]; int k = utf(v, u); for (int q = 0; q < k; q++) put(u[q]); i = j; hit = 1; }
            }
            if (hit) { sp = 0; continue; }
        }
        if (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') { if (!sp) put(' '); sp = 1; continue; }
        sp = 0;
        put_cs((u8)*p, cs);
    }
    put('\n');
}

static char *body0;
static void part_body(char *p, char *e, struct part *h)
{
    int n = e - p;
    if (n < 0) return;
    if (h->att || h->name[0] || !h->text) {             /* вложение: раскодировать на месте и запомнить */
        if (h->enc == 1) n = b64(p, n, (u8 *)p, n); else if (h->enc == 2) n = qp(p, n, (u8 *)p, n, 0);
        if (R->natt >= MIME_ATT) return;
        int k = R->natt++;
        memcpy(R->att[k].name, h->name, sizeof(h->name));
        R->att[k].off = p - body0; R->att[k].len = n;
        return;
    }
    if (h->enc == 1) n = b64(p, n, (u8 *)p, n); else if (h->enc == 2) n = qp(p, n, (u8 *)p, n, 0);
    if (h->html) { html_text((u8 *)p, n, h->cs); return; }
    for (int i = 0; i < n; i++) if (p[i] != '\r') put_cs((u8)p[i], h->cs);
    if (tn && txt[tn - 1] != '\n') put('\n');
}

static void walk(char *p, char *e, struct part *h, int depth)
{
    if (!h->multi || !h->bnd[0] || depth > 5) { part_body(p, e, h); return; }
    int bl = strlen(h->bnd), t0 = tn;
    char *start = 0;
    struct part s;
    for (int pass = 0; pass < 2; pass++) {              /* сначала простой текст; HTML — только если текста не было */
        start = 0;
        for (char *q = p; q < e; ) {
            char *l = q;
            while (q < e && *q != '\n') q++;
            if (q < e) q++;
            if (l + 2 + bl > e || l[0] != '-' || l[1] != '-' || memcmp(l + 2, h->bnd, bl)) continue;
            if (start) {
                char *z = l;                            /* перевод строки перед границей — её, а не текста */
                if (z > start && z[-1] == '\n') z--;
                if (z > start && z[-1] == '\r') z--;
                char *b = headers(start, z, &s, 0);
                int html = s.html && !s.att && !s.name[0];
                if (pass == 0 && !html) walk(b, z, &s, depth + 1);
                if (pass == 1 && html) walk(b, z, &s, depth + 1);
            }
            start = q;
            if (l + 4 + bl <= e && l[2 + bl] == '-' && l[3 + bl] == '-') { start = 0; break; }
        }
        if (start && start < e) {                       /* письмо оборвалось: последняя часть — до конца */
            char *b = headers(start, e, &s, 0);
            int html = s.html && !s.att && !s.name[0];
            if (html == pass) walk(b, e, &s, depth + 1);
        }
        if (tn > t0) break;
    }
}

int mime_parse(char *raw, int n, char *out, int max, struct mime_res *r)
{
    struct part h;
    memset(r, 0, sizeof(*r));
    txt = out; tn = 0; tmax = max; R = r; body0 = raw;
    char *e = raw + n, *b = headers(raw, e, &h, 1);
    if (!r->subject[0]) memcpy(r->subject, "(no subject)", 13);
    if (max > 0) {
        static const char *const nm[] = { "From: ", "To: ", "Subject: ", "Date: " };
        const char *v[] = { r->from, r->to, r->subject, r->date };
        for (int i = 0; i < 4; i++) if (v[i][0]) { puts_(nm[i]); puts_(v[i]); put('\n'); }
        put('\n');
        walk(b, e, &h, 0);
    }
    r->text_len = tn;
    return 1;
}
